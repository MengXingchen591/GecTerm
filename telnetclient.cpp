#include "telnetclient.h"

static constexpr unsigned char IAC  = 255;
static constexpr unsigned char DONT = 254;
static constexpr unsigned char DO_  = 253;
static constexpr unsigned char WONT = 252;
static constexpr unsigned char WILL = 251;

TelnetClient::TelnetClient(QObject *parent) : QObject(parent)
{
    m_socket = new QTcpSocket(this);
    connect(m_socket, &QTcpSocket::readyRead, this, &TelnetClient::onReadyRead);
    connect(m_socket, &QTcpSocket::connected, this, &TelnetClient::opened);
    connect(m_socket, &QTcpSocket::disconnected, this, &TelnetClient::closed);
#if QT_VERSION >= QT_VERSION_CHECK(5, 15, 0)
    connect(m_socket, &QTcpSocket::errorOccurred, this, [this](QAbstractSocket::SocketError) {
        if (m_socket->error() != QAbstractSocket::RemoteHostClosedError)
            emit errorOccurred(m_socket->errorString());
    });
#endif
}

TelnetClient::~TelnetClient()
{
    close();
}

bool TelnetClient::isOpen() const
{
    return m_socket->state() == QAbstractSocket::ConnectedState;
}

bool TelnetClient::open(const QString &host, quint16 port)
{
    if (isOpen())
        m_socket->abort();
    m_host = host;
    m_socket->connectToHost(host, port);
    return true;
}

void TelnetClient::close()
{
    if (m_socket->state() != QAbstractSocket::UnconnectedState)
        m_socket->abort();
}

// 返回前缀透传数据长度；buffer 会被修剪
int TelnetClient::stripIac(QByteArray &buffer)
{
    int out = 0;
    int i = 0;
    while (i < buffer.size()) {
        unsigned char c = static_cast<unsigned char>(buffer.at(i));
        if (c != IAC) {
            ++out;
            ++i;
            continue;
        }
        if (i + 1 >= buffer.size())
            break;                       // 序列不完整，等更多数据
        unsigned char cmd = static_cast<unsigned char>(buffer.at(i + 1));
        if (cmd == IAC) {                // 转义的双 IAC = 数据 0xFF
            buffer[i] = IAC;
            ++out;
            i += 2;
            continue;
        }
        if (cmd == WILL || cmd == WONT || cmd == DO_ || cmd == DONT) {
            if (i + 2 >= buffer.size())
                break;                   // 不完整
            unsigned char opt = static_cast<unsigned char>(buffer.at(i + 2));
            // 拒绝一切选项：WILL x -> DONT x；DO x -> WONT x
            QByteArray reply;
            reply += static_cast<char>(IAC);
            reply += static_cast<char>(cmd == WILL ? DONT : WONT);
            reply += static_cast<char>(opt);
            m_socket->write(reply);
            i += 3;
            continue;
        }
        // SB(250)/SE(240) 子协商：丢弃到 SE
        if (cmd == 250) {
            int j = i + 2;
            while (j < buffer.size()) {
                unsigned char b = static_cast<unsigned char>(buffer.at(j));
                if (b == 240) { j++; break; }
                if (b == IAC) j++;       // IAC IAC 在子协商内转义
                j++;
            }
            i = j;
            continue;
        }
        // 其他单字节命令（NOP/AYT 等）丢弃
        i += 2;
    }
    QByteArray passthrough = buffer.left(out);
    buffer.remove(0, i);
    return passthrough.size();
}

void TelnetClient::onReadyRead()
{
    QByteArray data = m_socket->readAll();
    // 简单起见：逐次剥离 IAC 后透传（粘包场景下序列不完整会留尾巴，下次再剥）
    m_pending += data;
    const int n = stripIac(m_pending);
    if (n > 0) {
        QByteArray clean = m_pending.left(n);
        m_pending.remove(0, n);
        emit bytesReceived(clean);
    }
}

void TelnetClient::write(const QByteArray &data)
{
    if (isOpen())
        m_socket->write(data);
}
