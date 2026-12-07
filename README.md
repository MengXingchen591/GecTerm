# GecTerm

> 一个为 ARM 开发板（GEC6818）自制的 Windows 串口终端： Zmodem 传输、 ANSI/VT100 解析、自带命令速查。

![界面预览](docs/screenshot.png)

GEC6818 板子上只有 rz，没有 sz。用普通串口助手传文件，要么速度慢，要么中途一断就得从头再来，偶尔还会出现字节数对得上、程序一跑就崩的静默损坏。
GecTerm 就是为这个场景写的：Zmodem 断点续传加 CRC 校验，进度和失败偏移都显示在界面上，出了问题能直接定位到第几个字节。

---

## 功能

### 文件传输（Zmodem 发送端）

- 完整实现 Zmodem 握手链路：`ZRQINIT → ZRINIT → ZFILE → ZDATA/ZCRCW → ZACK → ZEOF → ZFIN`
- 数据块 CRC16 校验、`ZESC` 控制字符转义、十六进制转义
- 按板子回的 `ZRPOS` 偏移精确重传，支持中断续传
- **陈旧 ACK 识别**：核对应答携带的偏移，防止超时重发后旧 ACK 被误认为新块已确认而跳块
- **卡死保险丝**：同一偏移被反复拒收 4 次即中止并报出偏移，不无限重试

在板子上敲 `rz`，软件自动弹文件选择框。

### 终端

-  ANSI/VT100 子集解析：16 色 SGR、`ESC[J` / `ESC[K`、光标上下左右移动与列定位
- 正确处理 `\b SP \b`（擦除一个字符）与纯 `\b`（仅左移）的语义差异
- 无参 `ESC[J` 按标准实现为 ED0（擦到屏尾），不是清屏
- 大块输出 30ms 合并刷屏，不卡界面

### 串口

- 直接用 Win32 API（`CreateFile` + 重叠 I/O + 独立读线程），不依赖 QtSerialPort
- 连接中可热切换波特率
- 拔出 / 错误自动断开并提示
- 实时收发字节统计

### 命令速查

![命令速查](docs/snippet.png)

- 内置 28 条常用命令，每条带白话说明，可自行增删改
- 搜索框实时过滤，边打边筛
- 终端输入时自动联想匹配的条目
- 卡片点击即复制，数据存本地 `code_snippets.json`，可自行增删改

### 板子状态面板

一键采集远端内存 / 磁盘 / 负载 / 进程数 / 运行时长。采集时用唯一标记包裹命令并静默解析，**不会把回显和中间过程刷进终端**。

---

## 快速开始

### 直接使用（Windows）

直接下载 [`GecTerm_v1.0.zip`](../../releases/download/v1.0/GecTerm_v1.0.zip)（17.5 MB），解压后**进入 `GecTerm` 文件夹**双击 `GecTerm.exe`。

（也可以在 [Releases](../../releases) 页看到全部版本。）

> 必须整个文件夹一起用，只拷 exe 会缺 Qt 运行库打不开。

连板子前需安装 USB 转串口驱动（CH340 / PL2303 / FT232 按板子型号选）。

### 从源码构建

依赖：Qt 6.5+（含 Widgets、Network 模块）、CMake 3.21+、C++17 编译器。

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release \
      -DCMAKE_PREFIX_PATH=/path/to/Qt/6.12.0/mingw_64
cmake --build build
```

Windows + MinGW 环境下已验证（Qt 6.12.0 / MinGW 13.1 / Ninja）。

---

## 使用

1. 选择串口号和波特率（开发板常用 115200），点「打开连接」
2. 板子上敲命令，输出实时显示
3. 要传文件：板子敲 `rz`，软件自动弹出文件选择框
4. 传完在板子上 `ls -l` 对一下字节数

**传大文件前建议先关掉内核打印**，能显著减少串口噪声：

```sh
echo 1 4 1 7 > /proc/sys/kernel/printk
```

---

## 已知限制



- **只有发送方向**：实现了 Zmodem 发送端（板子只需接收），不支持从板子拉文件。
- **不是通用终端**：无 SSH、无 Telnet 之外的协议、无脚本语言。Telnet 仅为基础实现。
- **ANSI 是子集**：不支持 `vim` 这类全屏光标定位应用，宽字符排版不精确。
- **仅 Windows**：串口层用 Win32 API，Linux/macOS 需重写 `serialwin.cpp`。
- **Zmodem 未做**：32 位 CRC、压缩传输、ZMODEM-90 的部分扩展。

如果你的需求是通用终端，请用 SecureCRT、MobaXterm 或 PuTTY。GecTerm 的定位是**针对开发板调试场景的专用工具**。

---

## 项目结构

```
GecTerm/
├── main.cpp              # 入口
├── mainwindow.cpp/.h     # 窗口装配、数据分流、板子状态采集调度
├── serialwin.cpp/.h      # Win32 串口封装（重叠 I/O + 读线程）
├── telnetclient.cpp/.h   # Telnet 客户端
├── terminalview.cpp/.h   # 终端视图 + ANSI/VT100 解析状态机
├── zmodemsender.cpp/.h   # Zmodem 发送端状态机
├── codesidepanel.cpp/.h  # 命令速查面板
├── statuspanel.cpp/.h    # 板子状态面板
└── test_*.cpp            # 离线测试（3 个程序，454 行断言）
```

约 3767 行 C++（不含测试）。

### 测试

无硬件也能跑，用 Qt 的 offscreen 平台：

```bash
# 终端渲染：退格、清屏、光标等 7 个场景
QT_QPA_PLATFORM=offscreen ./test_terminal

# Zmodem 状态机：22 条断言，含陈旧 ACK、ZEOF 后补传
QT_QPA_PLATFORM=offscreen ./test_zmodem

# 命令速查：数据加载、去重、搜索过滤
QT_QPA_PLATFORM=offscreen ./test_snippets
```

---

## 许可证

代码以 [MIT](LICENSE) 发布。

使用 Qt 6（LGPLv3），详见 [NOTICE.md](NOTICE.md)。仓库不含任何 Qt 二进制文件，
带运行库的发布包作为 Release 附件提供，并附完整许可证声明。
