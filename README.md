# RemoteControl

基于 C++ 的 Windows 远程桌面传输项目。服务端用 DXGI 采集桌面、FFmpeg / libx264 编成 H.264，经 TCP 发给 Qt 客户端解码显示。

项目用来学习 Windows 网络编程、DXGI Desktop Duplication、FFmpeg H.264 和 Qt 显示。可以在局域网里看屏幕并操作键鼠。握手之后的画面和键鼠包是加密的。不在同一局域网时，需要自己跑一个 `RemoteRelay`。

---

## 项目功能

已经做了：

* Winsock TCP 服务端和 Qt 客户端
* 自定义数据包，处理粘包和拆包
* 启动时的共享密钥握手。没有密钥的连接在传画面之前会被关掉
* 握手之后用 ChaCha20 加密包体，并用 HMAC 校验。包头仍是明文，用来分帧
* 桌面采集，鼠标在哪块屏就抓哪块屏。Windows 用 DXGI Desktop Duplication，Linux 用 X11 RandR + MIT-SHM
* BGRA 画面编成 H.264
* 低延迟编码参数：`ultrafast`、`zerolatency`、`baseline`、不用 B 帧
* Qt 客户端有连接页和会话窗口。连接页可以填直连地址或中继房间、共享密钥，以及可选的 TLS。成功连过的地址记在「最近连接」里，可以点选回填或删除，不保存密钥。会话工具栏有适应窗口、原始大小、统计、画质、全屏、断开。画质通过 `CMD_SET_BITRATE` 改码率上限。右上角统计里有状态、帧率、分辨率和这一帧的 H.264 大小。命令行或 config.ini 里已经有密钥时，打开窗口会直接连接
* 客户端断线后按指数退避重连
* 直连时 accept 一直开着。一个观看端断开只关掉那一路，别的观看端和进程都还在
* 收发超时。客户端一段时间收不到画面或心跳会重连。观看端没有键鼠输入时，服务端不会把这当成断线
* `config.ini` 和命令行配置地址、端口、密钥、帧率、码率
* 把鼠标指针画进送出的画面。Windows 用 DXGI pointer shape，Linux 用 XFixes
* 观看端用鼠标和键盘操作被控端。Windows 用 SendInput，Linux 用 XTest。字母、数字、标点、小键盘、方向键、Home/End/PageUp/PageDown、CapsLock 都会映射。Shift 和键是分开的两下，标点的移位符号收成同一颗物理键。输入法和多媒体键没有做
* `--max-width` 在编码前缩小画面。发送变慢时服务端会自动把码率往下调，顺畅后再升回去
* 直连时可以同时看的客户端不止一个，大家收同一路编码。新客户端接入时会要一个关键帧
* `RemoteRelay`：双方都主动连到一台都能访问的中继。一个房间一个主机，可以同时转发给多个观看端。每个观看端单独握手、单独加密。中继只转发字节，不保存密钥
* 可选的证书 TLS（`--tls`）。默认关闭。不写这个参数时，仍然是共享密钥握手加 ChaCha20。TLS 只包直连，不包中继
* 启动时向 STUN 服务器发一条 UDP Binding，把这次查询自己看到的映射写进日志，并组播 SSDP 找 UPnP 网关。这不是 TCP 监听端口的映射

还没做：

* 纯 Wayland 采集（PipeWire / xdg-desktop-portal）。开发时的环境只有 X11 会话，没有 Wayland 合成器、PipeWire 和 xdg-desktop-portal，所以没有加没跑过的采集后端。没有 X11 / XWayland 时仍然抓不到屏幕
* 自动把两个内网打通。没有 ICE 连通性检查，发现 IGD 之后也不会发 `AddPortMapping`。这里没有第二张网，也没有家用网关，所以不能声称跨 NAT 已经可用。视频仍是 TCP。两边要能连上中继，或者观看端能连上主机公布的直连地址
* 用 TLS 包住中继。中继要看明文包头才能按房间转发，所以 `--tls` 和 `--relay` 不能一起用
* 输入法和多媒体键。协议传的是键码，不是已经组好的文字，远程输入法对不上；音量这类键也不在现在的映射里

---

## 技术栈

* C++17
* CMake
* Qt 6 Widgets
* Winsock2 / POSIX sockets
* DXGI Desktop Duplication（Windows）
* X11 XShm + RandR（Linux）
* Direct3D 11（Windows）
* FFmpeg
* libx264
* vcpkg
* Visual Studio 2022 MSVC

---

## 项目结构

```txt
RemoteControl
├── common
│   ├── protocol.hpp           # 帧格式。magic 只是帧同步，不是密码
│   ├── auth.hpp               # SHA-256 / HMAC，给启动握手用
│   ├── auth_session.hpp       # 服务端发 nonce，客户端回 HMAC
│   ├── chacha20.hpp           # 握手之后的 ChaCha20
│   ├── stream_crypto.hpp      # 包体密封：计数器、密文、HMAC
│   ├── remote_keys.hpp        # 和 Qt::Key 对齐的键值，服务端不链接 Qt
│   ├── socket_utils.hpp       # TCP 连接、收发、超时。开了 TLS 时走 OpenSSL
│   ├── tls_io.hpp             # 可选的证书 TLS。CMake 找到 OpenSSL 才编进来
│   ├── net_discover.hpp       # 本机 IPv4、STUN Binding、SSDP 发现
│   ├── read_exact.hpp         # 循环读满指定字节
│   ├── config.hpp             # config.ini 和命令行
│   ├── log.hpp                # 分级日志，带时间戳，可写文件
│   ├── bmp_utils.hpp          # BMP 打包，采集探针和测试共用
│   ├── file_utils.hpp
│   ├── h264_encoder.hpp       # H.264 编码，RAII
│   └── h264_decoder.hpp       # H.264 解码，RAII
│
├── server
│   ├── server_main.cpp        # 启动、监听，以及唯一的采集编码循环
│   ├── viewer_hub.hpp         # 观看端握手、键鼠和同一路码流的发送
│   ├── viewer_hub.cpp
│   ├── screen_capture.hpp     # 按系统选择采集实现
│   ├── capture_types.hpp      # 采集结果和黑帧判断
│   ├── dxgi_capture.hpp       # Windows DXGI 采集
│   ├── x11_capture.hpp        # Linux X11 采集
│   ├── input_inject.hpp       # 把观看端的键鼠注入本机
│   └── bgra_scale.hpp         # 编码前按 max_width 缩小 BGRA
│
├── qt_client
│   ├── client_main.cpp
│   ├── remote_viewer.h
│   ├── remote_viewer.cpp      # 连接页、会话页、缩放和统计
│   ├── remote_viewer_session.cpp  # 握手、收包、解码
│   ├── remote_viewer_input.cpp    # 鼠标坐标和键盘转发
│   ├── connect_page.hpp       # 连接页和最近连接列表
│   ├── connect_page.cpp
│   ├── session_toolbar.hpp    # 会话工具栏，含画质档位
│   ├── session_toolbar.cpp
│   ├── recent_store.hpp       # 最近连接的读写，不包含密钥
│   └── recent_store.cpp
│
├── relay
│   ├── relay_main.cpp         # 监听，把每条连接交给房间逻辑
│   ├── relay_session.hpp
│   └── relay_session.cpp      # 控制连接、观看端和数据连接怎么配对
│
├── tools
│   └── capture_text.cpp       # 实验探针 CaptureProbe，只存一张 bmp，不参与传输
│
├── tests
│   ├── protocol_test.cpp      # 协议、HMAC、ChaCha20、键位映射、最近连接。不依赖 Qt / FFmpeg
│   └── linux_key_inject.cpp   # Linux 上把标点和小键盘注入一个测试窗口
│
├── config.example.ini
├── CMakeLists.txt
└── LICENSE                    # MIT
```

`client/client.cpp` 是旧的控制台客户端，不在构建里，而且 IP 也写死了，已经删掉。

`server/Input_control.hpp` 是更早的空壳，函数体是空的，还引用了不存在的 `CMD_SCREEN` / `CMD_MOUSE` / `CMD_KEYBOARD`，所以删掉了。现在的键鼠在 `server/input_inject.hpp`：观看端发 `CMD_MOUSE_*` 和 `CMD_KEY`，服务端注入本机。

---

## 通信协议

一帧由 12 字节包头和包体组成，小端：

```cpp
#pragma pack(push, 1)
struct PacketHeader
{
    int magic;     // 0x55AA77CC，用来识别是不是这个协议
    int cmd;
    int body_len;
};
#pragma pack(pop)
```

`magic` 不是密码。任何人都能在代码里看到它。能看屏幕是因为下面的握手。

当前命令：

```cpp
enum Cmd
{
    CMD_AUTH_CHALLENGE = 100, // 32 字节 nonce
    CMD_AUTH_RESPONSE  = 101, // HMAC-SHA256(secret, nonce)
    CMD_AUTH_OK        = 102,
    CMD_AUTH_FAIL      = 103,
    CMD_HEARTBEAT      = 110,
    CMD_STREAM_INFO    = 120, // 采集宽高和编码宽高，各一个 int32
    CMD_SET_BITRATE    = 130, // 观看端请求码率上限，int32。工具栏的流畅/均衡/高清会发它
    CMD_RELAY_HELLO    = 140, // 角色字节加房间名。1 主机控制，2 观看端，3 主机数据
    CMD_RELAY_ATTACH   = 141, // 中继通知主机：会话号，以及可选的直连地址
    CMD_RELAY_CANDIDATE= 142, // 中继告诉观看端：可以先试的 主机:端口
    CMD_RELAY_CANCEL   = 143, // 观看端直连成功，这一路不用转发
    CMD_RELAY_PROCEED  = 144, // 观看端继续走中继转发
    CMD_SCREEN_FRAME   = 200, // 早期 BMP，主路径不再发
    CMD_VIDEO_PACKET   = 210, // VideoPacketMeta + Annex B
    CMD_MOUSE_MOVE     = 300, // 两个 int32：采集画面里的 x、y
    CMD_MOUSE_BUTTON   = 301, // 两个 int32：按键 1 左 2 中 3 右，以及按下 1 或松开 0
    CMD_MOUSE_WHEEL    = 302, // 一个 int32，Qt 的 angleDelta().y()
    CMD_KEY            = 303, // 两个或三个 int32：Qt 键值、按下 1 或松开 0、可选的修饰位
    CMD_DISCONNECT     = 600
};
```

视频包体最前面是 20 字节：

```cpp
struct VideoPacketMeta
{
    int64_t pts;
    int32_t time_base_num;
    int32_t time_base_den;
    int32_t flags; // bit0 = 关键帧
};
```

后面才是 H.264。编码器显式使用 Annex B，每个 IDR 重复 SPS/PPS，新客户端从关键帧就能开始解。

握手顺序：

```txt
客户端 TCP 连接
    ↓
服务端发送随机 nonce
    ↓
客户端发送 HMAC-SHA256(共享密钥, nonce)
    ↓
服务端常量时间比较
    ↓
成功后才开始采集和编码
```

密钥不会放进数据包。比较通过之后，两边用这次 nonce 派生会话密钥。之后每个包体是计数器、ChaCha20 密文和 16 字节 HMAC。重放和改一个字节都会被丢掉。包头里的命令号和长度仍然看得见，所以这不是 TLS，但抓包的人看不到画面和键鼠内容。

观看端把鼠标和键盘打成 `CMD_MOUSE_*` / `CMD_KEY`。坐标是采集画面里的像素，服务端再加上屏幕原点后注入本机。`CMD_KEY` 的键值是 Qt 的 `key()`。Shift、Ctrl 各自是一次按键。逗号和小于号这种成对符号收成同一颗物理键，避免和已经按下的 Shift 叠成两次。第三个整数是修饰位，只有小键盘那一位现在有用；老客户端不带它也行。输入法组合和多媒体键没有映射。

画面静止时服务端发心跳，避免客户端的接收超时把正常的静止桌面当成断线。观看端不操作时没有键鼠包，服务端的收包超时只用来醒来检查连接，不会主动关掉这一路。

---

## 核心流程

### 服务端

```txt
读取 config.ini / 命令行
    ↓
没有至少 8 字符的密钥就退出
    ↓
直连：监听 0.0.0.0:端口并 accept
中继：观看端连上中继，先收 CMD_RELAY_CANDIDATE。直连成功就发 CMD_RELAY_CANCEL，否则发 CMD_RELAY_PROCEED，然后才是上面的握手。主机另外留着一条控制连接。
    ↓
握手失败就关掉这一路
    ↓
按鼠标所在屏幕初始化采集（Windows DXGI / Linux X11）
    ↓
按 max_width 决定编码尺寸，初始化编码器，第一帧强制 IDR
    ↓
采集、编码，同一路码流发给当前所有观看端
    ↓
某一路发送失败或对端断开：只关掉那一路
```

### 客户端

```txt
打开窗口。没有密钥时停在连接页，填地址和密钥后按“连接”
命令行或 config.ini 里已经有密钥时，跳过这一步直接连接
    ↓
会话页显示“连接中”，完成握手后去掉遮罩
    ↓
失败则指数退避重连，遮罩上显示“连接失败”或“认证失败”
按“断开”回到连接页，不再重连
    ↓
收到视频包后按 pts 做最多一帧的平滑
    ↓
解码线程不碰控件，用 QueuedConnection 回到主线程显示
```

---

## 环境要求

### Windows

```txt
Windows 10 / Windows 11
```

SendInput、DXGI 和 Winsock 都还在代码里。最近这些改动没有在 Windows 上重新编译过。

### Visual Studio

```txt
Visual Studio 2022
MSVC v143
Windows 10/11 SDK
使用 C++ 的桌面开发
```

### Qt

```txt
Qt 6.8.1 MSVC2022 64-bit
```

其他 Qt 6 MSVC 64 位版本也可以，把下面的 `CMAKE_PREFIX_PATH` 指到那一套。

### vcpkg

```powershell
git clone https://github.com/microsoft/vcpkg.git C:\dev\vcpkg
cd C:\dev\vcpkg
.\bootstrap-vcpkg.bat
.\vcpkg install ffmpeg[x264]:x64-windows
```

路径可以不在 `C:\dev\vcpkg`。CMake 不再写死盘符，它使用 vcpkg toolchain 里 `find_package(FFMPEG)` 给出的头文件和库。

### Linux

需要一个 X11 会话（`DISPLAY` 有值）。Wayland 单独跑时服务端抓不到屏幕；开了 XWayland 时可以抓 X11 窗口，抓不到原生 Wayland 画面。没有用 PipeWire，因为现有服务端是同步取一帧 BGRA，XShmGetImage 正好接上。

```bash
sudo apt install build-essential cmake pkg-config \
  qt6-base-dev \
  libavcodec-dev libavutil-dev libswscale-dev libx264-dev \
  libx11-dev libxext-dev libxrandr-dev libxfixes-dev libxtst-dev \
  libssl-dev
```

```bash
cmake -S . -B build
cmake --build build -j
./build/protocol_tests
```

FFmpeg 走 pkg-config，不需要 vcpkg。

---

## 配置和构建

先准备配置。密钥不要提交：

```powershell
copy config.example.ini config.ini
```

把两边的 `secret=` 改成同一个、至少 8 个字符的字符串。`config.ini` 已在 `.gitignore` 里。

`config.example.ini` 里还有这些键，命令行同名参数会盖过文件：

| 键 | 作用 |
| --- | --- |
| `host` / `port` | 直连时客户端要连的地址，默认 `127.0.0.1:9999`。服务端直连时用 `port` 监听 |
| `secret` | 共享密钥，至少 8 个字符 |
| `fps` / `bitrate` | 编码帧率和码率上限 |
| `max_width` | `0` 表示按采集分辨率编码。大于屏幕宽度时无效；更小则先缩小到不超过这个宽度 |
| `relay` | `主机:端口`。填了就先连中继。直连地址仍然可以公布 |
| `room` | 和 `relay` 一起用。一个房间一个主机，观看端可以有多个 |
| `advertise` | `1`（默认）附带本机 `IP:端口`。`0` 或命令行 `--no-advertise` 强制走转发 |
| `tls` | `0`（默认）关闭。`1` 或 `--tls` 在直连上包一层证书 TLS。不能和 `relay` 一起开 |
| `tls_cert` / `tls_key` | 服务端 PEM 证书和私钥。只有 `tls` 打开时才要 |
| `tls_ca` | 客户端用来校验服务端的 CA。自签时就是服务端那张证书 |
| `stun` | `主机:端口`，默认 `stun.l.google.com:19302`。只查询，不改变传输 |
| `recv_timeout_ms` | 收包超时，3000 到 120000，默认 5000 |
| `log_level` / `log_file` | 日志级别和文件 |

Qt Creator 或命令行都要带上 vcpkg toolchain，并把 Qt 放进 `CMAKE_PREFIX_PATH`。下面的路径换成你机器上的：

```powershell
cmake -S . -B build `
  -DCMAKE_TOOLCHAIN_FILE="$env:VCPKG_ROOT\scripts\buildsystems\vcpkg.cmake" `
  -DCMAKE_PREFIX_PATH="$env:QTDIR"
```

构建：

```powershell
cmake --build build --config Debug
```

不依赖 Qt 和 FFmpeg 的协议测试：

```powershell
cmake --build build --config Debug --target protocol_tests
.\build\Debug\protocol_tests.exe
```

---

## 运行方式

两边用同一份密钥。地址默认是 `127.0.0.1`，端口默认 `9999`。命令行会覆盖 `config.ini`。

### 1. 启动服务端

```powershell
.\build\Debug\RemoteServer.exe --secret your-shared-secret
```

服务端监听所有网卡上的端口，但没有密钥的连接看不到画面。

### 2. 启动客户端

同一台机器：

```powershell
.\build\Debug\RemoteQtClient.exe --host 127.0.0.1 --port 9999 --secret your-shared-secret
```

另一台机器把 `--host` 换成服务端的 IP。也可以不带参数打开窗口，在连接页填写主机、端口和密钥再按“连接”。中继模式在同一页选“经中继”。

带了密钥就会直接进入会话页，并显示“连接中 / 已连接 / 已断开 / 认证失败”。断线仍会自动重连，按“断开”才回到连接页。连上之后，这次的主机或中继会出现在连接页的「最近连接」里。点一行只回填地址、房间和是否 TLS，密钥还是要自己填。旁边的「删除」去掉这一条。记录在本机的 `recent_connections.txt`（Linux 在 `~/.config/RemoteControl/`，Windows 在 `%APPDATA%\RemoteControl\`），文件里没有密钥。

会话工具栏：

| 按钮 | 快捷键 | 作用 |
| --- | --- | --- |
| 画质 | | 流畅 0.8 Mbps、均衡 3 Mbps、高清 8 Mbps。发给服务端当码率上限。默认均衡，和服务器原来的 3 Mbps 一样。网慢时服务端仍会再往下调，顺了再升回来 |
| 适应窗口 | Ctrl+0 | 画面按比例铺进窗口 |
| 原始大小 | Ctrl+1 | 按采集分辨率 1:1 显示，不够放就出现滚动条 |
| 统计 | Ctrl+Shift+S | 显示或隐藏右上角的帧率、H.264 大小和分辨率 |
| 全屏 | F11，Esc 退出 | 铺满屏幕，工具栏还在 |
| 断开 | Ctrl+Shift+D | 停止重连并回到连接页 |

这些快捷键只在会话页生效，避免在连接页输入时被吃掉。画面上的鼠标和键盘仍发给被控端；F11、Esc（仅全屏时）和上表里的组合键留给本机。

也可以把这些项写进 `config.ini`，然后直接运行 exe。没有密钥时不会再直接退出。

只想抓一张本地截图、不传输时，运行 `CaptureProbe`。它会在当前目录写 `capture.bmp`，这个文件不应该提交。

### Linux

服务端和客户端都要能访问同一个 `DISPLAY`。先开服务端：

```bash
./build/RemoteServer --secret your-shared-secret
```

再开客户端。带密钥会直接连接；不带密钥则停在连接页：

```bash
./build/RemoteQtClient --host 127.0.0.1 --port 9999 --secret your-shared-secret
./build/RemoteQtClient
```

另一台机器把 `--host` 换成服务端的 IP，并且那台机器自己要有 X11 才能显示窗口。服务端机器必须有 X11，否则没有画面可抓。

缩小后再传：

```bash
./build/RemoteServer --secret your-shared-secret --max-width 1280
```

不在同一局域网、又没有端口映射时，在一台两边都连得上的机器上启动中继，主机和观看端都向外连：

```bash
./build/RemoteRelay --port 9999
./build/RemoteServer --secret your-shared-secret --relay 中继主机:9999 --room demo
./build/RemoteQtClient --secret your-shared-secret --relay 中继主机:9999 --room demo
```

可以再开一个观看端，用同一个 `--room`。每个观看端单独握手。中继不代替打洞，只转发字节。

主机默认会把自己的监听地址告诉中继。观看端连得上这个地址就改走直连，连不上再让中继转发。要在本机专门验证转发时加上 `--no-advertise`，否则观看端会直接连 `127.0.0.1` 或本机网卡，转发路径不会走到。

服务端启动时会向 `stun.l.google.com:19302` 发一条 STUN Binding，并向 `239.255.255.250:1900` 发 SSDP。STUN 返回的是这次 UDP 查询自己的外网地址，不是 `--port` 那个 TCP 端口。没有 IGD 就不会做端口映射，画面也不会改走 UDP。

证书 TLS 是另选的直连方式，默认不用。自签一张证书后：

```bash
openssl req -x509 -newkey rsa:2048 -keyout server.key -out server.crt -days 3 -nodes -subj "/CN=localhost"
./build/RemoteServer --secret your-shared-secret --tls --tls-cert server.crt --tls-key server.key
./build/RemoteQtClient --host 127.0.0.1 --secret your-shared-secret --tls --tls-ca server.crt
```

没写 `--tls` 时仍然是共享密钥加 ChaCha20。`--tls` 不能和 `--relay` 一起用。Windows 上如果 CMake 没找到 OpenSSL，带 `--tls` 会直接报这个构建不能用 TLS。这次没有在 Windows 上重新编译。

---

## 常见问题

### 1. 找不到 `avcodec.lib`

先确认配置时带了 vcpkg toolchain，让 `find_package(FFMPEG)` 填上 `FFMPEG_LIBRARIES`。

如果 toolchain 没有生效，库目录就得自己加进 CMake：

```cmake
target_link_directories(RemoteQtClient
    PRIVATE
    C:/dev/vcpkg/installed/x64-windows/debug/lib
    C:/dev/vcpkg/installed/x64-windows/lib
)
```

并链接：

```cmake
avcodec
avutil
swscale
```

### 2. 找不到 `type_traits`

这是 MSVC 标准库头文件。一般是 Qt Creator 没有正确使用 MSVC Kit。

解决方法：

* 使用 `Desktop Qt 6.x MSVC2022 64bit` Kit
* 不要使用 `Imported Kit`
* 删除旧 build 目录后重新配置
* 确认 Visual Studio 安装了“使用 C++ 的桌面开发”

### 3. Qt 无法直接显示 H.264

`QImage::fromData()` 不能直接显示 H.264。

错误方式：

```cpp
QImage::fromData(h264Data);
```

正确方式：

```txt
H.264 packet
-> FFmpeg 解码
-> BGRA pixels
-> QImage
-> QLabel 显示
```

### 4. DXGI 纹理本身没有鼠标

DXGI Desktop Duplication 抓到的桌面纹理默认不含鼠标指针。`captureFrame` 在拷出 BGRA 之后调用 `drawPointerShapeOnPixels`，把 `GetFramePointerShape` 的彩色或单色光标画进去。Linux 上 `XShmGetImage` 同样不含光标，采集后用 XFixes 的预乘 ARGB 光标画进同一块缓冲。观看端不需要再画一次指针。

远程移动鼠标是另一条路：观看端在画面上点击或移动，发出 `CMD_MOUSE_*`，服务端用 SendInput 或 XTest 注入本机。合成进画面只是为了让对方看见指针。

---

## 日志

默认写到当前目录的 `remote_control.log`，同时打到控制台。级别是 `debug`、`info`、`warn`、`error`。这是项目里的一个小日志头，没有再依赖 spdlog。

每帧的纹理尺寸和包大小是 debug。默认 info 级别不会把 10 fps 的日志刷满。

---

## 许可

MIT。和 AlgorithmVisualization 一致。
