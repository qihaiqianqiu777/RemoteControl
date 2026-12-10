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
#include <QImage>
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

class QCheckBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QRadioButton;
class QScrollArea;
class QShortcut;
class QSpinBox;
class QStackedWidget;
class QWidget;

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
    void setConnectionStatus(QString status);
    void onConnectClicked();
    void onDisconnectClicked();
    void onModeChanged();
    void onBrowseCa();
    void onFitClicked();
    void onOriginalClicked();
    void onStatsToggled(bool checked);
    void onFullscreenToggled();

private:
    enum class SessionResult
    {
        Connected,
        ConnectFailed,
        AuthFailed
    };

    void buildUi();
    QWidget *buildConnectPage();
    QWidget *buildSessionPage();
    void showConnectPage();
    void showSessionPage();
    bool applyForm();
    void setFormError(const QString &text);
    void applyScaleMode();
    void positionChrome();
    void setOverlay(bool visible, const QString &text);
    void updateInfoLabel();
    void present(const QImage &image);
    void accountFrame(int byteSize);
    void postStatus(const QString &status);
    void sleepInterruptible(int milliseconds);
    void closeCurrentSocket();
    void stopSession();
    bool mapToCapture(QPointF pos, int &x, int &y) const;
    void sendCommand(int cmd, const std::vector<char> &body);
    void sendInts(int cmd, std::initializer_list<int32_t> values);
    void sendMouseMove(QPointF pos);
    void sendMouseButton(Qt::MouseButton button, bool down);
    void handleViewportMouse(QMouseEvent *event, bool press, bool release);
    bool eventFilter(QObject *watched, QEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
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
    bool fitToWindow = true;
    bool statsVisible = true;

    QStackedWidget *stack = nullptr;
    QWidget *connectPage = nullptr;
    QWidget *sessionPage = nullptr;
    QRadioButton *directRadio = nullptr;
    QRadioButton *relayRadio = nullptr;
    QWidget *directFields = nullptr;
    QWidget *relayFields = nullptr;
    QWidget *tlsFields = nullptr;
    QLineEdit *hostEdit = nullptr;
    QSpinBox *portSpin = nullptr;
    QLineEdit *secretEdit = nullptr;
    QCheckBox *showSecretCheck = nullptr;
    QLineEdit *relayHostEdit = nullptr;
    QSpinBox *relayPortSpin = nullptr;
    QLineEdit *roomEdit = nullptr;
    QCheckBox *tlsCheck = nullptr;
    QLineEdit *caEdit = nullptr;
    QLabel *formError = nullptr;
    QScrollArea *scroll = nullptr;
    QLabel *imageLabel = nullptr;
    QLabel *infoLabel = nullptr;
    QLabel *overlayLabel = nullptr;
    QLabel *statusDot = nullptr;
    QLabel *statusText = nullptr;
    QPushButton *fitButton = nullptr;
    QPushButton *originalButton = nullptr;
    QPushButton *statsButton = nullptr;
    QPushButton *fullButton = nullptr;
    QShortcut *escShortcut = nullptr;

    bool streamClockStarted = false;
    int64_t streamClockFirstPts = 0;
    std::chrono::steady_clock::time_point streamClockStart{};
};
