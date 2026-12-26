#include "home_page.hpp"

#include "app_icon_data.hpp"
#include "mobile_drop_server.hpp"
#include "update_checker.hpp"

#include <QApplication>
#include <QClipboard>
#include <QFrame>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QPixmap>
#include <QPushButton>
#include <QScrollArea>
#include <QStyle>
#include <QTimer>
#include <QUrl>
#include <QUrlQuery>
#include <QVBoxLayout>
#include <unordered_set>

HomePage::HomePage(const AppConfig &seed, QWidget *parent)
    : QWidget(parent),
      seedConfig(seed),
      storePath(RecentStore::defaultPath()),
      receiveDir(QString::fromStdString(seed.receiveDir.empty() ? "RemoteControl_Received" : seed.receiveDir))
{
    buildUi();
    refreshLocalCredentialSummary();
    reloadRecent();
}

void HomePage::buildUi()
{
    setStyleSheet(
        "HomePage { background: #0b111e; color: #e2e8f0; }"
        "QFrame#sidebar { background: #0f172a; border-right: 1px solid #1e293b; }"
        "QLabel#brandName { font-size: 16px; font-weight: 700; color: #f8fafc; background: transparent; }"
        "QLabel#brandVer { font-size: 11px; font-weight: 600; color: #94a3b8; background: #1e293b; border-radius: 5px; padding: 2px 6px; }"
        "QPushButton#navBtn { text-align: left; background: transparent; color: #94a3b8; border: none; border-radius: 9px; padding: 10px 14px; font-size: 13.5px; font-weight: 600; }"
        "QPushButton#navBtn:hover { background: #1e293b; color: #f8fafc; }"
        "QPushButton#navBtnActive { text-align: left; background: rgba(37, 99, 235, 0.18); color: #60a5fa; border: 1px solid rgba(59, 130, 246, 0.35); border-radius: 9px; padding: 10px 14px; font-size: 13.5px; font-weight: 700; }"
        "QPushButton#navUpdateBadge { text-align: left; background: rgba(16, 185, 129, 0.16); color: #34d399; border: 1px solid rgba(16, 185, 129, 0.4); border-radius: 9px; padding: 10px 14px; font-size: 13px; font-weight: 700; }"
        "QPushButton#navUpdateBadge:hover { background: rgba(16, 185, 129, 0.25); }"
        "QFrame#panel { background: #111827; border: 1px solid #1f2937; border-radius: 14px; }"
        "QLabel#panelHeading { font-size: 15px; font-weight: 700; color: #f8fafc; background: transparent; }"
        "QLabel#mutedLabel { font-size: 12px; color: #94a3b8; background: transparent; }"
        "QLabel#monoBig { font-family: 'Cascadia Mono', 'Consolas', monospace; font-size: 21px; font-weight: 700; color: #f8fafc; background: transparent; }"
        "QLabel#monoSecret { font-family: 'Cascadia Mono', 'Consolas', monospace; font-size: 16px; font-weight: 600; color: #cbd5e1; background: transparent; }"
        "QFrame#credTile { background: #0b111e; border: 1px solid #1e293b; border-radius: 10px; }"
        "QLineEdit#quickInput { background: #0b111e; color: #f8fafc; border: 1px solid #293548; border-radius: 10px; padding: 10px 14px; font-size: 13.5px; }"
        "QLineEdit#quickInput:focus { border-color: #3b82f6; }"
        "QPushButton#primaryAction { background: #2563eb; color: #ffffff; border: none; border-radius: 9px; padding: 9px 16px; font-size: 13px; font-weight: 600; }"
        "QPushButton#primaryAction:hover { background: #3b82f6; }"
        "QPushButton#secondaryAction { background: #1e293b; color: #e2e8f0; border: 1px solid #334155; border-radius: 9px; padding: 9px 14px; font-size: 13px; font-weight: 600; }"
        "QPushButton#secondaryAction:hover { background: #273449; color: #ffffff; }"
        "QPushButton#emeraldAction { background: #059669; color: #ffffff; border: none; border-radius: 9px; padding: 9px 16px; font-size: 13px; font-weight: 600; }"
        "QPushButton#emeraldAction:hover { background: #10b981; }"
        "QFrame#devRow { background: #0b111e; border: 1px solid #1e293b; border-radius: 10px; }"
        "QFrame#devRow:hover { border-color: #334155; }"
        "QLabel#emptyText { font-size: 13px; color: #64748b; background: transparent; }");

    auto *outer = new QHBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(0);

    // ==================== 左侧商业级导航栏 ====================
    auto *sidebar = new QFrame;
    sidebar->setObjectName("sidebar");
    sidebar->setFixedWidth(214);
    auto *sideLay = new QVBoxLayout(sidebar);
    sideLay->setContentsMargins(16, 20, 16, 16);
    sideLay->setSpacing(6);

    auto *brandRow = new QHBoxLayout;
    brandRow->setSpacing(10);
    auto *logoLbl = new QLabel;
    logoLbl->setFixedSize(32, 32);
    QPixmap pm;
    if (pm.loadFromData(kAppIconPngData, static_cast<unsigned int>(kAppIconPngSize), "PNG"))
    {
        logoLbl->setPixmap(pm.scaled(32, 32, Qt::KeepAspectRatio, Qt::SmoothTransformation));
    }
    auto *brandCol = new QVBoxLayout;
    brandCol->setSpacing(2);
    auto *brandName = new QLabel("RemoteControl");
    brandName->setObjectName("brandName");
    auto *brandVer = new QLabel(QStringLiteral("v%1").arg(UpdateChecker::currentVersion()));
    brandVer->setObjectName("brandVer");
    brandVer->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
    brandCol->addWidget(brandName);
    brandCol->addWidget(brandVer);
    brandRow->addWidget(logoLbl);
    brandRow->addLayout(brandCol, 1);
    sideLay->addLayout(brandRow);
    sideLay->addSpacing(18);

    auto makeNav = [&](const QString &label, bool active, const auto &handler) -> QPushButton * {
        auto *btn = new QPushButton(label);
        btn->setObjectName(active ? "navBtnActive" : "navBtn");
        btn->setCursor(Qt::PointingHandCursor);
        connect(btn, &QPushButton::clicked, this, handler);
        sideLay->addWidget(btn);
        return btn;
    };

    makeNav("控制台总览", true, []() {});
    makeNav("连接远程设备", false, [this]() { emit openRemoteControlRequested(); });
    makeNav("共享本机 / 扫码", false, [this]() { emit openShareHostRequested(); });
    makeNav("手机互传", false, [this]() { emit openMobileDropRequested(); });
    makeNav("接收文件目录", false, [this]() { emit openReceiveDirRequested(); });

    sideLay->addStretch(1);

    auto *sideSep = new QFrame;
    sideSep->setFixedHeight(1);
    sideSep->setStyleSheet("background: #1e293b; border: none; margin: 6px 4px;");
    sideLay->addWidget(sideSep);

    makeNav("桌面悬浮球", false, [this]() { emit toggleFloatingBallRequested(); });
    makeNav("运行日志", false, [this]() { emit openLogsRequested(); });
    updateNavBtn = makeNav("检查更新", false, [this]() { emit checkUpdateRequested(); });
    makeNav("系统设置", false, [this]() { emit openSettingsRequested(); });

    outer->addWidget(sidebar);

    // ==================== 右侧主工作区 ====================
    auto *mainWrap = new QWidget;
    auto *mainLay = new QVBoxLayout(mainWrap);
    mainLay->setContentsMargins(26, 22, 26, 22);
    mainLay->setSpacing(16);

    // 1. 本机设备信息卡片（ToDesk 风格：直接看地址、密码、复制口令、开被控）
    auto *localCard = new QFrame;
    localCard->setObjectName("panel");
    auto *localLay = new QVBoxLayout(localCard);
    localLay->setContentsMargins(20, 18, 20, 18);
    localLay->setSpacing(14);

    auto *localHead = new QHBoxLayout;
    auto *localTitle = new QLabel("此设备（允许他人远程控制本机）");
    localTitle->setObjectName("panelHeading");
    hostStateBadge = new QLabel("● 被控端未启动");
    hostStateBadge->setStyleSheet(
        "font-size: 12px; font-weight: 600; color: #94a3b8; background: #1e293b; "
        "border-radius: 7px; padding: 4px 10px;");
    localHead->addWidget(localTitle);
    localHead->addStretch(1);
    localHead->addWidget(hostStateBadge);
    localLay->addLayout(localHead);

    auto *credRow = new QHBoxLayout;
    credRow->setSpacing(12);

    auto *addrTile = new QFrame;
    addrTile->setObjectName("credTile");
    auto *addrLay = new QVBoxLayout(addrTile);
    addrLay->setContentsMargins(14, 12, 14, 12);
    addrLay->setSpacing(4);
    auto *addrLbl = new QLabel("本机连接地址");
    addrLbl->setObjectName("mutedLabel");
    lanAddrValue = new QLabel("127.0.0.1:9999");
    lanAddrValue->setObjectName("monoBig");
    lanAddrValue->setTextInteractionFlags(Qt::TextSelectableByMouse);
    addrLay->addWidget(addrLbl);
    addrLay->addWidget(lanAddrValue);

    auto *secTile = new QFrame;
    secTile->setObjectName("credTile");
    auto *secLay = new QVBoxLayout(secTile);
    secLay->setContentsMargins(14, 12, 14, 12);
    secLay->setSpacing(4);
    auto *secLbl = new QLabel("安全密码状态");
    secLbl->setObjectName("mutedLabel");
    secretPreviewLabel = new QLabel("尚未设置固定密码");
    secretPreviewLabel->setObjectName("monoSecret");
    secLay->addWidget(secLbl);
    secLay->addWidget(secretPreviewLabel);

    credRow->addWidget(addrTile, 3);
    credRow->addWidget(secTile, 2);
    localLay->addLayout(credRow);

    auto *localActions = new QHBoxLayout;
    localActions->setSpacing(10);

    shareHostActionBtn = new QPushButton("开启共享 / 查看二维码");
    shareHostActionBtn->setObjectName("emeraldAction");
    shareHostActionBtn->setCursor(Qt::PointingHandCursor);
    connect(shareHostActionBtn, &QPushButton::clicked, this, &HomePage::openShareHostRequested);

    copyLocalUriBtn = new QPushButton("复制本机连接口令");
    copyLocalUriBtn->setObjectName("primaryAction");
    copyLocalUriBtn->setCursor(Qt::PointingHandCursor);
    connect(copyLocalUriBtn, &QPushButton::clicked, this, [this]() {
        const QString uri = buildLocalPairingUri();
        if (uri.isEmpty())
        {
            emit openShareHostRequested();
            return;
        }
        if (QClipboard *cb = QApplication::clipboard())
        {
            cb->setText(uri);
        }
        copyLocalUriBtn->setText("✓ 已复制口令（可发给手机/好友）");
        QTimer::singleShot(2200, copyLocalUriBtn, [this]() {
            if (copyLocalUriBtn != nullptr)
            {
                copyLocalUriBtn->setText("复制本机连接口令");
            }
        });
    });

    auto *copyAddrBtn = new QPushButton("仅复制地址");
    copyAddrBtn->setObjectName("secondaryAction");
    copyAddrBtn->setCursor(Qt::PointingHandCursor);
    connect(copyAddrBtn, &QPushButton::clicked, this, [this, copyAddrBtn]() {
        if (QClipboard *cb = QApplication::clipboard())
        {
            cb->setText(lanAddrValue->text());
        }
        copyAddrBtn->setText("✓ 已复制");
        QTimer::singleShot(1600, copyAddrBtn, [copyAddrBtn]() {
            copyAddrBtn->setText("仅复制地址");
        });
    });

    localActions->addWidget(shareHostActionBtn);
    localActions->addWidget(copyLocalUriBtn);
    localActions->addWidget(copyAddrBtn);
    localActions->addStretch(1);
    localLay->addLayout(localActions);
    mainLay->addWidget(localCard);

    // 2. 快速连接条（粘贴口令或输 IP 直接连）
    auto *quickCard = new QFrame;
    quickCard->setObjectName("panel");
    auto *quickLay = new QHBoxLayout(quickCard);
    quickLay->setContentsMargins(18, 14, 18, 14);
    quickLay->setSpacing(10);

    quickConnectInput = new QLineEdit;
    quickConnectInput->setObjectName("quickInput");
    quickConnectInput->setPlaceholderText("粘贴连接口令 (rc://...) 或输入对方 IP:端口 进行快速连接");
    connect(quickConnectInput, &QLineEdit::returnPressed, this, [this]() {
        const QString text = quickConnectInput->text().trimmed();
        if (!text.isEmpty())
        {
            emit quickUriConnectRequested(text);
        }
        else
        {
            emit openRemoteControlRequested();
        }
    });

    auto *pasteBtn = new QPushButton("粘贴口令");
    pasteBtn->setObjectName("secondaryAction");
    pasteBtn->setCursor(Qt::PointingHandCursor);
    connect(pasteBtn, &QPushButton::clicked, this, [this]() {
        if (QClipboard *cb = QApplication::clipboard())
        {
            const QString raw = cb->text().trimmed();
            if (!raw.isEmpty())
            {
                quickConnectInput->setText(raw);
                if (raw.startsWith("rc://", Qt::CaseInsensitive))
                {
                    emit quickUriConnectRequested(raw);
                }
            }
        }
    });

    auto *goConnectBtn = new QPushButton("立即连接");
    goConnectBtn->setObjectName("primaryAction");
    goConnectBtn->setCursor(Qt::PointingHandCursor);
    connect(goConnectBtn, &QPushButton::clicked, this, [this]() {
        const QString text = quickConnectInput->text().trimmed();
        if (!text.isEmpty())
        {
            emit quickUriConnectRequested(text);
        }
        else
        {
            emit openRemoteControlRequested();
        }
    });

    quickLay->addWidget(quickConnectInput, 1);
    quickLay->addWidget(pasteBtn);
    quickLay->addWidget(goConnectBtn);
    mainLay->addWidget(quickCard);

    // 3. 我的设备列表卡片（支持一键直连、复制口令、重命名、移除）
    auto *devicesCard = new QFrame;
    devicesCard->setObjectName("panel");
    auto *devCardLay = new QVBoxLayout(devicesCard);
    devCardLay->setContentsMargins(20, 16, 20, 16);
    devCardLay->setSpacing(10);

    auto *devHead = new QHBoxLayout;
    auto *devTitle = new QLabel("我的设备 · 无人值守一键直连");
    devTitle->setObjectName("panelHeading");
    auto *devHint = new QLabel("支持随时命名备注与复制分享口令");
    devHint->setObjectName("mutedLabel");
    devHead->addWidget(devTitle);
    devHead->addStretch(1);
    devHead->addWidget(devHint);
    devCardLay->addLayout(devHead);

    auto *scrollArea = new QScrollArea;
    scrollArea->setWidgetResizable(true);
    scrollArea->setFrameShape(QFrame::NoFrame);
    scrollArea->setStyleSheet("QScrollArea { background: transparent; }");

    recentListBox = new QWidget;
    recentListBox->setStyleSheet("background: transparent;");
    recentListLayout = new QVBoxLayout(recentListBox);
    recentListLayout->setContentsMargins(0, 0, 0, 0);
    recentListLayout->setSpacing(8);
    scrollArea->setWidget(recentListBox);

    devCardLay->addWidget(scrollArea, 1);
    mainLay->addWidget(devicesCard, 1);

    outer->addWidget(mainWrap, 1);
}

void HomePage::updateSeedConfig(const AppConfig &cfg)
{
    seedConfig = cfg;
    refreshLocalCredentialSummary();
}

void HomePage::refreshLocalCredentialSummary()
{
    const auto ips = MobileDropServer::enumerateLanIPv4s();
    const QString primaryIp = ips.empty() ? QStringLiteral("127.0.0.1") : QString::fromStdString(ips.front());
    const int port = seedConfig.port > 0 ? seedConfig.port : 9999;

    if (lanAddrValue != nullptr)
    {
        if (!seedConfig.relayHost.empty())
        {
            lanAddrValue->setText(QString("%1:%2 / %3")
                                      .arg(QString::fromStdString(seedConfig.relayHost))
                                      .arg(seedConfig.relayPort > 0 ? seedConfig.relayPort : 9999)
                                      .arg(QString::fromStdString(seedConfig.room)));
        }
        else
        {
            lanAddrValue->setText(QString("%1:%2").arg(primaryIp).arg(port));
        }
    }
    if (secretPreviewLabel != nullptr)
    {
        if (seedConfig.secret.empty())
        {
            secretPreviewLabel->setText("点击「开启共享」自动生成或固定");
        }
        else
        {
            secretPreviewLabel->setText(QStringLiteral("已配置固定密码（%1 位）").arg(seedConfig.secret.size()));
        }
    }
}

QString HomePage::buildLocalPairingUri() const
{
    if (seedConfig.secret.empty())
    {
        return {};
    }
    QUrl url;
    url.setScheme("rc");
    url.setHost("connect");
    QUrlQuery q;
    if (!seedConfig.relayHost.empty() && !seedConfig.room.empty())
    {
        q.addQueryItem("r", "1");
        q.addQueryItem("h", QString::fromStdString(seedConfig.relayHost));
        q.addQueryItem("p", QString::number(seedConfig.relayPort > 0 ? seedConfig.relayPort : 9999));
        q.addQueryItem("room", QString::fromStdString(seedConfig.room));
    }
    else
    {
        const auto ips = MobileDropServer::enumerateLanIPv4s();
        const QString ip = ips.empty() ? QStringLiteral("127.0.0.1") : QString::fromStdString(ips.front());
        q.addQueryItem("h", ip);
        q.addQueryItem("p", QString::number(seedConfig.port > 0 ? seedConfig.port : 9999));
    }
    q.addQueryItem("s", QString::fromStdString(seedConfig.secret));
    url.setQuery(q);
    return url.toString(QUrl::FullyEncoded);
}

QString HomePage::buildDevicePairingUri(const SavedDevice &dev)
{
    QUrl url;
    url.setScheme("rc");
    url.setHost("connect");
    QUrlQuery q;
    if (dev.useRelay)
    {
        q.addQueryItem("r", "1");
        q.addQueryItem("room", QString::fromStdString(dev.room));
    }
    q.addQueryItem("h", QString::fromStdString(dev.host));
    q.addQueryItem("p", QString::number(dev.port));
    if (!dev.secret.empty())
    {
        q.addQueryItem("s", QString::fromStdString(dev.secret));
    }
    url.setQuery(q);
    return url.toString(QUrl::FullyEncoded);
}

void HomePage::setHostSummary(bool running, const QString &text)
{
    if (hostStateBadge != nullptr)
    {
        hostStateBadge->setText(QStringLiteral("● ") + text);
        if (running)
        {
            hostStateBadge->setStyleSheet(
                "font-size: 12px; font-weight: 700; color: #34d399; background: rgba(16,185,129,0.15); "
                "border: 1px solid rgba(16,185,129,0.35); border-radius: 7px; padding: 4px 10px;");
        }
        else
        {
            hostStateBadge->setStyleSheet(
                "font-size: 12px; font-weight: 600; color: #94a3b8; background: #1e293b; "
                "border-radius: 7px; padding: 4px 10px;");
        }
    }
    if (shareHostActionBtn != nullptr)
    {
        shareHostActionBtn->setText(running ? "管理被控端 / 查看二维码" : "开启共享 / 查看二维码");
    }
}

void HomePage::updateReceiveDir(const QString &dir)
{
    receiveDir = dir;
}

void HomePage::setUpdateBadge(const QString &latestTag)
{
    if (updateNavBtn == nullptr || latestTag.isEmpty())
    {
        return;
    }
    updateNavBtn->setText(QStringLiteral("发现新版本 %1").arg(latestTag));
    updateNavBtn->setObjectName("navUpdateBadge");
    updateNavBtn->style()->unpolish(updateNavBtn);
    updateNavBtn->style()->polish(updateNavBtn);
}

void HomePage::reloadRecent()
{
    if (recentListLayout == nullptr)
    {
        return;
    }
    while (QLayoutItem *item = recentListLayout->takeAt(0))
    {
        if (QWidget *w = item->widget())
        {
            w->deleteLater();
        }
        delete item;
    }

    const auto devices = DeviceBook::load();
    const auto recents = RecentStore::load(storePath);

    if (devices.empty() && recents.empty())
    {
        auto *empty = new QLabel("暂无已保存的设备。点击左侧「连接远程设备」或在上方粘贴口令连接后，设备将自动出现在这里，支持命名备注与一键免密直连。");
        empty->setObjectName("emptyText");
        empty->setWordWrap(true);
        recentListLayout->addWidget(empty);
        recentListLayout->addStretch(1);
        return;
    }

    for (const SavedDevice &dev : devices)
    {
        auto *row = new QFrame;
        row->setObjectName("devRow");
        auto *rowLay = new QHBoxLayout(row);
        rowLay->setContentsMargins(14, 10, 10, 10);
        rowLay->setSpacing(8);

        const QString modeTag = dev.useRelay ? QStringLiteral("中继") : QStringLiteral("直连");
        const QString addr = dev.useRelay
                                 ? QString("%1:%2 / %3").arg(QString::fromStdString(dev.host)).arg(dev.port).arg(QString::fromStdString(dev.room))
                                 : QString("%1:%2").arg(QString::fromStdString(dev.host)).arg(dev.port);

        auto *infoCol = new QVBoxLayout;
        infoCol->setSpacing(2);
        auto *nameLbl = new QLabel(QString::fromUtf8(dev.displayName().c_str()));
        nameLbl->setStyleSheet("font-size: 14px; font-weight: 700; color: #f8fafc; background: transparent;");
        auto *subLbl = new QLabel(QString("[%1] %2").arg(modeTag, addr));
        subLbl->setStyleSheet("font-size: 12px; color: #94a3b8; font-family: 'Cascadia Mono', Consolas, monospace; background: transparent;");
        infoCol->addWidget(nameLbl);
        infoCol->addWidget(subLbl);

        auto *badge = new QLabel(dev.hasSecret() ? "无人值守" : "需输密码");
        badge->setStyleSheet(dev.hasSecret()
                                 ? "font-size: 11px; font-weight: 700; color: #34d399; background: rgba(16,185,129,0.14); border-radius: 6px; padding: 3px 8px;"
                                 : "font-size: 11px; color: #94a3b8; background: #1e293b; border-radius: 6px; padding: 3px 8px;");

        auto *connectBtn = new QPushButton("直连");
        connectBtn->setCursor(Qt::PointingHandCursor);
        connectBtn->setStyleSheet(
            "QPushButton { background: #2563eb; color: #ffffff; border: none; border-radius: 7px; padding: 5px 12px; font-size: 12px; font-weight: 600; }"
            "QPushButton:hover { background: #3b82f6; }");
        connect(connectBtn, &QPushButton::clicked, this, [this, dev]() {
            emit directConnectDeviceRequested(dev);
        });

        auto *copyBtn = new QPushButton("复制口令");
        copyBtn->setCursor(Qt::PointingHandCursor);
        copyBtn->setStyleSheet(
            "QPushButton { background: #1e293b; color: #cbd5e1; border: 1px solid #334155; border-radius: 7px; padding: 5px 10px; font-size: 12px; font-weight: 600; }"
            "QPushButton:hover { background: #293548; color: #ffffff; }");
        connect(copyBtn, &QPushButton::clicked, this, [dev, copyBtn]() {
            if (QClipboard *cb = QApplication::clipboard())
            {
                cb->setText(buildDevicePairingUri(dev));
            }
            copyBtn->setText("已复制");
            QTimer::singleShot(1500, copyBtn, [copyBtn]() {
                copyBtn->setText("复制口令");
            });
        });

        auto *renameBtn = new QPushButton("命名");
        renameBtn->setCursor(Qt::PointingHandCursor);
        renameBtn->setStyleSheet(
            "QPushButton { background: #1e293b; color: #93c5fd; border: 1px solid #334155; border-radius: 7px; padding: 5px 10px; font-size: 12px; font-weight: 600; }"
            "QPushButton:hover { background: #293548; }");
        const std::string key = dev.uniqueKey();
        const QString curAlias = QString::fromUtf8(dev.alias.c_str());
        connect(renameBtn, &QPushButton::clicked, this, [this, key, curAlias]() {
            bool ok = false;
            const QString nextName = QInputDialog::getText(
                this,
                QStringLiteral("命名设备"),
                QStringLiteral("输入便于识别的备注名称（例如：家里台式机 / 公司电脑）："),
                QLineEdit::Normal,
                curAlias,
                &ok);
            if (ok)
            {
                DeviceBook::renameByKey(key, nextName.trimmed().toUtf8().toStdString());
                reloadRecent();
            }
        });

        auto *delBtn = new QPushButton("×");
        delBtn->setFixedSize(26, 26);
        delBtn->setCursor(Qt::PointingHandCursor);
        delBtn->setToolTip("移除设备");
        delBtn->setStyleSheet(
            "QPushButton { background: transparent; border: none; color: #64748b; font-size: 15px; font-weight: 700; border-radius: 6px; }"
            "QPushButton:hover { background: rgba(239,68,68,0.2); color: #fca5a5; }");
        connect(delBtn, &QPushButton::clicked, this, [this, key]() {
            DeviceBook::removeByKey(key);
            reloadRecent();
        });

        rowLay->addLayout(infoCol, 1);
        rowLay->addWidget(badge);
        rowLay->addWidget(connectBtn);
        rowLay->addWidget(copyBtn);
        rowLay->addWidget(renameBtn);
        rowLay->addWidget(delBtn);
        recentListLayout->addWidget(row);
    }

    std::unordered_set<std::string> savedKeys;
    for (const SavedDevice &d : devices)
    {
        savedKeys.insert(d.uniqueKey());
    }

    std::vector<RecentTarget> extraRecents;
    for (const RecentTarget &item : recents)
    {
        const std::string rk = (item.useRelay ? "R|" : "D|") + item.host + "|" + std::to_string(item.port) + "|" + item.room;
        if (savedKeys.find(rk) == savedKeys.end())
        {
            extraRecents.push_back(item);
        }
    }

    if (!extraRecents.empty())
    {
        if (!devices.empty())
        {
            auto *sep = new QLabel("其他最近连接记录");
            sep->setStyleSheet("font-size: 12px; color: #64748b; padding-top: 6px; background: transparent;");
            recentListLayout->addWidget(sep);
        }
        for (const RecentTarget &item : extraRecents)
        {
            auto *rRow = new QFrame;
            rRow->setObjectName("devRow");
            auto *rLay = new QHBoxLayout(rRow);
            rLay->setContentsMargins(14, 8, 10, 8);
            rLay->setSpacing(8);

            const QString title = item.useRelay
                                      ? QString("[中继] %1:%2 / %3")
                                            .arg(QString::fromStdString(item.host))
                                            .arg(item.port)
                                            .arg(QString::fromStdString(item.room))
                                      : QString("[直连] %1:%2")
                                            .arg(QString::fromStdString(item.host))
                                            .arg(item.port);
            auto *lbl = new QLabel(title);
            lbl->setStyleSheet("font-size: 13px; font-weight: 600; color: #cbd5e1; font-family: 'Cascadia Mono', Consolas, monospace; background: transparent;");

            auto *goBtn = new QPushButton("连接");
            goBtn->setCursor(Qt::PointingHandCursor);
            goBtn->setStyleSheet(
                "QPushButton { background: #1e293b; color: #e2e8f0; border: 1px solid #334155; border-radius: 7px; padding: 5px 12px; font-size: 12px; font-weight: 600; }"
                "QPushButton:hover { background: #293548; }");
            connect(goBtn, &QPushButton::clicked, this, [this, item]() {
                emit quickConnectRecentRequested(item);
            });

            auto *nameBtn = new QPushButton("命名收藏");
            nameBtn->setCursor(Qt::PointingHandCursor);
            nameBtn->setStyleSheet(
                "QPushButton { background: #1e293b; color: #93c5fd; border: 1px solid #334155; border-radius: 7px; padding: 5px 10px; font-size: 12px; font-weight: 600; }"
                "QPushButton:hover { background: #293548; }");
            connect(nameBtn, &QPushButton::clicked, this, [this, item]() {
                bool ok = false;
                const QString nextName = QInputDialog::getText(
                    this,
                    QStringLiteral("为连接记录命名"),
                    QStringLiteral("输入备注名称后将保存到「我的设备」："),
                    QLineEdit::Normal,
                    {},
                    &ok);
                if (ok && !nextName.trimmed().isEmpty())
                {
                    DeviceBook::upsertFromRecent(item, nextName.trimmed().toUtf8().toStdString());
                    reloadRecent();
                }
            });

            rLay->addWidget(lbl, 1);
            rLay->addWidget(goBtn);
            rLay->addWidget(nameBtn);
            recentListLayout->addWidget(rRow);
        }
    }
    recentListLayout->addStretch(1);
}
