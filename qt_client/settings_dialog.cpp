#include "settings_dialog.hpp"

#include <QCheckBox>
#include <QCoreApplication>
#include <QDir>
#include <QFileDialog>
#include <QFormLayout>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QVBoxLayout>
#include <fstream>

SettingsDialog::SettingsDialog(const AppConfig &current, QWidget *parent)
    : QDialog(parent), resultConfig(current)
{
    setWindowTitle("偏好设置");
    resize(480, 360);
    setMinimumWidth(440);
    buildUi();
}

void SettingsDialog::buildUi()
{
    setStyleSheet(
        "QDialog { background: #0f141e; color: #f1f5f9; }"
        "QFrame#card { background: #181f2c; border: 1px solid #2d384d; border-radius: 14px; }"
        "QLabel { color: #cbd5e1; font-size: 13px; background: transparent; }"
        "QLabel#title { font-size: 16px; font-weight: 700; color: #f8fafc; }"
        "QLineEdit, QSpinBox { background: #101622; color: #f8fafc; border: 1px solid #2d384d; border-radius: 8px; padding: 6px 10px; font-size: 13px; }"
        "QCheckBox { color: #e2e8f0; font-size: 13px; spacing: 8px; background: transparent; }"
        "QPushButton { background: #232d40; color: #e2e8f0; border: 1px solid #33415c; border-radius: 8px; padding: 8px 16px; font-size: 13px; font-weight: 600; }"
        "QPushButton:hover { background: #2c384f; }"
        "QPushButton#primaryBtn { background: #3b82f6; color: #ffffff; border: none; }"
        "QPushButton#primaryBtn:hover { background: #2563eb; }");

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(18, 18, 18, 18);
    root->setSpacing(14);

    auto *title = new QLabel("通用与传输设置");
    title->setObjectName("title");
    root->addWidget(title);

    auto *card = new QFrame;
    card->setObjectName("card");
    auto *form = new QFormLayout(card);
    form->setContentsMargins(18, 18, 18, 18);
    form->setSpacing(12);

    portSpin = new QSpinBox;
    portSpin->setRange(1024, 65535);
    portSpin->setValue(resultConfig.port > 0 ? resultConfig.port : 9999);
    form->addRow("默认连接/监听端口", portSpin);

    fpsSpin = new QSpinBox;
    fpsSpin->setRange(5, 60);
    fpsSpin->setValue(resultConfig.fps > 0 ? resultConfig.fps : 30);
    form->addRow("目标帧率 (FPS)", fpsSpin);

    bitrateSpin = new QSpinBox;
    bitrateSpin->setRange(500, 30000);
    bitrateSpin->setSingleStep(500);
    bitrateSpin->setSuffix(" kbps");
    bitrateSpin->setValue(resultConfig.bitrate > 0 ? resultConfig.bitrate / 1000 : 4000);
    form->addRow("初始码率", bitrateSpin);

    auto *dirRow = new QHBoxLayout;
    dirRow->setSpacing(8);
    receiveDirEdit = new QLineEdit(
        QString::fromStdString(resultConfig.receiveDir.empty() ? "RemoteControl_Received" : resultConfig.receiveDir));
    auto *browseBtn = new QPushButton("选择目录");
    browseBtn->setCursor(Qt::PointingHandCursor);
    connect(browseBtn, &QPushButton::clicked, this, &SettingsDialog::onBrowseReceiveDir);
    dirRow->addWidget(receiveDirEdit, 1);
    dirRow->addWidget(browseBtn);
    form->addRow("文件接收目录", dirRow);

    hwEncodeCheck = new QCheckBox("优先启用硬件编码（NVENC / QSV / AMF）");
    hwEncodeCheck->setChecked(resultConfig.hwEncode);
    form->addRow("", hwEncodeCheck);

    tlsCheck = new QCheckBox("默认启用 TLS 加密传输");
    tlsCheck->setChecked(resultConfig.useTls);
    form->addRow("", tlsCheck);

    root->addWidget(card);
    root->addStretch(1);

    auto *btnRow = new QHBoxLayout;
    btnRow->addStretch(1);
    auto *cancelBtn = new QPushButton("取消");
    cancelBtn->setCursor(Qt::PointingHandCursor);
    connect(cancelBtn, &QPushButton::clicked, this, &QDialog::reject);

    auto *saveBtn = new QPushButton("保存配置");
    saveBtn->setObjectName("primaryBtn");
    saveBtn->setCursor(Qt::PointingHandCursor);
    connect(saveBtn, &QPushButton::clicked, this, &SettingsDialog::onSaveClicked);

    btnRow->addWidget(cancelBtn);
    btnRow->addWidget(saveBtn);
    root->addLayout(btnRow);
}

void SettingsDialog::onBrowseReceiveDir()
{
    const QString chosen = QFileDialog::getExistingDirectory(this, "选择文件接收目录", receiveDirEdit->text());
    if (!chosen.isEmpty())
    {
        receiveDirEdit->setText(chosen);
    }
}

void SettingsDialog::onSaveClicked()
{
    resultConfig.port = static_cast<unsigned short>(portSpin->value());
    resultConfig.fps = fpsSpin->value();
    resultConfig.bitrate = bitrateSpin->value() * 1000;
    const QString dir = receiveDirEdit->text().trimmed();
    resultConfig.receiveDir = dir.isEmpty() ? "RemoteControl_Received" : dir.toStdString();
    resultConfig.hwEncode = hwEncodeCheck->isChecked();
    resultConfig.useTls = tlsCheck->isChecked();

    // 同步持久化到程序同目录的 config.ini（不覆盖用户手动填写的密钥）
    const QString iniPath = QDir(QCoreApplication::applicationDirPath()).filePath("config.ini");
    std::ofstream ofs(iniPath.toStdString(), std::ios::trunc);
    if (ofs)
    {
        ofs << "# RemoteControl 配置文件（由客户端设置自动生成）\n";
        if (!resultConfig.host.empty()) ofs << "host = " << resultConfig.host << "\n";
        ofs << "port = " << resultConfig.port << "\n";
        if (!resultConfig.relayHost.empty()) ofs << "relay = " << resultConfig.relayHost << "\n";
        if (resultConfig.relayPort > 0) ofs << "relay_port = " << resultConfig.relayPort << "\n";
        if (!resultConfig.room.empty()) ofs << "room = " << resultConfig.room << "\n";
        if (!resultConfig.secret.empty()) ofs << "secret = " << resultConfig.secret << "\n";
        ofs << "fps = " << resultConfig.fps << "\n";
        ofs << "bitrate = " << resultConfig.bitrate << "\n";
        ofs << "hw_encode = " << (resultConfig.hwEncode ? "true" : "false") << "\n";
        ofs << "tls = " << (resultConfig.useTls ? "true" : "false") << "\n";
        if (!resultConfig.tlsCa.empty()) ofs << "tls_ca = " << resultConfig.tlsCa << "\n";
        ofs << "receive_dir = " << resultConfig.receiveDir << "\n";
    }

    accept();
}
