#include "floating_ball.hpp"

#include "app_icon_data.hpp"

#include <QApplication>
#include <QColor>
#include <QFrame>
#include <QGuiApplication>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QRect>
#include <QScreen>
#include <QVBoxLayout>

FloatingBall::FloatingBall(QWidget *parent)
    : QWidget(parent, Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::Tool)
{
    setAttribute(Qt::WA_TranslucentBackground, true);
    setAttribute(Qt::WA_ShowWithoutActivating, true);
    setFixedSize(56, 56);
    setCursor(Qt::PointingHandCursor);
    setToolTip("RemoteControl 悬浮球（点击展开快捷菜单，按住拖动）");

    appIconPixmap.loadFromData(kAppIconPngData, static_cast<unsigned int>(kAppIconPngSize), "PNG");
    buildPopupMenu();
    moveToDefaultCorner();
}

FloatingBall::~FloatingBall()
{
    if (popupMenu != nullptr)
    {
        popupMenu->close();
        popupMenu->deleteLater();
        popupMenu = nullptr;
    }
}

void FloatingBall::moveToDefaultCorner()
{
    QScreen *screen = QGuiApplication::primaryScreen();
    if (screen == nullptr)
    {
        return;
    }
    const QRect avail = screen->availableGeometry();
    move(avail.right() - width() - 24, avail.top() + avail.height() / 2 - height() / 2);
}

void FloatingBall::setHostRunning(bool running)
{
    hostRunning = running;
    if (shareMenuBtn != nullptr)
    {
        shareMenuBtn->setText(running ? QStringLiteral("🟢 共享中 · 管理本机") : QStringLiteral("📡 共享本机"));
    }
    update();
}

void FloatingBall::buildPopupMenu()
{
    popupMenu = new QFrame(nullptr, Qt::Popup | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint);
    popupMenu->setAttribute(Qt::WA_TranslucentBackground, true);

    auto *outer = new QVBoxLayout(popupMenu);
    outer->setContentsMargins(0, 0, 0, 0);

    auto *card = new QFrame(popupMenu);
    card->setStyleSheet(
        "QFrame { background: rgba(20, 26, 38, 242); border: 1px solid #33415c; border-radius: 14px; }"
        "QPushButton { text-align: left; background: transparent; color: #f1f5f9; border: none; "
        "border-radius: 8px; padding: 9px 14px; font-size: 13px; font-weight: 600; min-width: 148px; }"
        "QPushButton:hover { background: #26334a; color: #ffffff; }"
        "QPushButton#hideBtn { color: #94a3b8; font-weight: 500; }"
        "QPushButton#hideBtn:hover { background: rgba(239, 68, 68, 0.18); color: #fca5a5; }");

    auto *lay = new QVBoxLayout(card);
    lay->setContentsMargins(8, 8, 8, 8);
    lay->setSpacing(4);

    auto addItem = [&](const QString &text, const auto &slotFn, const char *objName = nullptr) -> QPushButton * {
        auto *btn = new QPushButton(text, card);
        if (objName != nullptr)
        {
            btn->setObjectName(QString::fromLatin1(objName));
        }
        btn->setCursor(Qt::PointingHandCursor);
        connect(btn, &QPushButton::clicked, this, [this, slotFn]() {
            if (popupMenu != nullptr)
            {
                popupMenu->hide();
            }
            slotFn();
        });
        lay->addWidget(btn);
        return btn;
    };

    addItem(QStringLiteral("🖥 打开主界面"), [this]() { emit openMainWindowRequested(); });
    addItem(QStringLiteral("⚡ 远程控制"), [this]() { emit openRemoteControlRequested(); });
    shareMenuBtn = addItem(QStringLiteral("📡 共享本机"), [this]() { emit openShareHostRequested(); });
    addItem(QStringLiteral("📱 手机互传"), [this]() { emit openMobileDropRequested(); });
    addItem(QStringLiteral("📂 接收目录"), [this]() { emit openReceiveDirRequested(); });
    addItem(QStringLiteral("🔄 检查更新"), [this]() { emit checkUpdateRequested(); });

    auto *sep = new QFrame(card);
    sep->setFixedHeight(1);
    sep->setStyleSheet("background: #273247; border: none; margin: 2px 6px;");
    lay->addWidget(sep);

    addItem(QStringLiteral("✕ 隐藏悬浮球"), [this]() {
        hide();
        emit hideBallRequested();
    }, "hideBtn");

    outer->addWidget(card);
    popupMenu->adjustSize();
}

void FloatingBall::toggleMenu()
{
    if (popupMenu == nullptr)
    {
        return;
    }
    if (popupMenu->isVisible())
    {
        popupMenu->hide();
        return;
    }

    popupMenu->adjustSize();
    const QSize menuSz = popupMenu->sizeHint();
    QScreen *screen = QGuiApplication::screenAt(frameGeometry().center());
    if (screen == nullptr)
    {
        screen = QGuiApplication::primaryScreen();
    }
    const QRect avail = screen != nullptr ? screen->availableGeometry() : QRect(0, 0, 1920, 1080);

    // 优先向屏幕内侧展开，避免超出左右或上下边缘
    int x = pos().x() - menuSz.width() - 10;
    if (x < avail.left() + 8)
    {
        x = pos().x() + width() + 10;
    }
    int y = pos().y() + height() / 2 - menuSz.height() / 2;
    if (y < avail.top() + 8)
    {
        y = avail.top() + 8;
    }
    if (y + menuSz.height() > avail.bottom() - 8)
    {
        y = avail.bottom() - menuSz.height() - 8;
    }

    popupMenu->move(x, y);
    popupMenu->show();
    popupMenu->raise();
}

void FloatingBall::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);

    const QRectF outerRect(3.0, 3.0, width() - 6.0, height() - 6.0);

    // 深色半透明玻璃球体
    p.setPen(QPen(hostRunning ? QColor("#34d399") : (hovered ? QColor("#60a5fa") : QColor("#3b4c6b")), hovered ? 2.2 : 1.6));
    p.setBrush(QColor(20, 27, 40, hovered ? 242 : 220));
    p.drawEllipse(outerRect);

    // 中央应用图标
    if (!appIconPixmap.isNull())
    {
        const QRect iconRect(12, 12, width() - 24, height() - 24);
        QPainterPath clipPath;
        clipPath.addEllipse(iconRect);
        p.save();
        p.setClipPath(clipPath);
        p.drawPixmap(iconRect, appIconPixmap);
        p.restore();
    }

    // 右下角被控端运行状态灯
    if (hostRunning)
    {
        p.setPen(QPen(QColor("#0f141e"), 2.0));
        p.setBrush(QColor("#10b981"));
        p.drawEllipse(QRectF(width() - 17.0, height() - 17.0, 11.0, 11.0));
    }
}

void FloatingBall::mousePressEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton)
    {
        dragging = true;
        draggedMoved = false;
        dragPressGlobal = event->globalPosition().toPoint();
        windowStartPos = pos();
        event->accept();
    }
}

void FloatingBall::mouseMoveEvent(QMouseEvent *event)
{
    if (dragging && (event->buttons() & Qt::LeftButton))
    {
        const QPoint delta = event->globalPosition().toPoint() - dragPressGlobal;
        if (delta.manhattanLength() > 5)
        {
            draggedMoved = true;
            if (popupMenu != nullptr && popupMenu->isVisible())
            {
                popupMenu->hide();
            }
            move(windowStartPos + delta);
        }
        event->accept();
    }
}

void FloatingBall::mouseReleaseEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton)
    {
        const bool wasClick = dragging && !draggedMoved;
        dragging = false;
        draggedMoved = false;
        if (wasClick)
        {
            toggleMenu();
        }
        event->accept();
    }
}

void FloatingBall::enterEvent(QEnterEvent *event)
{
    hovered = true;
    update();
    QWidget::enterEvent(event);
}

void FloatingBall::leaveEvent(QEvent *event)
{
    hovered = false;
    update();
    QWidget::leaveEvent(event);
}
