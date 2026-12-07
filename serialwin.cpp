#include "serialwin.h"
#include <QMetaObject>

#include <windows.h>
#include <process.h>

SerialWin::SerialWin(QObject *parent) : QObject(parent) {}

SerialWin::~SerialWin()
{
    close();
}

QStringList SerialWin::availablePorts()
{
    QStringList result;
    // 读取 HKLM\HARDWARE\DEVICEMAP\SERIALCOMM
    HKEY hKey;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"HARDWARE\\DEVICEMAP\\SERIALCOMM",
                      0, KEY_READ, &hKey) != ERROR_SUCCESS)
        return result;

    DWORD index = 0;
    for (;;) {
        wchar_t valueName[256];
        DWORD nameLen = 256;
        BYTE data[512];
        DWORD dataLen = sizeof(data);
        DWORD type = 0;
        LONG rc = RegEnumValueW(hKey, index++, valueName, &nameLen, nullptr,
                                &type, data, &dataLen);
        if (rc != ERROR_SUCCESS)
            break;
        if (type == REG_SZ && dataLen >= sizeof(wchar_t)) {
            // dataLen 含结尾 L'\0'，字符数 = dataLen/sizeof(wchar_t) - 1
            QString name = QString::fromWCharArray(
                reinterpret_cast<const wchar_t *>(data),
                static_cast<int>(dataLen / sizeof(wchar_t)) - 1);
            if (!name.isEmpty())
                result.append(name);
        }
    }
    RegCloseKey(hKey);
    result.sort();
    return result;
}

QVector<qint32> SerialWin::standardBaudRates()
{
    return {9600, 19200, 38400, 57600, 115200, 230400, 460800, 921600};
}

bool SerialWin::configure(qint32 baud)
{
    DCB dcb;
    SecureZeroMemory(&dcb, sizeof(dcb));
    dcb.DCBlength = sizeof(dcb);
    if (!GetCommState(m_handle, &dcb)) return false;
    dcb.BaudRate = static_cast<DWORD>(baud);
    dcb.ByteSize = 8;
    dcb.Parity   = NOPARITY;
    dcb.StopBits = ONESTOPBIT;
    dcb.fBinary  = TRUE;
    dcb.fDtrControl = DTR_CONTROL_ENABLE;   // 拉高 DTR，兼容多数开发板
    dcb.fRtsControl = RTS_CONTROL_ENABLE;
    dcb.fOutX = FALSE;
    dcb.fInX = FALSE;
    dcb.fAbortOnError = FALSE;
    if (!SetCommState(m_handle, &dcb)) return false;

    COMMTIMEOUTS to;
    SecureZeroMemory(&to, sizeof(to));
    to.ReadIntervalTimeout = 50;
    to.ReadTotalTimeoutConstant = 50;
    to.ReadTotalTimeoutMultiplier = 0;
    to.WriteTotalTimeoutConstant = 200;
    to.WriteTotalTimeoutMultiplier = 0;
    return SetCommTimeouts(m_handle, &to) != 0;
}

// 读线程：所有权规则 —— 句柄 m_handle 与事件 m_readEvent 均由线程负责在退出前关闭？不：
// m_handle 生命周期属于对象（close 里关）。m_readEvent 句柄值保存在成员中，
// 线程创建它并使用；线程退出时 CloseHandle(m_readEvent) 并置 m_readEvent = nullptr。
// close() 先置 m_stop，再 SetCommMask(0) 唤醒 WaitCommEvent，随后等线程退出。

bool SerialWin::open(const QString &portName, qint32 baud)
{
    if (isOpen())
        return true;

    const QString path = QStringLiteral("\\\\.\\%1").arg(portName);
    HANDLE h = CreateFileW(reinterpret_cast<const wchar_t *>(path.utf16()),
                           GENERIC_READ | GENERIC_WRITE, 0, nullptr,
                           OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        emit errorOccurred(QStringLiteral("无法打开 %1（被占用：请先关闭/断开 SecureCRT 等其他串口工具）").arg(portName));
        return false;
    }

    m_handle = h;
    m_portName = portName;
    m_rx = 0;
    m_tx = 0;
    m_stop = false;

    SetupComm(h, 8192, 8192);
    PurgeComm(h, PURGE_TXABORT | PURGE_RXABORT | PURGE_TXCLEAR | PURGE_RXCLEAR);

    if (!configure(baud) && !configure(baud)) {   // CH340 驱动刚释放时可能瞬时失败，重试一次
        CloseHandle(h);
        m_handle = INVALID_HANDLE_VALUE;
        m_portName.clear();
        emit errorOccurred(QStringLiteral("串口参数设置失败"));
        return false;
    }

    // 读线程自己创建读事件，避免跨栈生命周期共享 OVERLAPPED
    m_thread = reinterpret_cast<HANDLE>(_beginthreadex(nullptr, 0, &SerialWin::threadEntry, this, 0, nullptr));
    if (!m_thread) {
        CloseHandle(h);
        m_handle = INVALID_HANDLE_VALUE;
        m_portName.clear();
        emit errorOccurred(QStringLiteral("创建读线程失败"));
        return false;
    }

    emit opened();
    return true;
}

unsigned __stdcall SerialWin::threadEntry(void *arg)
{
    auto *self = static_cast<SerialWin *>(arg);
    self->readerLoop();
    return 0;
}

void SerialWin::readerLoop()
{
    HANDLE h = m_handle;
    if (h == INVALID_HANDLE_VALUE)
        return;

    m_readEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    HANDLE evt = m_readEvent;
    if (!evt)
        return;

    OVERLAPPED waitOv;
    SecureZeroMemory(&waitOv, sizeof(waitOv));
    waitOv.hEvent = evt;
    SetCommMask(h, EV_RXCHAR);

    while (!m_stop) {
        DWORD mask = 0;
        BOOL ok = WaitCommEvent(h, &mask, &waitOv);
        if (!ok && GetLastError() != ERROR_IO_PENDING)
            break;                                   // 句柄失效（拔出）
        while (!m_stop && WaitForSingleObject(evt, 200) == WAIT_TIMEOUT)
            ;                                        // 200ms 轮询停止标志
        if (m_stop)
            break;

        // 读空当前缓冲区
        for (;;) {
            OVERLAPPED rov;
            SecureZeroMemory(&rov, sizeof(rov));
            rov.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
            if (!rov.hEvent)
                break;
            char buf[4096];
            DWORD read = 0;
            BOOL rok = ReadFile(h, buf, sizeof(buf), nullptr, &rov);
            if (!rok && GetLastError() != ERROR_IO_PENDING) {
                CloseHandle(rov.hEvent);
                m_stop = true;                       // 读取错误：视为拔出
                break;
            }
            if (!GetOverlappedResult(h, &rov, &read, TRUE)) {
                CloseHandle(rov.hEvent);
                m_stop = true;
                break;
            }
            CloseHandle(rov.hEvent);
            if (read == 0)
                break;
            m_rx += read;
            const QByteArray data(buf, static_cast<int>(read));
            QMetaObject::invokeMethod(this, [this, data]() {
                emit bytesReceived(data);
                emit rxCount(m_rx);
            }, Qt::QueuedConnection);
        }
    }

    CloseHandle(evt);
    m_readEvent = nullptr;
    m_stop = true;

    // 通知 UI 线程连接已断开（拔出或错误时 close() 未必被调用过）
    QMetaObject::invokeMethod(this, [this]() {
        const bool wasOpen = (m_handle != INVALID_HANDLE_VALUE);
        if (wasOpen) {
            CloseHandle(m_handle);
            m_handle = INVALID_HANDLE_VALUE;
            m_portName.clear();
        }
        if (m_thread) {
            // 不能在自己线程里等待自己，句柄交给 close()/析构兜底
        }
        emit closed();
    }, Qt::QueuedConnection);
}

bool SerialWin::changeBaud(qint32 baud)
{
    if (!isOpen())
        return false;
    // 运行中直接重设 DCB（Windows 允许对打开的句柄改波特率）
    DCB dcb;
    SecureZeroMemory(&dcb, sizeof(dcb));
    dcb.DCBlength = sizeof(dcb);
    if (!GetCommState(m_handle, &dcb))
        return false;
    dcb.BaudRate = static_cast<DWORD>(baud);
    if (!SetCommState(m_handle, &dcb))
        return false;
    PurgeComm(m_handle, PURGE_TXABORT | PURGE_RXABORT | PURGE_TXCLEAR | PURGE_RXCLEAR);
    return true;
}

void SerialWin::close()
{
    m_stop = true;
    if (m_handle != INVALID_HANDLE_VALUE)
        SetCommMask(m_handle, 0);            // 唤醒 WaitCommEvent

    if (m_thread) {
        WaitForSingleObject(m_thread, 3000);
        CloseHandle(m_thread);
        m_thread = nullptr;
    }
    if (m_handle != INVALID_HANDLE_VALUE) {
        CloseHandle(m_handle);
        m_handle = INVALID_HANDLE_VALUE;
    }
    m_portName.clear();
    emit closed();
}

void SerialWin::write(const QByteArray &data)
{
    if (!isOpen() || data.isEmpty())
        return;

    OVERLAPPED ov;
    SecureZeroMemory(&ov, sizeof(ov));
    ov.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!ov.hEvent)
        return;

    DWORD written = 0;
    BOOL ok = WriteFile(m_handle, data.constData(),
                        static_cast<DWORD>(data.size()), nullptr, &ov);
    if (!ok && GetLastError() == ERROR_IO_PENDING)
        GetOverlappedResult(m_handle, &ov, &written, TRUE);
    CloseHandle(ov.hEvent);

    m_tx += written;
    emit txCount(m_tx);
}
