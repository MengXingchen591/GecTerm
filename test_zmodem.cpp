// Zmodem 状态机自动化测试：模拟 rz 3.48 真实行为，喂真实格式帧驱动全流程
// 板子邀请帧直接取自用户实测 dump：**\x18B010000012f4ced\r\x8a\x11
//
// 重点覆盖「文件会不会被传坏」的四条路径：
//   A 正常全流程（内容逐块比对）
//   B 陈旧 ZACK（偏移对不上）不得让进度跳块
//   C ZEOF 之后 rz 回 ZRPOS（最后一块丢了）必须能补传，不能直接收尾
//   D 完成消息里带真实字节数 + CRC32，供板上核对
#include "zmodemsender.h"

#include <QApplication>
#include <QFile>
#include <QTemporaryDir>
#include <cstdio>

static int g_fail = 0;
#define CHECK(cond, msg) do { \
    if (cond) { std::printf("  [PASS] %s\n", msg); } \
    else { std::printf("  [FAIL] %s\n", qPrintable(QString(msg))); ++g_fail; } \
} while (0)

// 把偏移写成帧里的 4 字节（小端，低字节在前）
static QByteArray hexPos(quint32 v)
{
    static const char *h = "0123456789abcdef";
    QByteArray s;
    for (int i = 0; i < 4; ++i) {
        const quint32 b = (v >> (i * 8)) & 0xFF;
        s += h[(b >> 4) & 0xF];
        s += h[b & 0xF];
    }
    return s;
}

// 构造 hex 帧（模拟板子发出的帧，CRC 随意——接收端老版兼容不校验）
static QByteArray rzHexFrame(int type, quint32 pos)
{
    return QByteArray("**\x18" "B")
         + QByteArray::number(type, 16).rightJustified(2, '0')
         + hexPos(pos) + "0000" + "\r\x8a\x11";
}

static int countOf(const QByteArray &hay, const QByteArray &needle)
{
    int n = 0;
    int from = 0;
    for (;;) {
        const int i = hay.indexOf(needle, from);
        if (i < 0) break;
        ++n;
        from = i + 1;
    }
    return n;
}

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    QApplication::setApplicationName(QStringLiteral("GecTerm"));

    constexpr int FILESZ = 3000;   // 1024 + 1024 + 952，正好三块

    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("hello"));
    {
        QFile f(path);
        f.open(QIODevice::WriteOnly);
        for (int i = 0; i < FILESZ; ++i)
            f.putChar(static_cast<char>(i & 0xFF));
    }

    ZmodemSender z;
    QByteArray sent;
    bool popup = false, done = false, okFlag = false;
    QString doneMsg;
    QStringList statuses;

    QObject::connect(&z, &ZmodemSender::dataToSend,
                     [&](const QByteArray &d) { sent += d; });
    QObject::connect(&z, &ZmodemSender::zmodemRequested, [&] {
        popup = true;
        z.sendFile(path);         // 模拟用户在弹窗里选了文件
    });
    QObject::connect(&z, &ZmodemSender::statusChanged,
                     [&](const QString &s) { statuses << s; });
    QObject::connect(&z, &ZmodemSender::finished,
                     [&](bool ok, const QString &m) { done = true; okFlag = ok; doneMsg = m; });

    std::printf("== 步骤 1：板子敲 rz，发来真实邀请帧 ==\n");
    z.feed(QByteArray("rz\n\r") + rzHexFrame(1, 0));   // ZRINIT
    CHECK(popup, "检测到板子 rz 邀请，触发选文件弹窗");
    CHECK(sent.contains("**\x18" "B04"), "选完文件后发出 ZFILE 帧（04）");

    std::printf("== 步骤 2：板子接受 ZFILE，回 ZRPOS（开传信号） ==\n");
    const int posBefore = sent.size();
    z.feed(rzHexFrame(9, 0));   // ZRPOS 偏移 0
    CHECK(sent.size() > posBefore, "收到 ZRPOS 后开始发数据");

    std::printf("== 步骤 3：逐包 ZACK 确认 ==\n");
    // 先塞一个陈旧 ACK（偏移 0，此时本地已经在等 1024 那块）：
    // 旧实现会把它当成"第 2 块已确认" → 跳块 → 文件长度对、内容缺一段
    const int beforeStale = sent.size();
    z.feed(rzHexFrame(3, 0));
    CHECK(sent.size() == beforeStale, "陈旧 ZACK（偏移 0）被忽略，没有跳块");
    CHECK(statuses.join('|').contains(QStringLiteral("忽略一个对不上的确认")),
          "并给出了『忽略对不上的确认』提示");

    z.feed(rzHexFrame(3, 1024));   // 第 1 块到手
    CHECK(sent.size() > beforeStale, "正常 ZACK（1024）后才继续发第 2 块");
    z.feed(rzHexFrame(3, 2048));   // 第 2 块到手
    const int beforeZEOF = sent.size();
    z.feed(rzHexFrame(3, FILESZ));  // 第 3 块到手 → 该发 ZEOF
    CHECK(sent.size() > beforeZEOF, "数据发完后发出 ZEOF");

    // 校验完整内容确实被发出（子包数据转义还原后逐块比对）
    QByteArray rawSent;
    for (int i = 0; i < sent.size(); ++i) {
        if (static_cast<unsigned char>(sent.at(i)) == 0x18 && i + 1 < sent.size())
            rawSent += static_cast<char>(sent.at(i + 1) ^ 0x40), ++i;
        else
            rawSent += sent.at(i);
    }
    QFile src(path);
    src.open(QIODevice::ReadOnly);
    const QByteArray content = src.readAll();
    CHECK(rawSent.contains(content.mid(0, 1024)), "第 1 包 1024 字节完整");
    CHECK(rawSent.contains(content.mid(1024, 1024)), "第 2 包 1024 字节完整");
    CHECK(rawSent.contains(content.mid(2048)), "第 3 包 952 字节完整");

    std::printf("== 步骤 4：ZEOF 之后 rz 说最后一块没收到（ZRPOS 2048）==\n");
    const int beforeRetx = sent.size();
    z.feed(rzHexFrame(9, 2048));
    CHECK(sent.size() > beforeRetx, "AfterEOF 状态下收到 ZRPOS 仍能补传（旧版会直接吞掉）");
    CHECK(QByteArray(sent.mid(beforeRetx)).contains("\x2A\x18" "A\x0a"),
          "补传的确实是 ZDATA 数据帧而不是空转");
    z.feed(rzHexFrame(3, FILESZ));   // 补传的块到手
    CHECK(countOf(sent, QByteArray("\x2A\x18" "A\x0b")) >= 2, "补传后重新发出 ZEOF");

    std::printf("== 步骤 5：ZEOF 后板子回 ZRINIT，收尾握手 ==\n");
    z.feed(rzHexFrame(1, 0));   // ZRINIT
    CHECK(sent.contains("**\x18" "B08"), "发出 ZFIN 收尾帧（08）");

    std::printf("== 步骤 6：板子回 ZFIN，传输完成 ==\n");
    const int szBefore = sent.size();
    z.feed(rzHexFrame(8, 0));   // ZFIN
    CHECK(done && okFlag, "传输成功结束");
    CHECK(sent.size() > szBefore && sent.right(2) == QByteArray("OO"), "最后发送 OO 结束串");
    CHECK(doneMsg.contains(QString::number(FILESZ)), "完成消息里带上了真实字节数 3000");
    CHECK(doneMsg.contains(QStringLiteral("CRC32")), "完成消息里带上了 CRC32，便于板上核对");

    std::printf("== 步骤 7：偏移越界的 ZRPOS 不得把进度带跑 ==\n");
    // 串口噪声可能把帧解析成荒唐的偏移；接收端为兼容老版 rz 不做 CRC 校验，
    // 只能靠"偏移不能超过文件大小"这条兜底
    ZmodemSender z2;
    QByteArray sent2;
    bool done2 = false, ok2 = true;
    QStringList st2;
    QObject::connect(&z2, &ZmodemSender::dataToSend, [&](const QByteArray &d) { sent2 += d; });
    QObject::connect(&z2, &ZmodemSender::zmodemRequested, [&] { z2.sendFile(path); });
    QObject::connect(&z2, &ZmodemSender::statusChanged, [&](const QString &s) { st2 << s; });
    QObject::connect(&z2, &ZmodemSender::finished,
                     [&](bool ok, const QString &) { done2 = true; ok2 = ok; });
    z2.feed(QByteArray("rz\n\r") + rzHexFrame(1, 0));
    z2.feed(rzHexFrame(9, 0));
    const int beforeBad = sent2.size();
    z2.feed(rzHexFrame(9, 0x7FFFFFFF));   // 荒唐偏移
    CHECK(sent2.size() == beforeBad, "越界 ZRPOS 被忽略，不会接着发垃圾数据");
    CHECK(st2.join('|').contains(QStringLiteral("超出文件大小")), "并提示了超出文件大小");
    CHECK(!done2 || ok2, "没有因此误判为失败");

    std::printf("\n%s（失败 %d 项）\n", g_fail == 0 ? "全部通过 ✔" : "存在失败 ✘", g_fail);
    if (g_fail != 0)
        std::printf("结束消息: %s\n", qPrintable(doneMsg));
    return g_fail == 0 ? 0 : 1;
}
