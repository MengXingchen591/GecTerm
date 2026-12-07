#pragma once
// Zmodem 发送端（PC → 板子）：板子敲 rz 后自动接管传输
// 标准握手：发 ZRQINIT → 收 ZRINIT → 发 ZFILE → 收 ZRINIT → ZDATA(ZCRCW)→ZACK
//          → ZEOF → 收 ZRINIT → ZFIN → 收 ZFIN → "OO"
#include <QObject>
#include <QByteArray>
#include <QTimer>

class ZmodemSender : public QObject
{
    Q_OBJECT
public:
    explicit ZmodemSender(QObject *parent = nullptr);

    bool active() const { return m_state != Passive; }

    enum State {
        Passive,      // 待命（扫描 rz 的 ZRQINIT）
        WaitFile,     // 已检测到 rz，等用户选文件
        WaitZRINIT,   // 已发 ZRQINIT/ZFILE，等板子 ZRINIT
        WaitFileAck,  // 已发 ZFILE，等板子 ZRINIT 确认
        WaitAck,      // 数据包已发，等 ZACK
        AfterEOF,     // 已发 ZEOF，等 ZRINIT
        WaitZFIN,     // 已发 ZFIN，等板子 ZFIN
        Done, Failed
    };

signals:
    void zmodemRequested();                    // 板子敲了 rz，请弹文件选择框
    void dataToSend(const QByteArray &data);   // 需要写回串口的数据
    void progress(int percent);
    void statusChanged(const QString &text);   // 传输状态（状态栏实时显示）
    void finished(bool ok, const QString &message);

public slots:
    void sendFile(const QString &path);        // 用户选定文件后调用
    void startManual(const QString &path);     // 手动触发（不等板子 ZRQINIT）
    void cancelChoice();                       // 用户取消选择
    void feed(const QByteArray &data);         // 串口收到的数据喂进来

private:
    void parse();
    void onFrame(int type, quint32 flagsVal);
    void beginHandshake();                     // 发 ZRQINIT 开场
    void sendZFile();                          // 发 ZFILE + 文件信息
    void sendDataChunk();
    void sendZFin();
    void sendFrame(const QByteArray &frame);
    void resendLast();
    void finish(bool ok, const QString &msg);

    enum State m_state = Passive;
    QByteArray m_buf;                // 串口接收缓冲
    QByteArray m_fileData;           // 待发送文件内容
    qint64 m_filePos = 0;
    QString m_fileName;
    QByteArray m_lastFrame;          // 最近发出的帧（超时/NAK 重发用）
    QByteArray m_unparsed;           // 未识别的板子应答（超时时打印诊断）
    QByteArray m_sentTail;           // 最近发出的协议字节（失败诊断用）
    QString m_frameLog;              // 板子应答帧类型序列（诊断用）
    int m_znakCount = 0;             // 收到 ZNAK 的次数
    quint32 m_lastZrposPos = 0;      // 上一次 ZRPOS 的偏移（死循环保险丝用）
    int m_zrposCount = 0;            // 同一偏移的 ZRPOS 连续出现次数
    int m_ackMismatch = 0;           // ZACK 偏移连续对不上的次数（陈旧 ACK 保险丝）
    QTimer m_timer;                  // 超时
    int m_retryLeft = 10;
};
