// 窗口本身：连接页、会话页、缩放和统计。
// 收发包在 remote_viewer_session.cpp，键鼠在 remote_viewer_input.cpp。
#include "remote_viewer.h"

#include "auth_session.hpp"
#include "log.hpp"
#include "session_toolbar.hpp"

#ifdef REMOTE_HAS_OPENSSL
#include "tls_io.hpp"
#endif

#include <QFrame>
#include <QLabel>
#include <QMetaObject>
#include <QPixmap>
#include <QScrollArea>
#include <QShortcut>
#include <QStackedWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <utility>
#include <vector>

namespace
{


QShortcut *sessionShortcut(QWidget *parent, const QKeySequence &keys, const std::function<void()> &fn)
{
    auto *shortcut = new QShortcut(keys, parent);
    shortcut->setContext(Qt::WidgetWithChildrenShortcut);
    shortcut->setEnabled(false);
    QObject::connect(shortcut, &QShortcut::activated, parent, fn);
    return shortcut;
}

} // namespace

RemoteViewer::RemoteViewer(const AppConfig &config, QWidget *parent)
    : QWidget(parent), config(config)
{
    buildUi();
    setWindowTitle("RemoteControl");
    resize(1080, 680);
    setMinimumSize(760, 520);
    fpsTimer.start();
    setFocusPolicy(Qt::StrongFocus);
    updateInfoLabel();

    if (!decoder.init())
    {
        Log::error("H264 decoder init failed");
    }
}

RemoteViewer::~RemoteViewer()
{
    stopSession();
}

void RemoteViewer::buildUi()
{
    setStyleSheet(
        "QWidget { color: #e8edf7; font-size: 14px; }"
        "QWidget#connectPage, QWidget#sessionPage { background: #141820; }"
        "QFrame#connectCard { background: #222836; border: 1px solid #31384a; border-radius: 18px; }"
        "QFrame#toolbar { background: #1b2130; border: none; border-bottom: 1px solid #2c3344; }"
        "QLabel#appTitle { font-size: 26px; font-weight: 700; background: transparent; }"
        "QLabel#appSubtitle, QLabel#hintLabel { color: #a7b0c3; background: transparent; }"
        "QLabel#fieldLabel { color: #c5cedf; background: transparent; font-size: 12px; }"
        "QLabel#formError { color: #ff8f8f; background: transparent; }"
        "QLabel#statusText { background: transparent; }"
        "QLabel#remoteImage { background: #05070b; }"
        "QLabel#sessionOverlay { background-color: rgba(8, 10, 16, 210); color: white; font-size: 20px; }"
        "QLabel#infoLabel { background-color: rgba(0, 0, 0, 170); color: white; border-radius: 8px; padding: 10px; }"
        "QLineEdit, QSpinBox {"
        "  background: #121722; color: #f4f7fb; border: 1px solid #3a4256;"
        "  border-radius: 8px; padding: 8px; min-height: 22px; }"
        "QSpinBox { min-width: 108px; }"
        "QComboBox {"
        "  background: #121722; color: #f4f7fb; border: 1px solid #3a4256;"
        "  border-radius: 8px; padding: 6px 10px; min-width: 128px; }"
        "QComboBox QAbstractItemView { background: #1b2130; color: #f4f7fb; selection-background-color: #2f6fed; }"
        "QRadioButton, QCheckBox { background: transparent; spacing: 8px; }"
        "QPushButton {"
        "  background: #2c3448; color: #f4f7fb; border: 1px solid #3d465c;"
        "  border-radius: 8px; padding: 8px 14px; }"
        "QPushButton:hover { background: #384258; }"
        "QPushButton:checked { background: #2f6fed; border-color: #2f6fed; }"
        "QPushButton#primaryButton { background: #2f6fed; border: none; font-weight: 600; padding: 10px 16px; }"
        "QPushButton#primaryButton:hover { background: #4b86f6; }"
        "QPushButton#dangerButton { background: #9a3442; border: none; }"
        "QPushButton#dangerButton:hover { background: #b14352; }"
        "QScrollArea { background: #05070b; border: none; }");

    stack = new QStackedWidget(this);
    connectPage = new ConnectPage(config, stack);
    connect(connectPage, &ConnectPage::submitRequested, this, &RemoteViewer::onConnectClicked);
    sessionPage = buildSessionPage();
    stack->addWidget(connectPage);
    stack->addWidget(sessionPage);

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);
    root->addWidget(stack);
    showConnectPage();
}

QWidget *RemoteViewer::buildSessionPage()
{
    auto *page = new QWidget;
    page->setObjectName("sessionPage");
    auto *layout = new QVBoxLayout(page);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    toolbar = new SessionToolbar;
    scroll = new QScrollArea;
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setAlignment(Qt::AlignCenter);
    scroll->setWidgetResizable(true);
    imageLabel = new QLabel;
    imageLabel->setObjectName("remoteImage");
    imageLabel->setAlignment(Qt::AlignCenter);
    imageLabel->setAttribute(Qt::WA_TransparentForMouseEvents, true);
    scroll->setWidget(imageLabel);
    scroll->viewport()->setMouseTracking(true);
    scroll->viewport()->setCursor(Qt::BlankCursor);
    scroll->viewport()->installEventFilter(this);

    infoLabel = new QLabel(scroll->viewport());
    infoLabel->setObjectName("infoLabel");
    infoLabel->setAttribute(Qt::WA_TransparentForMouseEvents, true);
    infoLabel->setMinimumWidth(220);

    overlayLabel = new QLabel(scroll->viewport());
    overlayLabel->setObjectName("sessionOverlay");
    overlayLabel->setAlignment(Qt::AlignCenter);
    overlayLabel->hide();

    layout->addWidget(toolbar);
    layout->addWidget(scroll, 1);

    connect(toolbar, &SessionToolbar::fitRequested, this, &RemoteViewer::onFitClicked);
    connect(toolbar, &SessionToolbar::originalRequested, this, &RemoteViewer::onOriginalClicked);
    connect(toolbar, &SessionToolbar::statsToggled, this, &RemoteViewer::onStatsToggled);
    connect(toolbar, &SessionToolbar::fullscreenRequested, this, &RemoteViewer::onFullscreenToggled);
    connect(toolbar, &SessionToolbar::disconnectRequested, this, &RemoteViewer::onDisconnectClicked);
    connect(toolbar, &SessionToolbar::bitrateSelected, this, &RemoteViewer::onBitrateSelected);

    sessionShortcut(this, QKeySequence(Qt::Key_F11), [this]() { onFullscreenToggled(); });
    sessionShortcut(this, QKeySequence(Qt::CTRL | Qt::Key_0), [this]() { onFitClicked(); });
    sessionShortcut(this, QKeySequence(Qt::CTRL | Qt::Key_1), [this]() { onOriginalClicked(); });
    sessionShortcut(this, QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_S), [this]() {
        toolbar->setStatsChecked(infoLabel == nullptr || !infoLabel->isVisible());
    });
    sessionShortcut(this, QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_D), [this]() { onDisconnectClicked(); });
    escShortcut = sessionShortcut(this, QKeySequence(Qt::Key_Escape), [this]() {
        if (isFullScreen())
        {
            onFullscreenToggled();
        }
    });

    applyScaleMode();
    return page;
}

void RemoteViewer::showConnectPage()
{
    stack->setCurrentWidget(connectPage);
    const auto shortcuts = findChildren<QShortcut *>();
    for (QShortcut *shortcut : shortcuts)
    {
        shortcut->setEnabled(false);
    }
    if (isFullScreen())
    {
        showNormal();
        toolbar->setFullscreenText("全屏");
    }
}

void RemoteViewer::showSessionPage()
{
    stack->setCurrentWidget(sessionPage);
    const auto shortcuts = findChildren<QShortcut *>();
    for (QShortcut *shortcut : shortcuts)
    {
        shortcut->setEnabled(shortcut != escShortcut);
    }
    if (escShortcut != nullptr)
    {
        escShortcut->setEnabled(isFullScreen());
    }
    setFocus();
    positionChrome();
}

void RemoteViewer::onDisconnectClicked()
{
    if (stack->currentWidget() != sessionPage && !running)
    {
        return;
    }
    stopSession();
    imageLabel->clear();
    lastFrame = {};
    controlReady.store(false);
    connectionStatus = "未连接";
    setOverlay(false, {});
    updateInfoLabel();
    setWindowTitle("RemoteControl");
    showConnectPage();
}

void RemoteViewer::onFitClicked()
{
    if (stack->currentWidget() != sessionPage)
    {
        return;
    }
    fitToWindow = true;
    toolbar->setFitChecked(true);
    applyScaleMode();
    setFocus();
}

void RemoteViewer::onOriginalClicked()
{
    if (stack->currentWidget() != sessionPage)
    {
        return;
    }
    fitToWindow = false;
    toolbar->setFitChecked(false);
    applyScaleMode();
    setFocus();
}

void RemoteViewer::onStatsToggled(bool checked)
{
    statsVisible = checked;
    if (infoLabel != nullptr)
    {
        infoLabel->setVisible(checked);
        infoLabel->raise();
    }
}

void RemoteViewer::onFullscreenToggled()
{
    if (stack->currentWidget() != sessionPage)
    {
        return;
    }
    if (isFullScreen())
    {
        showNormal();
        toolbar->setFullscreenText("全屏");
    }
    else
    {
        showFullScreen();
        toolbar->setFullscreenText("退出全屏");
    }
    if (escShortcut != nullptr)
    {
        escShortcut->setEnabled(isFullScreen());
    }
    setFocus();
}

void RemoteViewer::applyScaleMode()
{
    if (scroll == nullptr || imageLabel == nullptr)
    {
        return;
    }
    if (fitToWindow)
    {
        scroll->setWidgetResizable(true);
        scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        scroll->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        imageLabel->setMinimumSize(0, 0);
        imageLabel->setMaximumSize(QWIDGETSIZE_MAX, QWIDGETSIZE_MAX);
        imageLabel->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    }
    else
    {
        scroll->setWidgetResizable(false);
        scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
        scroll->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
        imageLabel->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
        if (!lastFrame.isNull())
        {
            imageLabel->setFixedSize(lastFrame.size());
        }
    }
    if (!lastFrame.isNull())
    {
        present(lastFrame);
    }
}

void RemoteViewer::positionChrome()
{
    if (scroll == nullptr || scroll->viewport() == nullptr)
    {
        return;
    }
    const QSize view = scroll->viewport()->size();
    if (infoLabel != nullptr)
    {
        infoLabel->adjustSize();
        infoLabel->move(std::max(8, view.width() - infoLabel->width() - 12), 12);
        infoLabel->setVisible(statsVisible);
        infoLabel->raise();
    }
    if (overlayLabel != nullptr)
    {
        overlayLabel->setGeometry(0, 0, view.width(), view.height());
        overlayLabel->raise();
    }
}

void RemoteViewer::setOverlay(bool visible, const QString &text)
{
    if (overlayLabel == nullptr)
    {
        return;
    }
    overlayLabel->setText(text);
    overlayLabel->setVisible(visible);
    if (visible)
    {
        positionChrome();
        overlayLabel->raise();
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
    if (image.isNull() || imageLabel == nullptr)
    {
        return;
    }

    if (!fitToWindow)
    {
        imageLabel->setFixedSize(image.size());
        imageLabel->setPixmap(QPixmap::fromImage(image));
        return;
    }

    const QSize target = scroll != nullptr && scroll->viewport() != nullptr
                             ? scroll->viewport()->size()
                             : imageLabel->size();
    QImage fitted = image;
    if (target.width() > 1 && target.height() > 1)
    {
        fitted = image.scaled(target, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    }
    imageLabel->setPixmap(QPixmap::fromImage(fitted));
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
    QString color = "#8b93a7";
    if (connectionStatus.startsWith("已连接"))
    {
        color = "#3dd68c";
        setOverlay(false, {});
        if (!notedRecent)
        {
            notedRecent = true;
            connectPage->rememberSuccessful(lastRequest);
        }
    }
    else if (connectionStatus.startsWith("认证失败"))
    {
        color = "#ff6b6b";
        setOverlay(true, connectionStatus);
    }
    else if (connectionStatus.startsWith("连接失败") || connectionStatus.startsWith("已断开"))
    {
        color = "#f0b429";
        setOverlay(true, connectionStatus);
    }
    else if (connectionStatus.startsWith("连接中"))
    {
        color = "#f0b429";
        setOverlay(true, connectionStatus);
    }
    if (toolbar != nullptr)
    {
        toolbar->setStatus(connectionStatus, color);
    }
    updateInfoLabel();
}

void RemoteViewer::updateInfoLabel()
{
    if (infoLabel == nullptr)
    {
        return;
    }
    const QString compressed = lastFrameSize >= 1024
                                   ? QString("%1 KB").arg(lastFrameSize / 1024.0, 0, 'f', 1)
                                   : QString("%1 B").arg(lastFrameSize);
    const QString text = QString("状态: %1\n帧率: %2\n帧: %3\nH.264: %4\n分辨率: %5 x %6")
                             .arg(connectionStatus)
                             .arg(currentFps, 0, 'f', 1)
                             .arg(totalFrameCount)
                             .arg(compressed)
                             .arg(imageWidth)
                             .arg(imageHeight);
    infoLabel->setText(text);
    positionChrome();
}

void RemoteViewer::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    positionChrome();
    if (fitToWindow && !lastFrame.isNull())
    {
        present(lastFrame);
    }
}

