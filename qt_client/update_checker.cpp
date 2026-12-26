#include "update_checker.hpp"
#include "client_log_store.hpp"

#include <QDesktopServices>
#include <QDialog>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QMessageBox>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QStringList>
#include <QUrl>
#include <QVBoxLayout>

#ifndef REMOTE_APP_VERSION
#define REMOTE_APP_VERSION "2.2.0"
#endif

namespace
{
constexpr const char *kLatestReleaseApi =
    "https://api.github.com/repos/qihaiqianqiu777/RemoteControl/releases/latest";
constexpr const char *kReleasesWebPage =
    "https://github.com/qihaiqianqiu777/RemoteControl/releases";

QList<int> parseSemverParts(const QString &raw)
{
    QString clean = raw.trimmed();
    if (clean.startsWith('v') || clean.startsWith('V'))
    {
        clean.remove(0, 1);
    }
    const int dashIdx = clean.indexOf('-');
    if (dashIdx >= 0)
    {
        clean = clean.left(dashIdx);
    }
    const int plusIdx = clean.indexOf('+');
    if (plusIdx >= 0)
    {
        clean = clean.left(plusIdx);
    }

    QList<int> parts;
    const QStringList tokens = clean.split('.', Qt::SkipEmptyParts);
    for (const QString &tok : tokens)
    {
        bool ok = false;
        const int val = tok.toInt(&ok);
        parts.append(ok ? val : 0);
    }
    while (parts.size() < 3)
    {
        parts.append(0);
    }
    return parts;
}

QString formatPublishedDate(const QString &iso)
{
    if (iso.size() >= 10)
    {
        return iso.left(10);
    }
    return iso;
}
} // namespace

UpdateChecker::UpdateChecker(QWidget *parentWidget)
    : QObject(parentWidget), parentWidget(parentWidget), nam(new QNetworkAccessManager(this))
{
}

QString UpdateChecker::currentVersion()
{
    return QString::fromUtf8(REMOTE_APP_VERSION);
}

bool UpdateChecker::isNewerVersion(const QString &latestTag, const QString &currentVer)
{
    const QList<int> latest = parseSemverParts(latestTag);
    const QList<int> current = parseSemverParts(currentVer);
    const int n = qMax(latest.size(), current.size());
    for (int i = 0; i < n; ++i)
    {
        const int l = i < latest.size() ? latest[i] : 0;
        const int c = i < current.size() ? current[i] : 0;
        if (l != c)
        {
            return l > c;
        }
    }
    return false;
}

void UpdateChecker::checkForUpdates(bool silent)
{
    if (inFlight)
    {
        return;
    }
    inFlight = true;
    ClientLogStore::instance().info(QStringLiteral("Update"), QStringLiteral("检查更新中 (当前 v%1, silent=%2)").arg(currentVersion()).arg(silent ? QStringLiteral("true") : QStringLiteral("false")));

    QNetworkRequest req{QUrl(QString::fromUtf8(kLatestReleaseApi))};
    req.setRawHeader("Accept", "application/vnd.github+json");
    req.setRawHeader("User-Agent", QString("RemoteControl/%1").arg(currentVersion()).toUtf8());
    req.setTransferTimeout(10000);

    QNetworkReply *reply = nam->get(req);
    connect(reply, &QNetworkReply::finished, this, [this, reply, silent]() {
        inFlight = false;
        const QByteArray payload = reply->readAll();
        const QNetworkReply::NetworkError netErr = reply->error();
        const QString errStr = reply->errorString();
        const int httpStatus = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        reply->deleteLater();

        if (netErr != QNetworkReply::NoError)
        {
            ClientLogStore::instance().warn(QStringLiteral("Update"), QStringLiteral("检查更新失败 (HTTP %1): %2").arg(httpStatus).arg(errStr));
            if (!silent)
            {
                QString detail = errStr;
                if (httpStatus == 403)
                {
                    detail = QStringLiteral("GitHub API 请求频率受限（HTTP 403），请稍后再试或直接打开 Releases 页面查看。");
                }
                else if (httpStatus == 404)
                {
                    detail = QStringLiteral("仓库尚未发布正式 Release（HTTP 404）。");
                }
                showErrorDialog(detail);
            }
            return;
        }

        QJsonParseError parseErr{};
        const QJsonDocument doc = QJsonDocument::fromJson(payload, &parseErr);
        if (parseErr.error != QJsonParseError::NoError || !doc.isObject())
        {
            if (!silent)
            {
                showErrorDialog(QStringLiteral("解析更新信息失败，返回数据不是有效的 JSON。"));
            }
            return;
        }

        const QJsonObject obj = doc.object();
        ReleaseUpdateInfo info;
        info.tagName = obj.value(QStringLiteral("tag_name")).toString().trimmed();
        info.releaseName = obj.value(QStringLiteral("name")).toString().trimmed();
        info.body = obj.value(QStringLiteral("body")).toString().trimmed();
        info.htmlUrl = obj.value(QStringLiteral("html_url")).toString().trimmed();
        info.publishedAt = formatPublishedDate(obj.value(QStringLiteral("published_at")).toString());

        if (info.htmlUrl.isEmpty())
        {
            info.htmlUrl = QString::fromUtf8(kReleasesWebPage);
        }

        const QJsonArray assets = obj.value(QStringLiteral("assets")).toArray();
        for (const QJsonValue &val : assets)
        {
            const QJsonObject asset = val.toObject();
            const QString name = asset.value(QStringLiteral("name")).toString();
            const QString url = asset.value(QStringLiteral("browser_download_url")).toString();
            if (url.isEmpty())
            {
                continue;
            }
#if defined(_WIN32)
            if (name.endsWith(QStringLiteral("-setup.exe"), Qt::CaseInsensitive) ||
                (name.contains(QStringLiteral("windows"), Qt::CaseInsensitive) &&
                 name.endsWith(QStringLiteral(".exe"), Qt::CaseInsensitive)))
            {
                info.assetName = name;
                info.downloadUrl = url;
                break;
            }
            if (info.downloadUrl.isEmpty() &&
                (name.contains(QStringLiteral("windows"), Qt::CaseInsensitive) ||
                 name.endsWith(QStringLiteral(".zip"), Qt::CaseInsensitive)))
            {
                info.assetName = name;
                info.downloadUrl = url;
            }
#else
            if (name.contains(QStringLiteral("linux"), Qt::CaseInsensitive) ||
                name.endsWith(QStringLiteral(".tar.gz"), Qt::CaseInsensitive))
            {
                info.assetName = name;
                info.downloadUrl = url;
                break;
            }
#endif
        }

        if (info.downloadUrl.isEmpty())
        {
            info.downloadUrl = info.htmlUrl;
        }

        if (info.tagName.isEmpty())
        {
            if (!silent)
            {
                showErrorDialog(QStringLiteral("未在 GitHub Releases 中找到有效版本号。"));
            }
            return;
        }

        if (isNewerVersion(info.tagName, currentVersion()))
        {
            ClientLogStore::instance().info(QStringLiteral("Update"), QStringLiteral("发现新版本 %1 (安装包: %2)").arg(info.tagName, info.assetName));
            cachedInfo = info;
            hasCached = true;
            emit updateAvailable(info);
            if (!silent)
            {
                showUpdateDialog(info);
            }
        }
        else
        {
            hasCached = false;
            if (!silent)
            {
                showUpToDateDialog(info.tagName);
            }
        }
    });
}

void UpdateChecker::showCachedUpdateDialog()
{
    if (hasCached)
    {
        showUpdateDialog(cachedInfo);
    }
    else
    {
        checkForUpdates(false);
    }
}

void UpdateChecker::showUpdateDialog(const ReleaseUpdateInfo &info)
{
    QDialog dlg(parentWidget);
    dlg.setWindowTitle(QStringLiteral("发现新版本"));
    dlg.setMinimumSize(480, 360);
    dlg.setStyleSheet(
        "QDialog { background: #141a26; color: #f1f5f9; }"
        "QLabel#titleLbl { font-size: 18px; font-weight: 800; color: #f8fafc; }"
        "QLabel#verPill { font-size: 12px; font-weight: 700; color: #34d399; background: rgba(16,185,129,0.16); "
        "border: 1px solid rgba(16,185,129,0.4); border-radius: 8px; padding: 4px 10px; }"
        "QLabel#metaLbl { font-size: 12px; color: #94a3b8; }"
        "QPlainTextEdit { background: #0f141e; color: #dbeafe; border: 1px solid #263147; border-radius: 10px; "
        "padding: 10px; font-size: 12.5px; }"
        "QPushButton { background: #222b3d; color: #e2e8f0; border: 1px solid #323e56; border-radius: 9px; "
        "padding: 8px 14px; font-size: 13px; font-weight: 600; }"
        "QPushButton:hover { background: #2c374e; }"
        "QPushButton#primaryBtn { background: #059669; border: none; color: #ffffff; }"
        "QPushButton#primaryBtn:hover { background: #10b981; }");

    auto *lay = new QVBoxLayout(&dlg);
    lay->setContentsMargins(22, 20, 22, 18);
    lay->setSpacing(12);

    auto *titleLbl = new QLabel(QStringLiteral("发现新版本 %1").arg(info.tagName));
    titleLbl->setObjectName("titleLbl");
    lay->addWidget(titleLbl);

    auto *metaRow = new QHBoxLayout;
    metaRow->setSpacing(10);
    auto *verPill = new QLabel(QStringLiteral("当前 v%1  →  最新 %2").arg(currentVersion(), info.tagName));
    verPill->setObjectName("verPill");
    metaRow->addWidget(verPill);

    if (!info.publishedAt.isEmpty())
    {
        auto *dateLbl = new QLabel(QStringLiteral("发布日期：%1").arg(info.publishedAt));
        dateLbl->setObjectName("metaLbl");
        metaRow->addWidget(dateLbl);
    }
    metaRow->addStretch(1);
    lay->addLayout(metaRow);

    auto *notesBox = new QPlainTextEdit;
    notesBox->setReadOnly(true);
    notesBox->setPlainText(info.body.isEmpty() ? QStringLiteral("（该版本未填写更新说明）") : info.body);
    lay->addWidget(notesBox, 1);

    if (!info.assetName.isEmpty())
    {
        auto *assetLbl = new QLabel(QStringLiteral("对应安装包：%1").arg(info.assetName));
        assetLbl->setObjectName("metaLbl");
        lay->addWidget(assetLbl);
    }

    auto *btnRow = new QHBoxLayout;
    btnRow->setSpacing(10);

    auto *releaseBtn = new QPushButton(QStringLiteral("查看发布页"));
    releaseBtn->setCursor(Qt::PointingHandCursor);
    connect(releaseBtn, &QPushButton::clicked, &dlg, [&info]() {
        QDesktopServices::openUrl(QUrl(info.htmlUrl));
    });

    auto *laterBtn = new QPushButton(QStringLiteral("稍后再说"));
    laterBtn->setCursor(Qt::PointingHandCursor);
    connect(laterBtn, &QPushButton::clicked, &dlg, &QDialog::reject);

    auto *downloadBtn = new QPushButton(QStringLiteral("前往下载更新"));
    downloadBtn->setObjectName("primaryBtn");
    downloadBtn->setCursor(Qt::PointingHandCursor);
    connect(downloadBtn, &QPushButton::clicked, &dlg, [&dlg, &info]() {
        QDesktopServices::openUrl(QUrl(info.downloadUrl));
        dlg.accept();
    });

    btnRow->addWidget(releaseBtn);
    btnRow->addStretch(1);
    btnRow->addWidget(laterBtn);
    btnRow->addWidget(downloadBtn);
    lay->addLayout(btnRow);

    dlg.exec();
}

void UpdateChecker::showUpToDateDialog(const QString &latestTag)
{
    QMessageBox box(parentWidget);
    box.setWindowTitle(QStringLiteral("检查更新"));
    box.setIcon(QMessageBox::Information);
    box.setText(QStringLiteral("当前已是最新版本！"));
    box.setInformativeText(QStringLiteral("当前版本：v%1\nGitHub 最新版本：%2").arg(currentVersion(), latestTag));
    QPushButton *openBtn = box.addButton(QStringLiteral("打开 Releases 页面"), QMessageBox::ActionRole);
    box.addButton(QStringLiteral("好的"), QMessageBox::AcceptRole);
    box.exec();
    if (box.clickedButton() == openBtn)
    {
        QDesktopServices::openUrl(QUrl(QString::fromUtf8(kReleasesWebPage)));
    }
}

void UpdateChecker::showErrorDialog(const QString &errorText)
{
    QMessageBox box(parentWidget);
    box.setWindowTitle(QStringLiteral("检查更新失败"));
    box.setIcon(QMessageBox::Warning);
    box.setText(QStringLiteral("暂时无法连接 GitHub 获取最新版本。"));
    box.setInformativeText(errorText);
    QPushButton *openBtn = box.addButton(QStringLiteral("在浏览器中打开 Releases"), QMessageBox::ActionRole);
    box.addButton(QStringLiteral("关闭"), QMessageBox::RejectRole);
    box.exec();
    if (box.clickedButton() == openBtn)
    {
        QDesktopServices::openUrl(QUrl(QString::fromUtf8(kReleasesWebPage)));
    }
}
