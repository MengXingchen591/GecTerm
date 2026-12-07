#include "codesidepanel.h"

#include <QApplication>
#include <QClipboard>
#include <QCoreApplication>
#include <QDialog>
#include <QDir>
#include <QFile>
#include <QFont>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QStandardPaths>
#include <QStyle>
#include <QVBoxLayout>

namespace {
constexpr int SEED_VER = 13;  // 预置模板版本：升级时自动把新条目补进老数据

// 第 3 版：按用户要求只保留第一课/第二课的板子命令（先代码，后解释）
QVector<CodeEntry> lessonEntries()
{
    QVector<CodeEntry> v;
    v.append({QStringLiteral("ls"),
              QStringLiteral("列文件"),
              QStringLiteral("ls")});
    v.append({QStringLiteral("df -h"),
              QStringLiteral("看板子硬盘还剩多少"),
              QStringLiteral("df -h")});
    v.append({QStringLiteral("ls /dev/fb*"),
              QStringLiteral("查屏幕设备文件（fb0 就是你的屏幕）"),
              QStringLiteral("ls /dev/fb*")});
    v.append({QStringLiteral("cd /mywork"),
              QStringLiteral("进工作目录（自己的代码都放这）"),
              QStringLiteral("cd /mywork")});
    v.append({QStringLiteral("ls -l hello"),
              QStringLiteral("确认传到了（rz 传的，GecTerm 会自动弹窗）"),
              QStringLiteral("ls -l hello")});
    v.append({QStringLiteral("chmod +x hello"),
              QStringLiteral("加执行权限（新传的文件没有 x）"),
              QStringLiteral("chmod +x hello")});
    v.append({QStringLiteral("./hello"),
              QStringLiteral("跑！屏幕打出 hello GEC6818 就通关"),
              QStringLiteral("./hello")});
    return v;
}

// 第 4 版新增的预置条目（老数据启动时自动补进来，同名标题不重复加）
QVector<CodeEntry> extraEntriesV4()
{
    QVector<CodeEntry> v;
    v.append({QStringLiteral("Ctrl+C"),
              QStringLiteral("强制中断当前程序——死循环停不下来、程序卡死时按它就能停。这个是键盘按键，不是敲的命令。"),
              QStringLiteral("Ctrl+C")});
    return v;
}

// 第 5 版新增的预置条目
QVector<CodeEntry> extraEntriesV5()
{
    QVector<CodeEntry> v;
    v.append({QStringLiteral("rz"),
              QStringLiteral("接收文件命令：板子敲 rz，GecTerm 会自动弹窗让你选文件（选快一点，rz 等太久会自己退出）。"),
              QStringLiteral("rz")});
    return v;
}

// 第 6 版新增：跑自己程序的完整流程（用户 2026-10-27 要求）
QVector<CodeEntry> extraEntriesV6()
{
    QVector<CodeEntry> v;
    v.append({QStringLiteral("cd /mywork"),
              QStringLiteral("进入 mywork 文件夹——先去要放文件的地方，rz 会把文件传到\"当前所在\"的目录里。"),
              QStringLiteral("cd /mywork")});
    v.append({QStringLiteral("chmod +x blue"),
              QStringLiteral("给 blue 加上\"可执行\"权限——刚传上来的文件默认不让跑，这条命令给它盖章放行。每传一个新程序都要先敲一次。"),
              QStringLiteral("chmod +x blue")});
    v.append({QStringLiteral("./blue"),
              QStringLiteral("运行 blue 程序（./ 的意思是\"当前目录里的\"）。跑完屏幕出结果就成功了。"),
              QStringLiteral("./blue")});
    return v;
}

// 第 7 版新增：编译自己的工程（用户 2026-10-28 要求）
QVector<CodeEntry> extraEntriesV7()
{
    QVector<CodeEntry> v;
    v.append({QStringLiteral("make"),
              QStringLiteral("编译工程：先 cd 进你的工程目录（比如 mycolor），再敲 make——它会按 Makefile 把源码编译成可执行文件。"),
              QStringLiteral("make")});
    v.append({QStringLiteral("ls -l bin/project"),
              QStringLiteral("看编译产物：编译成功后，可执行文件就躺在 bin/ 目录下，叫 project（或你 Makefile 里设的名字）。"),
              QStringLiteral("ls -l bin/project")});
    return v;
}

// 第 8 版新增：查看屏幕参数（用户 2026-10-28 要求；make 已在 V7，去重跳过）
QVector<CodeEntry> extraEntriesV8()
{
    QVector<CodeEntry> v;
    v.append({QStringLiteral("cat /sys/class/graphics/fb0/virtual_size"),
              QStringLiteral("查看屏幕分辨率：fb0 是板子的显示设备，这个文件里写着屏幕虚拟尺寸，读出是 800,480（宽,高）。写 GUI 前先确认一下。"),
              QStringLiteral("cat /sys/class/graphics/fb0/virtual_size")});
    v.append({QStringLiteral("cat /sys/class/graphics/fb0/bits_per_pixel"),
              QStringLiteral("查看颜色深度：一个像素占多少位，读出是 32（即每个像素 4 字节）。画点/贴图算像素偏移时要用到。"),
              QStringLiteral("cat /sys/class/graphics/fb0/bits_per_pixel")});
    return v;
}

// 第 9 版新增：编译产物加执行权限（用户 2026-10-28 要求）
QVector<CodeEntry> extraEntriesV9()
{
    QVector<CodeEntry> v;
    v.append({QStringLiteral("chmod 777 bin/project"),
              QStringLiteral("编译出的 bin/project 默认可能没执行权限，777 给所有人读+写+执行（rwxrwxrwx）。加完就能 ./bin/project 跑起来。"),
              QStringLiteral("chmod 777 bin/project")});
    return v;
}

// 第 10 版新增：控制内核往串口控制台刷日志的量（用户 2026-10-28 要求）
QVector<CodeEntry> extraEntriesV10()
{
    QVector<CodeEntry> v;
    v.append({QStringLiteral("dmesg -n 1"),
              QStringLiteral("设置内核“控制台日志级别”为 1（告警级）。板子开机/运行时那些刷屏的驱动日志（info/debug 级）就不再往你的终端打印，屏幕一下变安静，只看得到最严重的告警。"),
              QStringLiteral("dmesg -n 1")});
    v.append({QStringLiteral("dmesg -n 7"),
              QStringLiteral("设置内核日志级别为 7（调试级，最全）。0~7 级的所有内核消息都往终端刷出来，调试驱动、看模块加载过程最有用，但会非常啰嗦。"),
              QStringLiteral("dmesg -n 7")});
    return v;
}

// 第 11 版（2026-10-28 规范版）：U 盘拷图到板子的完整 7 步流程
// 取代早期 V11 草稿（目录名误写为 uds/sda1），升级时自动清掉旧草稿卡（见升级分支 stale 处理）。
QVector<CodeEntry> extraEntriesV11()
{
    QVector<CodeEntry> v;
    v.append({QStringLiteral("df -h"),
              QStringLiteral("插 U 盘后第一件事：看挂载状态。df -h 列出所有已挂载分区和用量，一眼能看出 /dev/sda 有没有挂、挂到哪了。"),
              QStringLiteral("df -h")});
    v.append({QStringLiteral("mount | grep sda"),
              QStringLiteral("只看 U 盘相关的挂载项。grep sda 把 mount 输出里含 sda 的行过滤出来；有输出=已挂载，没输出=没挂上（走下一步手动挂）。"),
              QStringLiteral("mount | grep sda")});
    v.append({QStringLiteral("mount /dev/sda /mnt/udisk"),
              QStringLiteral("没自动挂上时才手动挂载：把整块 U 盘（/dev/sda）挂到 /mnt/udisk。板子一般会【自动】挂载，先 df -h / mount 看有没有，有了就不用这条。目录名 udisk 按实际改。"),
              QStringLiteral("mount /dev/sda /mnt/udisk")});
    v.append({QStringLiteral("ls /mnt/udisk"),
              QStringLiteral("确认 U 盘内容。注意路径是 /mnt/udisk（已挂载的目录），不是 /dev/sda（那是设备文件，不能直接 ls 看文件）。"),
              QStringLiteral("ls /mnt/udisk")});
    v.append({QStringLiteral("find /mnt/udisk -iname \"*.bmp\""),
              QStringLiteral("ls 没看到 1.bmp 就全盘搜：在 /mnt/udisk 下递归找所有 .bmp（-iname 忽略大小写）。能定位文件到底叫啥、在哪。"),
              QStringLiteral("find /mnt/udisk -iname \"*.bmp\"")});
    v.append({QStringLiteral("cd /mywork"),
              QStringLiteral("切到开发板工作目录（平时放工程的地方），后面把图拷到这里、在这里跑 project。基础命令里已有，这里只是把流程串起来。"),
              QStringLiteral("cd /mywork")});
    v.append({QStringLiteral("cp /mnt/udisk/1.bmp ."),
              QStringLiteral("把 U 盘里的 1.bmp 拷到当前目录（. 表示当前目录，即 /mywork）。关键：/mnt/udisk 要换成你实际看到的挂载目录名，别照抄。"),
              QStringLiteral("cp /mnt/udisk/1.bmp .")});
    v.append({QStringLiteral("ls -l 1.bmp"),
              QStringLiteral("确认拷过来了且大小对。正常 1.bmp（800x480、24位 BMP）应 = 1152054 字节，对不上说明拷坏了或找错文件。"),
              QStringLiteral("ls -l 1.bmp")});
    v.append({QStringLiteral("./project 1.bmp"),
              QStringLiteral("运行之前 rz 传到板子的 project 二进制，把 1.bmp 当参数。屏幕四角应显示：左上红、右上绿、左下蓝、右下白。前提：project 已 rz 上传且有执行权限。"),
              QStringLiteral("./project 1.bmp")});
    v.append({QStringLiteral("cd /"),
              QStringLiteral("拔 U 盘前先退出挂载目录（cd 回根目录 /），否则当前目录还在 U 盘里，umount 会报“device is busy”卸不掉。"),
              QStringLiteral("cd /")});
    v.append({QStringLiteral("umount /mnt/udisk"),
              QStringLiteral("拔盘前必须卸载！把 U 盘安全卸下，避免数据没写完就拔导致文件损坏。卸完再物理拔出 U 盘。"),
              QStringLiteral("umount /mnt/udisk")});
    return v;
}

// 第 13 版新增：批量拷贝当前目录所有 bmp 到工作目录（用户 2026-10-29 要求）
QVector<CodeEntry> extraEntriesV13()
{
    QVector<CodeEntry> v;
    v.append({QStringLiteral("cp -v *.bmp /mywork/"),
              QStringLiteral("把当前目录里所有 .bmp 图片一次性拷到 /mywork。-v 逐个显示“文件名 -> 目标”的拷贝过程（看得见拷了哪些）；*.bmp 是通配，匹配所有 bmp。常用在 U 盘目录里批量搬图。"),
              QStringLiteral("cp -v *.bmp /mywork/")});
    return v;
}
QString storePath()
{
    // 存在 exe 旁边：不占 C 盘，整个程序文件夹拷走数据就跟着走
    return QCoreApplication::applicationDirPath()
        + QStringLiteral("/code_snippets.json");
}

// 兼容迁移：老版本把数据存在 C 盘 AppData，首次运行时搬过来
void migrateFromAppData()
{
    const QString newPath = storePath();
    if (QFile::exists(newPath))
        return;
    const QString oldPath = QDir(QStandardPaths::writableLocation(
        QStandardPaths::AppDataLocation)).filePath(QStringLiteral("code_snippets.json"));
    if (QFile::exists(oldPath))
        QFile::copy(oldPath, newPath);
}

QVector<CodeEntry> defaultEntries()
{
    QVector<CodeEntry> v;
    v.append({QStringLiteral("交叉编译命令"),
              QStringLiteral("在 Ubuntu 用 ARM 编译器把 C 代码编成板子能跑的程序。-o 后面是输出的可执行文件名。"),
              QStringLiteral("arm-linux-gcc -o hello hello.c")});
    v.append({QStringLiteral("传文件到板子（rz）"),
              QStringLiteral("板子敲 rz 后 GecTerm 自动弹窗选文件。新传的文件没有执行权限，要 chmod 加一下。"),
              QStringLiteral("rz\nchmod +x hello\n./hello")});
    v.append({QStringLiteral("最小程序模板"),
              QStringLiteral("任何板子程序都从这个骨架开始。printf 输出会显示在 GecTerm 终端上。"),
              QStringLiteral("#include <stdio.h>\n\nint main(void)\n{\n    printf(\"hello GEC6818\\n\");\n    return 0;\n}")});
    v.append({QStringLiteral("Makefile 模板"),
              QStringLiteral("make 一键编译，clean 清理。注意缩进那行必须是 Tab，不能用空格。"),
              QStringLiteral("app: main.c\n\tarm-linux-gcc -o app main.c\nclean:\n\trm -f app")});
    v.append({QStringLiteral("文件打开/读写"),
              QStringLiteral("Linux 一切皆文件。open 拿到 fd（失败返回-1），read/write 读写，用完 close。"),
              QStringLiteral("#include <fcntl.h>\n#include <unistd.h>\n#include <stdio.h>\n\nint fd = open(\"/mywork/test.txt\", O_RDWR | O_CREAT, 0666);\nif (fd < 0) { perror(\"open\"); return 1; }\nwrite(fd, \"hello\\n\", 6);\n\nchar buf[64] = {0};\nlseek(fd, 0, SEEK_SET);      /* 移回开头 */\nread(fd, buf, sizeof(buf));\nprintf(\"%s\", buf);\nclose(fd);")});
    v.append({QStringLiteral("LCD 显示 BMP 图片"),
              QStringLiteral("把 BMP 的像素写到屏幕映射内存（framebuffer）。注意 BMP 是从下往上存的，要上下翻转；颜色是 BGR 顺序。"),
              QStringLiteral("#include <fcntl.h>\n#include <unistd.h>\n#include <sys/mman.h>\n\nint lcd = open(\"/dev/fb0\", O_RDWR);\nint *fb = mmap(NULL, 800*480*4, PROT_READ | PROT_WRITE,\n               MAP_SHARED, lcd, 0);\n\nint bmp = open(\"1.bmp\", O_RDONLY);\nlseek(bmp, 54, SEEK_SET);        /* 跳过 54 字节 BMP 文件头 */\nstatic char rgb[800*480*3];\nread(bmp, rgb, 800*480*3);\nclose(bmp);\n\nint x, y;\nfor (y = 0; y < 480; y++)\n    for (x = 0; x < 800; x++) {\n        int i = ((479 - y) * 800 + x) * 3;   /* 上下翻转 */\n        fb[y*800 + x] = (rgb[i+2] << 16) | (rgb[i+1] << 8) | rgb[i];\n    }\n\nmunmap(fb, 800*480*4);\nclose(lcd);")});
    v.append({QStringLiteral("触摸屏读取坐标"),
              QStringLiteral("读 /dev/input/event0 拿到原始输入事件：ABS_X/ABS_Y 是坐标，BTN_TOUCH=0 表示松手。"),
              QStringLiteral("#include <stdio.h>\n#include <fcntl.h>\n#include <unistd.h>\n#include <linux/input.h>\n\nint ts = open(\"/dev/input/event0\", O_RDONLY);\nstruct input_event ev;\n\nwhile (read(ts, &ev, sizeof(ev)) > 0) {\n    if (ev.type == EV_ABS && ev.code == ABS_X)\n        printf(\"x=%d \", ev.value);\n    if (ev.type == EV_ABS && ev.code == ABS_Y)\n        printf(\"y=%d\\n\", ev.value);\n    if (ev.type == EV_KEY && ev.code == BTN_TOUCH && ev.value == 0)\n        printf(\"松手\\n\");\n}")});
    v.append({QStringLiteral("线程 pthread"),
              QStringLiteral("pthread_create 开子线程。编译要加 -lpthread，否则报 pthread_create 未定义。"),
              QStringLiteral("#include <pthread.h>\n#include <stdio.h>\n#include <unistd.h>\n\nvoid *task(void *arg)\n{\n    while (1) {\n        printf(\"sub thread\\n\");\n        sleep(1);\n    }\n    return NULL;\n}\n\nint main(void)\n{\n    pthread_t tid;\n    pthread_create(&tid, NULL, task, NULL);\n    while (1) {\n        printf(\"main\\n\");\n        sleep(2);\n    }\n    return 0;\n}\n\n/* 编译: arm-linux-gcc -o app main.c -lpthread */")});
    v.append({QStringLiteral("sqlite3 数据库"),
              QStringLiteral("板上存数据用 sqlite3。编译要链 -lsqlite3（带库和头文件路径）。exec 里写 SQL 语句。"),
              QStringLiteral("#include <sqlite3.h>\n#include <stdio.h>\n\nsqlite3 *db;\nchar *err = NULL;\n\nsqlite3_open(\"/mywork/test.db\", &db);\nsqlite3_exec(db,\n    \"create table if not exists stu(id int, name text);\",\n    NULL, NULL, &err);\nsqlite3_exec(db,\n    \"insert into stu values(1, 'meng');\",\n    NULL, NULL, &err);\nsqlite3_exec(db, \"select * from stu;\", NULL, NULL, &err);\nsqlite3_close(db);\n\n/* 编译: arm-linux-gcc -o app main.c -lsqlite3 */")});
    v.append({QStringLiteral("板子常用命令"),
              QStringLiteral("日常在 /mywork 里干活最常用的几条命令。"),
              QStringLiteral("cd /mywork        # 进工作目录\nls -l             # 看文件详情\nrz                # 接收文件（GecTerm 会弹窗）\nchmod +x app      # 加执行权限\n./app             # 运行\ndf -h             # 看磁盘剩余\nps                # 看正在跑的进程\nkillall app       # 杀掉程序")});
    return v;
}

// 第 2 版新增的预置条目（老用户升级时自动补进来）
QVector<CodeEntry> extraEntriesV2()
{
    QVector<CodeEntry> v;
    v.append({QStringLiteral("vi 编辑器"),
              QStringLiteral("板子上敲 vi 文件名 就能改代码。记住三个键：i 进输入模式，Esc 回命令模式，:wq 保存退出。"),
              QStringLiteral("vi hello.c        # 打开/新建文件\n\ni          进入输入模式（左下角显示 INSERT）\nEsc        回到命令模式\n:wq        保存并退出\n:q!        不保存强制退出\n\ndd         删除整行\nx          删除光标一个字符\n/abc 回车  搜索 abc（n 跳下一个）\ngg         跳到开头   /  G 跳到末尾")});
    v.append({QStringLiteral("Ctrl+C 等快捷键"),
              QStringLiteral("程序卡死/死循环停不下来就按 Ctrl+C 强制中断。其他常用键都在这。"),
              QStringLiteral("Ctrl+C    强制中断当前程序（死循环救命）\nCtrl+D    退出终端 / 表示输入结束\nCtrl+Z    暂停程序挂到后台\n          （fg 拉回前台，bg 继续后台跑）\nTab       命令/文件名自动补全\n↑ / ↓     翻历史命令\nclear     清屏")});
    return v;
}
}  // namespace

CodeSidePanel::CodeSidePanel(QWidget *parent)
    : QWidget(parent)
{
    setObjectName(QStringLiteral("codePanel"));
    setFixedWidth(300);   // 固定宽度：布局空间再紧张也不会被挤没（防与浮动栏重叠）

    m_titleLabel = new QLabel(QStringLiteral("📜 代码速查"));
    m_titleLabel->setStyleSheet(
        QStringLiteral("font-weight: bold; color: #00E4B4; background: transparent;"));

    // ---- 搜索框：手敲关键词即时过滤（终端联想词走 setFilter，两者互不打架）----
    m_searchEdit = new QLineEdit;
    m_searchEdit->setObjectName(QStringLiteral("searchBox"));
    m_searchEdit->setPlaceholderText(QStringLiteral("搜命令 / 说明，Esc 清空"));
    m_searchEdit->setClearButtonEnabled(true);
    m_searchEdit->setFixedHeight(26);
    connect(m_searchEdit, &QLineEdit::textChanged, this, [this](const QString &t) {
        m_searchText = t.trimmed();
        rebuildCards();
    });
    // 回车 / Esc：清词并把焦点还给终端——否则用户搜完直接敲命令会敲进搜索框
    connect(m_searchEdit, &QLineEdit::returnPressed, this, [this]() {
        m_searchEdit->clear();
        emit focusTerminalRequested();
    });
    m_searchEdit->installEventFilter(this);   // Esc 在 eventFilter 里处理

    // ---- 卡片滚动区：每张卡 = 代码 + 解释，直接全展示 ----
    m_cardsLay = new QVBoxLayout;
    m_cardsLay->setContentsMargins(0, 0, 0, 0);
    m_cardsLay->setSpacing(6);

    auto *cardBox = new QWidget;
    cardBox->setObjectName(QStringLiteral("cardBox"));
    cardBox->setLayout(m_cardsLay);
    cardBox->setStyleSheet(QStringLiteral("QWidget#cardBox { background: transparent; }"));

    auto *scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setStyleSheet(QStringLiteral(
        "QScrollArea { background: transparent; }"
        "QScrollBar:vertical { background: rgba(255,255,255,14); width:10px;"
        "  margin:2px 1px; border-radius:5px; }"
        "QScrollBar::handle:vertical { background: rgba(255,255,255,100);"
        "  border-radius:4px; min-height:30px; }"
        "QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height:0; }"
        "QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical { background: transparent; }"));
    scroll->setWidget(cardBox);

    auto *addBtn = new QPushButton(QStringLiteral("添加"));
    auto *editBtn = new QPushButton(QStringLiteral("编辑"));
    auto *delBtn = new QPushButton(QStringLiteral("删除"));
    auto *copyBtn = new QPushButton(QStringLiteral("复制代码"));

    auto *btnRow = new QHBoxLayout;
    btnRow->setContentsMargins(0, 0, 0, 0);
    btnRow->addWidget(addBtn);
    btnRow->addWidget(editBtn);
    btnRow->addWidget(delBtn);
    btnRow->addWidget(copyBtn);

    auto *lay = new QVBoxLayout(this);
    lay->setContentsMargins(8, 8, 8, 8);
    lay->addWidget(m_titleLabel);
    lay->addWidget(m_searchEdit);
    lay->addWidget(scroll, 1);
    lay->addLayout(btnRow);

    setStyleSheet(QStringLiteral(
        "#codePanel { background: rgba(24,25,31,165);"
        "  border:1px solid rgba(255,255,255,26); border-radius:10px; }"
        "#codePanel QLabel { color:#d6d6d6; background: transparent; }"
        // 搜索框：暗底浅字，聚焦时描青边（和终端主题一致）
        "QLineEdit#searchBox { background: rgba(255,255,255,14); color:#e8e8e8;"
        "  border:1px solid rgba(255,255,255,34); border-radius:6px;"
        "  padding:2px 8px; font-size:12px; selection-background-color:#9B30D9; }"
        "QLineEdit#searchBox:focus { border:1px solid #00E4B4;"
        "  background: rgba(255,255,255,22); }"
        "QFrame#cardItem { background: rgba(255,255,255,16);"
        "  border:1px solid rgba(255,255,255,28); border-radius:8px; }"
        "QFrame#cardItem[selected=\"true\"] { background: rgba(155,48,217,90);"
        "  border:1px solid #9B30D9; }"
        "QLabel#cardCode { color:#00E4B4; font-family:'Consolas','Courier New',monospace;"
        "  font-size:12px; font-weight:bold; background: transparent; }"
        "QLabel#cardDesc { color:#a8a8b2; font-size:11px; background: transparent; }"
        "QPushButton { background: rgba(255,255,255,20); color:#e8e8e8;"
        "  border:1px solid rgba(255,255,255,30); border-radius:6px; padding:4px 10px; }"
        "QPushButton:hover { background: rgba(255,255,255,38); }"));

    migrateFromAppData();
    loadFromFile();
    if (m_entries.isEmpty()) {
        seedDefaults();
        saveToFile();
    } else if (m_seedVer < SEED_VER) {
        // v3 以下：整体替换为精简命令集；v4/v5 起按标题去重追加新条目
        if (m_seedVer < 3)
            m_entries = lessonEntries();
        // V12：U盘流程规范化，清掉早期 V11 草稿里目录名写错的旧 U 盘卡（uds/sda1/ls /mnt）
        {
            static const QStringList stale = {
                QStringLiteral("ls /mnt"), QStringLiteral("ls /dev/sd*"),
                QStringLiteral("mount /dev/sda1 /mnt/udisk"),
                QStringLiteral("cp /mnt/uds/1.bmp .") };
            for (int i = m_entries.size() - 1; i >= 0; --i)
                if (stale.contains(m_entries.at(i).title))
                    m_entries.removeAt(i);
        }
        const QVector<CodeEntry> adds = extraEntriesV4() + extraEntriesV5() + extraEntriesV6() + extraEntriesV7() + extraEntriesV8() + extraEntriesV9() + extraEntriesV10() + extraEntriesV11() + extraEntriesV13();
        for (const CodeEntry &ne : adds) {
            bool exists = false;
            for (const CodeEntry &e : m_entries) {
                if (e.title == ne.title) { exists = true; break; }
            }
            if (!exists)
                m_entries.append(ne);
        }
        m_seedVer = SEED_VER;
        saveToFile();
    }
    rebuildCards();

    connect(addBtn, &QPushButton::clicked, this, &CodeSidePanel::addEntry);
    connect(editBtn, &QPushButton::clicked, this, &CodeSidePanel::editEntry);
    connect(delBtn, &QPushButton::clicked, this, &CodeSidePanel::deleteEntry);
    connect(copyBtn, &QPushButton::clicked, this, &CodeSidePanel::copyCode);
}

void CodeSidePanel::loadFromFile()
{
    QFile f(storePath());
    if (!f.open(QIODevice::ReadOnly))
        return;
    const QJsonDocument doc = QJsonDocument::fromJson(f.readAll());
    if (doc.isArray()) {
        // 旧格式（v1）：纯数组，无版本号
        m_seedVer = 1;
    } else if (doc.isObject()) {
        m_seedVer = doc.object().value(QStringLiteral("seedVer")).toInt(1);
    }
    const QJsonArray arr = doc.isArray() ? doc.array()
                                         : doc.object().value(QStringLiteral("entries")).toArray();
    for (const QJsonValue &v : arr) {
        const QJsonObject o = v.toObject();
        QString code = o.value(QStringLiteral("code")).toString();
        QString title = o.value(QStringLiteral("title")).toString();
        if (code.isEmpty()) code = title;    // 老数据缺 code 时用标题兜底
        if (title.isEmpty()) title = code;   // 标题与代码合并后统一（卡片显示/去重都用 code）
        m_entries.append({title,
                          o.value(QStringLiteral("desc")).toString(),
                          code});
    }
}

void CodeSidePanel::saveToFile()
{
    QJsonObject root;
    root.insert(QStringLiteral("seedVer"), SEED_VER);
    QJsonArray arr;
    for (const CodeEntry &e : m_entries) {
        arr.append(QJsonObject{{QStringLiteral("title"), e.title},
                               {QStringLiteral("desc"), e.desc},
                               {QStringLiteral("code"), e.code}});
    }
    root.insert(QStringLiteral("entries"), arr);
    QFile f(storePath());
    if (f.open(QIODevice::WriteOnly))
        f.write(QJsonDocument(root).toJson());
}

void CodeSidePanel::seedDefaults()
{
    m_entries.clear();
    // 各版本预置合集，按标题去重（lessonEntries 里已有 cd /mywork，V6 不重复加）
    const QVector<CodeEntry> adds = lessonEntries() + extraEntriesV4()
        + extraEntriesV5() + extraEntriesV6() + extraEntriesV7() + extraEntriesV8() + extraEntriesV9() + extraEntriesV10() + extraEntriesV11() + extraEntriesV13();
    for (const CodeEntry &ne : adds) {
        bool exists = false;
        for (const CodeEntry &e : m_entries) {
            if (e.title == ne.title) { exists = true; break; }
        }
        if (!exists)
            m_entries.append(ne);
    }
    m_seedVer = SEED_VER;
}

void CodeSidePanel::setFilter(const QString &word)
{
    const QString w = word.trimmed();
    if (m_linkFilter == w)
        return;
    m_linkFilter = w;
    // 搜索框里有词时以搜索框为准：用户在搜东西，不该被终端敲键打断
    if (!m_searchText.isEmpty())
        return;
    rebuildCards();
}

QString CodeSidePanel::effectiveFilter() const
{
    return m_searchText.isEmpty() ? m_linkFilter : m_searchText;
}

// 点击卡片：事件从 label 传播到 card 时被 filter 截获；顺手处理搜索框的 Esc
bool CodeSidePanel::eventFilter(QObject *obj, QEvent *e)
{
    if (obj == m_searchEdit && e->type() == QEvent::KeyPress) {
        if (static_cast<QKeyEvent *>(e)->key() == Qt::Key_Escape) {
            m_searchEdit->clear();          // 清空会自动 rebuildCards
            emit focusTerminalRequested();
            return true;
        }
    }
    if (e->type() == QEvent::MouseButtonPress) {
        const QVariant idx = obj->property("entryIdx");
        if (idx.isValid()) {
            m_selected = idx.toInt();
            applySelection();
        }
    }
    return QWidget::eventFilter(obj, e);
}

void CodeSidePanel::applySelection()
{
    // 按当前选中索引刷新每张卡的高亮态
    for (int i = 0; i < m_cardsLay->count(); ++i) {
        auto *it = m_cardsLay->itemAt(i);
        auto *card = qobject_cast<QFrame *>(it->widget());
        if (!card)
            continue;
        const bool sel = card->property("entryIdx").toInt() == m_selected;
        if (card->property("selected").toBool() == sel)
            continue;
        card->setProperty("selected", sel);
        card->style()->unpolish(card);
        card->style()->polish(card);
    }
}

void CodeSidePanel::rebuildCards()
{
    // 清空旧卡片（最后的 stretch 也一并清掉）
    while (m_cardsLay->count() > 0) {
        QLayoutItem *it = m_cardsLay->takeAt(0);
        if (it->widget()) {
            // 先 hide 再 deleteLater：takeAt 只是移出布局，控件还是 cardBox 的子对象，
            // 不 hide 的话本轮重绘会把旧卡片按老位置再画一遍（和新建的重叠、闪一下）
            it->widget()->hide();
            it->widget()->deleteLater();
        }
        delete it;
    }
    m_visibleIdx.clear();

    const QString f = effectiveFilter();
    for (int i = 0; i < m_entries.size(); ++i) {
        const CodeEntry &e = m_entries[i];
        if (!f.isEmpty()
            && !e.title.contains(f, Qt::CaseInsensitive)
            && !e.desc.contains(f, Qt::CaseInsensitive)
            && !e.code.contains(f, Qt::CaseInsensitive))
            continue;
        const int row = m_visibleIdx.size();
        m_visibleIdx.append(i);

        auto *card = new QFrame;
        card->setObjectName(QStringLiteral("cardItem"));
        card->setProperty("entryIdx", i);
        card->setCursor(Qt::PointingHandCursor);
        card->installEventFilter(this);

        auto *codeL = new QLabel(e.code);
        codeL->setObjectName(QStringLiteral("cardCode"));
        codeL->setWordWrap(true);
        auto *descL = new QLabel(e.desc);
        descL->setObjectName(QStringLiteral("cardDesc"));
        descL->setWordWrap(true);

        auto *v = new QVBoxLayout(card);
        v->setContentsMargins(10, 7, 10, 7);
        v->setSpacing(2);
        v->addWidget(codeL);
        v->addWidget(descL);

        m_cardsLay->insertWidget(row, card);
    }
    m_cardsLay->addStretch(1);

    if (!m_visibleIdx.isEmpty()) {
        if (!m_visibleIdx.contains(m_selected))
            m_selected = m_visibleIdx.first();
        applySelection();
        if (f.isEmpty()) {
            m_titleLabel->setText(QStringLiteral("📜 代码速查"));
        } else {
            // 词太长就截断，不然标题撑爆 300px 会把面板挤变形
            const QString shown = f.size() > 10 ? f.left(10) + QStringLiteral("…") : f;
            m_titleLabel->setText(QStringLiteral("%1「%2」%3 条")
                                      .arg(m_searchText.isEmpty() ? QStringLiteral("🔎 联想")
                                                                  : QStringLiteral("🔍 搜索"))
                                      .arg(shown).arg(m_visibleIdx.size()));
        }
    } else {
        m_selected = -1;
        m_titleLabel->setText(m_searchText.isEmpty()
            ? QStringLiteral("🔍 没有匹配「%1」，回车后恢复全部").arg(f)
            : QStringLiteral("🔍 没搜到「%1」，Esc 清空").arg(f.left(10)));
    }
}

void CodeSidePanel::editEntry()
{
    if (m_selected < 0 || m_selected >= m_entries.size())
        return;
    CodeEntry e = m_entries[m_selected];
    if (!editDialog(e, false))
        return;
    m_entries[m_selected] = e;
    saveToFile();
    rebuildCards();
}

void CodeSidePanel::deleteEntry()
{
    if (m_selected < 0 || m_selected >= m_entries.size())
        return;
    if (QMessageBox::question(this, QStringLiteral("删除"),
                              QStringLiteral("确定删除“%1”吗？").arg(m_entries[m_selected].code))
        != QMessageBox::Yes)
        return;
    m_entries.removeAt(m_selected);
    m_selected = -1;
    saveToFile();
    rebuildCards();
}

void CodeSidePanel::copyCode()
{
    if (m_selected < 0 || m_selected >= m_entries.size())
        return;
    QApplication::clipboard()->setText(m_entries[m_selected].code);
}

bool CodeSidePanel::editDialog(CodeEntry &entry, bool isNew)
{
    QDialog dlg(this);
    dlg.setWindowTitle(isNew ? QStringLiteral("添加代码条目") : QStringLiteral("编辑代码条目"));
    dlg.setMinimumSize(460, 420);

    // 只留“代码”+“说明”：代码既是卡片显示内容也是复制内容，不再单独设标题（消掉重名冗余）
    // 说明做成多行固定高度（约 4 行），长说明不用横着挤；代码框让出空间，两者比例更均衡
    auto *descEdit = new QPlainTextEdit;
    descEdit->setPlainText(entry.desc);
    descEdit->setFixedHeight(96);
    descEdit->setTabChangesFocus(true);
    auto *codeEdit = new QPlainTextEdit;
    codeEdit->setFont(QFont(QStringLiteral("Consolas"), 10));
    codeEdit->setPlainText(entry.code);

    auto *okBtn = new QPushButton(QStringLiteral("保存"));
    auto *cancelBtn = new QPushButton(QStringLiteral("取消"));
    connect(okBtn, &QPushButton::clicked, &dlg, &QDialog::accept);
    connect(cancelBtn, &QPushButton::clicked, &dlg, &QDialog::reject);

    auto *lay = new QVBoxLayout(&dlg);
    lay->addWidget(new QLabel(QStringLiteral("说明：")));
    lay->addWidget(descEdit);
    lay->addWidget(new QLabel(QStringLiteral("代码：")));
    lay->addWidget(codeEdit, 1);
    auto *btnRow = new QHBoxLayout;
    btnRow->addStretch();
    btnRow->addWidget(okBtn);
    btnRow->addWidget(cancelBtn);
    lay->addLayout(btnRow);

    if (dlg.exec() != QDialog::Accepted)
        return false;
    const QString code = codeEdit->toPlainText().trimmed();
    if (code.isEmpty())
        return false;
    entry.code = code;
    entry.title = code;   // 标题与代码合并：卡片显示、去重、复制统一用代码
    entry.desc = descEdit->toPlainText().trimmed();
    return true;
}

void CodeSidePanel::addEntry()
{
    CodeEntry e;
    if (!editDialog(e, true))
        return;
    m_entries.append(e);
    m_selected = m_entries.size() - 1;
    saveToFile();
    rebuildCards();
}
