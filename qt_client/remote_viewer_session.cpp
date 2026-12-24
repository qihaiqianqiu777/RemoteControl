// 一条观看会话：握手、收包、解码、剪贴板/文件回执，以及异步命令发送线程。
// 界面在 remote_viewer.cpp，键鼠坐标在 remote_viewer_input.cpp。
#include "remote_viewer.h"

#include "auth_session.hpp"
#include "log.hpp"

#ifdef REMOTE_HAS_OPENSSL
#include "tls_io.hpp"
#endif

#include <QFile>
#include <QFileInfo>
#include <QLabel>
#include <QMetaObject>

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <utility>
#include <vector>

#ifdef _WIN32
#include <winsock2.h>
#else
#include <sys/socket.h>
#endif

namespace
{

constexpr std::size_t kMaxClientSendQueue = 256;
constexpr std::size_t kFileUploadQueueHighWater = 48;

void shutdownSocketRaw(SOCKET sock)
{
    if (sock == INVALID_SOCKET)
    {
        return;
    }
#ifdef _WIN32
    ::shutdown(sock, SD_BOTH);
#else
    ::shutdown(sock, SHUT_RDWR);
#endif
}

QImage takeFrameImage(DecodedFrame &frame)
{
    if (frame.width <= 0 || frame.height <= 0)
    {
        return {};
    }

    const std::size_t expected =
        static_cast<std::size_t>(frame.width) * static_cast<std::size_t>(frame.height) * 4;
    if (frame.bgraPixels.size() < expected)
    {
        return {};
    }

    auto *owned = new std::vector<unsigned char>(std::move(frame.bgraPixels));
    return QImage(
        owned->data(),
        frame.width,
        frame.height,
        frame.width * 4,
        QImage::Format_ARGB32,
        [](void *p)
        {
            delete static_cast<std::vector<unsigned char> *>(p);
        },
        owned);
}

} // namespace

void RemoteViewer::rememberRequestFromConfig()
{
    lastRequest = {};
    lastRequest.useRelay = !config.relayHost.empty();
    lastRequest.host = config.host;
    lastRequest.port = config.port;
    lastRequest.relayHost = config.relayHost;
    lastRequest.relayPort = config.relayPort;
    lastRequest.room = config.room;
    lastRequest.secret = config.secret;
    lastRequest.useTls = config.useTls && config.relayHost.empty();
    lastRequest.tlsCa = config.tlsCa;
}

void RemoteViewer::onConnectClicked()
{
    if (running)
    {
        return;
    }
    const ConnectRequest request = connectPage->readForm();
    if (!request.error.empty())
    {
        connectPage->setError(QString::fromStdString(request.error));
        return;
    }
    connectPage->setError({});
    if (request.useRelay)
    {
        config.relayHost = request.relayHost;
        config.relayPort = request.relayPort;
        config.room = request.room;
        config.useTls = false;
    }
    else
    {
        config.host = request.host;
        config.port = request.port;
        config.relayHost.clear();
        config.relayPort = 0;
        config.room.clear();
        config.useTls = request.useTls;
        config.tlsCa = request.tlsCa;
    }
    config.secret = request.secret;
#ifdef REMOTE_HAS_OPENSSL
    if (config.useTls && !TlsIo::initClient(config.tlsCa))
    {
        connectPage->setError("TLS 初始化失败，请检查 CA 证书。");
        return;
    }
#else
    if (config.useTls)
    {
        connectPage->setError("当前构建没有 OpenSSL，不能使用 TLS。");
        return;
    }
#endif
    start();
}

QString RemoteViewer::targetText() const
{
    if (!config.relayHost.empty())
    {
        return QString::fromStdString(config.relayHost) + ":" + QString::number(config.relayPort) +
               "/" + QString::fromStdString(config.room);
    }
    return QString::fromStdString(config.host) + ":" + QString::number(config.port);
}

void RemoteViewer::start()
{
    if (running)
    {
        return;
    }
    if (uploadThread.joinable())
    {
        uploadThread.join();
    }
    if (recvThread.joinable())
    {
        recvThread.join();
    }
    if (sendThread.joinable())
    {
        sendThread.join();
    }
    if (!config.hasSecret())
    {
        connectPage->setError("共享密钥至少需要 8 个字符。");
        showConnectPage();
        return;
    }

    rememberRequestFromConfig();
    notedRecent = false;
    totalFrameCount = 0;
    lastFrameSize = 0;
    windowBytes = 0;
    currentKbps = 0.0;
    currentFps = 0;
    fpsFrameCount = 0;
    fpsTimer.restart();
    imageWidth = 0;
    imageHeight = 0;
    lastFrame = {};
    imageLabel->clear();

    {
        std::lock_guard<std::mutex> lock(latestFrameMu);
        latestPendingFrame = {};
        latestPendingBytes = 0;
        hasLatestPendingFrame = false;
    }
    frameDrainScheduled.store(false);
    clearSendQueue();

    running = true;
    const QString target = targetText();
    setWindowTitle("RemoteControl — " + target);
    showSessionPage();
    setOverlay(true, "连接中 " + target, "正在与被控端建立加密通道...", true);
    postStatus("连接中 " + target);

    sendThread = std::thread([this]() { sendLoop(); });

    recvThread = std::thread([this, target]()
                             {
                                 int delayMs = 500;
                                 while (running)
                                 {
                                     postStatus("连接中 " + target);
                                     const SessionResult result = connectOnce();
                                     if (!running)
                                     {
                                         break;
                                     }

                                     if (result == SessionResult::Connected)
                                     {
                                         delayMs = 500;
                                         postStatus("已连接 " + target);
                                         readUntilDrop();
                                         controlReady.store(false);
                                         clearSendQueue();
                                         closeCurrentSocket();
                                         if (!running)
                                         {
                                             break;
                                         }
                                         postStatus("已断开，正在重连");
                                     }
                                     else if (result == SessionResult::AuthFailed)
                                     {
                                         postStatus("认证失败：共享密钥错误");
                                         running = false;
                                         sendQueueCv.notify_all();
                                         break;
                                     }
                                     else
                                     {
                                         postStatus("连接失败，正在重连");
                                         delayMs = std::min(delayMs * 2, 8000);
                                     }

                                     sleepInterruptible(delayMs);
                                 }

                                 running = false;
                                 sendQueueCv.notify_all();
                             });
}

void RemoteViewer::stopSession()
{
    running = false;
    controlReady.store(false);
    clearSendQueue();
    sendQueueCv.notify_all();
    closeCurrentSocket();
    if (uploadThread.joinable())
    {
        uploadThread.join();
    }
    if (sendThread.joinable())
    {
        sendThread.join();
    }
    if (recvThread.joinable())
    {
        recvThread.join();
    }
}

void RemoteViewer::closeCurrentSocket()
{
    std::lock_guard<std::mutex> lock(socketMu);
    shutdownSocketRaw(serverSock);
    SocketUtils::closeSocket(serverSock);
    serverSock = INVALID_SOCKET;
}

void RemoteViewer::clearSendQueue()
{
    std::lock_guard<std::mutex> lock(sendQueueMu);
    sendQueue.clear();
}

void RemoteViewer::sendLoop()
{
    while (true)
    {
        QueuedCommand item;
        {
            std::unique_lock<std::mutex> lock(sendQueueMu);
            sendQueueCv.wait(lock, [this]() {
                return !running.load() || !sendQueue.empty();
            });
            if (!running.load())
            {
                break;
            }
            item = std::move(sendQueue.front());
            sendQueue.pop_front();
        }

        if (!controlReady.load())
        {
            continue;
        }

        std::lock_guard<std::mutex> lock(socketMu);
        if (serverSock == INVALID_SOCKET || !crypto.enabled())
        {
            continue;
        }
        if (!SocketUtils::sendPacket(serverSock, item.cmd, item.body, &crypto))
        {
            shutdownSocketRaw(serverSock);
        }
    }
}

void RemoteViewer::uploadFile(const QString &localPath)
{
    if (!controlReady.load() || !running.load())
    {
        showToast("尚未连接到被控端，无法发送文件");
        return;
    }
    if (uploadingFile.exchange(true))
    {
        showToast("已有文件正在传输中，请稍候...");
        return;
    }

    if (uploadThread.joinable())
    {
        uploadThread.join();
    }

    const QFileInfo info(localPath);
    if (!info.exists() || !info.isFile())
    {
        uploadingFile.store(false);
        showToast("请选择有效的文件（暂不支持直接拖放文件夹）");
        return;
    }

    const uint32_t transferId = nextTransferId.fetch_add(1);
    const QString fileName = info.fileName();
    const uint64_t totalSize = static_cast<uint64_t>(info.size());
    showToast(QString("正在发送 %1 (0%)...").arg(fileName), 0);

    uploadThread = std::thread([this, localPath, fileName, totalSize, transferId]() {
        auto finishGuard = [&]() { uploadingFile.store(false); };

        QFile file(localPath);
        if (!file.open(QIODevice::ReadOnly))
        {
            QMetaObject::invokeMethod(this, [this, fileName]() {
                showToast(QString("无法读取文件: %1").arg(fileName));
            }, Qt::QueuedConnection);
            finishGuard();
            return;
        }

        const QByteArray nameUtf8 = fileName.toUtf8();
        sendCommand(CMD_FILE_BEGIN, Protocol::makeFileBeginBody(
                                        transferId,
                                        totalSize,
                                        std::string(nameUtf8.constData(), static_cast<std::size_t>(nameUtf8.size()))));

        std::vector<char> buf(Protocol::kFileChunkBytes);
        uint64_t sent = 0;
        int lastPercent = -1;

        while (running.load() && controlReady.load() && !file.atEnd())
        {
            // 背压让路：如果发送队列堆积较多，稍等片刻保证键鼠操作依然跟手
            while (running.load() && controlReady.load())
            {
                std::size_t qSize = 0;
                {
                    std::lock_guard<std::mutex> lock(sendQueueMu);
                    qSize = sendQueue.size();
                }
                if (qSize < kFileUploadQueueHighWater)
                {
                    break;
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
            }
            if (!running.load() || !controlReady.load())
            {
                break;
            }

            const qint64 n = file.read(buf.data(), static_cast<qint64>(buf.size()));
            if (n < 0)
            {
                break;
            }
            if (n == 0)
            {
                break;
            }
            sendCommand(CMD_FILE_CHUNK, Protocol::makeFileChunkBody(transferId, buf.data(), static_cast<std::size_t>(n)));
            sent += static_cast<uint64_t>(n);

            const int pct = totalSize > 0 ? static_cast<int>((sent * 100ULL) / totalSize) : 100;
            if (pct != lastPercent && (pct == 100 || pct - lastPercent >= 5))
            {
                lastPercent = pct;
                QMetaObject::invokeMethod(this, [this, fileName, pct]() {
                    showToast(QString("正在发送 %1 (%2%)...").arg(fileName).arg(pct), 0);
                }, Qt::QueuedConnection);
            }
        }

        if (running.load() && controlReady.load() && sent == totalSize)
        {
            sendCommand(CMD_FILE_END, Protocol::makeFileEndBody(transferId));
        }
        else if (running.load())
        {
            QMetaObject::invokeMethod(this, [this, fileName]() {
                showToast(QString("文件发送中断: %1").arg(fileName));
            }, Qt::QueuedConnection);
        }

        finishGuard();
    });
}

RemoteViewer::SessionResult RemoteViewer::connectOnce()
{
    closeCurrentSocket();
    {
        std::lock_guard<std::mutex> lock(socketMu);
        crypto.reset();
    }
    controlReady.store(false);
    captureWidth = 0;
    captureHeight = 0;

    const bool useRelay = !config.relayHost.empty();
    const char *host = useRelay ? config.relayHost.c_str() : config.host.c_str();
    const unsigned short port = useRelay ? config.relayPort : config.port;

    const SOCKET sock = SocketUtils::createTcpSocket();
    if (sock == INVALID_SOCKET)
    {
        return SessionResult::ConnectFailed;
    }

    {
        std::lock_guard<std::mutex> lock(socketMu);
        if (!running)
        {
            SocketUtils::closeSocket(sock);
            return SessionResult::ConnectFailed;
        }
        serverSock = sock;
    }

    if (!SocketUtils::connectToServer(sock, host, port))
    {
        closeCurrentSocket();
        return SessionResult::ConnectFailed;
    }

    SocketUtils::setRecvTimeout(sock, config.recvTimeoutMs);
    SocketUtils::setSendTimeout(sock, config.recvTimeoutMs);

    if (useRelay)
    {
        std::vector<char> hello;
        hello.push_back(2);
        hello.insert(hello.end(), config.room.begin(), config.room.end());
        if (config.room.empty() || !SocketUtils::sendPacket(sock, CMD_RELAY_HELLO, hello))
        {
            Log::warn("relay hello failed");
            closeCurrentSocket();
            return SessionResult::ConnectFailed;
        }

        Packet candidate;
        if (!SocketUtils::recvPacket(sock, candidate) || candidate.header.cmd != CMD_RELAY_CANDIDATE || candidate.body.size() < 4)
        {
            Log::warn("relay candidate missing");
            closeCurrentSocket();
            return SessionResult::ConnectFailed;
        }

        std::string address(candidate.body.begin() + 4, candidate.body.end());
        bool switched = false;
        const auto colon = address.rfind(':');
        if (!address.empty() && colon != std::string::npos && colon > 0)
        {
            int parsedPort = 0;
            char *end = nullptr;
            const long portValue = std::strtol(address.c_str() + colon + 1, &end, 10);
            if (end != address.c_str() + colon + 1 && end != nullptr && *end == '\0' && portValue > 0 && portValue <= 65535)
            {
                parsedPort = static_cast<int>(portValue);
            }
            const std::string ip = address.substr(0, colon);
            if (parsedPort > 0)
            {
                const SOCKET direct = SocketUtils::createTcpSocket();
                if (direct != INVALID_SOCKET &&
                    SocketUtils::connectWithTimeout(direct, ip.c_str(), static_cast<unsigned short>(parsedPort), 800))
                {
                    SocketUtils::sendPacket(sock, CMD_RELAY_CANCEL, {});
                    std::lock_guard<std::mutex> lock(socketMu);
                    SocketUtils::closeSocket(sock);
                    serverSock = direct;
                    switched = true;
                    Log::info("relay candidate reachable, using direct " + address);
                }
                else
                {
                    SocketUtils::closeSocket(direct);
                }
            }
        }

        SOCKET active = INVALID_SOCKET;
        {
            std::lock_guard<std::mutex> lock(socketMu);
            active = serverSock;
        }
        if (!switched)
        {
            if (!SocketUtils::sendPacket(active, CMD_RELAY_PROCEED, {}))
            {
                closeCurrentSocket();
                return SessionResult::ConnectFailed;
            }
            Log::info("using relay forward");
        }
        SocketUtils::setRecvTimeout(active, config.recvTimeoutMs);
        SocketUtils::setSendTimeout(active, config.recvTimeoutMs);
    }

    SOCKET sessionSock = INVALID_SOCKET;
    {
        std::lock_guard<std::mutex> lock(socketMu);
        sessionSock = serverSock;
    }
#ifdef REMOTE_HAS_OPENSSL
    if (config.useTls && !TlsIo::connect(sessionSock))
    {
        closeCurrentSocket();
        return SessionResult::ConnectFailed;
    }
#endif

    if (!AuthSession::authenticateClient(sessionSock, config.secret, crypto))
    {
        closeCurrentSocket();
        return SessionResult::AuthFailed;
    }

    if (!decoder.init())
    {
        Log::error("H264 decoder init failed");
        closeCurrentSocket();
        return SessionResult::ConnectFailed;
    }

    streamClockStarted = false;
    pendingCompressedBytes = 0;
    return SessionResult::Connected;
}

void RemoteViewer::readUntilDrop()
{
    SOCKET sock = INVALID_SOCKET;
    {
        std::lock_guard<std::mutex> lock(socketMu);
        sock = serverSock;
    }

    while (running)
    {
        Packet packet;
        if (sock == INVALID_SOCKET || !SocketUtils::recvPacket(sock, packet, &crypto))
        {
            Log::warn("recv packet failed");
            break;
        }

        if (packet.header.cmd == CMD_HEARTBEAT)
        {
            continue;
        }

        if (packet.header.cmd == CMD_CLIPBOARD_TEXT)
        {
            if (!packet.body.empty() && packet.body.size() <= Protocol::kMaxClipboardBytes)
            {
                const QString text = QString::fromUtf8(packet.body.data(), static_cast<int>(packet.body.size()));
                QMetaObject::invokeMethod(this, [this, text]() {
                    applyRemoteClipboard(text);
                }, Qt::QueuedConnection);
            }
            continue;
        }

        if (packet.header.cmd == CMD_FILE_ACK)
        {
            uint32_t transferId = 0;
            int32_t status = 1;
            std::string msg;
            if (Protocol::parseFileAckBody(packet.body, transferId, status, msg))
            {
                const QString qmsg = QString::fromUtf8(msg.data(), static_cast<int>(msg.size()));
                QMetaObject::invokeMethod(this, [this, status, qmsg]() {
                    if (status == 0)
                    {
                        showToast(QString("文件已保存到被控端: %1").arg(qmsg), 5000);
                    }
                    else
                    {
                        showToast(QString("文件传输失败: %1").arg(qmsg), 5000);
                    }
                }, Qt::QueuedConnection);
            }
            continue;
        }

        if (packet.header.cmd == CMD_STREAM_INFO && packet.body.size() >= 16)
        {
            int32_t values[4]{};
            std::memcpy(values, packet.body.data(), sizeof(values));
            const int captureW = values[0];
            const int captureH = values[1];
            const int encodedW = values[2];
            const int encodedH = values[3];
            QMetaObject::invokeMethod(
                this,
                [this, captureW, captureH, encodedW, encodedH]()
                {
                    captureWidth = captureW;
                    captureHeight = captureH;
                    frameWidth = encodedW;
                    frameHeight = encodedH;
                    controlReady.store(true);
                },
                Qt::QueuedConnection);
            continue;
        }

        if (packet.header.cmd == CMD_SCREEN_FRAME)
        {
            QByteArray imageData(
                packet.body.data(),
                static_cast<int>(packet.body.size()));

            QMetaObject::invokeMethod(
                this,
                [this, imageData]()
                {
                    updateFrame(imageData);
                },
                Qt::QueuedConnection);
            continue;
        }

        if (packet.header.cmd != CMD_VIDEO_PACKET)
        {
            Log::debug("ignore cmd " + std::to_string(packet.header.cmd));
            continue;
        }

        VideoPacketMeta meta{};
        const char *h264 = nullptr;
        std::size_t h264Len = 0;
        if (!Protocol::parseVideoBody(packet.body, meta, h264, h264Len))
        {
            Log::warn("bad video packet");
            continue;
        }

        pendingCompressedBytes += h264Len;

        std::vector<DecodedFrame> decodedFrames;
        const bool keyframe = (meta.flags & Protocol::kVideoFlagKeyframe) != 0;
        if (!decoder.decodePacket(h264, h264Len, decodedFrames))
        {
            if (!keyframe)
            {
                Log::warn("decode h264 packet failed");
                continue;
            }

            Log::warn("keyframe decode failed, resetting decoder");
            if (!decoder.init() || !decoder.decodePacket(h264, h264Len, decodedFrames))
            {
                continue;
            }
        }

        pace(meta);

        if (decodedFrames.empty())
        {
            continue;
        }

        const int compressedBytes = static_cast<int>(std::min<std::size_t>(pendingCompressedBytes, 0x7fffffff));
        pendingCompressedBytes = 0;

        QImage newest = takeFrameImage(decodedFrames.back());
        if (newest.isNull())
        {
            continue;
        }
        {
            std::lock_guard<std::mutex> lock(latestFrameMu);
            latestPendingFrame = std::move(newest);
            latestPendingBytes += compressedBytes;
            hasLatestPendingFrame = true;
        }
        if (!frameDrainScheduled.exchange(true))
        {
            QMetaObject::invokeMethod(this, &RemoteViewer::drainPendingFrame, Qt::QueuedConnection);
        }
    }
}

void RemoteViewer::pace(const VideoPacketMeta &meta)
{
    if (!running || meta.time_base_num <= 0 || meta.time_base_den <= 0)
    {
        return;
    }

    const auto now = std::chrono::steady_clock::now();
    if (!streamClockStarted || meta.pts < streamClockFirstPts)
    {
        streamClockStarted = true;
        streamClockFirstPts = meta.pts;
        streamClockStart = now;
        return;
    }

    const int64_t delta = meta.pts - streamClockFirstPts;
    const int64_t micros = delta * 1000000LL * meta.time_base_num / meta.time_base_den;
    const auto target = streamClockStart + std::chrono::microseconds(micros);
    if (target <= now)
    {
        return;
    }

    const auto frame = std::chrono::microseconds(
        std::max<int64_t>(1000, 1000000LL * meta.time_base_num / meta.time_base_den));
    if (target - now > frame)
    {
        streamClockStart = now - std::chrono::microseconds(micros);
        return;
    }

    const auto deadline = target;
    while (running && std::chrono::steady_clock::now() < deadline)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
}

void RemoteViewer::postStatus(const QString &status)
{
    QMetaObject::invokeMethod(
        this,
        [this, status]()
        {
            setConnectionStatus(status);
        },
        Qt::QueuedConnection);
}

void RemoteViewer::sleepInterruptible(int milliseconds)
{
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(milliseconds);
    while (running && std::chrono::steady_clock::now() < deadline)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
}

void RemoteViewer::sendCommand(int cmd, const std::vector<char> &body)
{
    if (!controlReady.load() || !running.load())
    {
        return;
    }

    {
        std::lock_guard<std::mutex> lock(sendQueueMu);
        if (cmd == CMD_MOUSE_MOVE && !sendQueue.empty() && sendQueue.back().cmd == CMD_MOUSE_MOVE)
        {
            sendQueue.back().body = body;
            return;
        }
        if (sendQueue.size() >= kMaxClientSendQueue)
        {
            if (cmd == CMD_MOUSE_MOVE)
            {
                return;
            }
            sendQueue.pop_front();
        }
        sendQueue.push_back(QueuedCommand{cmd, body});
    }
    sendQueueCv.notify_one();
}

void RemoteViewer::sendInts(int cmd, std::initializer_list<int32_t> values)
{
    std::vector<char> body(values.size() * 4);
    std::size_t offset = 0;
    for (int32_t value : values)
    {
        std::memcpy(body.data() + offset, &value, 4);
        offset += 4;
    }
    sendCommand(cmd, body);
}

void RemoteViewer::onBitrateSelected(int bitsPerSecond)
{
    sendInts(CMD_SET_BITRATE, {bitsPerSecond});
}
