#include "home_page.hpp"

#include "mobile_drop_server.hpp"

#include <QDateTime>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QScrollArea>
#include <QTimer>
#include <QVBoxLayout>
#include <functional>

namespace
{
QString weekdayChinese(int dayOfWeek)
{
    static const char *kDays[] = {"", "周一", "周二", "周三", "周四", "周五", "周六", "周日"};
    if (dayOfWeek >= 1 && dayOfWeek <= 7)
    {
        return QString::fromUtf8(kDays[dayOfWeek]);
    }
    return {};
}
} // namespace

HomePage::HomePage(const AppConfig &seed, QWidget *parent)
    : QWidget(parent),
      storePath(RecentStore::defaultPath()),
      receiveDir(QString::fromStdString(seed.receiveDir.empty() ? "RemoteControl_Received" : seed.receiveDir))
{
    buildUi();
    reloadRecent();
    updateClock();

    clockTimer = new QTimer(this);
    connect(clockTimer, &QTimer::timeout, this, &HomePage::updateClock);
    clockTimer->start(1000);
}

void HomePage::buildUi()
{
    setStyleSheet(
        "HomePage { background: #0f141e; color: #f1f5f9; }"
        "QFrame#topBar { background: #141a26; border-bottom: 1px solid #222c3f; }"
        "QLabel#brandTitle { font-size: 18px; font-weight: 800; color: #f8fafc; background: transparent; }"
        "QLabel#brandSub { font-size: 12px; color: #8b9bb4; background: transparent; }"
        "QPushButton#topBtn { background: #1f293b; color: #dbeafe; border: 1px solid #303e57; border-radius: 9px; padding: 6px 14px; font-size: 13px; font-weight: 600; }"
        "QPushButton#topBtn:hover { background: #29364d; }"
        "QFrame#sideCard { background: #181f2c; border: 1px solid #2a354a; border-radius: 16px; }"
        "QLabel#clockTime { font-size: 34px; font-weight: 800; color: #f8fafc; background: transparent; }"
        "QLabel#clockDate { font-size: 13px; color: #94a3b8; background: transparent; }"
        "QLabel#ipPill { font-size: 12px; color: #7dd3fc; background: rgba(56,189,248,0.12); border: 1px solid rgba(56,189,248,0.28); border-radius: 8px; padding: 5px 10px; }"
        "QLabel#hostPill { font-size: 12px; color: #94a3b8; background: #101622; border: 1px solid #253045; border-radius: 8px; padding: 5px 10px; }"
        "QLabel#sectionTitle { font-size: 14px; font-weight: 700; color: #e2e8f0; background: transparent; }"
        "QLabel#emptyText { font-size: 13px; color: #64748b; background: transparent; }"
        "QPushButton#recentItem { text-align: left; background: #111723; color: #e2e8f0; border: 1px solid #243046; border-radius: 10px; padding: 10px 12px; font-size: 13px; font-weight: 600; }"
        "QPushButton#recentItem:hover { background: #1d273a; border-color: #3b82f6; }");

    auto *outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(0);

    // 顶部极简栏
    auto *topBar = new QFrame;
    topBar->setObjectName("topBar");
    topBar->setFixedHeight(58);
    auto *topLayout = new QHBoxLayout(topBar);
    topLayout->setContentsMargins(24, 0, 24, 0);
    topLayout->setSpacing(12);

    auto *brandTitle = new QLabel("RemoteControl");
    brandTitle->setObjectName("brandTitle");
    auto *brandSub = new QLabel("远程桌面 · 手机互传");
    brandSub->setObjectName("brandSub");

    auto *settingsBtn = new QPushButton("⚙ 设置");
    settingsBtn->setObjectName("topBtn");
    settingsBtn->setCursor(Qt::PointingHandCursor);
    connect(settingsBtn, &QPushButton::clicked, this, &HomePage::openSettingsRequested);

    topLayout->addWidget(brandTitle);
    topLayout->addWidget(brandSub);
    topLayout->addStretch(1);
    topLayout->addWidget(settingsBtn);
    outer->addWidget(topBar);

    // 主内容双栏（左：2x2 腾讯会议风大瓷砖，右：实时时钟 + 最近连接）
    auto *bodyWrap = new QWidget;
    auto *bodyLayout = new QHBoxLayout(bodyWrap);
    bodyLayout->setContentsMargins(32, 28, 32, 28);
    bodyLayout->setSpacing(26);

    // 左侧功能大厅
    auto *leftCol = new QVBoxLayout;
    leftCol->setSpacing(16);
    leftCol->addStretch(1);

    auto *grid = new QGridLayout;
    grid->setHorizontalSpacing(18);
    grid->setVerticalSpacing(18);

    grid->addWidget(
        makeActionTile("🖥", "远程控制", "直连或中继控制其他电脑", "#2563eb", "#1d4ed8",
                       [this]() { emit openRemoteControlRequested(); }),
        0, 0);
    grid->addWidget(
        makeActionTile("📡", "共享本机", "一键开启被控端供他人连接", "#059669", "#047857",
                       [this]() { emit openShareHostRequested(); }),
        0, 1);
    grid->addWidget(
        makeActionTile("📱", "手机互传", "扫码双向传照片、文件与文本", "#6366f1", "#4f46e5",
                       [this]() { emit openMobileDropRequested(); }),
        1, 0);
    grid->addWidget(
        makeActionTile("📂", "接收目录", "查看远程与手机传来的文件", "#d97706", "#b45309",
                       [this]() { emit openReceiveDirRequested(); }),
        1, 1);

    leftCol->addLayout(grid);
    leftCol->addStretch(1);

    // 右侧状态与历史面板
    auto *rightCol = new QVBoxLayout;
    rightCol->setSpacing(16);

    auto *infoCard = new QFrame;
    infoCard->setObjectName("sideCard");
    auto *infoLayout = new QVBoxLayout(infoCard);
    infoLayout->setContentsMargins(20, 18, 20, 18);
    infoLayout->setSpacing(8);

    clockTimeLabel = new QLabel("00:00");
    clockTimeLabel->setObjectName("clockTime");
    clockDateLabel = new QLabel("");
    clockDateLabel->setObjectName("clockDate");

    const auto ips = MobileDropServer::enumerateLanIPv4s();
    const QString primaryIp = ips.empty() ? QStringLiteral("127.0.0.1") : QString::fromStdString(ips.front());
    lanIpLabel = new QLabel("本机局域网 IP：" + primaryIp);
    lanIpLabel->setObjectName("ipPill");
    lanIpLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);

    hostStateLabel = new QLabel("● 被控端未启动");
    hostStateLabel->setObjectName("hostPill");

    infoLayout->addWidget(clockTimeLabel);
    infoLayout->addWidget(clockDateLabel);
    infoLayout->addSpacing(4);
    infoLayout->addWidget(lanIpLabel);
    infoLayout->addWidget(hostStateLabel);
    rightCol->addWidget(infoCard);

    // 最近连接卡片
    auto *recentCard = new QFrame;
    recentCard->setObjectName("sideCard");
    auto *recentCardLayout = new QVBoxLayout(recentCard);
    recentCardLayout->setContentsMargins(18, 16, 18, 16);
    recentCardLayout->setSpacing(10);

    auto *recentTitle = new QLabel("我的设备 · 一键无人值守直连");
    recentTitle->setObjectName("sectionTitle");
    recentCardLayout->addWidget(recentTitle);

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

    recentCardLayout->addWidget(scrollArea, 1);
    rightCol->addWidget(recentCard, 1);

    bodyLayout->addLayout(leftCol, 5);
    bodyLayout->addLayout(rightCol, 4);
    outer->addWidget(bodyWrap, 1);
}

QWidget *HomePage::makeActionTile(const QString &glyph, const QString &title, const QString &subtitle,
                                  const QString &bgNormal, const QString &bgHover,
                                  const std::function<void()> &onClick)
{
    auto *btn = new QPushButton;
    btn->setMinimumSize(188, 152);
    btn->setCursor(Qt::PointingHandCursor);
    btn->setStyleSheet(QString(
                           "QPushButton { background: %1; border: none; border-radius: 18px; text-align: left; }"
                           "QPushButton:hover { background: %2; }")
                           .arg(bgNormal, bgHover));

    auto *lay = new QVBoxLayout(btn);
    lay->setContentsMargins(20, 18, 20, 18);
    lay->setSpacing(6);

    auto *iconLbl = new QLabel(glyph);
    iconLbl->setStyleSheet("font-size: 30px; background: transparent; color: #ffffff;");
    iconLbl->setAttribute(Qt::WA_TransparentForMouseEvents);

    auto *titleLbl = new QLabel(title);
    titleLbl->setStyleSheet("font-size: 17px; font-weight: 800; background: transparent; color: #ffffff;");
    titleLbl->setAttribute(Qt::WA_TransparentForMouseEvents);

    auto *subLbl = new QLabel(subtitle);
    subLbl->setWordWrap(true);
    subLbl->setStyleSheet("font-size: 12px; background: transparent; color: rgba(255,255,255,0.85);");
    subLbl->setAttribute(Qt::WA_TransparentForMouseEvents);

    lay->addWidget(iconLbl);
    lay->addStretch(1);
    lay->addWidget(titleLbl);
    lay->addWidget(subLbl);

    connect(btn, &QPushButton::clicked, this, [onClick]() { onClick(); });
    return btn;
}

void HomePage::updateClock()
{
    const QDateTime now = QDateTime::currentDateTime();
    clockTimeLabel->setText(now.toString("HH:mm"));
    clockDateLabel->setText(now.toString("yyyy年MM月dd日 ") + weekdayChinese(now.date().dayOfWeek()));
}

void HomePage::setHostSummary(bool running, const QString &text)
{
    if (hostStateLabel == nullptr)
    {
        return;
    }
    hostStateLabel->setText((running ? QStringLiteral("● ") : QStringLiteral("● ")) + text);
    if (running)
    {
        hostStateLabel->setStyleSheet(
            "font-size: 12px; color: #34d399; background: rgba(16,185,129,0.14); "
            "border: 1px solid rgba(16,185,129,0.35); border-radius: 8px; padding: 5px 10px;");
    }
    else
    {
        hostStateLabel->setStyleSheet(
            "font-size: 12px; color: #94a3b8; background: #101622; "
            "border: 1px solid #253045; border-radius: 8px; padding: 5px 10px;");
    }
}

void HomePage::updateReceiveDir(const QString &dir)
{
    receiveDir = dir;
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
        auto *empty = new QLabel("暂无已保存的设备。\n点击左侧「远程控制」，勾选“保存到我的设备”后，下次即可免输密码一键直连家里电脑。");
        empty->setObjectName("emptyText");
        empty->setWordWrap(true);
        recentListLayout->addWidget(empty);
        recentListLayout->addStretch(1);
        return;
    }

    for (const SavedDevice &dev : devices)
    {
        auto *row = new QFrame;
        row->setStyleSheet("QFrame { background: #111723; border: 1px solid #243046; border-radius: 10px; }");
        auto *rowLay = new QHBoxLayout(row);
        rowLay->setContentsMargins(10, 8, 8, 8);
        rowLay->setSpacing(8);

        const QString modeTag = dev.useRelay ? QStringLiteral("中继") : QStringLiteral("直连");
        const QString addr = dev.useRelay
                                 ? QString("%1:%2 / %3").arg(QString::fromStdString(dev.host)).arg(dev.port).arg(QString::fromStdString(dev.room))
                                 : QString("%1:%2").arg(QString::fromStdString(dev.host)).arg(dev.port);
        const QString labelText = QString("%1\n[%2] %3")
                                      .arg(QString::fromUtf8(dev.displayName().c_str()), modeTag, addr);

        auto *pickBtn = new QPushButton(labelText);
        pickBtn->setCursor(Qt::PointingHandCursor);
        pickBtn->setStyleSheet(
            "QPushButton { text-align: left; background: transparent; border: none; color: #f1f5f9; font-size: 12.5px; font-weight: 600; padding: 2px 4px; }"
            "QPushButton:hover { color: #60a5fa; }");
        connect(pickBtn, &QPushButton::clicked, this, [this, dev]() {
            emit directConnectDeviceRequested(dev);
        });

        auto *badge = new QLabel(dev.hasSecret() ? "无人值守" : "需密钥");
        badge->setStyleSheet(dev.hasSecret()
                                 ? "font-size: 11px; font-weight: 700; color: #34d399; background: rgba(16,185,129,0.14); border: 1px solid rgba(16,185,129,0.35); border-radius: 6px; padding: 3px 6px;"
                                 : "font-size: 11px; color: #94a3b8; background: #182032; border-radius: 6px; padding: 3px 6px;");

        auto *delBtn = new QPushButton("×");
        delBtn->setFixedSize(24, 24);
        delBtn->setCursor(Qt::PointingHandCursor);
        delBtn->setStyleSheet(
            "QPushButton { background: transparent; border: none; color: #64748b; font-size: 15px; font-weight: 700; border-radius: 6px; }"
            "QPushButton:hover { background: rgba(239,68,68,0.2); color: #fca5a5; }");
        const std::string key = dev.uniqueKey();
        connect(delBtn, &QPushButton::clicked, this, [this, key]() {
            DeviceBook::removeByKey(key);
            reloadRecent();
        });

        rowLay->addWidget(pickBtn, 1);
        rowLay->addWidget(badge);
        rowLay->addWidget(delBtn);
        recentListLayout->addWidget(row);
    }

    if (!recents.empty())
    {
        if (!devices.empty())
        {
            auto *sep = new QLabel("其他最近连接");
            sep->setObjectName("emptyText");
            sep->setStyleSheet("font-size: 12px; color: #64748b; padding-top: 6px; background: transparent;");
            recentListLayout->addWidget(sep);
        }
        for (const RecentTarget &item : recents)
        {
            const QString title = item.useRelay
                                      ? QString("[中继] %1:%2 / %3")
                                            .arg(QString::fromStdString(item.host))
                                            .arg(item.port)
                                            .arg(QString::fromStdString(item.room))
                                      : QString("[直连] %1:%2")
                                            .arg(QString::fromStdString(item.host))
                                            .arg(item.port);
            auto *btn = new QPushButton(title);
            btn->setObjectName("recentItem");
            btn->setCursor(Qt::PointingHandCursor);
            connect(btn, &QPushButton::clicked, this, [this, item]() {
                emit quickConnectRecentRequested(item);
            });
            recentListLayout->addWidget(btn);
        }
    }
    recentListLayout->addStretch(1);
}
