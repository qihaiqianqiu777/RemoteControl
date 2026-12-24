#include "connect_page.hpp"
#include "device_book.hpp"

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QUrl>
#include <QUrlQuery>
#include <QFileDialog>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QVBoxLayout>

namespace
{

QLabel *fieldLabel(const QString &text)
{
    auto *label = new QLabel(text);
    label->setObjectName("fieldLabel");
    return label;
}

QString recentBadgeText(const RecentTarget &item)
{
    if (item.useRelay)
    {
        return "中继";
    }
    return item.useTls ? "TLS" : "直连";
}

QString recentAddressText(const RecentTarget &item)
{
    const QString where = QString::fromStdString(item.host) + ":" + QString::number(item.port);
    if (item.useRelay)
    {
        return QString("%1  /  %2").arg(where, QString::fromStdString(item.room));
    }
    return where;
}

} // namespace

ConnectPage::ConnectPage(const AppConfig &seed, QWidget *parent)
    : QWidget(parent), storePath(RecentStore::defaultPath())
{
    setObjectName("connectPage");
    auto *outer = new QVBoxLayout(this);
    outer->setContentsMargins(24, 24, 24, 24);
    outer->addStretch(1);

    auto *row = new QHBoxLayout;
    row->addStretch(1);

    auto *card = new QFrame;
    card->setObjectName("connectCard");
    card->setFixedWidth(520);
    auto *form = new QVBoxLayout(card);
    form->setContentsMargins(32, 28, 32, 26);
    form->setSpacing(12);

    // 顶部品牌区
    auto *headerRow = new QHBoxLayout;
    headerRow->setSpacing(12);
    auto *logoBadge = new QLabel("RC");
    logoBadge->setObjectName("logoBadge");
    logoBadge->setAlignment(Qt::AlignCenter);
    logoBadge->setFixedSize(44, 44);

    auto *titleCol = new QVBoxLayout;
    titleCol->setSpacing(2);
    auto *title = new QLabel("RemoteControl");
    title->setObjectName("appTitle");
    auto *subtitle = new QLabel("低延迟跨平台远程桌面 · 共享密钥需与被控端一致");
    subtitle->setObjectName("appSubtitle");
    subtitle->setWordWrap(true);
    titleCol->addWidget(title);
    titleCol->addWidget(subtitle);

    auto *backBtn = new QPushButton("← 返回主页");
    backBtn->setObjectName("ghostButton");
    backBtn->setCursor(Qt::PointingHandCursor);
    connect(backBtn, &QPushButton::clicked, this, &ConnectPage::backRequested);

    auto *pasteUriBtn = new QPushButton("粘贴口令");
    pasteUriBtn->setObjectName("ghostButton");
    pasteUriBtn->setToolTip("从剪贴板粘贴 rc://connect?... 一键填入");
    pasteUriBtn->setCursor(Qt::PointingHandCursor);
    connect(pasteUriBtn, &QPushButton::clicked, this, [this]() {
        if (QClipboard *cb = QApplication::clipboard())
        {
            if (!applyPairingUri(cb->text().trimmed()))
            {
                setError("剪贴板中不是有效的 rc:// 配对口令");
            }
        }
    });

    headerRow->addWidget(logoBadge, 0, Qt::AlignTop);
    headerRow->addLayout(titleCol, 1);
    headerRow->addWidget(pasteUriBtn, 0, Qt::AlignTop);
    headerRow->addWidget(backBtn, 0, Qt::AlignTop);

    // 分段式模式切换（直连 / 经中继）
    auto *modeSwitch = new QFrame;
    modeSwitch->setObjectName("segmentedSwitch");
    auto *modeRow = new QHBoxLayout(modeSwitch);
    modeRow->setContentsMargins(4, 4, 4, 4);
    modeRow->setSpacing(4);

    directTab = new QPushButton("局域网 / 直连");
    relayTab = new QPushButton("跨网中继");
    directTab->setObjectName("segmentBtn");
    relayTab->setObjectName("segmentBtn");
    directTab->setCheckable(true);
    relayTab->setCheckable(true);
    directTab->setCursor(Qt::PointingHandCursor);
    relayTab->setCursor(Qt::PointingHandCursor);
    modeRow->addWidget(directTab, 1);
    modeRow->addWidget(relayTab, 1);

    // 直连字段
    directFields = new QWidget;
    auto *directLayout = new QVBoxLayout(directFields);
    directLayout->setContentsMargins(0, 0, 0, 0);
    directLayout->setSpacing(8);
    auto *directRow = new QHBoxLayout;
    directRow->setSpacing(10);

    auto *hostCol = new QVBoxLayout;
    hostCol->setSpacing(5);
    hostEdit = new QLineEdit(QString::fromStdString(seed.host));
    hostEdit->setPlaceholderText("例如 192.168.1.10 或主机名");
    hostCol->addWidget(fieldLabel("被控端地址"));
    hostCol->addWidget(hostEdit);

    auto *portCol = new QVBoxLayout;
    portCol->setSpacing(5);
    portSpin = new QSpinBox;
    portSpin->setRange(1, 65535);
    portSpin->setValue(seed.port == 0 ? 9999 : seed.port);
    portCol->addWidget(fieldLabel("端口"));
    portCol->addWidget(portSpin);

    directRow->addLayout(hostCol, 1);
    directRow->addLayout(portCol);
    directLayout->addLayout(directRow);

    // 中继字段
    relayFields = new QWidget;
    auto *relayLayout = new QVBoxLayout(relayFields);
    relayLayout->setContentsMargins(0, 0, 0, 0);
    relayLayout->setSpacing(8);
    auto *relayRow = new QHBoxLayout;
    relayRow->setSpacing(10);

    auto *relayHostCol = new QVBoxLayout;
    relayHostCol->setSpacing(5);
    relayHostEdit = new QLineEdit(QString::fromStdString(seed.relayHost));
    relayHostEdit->setPlaceholderText("中继服务器 IP 或域名");
    relayHostCol->addWidget(fieldLabel("中继主机"));
    relayHostCol->addWidget(relayHostEdit);

    auto *relayPortCol = new QVBoxLayout;
    relayPortCol->setSpacing(5);
    relayPortSpin = new QSpinBox;
    relayPortSpin->setRange(1, 65535);
    relayPortSpin->setValue(seed.relayPort == 0 ? 9999 : seed.relayPort);
    relayPortCol->addWidget(fieldLabel("端口"));
    relayPortCol->addWidget(relayPortSpin);

    relayRow->addLayout(relayHostCol, 1);
    relayRow->addLayout(relayPortCol);

    roomEdit = new QLineEdit(QString::fromStdString(seed.room));
    roomEdit->setPlaceholderText("输入与被控端一致的房间名");
    relayLayout->addLayout(relayRow);
    relayLayout->addWidget(fieldLabel("房间名"));
    relayLayout->addWidget(roomEdit);

    // 共享密钥行（内联显示/隐藏按钮）
    auto *secretRow = new QHBoxLayout;
    secretRow->setSpacing(8);
    secretEdit = new QLineEdit(QString::fromStdString(seed.secret));
    secretEdit->setEchoMode(QLineEdit::Password);
    secretEdit->setPlaceholderText("至少 8 个字符");
    toggleSecretBtn = new QPushButton("显示");
    toggleSecretBtn->setObjectName("ghostButton");
    toggleSecretBtn->setCheckable(true);
    toggleSecretBtn->setFixedWidth(68);
    toggleSecretBtn->setCursor(Qt::PointingHandCursor);
    secretRow->addWidget(secretEdit, 1);
    secretRow->addWidget(toggleSecretBtn);

    // TLS 安全区
    tlsFields = new QFrame;
    tlsFields->setObjectName("subPanel");
    auto *tlsLayout = new QVBoxLayout(tlsFields);
    tlsLayout->setContentsMargins(12, 10, 12, 10);
    tlsLayout->setSpacing(8);
    auto *saveRow = new QHBoxLayout;
    saveRow->setSpacing(8);
    saveDeviceCheck = new QCheckBox("保存到「我的设备」（记住远程密码，下次免同意直连）");
    saveDeviceCheck->setChecked(true);
    aliasEdit = new QLineEdit;
    aliasEdit->setPlaceholderText("设备备注（如：家里电脑）");
    aliasEdit->setMaximumWidth(190);
    connect(saveDeviceCheck, &QCheckBox::toggled, aliasEdit, &QLineEdit::setEnabled);
    saveRow->addWidget(saveDeviceCheck, 1);
    saveRow->addWidget(aliasEdit);
    form->addLayout(saveRow);

    tlsCheck = new QCheckBox("启用证书 TLS 加密（仅直连模式）");
    tlsCheck->setChecked(seed.useTls);
    auto *caRow = new QHBoxLayout;
    caRow->setSpacing(8);
    caEdit = new QLineEdit(QString::fromStdString(seed.tlsCa));
    caEdit->setPlaceholderText("选择 CA 证书路径（自签时即服务端证书）");
    browseCaBtn = new QPushButton("浏览...");
    browseCaBtn->setObjectName("ghostButton");
    browseCaBtn->setCursor(Qt::PointingHandCursor);
    caRow->addWidget(caEdit, 1);
    caRow->addWidget(browseCaBtn);
    tlsLayout->addWidget(tlsCheck);
    tlsLayout->addLayout(caRow);
#ifndef REMOTE_HAS_OPENSSL
    tlsCheck->setEnabled(false);
    tlsCheck->setChecked(false);
    caEdit->setEnabled(false);
    browseCaBtn->setEnabled(false);
    tlsCheck->setToolTip("当前构建未启用 OpenSSL，不支持 TLS");
#endif

    formError = new QLabel;
    formError->setObjectName("formError");
    formError->setWordWrap(true);
    formError->hide();

    auto *connectButton = new QPushButton("开始连接");
    connectButton->setObjectName("primaryButton");
    connectButton->setDefault(true);
    connectButton->setMinimumHeight(42);
    connectButton->setCursor(Qt::PointingHandCursor);

    auto *hint = new QLabel("提示：命令行参数与 config.ini 同样生效；最近连接仅保存地址，不保存密钥。");
    hint->setObjectName("hintLabel");
    hint->setWordWrap(true);

    // 最近连接区
    recentBox = new QWidget;
    auto *recentOuter = new QVBoxLayout(recentBox);
    recentOuter->setContentsMargins(0, 6, 0, 0);
    recentOuter->setSpacing(6);
    recentOuter->addWidget(fieldLabel("最近连接"));
    recentLayout = new QVBoxLayout;
    recentLayout->setContentsMargins(0, 0, 0, 0);
    recentLayout->setSpacing(6);
    recentOuter->addLayout(recentLayout);

    form->addLayout(headerRow);
    form->addSpacing(4);
    form->addWidget(modeSwitch);
    form->addWidget(directFields);
    form->addWidget(relayFields);
    form->addWidget(fieldLabel("共享密钥"));
    form->addLayout(secretRow);
    form->addWidget(tlsFields);
    form->addWidget(formError);
    form->addWidget(connectButton);
    form->addWidget(hint);
    form->addWidget(recentBox);

    row->addWidget(card);
    row->addStretch(1);
    outer->addLayout(row);
    outer->addStretch(1);

    connect(directTab, &QPushButton::clicked, this, [this]() { setMode(true); });
    connect(relayTab, &QPushButton::clicked, this, [this]() { setMode(false); });
    connect(connectButton, &QPushButton::clicked, this, &ConnectPage::submitRequested);
    connect(secretEdit, &QLineEdit::returnPressed, this, &ConnectPage::submitRequested);
    connect(hostEdit, &QLineEdit::returnPressed, this, &ConnectPage::submitRequested);
    connect(roomEdit, &QLineEdit::returnPressed, this, &ConnectPage::submitRequested);
    connect(toggleSecretBtn, &QPushButton::toggled, this, [this](bool checked) {
        secretEdit->setEchoMode(checked ? QLineEdit::Normal : QLineEdit::Password);
        toggleSecretBtn->setText(checked ? "隐藏" : "显示");
    });
    connect(browseCaBtn, &QPushButton::clicked, this, [this]() {
        const QString path = QFileDialog::getOpenFileName(
            this, "选择 CA 证书", {}, "证书 (*.crt *.pem *.cer);;所有文件 (*)");
        if (!path.isEmpty())
        {
            caEdit->setText(path);
            tlsCheck->setChecked(true);
        }
    });
    connect(tlsCheck, &QCheckBox::toggled, this, [this](bool checked) {
        caEdit->setEnabled(checked);
        browseCaBtn->setEnabled(checked);
    });

    caEdit->setEnabled(tlsCheck->isChecked());
    browseCaBtn->setEnabled(tlsCheck->isChecked());
    setMode(seed.relayHost.empty());
    reloadRecent();
}

void ConnectPage::setMode(bool direct)
{
    directMode = direct;
    directTab->setChecked(direct);
    relayTab->setChecked(!direct);
    directFields->setVisible(direct);
    relayFields->setVisible(!direct);
    tlsFields->setVisible(direct);
    setError({});
}

void ConnectPage::focusSecret()
{
    secretEdit->setFocus();
    secretEdit->selectAll();
}

ConnectRequest ConnectPage::readForm() const
{
    ConnectRequest request;
    request.secret = secretEdit->text().toStdString();
    request.saveDevice = (saveDeviceCheck != nullptr && saveDeviceCheck->isChecked());
    request.deviceAlias = (aliasEdit != nullptr) ? aliasEdit->text().trimmed().toStdString() : std::string{};
    if (static_cast<int>(request.secret.size()) < AppConfig::kMinSecretLength)
    {
        request.error = "共享密钥至少需要 8 个字符。";
        return request;
    }
    if (!directMode)
    {
        request.useRelay = true;
        request.relayHost = relayHostEdit->text().trimmed().toStdString();
        request.relayPort = static_cast<unsigned short>(relayPortSpin->value());
        request.room = roomEdit->text().trimmed().toStdString();
        if (request.relayHost.empty() || request.room.empty())
        {
            request.error = "中继模式需要填写中继主机和房间名。";
        }
        return request;
    }

    request.host = hostEdit->text().trimmed().toStdString();
    request.port = static_cast<unsigned short>(portSpin->value());
    request.useTls = tlsCheck->isChecked();
    request.tlsCa = caEdit->text().trimmed().toStdString();
    if (request.host.empty())
    {
        request.error = "请填写被控端主机地址。";
    }
    else if (request.useTls && request.tlsCa.empty())
    {
        request.error = "启用 TLS 时需要选择 CA 证书文件。";
    }
    return request;
}

void ConnectPage::setError(const QString &text)
{
    formError->setText(text);
    formError->setVisible(!text.trimmed().isEmpty());
}

void ConnectPage::rememberSuccessful(const ConnectRequest &used)
{
    if (used.saveDevice)
    {
        SavedDevice dev;
        dev.alias = used.deviceAlias;
        dev.useRelay = used.useRelay;
        dev.host = used.useRelay ? used.relayHost : used.host;
        dev.port = used.useRelay ? used.relayPort : used.port;
        dev.room = used.room;
        dev.secret = used.secret;
        dev.useTls = used.useTls;
        dev.tlsCa = used.tlsCa;
        DeviceBook::upsert(dev);
    }
    RecentTarget item;
    item.useRelay = used.useRelay;
    item.host = used.useRelay ? used.relayHost : used.host;
    item.port = used.useRelay ? used.relayPort : used.port;
    item.room = used.room;
    item.useTls = used.useTls;
    item.tlsCa = used.tlsCa;
    RecentStore::remember(storePath, item);
    reloadRecent();
}

void ConnectPage::applyRecent(const RecentTarget &item)
{
    if (item.useRelay)
    {
        setMode(false);
        relayHostEdit->setText(QString::fromStdString(item.host));
        relayPortSpin->setValue(item.port);
        roomEdit->setText(QString::fromStdString(item.room));
    }
    else
    {
        setMode(true);
        hostEdit->setText(QString::fromStdString(item.host));
        portSpin->setValue(item.port);
        tlsCheck->setChecked(item.useTls);
        caEdit->setText(QString::fromStdString(item.tlsCa));
    }
    focusSecret();
}

void ConnectPage::reloadRecent()
{
    while (QLayoutItem *child = recentLayout->takeAt(0))
    {
        if (child->widget() != nullptr)
        {
            child->widget()->deleteLater();
        }
        delete child;
    }
    const auto items = RecentStore::load(storePath);
    recentBox->setVisible(!items.empty());
    for (std::size_t index = 0; index < items.size(); ++index)
    {
        auto *line = new QFrame;
        line->setObjectName("recentRow");
        auto *layout = new QHBoxLayout(line);
        layout->setContentsMargins(10, 6, 8, 6);
        layout->setSpacing(8);

        auto *badge = new QLabel(recentBadgeText(items[index]));
        badge->setObjectName(items[index].useRelay ? "badgeRelay" : (items[index].useTls ? "badgeTls" : "badgeDirect"));
        badge->setAlignment(Qt::AlignCenter);
        badge->setFixedWidth(44);

        auto *pick = new QPushButton(recentAddressText(items[index]));
        pick->setObjectName("recentPickBtn");
        pick->setCursor(Qt::PointingHandCursor);

        auto *remove = new QPushButton("×");
        remove->setObjectName("recentRemoveBtn");
        remove->setToolTip("移除该历史记录");
        remove->setFixedSize(26, 26);
        remove->setCursor(Qt::PointingHandCursor);

        layout->addWidget(badge);
        layout->addWidget(pick, 1);
        layout->addWidget(remove);
        recentLayout->addWidget(line);

        const RecentTarget item = items[index];
        connect(pick, &QPushButton::clicked, this, [this, item]() { applyRecent(item); });
        connect(remove, &QPushButton::clicked, this, [this, index]() {
            RecentStore::removeAt(storePath, index);
            reloadRecent();
        });
    }
}

void ConnectPage::applyRecentTarget(const RecentTarget &item)
{
    applyRecent(item);
}

bool ConnectPage::applyPairingUri(const QString &uri)
{
    const QUrl url(uri.trimmed());
    if (!url.isValid() || url.scheme().compare("rc", Qt::CaseInsensitive) != 0)
    {
        return false;
    }
    const QUrlQuery q(url);
    const QString host = q.queryItemValue("h").trimmed();
    const int port = q.queryItemValue("p").toInt();
    const QString secret = q.queryItemValue("s");
    const QString room = q.queryItemValue("room").trimmed();
    const bool relay = (q.queryItemValue("r") == "1" || !room.isEmpty());
    if (host.isEmpty())
    {
        return false;
    }
    setMode(!relay);
    if (relay)
    {
        relayHostEdit->setText(host);
        if (port > 0 && port <= 65535) relayPortSpin->setValue(port);
        roomEdit->setText(room);
    }
    else
    {
        hostEdit->setText(host);
        if (port > 0 && port <= 65535) portSpin->setValue(port);
    }
    if (!secret.isEmpty())
    {
        secretEdit->setText(secret);
    }
    setError({});
    return true;
}
