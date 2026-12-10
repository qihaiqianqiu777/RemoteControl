#include "remote_viewer.h"

#include "auth_session.hpp"
#include "log.hpp"

#ifdef REMOTE_HAS_OPENSSL
#include "tls_io.hpp"
#endif

#include <QCheckBox>
#include <QFileDialog>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMetaObject>
#include <QPixmap>
#include <QPushButton>
#include <QRadioButton>
#include <QScrollArea>
#include <QShortcut>
#include <QSpinBox>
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
    // 把 vector 的所有权交给 QImage 的 cleanup。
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

QLabel *fieldLabel(const QString &text)
{
    auto *label = new QLabel(text);
    label->setObjectName("fieldLabel");
    return label;
}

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
    connectPage = buildConnectPage();
    sessionPage = buildSessionPage();
    stack->addWidget(connectPage);
    stack->addWidget(sessionPage);

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);
    root->addWidget(stack);
    showConnectPage();
}

QWidget *RemoteViewer::buildConnectPage()
{
    auto *page = new QWidget;
    page->setObjectName("connectPage");
    auto *outer = new QVBoxLayout(page);
    outer->setContentsMargins(24, 24, 24, 24);
    outer->addStretch(1);

    auto *row = new QHBoxLayout;
    row->addStretch(1);
    auto *card = new QFrame;
    card->setObjectName("connectCard");
    card->setFixedWidth(480);
    auto *form = new QVBoxLayout(card);
    form->setContentsMargins(28, 26, 28, 22);
    form->setSpacing(10);

    auto *title = new QLabel("RemoteControl");
    title->setObjectName("appTitle");
    auto *subtitle = new QLabel("连接到正在运行 RemoteServer 的电脑。共享密钥要和对方一致。");
    subtitle->setObjectName("appSubtitle");
    subtitle->setWordWrap(true);

    directRadio = new QRadioButton("直连");
    relayRadio = new QRadioButton("经中继");
    directRadio->setChecked(config.relayHost.empty());
    relayRadio->setChecked(!config.relayHost.empty());
    auto *modeRow = new QHBoxLayout;
    modeRow->addWidget(directRadio);
    modeRow->addSpacing(16);
    modeRow->addWidget(relayRadio);
    modeRow->addStretch(1);

    directFields = new QWidget;
    auto *directLayout = new QVBoxLayout(directFields);
    directLayout->setContentsMargins(0, 0, 0, 0);
    directLayout->setSpacing(6);
    auto *directRow = new QHBoxLayout;
    auto *hostCol = new QVBoxLayout;
    hostCol->setSpacing(4);
    hostEdit = new QLineEdit(QString::fromStdString(config.host));
    hostEdit->setPlaceholderText("主机名或 IP");
    hostCol->addWidget(fieldLabel("主机"));
    hostCol->addWidget(hostEdit);
    auto *portCol = new QVBoxLayout;
    portCol->setSpacing(4);
    portSpin = new QSpinBox;
    portSpin->setRange(1, 65535);
    portSpin->setValue(config.port == 0 ? 9999 : config.port);
    portCol->addWidget(fieldLabel("端口"));
    portCol->addWidget(portSpin);
    directRow->addLayout(hostCol, 1);
    directRow->addLayout(portCol);
    directLayout->addLayout(directRow);

    relayFields = new QWidget;
    auto *relayLayout = new QVBoxLayout(relayFields);
    relayLayout->setContentsMargins(0, 0, 0, 0);
    relayLayout->setSpacing(6);
    auto *relayRow = new QHBoxLayout;
    auto *relayHostCol = new QVBoxLayout;
    relayHostCol->setSpacing(4);
    relayHostEdit = new QLineEdit(QString::fromStdString(config.relayHost));
    relayHostEdit->setPlaceholderText("中继主机");
    relayHostCol->addWidget(fieldLabel("中继主机"));
    relayHostCol->addWidget(relayHostEdit);
    auto *relayPortCol = new QVBoxLayout;
    relayPortCol->setSpacing(4);
    relayPortSpin = new QSpinBox;
    relayPortSpin->setRange(1, 65535);
    relayPortSpin->setValue(config.relayPort == 0 ? 9999 : config.relayPort);
    relayPortCol->addWidget(fieldLabel("端口"));
    relayPortCol->addWidget(relayPortSpin);
    relayRow->addLayout(relayHostCol, 1);
    relayRow->addLayout(relayPortCol);
    roomEdit = new QLineEdit(QString::fromStdString(config.room));
    roomEdit->setPlaceholderText("房间名");
    relayLayout->addLayout(relayRow);
    relayLayout->addWidget(fieldLabel("房间"));
    relayLayout->addWidget(roomEdit);

    secretEdit = new QLineEdit(QString::fromStdString(config.secret));
    secretEdit->setEchoMode(QLineEdit::Password);
    secretEdit->setPlaceholderText("至少 8 个字符");
    showSecretCheck = new QCheckBox("显示密钥");

    tlsFields = new QWidget;
    auto *tlsLayout = new QVBoxLayout(tlsFields);
    tlsLayout->setContentsMargins(0, 0, 0, 0);
    tlsLayout->setSpacing(6);
    tlsCheck = new QCheckBox("使用证书 TLS（默认关闭，不能和中继一起用）");
    tlsCheck->setChecked(config.useTls);
    auto *caRow = new QHBoxLayout;
    caEdit = new QLineEdit(QString::fromStdString(config.tlsCa));
    caEdit->setPlaceholderText("CA 证书，自签时就是服务端的证书");
    auto *browse = new QPushButton("浏览");
    caRow->addWidget(caEdit, 1);
    caRow->addWidget(browse);
    tlsLayout->addWidget(tlsCheck);
    tlsLayout->addWidget(fieldLabel("CA 证书"));
    tlsLayout->addLayout(caRow);
#ifndef REMOTE_HAS_OPENSSL
    tlsCheck->setEnabled(false);
    tlsCheck->setChecked(false);
    caEdit->setEnabled(false);
    browse->setEnabled(false);
    tlsCheck->setToolTip("这个构建没有 OpenSSL，不能使用 TLS");
#endif

    formError = new QLabel;
    formError->setObjectName("formError");
    formError->setWordWrap(true);

    auto *connectButton = new QPushButton("连接");
    connectButton->setObjectName("primaryButton");
    connectButton->setDefault(true);
    connectButton->setCursor(Qt::PointingHandCursor);

    auto *hint = new QLabel("命令行和 config.ini 仍然有效。启动时如果已经写了密钥，会直接开始连接。");
    hint->setObjectName("hintLabel");
    hint->setWordWrap(true);

    form->addWidget(title);
    form->addWidget(subtitle);
    form->addSpacing(6);
    form->addLayout(modeRow);
    form->addWidget(directFields);
    form->addWidget(relayFields);
    form->addWidget(fieldLabel("共享密钥"));
    form->addWidget(secretEdit);
    form->addWidget(showSecretCheck);
    form->addWidget(tlsFields);
    form->addWidget(formError);
    form->addWidget(connectButton);
    form->addWidget(hint);

    row->addWidget(card);
    row->addStretch(1);
    outer->addLayout(row);
    outer->addStretch(1);

    connect(directRadio, &QRadioButton::toggled, this, &RemoteViewer::onModeChanged);
    connect(connectButton, &QPushButton::clicked, this, &RemoteViewer::onConnectClicked);
    connect(secretEdit, &QLineEdit::returnPressed, this, &RemoteViewer::onConnectClicked);
    connect(hostEdit, &QLineEdit::returnPressed, this, &RemoteViewer::onConnectClicked);
    connect(roomEdit, &QLineEdit::returnPressed, this, &RemoteViewer::onConnectClicked);
    connect(showSecretCheck, &QCheckBox::toggled, this, [this](bool checked)
            { secretEdit->setEchoMode(checked ? QLineEdit::Normal : QLineEdit::Password); });
    connect(browse, &QPushButton::clicked, this, &RemoteViewer::onBrowseCa);
    connect(tlsCheck, &QCheckBox::toggled, caEdit, &QLineEdit::setEnabled);
    caEdit->setEnabled(tlsCheck->isChecked());
    onModeChanged();
    return page;
}

QWidget *RemoteViewer::buildSessionPage()
{
    auto *page = new QWidget;
    page->setObjectName("sessionPage");
    auto *layout = new QVBoxLayout(page);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    auto *toolbar = new QFrame;
    toolbar->setObjectName("toolbar");
    toolbar->setFixedHeight(52);
    auto *bar = new QHBoxLayout(toolbar);
    bar->setContentsMargins(14, 8, 14, 8);
    bar->setSpacing(8);

    statusDot = new QLabel;
    statusDot->setFixedSize(10, 10);
    statusText = new QLabel("未连接");
    statusText->setObjectName("statusText");

    fitButton = new QPushButton("适应窗口");
    originalButton = new QPushButton("原始大小");
    statsButton = new QPushButton("统计");
    fullButton = new QPushButton("全屏");
    auto *disconnectButton = new QPushButton("断开");
    disconnectButton->setObjectName("dangerButton");
    fitButton->setCheckable(true);
    originalButton->setCheckable(true);
    statsButton->setCheckable(true);
    fitButton->setChecked(true);
    statsButton->setChecked(true);
    fitButton->setToolTip("适应窗口 (Ctrl+0)");
    originalButton->setToolTip("原始大小 (Ctrl+1)");
    statsButton->setToolTip("显示或隐藏统计 (Ctrl+Shift+S)");
    fullButton->setToolTip("全屏 (F11)，Esc 退出全屏");
    disconnectButton->setToolTip("断开 (Ctrl+Shift+D)");
    for (QPushButton *button : {fitButton, originalButton, statsButton, fullButton, disconnectButton})
    {
        button->setCursor(Qt::PointingHandCursor);
    }

    bar->addWidget(statusDot, 0, Qt::AlignVCenter);
    bar->addWidget(statusText);
    bar->addStretch(1);
    bar->addWidget(fitButton);
    bar->addWidget(originalButton);
    bar->addWidget(statsButton);
    bar->addWidget(fullButton);
    bar->addWidget(disconnectButton);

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

    connect(fitButton, &QPushButton::clicked, this, &RemoteViewer::onFitClicked);
    connect(originalButton, &QPushButton::clicked, this, &RemoteViewer::onOriginalClicked);
    connect(statsButton, &QPushButton::toggled, this, &RemoteViewer::onStatsToggled);
    connect(fullButton, &QPushButton::clicked, this, &RemoteViewer::onFullscreenToggled);
    connect(disconnectButton, &QPushButton::clicked, this, &RemoteViewer::onDisconnectClicked);

    sessionShortcut(this, QKeySequence(Qt::Key_F11), [this]() { onFullscreenToggled(); });
    sessionShortcut(this, QKeySequence(Qt::CTRL | Qt::Key_0), [this]() { onFitClicked(); });
    sessionShortcut(this, QKeySequence(Qt::CTRL | Qt::Key_1), [this]() { onOriginalClicked(); });
    sessionShortcut(this, QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_S), [this]() { statsButton->toggle(); });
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
        fullButton->setText("全屏");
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

bool RemoteViewer::applyForm()
{
    const QString secret = secretEdit->text();
    if (secret.size() < AppConfig::kMinSecretLength)
    {
        setFormError("共享密钥至少 8 个字符。");
        return false;
    }

    const bool useRelay = relayRadio->isChecked();
    if (useRelay)
    {
        const QString host = relayHostEdit->text().trimmed();
        const QString room = roomEdit->text().trimmed();
        if (host.isEmpty() || room.isEmpty())
        {
            setFormError("中继需要主机和房间名。");
            return false;
        }
        config.relayHost = host.toStdString();
        config.relayPort = static_cast<unsigned short>(relayPortSpin->value());
        config.room = room.toStdString();
        config.useTls = false;
    }
    else
    {
        const QString host = hostEdit->text().trimmed();
        if (host.isEmpty())
        {
            setFormError("请填写主机地址。");
            return false;
        }
        config.host = host.toStdString();
        config.port = static_cast<unsigned short>(portSpin->value());
        config.relayHost.clear();
        config.relayPort = 0;
        config.room.clear();
        config.useTls = tlsCheck->isChecked();
        config.tlsCa = caEdit->text().trimmed().toStdString();
        if (config.useTls && config.tlsCa.empty())
        {
            setFormError("打开 TLS 时需要选择 CA 证书。");
            return false;
        }
    }

    config.secret = secret.toStdString();
    setFormError({});
    return true;
}

void RemoteViewer::setFormError(const QString &text)
{
    formError->setText(text);
}

void RemoteViewer::onConnectClicked()
{
    if (running)
    {
        return;
    }
    if (!applyForm())
    {
        return;
    }
#ifdef REMOTE_HAS_OPENSSL
    if (config.useTls && !TlsIo::initClient(config.tlsCa))
    {
        setFormError("TLS 初始化失败，请检查 CA 证书。");
        return;
    }
#else
    if (config.useTls)
    {
        setFormError("这个构建没有 OpenSSL，不能使用 TLS。");
        return;
    }
#endif
    start();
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

void RemoteViewer::onModeChanged()
{
    const bool direct = directRadio->isChecked();
    directFields->setVisible(direct);
    relayFields->setVisible(!direct);
    tlsFields->setVisible(direct);
}

void RemoteViewer::onBrowseCa()
{
    const QString path = QFileDialog::getOpenFileName(
        this,
        "选择 CA 证书",
        {},
        "证书 (*.crt *.pem *.cer);;所有文件 (*)");
    if (!path.isEmpty())
    {
        caEdit->setText(path);
        tlsCheck->setChecked(true);
    }
}

void RemoteViewer::onFitClicked()
{
    if (stack->currentWidget() != sessionPage)
    {
        return;
    }
    fitToWindow = true;
    fitButton->setChecked(true);
    originalButton->setChecked(false);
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
    fitButton->setChecked(false);
    originalButton->setChecked(true);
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
        fullButton->setText("全屏");
    }
    else
    {
        showFullScreen();
        fullButton->setText("退出全屏");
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
    if (recvThread.joinable())
    {
        recvThread.join();
    }
    if (!config.hasSecret())
    {
        setFormError("共享密钥至少 8 个字符。");
        showConnectPage();
        return;
    }

    totalFrameCount = 0;
    lastFrameSize = 0;
    currentFps = 0;
    fpsFrameCount = 0;
    fpsTimer.restart();
    imageWidth = 0;
    imageHeight = 0;
    lastFrame = {};
    imageLabel->clear();

    running = true;
    const QString target = targetText();
    setWindowTitle("RemoteControl — " + target);
    showSessionPage();
    setOverlay(true, "正在连接 " + target);
    postStatus("连接中 " + target);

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

                                 running = false;
                             });
}

void RemoteViewer::stopSession()
{
    running = false;
    closeCurrentSocket();
    if (recvThread.joinable())
    {
        recvThread.join();
    }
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

        for (std::size_t index = 0; index < decodedFrames.size(); ++index)
        {
            QImage image = takeFrameImage(decodedFrames[index]);
            if (image.isNull())
            {
                continue;
            }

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
    if (statusText != nullptr)
    {
        statusText->setText(connectionStatus);
    }
    QString color = "#8b93a7";
    if (connectionStatus.startsWith("已连接"))
    {
        color = "#3dd68c";
        setOverlay(false, {});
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
    if (statusDot != nullptr)
    {
        statusDot->setStyleSheet(QString("background: %1; border-radius: 5px;").arg(color));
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

bool RemoteViewer::mapToCapture(QPointF pos, int &x, int &y) const
{
    const int shownW = imageWidth > 0 ? imageWidth : frameWidth;
    const int shownH = imageHeight > 0 ? imageHeight : frameHeight;
    const int capW = captureWidth > 0 ? captureWidth : shownW;
    const int capH = captureHeight > 0 ? captureHeight : shownH;
    if (shownW <= 0 || shownH <= 0 || imageLabel == nullptr)
    {
        return false;
    }

    const double labelW = imageLabel->width();
    const double labelH = imageLabel->height();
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

void RemoteViewer::handleViewportMouse(QMouseEvent *event, bool press, bool release)
{
    if (overlayLabel != nullptr && overlayLabel->isVisible())
    {
        return;
    }
    if (stack == nullptr || stack->currentWidget() != sessionPage || imageLabel == nullptr || scroll == nullptr)
    {
        return;
    }
    const QPointF local = imageLabel->mapFrom(scroll->viewport(), event->position());
    if (press)
    {
        setFocus();
    }
    sendMouseMove(local);
    if (press)
    {
        sendMouseButton(event->button(), true);
    }
    if (release)
    {
        sendMouseButton(event->button(), false);
    }
}

bool RemoteViewer::eventFilter(QObject *watched, QEvent *event)
{
    if (scroll != nullptr && watched == scroll->viewport())
    {
        if (event->type() == QEvent::Resize)
        {
            positionChrome();
            if (fitToWindow && !lastFrame.isNull())
            {
                present(lastFrame);
            }
        }
        else if (event->type() == QEvent::MouseMove)
        {
            handleViewportMouse(static_cast<QMouseEvent *>(event), false, false);
            return true;
        }
        else if (event->type() == QEvent::MouseButtonPress)
        {
            handleViewportMouse(static_cast<QMouseEvent *>(event), true, false);
            return true;
        }
        else if (event->type() == QEvent::MouseButtonRelease)
        {
            handleViewportMouse(static_cast<QMouseEvent *>(event), false, true);
            return true;
        }
        else if (event->type() == QEvent::Wheel)
        {
            if (overlayLabel == nullptr || !overlayLabel->isVisible())
            {
                sendInts(CMD_MOUSE_WHEEL, {static_cast<QWheelEvent *>(event)->angleDelta().y()});
            }
            return true;
        }
    }
    return QWidget::eventFilter(watched, event);
}

void RemoteViewer::keyPressEvent(QKeyEvent *event)
{
    if (stack == nullptr || stack->currentWidget() != sessionPage || event->isAutoRepeat())
    {
        QWidget::keyPressEvent(event);
        return;
    }
    sendInts(CMD_KEY, {event->key(), 1});
    QWidget::keyPressEvent(event);
}

void RemoteViewer::keyReleaseEvent(QKeyEvent *event)
{
    if (stack == nullptr || stack->currentWidget() != sessionPage || event->isAutoRepeat())
    {
        QWidget::keyReleaseEvent(event);
        return;
    }
    sendInts(CMD_KEY, {event->key(), 0});
    QWidget::keyReleaseEvent(event);
}
