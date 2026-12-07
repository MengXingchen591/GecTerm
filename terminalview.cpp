#include "terminalview.h"

#include <QKeyEvent>
#include <QApplication>
#include <QClipboard>
#include <QTextBlock>
#include <QTextCursor>
#include <QPainter>
#include <QRadialGradient>
#include <QRegularExpression>
#include <QScrollBar>

namespace {
// ANSI 16 色（0-7 普通，8-15 加粗亮色）
const QColor kAnsiColors[16] = {
    QColor(0x00,0x00,0x00), QColor(0xcd,0x31,0x31), QColor(0x00,0xfa,0x00),
    QColor(0xfa,0xfa,0x00), QColor(0x5c,0x9d,0xff), QColor(0xf2,0x6f,0xf2),
    QColor(0x00,0xfa,0xfa), QColor(0xe5,0xe5,0xe5),
    QColor(0x7f,0x7f,0x7f), QColor(0xff,0x6b,0x6b), QColor(0x4e,0xff,0x4e),
    QColor(0xff,0xff,0x6b), QColor(0x8c,0xb4,0xff), QColor(0xff,0x8c,0xff),
    QColor(0x6b,0xff,0xff), QColor(0xff,0xff,0xff),
};
const QColor kBg(0x00,0x00,0x00,0);          // 文档底色全透明：让下层模糊背景透出
const QColor kBgW(0,0,0,0);                  // viewport 不额外压暗，底色由模糊背景自带
const QColor kFg(0xd4,0xd4,0xd4);
}  // namespace

TerminalView::TerminalView(QWidget *parent)
    : QPlainTextEdit(parent)
{
    setReadOnly(true);
    setUndoRedoEnabled(false);
    setLineWrapMode(QPlainTextEdit::WidgetWidth);
    setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOn);

    QFont f(QStringLiteral("Consolas"));
    f.setStyleHint(QFont::Monospace);
    f.setPointSize(11);
    f.setFixedPitch(true);
    setFont(f);

    QPalette pal = palette();
    // 底色半透：露出下面自绘的高斯模糊背景（Base 太实会把模糊层完全盖住）
    pal.setColor(QPalette::Base, kBg);
    pal.setColor(QPalette::Window, kBgW);
    pal.setColor(QPalette::Text, kFg);
    setPalette(pal);
    viewport()->setAutoFillBackground(false);

    // 圆角描边（毛玻璃主题下与窗口呼应）；底色全交给我们自绘的模糊背景
    setObjectName(QStringLiteral("termView"));
    setStyleSheet(QStringLiteral(
        "#termView{ background: transparent; border:1px solid rgba(255,255,255,26);"
        " border-radius:8px; padding:6px; }"));

    m_fmt.setForeground(QBrush(kFg));

    setContextMenuPolicy(Qt::CustomContextMenu);

    // ---- 自绘块状光标（隐藏原生细线光标） ----
    setCursorWidth(0);
    m_cursorOverlay = new QWidget(viewport());
    m_cursorOverlay->setStyleSheet(QStringLiteral(
        "background: rgba(0,235,180,120); border-radius: 2px;"));
    m_cursorOverlay->setAttribute(Qt::WA_TransparentForMouseEvents);
    m_cursorOverlay->hide();

    connect(&m_blinkTimer, &QTimer::timeout, this, [this]() {
        m_blinkOn = !m_blinkOn;
        m_cursorOverlay->setVisible(m_blinkOn && hasFocus()
                                    && !textCursor().hasSelection());
    });
    m_blinkTimer.setInterval(530);
    m_blinkTimer.start();

    connect(this, &QPlainTextEdit::textChanged, this, &TerminalView::updateCursorOverlay);
    connect(verticalScrollBar(), &QScrollBar::valueChanged,
            this, [this](int) { updateCursorOverlay(); });

    connect(&m_flushTimer, &QTimer::timeout, this, &TerminalView::flushPending);
    m_flushTimer.setSingleShot(true);

    // 模糊背景：尺寸变完 120ms 再重算，拖拽窗口过程中不跑重活
    m_backdropTimer.setSingleShot(true);
    m_backdropTimer.setInterval(120);
    connect(&m_backdropTimer, &QTimer::timeout, this, &TerminalView::rebuildBackdrop);
}

QString TerminalView::plainTextContent() const
{
    return toPlainText();
}

void TerminalView::clearTerminal()
{
    clear();
    m_ansiBuf.clear();
    m_decoder = QStringDecoder(QStringDecoder::Utf8);   // 重置解码状态
    m_pendingCR = false;
    m_pendingBS = 0;
    m_fmt.setForeground(QBrush(kFg));
}

// ---------- 数据入口 ----------

void TerminalView::feed(const QByteArray &data)
{
    // 节流：高速日志刷屏时合并 30ms 内的数据一次渲染，滚动条不抖
    m_pendingData += data;
    if (!m_flushTimer.isActive())
        m_flushTimer.start(30);
}

void TerminalView::flushPending()
{
    if (m_pendingData.isEmpty())
        return;
    const QByteArray data = m_pendingData;
    m_pendingData.clear();

    if (m_hex) {
        // HEX 显示模式：不做任何解析
        QString s;
        s.reserve(data.size() * 3);
        static const char *hexDigits = "0123456789ABCDEF";
        for (unsigned char c : data) {
            s += QLatin1Char(hexDigits[c >> 4]);
            s += QLatin1Char(hexDigits[c & 0xF]);
            s += QLatin1Char(' ');
        }
        QTextCursor cur = textCursor();
        cur.movePosition(QTextCursor::End);
        cur.setCharFormat(m_fmt);
        cur.insertText(s);
        setTextCursor(cur);
        trimBlocks();
        ensureCursorVisibleSafe();
        return;
    }

    handleAnsi(m_decoder.decode(data));
    trimBlocks();
}

// 处理混合了可打印文本与 ESC 序列的字符串（UTF-8 已解码，中文正常显示）
void TerminalView::handleAnsi(const QString &chunk)
{
    m_ansiBuf += chunk;
    QString text;
    int i = 0;
    const int n = m_ansiBuf.size();

    while (i < n) {
        const QChar qc = m_ansiBuf.at(i);
        const ushort c = qc.unicode();

        if (c == 0x1B) {   // ESC
            if (!text.isEmpty()) { printText(text); text.clear(); }
            // 需要至少 ESC + 1 字符
            if (i + 1 >= n) break;                       // 序列不完整
            const QChar next = m_ansiBuf.at(i + 1);
            if (next == QLatin1Char('[')) {               // CSI
                int j = i + 2;
                // 参数字节 0x30-0x3F，中间字节 0x20-0x2F，终结 0x40-0x7E
                while (j < n) {
                    const ushort b = m_ansiBuf.at(j).unicode();
                    if (b >= 0x40 && b <= 0x7E) break;
                    ++j;
                }
                if (j >= n) break;                        // 不完整，等下批
                const QString params = m_ansiBuf.mid(i + 2, j - i - 2);
                processCsi(params, m_ansiBuf.at(j));
                i = j + 1;
            } else if (next == QLatin1Char(']')) {        // OSC（如标题设置）：丢弃到 BEL 或 ST 转义
                int j = i + 2;
                while (j < n) {
                    const ushort b = m_ansiBuf.at(j).unicode();
                    if (b == 0x07) { ++j; break; }
                    if (b == 0x1B && j + 1 < n && m_ansiBuf.at(j+1) == QLatin1Char('\\')) { j += 2; break; }
                    ++j;
                }
                if (j >= n) break;                        // 不完整
                i = j;
            } else {                                      // 其他 ESC 序列：吃 2 字符
                i += 2;
            }
            continue;
        }

        switch (c) {
        case u'\r':
            if (!text.isEmpty()) { printText(text); text.clear(); }
            carriageReturn();
            ++i;
            break;
        case u'\n':
            if (!text.isEmpty()) { printText(text); text.clear(); }
            newLine();
            ++i;
            break;
        case u'\b':
            if (!text.isEmpty()) { printText(text); text.clear(); }
            // 行编辑的擦除序列是 "\b 空格 \b"（BS SP BS）。
            // 遇到 "\b 空格" 就直接真删光标左侧 1 个字符，并吞掉后面的收尾 \b，
            // 这样每次退格只删 1 个、不会把 BS 累加成 2、3… 导致越删越乱、有些字删不掉。
            // 只有"纯 \b"（后面不是空格）才是左移光标、等字符覆盖。
            if (i + 1 < n && m_ansiBuf.at(i + 1) == QLatin1Char(' ')) {
                QTextCursor cur = textCursor();
                cur.movePosition(QTextCursor::End);
                if (!cur.atBlockStart()) {
                    cur.movePosition(QTextCursor::Left);
                    cur.deleteChar();
                    setTextCursor(cur);
                    ensureCursorVisibleSafe();
                }
                i += 2;                                    // 跳过 \b 和空格
                if (i < n && m_ansiBuf.at(i) == QChar(u'\b'))
                    ++i;                                   // 跳过收尾 \b
            } else {
                backspace();
                ++i;
            }
            break;
        case u'\t':
            text += QLatin1String("    ");
            ++i;
            break;
        case 0x07: case 0x00:
            ++i;                                          // 响铃/NUL 忽略
            break;
        default:
            if (c < 0x20 || c == 0x7F) { ++i; break; }    // 其余控制字符忽略
            text += qc;                                   // 中文等多字节字符直接可用
            ++i;
            break;
        }
    }

    if (!text.isEmpty())
        printText(text);

    // 保留不完整的转义序列尾巴
    if (i < n)
        m_ansiBuf = m_ansiBuf.mid(i);
    else
        m_ansiBuf.clear();
}

// ---------- 打印与光标 ----------

void TerminalView::printText(const QString &text)
{
    QTextCursor cur = textCursor();
    cur.setCharFormat(m_fmt);

    if (m_pendingCR) {
        // \r 覆盖：删掉当前行内容再打印
        cur.movePosition(QTextCursor::End);
        cur.movePosition(QTextCursor::StartOfBlock, QTextCursor::KeepAnchor);
        cur.removeSelectedText();
        m_pendingCR = false;
        cur.insertText(text);
        setTextCursor(cur);
        ensureCursorVisibleSafe();
        return;
    }
    if (m_pendingBS > 0) {
        // 终端语义：\b 只把光标左移（不删字符），随后打印的字符"覆盖"原位置。
        // busybox ash 行编辑的 "\b空格\b" 擦除、ANSI 左移后重绘都靠这个。
        // 旧实现用 deletePreviousChar 且无上限，删到行首会把换行符也删掉
        // （跨行合并继续删）——长按退格能把整屏内容删空！
        cur.movePosition(QTextCursor::End);
        for (int k = 0; k < m_pendingBS && !cur.atBlockStart(); ++k)
            cur.movePosition(QTextCursor::Left);
        m_pendingBS = 0;
        // 覆盖打印：删掉光标右侧将被覆盖的字符（不超当前行），再插入新内容
        const int inBlock = cur.positionInBlock();
        const int blockLen = cur.block().length() - 1;      // 不含块尾换行
        const int toErase = qMin(text.length(), qMax(0, blockLen - inBlock));
        if (toErase > 0) {
            QTextCursor cov = cur;
            cov.movePosition(QTextCursor::Right, QTextCursor::KeepAnchor, toErase);
            cov.setCharFormat(m_fmt);
            cov.removeSelectedText();
        }
        cur.insertText(text);
        setTextCursor(cur);
        ensureCursorVisibleSafe();
        return;
    }

    cur.movePosition(QTextCursor::End);
    cur.setCharFormat(m_fmt);
    cur.insertText(text);

    setTextCursor(cur);
    ensureCursorVisibleSafe();
}

void TerminalView::newLine()
{
    if (m_pendingCR)   // \r\n：先回行首再换行，不覆盖
        m_pendingCR = false;
    m_pendingBS = 0;

    QTextCursor cur = textCursor();
    cur.movePosition(QTextCursor::End);
    cur.insertBlock();
    setTextCursor(cur);
    ensureCursorVisibleSafe();
}

void TerminalView::carriageReturn()
{
    m_pendingCR = true;   // 延迟到下一个可打印字符
}

void TerminalView::backspace()
{
    ++m_pendingBS;
}

void TerminalView::clearScreen()
{
    clear();
    m_fmt.setForeground(QBrush(kFg));
}

void TerminalView::moveCursorUp(int n)
{
    QTextCursor cur = textCursor();
    cur.movePosition(QTextCursor::End);
    cur.movePosition(QTextCursor::Up, QTextCursor::MoveAnchor, qMax(1, n));
    setTextCursor(cur);
}

void TerminalView::moveCursorDown(int n)
{
    QTextCursor cur = textCursor();
    cur.movePosition(QTextCursor::Down, QTextCursor::MoveAnchor, qMax(1, n));
    setTextCursor(cur);
}

void TerminalView::moveCursorLeft(int n)
{
    m_pendingBS += qMax(1, n);
}

void TerminalView::moveCursorRight(int n)
{
    QTextCursor cur = textCursor();
    cur.movePosition(QTextCursor::Right, QTextCursor::MoveAnchor, qMax(1, n));
    setTextCursor(cur);
}

void TerminalView::cursorToColumn(int col)
{
    QTextCursor cur = textCursor();
    cur.movePosition(QTextCursor::End);
    cur.movePosition(QTextCursor::StartOfBlock);
    const int blockLen = cur.block().length() - 1;
    const int target = qBound(0, col, qMax(0, blockLen));
    cur.movePosition(QTextCursor::Right, QTextCursor::MoveAnchor, target);
    setTextCursor(cur);
}

void TerminalView::deleteToLineEnd()
{
    QTextCursor cur = textCursor();
    cur.movePosition(QTextCursor::End);
    cur.movePosition(QTextCursor::EndOfBlock, QTextCursor::KeepAnchor);
    cur.removeSelectedText();
    setTextCursor(cur);
}

void TerminalView::processCsi(const QString &params, QChar final)
{
    QStringList parts = params.split(QLatin1Char(';'));
    // 去掉 '?' 等前缀（私有模式）
    if (!parts.isEmpty()) {
        static const QRegularExpression bad("[^0-9;]");
        if (params.contains(bad) && final != QLatin1Char('m') && final != QLatin1Char('J')
            && final != QLatin1Char('K') && final != QLatin1Char('h') && final != QLatin1Char('l'))
            return;
        if (final == QLatin1Char('h') || final == QLatin1Char('l'))
            return;                                   // 私有模式忽略
    }

    bool okNum = false;
    if (final == QLatin1Char('m')) {
        applySgr(parts);
        return;
    }
    if (final == QLatin1Char('J')) {
        // 注意：无参数的 ESC[J 按标准就是 ED 0（从光标擦到屏尾），
        // 板子行编辑器发的正是无参数形式——绝不能当全屏清除！
        int mode = 0;
        bool okNum = true;
        if (!params.isEmpty())
            mode = parts.value(0).toInt(&okNum);
        if (!okNum || mode == 2 || mode == 3) {
            clearScreen();                        // 明确要求全清（2J/3J）
        } else if (mode == 0) {
            // ED0 = 只从【光标】擦到屏幕末尾，不是清全屏！
            // 板子行编辑器删字符后的重绘就是 "\b \b" + 剩余内容 + ESC[J，
            // 旧实现把 ED0 做成 clearScreen() → 一按退格整个屏幕被清空
            QTextCursor cur = textCursor();
            cur.movePosition(QTextCursor::End);
            // 先消化挂起的退格（光标左移），再从光标处删到文档末尾
            for (int k = 0; k < m_pendingBS && !cur.atBlockStart(); ++k)
                cur.movePosition(QTextCursor::Left);
            m_pendingBS = 0;
            m_pendingCR = false;
            cur.movePosition(QTextCursor::End, QTextCursor::KeepAnchor);
            cur.removeSelectedText();
            setTextCursor(cur);
        }
        // mode 1（从屏首擦到光标）极少见，忽略
        return;
    }
    if (final == QLatin1Char('K')) {
        const int mode = params.isEmpty() ? 0 : parts.value(0).toInt();
        if (mode == 0)
            deleteToLineEnd();
        return;
    }
    if (final == QLatin1Char('H') || final == QLatin1Char('f')) {
        cursorToColumn(parts.value(1).isEmpty() ? 0 : parts.value(1).toInt() - 1);
        return;
    }
    if (final == QLatin1Char('G')) {
        cursorToColumn((params.isEmpty() ? 1 : parts.value(0).toInt()) - 1);
        return;
    }
    if (final == QLatin1Char('A')) { moveCursorUp(params.isEmpty() ? 1 : parts.value(0).toInt()); return; }
    if (final == QLatin1Char('B')) { moveCursorDown(params.isEmpty() ? 1 : parts.value(0).toInt()); return; }
    if (final == QLatin1Char('C')) { moveCursorRight(params.isEmpty() ? 1 : parts.value(0).toInt()); return; }
    if (final == QLatin1Char('D')) { moveCursorLeft(params.isEmpty() ? 1 : parts.value(0).toInt()); return; }
    // 其余（d、滚动等）忽略
}

void TerminalView::applySgr(const QStringList &params)
{
    if (params.isEmpty()) {
        m_fmt = QTextCharFormat();
        m_fmt.setForeground(QBrush(kFg));
        return;
    }
    for (const QString &p : params) {
        bool ok = false;
        int code = p.toInt(&ok);
        if (!ok) code = 0;
        if (code == 0) {
            m_fmt = QTextCharFormat();
            m_fmt.setForeground(QBrush(kFg));
        } else if (code >= 30 && code <= 37) {
            m_fmt.setForeground(QBrush(kAnsiColors[code - 30]));
        } else if (code >= 90 && code <= 97) {
            m_fmt.setForeground(QBrush(kAnsiColors[code - 90 + 8]));
        } else if (code == 39) {
            m_fmt.setForeground(QBrush(kFg));
        } else if (code >= 40 && code <= 47) {
            m_fmt.setBackground(QBrush(kAnsiColors[code - 40]));
        } else if (code >= 100 && code <= 107) {
            m_fmt.setBackground(QBrush(kAnsiColors[code - 100 + 8]));
        } else if (code == 49) {
            m_fmt.clearBackground();
        }
        // 1(粗体)/7(反显) 等忽略
    }
}

void TerminalView::trimBlocks()
{
    // 攒到超限 10% 才一次裁剪，避免高速刷屏时滚动条频繁跳动
    const int total = blockCount();
    const int limit = m_maxBlocks + m_maxBlocks / 10;
    if (total <= limit)
        return;
    const int remove = total - m_maxBlocks;
    QScrollBar *v = verticalScrollBar();
    const int before = v->value();
    QTextCursor cur(document());
    cur.movePosition(QTextCursor::Start);
    cur.movePosition(QTextCursor::NextBlock, QTextCursor::KeepAnchor, remove);
    cur.removeSelectedText();
    // 删除头部块后内容整体上移，滚动值同步回退，手柄不再跳
    v->setValue(qMax(0, before - remove));
}

// ---------- 浮动栏避让与水印 ----------

void TerminalView::setInsets(int top, int bottom)
{
    m_insetTop = top;
    m_insetBottom = bottom;
    // 文本区固定避让浮动栏：文字永远不会滚进栏下面（用户可点到任意行）
    setViewportMargins(0, top, 0, bottom);
    ensureCursorVisibleSafe();
}

void TerminalView::ensureCursorVisibleSafe()
{
    ensureCursorVisible();
    if (m_insetTop <= 0 && m_insetBottom <= 0)
        return;
    // 两遍式：滚动后 cursorRect 变化，再校一次，保证光标行完全避开浮动栏
    QScrollBar *v = verticalScrollBar();
    for (int pass = 0; pass < 2; ++pass) {
        const QRect r = cursorRect();
        if (r.top() < m_insetTop) {
            v->setValue(v->value() + r.top() - m_insetTop);
        } else if (r.bottom() > viewport()->height() - m_insetBottom) {
            v->setValue(v->value() + r.bottom() - (viewport()->height() - m_insetBottom));
        }
    }
}

// ---------- 高斯模糊背景 ----------
//
// 做法：先在 1/8 的小画布上用径向渐变点出几团柔光（紫/青/靛蓝），
// 再对这张小图跑两趟盒式模糊（两次盒式 ≈ 一次高斯），最后平滑放大回视口尺寸。
// 在小图上模糊，代价是像素级的；放大时的双线性插值再额外抹平一次，
// 所以整块背景的过渡是连续渐变的，看不到任何边界或颗粒。
namespace {

// 3x3 盒式模糊（对小图跑，一维分离两趟）
void boxBlurSmall(QImage &img, int radius)
{
    if (radius < 1)
        return;
    const int w = img.width(), h = img.height();
    if (w < 3 || h < 3)
        return;

    auto runPass = [&](bool horizontal) {
        QImage src = img;
        const int lines = horizontal ? h : w;
        const int len   = horizontal ? w : h;
        for (int l = 0; l < lines; ++l) {
            for (int i = 0; i < len; ++i) {
                int r = 0, g = 0, b = 0, a = 0, n = 0;
                for (int d = -radius; d <= radius; ++d) {
                    const int j = qBound(0, i + d, len - 1);
                    const QRgb px = horizontal
                        ? reinterpret_cast<const QRgb *>(src.constScanLine(l))[j]
                        : reinterpret_cast<const QRgb *>(src.constScanLine(j))[l];
                    r += qRed(px); g += qGreen(px); b += qBlue(px); a += qAlpha(px);
                    ++n;
                }
                QRgb out = qRgba(r / n, g / n, b / n, a / n);
                if (horizontal)
                    reinterpret_cast<QRgb *>(img.scanLine(l))[i] = out;
                else
                    reinterpret_cast<QRgb *>(img.scanLine(i))[l] = out;
            }
        }
    };

    runPass(true);
    runPass(false);
    runPass(true);
    runPass(false);      // 两轮双向 = 近似高斯
}

}  // namespace

void TerminalView::rebuildBackdrop()
{
    const QSize vp = viewport()->size();
    if (vp.isEmpty())
        return;

    // 小画布：1/8 尺寸，光斑本身就极软
    const int sw = qMax(12, vp.width() / 8);
    const int sh = qMax(12, vp.height() / 8);

    QImage small(sw, sh, QImage::Format_ARGB32_Premultiplied);
    small.fill(QColor(20, 21, 26, 168));     // 深灰底：与顶栏/侧栏同档透明度，桌面模糊透得上来

    {
        QPainter p(&small);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(Qt::NoPen);

        auto blob = [&](qreal cx, qreal cy, qreal rad, const QColor &c) {
            QRadialGradient g(cx * sw, cy * sh, rad * sw);
            QColor c0 = c;
            QColor c1 = c; c1.setAlpha(0);
            g.setColorAt(0.0, c0);
            g.setColorAt(0.45, QColor(c0.red(), c0.green(), c0.blue(), c0.alpha() / 3));
            g.setColorAt(1.0, c1);
            p.setBrush(g);
            p.drawRect(0, 0, sw, sh);
        };

        // 半径大、浓度低：整块背景是"深灰里浮着一层极淡的光雾"，不抢文字
        blob(0.02, -0.10, 0.95, QColor(0x9B, 0x30, 0xD9, 44));   // 左上紫
        blob(1.02, 0.10, 0.80, QColor(0x00, 0xE4, 0xB4, 26));    // 右上青
        blob(0.45, 1.25, 0.95, QColor(0x3A, 0x4C, 0xC8, 34));    // 底部靛蓝
    }

    // 两趟盒式模糊 = 近似高斯
    boxBlurSmall(small, 3);
    boxBlurSmall(small, 2);

    // 平滑放大回视口，插值再抹平一次
    QImage big = small.scaled(vp, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);

    m_backdrop = QPixmap::fromImage(big);
    m_backdropSize = vp;
}

void TerminalView::paintEvent(QPaintEvent *e)
{
    // 先铺模糊背景，再让基类画文字（样式表底色透明，不遮背景）
    const QSize vp = viewport()->size();
    if (m_backdrop.isNull())
        rebuildBackdrop();
    if (!m_backdrop.isNull()) {
        QPainter p(viewport());
        p.setRenderHint(QPainter::SmoothPixmapTransform);
        if (m_backdropSize == vp)
            p.drawPixmap(0, 0, m_backdrop);
        else
            p.drawPixmap(QRect(QPoint(0, 0), vp), m_backdrop);   // 重建未跟上时先拉伸顶上
    }
    QPlainTextEdit::paintEvent(e);
}


// ---------- 块状光标 ----------

void TerminalView::updateCursorOverlay()
{
    if (!hasFocus() || textCursor().hasSelection() || !isVisible()) {
        m_cursorOverlay->hide();
        return;
    }
    // 光标恒显示在文档末尾 = 输入出现的位置
    QTextCursor endCur = textCursor();
    endCur.movePosition(QTextCursor::End);
    const QRect r = cursorRect(endCur);
    const int w = qMax(6, fontMetrics().horizontalAdvance(QLatin1Char('M')));
    m_cursorOverlay->setGeometry(r.x(), r.y() + 1, w, r.height() - 2);
    m_blinkOn = true;
    m_cursorOverlay->show();
    m_blinkTimer.start();     // 重置闪烁节拍
}

void TerminalView::resizeEvent(QResizeEvent *e)
{
    QPlainTextEdit::resizeEvent(e);
    m_backdropTimer.start();     // 延迟重建模糊背景
    updateCursorOverlay();
}

void TerminalView::focusInEvent(QFocusEvent *e)
{
    QPlainTextEdit::focusInEvent(e);
    updateCursorOverlay();
}

void TerminalView::focusOutEvent(QFocusEvent *e)
{
    QPlainTextEdit::focusOutEvent(e);
    m_cursorOverlay->hide();
}

// ---------- 键盘输入（终端模式） ----------

void TerminalView::keyPressEvent(QKeyEvent *e)
{
    const int key = e->key();
    const Qt::KeyboardModifiers mods = e->modifiers();

    // Ctrl+C：有选中文本 = 本地复制；无选中 = 发送 0x03 中断信号（终端惯例）
    if (key == Qt::Key_C && (mods & Qt::ControlModifier) && !(mods & Qt::ShiftModifier)) {
        if (textCursor().hasSelection()) {
            copy();
        } else {
            emit keyPressed(QByteArray(1, '\x03'));
        }
        return;
    }
    // Ctrl+V：把剪贴板内容作为输入发给板子（终端粘贴）
    if (key == Qt::Key_V && (mods & Qt::ControlModifier) && !(mods & Qt::ShiftModifier)) {
        const QString clip = QApplication::clipboard()->text();
        if (!clip.isEmpty())
            emit keyPressed(clip.toUtf8());
        return;
    }
    // Ctrl+Shift+C / Ctrl+Shift+V / Ctrl+Insert：本地剪贴板操作
    if (mods & Qt::ShiftModifier && (key == Qt::Key_C || key == Qt::Key_V)) {
        QPlainTextEdit::keyPressEvent(e);
        return;
    }
    if ((mods & Qt::ControlModifier) && key == Qt::Key_Insert) {
        QPlainTextEdit::keyPressEvent(e);
        return;
    }
    if (key == Qt::Key_PageUp || key == Qt::Key_PageDown) {
        QPlainTextEdit::keyPressEvent(e);
        return;
    }

    QByteArray seq;
    switch (key) {
    case Qt::Key_Return:
    case Qt::Key_Enter:
        seq = "\r";
        break;
    case Qt::Key_Backspace:
        seq = "\x7F";
        break;
    case Qt::Key_Tab:
        seq = "\t";
        break;
    case Qt::Key_Escape:
        seq = "\x1B";
        break;
    case Qt::Key_Up:    seq = "\x1B[A"; break;
    case Qt::Key_Down:  seq = "\x1B[B"; break;
    case Qt::Key_Right: seq = "\x1B[C"; break;
    case Qt::Key_Left:  seq = "\x1B[D"; break;
    case Qt::Key_Home:  seq = "\x1B[H"; break;
    case Qt::Key_End:   seq = "\x1B[F"; break;
    case Qt::Key_Delete: seq = "\x1B[3~"; break;
    default:
        if (mods & Qt::ControlModifier) {
            const int k = key;
            if (k >= Qt::Key_A && k <= Qt::Key_Z) {
                seq = QByteArray(1, static_cast<char>(k - Qt::Key_A + 1));
            } else if (k == Qt::Key_Space) {
                seq = QByteArray(1, '\0');
            } else if (k == Qt::Key_BracketLeft) {
                seq = "\x1B";
            } else if (k == Qt::Key_Backslash) {
                seq = "\x1C";
            } else {
                return;
            }
        } else if (!e->text().isEmpty()) {
            seq = e->text().toUtf8();
        } else {
            return;
        }
        break;
    }
    if (!seq.isEmpty())
        emit keyPressed(seq);
}
