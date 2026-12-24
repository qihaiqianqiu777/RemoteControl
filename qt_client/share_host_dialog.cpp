#include "share_host_dialog.hpp"

#include "mobile_drop_server.hpp"

#include <QApplication>
#include <QClipboard>
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QProcess>
#include <QPushButton>
#include <QSpinBox>
#include <QStyle>
#include <QVBoxLayout>
#include <random>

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
} // namespace

ShareHostDialog::ShareHostDialog(const AppConfig &config, QWidget *parent)
    : QDialog(parent), seedConfig(config)
{
    setWindowTitle("共享本机（被控端）");
    resize(520, 440);
    setMinimumSize(460, 400);

    serverProc = new QProcess(this);
    serverProc->setProcessChannelMode(QProcess::MergedChannels);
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
        "QLabel#title { font-size: 16px; font-weight: 700; color: #f8fafc; background: transparent; }"
        "QLabel#muted { font-size: 12px; color: #94a3b8; background: transparent; }"
        "QLabel#ipBig { font-size: 18px; font-weight: 700; color: #38bdf8; background: transparent; }"
        "QLineEdit, QSpinBox { background: #101622; color: #f8fafc; border: 1px solid #2d384d; border-radius: 8px; padding: 7px 10px; font-size: 13px; }"
        "QPlainTextEdit { background: #0b1018; color: #cbd5e1; border: 1px solid #243046; border-radius: 10px; font-family: Consolas, monospace; font-size: 12px; }"
        "QPushButton { background: #232d40; color: #e2e8f0; border: 1px solid #33415c; border-radius: 8px; padding: 8px 14px; font-size: 13px; font-weight: 600; }"
        "QPushButton:hover { background: #2c384f; }"
        "QPushButton#startBtn { background: #10b981; color: #ffffff; border: none; }"
        "QPushButton#startBtn:hover { background: #059669; }"
        "QPushButton#stopBtn { background: #ef4444; color: #ffffff; border: none; }"
        "QPushButton#stopBtn:hover { background: #dc2626; }");

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(18, 18, 18, 18);
    root->setSpacing(14);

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

    const auto ips = MobileDropServer::enumerateLanIPv4s();
    const QString primaryIp = ips.empty() ? QStringLiteral("127.0.0.1") : QString::fromStdString(ips.front());
    ipValueLabel = new QLabel("本机局域网 IP：" + primaryIp);
    ipValueLabel->setObjectName("ipBig");
    ipValueLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    cardLayout->addWidget(ipValueLabel);

    auto *formRow = new QHBoxLayout;
    formRow->setSpacing(10);

    auto *portLabel = new QLabel("端口");
    portLabel->setObjectName("muted");
    portSpin = new QSpinBox;
    portSpin->setRange(1024, 65535);
    portSpin->setValue(seedConfig.port > 0 ? seedConfig.port : 9999);
    portSpin->setFixedWidth(96);

    auto *secLabel = new QLabel("共享密钥");
    secLabel->setObjectName("muted");
    secretEdit = new QLineEdit;
    secretEdit->setText(seedConfig.secret.empty() ? generateFriendlySecret()
                                                  : QString::fromStdString(seedConfig.secret));

    auto *randBtn = new QPushButton("随机");
    randBtn->setCursor(Qt::PointingHandCursor);
    connect(randBtn, &QPushButton::clicked, this, &ShareHostDialog::onRandomSecretClicked);

    formRow->addWidget(portLabel);
    formRow->addWidget(portSpin);
    formRow->addWidget(secLabel);
    formRow->addWidget(secretEdit, 1);
    formRow->addWidget(randBtn);
    cardLayout->addLayout(formRow);

    auto *actionRow = new QHBoxLayout;
    actionRow->setSpacing(10);
    toggleBtn = new QPushButton("启动本机被控服务");
    toggleBtn->setObjectName("startBtn");
    toggleBtn->setCursor(Qt::PointingHandCursor);
    connect(toggleBtn, &QPushButton::clicked, this, &ShareHostDialog::onToggleServerClicked);

    copyBtn = new QPushButton("复制连接信息");
    copyBtn->setCursor(Qt::PointingHandCursor);
    connect(copyBtn, &QPushButton::clicked, this, &ShareHostDialog::onCopyInfoClicked);

    actionRow->addWidget(toggleBtn, 1);
    actionRow->addWidget(copyBtn);
    cardLayout->addLayout(actionRow);

    root->addWidget(card);

    auto *logLabel = new QLabel("被控服务输出日志");
    logLabel->setObjectName("muted");
    root->addWidget(logLabel);

    logView = new QPlainTextEdit;
    logView->setReadOnly(true);
    logView->setPlaceholderText("点击「启动本机被控服务」后，此处将显示 RemoteServer 实时日志（关闭本窗口会自动停止此处拉起的服务；如需后台托盘常驻，可直接运行 RemoteServer）。");
    root->addWidget(logView, 1);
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

    const QString summary = active
                                ? QString("被控端运行中 (:%1)").arg(portSpin->value())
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
        logView->appendPlainText("[提示] 请先填写共享密钥。");
        return;
    }

    const QString exe = findServerExecutable();
    QStringList args;
    args << "--port" << QString::number(portSpin->value())
         << "--secret" << secret;
    if (!seedConfig.receiveDir.empty())
    {
        args << "--receive-dir" << QString::fromStdString(seedConfig.receiveDir);
    }
    if (!seedConfig.hwEncode)
    {
        args << "--no-hw-encode";
    }

    logView->clear();
    logView->appendPlainText(QString("[启动] %1 --port %2").arg(exe).arg(portSpin->value()));
    serverProc->start(exe, args);
    if (!serverProc->waitForStarted(2000))
    {
        logView->appendPlainText("[失败] 无法启动 " + exe + "，请确认 RemoteServer 与客户端在同一目录。");
    }
    updateUiState();
}

void ShareHostDialog::onCopyInfoClicked()
{
    const auto ips = MobileDropServer::enumerateLanIPv4s();
    const QString ip = ips.empty() ? QStringLiteral("127.0.0.1") : QString::fromStdString(ips.front());
    const QString info = QString("地址: %1:%2\n共享密钥: %3")
                             .arg(ip)
                             .arg(portSpin->value())
                             .arg(secretEdit->text().trimmed());
    if (QClipboard *cb = QApplication::clipboard())
    {
        cb->setText(info);
    }
    copyBtn->setText("已复制");
}

void ShareHostDialog::onRandomSecretClicked()
{
    if (!isServerRunning())
    {
        secretEdit->setText(generateFriendlySecret());
    }
}
