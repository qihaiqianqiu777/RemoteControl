#include "remote_viewer.h"
#include "ui_qt_client.h"

#include "auth_session.hpp"
#include "log.hpp"

#include <QMetaObject>

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <utility>
#include <vector>

namespace
{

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

    // QImage 这里可以只包一层外部指针，不复制像素。
    // 以前必须 image.copy()：像素躺在马上销毁的 QByteArray 里，
    // QPixmap 不能去引用那块已经释放的内存。
    // 现在把 vector 的所有权交给 QImage 的 cleanup。
    // 隐式共享跨线程传一次壳，不再为了保活整帧 memcpy。
    // QPixmap::fromImage 仍会复制一份，那是 QLabel 显示要的。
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

RemoteViewer::RemoteViewer(const AppConfig &config, QWidget *parent)
    : QWidget(parent), ui(new Ui::RemoteViewer), config(config)
{
    ui->setupUi(this);

    setWindowTitle("Remote Desktop Qt Viewer");
    resize(960, 540);

    ui->imageLabel->setAlignment(Qt::AlignCenter);
    ui->imageLabel->setStyleSheet("background-color: black;");
    ui->imageLabel->setGeometry(0, 0, width(), height());

    ui->infoLabel->setStyleSheet(
        "QLabel {"
        "background-color: rgba(0, 0, 0, 160);"
        "color: white;"
        "font-size: 14px;"
        "padding: 8px;"
        "border-radius: 6px;"
        "}");
    ui->infoLabel->resize(260, 130);
    ui->infoLabel->move(width() - ui->infoLabel->width() - 12, 12);
    ui->infoLabel->raise();

    fpsTimer.start();
    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);
    updateInfoLabel();

    if (!decoder.init())
    {
        Log::error("H264 decoder init failed");
    }
}

RemoteViewer::~RemoteViewer()
{
    running = false;
    closeCurrentSocket();

    if (recvThread.joinable())
    {
        recvThread.join();
    }
}

void RemoteViewer::start()
{
    if (recvThread.joinable())
    {
        return;
    }

    running = true;
    recvThread = std::thread([this]()
                             {
                                 int delayMs = 500;
                                 const QString target = config.relayHost.empty()
                                                            ? QString::fromStdString(config.host) + ":" + QString::number(config.port)
                                                            : QString::fromStdString(config.relayHost) + ":" + QString::number(config.relayPort) + "/" + QString::fromStdString(config.room);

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
                                         closeCurrentSocket();
                                         if (!running)
                                         {
                                             break;
                                         }
                                         postStatus("已断开，正在重连");
                                     }
                                     else if (result == SessionResult::AuthFailed)
                                     {
                                         postStatus("认证失败，正在重连");
                                         delayMs = std::min(delayMs * 2, 8000);
                                     }
                                     else
                                     {
                                         postStatus("连接失败，正在重连");
                                         delayMs = std::min(delayMs * 2, 8000);
                                     }

                                     sleepInterruptible(delayMs);
                                 }

                                 running = false; });
}

void RemoteViewer::closeCurrentSocket()
{
    std::lock_guard<std::mutex> lock(socketMu);
    SocketUtils::closeSocket(serverSock);
    serverSock = INVALID_SOCKET;
}

RemoteViewer::SessionResult RemoteViewer::connectOnce()
{
    closeCurrentSocket();
    crypto.reset();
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

            // 切回 Qt 主线程更新 UI，收包线程不碰控件。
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

        // 一帧可能拆成 SPS 和图像两个包。显示出来之前把这些 H.264 字节加在一起。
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

        for (std::size_t index = 0; index < decodedFrames.size(); ++index)
        {
            QImage image = takeFrameImage(decodedFrames[index]);
            if (image.isNull())
            {
                continue;
            }

            // 同一批包只记在最后一帧上，避免一个包解出多帧时把大小重复显示。
            const int shownBytes = (index + 1 == decodedFrames.size()) ? compressedBytes : 0;
            QMetaObject::invokeMethod(
                this,
                [this, image, shownBytes]()
                {
                    updateVideoFrame(image, shownBytes);
                },
                Qt::QueuedConnection);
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
        // 早到超过一帧：重对齐后马上显示，避免网络突发把延迟越堆越高。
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

void RemoteViewer::updateFrame(const QByteArray &imageData)
{
    const QImage image = QImage::fromData(imageData);
    if (image.isNull())
    {
        Log::warn("QImage load failed");
        return;
    }

    imageWidth = image.width();
    imageHeight = image.height();
    lastFrame = image;
    present(image);
    accountFrame(imageData.size());
}

void RemoteViewer::updateVideoFrame(QImage image, int compressedBytes)
{
    if (image.isNull())
    {
        Log::warn("QImage from BGRA failed");
        return;
    }

    imageWidth = image.width();
    imageHeight = image.height();
    lastFrame = std::move(image);
    present(lastFrame);
    accountFrame(compressedBytes);
}

void RemoteViewer::present(const QImage &image)
{
    if (image.isNull() || ui == nullptr || ui->imageLabel == nullptr)
    {
        return;
    }

    const QSize target = ui->imageLabel->size();
    QImage fitted = image;
    if (target.width() > 1 && target.height() > 1)
    {
        fitted = image.scaled(target, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    }

    ui->imageLabel->setPixmap(QPixmap::fromImage(fitted));
}

void RemoteViewer::accountFrame(int byteSize)
{
    lastFrameSize = byteSize;
    totalFrameCount++;
    fpsFrameCount++;

    const qint64 elapsed = fpsTimer.elapsed();
    if (elapsed >= 1000)
    {
        currentFps = fpsFrameCount * 1000.0 / static_cast<double>(elapsed);
        fpsFrameCount = 0;
        fpsTimer.restart();
    }

    updateInfoLabel();
}

void RemoteViewer::setConnectionStatus(QString status)
{
    connectionStatus = std::move(status);
    updateInfoLabel();
}

void RemoteViewer::updateInfoLabel()
{
    const QString compressed = lastFrameSize >= 1024
                                   ? QString("%1 KB").arg(lastFrameSize / 1024.0, 0, 'f', 1)
                                   : QString("%1 B").arg(lastFrameSize);
    const QString text = QString("状态: %1\nFPS: %2\nFrame: %3\nH.264: %4\nRes: %5 x %6")
                             .arg(connectionStatus)
                             .arg(currentFps, 0, 'f', 1)
                             .arg(totalFrameCount)
                             .arg(compressed)
                             .arg(imageWidth)
                             .arg(imageHeight);

    ui->infoLabel->setText(text);
    ui->infoLabel->raise();
}

void RemoteViewer::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);

    if (ui == nullptr)
    {
        return;
    }

    if (ui->imageLabel != nullptr)
    {
        ui->imageLabel->setGeometry(0, 0, width(), height());
    }

    if (ui->infoLabel != nullptr)
    {
        ui->infoLabel->move(width() - ui->infoLabel->width() - 12, 12);
        ui->infoLabel->raise();
    }

    if (!lastFrame.isNull())
    {
        present(lastFrame);
    }
}

bool RemoteViewer::mapToCapture(QPointF pos, int &x, int &y) const
{
    const int shownW = imageWidth > 0 ? imageWidth : frameWidth;
    const int shownH = imageHeight > 0 ? imageHeight : frameHeight;
    const int capW = captureWidth > 0 ? captureWidth : shownW;
    const int capH = captureHeight > 0 ? captureHeight : shownH;
    if (shownW <= 0 || shownH <= 0 || ui == nullptr || ui->imageLabel == nullptr)
    {
        return false;
    }

    const double labelW = ui->imageLabel->width();
    const double labelH = ui->imageLabel->height();
    const double scale = std::min(labelW / shownW, labelH / shownH);
    if (scale <= 0)
    {
        return false;
    }
    const double dispW = shownW * scale;
    const double dispH = shownH * scale;
    const double offX = (labelW - dispW) / 2.0;
    const double offY = (labelH - dispH) / 2.0;
    const double frameX = (pos.x() - offX) / scale;
    const double frameY = (pos.y() - offY) / scale;
    if (frameX < 0 || frameY < 0 || frameX >= shownW || frameY >= shownH)
    {
        return false;
    }

    x = static_cast<int>(frameX * capW / shownW);
    y = static_cast<int>(frameY * capH / shownH);
    if (x >= capW)
    {
        x = capW - 1;
    }
    if (y >= capH)
    {
        y = capH - 1;
    }
    return true;
}

void RemoteViewer::sendCommand(int cmd, const std::vector<char> &body)
{
    if (!controlReady.load())
    {
        return;
    }
    std::lock_guard<std::mutex> lock(socketMu);
    if (serverSock == INVALID_SOCKET || !crypto.enabled())
    {
        return;
    }
    SocketUtils::sendPacket(serverSock, cmd, body, &crypto);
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

void RemoteViewer::sendMouseMove(QPointF pos)
{
    int x = 0;
    int y = 0;
    if (!mapToCapture(pos, x, y))
    {
        return;
    }
    sendInts(CMD_MOUSE_MOVE, {x, y});
}

void RemoteViewer::sendMouseButton(Qt::MouseButton button, bool down)
{
    int id = 0;
    if (button == Qt::LeftButton)
    {
        id = 1;
    }
    else if (button == Qt::MiddleButton)
    {
        id = 2;
    }
    else if (button == Qt::RightButton)
    {
        id = 3;
    }
    if (id == 0)
    {
        return;
    }
    sendInts(CMD_MOUSE_BUTTON, {id, down ? 1 : 0});
}

void RemoteViewer::mouseMoveEvent(QMouseEvent *event)
{
    sendMouseMove(event->position());
    QWidget::mouseMoveEvent(event);
}

void RemoteViewer::mousePressEvent(QMouseEvent *event)
{
    setFocus();
    sendMouseMove(event->position());
    sendMouseButton(event->button(), true);
    QWidget::mousePressEvent(event);
}

void RemoteViewer::mouseReleaseEvent(QMouseEvent *event)
{
    sendMouseMove(event->position());
    sendMouseButton(event->button(), false);
    QWidget::mouseReleaseEvent(event);
}

void RemoteViewer::wheelEvent(QWheelEvent *event)
{
    sendInts(CMD_MOUSE_WHEEL, {event->angleDelta().y()});
    QWidget::wheelEvent(event);
}

void RemoteViewer::keyPressEvent(QKeyEvent *event)
{
    if (!event->isAutoRepeat())
    {
        sendInts(CMD_KEY, {event->key(), 1});
    }
    QWidget::keyPressEvent(event);
}

void RemoteViewer::keyReleaseEvent(QKeyEvent *event)
{
    if (!event->isAutoRepeat())
    {
        sendInts(CMD_KEY, {event->key(), 0});
    }
    QWidget::keyReleaseEvent(event);
}
