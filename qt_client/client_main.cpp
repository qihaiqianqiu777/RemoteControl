#include "remote_viewer.h"

#include <QApplication>
#include <QMessageBox>

#include "config.hpp"
#include "log.hpp"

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
