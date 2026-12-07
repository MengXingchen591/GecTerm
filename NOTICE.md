# 第三方组件声明 / Third-Party Notices

GecTerm 自身代码以 MIT 许可证发布（见 `LICENSE`）。本项目在构建与分发时使用以下第三方组件。

---

## Qt 6（Qt 6.12.0）

- 官网：https://www.qt.io/
- 源码：https://download.qt.io/official_releases/qt/6.12/
- 许可证：**GNU Lesser General Public License v3 (LGPLv3)**
- 许可证全文：https://www.gnu.org/licenses/lgpl-3.0.txt

本项目使用 Qt 的以下模块：`Qt6::Widgets`、`Qt6::Network`。

### 合规说明

本项目以**动态链接**方式使用 Qt（可执行文件与 Qt 运行库 `Qt6*.dll` 为独立文件），
未修改 Qt 源码，符合 LGPLv3 第 4 条（d）关于动态链接的要求。

- 用户可以自行替换 `Qt6Core.dll` / `Qt6Gui.dll` / `Qt6Widgets.dll` / `Qt6Network.dll`
  等运行库为本项目构建时所用版本的兼容修改版，无需重新编译本项目。
- 若需要自行构建 Qt 或获取对应版本的完整源代码，请访问上方「源码」链接，
  版本号 `6.12.0`，构建目标 `mingw_64`。
- 本项目**不包含** Qt 的静态链接产物。

### 分发说明

仓库中**不存放** Qt 的任何二进制文件。带运行库的 Windows 发布包作为 GitHub Release
附件提供，下载即表示你同时获得本声明与 LGPLv3 许可证文本。

---

## Microsoft Windows API

串口通信使用 Win32 API（`kernel32` / `advapi32`），属于操作系统接口，
通过 Windows SDK 头文件调用，不涉及第三方代码分发。

---

## ZMODEM 协议

ZMODEM 文件传输协议由 Chuck Forsberg（Omen Technology）设计并公开，
协议规范属于公开技术标准，不受著作权保护。

本项目中的 `zmodemsender.cpp` 为**独立实现**，未复制任何现有 ZMODEM 实现的源代码。
仅参考了公开的协议帧格式与状态转移描述。

---

## 字体

界面使用系统已安装字体（Consolas / Microsoft YaHei），仓库中不包含字体文件。

---

*最后更新：2026-11-05*
