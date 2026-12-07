#pragma once
// 轻量 Telnet 客户端：最小 IAC 协商（拒绝一切选项），数据透传
// 足够连开发板/NFS 调试环境的 telnetd
#include <QObject>
#include <QTcpSocket>

class TelnetClient : public QObject
{
    Q_OBJECT
public:
    explicit TelnetClient(QObject *parent = nullptr);
    ~TelnetClient() override;

    bool isOpen() const;
    const QString &host() const { return m_host; }

public slots:
    bool open(const QString &host, quint16 port);
    void close();
    void write(const QByteArray &data);

signals:
    void opened();
    void closed();
    void errorOccurred(const QString &message);
    void bytesReceived(const QByteArray &data);

private:
    void onReadyRead();
    // 从 buffer 起始处解析 IAC 序列，返回透传数据的长度
    int stripIac(QByteArray &buffer);

    QTcpSocket *m_socket = nullptr;
    QString m_host;
    QByteArray m_pending;          // 可能含不完整 IAC 序列的接收缓冲
};
