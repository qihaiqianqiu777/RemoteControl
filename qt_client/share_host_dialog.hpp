#pragma once

#include "config.hpp"

#include <QDialog>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QProcess;
class QPushButton;
class QSpinBox;
class QWidget;

// 「共享本机」弹窗（类似腾讯会议“快速会议” + ToDesk 无人值守）：
// 支持局域网直连 & 外网中继双模式，实时生成手机 App 扫码直连二维码（rc://connect?...），
// 支持保存固定安全密码与中继参数到 config.ini，并一键拉起/停止 RemoteServer。
class ShareHostDialog : public QDialog
{
    Q_OBJECT

public:
    explicit ShareHostDialog(const AppConfig &config, QWidget *parent = nullptr);
    ~ShareHostDialog() override;

    bool isServerRunning() const;

signals:
    void serverStateChanged(bool running, const QString &summary);

private:
    void buildUi();
    void updateUiState();
    void refreshPairingQr();
    QString currentPairingUri() const;
    void onToggleServerClicked();
    void onCopyInfoClicked();
    void onCopyUriClicked();
    void onRandomSecretClicked();
    void onSavePermanentClicked();
    QString findServerExecutable() const;

    AppConfig seedConfig;
    QProcess *serverProc = nullptr;

    QComboBox *ipCombo = nullptr;
    QLabel *stateBadge = nullptr;
    QLabel *qrLabel = nullptr;
    QLabel *qrHintLabel = nullptr;
    QSpinBox *portSpin = nullptr;
    QLineEdit *secretEdit = nullptr;
    QCheckBox *relayCheck = nullptr;
    QWidget *relayBox = nullptr;
    QLineEdit *relayHostEdit = nullptr;
    QSpinBox *relayPortSpin = nullptr;
    QLineEdit *roomEdit = nullptr;
    QPushButton *toggleBtn = nullptr;
    QPushButton *copyBtn = nullptr;
    QPushButton *copyUriBtn = nullptr;
    QPushButton *saveSecBtn = nullptr;
    QPlainTextEdit *logView = nullptr;
};
