#pragma once

#include "config.hpp"
#include "device_book.hpp"
#include "recent_store.hpp"

#include <QWidget>
#include <functional>

class QLabel;
class QTimer;
class QVBoxLayout;

// 腾讯会议风格主界面：左侧 2x2 彩色圆角大功能入口，右侧实时时间/本机信息与「我的设备（无人值守一键直连）」。
class HomePage : public QWidget
{
    Q_OBJECT

public:
    explicit HomePage(const AppConfig &seed, QWidget *parent = nullptr);

    void reloadRecent();
    void setHostSummary(bool running, const QString &text);
    void updateReceiveDir(const QString &dir);

signals:
    void openRemoteControlRequested();
    void openShareHostRequested();
    void openMobileDropRequested();
    void openReceiveDirRequested();
    void openSettingsRequested();
    void quickConnectRecentRequested(const RecentTarget &item);
    void directConnectDeviceRequested(const SavedDevice &device);

private:
    void buildUi();
    void updateClock();
    QWidget *makeActionTile(const QString &glyph, const QString &title, const QString &subtitle,
                            const QString &bgNormal, const QString &bgHover, const std::function<void()> &onClick);

    std::string storePath;
    QString receiveDir;
    QLabel *clockTimeLabel = nullptr;
    QLabel *clockDateLabel = nullptr;
    QLabel *lanIpLabel = nullptr;
    QLabel *hostStateLabel = nullptr;
    QWidget *recentListBox = nullptr;
    QVBoxLayout *recentListLayout = nullptr;
    QTimer *clockTimer = nullptr;
};
