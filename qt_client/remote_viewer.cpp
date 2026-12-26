// 窗口本身：连接页、会话页、缩放、剪贴板同步、文件拖放上传与统计 HUD。
// 收发包在 remote_viewer_session.cpp，键鼠在 remote_viewer_input.cpp。
#include "remote_viewer.h"

#include "auth_session.hpp"
#include "log.hpp"
#include "app_icon_data.hpp"
#include "home_page.hpp"
#include <QIcon>
#include "mobile_drop_dialog.hpp"
#include "session_toolbar.hpp"
#include "settings_dialog.hpp"
#include "client_log_store.hpp"
#include "floating_ball.hpp"
#include "log_viewer_dialog.hpp"
#include "share_host_dialog.hpp"
#include "update_checker.hpp"
#include <QDesktopServices>
#include <QDir>

#ifdef REMOTE_HAS_OPENSSL
#include "tls_io.hpp"
#endif

#include <QApplication>
#include <QClipboard>
#include <QFileDialog>
#include <QFrame>
#include <QLabel>
#include <QMetaObject>
#include <QMimeData>
#include <QPixmap>
#include <QPushButton>
#include <QScrollArea>
#include <QShortcut>
#include <QStackedWidget>
#include <QTimer>
#include <QUrl>
#include <QUrlQuery>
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
    ClientLogStore::instance().info(QStringLiteral("App"), QStringLiteral("桌面客户端启动 (v%1)").arg(UpdateChecker::currentVersion()));
    {
        QPixmap iconPm;
        if (iconPm.loadFromData(kAppIconPngData, static_cast<unsigned int>(kAppIconPngSize), "PNG"))
        {
            const QIcon appIcon(iconPm);
            setWindowIcon(appIcon);
            QApplication::setWindowIcon(appIcon);
        }
    }
    resize(1120, 720);
    setMinimumSize(780, 540);
    setAcceptDrops(true);
    fpsTimer.start();
    setFocusPolicy(Qt::StrongFocus);
    updateInfoLabel();

    if (QClipboard *cb = QApplication::clipboard())
    {
        connect(cb, &QClipboard::dataChanged, this, &RemoteViewer::onLocalClipboardChanged);
    }

    if (!decoder.init())
    {
        Log::error("H264 decoder init failed");
    }

    updateChecker = new UpdateChecker(this);
    connect(updateChecker, &UpdateChecker::updateAvailable, this, [this](const ReleaseUpdateInfo &info) {
        if (homePage != nullptr)
        {
            homePage->setUpdateBadge(info.tagName);
        }
    });
    QTimer::singleShot(2500, this, [this]() {
        if (updateChecker != nullptr)
        {
            updateChecker->checkForUpdates(true);
        }
    });

    floatingBall = new FloatingBall(nullptr);
    connect(floatingBall, &FloatingBall::openMainWindowRequested, this, &RemoteViewer::bringMainWindowToFront);
    connect(floatingBall, &FloatingBall::openRemoteControlRequested, this, [this]() {
        bringMainWindowToFront();
        showConnectPage();
    });
    connect(floatingBall, &FloatingBall::openShareHostRequested, this, [this]() {
        bringMainWindowToFront();
        onOpenShareHost();
    });
    connect(floatingBall, &FloatingBall::openMobileDropRequested, this, [this]() {
        bringMainWindowToFront();
        onOpenMobileDrop();
    });
    connect(floatingBall, &FloatingBall::openReceiveDirRequested, this, &RemoteViewer::onOpenReceiveDir);
    connect(floatingBall, &FloatingBall::checkUpdateRequested, this, [this]() {
        bringMainWindowToFront();
        onCheckUpdates();
    });
    floatingBall->show();
}

RemoteViewer::~RemoteViewer()
{
    if (floatingBall != nullptr)
    {
        floatingBall->close();
        delete floatingBall;
        floatingBall = nullptr;
    }
    stopSession();
}

void RemoteViewer::buildUi()
{
    setStyleSheet(
        "QWidget { color: #e8edf7; font-family: 'Segoe UI', 'Microsoft YaHei UI', 'PingFang SC', sans-serif; font-size: 13px; }"
        "QWidget#connectPage, QWidget#sessionPage { background: #0f131a; }"
        "QFrame#connectCard { background: #181e2a; border: 1px solid #283144; border-radius: 18px; }"
        "QFrame#subPanel { background: #121722; border: 1px solid #252e40; border-radius: 10px; }"
        "QFrame#segmentedSwitch { background: #111620; border: 1px solid #263042; border-radius: 10px; }"
        "QFrame#toolbar { background: #141924; border: none; border-bottom: 1px solid #242d3e; }"
        "QFrame#statusPill { background: #1c2434; border: 1px solid #2b3549; border-radius: 14px; }"
        "QFrame#toolbarGroup { background: #111620; border: 1px solid #263042; border-radius: 9px; }"
        "QFrame#recentRow { background: #131823; border: 1px solid #232c3d; border-radius: 10px; }"
        "QFrame#recentRow:hover { border-color: #364561; background: #171e2c; }"
        "QLabel#logoBadge { background: qlineargradient(x1:0, y1:0, x2:1, y2:1, stop:0 #3b82f6, stop:1 #2563eb);"
        "  color: #ffffff; font-size: 16px; font-weight: 700; border-radius: 12px; }"
        "QLabel#appTitle { font-size: 22px; font-weight: 700; color: #f8fafc; background: transparent; }"
        "QLabel#appSubtitle, QLabel#hintLabel { color: #8f9bb3; font-size: 12px; background: transparent; }"
        "QLabel#fieldLabel { color: #b7c2d6; background: transparent; font-size: 12px; font-weight: 600; }"
        "QLabel#formError { color: #fca5a5; background: rgba(153, 27, 27, 85); border: 1px solid rgba(248, 113, 113, 110);"
        "  border-radius: 8px; padding: 8px 10px; font-size: 12px; }"
        "QLabel#statusText { color: #e2e8f0; font-size: 12px; font-weight: 600; background: transparent; }"
        "QLabel#remoteImage { background: #05070b; }"
        "QLabel#infoLabel { background-color: rgba(12, 16, 24, 200); color: #e2e8f0; border: 1px solid rgba(71, 85, 105, 120);"
        "  border-radius: 10px; padding: 10px 12px; font-family: 'Cascadia Mono', 'Consolas', monospace; font-size: 12px; }"
        "QLabel#toastLabel { background-color: rgba(20, 28, 42, 230); color: #f8fafc; border: 1px solid #3b82f6;"
        "  border-radius: 10px; padding: 8px 16px; font-size: 13px; font-weight: 500; }"
        "QWidget#overlayBackdrop { background-color: rgba(7, 10, 16, 205); }"
        "QFrame#overlayCard { background: #181f2c; border: 1px solid #2d384d; border-radius: 16px; }"
        "QLabel#overlayTitle { font-size: 18px; font-weight: 700; color: #f8fafc; background: transparent; }"
        "QLabel#overlayDetail { font-size: 13px; color: #9aa7bd; background: transparent; }"
        "QLabel#badgeDirect { background: rgba(37, 99, 235, 65); color: #93c5fd; border-radius: 6px; padding: 2px 6px; font-size: 11px; font-weight: 600; }"
        "QLabel#badgeRelay { background: rgba(147, 51, 234, 65); color: #d8b4fe; border-radius: 6px; padding: 2px 6px; font-size: 11px; font-weight: 600; }"
        "QLabel#badgeTls { background: rgba(16, 185, 129, 65); color: #6ee7b7; border-radius: 6px; padding: 2px 6px; font-size: 11px; font-weight: 600; }"
        "QLineEdit, QSpinBox {"
        "  background: #101520; color: #f8fafc; border: 1px solid #2c364b;"
        "  border-radius: 8px; padding: 7px 10px; min-height: 22px; }"
        "QLineEdit:focus, QSpinBox:focus { border-color: #3b82f6; background: #0e131d; }"
        "QLineEdit:disabled { color: #64748b; background: #141923; border-color: #202838; }"
        "QSpinBox { min-width: 100px; }"
        "QComboBox {"
        "  background: #1b2232; color: #f1f5f9; border: 1px solid #2e394f;"
        "  border-radius: 8px; padding: 6px 10px; min-width: 136px; }"
        "QComboBox:hover { border-color: #3b82f6; }"
        "QComboBox QAbstractItemView { background: #181f2c; color: #f1f5f9; border: 1px solid #2e394f; selection-background-color: #2563eb; }"
        "QCheckBox { background: transparent; spacing: 8px; color: #cbd5e1; }"
        "QPushButton {"
        "  background: #222b3d; color: #f1f5f9; border: 1px solid #323e56;"
        "  border-radius: 8px; padding: 6px 12px; font-weight: 500; }"
        "QPushButton:hover { background: #2c374e; border-color: #445372; }"
        "QPushButton:checked { background: #2563eb; border-color: #3b82f6; color: #ffffff; }"
        "QPushButton#segmentBtn { background: transparent; border: none; border-radius: 7px; padding: 7px 12px; color: #94a3b8; font-weight: 600; }"
        "QPushButton#segmentBtn:hover { color: #e2e8f0; background: rgba(255, 255, 255, 10); }"
        "QPushButton#segmentBtn:checked { background: #2563eb; color: #ffffff; }"
        "QPushButton#groupBtn { background: transparent; border: none; border-radius: 6px; padding: 5px 10px; color: #94a3b8; font-size: 12px; }"
        "QPushButton#groupBtn:hover { color: #f8fafc; }"
        "QPushButton#groupBtn:checked { background: #2563eb; color: #ffffff; }"
        "QPushButton#ghostButton { background: #192030; border: 1px solid #2c364b; color: #cbd5e1; padding: 6px 10px; }"
        "QPushButton#ghostButton:hover { background: #232d42; color: #ffffff; }"
        "QPushButton#recentPickBtn { background: transparent; border: none; text-align: left; padding: 4px 6px; color: #e2e8f0; }"
        "QPushButton#recentPickBtn:hover { color: #ffffff; }"
        "QPushButton#recentRemoveBtn { background: transparent; border: none; color: #64748b; font-size: 15px; font-weight: 700; padding: 0px; border-radius: 6px; }"
        "QPushButton#recentRemoveBtn:hover { background: rgba(239, 68, 68, 45); color: #fca5a5; }"
        "QPushButton#primaryButton { background: #2563eb; border: none; border-radius: 10px; color: #ffffff; font-size: 14px; font-weight: 600; padding: 10px 16px; }"
        "QPushButton#primaryButton:hover { background: #3b82f6; }"
        "QPushButton#primaryButton:pressed { background: #1d4ed8; }"
        "QPushButton#dangerButton { background: #991b1b; border: 1px solid #b91c1c; color: #fef2f2; }"
        "QPushButton#dangerButton:hover { background: #b91c1c; }"
        "QScrollArea { background: #05070b; border: none; }");

    stack = new QStackedWidget(this);
    homePage = new HomePage(config, stack);
    connect(homePage, &HomePage::openRemoteControlRequested, this, &RemoteViewer::showConnectPage);
    connect(homePage, &HomePage::openShareHostRequested, this, &RemoteViewer::onOpenShareHost);
    connect(homePage, &HomePage::openMobileDropRequested, this, &RemoteViewer::onOpenMobileDrop);
    connect(homePage, &HomePage::openReceiveDirRequested, this, &RemoteViewer::onOpenReceiveDir);
    connect(homePage, &HomePage::openSettingsRequested, this, &RemoteViewer::onOpenSettings);
    connect(homePage, &HomePage::openLogsRequested, this, &RemoteViewer::onOpenLogs);
    connect(homePage, &HomePage::checkUpdateRequested, this, &RemoteViewer::onCheckUpdates);
    connect(homePage, &HomePage::toggleFloatingBallRequested, this, &RemoteViewer::onToggleFloatingBall);
    connect(homePage, &HomePage::quickUriConnectRequested, this, &RemoteViewer::onQuickUriConnect);
    connect(homePage, &HomePage::directConnectDeviceRequested, this, [this](const SavedDevice &dev) {
        if (!dev.hasSecret())
        {
            RecentTarget rt;
            rt.useRelay = dev.useRelay;
            rt.host = dev.host;
            rt.port = dev.port;
            rt.room = dev.room;
            rt.useTls = dev.useTls;
            rt.tlsCa = dev.tlsCa;
            connectPage->applyRecentTarget(rt);
            showConnectPage();
            connectPage->focusSecret();
            return;
        }
        if (dev.useRelay)
        {
            config.relayHost = dev.host;
            config.relayPort = dev.port;
            config.room = dev.room;
        }
        else
        {
            config.relayHost.clear();
            config.relayPort = 0;
            config.host = dev.host;
            config.port = dev.port;
            config.room.clear();
        }
        config.secret = dev.secret;
        config.useTls = dev.useTls;
        config.tlsCa = dev.tlsCa;

        lastRequest = {};
        lastRequest.useRelay = dev.useRelay;
        lastRequest.host = dev.host;
        lastRequest.port = dev.port;
        lastRequest.relayHost = dev.host;
        lastRequest.relayPort = dev.port;
        lastRequest.room = dev.room;
        lastRequest.secret = dev.secret;
        lastRequest.useTls = dev.useTls;
        lastRequest.tlsCa = dev.tlsCa;
        lastRequest.saveDevice = true;
        lastRequest.deviceAlias = dev.alias;
        notedRecent = false;
        start();
    });
    connect(homePage, &HomePage::quickConnectRecentRequested, this, [this](const RecentTarget &item) {
        connectPage->applyRecentTarget(item);
        showConnectPage();
        connectPage->focusSecret();
    });

    connectPage = new ConnectPage(config, stack);
    connect(connectPage, &ConnectPage::submitRequested, this, &RemoteViewer::onConnectClicked);
    connect(connectPage, &ConnectPage::backRequested, this, &RemoteViewer::showHomePage);

    sessionPage = buildSessionPage();
    stack->addWidget(homePage);
    stack->addWidget(connectPage);
    stack->addWidget(sessionPage);

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);
    root->addWidget(stack);
    showHomePage();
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
    infoLabel->setMinimumWidth(230);

    toastLabel = new QLabel(scroll->viewport());
    toastLabel->setObjectName("toastLabel");
    toastLabel->setAttribute(Qt::WA_TransparentForMouseEvents, true);
    toastLabel->hide();
    toastTimer = new QTimer(this);
    toastTimer->setSingleShot(true);
    connect(toastTimer, &QTimer::timeout, toastLabel, &QLabel::hide);

    overlayLabel = new QWidget(scroll->viewport());
    overlayLabel->setObjectName("overlayBackdrop");
    auto *overlayOuter = new QVBoxLayout(overlayLabel);
    overlayOuter->addStretch(1);

    auto *overlayRow = new QHBoxLayout;
    overlayRow->addStretch(1);
    overlayCard = new QFrame;
    overlayCard->setObjectName("overlayCard");
    overlayCard->setFixedWidth(460);
    auto *cardLayout = new QVBoxLayout(overlayCard);
    cardLayout->setContentsMargins(26, 24, 26, 22);
    cardLayout->setSpacing(12);

    overlayTitle = new QLabel;
    overlayTitle->setObjectName("overlayTitle");
    overlayTitle->setAlignment(Qt::AlignCenter);
    overlayTitle->setWordWrap(true);

    overlayDetail = new QLabel;
    overlayDetail->setObjectName("overlayDetail");
    overlayDetail->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    overlayDetail->setWordWrap(true);

    overlayRetryButton = new QPushButton("立即重试");
    overlayRetryButton->setObjectName("primaryButton");
    overlayRetryButton->setCursor(Qt::PointingHandCursor);
    overlayRetryButton->hide();
    connect(overlayRetryButton, &QPushButton::clicked, this, [this]() {
        stopSession();
        start();
    });

    overlayBackButton = new QPushButton("返回修改连接设置");
    overlayBackButton->setObjectName("ghostButton");
    overlayBackButton->setCursor(Qt::PointingHandCursor);
    overlayBackButton->hide();
    connect(overlayBackButton, &QPushButton::clicked, this, [this]() {
        onDisconnectClicked();
        connectPage->focusSecret();
    });

    auto *overlayBtnRow = new QHBoxLayout;
    overlayBtnRow->setSpacing(10);
    overlayBtnRow->addWidget(overlayBackButton, 1);
    overlayBtnRow->addWidget(overlayRetryButton, 1);

    cardLayout->addWidget(overlayTitle);
    cardLayout->addWidget(overlayDetail);
    cardLayout->addSpacing(6);
    cardLayout->addLayout(overlayBtnRow);

    overlayRow->addWidget(overlayCard);
    overlayRow->addStretch(1);
    overlayOuter->addLayout(overlayRow);
    overlayOuter->addStretch(1);
    overlayLabel->hide();

    layout->addWidget(toolbar);
    layout->addWidget(scroll, 1);

    connect(toolbar, &SessionToolbar::fitRequested, this, &RemoteViewer::onFitClicked);
    connect(toolbar, &SessionToolbar::originalRequested, this, &RemoteViewer::onOriginalClicked);
    connect(toolbar, &SessionToolbar::sendFileRequested, this, &RemoteViewer::onSendFileClicked);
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

void RemoteViewer::showHomePage()
{
    if (homePage != nullptr)
    {
        homePage->reloadRecent();
        stack->setCurrentWidget(homePage);
    }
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

void RemoteViewer::onOpenShareHost()
{
    if (shareHostDialog == nullptr)
    {
        shareHostDialog = new ShareHostDialog(config, this);
        connect(shareHostDialog, &ShareHostDialog::serverStateChanged, this,
                [this](bool running, const QString &summary) {
                    if (homePage != nullptr)
                    {
                        homePage->setHostSummary(running, summary);
                    }
                    if (floatingBall != nullptr)
                    {
                        floatingBall->setHostRunning(running);
                    }
                });
    }
    shareHostDialog->show();
    shareHostDialog->raise();
    shareHostDialog->activateWindow();
}

void RemoteViewer::onOpenMobileDrop()
{
    const QString dir = QString::fromStdString(config.receiveDir.empty() ? "RemoteControl_Received" : config.receiveDir);
    MobileDropDialog dlg(dir, this);
    dlg.exec();
}

void RemoteViewer::onOpenReceiveDir()
{
    const QString dirPath = QString::fromStdString(config.receiveDir.empty() ? "RemoteControl_Received" : config.receiveDir);
    QDir dir(dirPath);
    if (!dir.exists())
    {
        dir.mkpath(".");
    }
    QDesktopServices::openUrl(QUrl::fromLocalFile(dir.absolutePath()));
}

void RemoteViewer::onOpenSettings()
{
    SettingsDialog dlg(config, this);
    if (dlg.exec() == QDialog::Accepted)
    {
        config = dlg.updatedConfig();
        if (homePage != nullptr)
        {
            homePage->updateReceiveDir(QString::fromStdString(config.receiveDir));
            homePage->updateSeedConfig(config);
        }
    }
}

void RemoteViewer::onOpenLogs()
{
    LogViewerDialog dlg(this);
    dlg.exec();
}

void RemoteViewer::onCheckUpdates()
{
    if (updateChecker == nullptr)
    {
        return;
    }
    if (updateChecker->hasCachedUpdate())
    {
        updateChecker->showCachedUpdateDialog();
    }
    else
    {
        updateChecker->checkForUpdates(false);
    }
}

void RemoteViewer::onToggleFloatingBall()
{
    if (floatingBall == nullptr)
    {
        return;
    }
    if (floatingBall->isVisible())
    {
        floatingBall->hide();
    }
    else
    {
        floatingBall->show();
        floatingBall->raise();
    }
}

void RemoteViewer::bringMainWindowToFront()
{
    if (isMinimized())
    {
        showNormal();
    }
    show();
    raise();
    activateWindow();
}

void RemoteViewer::onQuickUriConnect(const QString &rawText)
{
    const QString text = rawText.trimmed();
    if (text.isEmpty())
    {
        showConnectPage();
        return;
    }

    if (text.startsWith("rc://", Qt::CaseInsensitive))
    {
        const QUrl url(text);
        const QUrlQuery q(url);
        const QString host = q.queryItemValue("h").trimmed();
        const int port = q.queryItemValue("p").toInt();
        const QString secret = q.queryItemValue("s");
        const QString room = q.queryItemValue("room").trimmed();
        const bool isRelay = (q.queryItemValue("r") == "1" || !room.isEmpty());
        if (!host.isEmpty())
        {
            SavedDevice dev;
            dev.useRelay = isRelay;
            dev.host = host.toStdString();
            dev.port = static_cast<unsigned short>(port > 0 && port <= 65535 ? port : 9999);
            dev.room = room.toStdString();
            dev.secret = secret.toStdString();
            if (dev.hasSecret())
            {
                if (dev.useRelay)
                {
                    config.relayHost = dev.host;
                    config.relayPort = dev.port;
                    config.room = dev.room;
                }
                else
                {
                    config.relayHost.clear();
                    config.relayPort = 0;
                    config.host = dev.host;
                    config.port = dev.port;
                    config.room.clear();
                }
                config.secret = dev.secret;
                lastRequest = {};
                lastRequest.useRelay = dev.useRelay;
                lastRequest.host = dev.host;
                lastRequest.port = dev.port;
                lastRequest.relayHost = dev.host;
                lastRequest.relayPort = dev.port;
                lastRequest.room = dev.room;
                lastRequest.secret = dev.secret;
                lastRequest.saveDevice = true;
                notedRecent = false;
                start();
                return;
            }
        }
    }

    RecentTarget rt;
    rt.useRelay = false;
    rt.port = 9999;
    const int colon = text.lastIndexOf(':');
    if (colon > 0 && colon + 1 < text.size())
    {
        bool ok = false;
        const int p = text.mid(colon + 1).toInt(&ok);
        if (ok && p > 0 && p <= 65535)
        {
            rt.host = text.left(colon).trimmed().toStdString();
            rt.port = static_cast<unsigned short>(p);
        }
        else
        {
            rt.host = text.toStdString();
        }
    }
    else
    {
        rt.host = text.toStdString();
    }
    connectPage->applyRecentTarget(rt);
    showConnectPage();
    connectPage->focusSecret();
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
    if (toastLabel != nullptr)
    {
        toastLabel->hide();
    }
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

void RemoteViewer::onSendFileClicked()
{
    if (stack->currentWidget() != sessionPage || !controlReady.load())
    {
        return;
    }
    const QString path = QFileDialog::getOpenFileName(this, "选择要发送到被控端的文件");
    if (!path.isEmpty())
    {
        uploadFile(path);
    }
}

void RemoteViewer::onLocalClipboardChanged()
{
    if (!controlReady.load() || !running.load() || stack->currentWidget() != sessionPage)
    {
        return;
    }
    QClipboard *cb = QApplication::clipboard();
    if (!cb)
    {
        return;
    }
    const QString text = cb->text();
    if (text.isEmpty() || text == lastRemoteClipboard)
    {
        return;
    }
    const QByteArray utf8 = text.toUtf8();
    if (static_cast<std::size_t>(utf8.size()) > Protocol::kMaxClipboardBytes)
    {
        return;
    }
    lastRemoteClipboard = text;
    sendCommand(CMD_CLIPBOARD_TEXT, std::vector<char>(utf8.begin(), utf8.end()));
}

void RemoteViewer::applyRemoteClipboard(const QString &text)
{
    if (text.isEmpty() || text == lastRemoteClipboard)
    {
        return;
    }
    lastRemoteClipboard = text;
    if (QClipboard *cb = QApplication::clipboard())
    {
        cb->setText(text);
    }
}

void RemoteViewer::showToast(const QString &text, int durationMs)
{
    if (toastLabel == nullptr || scroll == nullptr || scroll->viewport() == nullptr)
    {
        return;
    }
    toastLabel->setText(text);
    toastLabel->adjustSize();
    const QSize view = scroll->viewport()->size();
    const int x = std::max(12, (view.width() - toastLabel->width()) / 2);
    const int y = std::max(12, view.height() - toastLabel->height() - 24);
    toastLabel->move(x, y);
    toastLabel->show();
    toastLabel->raise();
    if (toastTimer != nullptr)
    {
        if (durationMs > 0)
        {
            toastTimer->start(durationMs);
        }
        else
        {
            toastTimer->stop();
        }
    }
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
        infoLabel->move(std::max(8, view.width() - infoLabel->width() - 14), 14);
        infoLabel->setVisible(statsVisible);
        infoLabel->raise();
    }
    if (toastLabel != nullptr && toastLabel->isVisible())
    {
        toastLabel->adjustSize();
        toastLabel->move(
            std::max(12, (view.width() - toastLabel->width()) / 2),
            std::max(12, view.height() - toastLabel->height() - 24));
        toastLabel->raise();
    }
    if (overlayLabel != nullptr)
    {
        overlayLabel->setGeometry(0, 0, view.width(), view.height());
        if (overlayLabel->isVisible())
        {
            overlayLabel->raise();
        }
    }
}

void RemoteViewer::setOverlay(bool visible, const QString &title, const QString &detail, bool showBackButton)
{
    if (overlayLabel == nullptr)
    {
        return;
    }
    overlayTitle->setText(title);
    overlayDetail->setText(detail);
    overlayDetail->setVisible(!detail.isEmpty());
    overlayBackButton->setVisible(showBackButton);
    if (overlayRetryButton != nullptr)
    {
        overlayRetryButton->setVisible(showBackButton && !title.startsWith("连接中"));
    }
    overlayLabel->setVisible(visible);
    if (visible)
    {
        scroll->viewport()->setCursor(Qt::ArrowCursor);
        positionChrome();
        overlayLabel->raise();
    }
    else
    {
        scroll->viewport()->setCursor(Qt::BlankCursor);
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

void RemoteViewer::drainPendingFrame()
{
    frameDrainScheduled.store(false);
    QImage frame;
    int bytes = 0;
    {
        std::lock_guard<std::mutex> lock(latestFrameMu);
        if (!hasLatestPendingFrame)
        {
            return;
        }
        frame = std::move(latestPendingFrame);
        bytes = latestPendingBytes;
        latestPendingBytes = 0;
        hasLatestPendingFrame = false;
    }
    updateVideoFrame(std::move(frame), bytes);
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
    windowBytes += byteSize;
    totalFrameCount++;
    fpsFrameCount++;

    const qint64 elapsed = fpsTimer.elapsed();
    if (elapsed >= 1000)
    {
        currentFps = fpsFrameCount * 1000.0 / static_cast<double>(elapsed);
        currentKbps = (windowBytes * 8.0) / static_cast<double>(elapsed);
        fpsFrameCount = 0;
        windowBytes = 0;
        fpsTimer.restart();
    }

    updateInfoLabel();
}

void RemoteViewer::setConnectionStatus(QString status)
{
    QString shortTitle = status;
    QString explicitDetail;
    const int nl = status.indexOf('\n');
    if (nl >= 0)
    {
        shortTitle = status.left(nl).trimmed();
        explicitDetail = status.mid(nl + 1).trimmed();
    }
    connectionStatus = shortTitle;

    QString color = "#8b93a7";
    if (connectionStatus.startsWith("已连接"))
    {
        color = "#34d399";
        lastConnectDetail.clear();
        setOverlay(false, {});
        if (!notedRecent)
        {
            notedRecent = true;
            connectPage->rememberSuccessful(lastRequest);
        }
    }
    else if (connectionStatus.startsWith("认证失败"))
    {
        color = "#f87171";
        setOverlay(true, "共享密钥认证失败",
                   explicitDetail.isEmpty()
                       ? QStringLiteral("已连上目标主机，但安全密码校验未通过。\n请核对电脑端「共享本机」里显示的固定安全密码。")
                       : explicitDetail,
                   true);
    }
    else if (connectionStatus.startsWith("连接失败") || connectionStatus.startsWith("已断开") ||
             connectionStatus.startsWith("目标拒绝连接") || connectionStatus.startsWith("连接超时") ||
             connectionStatus.startsWith("网络不可达") || connectionStatus.startsWith("无法解析") ||
             connectionStatus.startsWith("中继") || connectionStatus.startsWith("已暂停"))
    {
        color = "#fbbf24";
        if (!explicitDetail.isEmpty())
        {
            lastConnectDetail = explicitDetail;
        }
        setOverlay(true, connectionStatus,
                   lastConnectDetail.isEmpty()
                       ? QStringLiteral("正在自动尝试恢复连接，你也可以随时返回修改地址。")
                       : lastConnectDetail,
                   true);
    }
    else if (connectionStatus.startsWith("连接中"))
    {
        color = "#60a5fa";
        setOverlay(true, connectionStatus,
                   lastConnectDetail.isEmpty()
                       ? QStringLiteral("正在与被控端建立加密通道...")
                       : (QStringLiteral("正在自动重试...\n\n上次失败原因：\n") + lastConnectDetail),
                   true);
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
    const QString rateText = currentKbps >= 1000.0
                                 ? QString("%1 Mbps").arg(currentKbps / 1000.0, 0, 'f', 2)
                                 : QString("%1 kbps").arg(currentKbps, 0, 'f', 0);
    const QString compressed = lastFrameSize >= 1024
                                   ? QString("%1 KB").arg(lastFrameSize / 1024.0, 0, 'f', 1)
                                   : QString("%1 B").arg(lastFrameSize);
    const QString text = QString("状态  %1\n帧率  %2 fps   码率  %3\n单帧  %4   累计  %5\n画面  %6 x %7 (%8)")
                             .arg(connectionStatus)
                             .arg(currentFps, 0, 'f', 1)
                             .arg(rateText)
                             .arg(compressed)
                             .arg(totalFrameCount)
                             .arg(imageWidth)
                             .arg(imageHeight)
                             .arg(fitToWindow ? "适应" : "1:1");
    infoLabel->setText(text);
    positionChrome();
}

void RemoteViewer::dragEnterEvent(QDragEnterEvent *event)
{
    if (stack->currentWidget() == sessionPage && controlReady.load() &&
        event->mimeData() && event->mimeData()->hasUrls())
    {
        event->acceptProposedAction();
    }
}

void RemoteViewer::dropEvent(QDropEvent *event)
{
    if (stack->currentWidget() != sessionPage || !controlReady.load() || !event->mimeData())
    {
        return;
    }
    for (const QUrl &url : event->mimeData()->urls())
    {
        if (url.isLocalFile())
        {
            uploadFile(url.toLocalFile());
            break;
        }
    }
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
