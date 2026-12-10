// 把窗口上的鼠标和键盘变成采集画面里的坐标和 Qt 键值。
// 工具栏的 QShortcut 会先吃掉全屏、缩放、统计和断开，这里只转发剩下的键。
#include "remote_viewer.h"

#include <QLabel>
#include <QScrollArea>
#include <QStackedWidget>

#include <algorithm>

bool RemoteViewer::mapToCapture(QPointF pos, int &x, int &y) const
{
    const int shownW = imageWidth > 0 ? imageWidth : frameWidth;
    const int shownH = imageHeight > 0 ? imageHeight : frameHeight;
    const int capW = captureWidth > 0 ? captureWidth : shownW;
    const int capH = captureHeight > 0 ? captureHeight : shownH;
    if (shownW <= 0 || shownH <= 0 || imageLabel == nullptr)
    {
        return false;
    }

    const double labelW = imageLabel->width();
    const double labelH = imageLabel->height();
    const double scale = std::min(labelW / shownW, labelH / shownH);
    if (scale <= 0)
    {
        return false;
    }
    const double dispW = shownW * scale;
    const double dispH = shownH * scale;
    const double offX = (labelW - dispW) / 2.0;
    const double offY = (labelH - dispH) / 2.0;
    const double frameX = (pos.x() - offX) / scale;
    const double frameY = (pos.y() - offY) / scale;
    if (frameX < 0 || frameY < 0 || frameX >= shownW || frameY >= shownH)
    {
        return false;
    }

    x = static_cast<int>(frameX * capW / shownW);
    y = static_cast<int>(frameY * capH / shownH);
    if (x >= capW)
    {
        x = capW - 1;
    }
    if (y >= capH)
    {
        y = capH - 1;
    }
    return true;
}

void RemoteViewer::sendMouseMove(QPointF pos)
{
    int x = 0;
    int y = 0;
    if (!mapToCapture(pos, x, y))
    {
        return;
    }
    sendInts(CMD_MOUSE_MOVE, {x, y});
}

void RemoteViewer::sendMouseButton(Qt::MouseButton button, bool down)
{
    int id = 0;
    if (button == Qt::LeftButton)
    {
        id = 1;
    }
    else if (button == Qt::MiddleButton)
    {
        id = 2;
    }
    else if (button == Qt::RightButton)
    {
        id = 3;
    }
    if (id == 0)
    {
        return;
    }
    sendInts(CMD_MOUSE_BUTTON, {id, down ? 1 : 0});
}

void RemoteViewer::handleViewportMouse(QMouseEvent *event, bool press, bool release)
{
    if (overlayLabel != nullptr && overlayLabel->isVisible())
    {
        return;
    }
    if (stack == nullptr || stack->currentWidget() != sessionPage || imageLabel == nullptr || scroll == nullptr)
    {
        return;
    }
    const QPointF local = imageLabel->mapFrom(scroll->viewport(), event->position());
    if (press)
    {
        setFocus();
    }
    sendMouseMove(local);
    if (press)
    {
        sendMouseButton(event->button(), true);
    }
    if (release)
    {
        sendMouseButton(event->button(), false);
    }
}

bool RemoteViewer::eventFilter(QObject *watched, QEvent *event)
{
    if (scroll != nullptr && watched == scroll->viewport())
    {
        if (event->type() == QEvent::Resize)
        {
            positionChrome();
            if (fitToWindow && !lastFrame.isNull())
            {
                present(lastFrame);
            }
        }
        else if (event->type() == QEvent::MouseMove)
        {
            handleViewportMouse(static_cast<QMouseEvent *>(event), false, false);
            return true;
        }
        else if (event->type() == QEvent::MouseButtonPress)
        {
            handleViewportMouse(static_cast<QMouseEvent *>(event), true, false);
            return true;
        }
        else if (event->type() == QEvent::MouseButtonRelease)
        {
            handleViewportMouse(static_cast<QMouseEvent *>(event), false, true);
            return true;
        }
        else if (event->type() == QEvent::Wheel)
        {
            if (overlayLabel == nullptr || !overlayLabel->isVisible())
            {
                sendInts(CMD_MOUSE_WHEEL, {static_cast<QWheelEvent *>(event)->angleDelta().y()});
            }
            return true;
        }
    }
    return QWidget::eventFilter(watched, event);
}

void RemoteViewer::keyPressEvent(QKeyEvent *event)
{
    if (stack == nullptr || stack->currentWidget() != sessionPage || event->isAutoRepeat())
    {
        QWidget::keyPressEvent(event);
        return;
    }
    if (event->key() == 0 || event->key() == Qt::Key_unknown)
    {
        QWidget::keyPressEvent(event);
        return;
    }
    sendInts(CMD_KEY, {event->key(), 1, static_cast<int>(event->modifiers())});
    QWidget::keyPressEvent(event);
}

void RemoteViewer::keyReleaseEvent(QKeyEvent *event)
{
    if (stack == nullptr || stack->currentWidget() != sessionPage || event->isAutoRepeat())
    {
        QWidget::keyReleaseEvent(event);
        return;
    }
    if (event->key() == 0 || event->key() == Qt::Key_unknown)
    {
        QWidget::keyReleaseEvent(event);
        return;
    }
    sendInts(CMD_KEY, {event->key(), 0, static_cast<int>(event->modifiers())});
    QWidget::keyReleaseEvent(event);
}

