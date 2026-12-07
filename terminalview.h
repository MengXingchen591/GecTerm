#pragma once
// 终端视图：QPlainTextEdit + 轻量 ANSI/VT100 子集解析
// 支持：SGR 颜色（8 色+加粗）、\r\n、\r 覆盖行、退格覆盖、
//       CSI 2J 清屏、CSI H/A/B/C/D/G/K 光标与行操作、行列限制
#include <QPlainTextEdit>
#include <QStringDecoder>
#include <QTextCharFormat>
#include <QTimer>

class TerminalView : public QPlainTextEdit
{
    Q_OBJECT
public:
    explicit TerminalView(QWidget *parent = nullptr);

    void setHexDisplay(bool on) { m_hex = on; }
    bool hexDisplay() const { return m_hex; }
    void setMaxBlocks(int n) { m_maxBlocks = n; }
    void setInsets(int top, int bottom);      // 浮动栏高度，滚动时光标避开

    QString plainTextContent() const;     // 导出日志用

private slots:
    void flushPending();

public slots:
    void feed(const QByteArray &data);    // 收到远端数据
    void clearTerminal();

signals:
    void keyPressed(const QByteArray &seq);  // 终端模式：键盘序列交给外层发送
    void mouseSelected();                    // 有选择/滚动操作时退出"跟随"模式

protected:
    void keyPressEvent(QKeyEvent *e) override;
    void resizeEvent(QResizeEvent *e) override;
    void focusInEvent(QFocusEvent *e) override;
    void focusOutEvent(QFocusEvent *e) override;
    void paintEvent(QPaintEvent *e) override;

private:
    // ANSI 状态机（输入已是 UTF-8 解码后的字符串）
    void handleAnsi(const QString &s);
    void printText(const QString &text);
    void newLine();
    void carriageReturn();
    void backspace();
    void clearScreen();
    void processCsi(const QString &params, QChar final);
    void applySgr(const QStringList &params);
    void trimBlocks();
    void moveCursorUp(int n);
    void moveCursorDown(int n);
    void moveCursorLeft(int n);
    void moveCursorRight(int n);
    void cursorToColumn(int col);         // 0 基
    void deleteToLineEnd();
    void updateCursorOverlay();           // 块状光标跟随输入位置
    void ensureCursorVisibleSafe();       // 滚动时光标避开浮动栏
    void rebuildBackdrop();               // 高斯模糊背景缓存（尺寸变化时重建）

    bool m_hex = false;
    int m_maxBlocks = 2000;
    int m_insetTop = 0, m_insetBottom = 0;

    QString m_ansiBuf;                    // 不完整转义序列缓冲（已解码）
    QStringDecoder m_decoder{QStringDecoder::Utf8};   // 板子输出 UTF-8 增量解码
    bool m_pendingCR = false;             // \r 后下一字符覆盖整行
    int m_pendingBS = 0;                  // 退格次数，打印时覆盖
    QTextCharFormat m_fmt;                // 当前字符格式

    QWidget *m_cursorOverlay = nullptr;   // 自绘块状光标
    QTimer m_blinkTimer;
    bool m_blinkOn = true;
    QTimer m_flushTimer;                  // 刷屏节流：30ms 合并一帧
    QByteArray m_pendingData;

    QPixmap m_backdrop;                   // 高斯模糊背景（柔光斑，非图标）
    QSize m_backdropSize;
    QTimer m_backdropTimer;               // 尺寸变化后延迟重建，避免拖拽窗口时卡顿
};
