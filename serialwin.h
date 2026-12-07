#pragma once
// Win32 串口封装（不依赖 QtSerialPort）
// 读线程阻塞等待，数据经信号送回主线程；拔出/错误自动断开并通知
#include <QObject>
#include <QString>
#include <QStringList>
#include <QVector>
#include <atomic>
#include <windows.h>

class SerialWin : public QObject
{
    Q_OBJECT
public:
    explicit SerialWin(QObject *parent = nullptr);
    ~SerialWin() override;

    static QStringList availablePorts();
    static QVector<qint32> standardBaudRates();

    bool isOpen() const { return m_handle != INVALID_HANDLE_VALUE; }
    const QString &portName() const { return m_portName; }

public slots:
    bool open(const QString &portName, qint32 baud);
    void close();
    void write(const QByteArray &data);
    bool changeBaud(qint32 baud);          // 连接中热切换波特率

signals:
    void opened();
    void closed();                 // 主动关闭或拔出都会发
    void errorOccurred(const QString &message);
    void bytesReceived(const QByteArray &data);
    void txCount(quint64 total);
    void rxCount(quint64 total);

private:
    static unsigned __stdcall threadEntry(void *arg);
    void readerLoop();
    bool configure(qint32 baud);

    HANDLE m_handle = INVALID_HANDLE_VALUE;
    HANDLE m_thread = nullptr;
    HANDLE m_readEvent = nullptr;   // 读线程创建/销毁，仅在线程内使用
    QString m_portName;
    std::atomic<bool> m_stop{false};
    quint64 m_rx = 0, m_tx = 0;
};
