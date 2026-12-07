#include "mainwindow.h"
#include "terminalview.h"
#include "serialwin.h"
#include "telnetclient.h"
#include "zmodemsender.h"
#include "codesidepanel.h"
#include "statuspanel.h"

#ifdef Q_OS_WIN
#include <windows.h>
#endif

#include <QComboBox>
#include <QCheckBox>
#include <QDesktopServices>
#include <QFile>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QSplitter>
#include <QStandardPaths>
#include <QStandardItemModel>
#include <QStatusBar>
#include <QTime>
#include <QVBoxLayout>
#include <QWidget>

namespace {
QComboBox *makeCombo(int minW)
{
    auto *box = new QComboBox;
    box->setMinimumWidth(minW);
    return box;
}

// 统计 needle 在 hay 中出现次数（用于判断采集结束标记 @@E@@ 是否出现两遍：回显+真实输出）
int countOccur(const QByteArray &hay, const QByteArray &needle)
{
    int c = 0;
    int i = 0;
    while ((i = hay.indexOf(needle, i)) >= 0) {
        ++c;
        i += needle.size();
    }
    return c;
}

#ifdef Q_OS_WIN
// Windows 亚克力毛玻璃（DWM SetWindowCompositionAttribute）
// 失败时无害：窗口只是普通半透明
struct ACCENT_POLICY {
    int AccentState;      // 4 = ACRYLICBLURBEHIND
    int AccentFlags;
    unsigned long GradientColor;   // AABBGGRR
    int AnimationId;
};
struct WINDOWCOMPOSITIONATTRIBDATA {
    int Attrib;           // 19 = WCA_ACCENT_POLICY
    void *pvData;
    unsigned long long cbData;
};
void enableAcrylicBlur(QWidget *w, unsigned long tint)
{
    using Fn = BOOL(WINAPI *)(HWND, WINDOWCOMPOSITIONATTRIBDATA *);
    HMODULE user32 = GetModuleHandleW(L"user32.dll");
    if (!user32)
        return;
    auto setAttr = reinterpret_cast<Fn>(
        reinterpret_cast<void *>(GetProcAddress(user32, "SetWindowCompositionAttribute")));
    if (!setAttr)
        return;
    ACCENT_POLICY policy;
    SecureZeroMemory(&policy, sizeof(policy));
    policy.AccentState = 4;
    policy.AccentFlags = 2;
    policy.GradientColor = tint;
    policy.AnimationId = 0;
    WINDOWCOMPOSITIONATTRIBDATA data;
    data.Attrib = 19;
    data.pvData = &policy;
    data.cbData = sizeof(policy);
    setAttr(reinterpret_cast<HWND>(w->winId()), &data);
}
#endif  // Q_OS_WIN
}  // namespace

MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent)
{
    setWindowTitle(QStringLiteral("GecTerm — GEC6818 串口终端"));
    resize(1240, 680);
    setMinimumSize(1180, 600);   // 窗口缩太小会挤坏右侧侧边栏布局，设下限

    m_terminal = new TerminalView(this);
    m_serial   = new SerialWin(this);
    m_telnet   = new TelnetClient(this);
    m_zmodem   = new ZmodemSender(this);

    // Zmodem：板子敲 rz 自动弹文件框，传输走状态栏进度
    connect(m_zmodem, &ZmodemSender::zmodemRequested, this, [this]() {
        appendSysLine(QStringLiteral("-- 检测到板子 rz 请求，请在弹出的窗口选择要传的文件 --"));
        const QString desk = QStandardPaths::writableLocation(QStandardPaths::DesktopLocation);
        const QString file = QFileDialog::getOpenFileName(
            this, QStringLiteral("板子请求接收文件（rz）— 选择要传的文件"), desk);
        if (file.isEmpty()) {
            m_zmodem->cancelChoice();
            appendSysLine(QStringLiteral("-- 已取消（可点右上角“发送文件”重试） --"));
        } else {
            m_zmodem->sendFile(file);
            appendSysLine(QStringLiteral("-- Zmodem 传输中，请勿敲键盘 --"));
        }
    });
    connect(m_zmodem, &ZmodemSender::dataToSend, this, &MainWindow::sendRaw);
    connect(m_zmodem, &ZmodemSender::progress, this, [this](int pct) {
        m_statusLabel->setText(QStringLiteral("Zmodem 上传中 %1%").arg(pct));
    });
    connect(m_zmodem, &ZmodemSender::statusChanged, m_statusLabel, &QLabel::setText);
    connect(m_zmodem, &ZmodemSender::finished, this, [this](bool ok, const QString &msg) {
        appendSysLine(ok ? QStringLiteral("-- Zmodem %1 --").arg(msg)
                         : QStringLiteral("-- Zmodem 失败：%1 --").arg(msg));
        m_statusLabel->setText(QStringLiteral("已连接：%1").arg(
            m_protoBox->currentIndex() == 0 ? m_serial->portName() : m_telnet->host()));
    });

    // ---------- 顶部连接栏 ----------
    m_protoBox = makeCombo(90);
    m_protoBox->addItem(QStringLiteral("串口"));
    m_protoBox->addItem(QStringLiteral("Telnet"));

    m_portBox = makeCombo(150);
    m_refreshBtn = new QPushButton(QStringLiteral("刷新"));
    m_refreshBtn->setToolTip(QStringLiteral("刷新串口列表"));

    m_baudBox = makeCombo(100);
    // 波特率按用途着色：115200 = 板子默认（青绿加粗），9600 = 慢速调试档（橙）
    auto *baudModel = new QStandardItemModel(m_baudBox);
    for (qint32 b : SerialWin::standardBaudRates()) {
        auto *it = new QStandardItem(QString::number(b));
        if (b == 115200) {
            it->setForeground(QColor(0, 228, 180));
            QFont f = it->font();
            f.setBold(true);
            it->setFont(f);
            it->setToolTip(QStringLiteral("GEC6818 默认波特率"));
        } else if (b == 9600) {
            it->setForeground(QColor(255, 170, 80));
            it->setToolTip(QStringLiteral("慢速调试档（板子收它是乱码）"));
        } else {
            it->setForeground(QColor(200, 200, 205));
        }
        baudModel->appendRow(it);
    }
    m_baudBox->setModel(baudModel);
    m_baudBox->setCurrentText(QStringLiteral("115200"));
    // 收起状态也带色：当前是 115200 显示青绿，其他档位显示橙
    connect(m_baudBox, &QComboBox::currentTextChanged, this, [this](const QString &text) {
        m_baudBox->setStyleSheet(text == QStringLiteral("115200")
            ? QStringLiteral("color:#00E4B4; font-weight:bold;")
            : QStringLiteral("color:#FFAA50;"));
    });
    m_baudBox->setStyleSheet(QStringLiteral("color:#00E4B4; font-weight:bold;"));

    m_hostEdit = new QLineEdit;
    m_hostEdit->setPlaceholderText(QStringLiteral("IP:端口，如 192.168.1.100:23"));
    m_hostEdit->setMinimumWidth(220);
    m_hostEdit->hide();

    m_connectBtn = new QPushButton(QStringLiteral("打开连接"));
    m_connectBtn->setCheckable(true);
    m_connectBtn->setMinimumWidth(110);

    m_hexCheck = new QCheckBox(QStringLiteral("HEX 显示"));
    m_echoCheck = new QCheckBox(QStringLiteral("本地回显"));
    m_echoCheck->setToolTip(QStringLiteral(
        "⚠ 连 Linux shell 时勿勾选！板子会自己回显，再勾会字符双显、屏幕错乱。\n"
        "仅接单片机/裸机设备（不回显）时才需要开。"));
    m_sendFileBtn = new QPushButton(QStringLiteral("发送文件"));
    m_sendFileBtn->setToolTip(QStringLiteral(
        "手动 Zmodem 上传：板子敲 rz 后点这里选文件（自动弹窗失灵时的兜底）"));
    m_saveBtn = new QPushButton(QStringLiteral("保存日志"));
    m_clearBtn = new QPushButton(QStringLiteral("清屏"));
    m_codeBtn = new QPushButton(QStringLiteral("代码速查"));
    m_codeBtn->setCheckable(true);
    m_codeBtn->setChecked(true);
    m_codeBtn->setToolTip(QStringLiteral("显示/隐藏右侧代码速查侧边栏"));
    m_statusBtn = new QPushButton(QStringLiteral("板子状态"));
    m_statusBtn->setCheckable(true);
    m_statusBtn->setChecked(true);
    m_statusBtn->setToolTip(QStringLiteral("显示/隐藏上半区板子状态面板"));

    auto *topLay = new QVBoxLayout;          // 顶栏分两行，窄窗口也不挤烂
    topLay->setContentsMargins(12, 6, 12, 6);
    topLay->setSpacing(4);
    auto *row1 = new QHBoxLayout;            // 第一行：连接类
    row1->setSpacing(6);
    row1->addWidget(new QLabel(QStringLiteral("协议")));
    row1->addWidget(m_protoBox);
    row1->addWidget(m_portBox);
    row1->addWidget(m_baudBox);
    row1->addWidget(m_refreshBtn);
    row1->addWidget(m_hostEdit);
    row1->addWidget(m_connectBtn);
    row1->addStretch();
    row1->addWidget(m_statusBtn);
    row1->addWidget(m_codeBtn);
    auto *row2 = new QHBoxLayout;            // 第二行：工具类
    row2->setSpacing(6);
    row2->addWidget(m_hexCheck);
    row2->addWidget(m_echoCheck);
    row2->addStretch();
    row2->addWidget(m_sendFileBtn);
    row2->addWidget(m_clearBtn);
    row2->addWidget(m_saveBtn);
    topLay->addLayout(row1);
    topLay->addLayout(row2);

    // ---- 浮动布局：终端铺满，顶栏半透明浮在上面（文字可从栏下滚过） ----
    m_terminalArea = new QWidget;
    m_terminalArea->setObjectName(QStringLiteral("terminalArea"));
    m_terminalArea->installEventFilter(this);

    m_topBarWidget = new QWidget(m_terminalArea);
    m_topBarWidget->setObjectName(QStringLiteral("floatBar"));
    m_topBarWidget->setLayout(topLay);

    m_terminal->setParent(m_terminalArea);
    m_topBarWidget->raise();              // 浮动栏必须压在终端之上

    // ---- 右侧栏：上半区板子状态 + 下半区代码速查（各自按钮可折叠） ----
    m_codePanel = new CodeSidePanel;
    connect(m_codeBtn, &QPushButton::toggled, m_codePanel, &QWidget::setVisible);
    // 搜索框按回车/Esc 后把焦点还给终端，免得用户接着敲命令却敲进了搜索框
    connect(m_codePanel, &CodeSidePanel::focusTerminalRequested,
            m_terminal, [this]() { m_terminal->setFocus(); });

    m_statusPanel = new StatusPanel;
    connect(m_statusBtn, &QPushButton::toggled, m_statusPanel, &QWidget::setVisible);
    connect(m_statusPanel, &StatusPanel::refreshRequested, this, &MainWindow::requestStatusRefresh);
    connect(m_statusPanel, &StatusPanel::autoRefreshChanged, this, [this](bool on) {
        if (on) {
            m_statusAuto.start(10000);
            requestStatusRefresh();
        } else {
            m_statusAuto.stop();
        }
    });
    // 采集定时器：静默判完成 / 硬超时兜底
    m_statusQuiet.setSingleShot(true);
    m_statusQuiet.setInterval(1000);   // 兜底：1s 无新数据就收尾（正常靠 @@E@@ 快路径结束）
    connect(&m_statusQuiet, &QTimer::timeout, this, [this]() {
        if (!m_statusBusy) return;
        m_statusBusy = false;
        m_statusHard.stop();
        parseStatus(m_statusBuf);
        m_statusBuf.clear();
    });
    m_statusHard.setSingleShot(true);
    m_statusHard.setInterval(2500);
    connect(&m_statusHard, &QTimer::timeout, this, [this]() {
        if (!m_statusBusy) return;
        m_statusBusy = false;
        m_statusQuiet.stop();
        parseStatus(m_statusBuf);
        m_statusBuf.clear();
    });
    m_statusAuto.setInterval(10000);
    connect(&m_statusAuto, &QTimer::timeout, this, &MainWindow::requestStatusRefresh);

    auto *rightSplit = new QSplitter(Qt::Vertical);
    rightSplit->setObjectName(QStringLiteral("rightSplit"));
    rightSplit->setChildrenCollapsible(false);
    rightSplit->addWidget(m_statusPanel);
    rightSplit->addWidget(m_codePanel);
    rightSplit->setFixedWidth(300);
    rightSplit->setSizes({190, 422});

    auto *root = new QWidget;
    root->setObjectName(QStringLiteral("centralRoot"));
    auto *rootLay = new QHBoxLayout(root);
    rootLay->setContentsMargins(6, 6, 6, 6);
    rootLay->setSpacing(6);
    rootLay->addWidget(m_terminalArea, 1);
    rootLay->addWidget(rightSplit);

    setCentralWidget(root);
    doOverlayLayout();

    // ---------- 状态栏 ----------
    m_statusLabel = new QLabel(QStringLiteral("未连接"));
    m_countLabel = new QLabel(QStringLiteral("RX 0  TX 0"));
    statusBar()->addWidget(m_statusLabel, 1);
    statusBar()->addPermanentWidget(m_countLabel);

    // ---------- 信号 ----------
    connect(m_serial, &SerialWin::bytesReceived, this, &MainWindow::onData);
    connect(m_serial, &SerialWin::errorOccurred, this, &MainWindow::onError);
    connect(m_serial, &SerialWin::closed, this, &MainWindow::onLinkClosed);
    connect(m_serial, &SerialWin::rxCount, this, [this](quint64 n) {
        m_rxTotal = n;
        m_countLabel->setText(QStringLiteral("RX %1  TX %2").arg(n).arg(m_txTotal));
    });
    connect(m_serial, &SerialWin::txCount, this, [this](quint64 n) {
        m_txTotal = n;
        m_countLabel->setText(QStringLiteral("RX %1  TX %2").arg(m_rxTotal).arg(n));
    });

    connect(m_telnet, &TelnetClient::bytesReceived, this, &MainWindow::onData);
    connect(m_telnet, &TelnetClient::errorOccurred, this, &MainWindow::onError);
    connect(m_telnet, &TelnetClient::closed, this, &MainWindow::onLinkClosed);

    connect(m_protoBox, &QComboBox::currentIndexChanged, this, [this](int idx) {
        const bool serial = (idx == 0);
        m_portBox->setVisible(serial);
        m_baudBox->setVisible(serial);
        m_refreshBtn->setVisible(serial);
        m_hostEdit->setVisible(!serial);
    });

    connect(m_refreshBtn, &QPushButton::clicked, this, &MainWindow::refreshPorts);

    // 连接中切换波特率立即生效（对应 SecureCRT 教程"先 9600 再改 115200"）
    connect(m_baudBox, &QComboBox::currentTextChanged, this, [this](const QString &text) {
        if (m_connected && m_protoBox->currentIndex() == 0) {
            const bool ok = m_serial->changeBaud(text.toInt());
            if (ok) {
                // 换波特率会产生垃圾字节，可能误触发板子 SysRq 菜单/软流控冻结——
                // 自动补 XON（解冻）+ 回车（退出 SysRq 命令态），敲字即刻可用
                m_serial->write(QByteArray(1, '\x11'));
                m_serial->write("\r");
                appendSysLine(QStringLiteral("-- 波特率已切换为 %1 --").arg(text));
            } else {
                statusBar()->showMessage(QStringLiteral("波特率切换失败"), 4000);
            }
        }
    });
    connect(m_connectBtn, &QPushButton::clicked, this, &MainWindow::toggleConnect);
    connect(m_hexCheck, &QCheckBox::toggled, m_terminal, &TerminalView::setHexDisplay);
    connect(m_echoCheck, &QCheckBox::toggled, this, [this](bool on) {
        if (on)
            statusBar()->showMessage(
                QStringLiteral("⚠ 连 Linux shell 勿开本地回显（板子会自己回显，会双显错乱）"), 8000);
    });
    connect(m_clearBtn, &QPushButton::clicked, m_terminal, &TerminalView::clearTerminal);
    connect(m_saveBtn, &QPushButton::clicked, this, &MainWindow::saveLog);
    connect(m_sendFileBtn, &QPushButton::clicked, this, [this]() {
        if (!m_connected) {
            onError(QStringLiteral("请先连接板子"));
            return;
        }
        if (m_zmodem->active()) {
            m_zmodem->cancelChoice();   // 传输中再点 = 取消
            return;
        }
        const QString desk = QStandardPaths::writableLocation(QStandardPaths::DesktopLocation);
        const QString file = QFileDialog::getOpenFileName(
            this, QStringLiteral("选择要上传的文件（Zmodem）"), desk);
        if (file.isEmpty())
            return;
        m_zmodem->startManual(file);
        appendSysLine(QStringLiteral("-- Zmodem 传输中，请勿敲键盘（再点本按钮可取消） --"));
    });

    // 终端键盘输入 → 直接发送（像 SecureCRT 一样敲命令）
    connect(m_terminal, &TerminalView::keyPressed, this, &MainWindow::onTerminalKey);

    // 串口热插拔扫描
    connect(&m_portScanTimer, &QTimer::timeout, this, &MainWindow::refreshPorts);
    m_portScanTimer.start(2000);

    refreshPorts();

    // ---- 毛玻璃 + 深色半透明主题（须在 show 前设置） ----
#ifdef Q_OS_WIN
    setAttribute(Qt::WA_TranslucentBackground);
    enableAcrylicBlur(this, 0x2E101014UL);   // AABBGGRR：tint 更低，桌面透出更明显
#endif
    setStyleSheet(QStringLiteral(
        "QMainWindow { background: rgba(24,25,31,60); }"
        "#centralRoot, #terminalArea { background: transparent; }"
        "#floatBar { background: rgba(22,23,28,178);"
        "  border:1px solid rgba(255,255,255,26); border-radius:10px; }"
        "#floatBar QLabel, #floatBar QCheckBox { background: transparent; }"
        "QStatusBar { background: transparent; color:#c9c9c9; }"
        "QStatusBar QLabel { color:#c9c9c9; background: transparent; }"
        "QPushButton { background: rgba(255,255,255,20); color:#e8e8e8;"
        "  border:1px solid rgba(255,255,255,30); border-radius:6px; padding:5px 14px; }"
        "QPushButton:hover { background: rgba(255,255,255,38); }"
        "QPushButton:pressed { background: rgba(255,255,255,52); }"
        "QPushButton:checked { background:#9B30D9; color:white; border-color:#9B30D9; }"
        "QComboBox { background: rgba(255,255,255,20); color:#e8e8e8;"
        "  border:1px solid rgba(255,255,255,30); border-radius:6px; padding:4px 10px; }"
        "QComboBox::drop-down { border:none; width:22px; }"
        "QComboBox QAbstractItemView { background:#26262c; color:#e8e8e8;"
        "  border:1px solid rgba(255,255,255,40); selection-background-color:#9B30D9; }"
        "QLineEdit { background: rgba(255,255,255,16); color:#e8e8e8;"
        "  border:1px solid rgba(255,255,255,30); border-radius:6px; padding:5px 10px; }"
        "QCheckBox { color:#d6d6d6; background: transparent; }"
        "QLabel { color:#d6d6d6; background: transparent; }"
        "QSplitter::handle { background: rgba(255,255,255,22); }"
        "QSplitter::handle:vertical { height:4px; margin:2px 0; border-radius:2px; }"
        "QSplitter::handle:vertical:hover { background:#9B30D9; }"
        "QScrollBar:vertical { background: rgba(255,255,255,14); width:12px;"
        "  margin:3px 2px; border-radius:6px; }"
        "QScrollBar::handle:vertical { background: rgba(255,255,255,115);"
        "  border-radius:5px; min-height:40px; }"
        "QScrollBar::handle:vertical:hover { background: rgba(0,228,180,190); }"
        "QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height:0; }"
        "QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical { background: transparent; }"
    ));
}

void MainWindow::doOverlayLayout()
{
    if (!m_terminalArea || !m_terminal)
        return;
    const QSize s = m_terminalArea->size();
    const int margin = 10;
    const int topH = m_topBarWidget->sizeHint().height();

    m_terminal->setGeometry(0, 0, s.width(), s.height());
    m_topBarWidget->setGeometry(margin, margin, s.width() - 2 * margin, topH);
    // 滚动时光标位置避开浮动顶栏
    m_terminal->setInsets(topH + margin * 2, margin * 2);
}

bool MainWindow::eventFilter(QObject *obj, QEvent *e)
{
    if (obj == m_terminalArea && e->type() == QEvent::Resize)
        doOverlayLayout();
    return QMainWindow::eventFilter(obj, e);
}

#ifdef Q_OS_WIN
// 透明边距区域点击穿透：能点到窗口"后面"的桌面/其他窗口
bool MainWindow::nativeEvent(const QByteArray &eventType, void *message, qintptr *result)
{
    MSG *msg = static_cast<MSG *>(message);
    if (msg && msg->message == WM_NCHITTEST) {
        // lParam 屏幕坐标（多显示器下可能为负，需按 short 符号扩展）
        POINT pt;
        pt.x = static_cast<LONG>(static_cast<short>(LOWORD(msg->lParam)));
        pt.y = static_cast<LONG>(static_cast<short>(HIWORD(msg->lParam)));
        ScreenToClient(msg->hwnd, &pt);
        // 物理像素 → Qt 逻辑像素（显示缩放 125%/150% 时必须换算，否则误判穿透）
        const qreal dpr = devicePixelRatioF();
        const QPoint local(qRound(pt.x / dpr), qRound(pt.y / dpr));
        QWidget *child = childAt(local);
        if (child == nullptr || child == centralWidget()) {
            *result = static_cast<qintptr>(HTTRANSPARENT);   // 穿透
            return true;
        }
    }
    return QMainWindow::nativeEvent(eventType, message, result);
}
#endif

void MainWindow::refreshPorts()
{
    if (m_connected)
        return;
    const QStringList ports = SerialWin::availablePorts();
    const QString cur = m_portBox->currentText();
    m_portBox->clear();
    m_portBox->addItems(ports);
    if (!cur.isEmpty()) {
        const int idx = m_portBox->findText(cur);
        if (idx >= 0)
            m_portBox->setCurrentIndex(idx);
    }
}

void MainWindow::toggleConnect()
{
    if (m_connected)
        doDisconnect();
    else
        doConnect();
}

void MainWindow::doConnect()
{
    bool ok = false;
    if (m_protoBox->currentIndex() == 0) {                 // 串口
        const QString port = m_portBox->currentText();
        if (port.isEmpty()) {
            onError(QStringLiteral("没有可用串口，请先刷新"));
            return;
        }
        const qint32 baud = m_baudBox->currentText().toInt();
        ok = m_serial->open(port, baud);
    } else {                                               // Telnet
        QString host = m_hostEdit->text().trimmed();
        if (host.isEmpty()) {
            onError(QStringLiteral("请输入 Telnet 地址"));
            return;
        }
        quint16 port = 23;
        const int colon = host.lastIndexOf(QLatin1Char(':'));
        if (colon > 0) {
            port = static_cast<quint16>(host.mid(colon + 1).toUInt());
            host = host.left(colon);
        }
        m_telnet->open(host, port);
        ok = true;   // 异步连接，connected 信号再确认
    }
    if (ok)
        setUiConnected(true);
    if (ok && m_protoBox->currentIndex() == 0) {
        // 连接建立后自动发 XON：冲掉板子 tty 上可能遗留的软流控冻结（Xoff）
        m_serial->write(QByteArray(1, '\x11'));
    }
}

void MainWindow::doDisconnect()
{
    m_serial->close();
    m_telnet->close();
    setUiConnected(false);
    onLinkClosed();
}

void MainWindow::onLinkClosed()
{
    // 串口拔出等意外断开也会走到这里
    setUiConnected(false);
    appendSysLine(QStringLiteral("-- 连接已断开 --"));
}

void MainWindow::setUiConnected(bool connected)
{
    if (m_connected == connected)
        return;
    m_connected = connected;
    m_inputBuf.clear();
    m_codePanel->setFilter(QString());   // 联想恢复全部条目
    if (m_statusPanel) {
        m_statusPanel->setConnected(connected);
        m_statusPanel->setLine(0, connected
            ? QStringLiteral("已连接：%1").arg(m_protoBox->currentIndex() == 0
                  ? m_serial->portName() : m_telnet->host())
            : QStringLiteral("未连接"));
        if (!connected) {
            for (int i = 1; i < 6; ++i)
                m_statusPanel->setLine(i, QStringLiteral("—"));
            m_statusPanel->setHint(QStringLiteral("点“刷新状态”读取板子信息"));
            m_statusBusy = false;
            m_statusQuiet.stop();
            m_statusHard.stop();
            m_statusBuf.clear();
        }
    }
    m_connectBtn->setChecked(connected);
    m_connectBtn->setText(connected ? QStringLiteral("断开") : QStringLiteral("打开连接"));
    m_statusLabel->setText(connected
        ? QStringLiteral("已连接：%1").arg(m_protoBox->currentIndex() == 0
              ? m_serial->portName() : m_telnet->host())
        : QStringLiteral("未连接"));
    if (connected) {
        m_rxTotal = m_txTotal = 0;
        m_countLabel->setText(QStringLiteral("RX 0  TX 0"));
        m_terminal->setFocus();                            // 直接敲键盘发命令
    }
}

void MainWindow::onData(const QByteArray &data)
{
    // Zmodem 传输中：数据全部交给协议层，不进终端（避免控制码污染屏幕）
    if (m_zmodem->active()) {
        m_zmodem->feed(data);
        return;
    }
    // 状态采集期间：数据先攒进状态缓冲，不喂终端（避免采集命令回显刷屏）
    if (m_statusBusy) {
        m_statusBuf.append(data);
        // 结束标记出现两遍（命令回显一次 + 真实输出一次）才算采集完成，立刻收尾；
        // 否则继续攒（U-Boot 一路报 Unknown 的环境不会误判，数据也不会吐到终端刷屏）
        if (countOccur(m_statusBuf, "@@@E@@@") >= 2) {
            m_statusBusy = false;
            m_statusQuiet.stop();
            m_statusHard.stop();
            parseStatus(m_statusBuf);
            m_statusBuf.clear();
        } else {
            m_statusQuiet.start();
        }
        return;
    }
    // 先喂协议层：rz 的邀请帧（**\x18B00…）可能就在这一包里，先让它接管，
    // 后面就不会把这堆二进制吐到终端上（否则屏幕上是一片乱码，还会顶掉提示符）
    m_zmodem->feed(data);
    if (m_zmodem->active())
        return;
    m_terminal->feed(data);
}

void MainWindow::onTerminalKey(const QByteArray &seq)
{
    if (!m_connected)
        return;
    // Zmodem 传输中键盘锁定，但 Ctrl+C（0x03）穿透 = 取消传输（终端惯例，
    // 和 SecureCRT 一致）；其余按键提示用户为何没反应
    if (m_zmodem->active()) {
        if (seq == QByteArray(1, '\x03')) {
            m_zmodem->cancelChoice();
            appendSysLine(QStringLiteral("-- 已取消 Zmodem 传输 --"));
        } else {
            m_statusLabel->setText(QStringLiteral("Zmodem 传输中，键盘已锁定（按 Ctrl+C 取消）"));
        }
        return;
    }
    sendRaw(seq);
    if (m_echoCheck->isChecked())
        m_terminal->feed(seq);
    updateCodeHint(seq);
}

// 跟踪终端输入行，把最后一个词喂给侧边栏做联想
// 敲 "he" → 侧边栏只剩含 hello 的条目；回车/Ctrl+C 清空恢复全部
void MainWindow::updateCodeHint(const QByteArray &seq)
{
    for (char ch : seq) {
        const unsigned char c = static_cast<unsigned char>(ch);
        if (c == '\r' || c == '\n' || c == 0x03 || c == '\t'
            || c == 0x1b || c == 0x0c) {
            // 回车 / Ctrl+C / Tab补全 / 方向键(ESC)翻历史：输入行已失效，清空
            m_inputBuf.clear();
        } else if (c == 0x7f || c == 0x08) {
            if (!m_inputBuf.isEmpty())
                m_inputBuf.chop(1);              // 退格删一个字符
        } else if (c >= 0x20 && c < 0x7f) {
            if (m_inputBuf.length() < 64)
                m_inputBuf.append(ch);           // 普通可打印字符
        }
        // 其他控制字节（Ctrl+U 清行等）忽略；Ctrl+U 时行其实清了，一并处理：
        if (c == 0x15)
            m_inputBuf.clear();
    }
    QByteArray last;
    const QList<QByteArray> words = m_inputBuf.split(' ');
    for (const QByteArray &w : words) {
        if (!w.isEmpty())
            last = w;                            // 取最后一个非空词
    }
    m_codePanel->setFilter(QString::fromLatin1(last));
}

void MainWindow::sendRaw(const QByteArray &data)
{
    if (!m_connected)
        return;
    if (m_protoBox->currentIndex() == 0)
        m_serial->write(data);
    else
        m_telnet->write(data);
}

// 发一条带标记的采集命令，一次往返读取内存/磁盘/负载/运行时间
void MainWindow::requestStatusRefresh()
{
    if (!m_connected) {
        if (m_statusPanel)
            m_statusPanel->setLine(0, QStringLiteral("未连接"));
        return;
    }
    if (m_statusBusy || m_zmodem->active())
        return;                       // 正在采集/传输，别抢串口
    // 用户正在输入一行命令（还没回车）时不要采集：采集期间会吞掉板子回显，
    // 造成“敲了 dev 只显示 de”的丢字符错觉。等这一行回车后再采。
    if (!m_inputBuf.isEmpty()) {
        if (m_statusPanel)
            m_statusPanel->setHint(QStringLiteral("正在输入命令，回车后再刷新（避免吞掉回显）"));
        return;
    }
    m_statusBusy = true;
    m_statusBuf.clear();
    m_statusQuiet.start();            // 450ms 静默判完成
    m_statusHard.start();             // 2.5s 硬超时兜底
    if (m_statusPanel)
        m_statusPanel->setHint(QStringLiteral("读取中…"));
    const QByteArray cmd =
        "echo @@@S@@@; head -3 /proc/meminfo; echo @@@D@@@; df -h /; "
        "echo @@@L@@@; cat /proc/loadavg; echo @@@U@@@; cat /proc/uptime; echo @@@E@@@\r";
    sendRaw(cmd);
}

// 解析采集回包：命令回显在前、真实输出在后，用 lastIndexOf 定位真实输出段
void MainWindow::parseStatus(const QByteArray &buf)
{
    auto seg = [&buf](const QByteArray &a, const QByteArray &b) -> QByteArray {
        const int ia = buf.lastIndexOf(a);
        if (ia < 0)
            return QByteArray();
        const int start = ia + a.size();
        const int ib = buf.indexOf(b, start);
        return (ib < 0) ? buf.mid(start) : buf.mid(start, ib - start);
    };

    const QByteArray memBlk = seg("@@@S@@@", "@@@D@@@");
    const QByteArray dfBlk  = seg("@@@D@@@", "@@@L@@@");
    const QByteArray ldBlk  = seg("@@@L@@@", "@@@U@@@");
    const QByteArray upBlk  = seg("@@@U@@@", "@@@E@@@");

    // 内存
    QString memText = QStringLiteral("—");
    {
        qulonglong total = 0, avail = 0, freeMem = 0;
        for (const QByteArray &ln : memBlk.split('\n')) {
            const QByteArray t = ln.trimmed();
            if (t.startsWith("MemTotal:"))
                total = t.mid(9).trimmed().split(' ').value(0).toULongLong();
            else if (t.startsWith("MemAvailable:"))
                avail = t.mid(13).trimmed().split(' ').value(0).toULongLong();
            else if (t.startsWith("MemFree:"))
                freeMem = t.mid(8).trimmed().split(' ').value(0).toULongLong();
        }
        if (total > 0) {
            const qulonglong canUse = (avail > 0 ? avail : freeMem);
            const int pct = int(100.0 * double(total - canUse) / double(total) + 0.5);
            memText = QStringLiteral("已用 %1%（可用 %2MB / 共 %3MB）")
                          .arg(pct).arg(canUse / 1024).arg(total / 1024);
        }
    }
    // 磁盘
    QString diskText = QStringLiteral("—");
    for (const QString &ln : QString::fromUtf8(dfBlk).split('\n', Qt::SkipEmptyParts)) {
        const QString s = ln.trimmed();
        if (s.startsWith(QLatin1Char('/')) || s.contains(QStringLiteral("/dev"))) {
            const QStringList cols = s.split(QRegularExpression(QStringLiteral("\\s+")),
                                             Qt::SkipEmptyParts);
            if (cols.size() >= 5) {
                diskText = QStringLiteral("已用 %1").arg(cols.at(4));
                break;
            }
        }
    }
    // 负载 + 进程
    QString loadText = QStringLiteral("—"), procText = QStringLiteral("—");
    {
        const QStringList cols = QString::fromUtf8(ldBlk).trimmed()
                                     .split(QRegularExpression(QStringLiteral("\\s+")),
                                            Qt::SkipEmptyParts);
        if (cols.size() >= 3)
            loadText = QStringLiteral("%1 / %2 / %3").arg(cols.at(0), cols.at(1), cols.at(2));
        if (cols.size() >= 4) {
            const QStringList p = cols.at(3).split(QLatin1Char('/'));
            if (p.size() == 2)
                procText = QStringLiteral("运行 %1 / 共 %2").arg(p.at(0), p.at(1));
        }
    }
    // 运行时间
    QString upText = QStringLiteral("—");
    {
        const QStringList cols = QString::fromUtf8(upBlk).trimmed()
                                     .split(QRegularExpression(QStringLiteral("\\s+")),
                                            Qt::SkipEmptyParts);
        if (!cols.isEmpty()) {
            const qulonglong sec = qulonglong(cols.at(0).toDouble());
            const qulonglong d = sec / 86400, h = (sec % 86400) / 3600, m = (sec % 3600) / 60;
            upText = (d > 0)
                ? QStringLiteral("%1天 %2:%3").arg(d)
                      .arg(h, 2, 10, QLatin1Char('0')).arg(m, 2, 10, QLatin1Char('0'))
                : QStringLiteral("%1:%2")
                      .arg(h, 2, 10, QLatin1Char('0')).arg(m, 2, 10, QLatin1Char('0'));
        }
    }

    if (!m_statusPanel)
        return;
    m_statusPanel->setLine(0, QStringLiteral("已连接：%1").arg(
        m_protoBox->currentIndex() == 0 ? m_serial->portName() : m_telnet->host()));
    m_statusPanel->setLine(1, memText);
    m_statusPanel->setLine(2, diskText);
    m_statusPanel->setLine(3, loadText);
    m_statusPanel->setLine(4, procText);
    m_statusPanel->setLine(5, upText);
    m_statusPanel->setHint(
        !memBlk.isEmpty()
            ? QStringLiteral("更新于 %1").arg(QTime::currentTime().toString(QStringLiteral("HH:mm:ss")))
            : QStringLiteral("没读到 /proc（板子可能停在 U-Boot、没进 Linux；重启等出现 [root@…]# 再试）"));
}

void MainWindow::onError(const QString &msg)
{
    statusBar()->showMessage(msg, 5000);
    // 相同错误 3 秒内不重复刷屏（串口被占用时连点不会刷满屏）
    if (msg == m_lastErrMsg && m_lastErrTime.isValid() && m_lastErrTime.elapsed() < 3000)
        return;
    m_lastErrMsg = msg;
    m_lastErrTime.start();
    appendSysLine(QStringLiteral("[错误] ") + msg);
}

void MainWindow::appendSysLine(const QString &msg)
{
    m_terminal->feed(("\r\n" + msg + "\r\n").toUtf8());
}

void MainWindow::saveLog()
{
    const QString file = QFileDialog::getSaveFileName(
        this, QStringLiteral("保存终端日志"), QString(),
        QStringLiteral("文本文件 (*.txt);;日志 (*.log)"));
    if (file.isEmpty())
        return;
    QFile f(file);
    if (f.open(QIODevice::WriteOnly | QIODevice::Text)) {
        const QString content = m_terminal->plainTextContent();
        f.write(content.toUtf8());
        statusBar()->showMessage(QStringLiteral("日志已保存：%1").arg(file), 5000);
    }
}

void MainWindow::closeEvent(QCloseEvent *e)
{
    m_serial->close();
    m_telnet->close();
    e->accept();
}
