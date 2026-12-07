#pragma once
// GecTerm 主窗口：串口 / Telnet 双协议终端，替代 SecureCRT
#include <QMainWindow>
#include <QElapsedTimer>
#include <QTimer>

class TerminalView;
class SerialWin;
class TelnetClient;
class ZmodemSender;
class CodeSidePanel;
class StatusPanel;
class QComboBox;
class QPushButton;
class QLineEdit;
class QCheckBox;
class QLabel;

class MainWindow : public QMainWindow
{
    Q_OBJECT
public:
    explicit MainWindow(QWidget *parent = nullptr);

private slots:
    void refreshPorts();
    void toggleConnect();
    void doConnect();
    void doDisconnect();
    void onData(const QByteArray &data);
    void onTerminalKey(const QByteArray &seq);
    void onLinkClosed();
    void onError(const QString &msg);
    void saveLog();

protected:
    void closeEvent(QCloseEvent *e) override;
    bool eventFilter(QObject *obj, QEvent *e) override;
#ifdef Q_OS_WIN
    bool nativeEvent(const QByteArray &eventType, void *message, qintptr *result) override;
#endif

private:
    void sendRaw(const QByteArray &data);
    void updateCodeHint(const QByteArray &seq);   // 终端敲键 → 侧边栏联想过滤
    void appendSysLine(const QString &msg);
    void setUiConnected(bool connected);
    void doOverlayLayout();               // 终端铺满 + 顶/底栏浮动
    void requestStatusRefresh();          // 发采集命令读取板子状态
    void parseStatus(const QByteArray &buf);   // 解析采集回的文本，填进状态面板

    TerminalView  *m_terminal = nullptr;
    QWidget       *m_terminalArea = nullptr;   // 终端+浮动栏的容器（根布局左格）
    CodeSidePanel *m_codePanel = nullptr;      // 右侧代码速查侧边栏（下半区）
    StatusPanel   *m_statusPanel = nullptr;    // 上半区板子状态面板
    QPushButton   *m_codeBtn = nullptr;        // 代码速查折叠开关
    QPushButton   *m_statusBtn = nullptr;      // 板子状态折叠开关
    SerialWin     *m_serial = nullptr;
    TelnetClient  *m_telnet = nullptr;
    ZmodemSender  *m_zmodem = nullptr;

    QWidget    *m_topBarWidget = nullptr;
    QComboBox  *m_protoBox = nullptr;
    QComboBox  *m_portBox = nullptr;
    QComboBox  *m_baudBox = nullptr;
    QLineEdit  *m_hostEdit = nullptr;
    QPushButton *m_connectBtn = nullptr;
    QPushButton *m_refreshBtn = nullptr;
    QCheckBox  *m_hexCheck = nullptr;
    QCheckBox  *m_echoCheck = nullptr;
    QPushButton *m_sendFileBtn = nullptr;
    QPushButton *m_saveBtn = nullptr;
    QPushButton *m_clearBtn = nullptr;
    QLabel     *m_statusLabel = nullptr;
    QLabel     *m_countLabel = nullptr;

    QTimer      m_portScanTimer;      // 定时扫描串口热插拔
    QTimer      m_statusQuiet;        // 采集：静默判完成
    QTimer      m_statusHard;         // 采集：硬超时兜底
    QTimer      m_statusAuto;         // 自动刷新
    QByteArray  m_statusBuf;          // 采集回包缓冲
    bool        m_statusBusy = false; // 正在采集（期间数据不进终端）
    QByteArray  m_inputBuf;           // 终端当前输入行（供侧边栏联想）
    quint64     m_rxTotal = 0, m_txTotal = 0;
    bool        m_connected = false;
    QString     m_lastErrMsg;         // 错误去重
    QElapsedTimer m_lastErrTime;
};
