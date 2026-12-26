#pragma once

#include "config.hpp"
#include "device_book.hpp"
#include "recent_store.hpp"

#include <QWidget>

class QLabel;
class QLineEdit;
class QPushButton;
class QVBoxLayout;

// 商业级桌面控制台主页：左侧导航栏 + 右侧「本机信息与口令复制 / 快速连接 / 我的设备」三段式工作区。
class HomePage : public QWidget
{
    Q_OBJECT

public:
    explicit HomePage(const AppConfig &seed, QWidget *parent = nullptr);

    void reloadRecent();
    void setHostSummary(bool running, const QString &text);
    void updateReceiveDir(const QString &dir);
    void updateSeedConfig(const AppConfig &cfg);
    void setUpdateBadge(const QString &latestTag);

signals:
    void openRemoteControlRequested();
    void openShareHostRequested();
    void openMobileDropRequested();
    void openReceiveDirRequested();
    void openSettingsRequested();
    void openLogsRequested();
    void checkUpdateRequested();
    void toggleFloatingBallRequested();
    void quickConnectRecentRequested(const RecentTarget &item);
    void directConnectDeviceRequested(const SavedDevice &device);
    void quickUriConnectRequested(const QString &uriOrAddress);

private:
    void buildUi();
    void refreshLocalCredentialSummary();
    QString buildLocalPairingUri() const;
    static QString buildDevicePairingUri(const SavedDevice &dev);

    AppConfig seedConfig;
    std::string storePath;
    QString receiveDir;

    QLabel *lanAddrValue = nullptr;
    QLabel *secretPreviewLabel = nullptr;
    QLabel *hostStateBadge = nullptr;
    QPushButton *copyLocalUriBtn = nullptr;
    QPushButton *shareHostActionBtn = nullptr;
    QPushButton *updateNavBtn = nullptr;
    QLineEdit *quickConnectInput = nullptr;
    QWidget *recentListBox = nullptr;
    QVBoxLayout *recentListLayout = nullptr;
};
