#pragma once

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#endif

#include <QWidget>
#include <QLabel>
#include <QImage>
#include <QPixmap>
#include <QByteArray>
#include <QString>
#include <QElapsedTimer>
#include <QResizeEvent>
#include <QMouseEvent>
#include <QKeyEvent>
#include <QWheelEvent>

#include <atomic>
#include <chrono>
#include <mutex>
#include <string>
#include <thread>

#include "config.hpp"
#include "h264_decoder.hpp"
#include "protocol.hpp"
#include "socket_utils.hpp"
#include "stream_crypto.hpp"

#include <cstdint>
#include <initializer_list>
#include <vector>

QT_BEGIN_NAMESPACE
namespace Ui
{
class RemoteViewer;
}
QT_END_NAMESPACE

class RemoteViewer : public QWidget
{
    Q_OBJECT

public:
    explicit RemoteViewer(const AppConfig &config, QWidget *parent = nullptr);
    ~RemoteViewer() override;

    void start();

private slots:
    void updateFrame(const QByteArray &imageData);
    void updateVideoFrame(QImage image, int compressedBytes);
    void setConnectionStatus(QString status);

private:
    enum class SessionResult
    {
        Connected,
        ConnectFailed,
        AuthFailed
    };

    void updateInfoLabel();
    void resizeEvent(QResizeEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void keyReleaseEvent(QKeyEvent *event) override;
    bool mapToCapture(QPointF pos, int &x, int &y) const;
    void sendCommand(int cmd, const std::vector<char> &body);
    void sendInts(int cmd, std::initializer_list<int32_t> values);
    void sendMouseMove(QPointF pos);
    void sendMouseButton(Qt::MouseButton button, bool down);
    void present(const QImage &image);
    void accountFrame(int byteSize);
    void postStatus(const QString &status);
    void sleepInterruptible(int milliseconds);
    void closeCurrentSocket();
    void pace(const VideoPacketMeta &meta);
    SessionResult connectOnce();
    void readUntilDrop();

    std::unique_ptr<Ui::RemoteViewer> ui;
    AppConfig config;
    std::mutex socketMu;
    SOCKET serverSock = INVALID_SOCKET;

    std::thread recvThread;
    std::atomic<bool> running{false};
    H264Decoder decoder;

    QElapsedTimer fpsTimer;
    int fpsFrameCount = 0;
    double currentFps = 0.0;

    long long totalFrameCount = 0;
    int lastFrameSize = 0;
    std::size_t pendingCompressedBytes = 0;
    StreamCipher crypto;
    int captureWidth = 0;
    int captureHeight = 0;
    int frameWidth = 0;
    int frameHeight = 0;
    std::atomic<bool> controlReady{false};
    int imageWidth = 0;
    int imageHeight = 0;
    QString connectionStatus = "未连接";
    QImage lastFrame;

    bool streamClockStarted = false;
    int64_t streamClockFirstPts = 0;
    std::chrono::steady_clock::time_point streamClockStart{};
};
