// CodeSidePanel 卡片式 UI 自动化测试（offscreen 运行，不弹窗）
// v3 卡片版：验证卡片数量、联想过滤、老数据升级
#include "codesidepanel.h"

#include <QApplication>
#include <QFile>
#include <QFrame>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLayout>
#include <QLineEdit>
#include <QVBoxLayout>
#include <cstdio>

static int g_fail = 0;
#define CHECK(cond, msg) do { \
    if (cond) { std::printf("  [PASS] %s\n", msg); } \
    else { std::printf("  [FAIL] %s\n", msg); ++g_fail; } \
} while (0)

static QList<QFrame *> cards(const CodeSidePanel &p)
{
    // 按 cardBox 布局内容统计（deleteLater 的旧卡片已从布局移除，不会误计）
    QList<QFrame *> out;
    QWidget *box = p.findChild<QWidget *>(QStringLiteral("cardBox"));
    if (!box)
        return out;
    QLayout *lay = box->layout();
    for (int i = 0; i < lay->count(); ++i) {
        QWidget *w = lay->itemAt(i)->widget();
        if (w && w->objectName() == QStringLiteral("cardItem"))
            out.append(static_cast<QFrame *>(w));
    }
    return out;
}

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    QApplication::setApplicationName(QStringLiteral("GecTerm"));

    const QString json = QApplication::applicationDirPath()
        + QStringLiteral("/code_snippets.json");
    QFile::remove(json);   // 每次从零 seed，避免上次测试残留影响计数

    CodeSidePanel panel;

    std::printf("== 测试 1：初始状态（v3 精简命令集，卡片式）==\n");
    QList<QFrame *> cs = cards(panel);
    CHECK(cs.size() == 28, "初始 28 张卡片（V13 加 cp -v *.bmp 1 条）");
    if (cs.size() == 7) {
        const QList<QLabel *> ls = cs.first()->findChildren<QLabel *>();
        CHECK(ls.size() == 2, "每张卡 = 代码行 + 解释行");
        CHECK(ls.size() == 2 && ls.first()->text() == QStringLiteral("ls"),
              "第 1 张卡代码是 ls");
    }

    std::printf("== 测试 2：联想过滤 ==\n");
    panel.setFilter(QStringLiteral("hello"));
    CHECK(cards(panel).size() == 3, "敲 hello 命中 3 张卡");
    panel.setFilter(QStringLiteral("fb"));
    CHECK(cards(panel).size() >= 2, "敲 fb 命中 fb* 相关卡片");
    if (cards(panel).size() == 1) {
        const QList<QLabel *> ls = cards(panel).first()->findChildren<QLabel *>();
        CHECK(ls.size() >= 1 && ls.first()->text() == QStringLiteral("ls /dev/fb*"),
              "卡片代码内容正确");
    }
    panel.setFilter(QStringLiteral("zzz"));
    CHECK(cards(panel).size() == 0, "zzz 无匹配，卡片为空");
    panel.setFilter(QString());
    CHECK(cards(panel).size() == 28, "清空过滤恢复 28 张卡");

    std::printf("== 测试 3：数据文件在 exe 旁边 ==\n");
    CHECK(QFile::exists(json), "code_snippets.json 便携存储");

    std::printf("== 测试 4：老数据升级为 v3 ==\n");
    {
        QFile::remove(json);
        QFile f(json);
        f.open(QIODevice::WriteOnly);
        QJsonArray arr;
        QJsonObject o;
        o.insert(QStringLiteral("title"), QStringLiteral("旧条目"));
        o.insert(QStringLiteral("desc"), QStringLiteral("d"));
        o.insert(QStringLiteral("code"), QStringLiteral("c"));
        arr.append(o);
        f.write(QJsonDocument(arr).toJson());
        f.close();
    }
    {
        CodeSidePanel p2;
        CHECK(cards(p2).size() == 28, "v1 老数据升级后 28 张卡片");
    }

    std::printf("== 测试 5：V11 草稿旧卡自动清理 ==\n");
    {
        QFile::remove(json);
        QFile f(json);
        f.open(QIODevice::WriteOnly);
        QJsonObject root;
        root.insert(QStringLiteral("seedVer"), 11);   // 模拟跑过旧 V11 草稿的用户
        QJsonArray arr;
        // 基础命令（lesson 已经在老数据里）+ 4 张旧草稿卡（目录名写错）+ 1 张自定义卡
        const char *base[] = {"ls", "df -h", "ls /dev/fb*", "cd /mywork",
                              "ls -l hello", "chmod +x hello", "./hello"};
        for (const char *t : base) {
            QJsonObject o;
            o.insert(QStringLiteral("title"), QString::fromUtf8(t));
            o.insert(QStringLiteral("desc"), QStringLiteral("d"));
            o.insert(QStringLiteral("code"), QString::fromUtf8(t));
            arr.append(o);
        }
        for (const char *t : {"ls /mnt", "ls /dev/sd*",
                              "mount /dev/sda1 /mnt/udisk", "cp /mnt/uds/1.bmp .",
                              "我的自定义卡"}) {
            QJsonObject o;
            o.insert(QStringLiteral("title"), QString::fromUtf8(t));
            o.insert(QStringLiteral("desc"), QStringLiteral("d"));
            o.insert(QStringLiteral("code"), QString::fromUtf8(t));
            arr.append(o);
        }
        root.insert(QStringLiteral("entries"), arr);
        f.write(QJsonDocument(root).toJson());
        f.close();
    }
    {
        CodeSidePanel p3;
        const QList<QFrame *> cs = cards(p3);
        int staleLeft = 0;
        for (QFrame *fr : cs) {
            const QString t = fr->findChildren<QLabel *>().first()->text();
            if (t == QStringLiteral("ls /mnt") || t == QStringLiteral("ls /dev/sd*")
                || t == QStringLiteral("mount /dev/sda1 /mnt/udisk")
                || t == QStringLiteral("cp /mnt/uds/1.bmp ."))
                ++staleLeft;
        }
        CHECK(staleLeft == 0, "旧 V11 草稿卡（uds/sda1/ls /mnt）已被清掉");
        CHECK(cs.size() == 29, "清理补齐后总数 = 基础7 + 自定义1 + V4~V11(20) + V13(1)");
    }

    std::printf("== 测试 6：搜索框过滤 ==\n");
    {
        auto *search = panel.findChild<QLineEdit *>(QStringLiteral("searchBox"));
        CHECK(search != nullptr, "面板里有搜索框");
        if (search) {
            search->setText(QStringLiteral("bmp"));
            const int n1 = cards(panel).size();
            CHECK(n1 > 0 && n1 < 28, "搜 bmp 只留下含 bmp 的卡片");

            // 关键交互：搜索框有词时，终端联想不能把结果抢掉
            panel.setFilter(QStringLiteral("hello"));
            CHECK(cards(panel).size() == n1, "搜索中，终端联想不覆盖搜索结果");
            panel.setFilter(QString());

            search->setText(QStringLiteral("zzz"));
            CHECK(cards(panel).size() == 0, "搜 zzz 无结果");
            search->clear();
            CHECK(cards(panel).size() == 28, "清空搜索恢复 28 张卡");
        }
    }

    std::printf("\n%s（失败 %d 项）\n", g_fail == 0 ? "全部通过 ✔" : "存在失败 ✘", g_fail);
    return g_fail == 0 ? 0 : 1;
}
