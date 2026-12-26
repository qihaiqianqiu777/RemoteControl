#pragma once

#include <QObject>
#include <QString>

class QNetworkAccessManager;
class QWidget;

struct ReleaseUpdateInfo
{
    QString tagName;
    QString releaseName;
    QString body;
    QString htmlUrl;
    QString downloadUrl;
    QString assetName;
    QString publishedAt;
};

class UpdateChecker : public QObject
{
    Q_OBJECT

public:
    explicit UpdateChecker(QWidget *parentWidget = nullptr);

    static QString currentVersion();
    static bool isNewerVersion(const QString &latestTag, const QString &currentVer);

    void checkForUpdates(bool silent);
    bool hasCachedUpdate() const { return hasCached; }
    void showCachedUpdateDialog();

signals:
    void updateAvailable(const ReleaseUpdateInfo &info);

private:
    void showUpdateDialog(const ReleaseUpdateInfo &info);
    void showUpToDateDialog(const QString &latestTag);
    void showErrorDialog(const QString &errorText);

    QWidget *parentWidget = nullptr;
    QNetworkAccessManager *nam = nullptr;
    bool inFlight = false;
    bool hasCached = false;
    ReleaseUpdateInfo cachedInfo;
};
