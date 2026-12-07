#include "zmodemsender.h"
#include <QFile>
#include <QFileInfo>

namespace {
constexpr unsigned char ZDLE = 0x18;
constexpr unsigned char ZPAD = 0x2A;    // '*'
constexpr char ZBIN   = 'A';            // binary header (16-bit CRC)
constexpr char ZHEX   = 'B';            // hex header
constexpr char ZBIN32 = 'C';            // binary header (32-bit CRC)——lrzsz 默认用它回帧！

enum FrameType {
    ZRQINIT = 0, ZRINIT = 1, ZSINIT = 2, ZACK = 3, ZFILE = 4, ZSKIP = 5,
    ZNAK = 6, ZABORT = 7, ZFIN = 8, ZRPOS = 9, ZDATA = 10, ZEOF = 11
};
enum SubEnd { ZCRCE = 0x68, ZCRCG = 0x69, ZCRCQ = 0x6A, ZCRCW = 0x6B };

const char *HEXDIGITS = "0123456789abcdef";

// CRC-16/XMODEM
quint16 crc16(const quint8 *p, int n)
{
    quint16 crc = 0;
    while (n--) {
        crc ^= quint16(*p++) << 8;
        for (int i = 0; i < 8; ++i)
            crc = (crc & 0x8000) ? quint16((crc << 1) ^ 0x1021) : quint16(crc << 1);
    }
    return crc;
}

// CRC-32（Zmodem 变体：初值/终值取反）
quint32 crc32(const quint8 *p, int n)
{
    quint32 crc = 0xFFFFFFFFu;
    while (n--) {
        crc ^= *p++;
        for (int i = 0; i < 8; ++i)
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1)));
    }
    return ~crc;
}

// 发送方向转义——严格按官方 lrzsz zsendline_init()（zm.c:912）的表格，Zctlesc=0：
//   只转义 ZDLE、XON/XOFF(0x11/0x13/0x91/0x93)、^P(0x10/0x90)，
//   以及"前一个线上字节是 '@' 时的 CR(0x0D/0x8D)"（防 Telenet 网关，case 2）。
// 其余字节（含 0x7D/0x7E/0x7F/0xFF 和普通控制符）一概原样发送！
// 千万不能"多转义"：rz 的 zdlread2 只认 ZDLE + 0x40~0x5F 区间的还原码，
// 比如 0x7D 转成 ZDLE+'='（0x3D 不在区间内）→ rz 报 Bad escape → 整包作废回 ZRPOS
// → 重传又卡同一字节 → 死循环（这就是之前 18% 卡死的真凶）。
QByteArray zEscape(const QByteArray &in)
{
    QByteArray out;
    out.reserve(in.size() + 16);
    unsigned char last = 0;          // 官方 lastsent：线上实际发出的最后一个字节
    for (unsigned char c : in) {
        const bool esc = (c == ZDLE)
            || c == 0x11 || c == 0x13 || c == 0x91 || c == 0x93   // XON/XOFF 及带校验位版本
            || c == 0x10 || c == 0x90                             // ^P（非 turbo 模式转义）
            || ((c == 0x0D || c == 0x8D) && (last & 0x7F) == '@');
        if (esc) {
            out += char(ZDLE);
            out += char(c ^ 0x40);
            last = c ^ 0x40;
        } else {
            out += char(c);
            last = c;
        }
    }
    return out;
}

// 帧头：type + 4 个 flag 字节（共 5 字节）→ hex 帧
// 结尾 "\r\n"+XON：官方 zshhdr 的标准格式（ZFIN/ZACK 除外），rz 的 zdlread 会跳过 XON
QByteArray hexFrame(int type, const quint8 f[4])
{
    const quint8 hdr[5] = { quint8(type), f[0], f[1], f[2], f[3] };
    const quint16 crc = crc16(hdr, 5);
    QByteArray out = "**\x18" "B";
    for (int i = 0; i < 5; ++i) {
        out += HEXDIGITS[hdr[i] >> 4];
        out += HEXDIGITS[hdr[i] & 0xF];
    }
    out += HEXDIGITS[crc >> 12];
    out += HEXDIGITS[(crc >> 8) & 0xF];
    out += HEXDIGITS[(crc >> 4) & 0xF];
    out += HEXDIGITS[crc & 0xF];
    out += "\r\n";
    if (type != ZFIN && type != ZACK)
        out += '\x11';   // 官方 zshhdr: "Uncork the remote"
    return out;
}

// 帧头：type + 4 个 flag 字节 → binary 帧
// CRC 覆盖 type+flags，发送前折叠两个零字节，高字节在前（官方 zsbhdr 格式）
QByteArray binFrame(int type, const quint8 f[4])
{
    const quint8 hdr[5] = { quint8(type), f[0], f[1], f[2], f[3] };
    const quint16 crc = crc16(hdr, 5);
    QByteArray body;
    body += char(type);
    for (int i = 0; i < 4; ++i)
        body += char(f[i]);
    body += char(crc >> 8);   // 高字节在前——官方 zsbhdr: zsendline(crc>>8) 先于 zsendline(crc)
    body += char(crc & 0xFF);
    return QByteArray("*\x18" "A") + zEscape(body);
}

// 数据子包：data + ZDLE + 帧结束字节 + CRC16（全部转义）
// 关键一：结束字符（0x68~0x6B）前必须显式发 ZDLE！rz 的 zdlread 对普通字符
//   直接当数据返回（快路径 c&0140），不带 ZDLE 前缀 rz 永远读不到子包结尾
// 关键二：CRC 必须高字节在前！官方 zsdata: zsendline(crc>>8) 然后 zsendline(crc)。
//   板子 rz 把两个 CRC 字节累积进校验寄存器后要求归零，顺序发反必然 BadCRC。
//   （这就是之前连续 ZNAK 的真凶——hex 帧头本来就是高前所以一直对，
//    子包发成低前导致板子每次都判校验错）
QByteArray subPacket(const QByteArray &data, unsigned char end)
{
    const QByteArray body = data + char(end);      // CRC 覆盖数据 + 结束字符
    const quint16 crc = crc16(reinterpret_cast<const quint8 *>(body.constData()),
                              body.size());
    QByteArray out = zEscape(data);
    out += char(ZDLE);
    out += char(end);
    out += zEscape(QByteArray(1, char(crc >> 8)));   // 高字节在前
    out += zEscape(QByteArray(1, char(crc & 0xFF)));
    if (end == ZCRCW)
        out += '\x11';   // 官方 zsdata：ZCRCW 子包后补 XON，防止板子软流控卡住
    return out;
}

inline int hexVal(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

// 帧内 4 字节按官方小端序解读：线上第一字节 = ZP0 = 最低字节
// （官方 rclhdr：hdr[ZP0] 是低位；注意 flags[3] 才是 ZF0 文件管理/转换标志位）
quint32 flagsToU32(const quint8 f[4])
{
    return quint32(f[0]) | quint32(f[1]) << 8 | quint32(f[2]) << 16 | quint32(f[3]) << 24;
}
}  // namespace

namespace {
const char *frameName(int t)
{
    switch (t) {
    case 0: return "ZRQINIT";  case 1: return "ZRINIT";  case 2: return "ZSINIT";
    case 3: return "ZACK";     case 4: return "ZFILE";   case 5: return "ZSKIP";
    case 6: return "ZNAK";     case 7: return "ZABORT";  case 8: return "ZFIN";
    case 9: return "ZRPOS";    case 10: return "ZDATA";  case 11: return "ZEOF";
    default: return "其他";
    }
}
}  // namespace

ZmodemSender::ZmodemSender(QObject *parent)
    : QObject(parent)
{
    m_timer.setSingleShot(true);
    connect(&m_timer, &QTimer::timeout, this, [this]() {
        if (--m_retryLeft <= 0) {
            finish(false, QStringLiteral("传输超时，板子无响应"));
        } else if (!m_lastFrame.isEmpty()) {
            sendFrame(m_lastFrame);   // 重发最后一帧
            m_timer.start(5000);
        } else {
            // 没有可重发的帧还超时 = 状态机卡住了，直接收尾，
            // 否则定时器不再启动、界面永远停在"传输中"，键盘也一直锁着
            finish(false, QStringLiteral("等待板子应答超时"));
        }
    });
}

void ZmodemSender::feed(const QByteArray &data)
{
    m_buf += data;
    m_unparsed += data;
    if (m_unparsed.size() > 128)
        m_unparsed.remove(0, m_unparsed.size() - 128);
    parse();
}

void ZmodemSender::parse()
{
    for (;;) {
        // 未激活：扫描 Zmodem 引导特征（宽松版：* + ZDLE + 'B'）
        // 标准 ZRQINIT 是 "**\x18B00..."，个别字节丢失时单星也能命中
        if (m_state == Passive || m_state == WaitFile) {
            const QByteArray pat = QByteArray("*\x18" "B");
            const int idx = m_buf.indexOf(pat);
            if (idx < 0) {
                if (m_buf.size() > 64)
                    m_buf.remove(0, m_buf.size() - 64);   // 保留尾部防半包
                return;
            }
            m_buf.remove(0, idx + pat.size());
            m_buf.insert(0, "B");                         // 补回被吃掉的 'B' 供后续解析
            if (m_state == Passive) {
                m_state = WaitFile;
                // 板子 rz 的邀请帧（ZRINIT/ZRQINIT）收到即可，不必回帧：
                // 它是接收方，等用户选好文件直接发 ZFILE，rz 会以 ZRPOS 应答
                emit zmodemRequested();                   // 请用户选文件
            }
            continue;
        }

        // 传输中：解析板子发来的帧
        int star = m_buf.indexOf('*');
        if (star < 0) {
            if (m_buf.size() > 64)
                m_buf.remove(0, m_buf.size() - 64);
            return;
        }
        if (star > 0)
            m_buf.remove(0, star);                        // 丢掉帧前垃圾
        if (m_buf.startsWith("\x18\x18\x18\x18\x18")) {
            finish(false, QStringLiteral("板子取消了传输"));
            return;
        }

        int type = -1;
        quint8 flags[4] = {0, 0, 0, 0};

        const char hdrTag = (m_buf.size() >= 3) ? m_buf.at(2) : '\0';
        if (m_buf.size() >= 3 && m_buf.at(1) == char(ZDLE)
            && (hdrTag == ZBIN || hdrTag == ZBIN32)) {
            // binary header：type + flags[4] + crc（带转义）
            //   'A' = CRC16：5+2 字节；'C' = CRC32（lrzsz 默认应答格式）：5+4 字节
            const bool use32 = (hdrTag == ZBIN32);
            const int rawLen = use32 ? 9 : 7;
            QByteArray raw;
            int pos = 3;
            while (raw.size() < rawLen && pos < m_buf.size()) {
                unsigned char c = static_cast<unsigned char>(m_buf.at(pos++));
                if (c == ZDLE) {
                    if (pos >= m_buf.size()) return;      // 半包，等更多数据
                    c = static_cast<unsigned char>(m_buf.at(pos++)) ^ 0x40;
                }
                raw += char(c);
            }
            if (raw.size() < rawLen)
                return;
            m_buf.remove(0, pos);
            // CRC 校验：rz 3.48 老版算法有差异，不匹配也接受帧（串口短线误码率低，兼容优先）
            bool crcOk = false;
            if (use32) {
                const quint32 crc = crc32(reinterpret_cast<const quint8 *>(raw.constData()), 5);
                crcOk = (crc & 0xFF) == quint8(raw.at(5))
                     && ((crc >> 8) & 0xFF) == quint8(raw.at(6))
                     && ((crc >> 16) & 0xFF) == quint8(raw.at(7))
                     && ((crc >> 24) & 0xFF) == quint8(raw.at(8));
            } else {
                const quint16 crc = crc16(reinterpret_cast<const quint8 *>(raw.constData()), 5);
                crcOk = (crc & 0xFF) == quint8(raw.at(5)) && (crc >> 8) == quint8(raw.at(6));
            }
            Q_UNUSED(crcOk);
            type = quint8(raw.at(0));
            for (int i = 0; i < 4; ++i)
                flags[i] = quint8(raw.at(1 + i));
        } else if (m_buf.size() >= 3 && m_buf.at(1) == char(ZDLE) && m_buf.at(2) == 'B') {
            // hex header：读到 CR 为止收集 hex 字符。
            // 新 lrzsz 数据段 7 字节（14 hex）、老 rz 3.48 为 8 字节（16 hex，CRC 算法有版本差异），
            // 为兼容老版不做 CRC 校验（串口短线误码率极低，兼容性优先）
            QByteArray raw;
            int pos = 3;
            bool sawCR = false;
            while (pos < m_buf.size()) {
                unsigned char c = static_cast<unsigned char>(m_buf.at(pos++));
                if (c == ZDLE) {
                    if (pos >= m_buf.size()) return;      // 半包
                    c = static_cast<unsigned char>(m_buf.at(pos++)) ^ 0x40;
                }
                if (c == '\r') { sawCR = true; break; }
                if (hexVal(char(c)) >= 0)
                    raw += char(c);
                if (raw.size() >= 18) break;              // 防异常超长
            }
            if (!sawCR)
                return;                                   // 帧未结束，等更多数据
            m_buf.remove(0, pos);
            if (raw.size() < 10)
                continue;                                 // 异常短帧，丢弃
            type = quint8((hexVal(raw.at(0)) << 4) | hexVal(raw.at(1)));
            for (int i = 0; i < 4; ++i)
                flags[i] = quint8((hexVal(raw.at(2 + i * 2)) << 4) | hexVal(raw.at(3 + i * 2)));
        } else {
            m_buf.remove(0, 1);   // 不是帧头，滑过
            continue;
        }

        if (type >= 0) {
            m_unparsed.clear();   // 成功解析出帧，诊断缓冲清零
            m_frameLog += QStringLiteral("%1 ").arg(QString::fromLatin1(frameName(type)));
            onFrame(type, flagsToU32(flags));
            if (m_state == Done || m_state == Failed || m_state == Passive)
                return;
        }
    }
}

void ZmodemSender::onFrame(int type, quint32 flagsVal)
{
    switch (type) {
    case ZRQINIT:
        // rz（接收方）不会发这个；防御性忽略
        break;
    case ZRINIT:
        // 板子 rz 空闲时反复发的邀请帧（等 ZFILE），不是"文件确认"！
        // 唯一有意义的时机：ZEOF 之后 rz 回 ZRINIT 表示文件收妥，进入收尾握手
        if (m_state == AfterEOF)
            sendZFin();
        break;
    case ZACK:
        // ZCRCW 数据子包的应答。rz 发 ZACK 时把「我已经收到多少字节」写进
        // flags（lrz.c: zack() 里的 stohdr(rxbytes)），所以它就是下一个该发的偏移。
        // 必须核对：超时重发后，旧块的 ACK 可能迟到，那时我们已经在等新块的 ACK，
        // 若照单全收就会把"新块已确认"当真 → 直接跳到下一块 →
        // **文件长度对、内容中间缺一块**，这是最难发现的损坏。
        if (m_state == WaitAck) {
            const quint32 expectPos = quint32(m_filePos);
            if (flagsVal != expectPos && flagsVal <= quint32(m_fileData.size())) {
                // 连续 3 次都对不上就退回旧行为（有的老版 rz 把 flags 恒填 0，
                // 死守核对会永远发不动）
                if (++m_ackMismatch < 3) {
                    emit statusChanged(QStringLiteral("忽略一个对不上的确认（板上 @%1 / 本地 @%2）")
                                           .arg(flagsVal).arg(m_filePos));
                    break;
                }
                emit statusChanged(QStringLiteral("确认偏移连不上，按本地进度继续"));
            }
            m_ackMismatch = 0;
            if (m_filePos < m_fileData.size()) {
                sendDataChunk();
            } else {
                // 数据发完：ZEOF（4 字节 = 文件大小，官方 stohdr 小端序：低字节在前）
                const quint32 sz = quint32(m_fileData.size());
                const quint8 f[4] = { quint8(sz), quint8(sz >> 8),
                                      quint8(sz >> 16), quint8(sz >> 24) };
                sendFrame(binFrame(ZEOF, f));
                m_state = AfterEOF;
            }
        } else if (m_state == WaitFileAck) {
            // 少数 rz 实现把 ZFILE 的应答发成 ZACK（不是 ZRPOS），当成"从 0 开始"
            emit statusChanged(QStringLiteral("板子直接确认文件信息，从 0 开始传"));
            m_filePos = 0;
            sendDataChunk();
        }
        break;
    case ZNAK:
        // 板子说"刚才那帧校验错了，重发"。计数保险：反复 ZNAK 说明帧格式
        // 有系统性分歧，无限重发毫无意义——到上限就停下来给诊断
        ++m_znakCount;
        if (m_znakCount >= 8) {
            finish(false, QStringLiteral("板子连续 8 次报帧校验错（ZNAK）"));
            return;
        }
        emit statusChanged(QStringLiteral("板子要求重发（ZNAK 第 %1 次），已重发").arg(m_znakCount));
        resendLast();
        break;
    case ZRPOS: {
        // rz 对 ZFILE 的正式应答（ZRPOS = "从这个偏移开始传"），
        // 数据中断后重传也从这里恢复。
        // ★ AfterEOF 也必须接：ZEOF 发完不代表数据齐了——最后一块若在串口上丢了，
        //   rz 会回 ZRPOS(不完整的位置) 要求补传。旧版这里只认传输中的三种状态，
        //   AfterEOF 的 ZRPOS 被吞掉 → 一直等 ZRINIT 等到超时 → rz 报错退出，
        //   **板上留下一个短了一截的文件**。这是"传完了但文件是坏的"的主要来源。
        if (m_state != WaitFileAck && m_state != WaitAck
            && m_state != WaitZRINIT && m_state != AfterEOF)
            break;
        // 偏移不可能超过文件大小。超了说明帧被串口噪声污染解析错了
        // （接收端为兼容老版 rz 不做 CRC 校验，只能靠这条兜底），直接丢帧等重发
        if (flagsVal > quint32(m_fileData.size())) {
            emit statusChanged(QStringLiteral("板子要求从 @%1 续传，超出文件大小(%2)，已忽略")
                                   .arg(flagsVal).arg(m_fileData.size()));
            break;
        }
        // 保险丝：反复卡在同一偏移说明数据流里有板子端解不了的东西
        // （串口误码或坏转义字节），无限重传毫无意义——4 次就停下来给诊断
        if (m_state != WaitFileAck && flagsVal == m_lastZrposPos) {
            if (++m_zrposCount >= 4) {
                finish(false, QStringLiteral("数据在偏移 %1 处反复被板子拒收（重传 %2 次不过）")
                                  .arg(flagsVal).arg(m_zrposCount));
                return;
            }
        } else {
            m_lastZrposPos = flagsVal;
            m_zrposCount = 0;
        }
        emit statusChanged(QStringLiteral("板子确认开传（ZRPOS @%1），发送数据…").arg(flagsVal));
        m_filePos = qint64(flagsVal);
        sendDataChunk();
        break;
    }
    case ZSKIP:
        finish(false, QStringLiteral("板子跳过了这个文件"));
        break;
    case ZFIN:
        if (m_state == WaitZFIN) {
            sendFrame("OO");
            finish(true, QStringLiteral("上传完成"));
        }
        break;
    default:
        break;   // 其他帧忽略
    }
}

void ZmodemSender::startManual(const QString &path)
{
    if (m_state != Passive && m_state != WaitFile)
        return;
    m_buf.clear();
    if (m_state == Passive)
        m_state = WaitFile;
    sendFile(path);
}

void ZmodemSender::sendFile(const QString &path)
{
    if (m_state != WaitFile)
        return;
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        finish(false, QStringLiteral("无法读取文件：%1").arg(path));
        return;
    }
    // 关键：先记下磁盘上的真实长度，读完再对账。
    // readAll() 遇到读错误/磁盘异常可能只返回前半截而不报错，
    // 那种情况传上去的文件长度是"看起来正常"的错的——这是最隐蔽的损坏源
    const qint64 expectSize = f.size();
    m_fileData = f.readAll();
    const QFileDevice::FileError readErr = f.error();
    f.close();
    if (readErr != QFileDevice::NoError) {
        finish(false, QStringLiteral("读取文件出错（%1），未开始传输")
                          .arg(f.errorString()));
        return;
    }
    if (m_fileData.size() != expectSize) {
        finish(false, QStringLiteral("文件读取不完整：拿到 %1 字节，磁盘上是 %2 字节，未开始传输")
                          .arg(m_fileData.size()).arg(expectSize));
        return;
    }
    // mid(int) 用 int 索引，超过 2GB 会溢出成负数。串口传 64MB 要一个多小时，
    // 属于误操作，直接拦掉比传一半出错好
    constexpr qint64 MAXSZ = 64LL * 1024 * 1024;
    if (expectSize > MAXSZ) {
        finish(false, QStringLiteral("文件 %1 字节，超过 64MB，串口传不完（请改用 U 盘）")
                          .arg(expectSize));
        return;
    }

    m_filePos = 0;
    m_fileName = QFileInfo(path).fileName();
    if (m_fileName.isEmpty() || m_fileName.size() > 64)
        m_fileName = QStringLiteral("file.bin");

    // 清掉上一次传输可能残留的计数/诊断，否则保险丝会带着旧数目提前触发
    m_znakCount = 0;
    m_ackMismatch = 0;
    m_zrposCount = 0;
    m_lastZrposPos = 0;
    m_frameLog.clear();
    m_sentTail.clear();
    m_unparsed.clear();
    m_timer.stop();

    // 检测阶段已回过 ZRINIT（rz 在等 ZFILE），这里直接发 ZFILE
    sendZFile();
}

void ZmodemSender::sendZFile()
{
    // 信息子包：官方格式 = "文件名\0" + "大小(十进制) 修改时间(八进制) 权限(八进制)"
    // 两个关键点（对照 lsz.c:1231-1241 与 lrz.c:1160-1165）：
    // ① 文件名用 NUL('\0') 结尾，数字字段跟在 \0 之后 —— lrz 靠
    //    "nameend = name + 1 + strlen(name)" 在 \0 后面找数字；
    //    如果用空格分隔，整串会被当成文件名（板子上会出现名叫
    //    "blue 14064 0 0" 的怪文件，./blue 反而 not found）
    // ② 大小是十进制 %lu（不是八进制），mtime/mode 是八进制 %lo/%o
    const qint64 sz = m_fileData.size();
    QByteArray info = m_fileName.toLatin1();
    info += '\0';
    info += QByteArray::number(sz);      // 十进制（官方 %lu）
    info += " 0 0";                      // mtime=0  mode=0

    // 先冲一发 XON：防止板子 tty 遗留的软流控冻结吞掉 ZFILE
    emit dataToSend(QByteArray(1, '\x11'));

    // ZCBIN（ZF0=1，二进制传输，不做换行转换否则破坏 ELF）
    // ZF1 = ZF1_ZMCLOB(4)：覆盖已存在文件！官方 lrz 默认"同名文件存在即 ZSKIP 跳过"，
    // 不带这个标志板子上已有的 blue/hello 会瞬间被跳过（SecureCRT 就是带了这个标志才能覆盖）
    // 线上顺序 f[0..3] = ZF3 ZF2 ZF1 ZF0（zmodem.h: ZF0=3 是最后一个字节）
    const quint8 f[4] = {0, 0, 4, 1};
    sendFrame(hexFrame(ZFILE, f) + subPacket(info, ZCRCW));
    m_state = WaitFileAck;
    m_retryLeft = 6;
    m_zrposCount = 0;
    m_lastZrposPos = 0;
    m_timer.start(5000);
    emit progress(0);
}

void ZmodemSender::sendDataChunk()
{
    constexpr int CHUNK = 1024;
    if (m_filePos < 0 || m_filePos > qint64(m_fileData.size()))
        m_filePos = 0;                       // 防御：偏移异常时回到开头，别发垃圾
    // 用 qsizetype 重载，别写 int(m_filePos)——大文件会溢出成负数
    const QByteArray chunk = m_fileData.mid(m_filePos, CHUNK);
    if (chunk.isEmpty()) {
        // 数据已发完（防御）：ZEOF 小端序（官方 stohdr：低字节在前）
        const quint32 sz = quint32(m_fileData.size());
        const quint8 f[4] = { quint8(sz), quint8(sz >> 8),
                              quint8(sz >> 16), quint8(sz >> 24) };
        sendFrame(binFrame(ZEOF, f));
        m_state = AfterEOF;
        return;
    }
    // ZDATA 头部 4 字节 = 本块起始偏移，小端序（lrz.c:1995 会核对它 == bytes_received）
    const quint32 pos = quint32(m_filePos);
    const quint8 f[4] = { quint8(pos), quint8(pos >> 8),
                          quint8(pos >> 16), quint8(pos >> 24) };
    sendFrame(binFrame(ZDATA, f) + subPacket(chunk, ZCRCW));
    m_filePos += chunk.size();
    m_state = WaitAck;
    m_retryLeft = 6;
    m_timer.start(5000);
    emit progress(int(m_filePos * 100 / qMax<qint64>(1, m_fileData.size())));
}

void ZmodemSender::sendZFin()
{
    const quint8 f[4] = {0, 0, 0, 0};
    sendFrame(hexFrame(ZFIN, f));
    m_state = WaitZFIN;
    m_retryLeft = 6;
    m_timer.start(5000);
}

void ZmodemSender::sendFrame(const QByteArray &frame)
{
    m_lastFrame = frame;
    m_sentTail += frame;
    if (m_sentTail.size() > 64)
        m_sentTail.remove(0, m_sentTail.size() - 64);
    emit dataToSend(frame);
}

void ZmodemSender::resendLast()
{
    if (!m_lastFrame.isEmpty())
        sendFrame(m_lastFrame);
    m_timer.start(5000);
}

void ZmodemSender::cancelChoice()
{
    if (m_state == WaitFile) {
        // 发 CAN×5 让板子 rz 退出
        emit dataToSend(QByteArray(5, '\x18'));
        m_state = Passive;
        m_buf.clear();
    } else if (m_state == WaitZRINIT || m_state == WaitFileAck
               || m_state == WaitAck || m_state == AfterEOF) {
        // 传输中取消：CAN×5 + 8×BS，然后结束
        emit dataToSend(QByteArray(5, '\x18') + QByteArray(8, '\x08'));
        finish(false, QStringLiteral("已手动取消传输"));
    }
}

void ZmodemSender::finish(bool ok, const QString &msg)
{
    m_timer.stop();
    m_state = ok ? Done : Failed;
    m_buf.clear();
    m_lastFrame.clear();
    // 失败收尾：发 CAN×5 + BS×8（Zmodem 标准放弃序列）。
    // 板子的 rz 比我们更有耐心（自己要错满 19 次才退），我们不发它就
    // 一直挂在 rz 里不回 shell、终端无回显——用户会觉得"键盘失灵"。
    if (!ok)
        emit dataToSend(QByteArray(5, '\x18') + QByteArray(8, '\x08'));
    QString finalMsg = msg;
    // 成功时把"板上应该长什么样"写清楚：字节数 + 本地 CRC32。
    // Zmodem 本身有逐包 CRC，但用户没法确认板上那坨到底全不全，
    // 给个可对照的数字，板上 `ls -l` / `md5sum` 一比就知道。
    if (ok && !m_fileData.isEmpty()) {
        const quint32 c = crc32(reinterpret_cast<const quint8 *>(m_fileData.constData()),
                                int(m_fileData.size()));
        finalMsg = QStringLiteral("%1（%2 字节，CRC32 %3）")
                       .arg(msg)
                       .arg(m_fileData.size())
                       .arg(QString::number(c, 16).toUpper().rightJustified(8, QLatin1Char('0')));
    }
    // 失败时附带双方字节（hex）+ 应答帧序列，用于定位协议分歧
    if (!ok) {
        static const char *h = "0123456789ABCDEF";
        auto dump = [](const QByteArray &data, int n) {
            QString d;
            for (unsigned char c : data.right(n)) {
                d += h[c >> 4];
                d += h[c & 0xF];
                d += ' ';
            }
            return d.trimmed();
        };
        if (!m_frameLog.isEmpty())
            finalMsg += QStringLiteral("｜板子应答帧序列: %1").arg(m_frameLog.trimmed());
        if (!m_unparsed.isEmpty())
            finalMsg += QStringLiteral("｜板子最近应答: %1").arg(dump(m_unparsed, 48));
        else
            finalMsg += QStringLiteral("｜板子全程无应答（可能已退出：请在板子上按 Ctrl+C 后重新敲 rz，选文件要快）");
        if (!m_sentTail.isEmpty())
            finalMsg += QStringLiteral("｜已发出: %1").arg(dump(m_sentTail, 32));
    }
    m_unparsed.clear();
    m_sentTail.clear();
    m_frameLog.clear();
    m_znakCount = 0;
    m_ackMismatch = 0;
    m_zrposCount = 0;
    m_lastZrposPos = 0;
    m_fileData.clear();
    m_filePos = 0;
    m_lastFrame.clear();
    emit finished(ok, finalMsg);
    m_state = Passive;   // 回到待命，可再次触发
}
