#include "session_toolbar.hpp"

#include <QComboBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>

SessionToolbar::SessionToolbar(QWidget *parent)
    : QFrame(parent)
{
    setObjectName("toolbar");
    setFixedHeight(52);
    auto *bar = new QHBoxLayout(this);
    bar->setContentsMargins(14, 8, 14, 8);
    bar->setSpacing(8);

    statusDot = new QLabel;
    statusDot->setFixedSize(10, 10);
    statusText = new QLabel("未连接");
    statusText->setObjectName("statusText");

    fitButton = new QPushButton("适应窗口");
    originalButton = new QPushButton("原始大小");
    statsButton = new QPushButton("统计");
    qualityBox = new QComboBox;
    fullButton = new QPushButton("全屏");
    auto *disconnectButton = new QPushButton("断开");
    disconnectButton->setObjectName("dangerButton");

    fitButton->setCheckable(true);
    originalButton->setCheckable(true);
    statsButton->setCheckable(true);
    fitButton->setChecked(true);
    statsButton->setChecked(true);
    fitButton->setToolTip("适应窗口 (Ctrl+0)");
    originalButton->setToolTip("原始大小 (Ctrl+1)");
    statsButton->setToolTip("显示或隐藏统计 (Ctrl+Shift+S)");
    fullButton->setToolTip("全屏 (F11)，Esc 退出全屏");
    disconnectButton->setToolTip("断开 (Ctrl+Shift+D)");
    qualityBox->setToolTip("请求被控端的编码码率上限。网络变慢时服务端仍可能再往下调。");

    // 均衡和服务器默认的 3 Mbps 一致，所以刚连上不用先发一包。
    qualityBox->addItem("流畅 0.8 Mbps", 800000);
    qualityBox->addItem("均衡 3 Mbps", 3000000);
    qualityBox->addItem("高清 8 Mbps", 8000000);
    qualityBox->setCurrentIndex(1);

    for (QPushButton *button : {fitButton, originalButton, statsButton, fullButton, disconnectButton})
    {
        button->setCursor(Qt::PointingHandCursor);
    }

    bar->addWidget(statusDot, 0, Qt::AlignVCenter);
    bar->addWidget(statusText);
    bar->addStretch(1);
    bar->addWidget(qualityBox);
    bar->addWidget(fitButton);
    bar->addWidget(originalButton);
    bar->addWidget(statsButton);
    bar->addWidget(fullButton);
    bar->addWidget(disconnectButton);

    connect(fitButton, &QPushButton::clicked, this, &SessionToolbar::fitRequested);
    connect(originalButton, &QPushButton::clicked, this, &SessionToolbar::originalRequested);
    connect(statsButton, &QPushButton::toggled, this, &SessionToolbar::statsToggled);
    connect(fullButton, &QPushButton::clicked, this, &SessionToolbar::fullscreenRequested);
    connect(disconnectButton, &QPushButton::clicked, this, &SessionToolbar::disconnectRequested);
    connect(qualityBox, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int index) {
        if (index < 0)
        {
            return;
        }
        emit bitrateSelected(qualityBox->itemData(index).toInt());
    });
}

void SessionToolbar::setStatus(const QString &text, const QString &color)
{
    statusText->setText(text);
    statusDot->setStyleSheet(QString("background: %1; border-radius: 5px;").arg(color));
}

void SessionToolbar::setFitChecked(bool fit)
{
    fitButton->setChecked(fit);
    originalButton->setChecked(!fit);
}

void SessionToolbar::setStatsChecked(bool on)
{
    statsButton->setChecked(on);
}

void SessionToolbar::setFullscreenText(const QString &text)
{
    fullButton->setText(text);
}
