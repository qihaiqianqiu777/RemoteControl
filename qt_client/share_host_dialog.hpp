#pragma once

#include "config.hpp"

#include <QDialog>

class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QProcess;
class QPushButton;
class QSpinBox;

// 「共享本机」弹窗（类似腾讯会议“快速会议”）：展示本机 IP/端口/共享密钥，一键拉起或停止同目录的 RemoteServer。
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
    void onToggleServerClicked();
    void onCopyInfoClicked();
    void onRandomSecretClicked();
    QString findServerExecutable() const;

    AppConfig seedConfig;
    QProcess *serverProc = nullptr;

    QLabel *ipValueLabel = nullptr;
    QLabel *stateBadge = nullptr;
    QSpinBox *portSpin = nullptr;
    QLineEdit *secretEdit = nullptr;
    QPushButton *toggleBtn = nullptr;
    QPushButton *copyBtn = nullptr;
    QPlainTextEdit *logView = nullptr;
};
