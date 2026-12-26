#pragma once

#include "recent_store.hpp"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QString>
#include <QStringList>
#include <QTextStream>

#include <deque>
#include <mutex>

struct ClientLogEntry
{
    QString timestamp;
    QString level; // INFO / WARN / ERROR
    QString module;
    QString message;

    QString formatLine() const
    {
        return QStringLiteral("%1 [%2] [%3] %4").arg(timestamp, level, module, message);
    }
};

// 桌面端线程安全持久化日志器：同时写入内存环形缓冲与本地 remotecontrol_client.log，并自动脱敏口令密钥。
class ClientLogStore
{
public:
    static ClientLogStore &instance()
    {
        static ClientLogStore store;
        return store;
    }

    void info(const QString &module, const QString &message)
    {
        append(QStringLiteral("INFO"), module, message);
    }

    void warn(const QString &module, const QString &message)
    {
        append(QStringLiteral("WARN"), module, message);
    }

    void error(const QString &module, const QString &message)
    {
        append(QStringLiteral("ERROR"), module, message);
    }

    void append(const QString &level, const QString &module, const QString &rawMessage)
    {
        std::lock_guard<std::mutex> lock(mu);
        ensureLoadedLocked();

        QString safeMsg = rawMessage;
        safeMsg.replace('\r', ' ');
        safeMsg.replace('\n', ' ');
        safeMsg = maskSecrets(safeMsg.trimmed());

        ClientLogEntry entry;
        entry.timestamp = QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss.zzz"));
        entry.level = level;
        entry.module = module;
        entry.message = safeMsg;

        while (entries.size() >= kMaxEntries)
        {
            entries.pop_front();
        }
        entries.push_back(entry);
        appendFileLocked(entry.formatLine());
    }

    QString exportText(bool errorsOnly = false)
    {
        std::lock_guard<std::mutex> lock(mu);
        ensureLoadedLocked();

        QStringList out;
        for (const auto &e : entries)
        {
            if (errorsOnly && e.level != QStringLiteral("ERROR") && e.level != QStringLiteral("WARN"))
            {
                continue;
            }
            out.append(e.formatLine());
        }
        return out.join(QLatin1Char('\n'));
    }

    int totalCount()
    {
        std::lock_guard<std::mutex> lock(mu);
        ensureLoadedLocked();
        return static_cast<int>(entries.size());
    }

    int errorCount()
    {
        std::lock_guard<std::mutex> lock(mu);
        ensureLoadedLocked();
        int cnt = 0;
        for (const auto &e : entries)
        {
            if (e.level == QStringLiteral("ERROR"))
            {
                ++cnt;
            }
        }
        return cnt;
    }

    void clear()
    {
        std::lock_guard<std::mutex> lock(mu);
        ensureLoadedLocked();
        entries.clear();
        QFile f(filePath);
        if (f.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text))
        {
            f.close();
        }
    }

    QString logFilePath()
    {
        std::lock_guard<std::mutex> lock(mu);
        ensureLoadedLocked();
        return filePath;
    }

private:
    static constexpr std::size_t kMaxEntries = 800;
    static constexpr qint64 kMaxFileBytes = 512 * 1024;
    static constexpr qint64 kKeepFileBytes = 256 * 1024;

    ClientLogStore() = default;

    static QString maskSecrets(const QString &input)
    {
        static const QRegularExpression re(
            QStringLiteral("([?&](?:secret|t|token|password)=)([^&\\s]+)"),
            QRegularExpression::CaseInsensitiveOption);
        QString out = input;
        out.replace(re, QStringLiteral("\\1***"));
        return out;
    }

    void ensureLoadedLocked()
    {
        if (initialized)
        {
            return;
        }
        initialized = true;

        const QString recentPath = QString::fromStdString(RecentStore::defaultPath());
        const QFileInfo fi(recentPath);
        QDir dir = fi.dir();
        if (!dir.exists())
        {
            dir.mkpath(QStringLiteral("."));
        }
        filePath = dir.filePath(QStringLiteral("remotecontrol_client.log"));

        QFile f(filePath);
        if (f.open(QIODevice::ReadOnly | QIODevice::Text))
        {
            QTextStream in(&f);
            QStringList allLines;
            while (!in.atEnd())
            {
                allLines.append(in.readLine());
            }
            const int start = qMax(0, static_cast<int>(allLines.size()) - 300);
            for (int i = start; i < allLines.size(); ++i)
            {
                const QString line = allLines[i].trimmed();
                if (line.isEmpty())
                {
                    continue;
                }
                ClientLogEntry parsed;
                const int b1 = line.indexOf(QStringLiteral(" ["));
                const int b2 = b1 > 0 ? line.indexOf(QStringLiteral("] ["), b1 + 2) : -1;
                const int b3 = b2 > 0 ? line.indexOf(QStringLiteral("] "), b2 + 3) : -1;
                if (b1 > 0 && b2 > 0 && b3 > 0)
                {
                    parsed.timestamp = line.left(b1);
                    parsed.level = line.mid(b1 + 2, b2 - (b1 + 2));
                    parsed.module = line.mid(b2 + 3, b3 - (b2 + 3));
                    parsed.message = line.mid(b3 + 2);
                }
                else
                {
                    parsed.level = QStringLiteral("INFO");
                    parsed.module = QStringLiteral("Log");
                    parsed.message = line;
                }
                entries.push_back(parsed);
            }
        }
    }

    void appendFileLocked(const QString &line)
    {
        if (filePath.isEmpty())
        {
            return;
        }
        QFile f(filePath);
        if (f.exists() && f.size() > kMaxFileBytes)
        {
            if (f.open(QIODevice::ReadOnly))
            {
                const QByteArray bytes = f.readAll();
                f.close();
                const int start = qMax(0, static_cast<int>(bytes.size()) - static_cast<int>(kKeepFileBytes));
                if (f.open(QIODevice::WriteOnly | QIODevice::Truncate))
                {
                    f.write(bytes.mid(start));
                    f.close();
                }
            }
        }
        if (f.open(QIODevice::WriteOnly | QIODevice::Append | QIODevice::Text))
        {
            QTextStream out(&f);
            out << line << '\n';
            f.close();
        }
    }

    std::mutex mu;
    bool initialized = false;
    QString filePath;
    std::deque<ClientLogEntry> entries;
};
