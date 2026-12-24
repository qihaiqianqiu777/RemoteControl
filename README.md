# RemoteControl

基于 C++17 的跨平台（Windows / Linux）低延迟远程桌面工具。服务端用 DXGI（Windows）或 X11（Linux）采集桌面，经 FFmpeg（自动探测 NVENC / QSV / AMF 硬件编码，失败无缝回退 `libx264`）编成 H.264，通过加密 TCP 传给 Qt 6 客户端实时解码显示与控制。

支持局域网直连、一对多观看共享编码流、双向剪贴板同步、文件拖放上传、Windows 系统托盘与开机自启、可选直连 TLS，以及通过自建 `RemoteRelay` 实现跨网转发。

## 项目功能

已经实现：

* **采集与硬件加速编码**：鼠标在哪块屏就抓哪块屏（Windows DXGI Desktop Duplication / Linux X11 RandR + MIT-SHM），自动合成鼠标指针（DXGI Pointer Shape / XFixes）；`sws_scale` 一步完成缩放与色彩空间转换；优先探测 `h264_nvenc` / `h264_qsv` / `h264_amf` 硬件编码并自动回退 `libx264`（`ultrafast` / `zerolatency` / `baseline`，无 B 帧，Annex B 每个 IDR 自带 SPS/PPS）。
* **每观看端异步发送队列与无重建动态码率**：多观看端共享同一路编码，每个观看端拥有独立异步发送线程与 GOP 安全的背压丢帧策略，慢客户端不再拖垮采集循环和其他端；开启 VBV-ABR，根据真实队列水位运行期热调码率（不重建编码器、不强插大 IDR）。
* **双向剪贴板与文件传输**：
  * 支持客户端与被控端之间的 UTF-8 文本剪贴板双向自动同步（带防回环机制；Windows 用原生 Win32 Clipboard API，Linux 在安装 `xclip` 时生效）。
  * 支持从客户端通过工具栏「传文件」按钮或直接拖放文件到画面中上传至被控端（64 KB 分片 + 发送队列让路，默认安全落盘至 `RemoteControl_Received/`，自动清洗路径并防重名覆盖）。
* **Windows 系统托盘与开机自启**：Windows 服务端原生 Win32 托盘常驻（不依赖 Qt），右键可查看在线观看端数、一键隐藏/显示控制台、开关当前用户开机自启（写 `HKCU\...\Run`，无需管理员权限）以及优雅退出。
* **现代暗色 Qt 6 客户端**：
  * 连接页采用分段式「局域网直连 / 跨网中继」切换、内联密钥显示开关、TLS 配置区和带协议徽章的「最近连接」卡片（仅保存地址，不保存密钥）。
  * 会话页顶部配备状态药丸徽章、5 档画质预设（0.5–15 Mbps）、适应/1:1 缩放切换、传文件按钮、等宽字体实时帧率/码率 HUD，以及带返回按钮的居中状态卡片。
  * 客户端命令采用独立异步发送线程（连续鼠标移动自动合并）、渲染采用单槽「仅保留最新帧」机制防堆积；共享密钥认证失败时停止无效重连并提示修改密钥。
* **键鼠控制与断线防卡键**：支持鼠标移动/点击/滚轮与键盘映射（Windows `SendInput` / Linux `XTest`），服务端按观看端追踪已按下的键位与鼠标按键，异常断线时自动释放避免卡键。
* **加密与中继**：
  * 启动时通过 32 字节随机 nonce + HMAC-SHA256 完成共享密钥握手，之后所有包体使用 ChaCha20 + HMAC-SHA256 密封；直连模式支持可选 OpenSSL TLS（`--tls`）。
  * `RemoteRelay` 使用 `poll()` / `WSAPoll()` 替代 `select()`，支持主机控制连接心跳保活与空闲房间自动清理；默认附带候选直连地址，直连可达自动切换直连，否则无缝走中继转发。
* **一键打包与自动发版**：内置 Windows / Linux 本地打包脚本（`scripts/`）与 GitHub Actions 自动构建发版工作流（`.github/workflows/release.yml`）。

尚未实现（路线图）：

* 纯 Wayland 原生采集与输入（PipeWire + `xdg-desktop-portal` / `libei`）
* UDP / QUIC 视频传输与完整 ICE NAT 打洞（当前视频流走 TCP，跨网需经中继或公网端口映射）
* 音频采集与 Opus 回传
* Windows Service 级锁屏/UAC 穿透、输入法组字同步与多媒体键

## 技术栈

* C++17 / CMake 3.16+
* Qt 6 Widgets
* FFmpeg（`libavcodec`、`libavutil`、`libswscale`）+ `libx264` / NVENC / QSV / AMF
* Winsock2 / POSIX sockets + OpenSSL（可选直连 TLS）
* Windows：DXGI Desktop Duplication + Direct3D 11 + `SendInput` + Win32 Clipboard / Shell Tray
* Linux：X11（`RandR` / `MIT-SHM` / `XFixes` / `XTest`）

## 项目结构

```txt
RemoteControl
├── .github/workflows
│   └── release.yml            # GitHub Actions 自动构建与打包 Windows / Linux 发布包
├── scripts
│   ├── package_windows.ps1    # Windows 一键打包便携版 ZIP（windeployqt + DLL）
│   └── package_linux.sh       # Linux 一键编译并打包 tar.gz
├── common
│   ├── protocol.hpp           # 12 字节帧协议、视频/剪贴板/文件传输编解码辅助
│   ├── auth.hpp               # SHA-256 / HMAC
│   ├── auth_session.hpp       # 服务端 nonce 挑战与客户端 HMAC 响应
│   ├── chacha20.hpp           # ChaCha20 流加密
│   ├── stream_crypto.hpp      # Encrypt-then-MAC 包体密封（防重放与篡改）
│   ├── remote_keys.hpp        # Qt::Key 映射表（服务端不依赖 Qt）
│   ├── socket_utils.hpp       # 跨平台 TCP 收发与超时封装
│   ├── tls_io.hpp             # 可选 OpenSSL TLS（仅直连）
│   ├── net_discover.hpp       # 本机 IPv4、STUN Binding、SSDP 网关探测
│   ├── read_exact.hpp         # 定长读取
│   ├── config.hpp             # config.ini 与命令行参数解析
│   ├── log.hpp                # 分级日志（控制台 + 文件）
│   ├── bmp_utils.hpp          # BMP 打包（探针与测试共用）
│   ├── file_utils.hpp
│   ├── h264_encoder.hpp       # H.264 编码（硬编自动探测 + 动态码率 + 一步缩放）
│   └── h264_decoder.hpp       # H.264 解码
├── server
│   ├── server_main.cpp        # 服务端入口、采集编码主循环、队列 ABR、托盘与剪贴板线程
│   ├── viewer_hub.hpp/.cpp    # 每观看端异步发送队列、背压丢帧、断线防卡键与消息分发
│   ├── clipboard_sync.hpp     # 服务端剪贴板读写与防回环
│   ├── file_transfer.hpp      # 服务端文件分片接收、路径清洗与断线清理
│   ├── win_tray.hpp           # Windows 原生系统托盘与 HKCU 开机自启
│   ├── screen_capture.hpp     # 平台采集抽象
│   ├── capture_types.hpp      # 采集状态与黑帧检测
│   ├── dxgi_capture.hpp       # Windows DXGI 采集
│   ├── x11_capture.hpp        # Linux X11 采集
│   ├── input_inject.hpp       # 键鼠事件注入
│   └── bgra_scale.hpp         # 备用 BGRA 缩放工具
├── qt_client
│   ├── client_main.cpp        # 客户端入口
│   ├── remote_viewer.h/.cpp   # 主窗口、暗色主题、HUD、剪贴板监听与拖放上传
│   ├── remote_viewer_session.cpp # 异步发包线程、单槽最新帧、文件分片上传与解码
│   ├── remote_viewer_input.cpp   # 鼠标坐标映射与键盘转发
│   ├── connect_page.hpp/.cpp  # 分段式连接页与最近连接卡片
│   ├── session_toolbar.hpp/.cpp  # 顶部工具栏（画质/缩放/传文件/HUD/全屏/断开）
│   └── recent_store.hpp/.cpp  # 最近连接持久化（不存密钥）
├── relay
│   ├── relay_main.cpp         # 中继服务入口
│   └── relay_session.hpp/.cpp # 房间配对、poll() 转发、控制连接心跳与空闲清理
├── tools
│   └── capture_text.cpp       # CaptureProbe 本地单帧截图探针
├── tests
│   ├── protocol_test.cpp      # 无 Qt/FFmpeg 依赖的协议与加密单元测试
│   └── linux_key_inject.cpp   # Linux XTest 注入测试
├── config.example.ini
├── CMakeLists.txt
└── LICENSE                    # MIT
```

## 通信协议

每帧由 12 字节小端包头和包体组成（`magic = 0x55AA77CC`，仅用于帧同步；权限由握手密钥决定，握手后包体走 ChaCha20 + HMAC-SHA256）：

```cpp
enum Cmd
{
    CMD_AUTH_CHALLENGE = 100, // 32 字节 nonce
    CMD_AUTH_RESPONSE  = 101, // HMAC-SHA256(secret, nonce)
    CMD_AUTH_OK        = 102,
    CMD_AUTH_FAIL      = 103,
    CMD_HEARTBEAT      = 110, // 静止画面保活心跳（1.5s 间隔）
    CMD_STREAM_INFO    = 120, // 采集宽高和编码宽高，各一个 int32
    CMD_SET_BITRATE    = 130, // 观看端请求码率上限（bit/s）
    CMD_RELAY_HELLO    = 140, // 中继握手：角色字节 + 房间名
    CMD_RELAY_ATTACH   = 141, // 中继通知主机建立数据连接
    CMD_RELAY_CANDIDATE= 142, // 中继下发候选直连地址
    CMD_RELAY_CANCEL   = 143, // 观看端直连成功，取消转发
    CMD_RELAY_PROCEED  = 144, // 继续走中继转发
    CMD_SCREEN_FRAME   = 200, // 早期 BMP 兼容命令
    CMD_VIDEO_PACKET   = 210, // 20 字节 VideoPacketMeta + Annex B H.264
    CMD_MOUSE_MOVE     = 300, // 采集坐标系 x, y
    CMD_MOUSE_BUTTON   = 301, // 1 左 2 中 3 右 + down(1/0)
    CMD_MOUSE_WHEEL    = 302, // angleDelta().y()
    CMD_KEY            = 303, // Qt::Key + down(1/0) + 可选修饰位
    CMD_CLIPBOARD_TEXT = 400, // 双向 UTF-8 文本剪贴板（上限 256 KB）
    CMD_FILE_BEGIN     = 410, // uint32 transferId + uint64 totalSize + UTF-8 basename
    CMD_FILE_CHUNK     = 411, // uint32 transferId + 64 KB 分片数据
    CMD_FILE_END       = 412, // uint32 transferId
    CMD_FILE_ACK       = 413, // uint32 transferId + int32 status(0=成功) + UTF-8 消息
    CMD_DISCONNECT     = 600
};
```

## 配置说明

复制示例配置并填写双方一致的共享密钥（至少 8 个字符；`config.ini` 已在 `.gitignore` 中）：

```powershell
copy config.example.ini config.ini
```

常用配置项（命令行同名参数优先级高于 `config.ini`）：

| 键 / 命令行参数 | 默认值 | 说明 |
| --- | --- | --- |
| `host` / `port` | `127.0.0.1` / `9999` | 直连地址与端口 |
| `secret` | 无（必填） | 共享密钥，至少 8 个字符 |
| `fps` / `bitrate` | `10` / `3000000` | 采集编码帧率与初始码率上限（bit/s） |
| `max_width` | `0` | 最大编码宽度，`0` 表示不缩放 |
| `hw_encode` / `--no-hw-encode` | `1`（开启） | 自动探测 NVENC/QSV/AMF 硬件编码，失败回退 `libx264` |
| `tray` / `--no-tray` | `1`（开启） | Windows 服务端系统托盘与开机自启菜单 |
| `receive_dir` | `RemoteControl_Received` | 服务端接收客户端上传文件的保存目录 |
| `relay` / `room` | 空 | 跨网中继 `主机:端口` 与房间名 |
| `advertise` / `--no-advertise` | `1` | 中继模式下是否附带本机直连地址 |
| `tls` / `tls_cert` / `tls_key` / `tls_ca` | 关闭 | 直连模式可选 OpenSSL TLS（不可与 `relay` 同开） |
| `recv_timeout_ms` | `5000` | 收包超时（3000–120000 ms） |
| `log_level` / `log_file` | `info` / `remote_control.log` | 日志级别与输出路径 |

## 构建与打包

### 方式一：GitHub Actions 自动打包（最省事）

仓库内置 `.github/workflows/release.yml`：
1. 推送代码后在 GitHub 仓库的 **Actions → Build & Package Release** 点击 **Run workflow**，即可在 Artifacts 中下载打包好的 `RemoteControl-windows-x64.zip`（已含 `RemoteQtClient.exe`、`RemoteServer.exe`、`RemoteRelay.exe` 及全部 Qt6/FFmpeg/OpenSSL DLL）和 `RemoteControl-linux-x64.tar.gz`。
2. 推送版本标签（例如 `git tag v0.2.0 && git push origin v0.2.0`）会自动创建 GitHub Release 并附带双平台压缩包。

### 方式二：Windows 本地构建与便携版打包

环境要求：Visual Studio 2022（C++ 桌面开发）、Qt 6（MSVC 64-bit）、vcpkg 安装 `ffmpeg[x264]:x64-windows`（可选 `openssl:x64-windows`）。

```powershell
cmake -S . -B build `
  -DCMAKE_TOOLCHAIN_FILE="$env:VCPKG_ROOT\scripts\buildsystems\vcpkg.cmake" `
  -DCMAKE_PREFIX_PATH="$env:QTDIR"
cmake --build build --config Release --parallel
ctest --test-dir build -C Release --output-on-failure

# 一键打包成含全部运行库 DLL 的绿色便携版 ZIP（输出在 dist/）
.\scripts\package_windows.ps1 -BuildDir build\Release -OutDir dist -QtBinDir "$env:QTDIR\bin"
```

### 方式三：Linux 本地构建与打包

```bash
sudo apt install build-essential cmake pkg-config \
  qt6-base-dev libavcodec-dev libavutil-dev libswscale-dev libx264-dev \
  libx11-dev libxext-dev libxrandr-dev libxfixes-dev libxtst-dev libssl-dev xclip

chmod +x scripts/package_linux.sh
./scripts/package_linux.sh
```

## 运行方式

### 1. 局域网直连

```powershell
# 被控端（Windows 默认启动系统托盘，右键可隐藏控制台或勾选开机自启）
.\RemoteServer.exe --secret your-shared-secret --fps 30

# 控制端（不带参数直接打开图形连接页，带 --secret 直接进入会话）
.\RemoteQtClient.exe
```

### 2. 跨网中继

```bash
# 公网中继机
./RemoteRelay --port 9999

# 被控端与控制端使用同一个 --room 和 --secret
./RemoteServer --secret your-shared-secret --relay 中继主机:9999 --room demo
./RemoteQtClient --secret your-shared-secret --relay 中继主机:9999 --room demo
```

### 3. 会话快捷键与操作

| 功能 | 操作 / 快捷键 | 说明 |
| --- | --- | --- |
| 画质切换 | 工具栏下拉框 | 极速 0.5M / 流畅 1.5M / 均衡 3M / 高清 8M / 原画 15M，动态热生效 |
| 适应窗口 / 1:1 | `Ctrl+0` / `Ctrl+1` | 切换等比缩放与原始分辨率滚动视图 |
| 发送文件 | 点击「传文件」或直接拖放文件到画面 | 分片上传至被控端 `RemoteControl_Received/` |
| 剪贴板同步 | 自动 | 任一端复制文本后自动同步到另一端 |
| 统计 HUD | `Ctrl+Shift+S` | 显示/隐藏右上角帧率、实时码率、单帧大小与分辨率 |
| 全屏 | `F11` / `Esc` | 切换全屏模式 |
| 断开 | `Ctrl+Shift+D` | 断开会话并返回连接页 |

## 许可

MIT License

## 手机端与跨端互传（V2.1 新增）

### 1. 腾讯会议风主界面与手机扫码互传（免装 App）
- 桌面客户端启动后默认进入双栏主界面：左侧提供 **远程控制 / 共享本机 / 手机互传 / 接收目录** 四个快捷入口，右侧展示实时时间、局域网 IP、本机被控状态与最近连接。
- 点击 **「手机互传」** 会临时启动内置局域网 HTTP 服务并生成高对比度二维码，iPhone 与安卓手机直接扫码即可双向传照片/大文件（64 KB 流式写盘）以及互传文本剪贴板，关闭窗口自动停服。

### 2. 原生 Android 客户端（`android_client/`）
- 使用 Kotlin + Android 原生 `MediaCodec` 硬件解码 H.264，完全兼容桌面端 ChaCha20 + HMAC-SHA256 加密握手、直连与 `RemoteRelay` 中继模式。
- 支持 **触控板模式**（单指移动、单指轻点左键、双指轻点右键、双指上下滚轮）与 **直触模式** 自由切换，内置快捷按键、剪贴板双向同步与手机文件直传电脑。
- 推送 `v*` 标签后，GitHub Actions 会自动编译并在 Release 中同步发布 `RemoteControl-android.apk`。
