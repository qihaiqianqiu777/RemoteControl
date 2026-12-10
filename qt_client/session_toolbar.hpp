#pragma once

#include <QFrame>

class QComboBox;
class QLabel;
class QPushButton;

// 会话顶部的一条工具栏：状态、缩放、统计、画质、全屏、断开。
// 画质只是请求服务端把码率上限改成这一档，对应 CMD_SET_BITRATE。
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
    void statsToggled(bool on);
    void fullscreenRequested();
    void disconnectRequested();
    void bitrateSelected(int bitsPerSecond);

private:
    QLabel *statusDot = nullptr;
    QLabel *statusText = nullptr;
    QPushButton *fitButton = nullptr;
    QPushButton *originalButton = nullptr;
    QPushButton *statsButton = nullptr;
    QPushButton *fullButton = nullptr;
    QComboBox *qualityBox = nullptr;
};
