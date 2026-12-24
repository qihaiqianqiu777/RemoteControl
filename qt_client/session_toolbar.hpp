#pragma once

#include <QFrame>

class QComboBox;
class QLabel;
class QPushButton;

// 会话顶部工具栏：连接状态徽章、码率档位、缩放模式、传文件、统计面板、全屏与断开。
class SessionToolbar : public QFrame
{
    Q_OBJECT

public:
    explicit SessionToolbar(QWidget *parent = nullptr);

    void setStatus(const QString &text, const QString &color);
    void setFitChecked(bool fit);
    void setStatsChecked(bool on);
    void setFullscreenText(const QString &text);

signals:
    void fitRequested();
    void originalRequested();
    void sendFileRequested();
    void statsToggled(bool on);
    void fullscreenRequested();
    void disconnectRequested();
    void bitrateSelected(int bitsPerSecond);

private:
    QLabel *statusDot = nullptr;
    QLabel *statusText = nullptr;
    QPushButton *fitButton = nullptr;
    QPushButton *originalButton = nullptr;
    QPushButton *sendFileButton = nullptr;
    QPushButton *statsButton = nullptr;
    QPushButton *fullButton = nullptr;
    QComboBox *qualityBox = nullptr;
};
