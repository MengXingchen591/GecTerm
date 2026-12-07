// 离线复现：退格相关 bug（清屏 / 删不干净 / 不跨行）
// 真实终端行编辑的擦除回显 = "\b 空格 \b"（BS SP BS）
#include <QApplication>
#include <QTimer>
#include <cstdio>
#include "terminalview.h"

static int g_fail = 0;
#define CHECK(cond, msg) do { \
    if (cond) std::printf("  [PASS] %s\n", msg); \
    else { std::printf("  [FAIL] %s\n", msg); ++g_fail; } \
} while (0)

static void pump(TerminalView &tv)      // 手动推进 30ms 节流
{
    QMetaObject::invokeMethod(&tv, "flushPending", Qt::DirectConnection);
    QApplication::processEvents();
}

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    TerminalView tv;
    tv.show();

    const QString prompt = QStringLiteral("[root@GEC6818 /]# ");
    QApplication::processEvents();
    QString t;
    tv.feed("\x1b[2J\x1b[H");
    pump(tv);

    // 场景 A：提示符 + 输入 + 按一次退格（板子回 "\b \b"）→ 真删 1 个字符，不留空格
    tv.feed(prompt.toUtf8());
    tv.feed("hais bux");
    tv.feed("\b \b");
    pump(tv);
    std::printf("== 场景 A：一次退格 ==\n");
    t = tv.toPlainText();
    std::printf("  文档内容: [%s]\n", t.toLocal8Bit().constData());
    CHECK(t.contains(QStringLiteral("hais bu")) && !t.contains(QStringLiteral("hais bux")),
          "一次退格真删掉 x（不再留空格）");

    // 场景 B：连按 5 次退格 → 删掉 u b 空格 s i，剩 "ha"
    for (int i = 0; i < 5; ++i) tv.feed("\b \b");
    pump(tv);
    t = tv.toPlainText();
    std::printf("== 场景 B：连按 5 次退格 ==\n");
    std::printf("  文档内容: [%s]\n", t.toLocal8Bit().constData());
    CHECK(t.contains(QStringLiteral("]# ha")) && !t.contains(QStringLiteral("hais")),
          "5 次退格逐步删掉 5 个字符（不是越删越乱）");

    // 场景 C：多行时退格只删当前行，上一行不能动
    tv.feed("\x1b[2J\x1b[H");
    pump(tv);
    tv.feed((prompt + QStringLiteral("first-line\r\n")).toUtf8());
    tv.feed((prompt + QStringLiteral("ab")).toUtf8());
    pump(tv);
    for (int i = 0; i < 2; ++i) tv.feed("\b \b");   // 只退输入 "ab" 两字符
    pump(tv);
    t = tv.toPlainText();
    std::printf("== 场景 C：多行不跨行 ==\n");
    std::printf("  文档内容: [%s]\n", t.toLocal8Bit().constData());
    CHECK(t.contains(QStringLiteral("first-line")), "退格不影响上一行");
    CHECK(t.contains(QStringLiteral("]# ")) && !t.contains(QStringLiteral("]# ab")),
          "当前行输入被删干净");

    // 场景 D：退格后继续输入正常
    tv.feed("cd /dev\r\n");
    pump(tv);
    t = tv.toPlainText();
    std::printf("== 场景 D：退格后新输出 ==\n");
    std::printf("  文档内容: [%s]\n", t.toLocal8Bit().constData());
    CHECK(t.contains(QStringLiteral("cd /dev")), "退格后继续输入正常显示");

    // 场景 E：板子行编辑器真实擦除 = "\b \b" + ESC[J（ED0 擦到屏尾）
    tv.feed("\x1b[2J\x1b[H");
    pump(tv);
    tv.feed((prompt + QStringLiteral("hais bux")).toUtf8());
    pump(tv);
    tv.feed("\b \b\x1b[J");
    pump(tv);
    t = tv.toPlainText();
    std::printf("== 场景 E：退格 + ESC[J 重绘 ==\n");
    std::printf("  文档内容: [%s]\n", t.toLocal8Bit().constData());
    CHECK(t.contains(QStringLiteral("hais bu")), "ESC[J 只擦光标右侧，历史和当前行还在");

    // 场景 F：ESC[2J 真全屏清除仍有效
    tv.feed("\x1b[2J\x1b[H");
    pump(tv);
    tv.feed("fresh");
    pump(tv);
    t = tv.toPlainText();
    CHECK(t.contains(QStringLiteral("fresh")), "ESC[2J 清屏后正常输入");

    // 场景 G：复现用户 bug —— 敲一长串（"一堆代码"）后连续退格，必须删干净、不留残字
    tv.feed("\x1b[2J\x1b[H");
    pump(tv);
    const QString line = QStringLiteral("cp -v *.bmp /mywork/");   // 20 个字符
    tv.feed(prompt.toUtf8());
    tv.feed(line.toUtf8());
    pump(tv);
    for (int i = 0; i < line.size(); ++i)
        tv.feed("\b \b");
    pump(tv);
    t = tv.toPlainText();
    std::printf("== 场景 G：长串退格删干净（用户 bug 复现）==\n");
    std::printf("  文档内容: [%s]\n", t.toLocal8Bit().constData());
    CHECK(t.contains(prompt), "长串退格后提示符完好");
    CHECK(!t.contains(QStringLiteral("cp -v")), "一长串代码被完整删干净（不再残留）");

    std::printf(g_fail ? "\n存在失败 ✘（%d 项）\n" : "\n全部通过 ✔\n", g_fail);
    return g_fail ? 1 : 0;
}
