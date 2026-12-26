#include "share_host_dialog.hpp"

#include "mobile_drop_server.hpp"
#include "qrcode_lite.hpp"

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QFrame>
#include <QHBoxLayout>
#include <QImage>
#include <QLabel>
#include <QLineEdit>
#include <QPixmap>
#include <QPlainTextEdit>
#include <QProcess>
#include <QPushButton>
#include <QSpinBox>
#include <QStyle>
#include <QUrl>
#include <QUrlQuery>
#include <QVBoxLayout>
#include <algorithm>
#include <fstream>
#include <random>
#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace
{
QString generateFriendlySecret()
{
    static constexpr char kAlphabet[] = "ABCDEFGHJKLMNPQRSTUVWXYZ23456789";
    std::random_device rd;
    std::mt19937 gen(rd());
    std::uniform_int_distribution<int> dist(0, static_cast<int>(sizeof(kAlphabet) - 2));
    QString out;
    for (int i = 0; i < 8; ++i)
    {
        out.append(kAlphabet[dist(gen)]);
    }
    return out;
}

QPixmap renderPairingQr(const std::string &text, int targetPixels)
{
    const QrCodeLite qr = QrCodeLite::encodeText(text);
    if (qr.size <= 0)
    {
        return {};
    }
    const int quiet = 2;
    const int total = qr.size + quiet * 2;
    QImage img(total, total, QImage::Format_RGB32);
    img.fill(Qt::white);
    for (int y = 0; y < qr.size; ++y)
    {
        for (int x = 0; x < qr.size; ++x)
        {
            if (qr.get(x, y))
            {
                img.setPixel(x + quiet, y + quiet, qRgb(15, 20, 30));
            }
        }
    }
    const int scale = std::max(1, targetPixels / total);
    return QPixmap::fromImage(img.scaled(total * scale, total * scale, Qt::KeepAspectRatio, Qt::FastTransformation));
}
} // namespace

ShareHostDialog::ShareHostDialog(const AppConfig &config, QWidget *parent)
    : QDialog(parent), seedConfig(config)
{
    setWindowTitle("共享本机（局域网 / 外网中继 · 扫码秒连）");
    resize(760, 540);
    setMinimumSize(690, 490);

    serverProc = new QProcess(this);
    serverProc->setProcessChannelMode(QProcess::MergedChannels);
#if defined(_WIN32)
    serverProc->setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments *args) {
        args->flags |= CREATE_NO_WINDOW;
    });
#endif
    connect(serverProc, &QProcess::readyReadStandardOutput, this, [this]() {
        const QString chunk = QString::fromUtf8(serverProc->readAllStandardOutput());
        if (!chunk.isEmpty())
        {
            logView->appendPlainText(chunk.trimmed());
        }
    });
    connect(serverProc, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished), this,
            [this](int code, QProcess::ExitStatus) {
                logView->appendPlainText(QString("[已退出] 返回码 %1").arg(code));
                updateUiState();
            });

    buildUi();
    updateUiState();
    refreshPairingQr();
}

ShareHostDialog::~ShareHostDialog()
{
    if (serverProc != nullptr && serverProc->state() != QProcess::NotRunning)
    {
        serverProc->terminate();
        if (!serverProc->waitForFinished(1500))
        {
            serverProc->kill();
        }
    }
}

bool ShareHostDialog::isServerRunning() const
{
    return serverProc != nullptr && serverProc->state() != QProcess::NotRunning;
}

void ShareHostDialog::buildUi()
{
    setStyleSheet(
        "QDialog { background: #0f141e; color: #f1f5f9; }"
        "QFrame#card { background: #181f2c; border: 1px solid #2d384d; border-radius: 14px; }"
        "QFrame#qrCard { background: #ffffff; border-radius: 14px; }"
        "QLabel#title { font-size: 16px; font-weight: 700; color: #f8fafc; background: transparent; }"
        "QLabel#muted { font-size: 12px; color: #94a3b8; background: transparent; }"
        "QCheckBox { color: #e2e8f0; font-size: 13px; font-weight: 600; spacing: 8px; background: transparent; }"
        "QLineEdit, QSpinBox, QComboBox { background: #101622; color: #f8fafc; border: 1px solid #2d384d; border-radius: 8px; padding: 6px 10px; font-size: 13px; }"
        "QPlainTextEdit { background: #0b1018; color: #cbd5e1; border: 1px solid #243046; border-radius: 10px; font-family: Consolas, monospace; font-size: 12px; }"
        "QPushButton { background: #232d40; color: #e2e8f0; border: 1px solid #33415c; border-radius: 8px; padding: 7px 12px; font-size: 13px; font-weight: 600; }"
        "QPushButton:hover { background: #2c384f; }"
        "QPushButton#startBtn { background: #10b981; color: #ffffff; border: none; }"
        "QPushButton#startBtn:hover { background: #059669; }"
        "QPushButton#stopBtn { background: #ef4444; color: #ffffff; border: none; }"
        "QPushButton#stopBtn:hover { background: #dc2626; }"
        "QPushButton#uriBtn { background: #2563eb; color: #ffffff; border: none; }"
        "QPushButton#uriBtn:hover { background: #1d4ed8; }");

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(18, 18, 18, 18);
    root->setSpacing(14);

    auto *topRow = new QHBoxLayout;
    topRow->setSpacing(14);

    // 左侧控制卡片
    auto *card = new QFrame;
    card->setObjectName("card");
    auto *cardLayout = new QVBoxLayout(card);
    cardLayout->setContentsMargins(16, 16, 16, 16);
    cardLayout->setSpacing(10);

    auto *headRow = new QHBoxLayout;
    auto *title = new QLabel("共享本机桌面");
    title->setObjectName("title");
    stateBadge = new QLabel("未启动");
    headRow->addWidget(title);
    headRow->addStretch(1);
    headRow->addWidget(stateBadge);
    cardLayout->addLayout(headRow);

    auto *ipRow = new QHBoxLayout;
    ipRow->setSpacing(8);
    auto *ipLbl = new QLabel("本机 IP");
    ipLbl->setObjectName("muted");
    ipCombo = new QComboBox;
    for (const std::string &ip : MobileDropServer::enumerateLanIPv4s())
    {
        ipCombo->addItem(QString::fromStdString(ip));
    }
    connect(ipCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) {
        refreshPairingQr();
    });
    ipRow->addWidget(ipLbl);
    ipRow->addWidget(ipCombo, 1);
    cardLayout->addLayout(ipRow);

    auto *formRow = new QHBoxLayout;
    formRow->setSpacing(8);

    auto *portLabel = new QLabel("端口");
    portLabel->setObjectName("muted");
    portSpin = new QSpinBox;
    portSpin->setRange(1024, 65535);
    portSpin->setValue(seedConfig.port > 0 ? seedConfig.port : 9999);
    portSpin->setFixedWidth(88);
    connect(portSpin, QOverload<int>::of(&QSpinBox::valueChanged), this, [this](int) {
        refreshPairingQr();
    });

    auto *secLabel = new QLabel("安全密码");
    secLabel->setObjectName("muted");
    secretEdit = new QLineEdit;
    secretEdit->setText(seedConfig.secret.empty() ? generateFriendlySecret()
                                                  : QString::fromStdString(seedConfig.secret));
    connect(secretEdit, &QLineEdit::textChanged, this, [this](const QString &) {
        refreshPairingQr();
    });

    auto *randBtn = new QPushButton("临时随机");
    randBtn->setCursor(Qt::PointingHandCursor);
    connect(randBtn, &QPushButton::clicked, this, &ShareHostDialog::onRandomSecretClicked);

    saveSecBtn = new QPushButton("存为固定密码");
    saveSecBtn->setToolTip("将当前安全密码与外网中继配置保存到 config.ini，配合开机自启实现无人值守外网连接");
    saveSecBtn->setCursor(Qt::PointingHandCursor);
    connect(saveSecBtn, &QPushButton::clicked, this, &ShareHostDialog::onSavePermanentClicked);

    formRow->addWidget(portLabel);
    formRow->addWidget(portSpin);
    formRow->addWidget(secLabel);
    formRow->addWidget(secretEdit, 1);
    formRow->addWidget(randBtn);
    formRow->addWidget(saveSecBtn);
    cardLayout->addLayout(formRow);

    // 外网中继一键开关与配置区
    relayCheck = new QCheckBox("启用外网中继（手机 5G / 在外面也能直接连回家）");
    relayCheck->setChecked(!seedConfig.relayHost.empty());
    cardLayout->addWidget(relayCheck);

    relayBox = new QWidget;
    auto *relayRow = new QHBoxLayout(relayBox);
    relayRow->setContentsMargins(0, 0, 0, 0);
    relayRow->setSpacing(8);

    relayHostEdit = new QLineEdit(QString::fromStdString(seedConfig.relayHost));
    relayHostEdit->setPlaceholderText("中继服务器 IP/域名");
    relayPortSpin = new QSpinBox;
    relayPortSpin->setRange(1, 65535);
    relayPortSpin->setValue(seedConfig.relayPort > 0 ? seedConfig.relayPort : 9999);
    relayPortSpin->setFixedWidth(84);
    roomEdit = new QLineEdit(QString::fromStdString(seedConfig.room.empty() ? "home-pc" : seedConfig.room));
    roomEdit->setPlaceholderText("固定房间名（如 home-pc）");
    roomEdit->setFixedWidth(135);

    relayRow->addWidget(relayHostEdit, 1);
    relayRow->addWidget(relayPortSpin);
    relayRow->addWidget(roomEdit);
    cardLayout->addWidget(relayBox);

    auto syncRelayUi = [this]() {
        relayBox->setVisible(relayCheck->isChecked());
        refreshPairingQr();
    };
    connect(relayCheck, &QCheckBox::toggled, this, [syncRelayUi](bool) { syncRelayUi(); });
    connect(relayHostEdit, &QLineEdit::textChanged, this, [this](const QString &) { refreshPairingQr(); });
    connect(relayPortSpin, QOverload<int>::of(&QSpinBox::valueChanged), this, [this](int) { refreshPairingQr(); });
    connect(roomEdit, &QLineEdit::textChanged, this, [this](const QString &) { refreshPairingQr(); });
    relayBox->setVisible(relayCheck->isChecked());

    toggleBtn = new QPushButton("启动本机被控服务");
    toggleBtn->setObjectName("startBtn");
    toggleBtn->setCursor(Qt::PointingHandCursor);
    connect(toggleBtn, &QPushButton::clicked, this, &ShareHostDialog::onToggleServerClicked);
    cardLayout->addWidget(toggleBtn);

    auto *copyRow = new QHBoxLayout;
    copyRow->setSpacing(8);
    copyUriBtn = new QPushButton("复制一键配对口令 (rc://)");
    copyUriBtn->setObjectName("uriBtn");
    copyUriBtn->setCursor(Qt::PointingHandCursor);
    connect(copyUriBtn, &QPushButton::clicked, this, &ShareHostDialog::onCopyUriClicked);

    copyBtn = new QPushButton("复制文本信息");
    copyBtn->setCursor(Qt::PointingHandCursor);
    connect(copyBtn, &QPushButton::clicked, this, &ShareHostDialog::onCopyInfoClicked);

    copyRow->addWidget(copyUriBtn, 1);
    copyRow->addWidget(copyBtn);
    cardLayout->addLayout(copyRow);

    // 右侧配对二维码卡片
    auto *qrWrap = new QFrame;
    qrWrap->setObjectName("card");
    qrWrap->setFixedWidth(228);
    auto *qrWrapLay = new QVBoxLayout(qrWrap);
    qrWrapLay->setContentsMargins(14, 14, 14, 14);
    qrWrapLay->setSpacing(8);

    auto *qrTitle = new QLabel("手机 App 扫码直连");
    qrTitle->setObjectName("title");
    qrTitle->setAlignment(Qt::AlignCenter);
    qrWrapLay->addWidget(qrTitle);

    auto *qrCard = new QFrame;
    qrCard->setObjectName("qrCard");
    qrCard->setFixedSize(188, 188);
    auto *qrCardLay = new QVBoxLayout(qrCard);
    qrCardLay->setContentsMargins(10, 10, 10, 10);
    qrLabel = new QLabel;
    qrLabel->setAlignment(Qt::AlignCenter);
    qrCardLay->addWidget(qrLabel);

    auto *qrCenter = new QHBoxLayout;
    qrCenter->addStretch(1);
    qrCenter->addWidget(qrCard);
    qrCenter->addStretch(1);
    qrWrapLay->addLayout(qrCenter);

    qrHintLabel = new QLabel;
    qrHintLabel->setObjectName("muted");
    qrHintLabel->setAlignment(Qt::AlignCenter);
    qrHintLabel->setWordWrap(true);
    qrWrapLay->addWidget(qrHintLabel);
    qrWrapLay->addStretch(1);

    topRow->addWidget(card, 1);
    topRow->addWidget(qrWrap);
    root->addLayout(topRow);

    auto *logLabel = new QLabel("被控服务输出日志");
    logLabel->setObjectName("muted");
    root->addWidget(logLabel);

    logView = new QPlainTextEdit;
    logView->setReadOnly(true);
    logView->setPlaceholderText("提示：如果使用 Tailscale / ZeroTier 异地组网，只需在上方「本机 IP」下拉框选择 100.x.x.x 虚拟内网 IP 即可免中继直连；若使用自建中继服务器，勾选「启用外网中继」即可生成外网扫码二维码。");
    root->addWidget(logView, 1);
}

QString ShareHostDialog::currentPairingUri() const
{
    QUrl url;
    url.setScheme("rc");
    url.setHost("connect");
    QUrlQuery q;
    const bool useRelay = (relayCheck != nullptr && relayCheck->isChecked() &&
                           !relayHostEdit->text().trimmed().isEmpty() &&
                           !roomEdit->text().trimmed().isEmpty());
    if (useRelay)
    {
        q.addQueryItem("r", "1");
        q.addQueryItem("h", relayHostEdit->text().trimmed());
        q.addQueryItem("p", QString::number(relayPortSpin->value()));
        q.addQueryItem("room", roomEdit->text().trimmed());
    }
    else
    {
        const QString ip = ipCombo != nullptr ? ipCombo->currentText().trimmed() : QStringLiteral("127.0.0.1");
        q.addQueryItem("h", ip);
        q.addQueryItem("p", QString::number(portSpin->value()));
    }
    q.addQueryItem("s", secretEdit->text().trimmed());
    url.setQuery(q);
    return url.toString(QUrl::FullyEncoded);
}

void ShareHostDialog::refreshPairingQr()
{
    if (qrLabel == nullptr)
    {
        return;
    }
    const QString uri = currentPairingUri();
    qrLabel->setPixmap(renderPairingQr(uri.toStdString(), 164));
    qrLabel->setToolTip(uri);
    if (qrHintLabel != nullptr)
    {
        const bool isRelay = (relayCheck != nullptr && relayCheck->isChecked() &&
                              !relayHostEdit->text().trimmed().isEmpty() &&
                              !roomEdit->text().trimmed().isEmpty());
        qrHintLabel->setText(isRelay
                                 ? "当前为【外网中继二维码】\n手机用 5G 扫码即可跨网直连回家"
                                 : "当前为【直连二维码】\n局域网或 Tailscale 组网扫码秒连");
    }
}

QString ShareHostDialog::findServerExecutable() const
{
    const QDir appDir(QCoreApplication::applicationDirPath());
#if defined(_WIN32)
    const QString exeName = QStringLiteral("RemoteServer.exe");
#else
    const QString exeName = QStringLiteral("RemoteServer");
#endif
    const QString candidate = appDir.filePath(exeName);
    if (QFileInfo::exists(candidate))
    {
        return candidate;
    }
    return exeName;
}

void ShareHostDialog::updateUiState()
{
    const bool active = isServerRunning();
    portSpin->setEnabled(!active);
    secretEdit->setEnabled(!active);
    relayCheck->setEnabled(!active);
    relayHostEdit->setEnabled(!active);
    relayPortSpin->setEnabled(!active);
    roomEdit->setEnabled(!active);

    if (active)
    {
        stateBadge->setText("● 运行中");
        stateBadge->setStyleSheet("color: #34d399; font-weight: 700; font-size: 13px; background: transparent;");
        toggleBtn->setText("停止被控服务");
        toggleBtn->setObjectName("stopBtn");
    }
    else
    {
        stateBadge->setText("● 未启动");
        stateBadge->setStyleSheet("color: #94a3b8; font-weight: 600; font-size: 13px; background: transparent;");
        toggleBtn->setText("启动本机被控服务");
        toggleBtn->setObjectName("startBtn");
    }
    toggleBtn->style()->unpolish(toggleBtn);
    toggleBtn->style()->polish(toggleBtn);

    const bool useRelay = relayCheck->isChecked() && !relayHostEdit->text().trimmed().isEmpty();
    const QString summary = active
                                ? (useRelay
                                       ? QString("外网中继运行中 (%1)").arg(roomEdit->text().trimmed())
                                       : QString("被控端运行中 (:%1)").arg(portSpin->value()))
                                : QStringLiteral("被控端未启动");
    emit serverStateChanged(active, summary);
}

void ShareHostDialog::onToggleServerClicked()
{
    if (isServerRunning())
    {
        serverProc->terminate();
        if (!serverProc->waitForFinished(1500))
        {
            serverProc->kill();
        }
        updateUiState();
        return;
    }

    const QString secret = secretEdit->text().trimmed();
    if (secret.isEmpty())
    {
        logView->appendPlainText("[提示] 请先填写安全密码。");
        return;
    }

    const QString exe = findServerExecutable();
    QStringList args;
    args << "--port" << QString::number(portSpin->value())
         << "--secret" << secret;

    if (relayCheck->isChecked())
    {
        const QString rHost = relayHostEdit->text().trimmed();
        const QString rRoom = roomEdit->text().trimmed();
        if (rHost.isEmpty() || rRoom.isEmpty())
        {
            logView->appendPlainText("[提示] 已勾选外网中继，请填写中继服务器地址和房间名。");
            return;
        }
        args << "--relay" << rHost
             << "--relay-port" << QString::number(relayPortSpin->value())
             << "--room" << rRoom;
    }

    if (!seedConfig.receiveDir.empty())
    {
        args << "--receive-dir" << QString::fromStdString(seedConfig.receiveDir);
    }
    if (!seedConfig.hwEncode)
    {
        args << "--no-hw-encode";
    }

    logView->clear();
    logView->appendPlainText(QString("[启动] %1").arg(exe));
    serverProc->start(exe, args);
    if (!serverProc->waitForStarted(2000))
    {
        logView->appendPlainText("[失败] 无法启动 " + exe + "，请确认 RemoteServer 与客户端在同一目录。");
    }
    updateUiState();
}

void ShareHostDialog::onSavePermanentClicked()
{
    const QString sec = secretEdit->text().trimmed();
    if (sec.size() < 6)
    {
        logView->appendPlainText("[提示] 固定安全密码建议至少 6 个字符。");
        return;
    }
    const QString iniPath = QDir(QCoreApplication::applicationDirPath()).filePath("config.ini");
    std::ofstream ofs(iniPath.toStdString(), std::ios::trunc);
    if (ofs)
    {
        ofs << "# RemoteControl 固定无人值守安全密码与外网中继配置\n";
        ofs << "port = " << portSpin->value() << "\n";
        ofs << "secret = " << sec.toStdString() << "\n";
        if (relayCheck->isChecked() && !relayHostEdit->text().trimmed().isEmpty())
        {
            ofs << "relay = " << relayHostEdit->text().trimmed().toStdString() << "\n";
            ofs << "relay_port = " << relayPortSpin->value() << "\n";
            ofs << "room = " << roomEdit->text().trimmed().toStdString() << "\n";
        }
        ofs << "hw_encode = " << (seedConfig.hwEncode ? "true" : "false") << "\n";
        ofs << "receive_dir = " << (seedConfig.receiveDir.empty() ? "RemoteControl_Received" : seedConfig.receiveDir) << "\n";
        saveSecBtn->setText("已保存固定密码");
        logView->appendPlainText("[已保存] 固定安全密码与网络配置已写入 " + iniPath + "，配合托盘开机自启即可随时外网免同意连接。");
    }
}

void ShareHostDialog::onCopyInfoClicked()
{
    const bool useRelay = relayCheck->isChecked() && !relayHostEdit->text().trimmed().isEmpty();
    const QString target = useRelay
                               ? QString("中继: %1:%2 / 房间: %3")
                                     .arg(relayHostEdit->text().trimmed())
                                     .arg(relayPortSpin->value())
                                     .arg(roomEdit->text().trimmed())
                               : QString("地址: %1:%2")
                                     .arg(ipCombo != nullptr ? ipCombo->currentText().trimmed() : QStringLiteral("127.0.0.1"))
                                     .arg(portSpin->value());
    const QString info = QString("%1\n安全密码: %2\n一键口令: %3")
                             .arg(target, secretEdit->text().trimmed(), currentPairingUri());
    if (QClipboard *cb = QApplication::clipboard())
    {
        cb->setText(info);
    }
    copyBtn->setText("已复制");
}

void ShareHostDialog::onCopyUriClicked()
{
    if (QClipboard *cb = QApplication::clipboard())
    {
        cb->setText(currentPairingUri());
    }
    copyUriBtn->setText("已复制一键口令");
}

void ShareHostDialog::onRandomSecretClicked()
{
    if (!isServerRunning())
    {
        secretEdit->setText(generateFriendlySecret());
    }
}
