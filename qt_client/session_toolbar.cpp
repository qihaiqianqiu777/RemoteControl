#include "session_toolbar.hpp"

#include <QComboBox>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>

SessionToolbar::SessionToolbar(QWidget *parent)
    : QFrame(parent)
{
    setObjectName("toolbar");
    setFixedHeight(54);
    auto *bar = new QHBoxLayout(this);
    bar->setContentsMargins(16, 8, 16, 8);
    bar->setSpacing(8);

    auto *statusPill = new QFrame;
    statusPill->setObjectName("statusPill");
    auto *pillLayout = new QHBoxLayout(statusPill);
    pillLayout->setContentsMargins(10, 4, 12, 4);
    pillLayout->setSpacing(8);

    statusDot = new QLabel;
    statusDot->setFixedSize(9, 9);
    statusDot->setStyleSheet("background: #8b93a7; border-radius: 4px;");
    statusText = new QLabel("未连接");
    statusText->setObjectName("statusText");
    pillLayout->addWidget(statusDot, 0, Qt::AlignVCenter);
    pillLayout->addWidget(statusText);

    auto *scaleGroup = new QFrame;
    scaleGroup->setObjectName("toolbarGroup");
    auto *scaleLayout = new QHBoxLayout(scaleGroup);
    scaleLayout->setContentsMargins(3, 3, 3, 3);
    scaleLayout->setSpacing(2);

    fitButton = new QPushButton("适应窗口");
    originalButton = new QPushButton("1:1 原始");
    fitButton->setObjectName("groupBtn");
    originalButton->setObjectName("groupBtn");
    fitButton->setCheckable(true);
    originalButton->setCheckable(true);
    fitButton->setChecked(true);
    scaleLayout->addWidget(fitButton);
    scaleLayout->addWidget(originalButton);

    qualityBox = new QComboBox;
    qualityBox->setObjectName("qualityBox");
    qualityBox->addItem("极速 0.5 Mbps", 500000);
    qualityBox->addItem("流畅 1.5 Mbps", 1500000);
    qualityBox->addItem("均衡 3 Mbps", 3000000);
    qualityBox->addItem("高清 8 Mbps", 8000000);
    qualityBox->addItem("原画 15 Mbps", 15000000);
    qualityBox->setCurrentIndex(2);

    sendFileButton = new QPushButton("传文件");
    statsButton = new QPushButton("统计 HUD");
    statsButton->setCheckable(true);
    statsButton->setChecked(true);

    fullButton = new QPushButton("全屏");
    auto *disconnectButton = new QPushButton("断开");
    disconnectButton->setObjectName("dangerButton");

    fitButton->setToolTip("适应窗口 (Ctrl+0)");
    originalButton->setToolTip("原始像素大小 (Ctrl+1)");
    sendFileButton->setToolTip("发送本地文件到被控端（也可直接拖放文件到画面中）");
    statsButton->setToolTip("显示或隐藏统计悬浮窗 (Ctrl+Shift+S)");
    fullButton->setToolTip("全屏切换 (F11)，Esc 退出全屏");
    disconnectButton->setToolTip("断开连接 (Ctrl+Shift+D)");
    qualityBox->setToolTip("设置被控端编码码率上限（弱网时服务端仍会自动降码率）");

    for (QPushButton *button : {fitButton, originalButton, sendFileButton, statsButton, fullButton, disconnectButton})
    {
        button->setCursor(Qt::PointingHandCursor);
    }

    bar->addWidget(statusPill);
    bar->addStretch(1);
    bar->addWidget(qualityBox);
    bar->addWidget(scaleGroup);
    bar->addWidget(sendFileButton);
    bar->addWidget(statsButton);
    bar->addWidget(fullButton);
    bar->addWidget(disconnectButton);

    connect(fitButton, &QPushButton::clicked, this, &SessionToolbar::fitRequested);
    connect(originalButton, &QPushButton::clicked, this, &SessionToolbar::originalRequested);
    connect(sendFileButton, &QPushButton::clicked, this, &SessionToolbar::sendFileRequested);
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
    statusDot->setStyleSheet(QString("background: %1; border-radius: 4px;").arg(color));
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
