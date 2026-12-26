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
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QImage>
#include <QString>
#include <QElapsedTimer>
#include <QResizeEvent>
#include <QMouseEvent>
#include <QKeyEvent>
#include <QWheelEvent>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <initializer_list>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "config.hpp"
#include "connect_page.hpp"
#include "h264_decoder.hpp"
#include "protocol.hpp"
#include "socket_utils.hpp"
#include "stream_crypto.hpp"

class QFrame;
class QLabel;
class QPushButton;
class QScrollArea;
class QShortcut;
class QStackedWidget;
class QTimer;
class HomePage;
class SessionToolbar;
class FloatingBall;
class ShareHostDialog;
class UpdateChecker;

class RemoteViewer : public QWidget
{
    Q_OBJECT

public:
    explicit RemoteViewer(const AppConfig &config, QWidget *parent = nullptr);
    ~RemoteViewer() override;

    // 命令行或 config.ini 里已经有密钥时，主函数会调用它，行为和以前一样直接去连。
    void start();

private slots:
    void updateFrame(const QByteArray &imageData);
    void updateVideoFrame(QImage image, int compressedBytes);
    void drainPendingFrame();
    void setConnectionStatus(QString status);
    void onConnectClicked();
    void onDisconnectClicked();
    void onFitClicked();
    void onOriginalClicked();
    void onSendFileClicked();
    void onStatsToggled(bool checked);
    void onFullscreenToggled();
    void onBitrateSelected(int bitsPerSecond);
    void onLocalClipboardChanged();

private:
    enum class SessionResult
    {
        Connected,
        ConnectFailed,
        AuthFailed
    };

    struct QueuedCommand
    {
        int cmd = 0;
        std::vector<char> body;
    };

    void buildUi();
    QWidget *buildSessionPage();
    void showHomePage();
    void showConnectPage();
    void showSessionPage();
    void onOpenShareHost();
    void onOpenMobileDrop();
    void onOpenReceiveDir();
    void onOpenSettings();
    void onOpenLogs();
    void onCheckUpdates();
    void onToggleFloatingBall();
    void bringMainWindowToFront();
    void onQuickUriConnect(const QString &rawText);
    void rememberRequestFromConfig();
    void applyScaleMode();
    void positionChrome();
    void setOverlay(bool visible, const QString &title, const QString &detail = {}, bool showBackButton = false);
    void showToast(const QString &text, int durationMs = 4000);
    void applyRemoteClipboard(const QString &text);
    void uploadFile(const QString &localPath);
    void updateInfoLabel();
    void present(const QImage &image);
    void accountFrame(int byteSize);
    void postStatus(const QString &status);
    void sleepInterruptible(int milliseconds);
    void closeCurrentSocket();
    void clearSendQueue();
    void sendLoop();
    void stopSession();
    bool mapToCapture(QPointF pos, int &x, int &y) const;
    void sendCommand(int cmd, const std::vector<char> &body);
    void sendInts(int cmd, std::initializer_list<int32_t> values);
    void sendMouseMove(QPointF pos);
    void sendMouseButton(Qt::MouseButton button, bool down);
    void handleViewportMouse(QMouseEvent *event, bool press, bool release);
    bool eventFilter(QObject *watched, QEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dropEvent(QDropEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void keyReleaseEvent(QKeyEvent *event) override;
    void pace(const VideoPacketMeta &meta);
    SessionResult connectOnce();
    void readUntilDrop();
    QString targetText() const;

    AppConfig config;
    std::mutex socketMu;
    SOCKET serverSock = INVALID_SOCKET;

    std::thread recvThread;
    std::thread sendThread;
    std::thread uploadThread;
    std::mutex sendQueueMu;
    std::condition_variable sendQueueCv;
    std::deque<QueuedCommand> sendQueue;
    std::atomic<bool> running{false};
    std::atomic<bool> uploadingFile{false};
    std::atomic<uint32_t> nextTransferId{1};
    H264Decoder decoder;

    // 单槽最新帧机制：避免解码快于渲染时主线程事件队列无限堆积
    std::mutex latestFrameMu;
    QImage latestPendingFrame;
    int latestPendingBytes = 0;
    bool hasLatestPendingFrame = false;
    std::atomic<bool> frameDrainScheduled{false};

    QString lastRemoteClipboard;

    QElapsedTimer fpsTimer;
    int fpsFrameCount = 0;
    double currentFps = 0.0;
    long long windowBytes = 0;
    double currentKbps = 0.0;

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
    bool fitToWindow = true;
    bool statsVisible = true;

    QStackedWidget *stack = nullptr;
    HomePage *homePage = nullptr;
    ConnectPage *connectPage = nullptr;
    FloatingBall *floatingBall = nullptr;
    ShareHostDialog *shareHostDialog = nullptr;
    UpdateChecker *updateChecker = nullptr;
    QString lastConnectDetail;
    QWidget *sessionPage = nullptr;
    SessionToolbar *toolbar = nullptr;
    QScrollArea *scroll = nullptr;
    QLabel *imageLabel = nullptr;
    QLabel *infoLabel = nullptr;
    QLabel *toastLabel = nullptr;
    QTimer *toastTimer = nullptr;
    QWidget *overlayLabel = nullptr;
    QFrame *overlayCard = nullptr;
    QLabel *overlayTitle = nullptr;
    QLabel *overlayDetail = nullptr;
    QPushButton *overlayBackButton = nullptr;
    QPushButton *overlayRetryButton = nullptr;
    QShortcut *escShortcut = nullptr;
    ConnectRequest lastRequest;
    bool notedRecent = false;

    bool streamClockStarted = false;
    int64_t streamClockFirstPts = 0;
    std::chrono::steady_clock::time_point streamClockStart{};
};
