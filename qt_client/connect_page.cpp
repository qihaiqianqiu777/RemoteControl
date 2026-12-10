#include "connect_page.hpp"

#include <QCheckBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QRadioButton>
#include <QSpinBox>
#include <QVBoxLayout>
#include <QFileDialog>
#include <QFrame>

namespace
{

QLabel *fieldLabel(const QString &text)
{
    auto *label = new QLabel(text);
    label->setObjectName("fieldLabel");
    return label;
}

QString recentTitle(const RecentTarget &item)
{
    const QString where = QString::fromStdString(item.host) + ":" + QString::number(item.port);
    if (item.useRelay)
    {
        return QString("中继 %1 / %2").arg(where, QString::fromStdString(item.room));
    }
    if (item.useTls)
    {
        return QString("直连 %1 · TLS").arg(where);
    }
    return QString("直连 %1").arg(where);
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
    card->setFixedWidth(500);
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
    directRadio->setChecked(seed.relayHost.empty());
    relayRadio->setChecked(!seed.relayHost.empty());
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
    hostEdit = new QLineEdit(QString::fromStdString(seed.host));
    hostEdit->setPlaceholderText("主机名或 IP");
    hostCol->addWidget(fieldLabel("主机"));
    hostCol->addWidget(hostEdit);
    auto *portCol = new QVBoxLayout;
    portCol->setSpacing(4);
    portSpin = new QSpinBox;
    portSpin->setRange(1, 65535);
    portSpin->setValue(seed.port == 0 ? 9999 : seed.port);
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
    relayHostEdit = new QLineEdit(QString::fromStdString(seed.relayHost));
    relayHostEdit->setPlaceholderText("中继主机");
    relayHostCol->addWidget(fieldLabel("中继主机"));
    relayHostCol->addWidget(relayHostEdit);
    auto *relayPortCol = new QVBoxLayout;
    relayPortCol->setSpacing(4);
    relayPortSpin = new QSpinBox;
    relayPortSpin->setRange(1, 65535);
    relayPortSpin->setValue(seed.relayPort == 0 ? 9999 : seed.relayPort);
    relayPortCol->addWidget(fieldLabel("端口"));
    relayPortCol->addWidget(relayPortSpin);
    relayRow->addLayout(relayHostCol, 1);
    relayRow->addLayout(relayPortCol);
    roomEdit = new QLineEdit(QString::fromStdString(seed.room));
    roomEdit->setPlaceholderText("房间名");
    relayLayout->addLayout(relayRow);
    relayLayout->addWidget(fieldLabel("房间"));
    relayLayout->addWidget(roomEdit);

    secretEdit = new QLineEdit(QString::fromStdString(seed.secret));
    secretEdit->setEchoMode(QLineEdit::Password);
    secretEdit->setPlaceholderText("至少 8 个字符");
    auto *showSecret = new QCheckBox("显示密钥");

    tlsFields = new QWidget;
    auto *tlsLayout = new QVBoxLayout(tlsFields);
    tlsLayout->setContentsMargins(0, 0, 0, 0);
    tlsLayout->setSpacing(6);
    tlsCheck = new QCheckBox("使用证书 TLS（默认关闭，不能和中继一起用）");
    tlsCheck->setChecked(seed.useTls);
    auto *caRow = new QHBoxLayout;
    caEdit = new QLineEdit(QString::fromStdString(seed.tlsCa));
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

    auto *hint = new QLabel("命令行和 config.ini 仍然有效。最近连接只记地址，不记密钥。");
    hint->setObjectName("hintLabel");
    hint->setWordWrap(true);

    recentBox = new QWidget;
    auto *recentOuter = new QVBoxLayout(recentBox);
    recentOuter->setContentsMargins(0, 4, 0, 0);
    recentOuter->setSpacing(4);
    recentOuter->addWidget(fieldLabel("最近连接"));
    recentLayout = new QVBoxLayout;
    recentLayout->setContentsMargins(0, 0, 0, 0);
    recentLayout->setSpacing(4);
    recentOuter->addLayout(recentLayout);

    form->addWidget(title);
    form->addWidget(subtitle);
    form->addSpacing(6);
    form->addLayout(modeRow);
    form->addWidget(directFields);
    form->addWidget(relayFields);
    form->addWidget(fieldLabel("共享密钥"));
    form->addWidget(secretEdit);
    form->addWidget(showSecret);
    form->addWidget(tlsFields);
    form->addWidget(formError);
    form->addWidget(connectButton);
    form->addWidget(hint);
    form->addWidget(recentBox);

    row->addWidget(card);
    row->addStretch(1);
    outer->addLayout(row);
    outer->addStretch(1);

    connect(directRadio, &QRadioButton::toggled, this, [this](bool checked) {
        if (checked)
        {
            setMode(true);
        }
    });
    connect(relayRadio, &QRadioButton::toggled, this, [this](bool checked) {
        if (checked)
        {
            setMode(false);
        }
    });
    connect(connectButton, &QPushButton::clicked, this, &ConnectPage::submitRequested);
    connect(secretEdit, &QLineEdit::returnPressed, this, &ConnectPage::submitRequested);
    connect(hostEdit, &QLineEdit::returnPressed, this, &ConnectPage::submitRequested);
    connect(roomEdit, &QLineEdit::returnPressed, this, &ConnectPage::submitRequested);
    connect(showSecret, &QCheckBox::toggled, this, [this](bool checked) {
        secretEdit->setEchoMode(checked ? QLineEdit::Normal : QLineEdit::Password);
    });
    connect(browse, &QPushButton::clicked, this, [this]() {
        const QString path = QFileDialog::getOpenFileName(
            this, "选择 CA 证书", {}, "证书 (*.crt *.pem *.cer);;所有文件 (*)");
        if (!path.isEmpty())
        {
            caEdit->setText(path);
            tlsCheck->setChecked(true);
        }
    });
    connect(tlsCheck, &QCheckBox::toggled, caEdit, &QLineEdit::setEnabled);
    caEdit->setEnabled(tlsCheck->isChecked());
    setMode(directRadio->isChecked());
    reloadRecent();
}

void ConnectPage::setMode(bool direct)
{
    directFields->setVisible(direct);
    relayFields->setVisible(!direct);
    tlsFields->setVisible(direct);
}

ConnectRequest ConnectPage::readForm() const
{
    ConnectRequest request;
    request.secret = secretEdit->text().toStdString();
    if (static_cast<int>(request.secret.size()) < AppConfig::kMinSecretLength)
    {
        request.error = "共享密钥至少 8 个字符。";
        return request;
    }
    if (relayRadio->isChecked())
    {
        request.useRelay = true;
        request.relayHost = relayHostEdit->text().trimmed().toStdString();
        request.relayPort = static_cast<unsigned short>(relayPortSpin->value());
        request.room = roomEdit->text().trimmed().toStdString();
        if (request.relayHost.empty() || request.room.empty())
        {
            request.error = "中继需要主机和房间名。";
        }
        return request;
    }

    request.host = hostEdit->text().trimmed().toStdString();
    request.port = static_cast<unsigned short>(portSpin->value());
    request.useTls = tlsCheck->isChecked();
    request.tlsCa = caEdit->text().trimmed().toStdString();
    if (request.host.empty())
    {
        request.error = "请填写主机地址。";
    }
    else if (request.useTls && request.tlsCa.empty())
    {
        request.error = "打开 TLS 时需要选择 CA 证书。";
    }
    return request;
}

void ConnectPage::setError(const QString &text)
{
    formError->setText(text);
}

void ConnectPage::rememberSuccessful(const ConnectRequest &used)
{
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
        relayRadio->setChecked(true);
        relayHostEdit->setText(QString::fromStdString(item.host));
        relayPortSpin->setValue(item.port);
        roomEdit->setText(QString::fromStdString(item.room));
    }
    else
    {
        directRadio->setChecked(true);
        hostEdit->setText(QString::fromStdString(item.host));
        portSpin->setValue(item.port);
        tlsCheck->setChecked(item.useTls);
        caEdit->setText(QString::fromStdString(item.tlsCa));
    }
    secretEdit->setFocus();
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
        auto *line = new QWidget;
        auto *layout = new QHBoxLayout(line);
        layout->setContentsMargins(0, 0, 0, 0);
        auto *pick = new QPushButton(recentTitle(items[index]));
        pick->setCursor(Qt::PointingHandCursor);
        pick->setStyleSheet("text-align: left; padding: 6px 10px;");
        auto *remove = new QPushButton("删除");
        remove->setCursor(Qt::PointingHandCursor);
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
