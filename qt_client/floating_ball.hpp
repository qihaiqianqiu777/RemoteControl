#pragma once

#include <QPoint>
#include <QPixmap>
#include <QWidget>

class QFrame;
class QPushButton;

// 桌面常驻悬浮球：支持自由拖拽、贴边展开快捷菜单、实时显示本机共享状态。
class FloatingBall : public QWidget
{
    Q_OBJECT

public:
    explicit FloatingBall(QWidget *parent = nullptr);
    ~FloatingBall() override;

    void setHostRunning(bool running);
    void moveToDefaultCorner();

signals:
    void openMainWindowRequested();
    void openRemoteControlRequested();
    void openShareHostRequested();
    void openMobileDropRequested();
    void openReceiveDirRequested();
    void checkUpdateRequested();
    void hideBallRequested();

protected:
    void paintEvent(QPaintEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void enterEvent(QEnterEvent *event) override;
    void leaveEvent(QEvent *event) override;

private:
    void buildPopupMenu();
    void toggleMenu();

    QPixmap appIconPixmap;
    QFrame *popupMenu = nullptr;
    QPushButton *shareMenuBtn = nullptr;

    bool hostRunning = false;
    bool hovered = false;
    bool dragging = false;
    bool draggedMoved = false;
    QPoint dragPressGlobal;
    QPoint windowStartPos;
};
