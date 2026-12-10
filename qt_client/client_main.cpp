#include "remote_viewer.h"

#include <QApplication>
#include <QMessageBox>

#include "config.hpp"
#include "log.hpp"

#ifdef REMOTE_HAS_OPENSSL
#include "tls_io.hpp"
#endif

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);

    const AppConfig config = AppConfig::load(argc, argv);
    if (config.showHelp)
    {
        QMessageBox::information(
            nullptr,
            "RemoteControl",
            QString::fromStdString(AppConfig::helpText()));
        return 0;
    }

    Log::configure(config.logLevel, config.logFile);

    if (!config.error.empty())
    {
        QMessageBox::critical(nullptr, "RemoteControl", QString::fromStdString(config.error));
        Log::error(config.error);
        return 1;
    }

    if (!config.hasSecret())
    {
        const std::string message = AppConfig::missingSecretText();
        QMessageBox::critical(nullptr, "RemoteControl", QString::fromStdString(message));
        Log::error(message);
        return 1;
    }
    if (config.useTls && !config.relayHost.empty())
    {
        const std::string message = "--tls 只能用于直连，不能和 --relay 一起用";
        QMessageBox::critical(nullptr, "RemoteControl", QString::fromStdString(message));
        Log::error(message);
        return 1;
    }
    if (config.useTls && config.tlsCa.empty())
    {
        const std::string message = "--tls 需要 --tls-ca，用来校验服务端证书";
        QMessageBox::critical(nullptr, "RemoteControl", QString::fromStdString(message));
        Log::error(message);
        return 1;
    }
#ifndef REMOTE_HAS_OPENSSL
    if (config.useTls)
    {
        const std::string message = "这个构建没有 OpenSSL，不能使用 --tls";
        QMessageBox::critical(nullptr, "RemoteControl", QString::fromStdString(message));
        Log::error(message);
        return 1;
    }
#else
    if (config.useTls && !TlsIo::initClient(config.tlsCa))
    {
        const std::string message = "TLS 初始化失败";
        QMessageBox::critical(nullptr, "RemoteControl", QString::fromStdString(message));
        return 1;
    }
#endif

    if (!SocketUtils::init())
    {
        return 1;
    }

    int ret = 1;
    {
        RemoteViewer viewer(config);
        viewer.show();
        viewer.start();
        ret = app.exec();
    }

    SocketUtils::cleanup();
    return ret;
}
