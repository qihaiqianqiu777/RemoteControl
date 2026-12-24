#include "mobile_drop_dialog.hpp"

#include "qrcode_lite.hpp"

#include <QApplication>
#include <QClipboard>
#include <QComboBox>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFrame>
#include <QHBoxLayout>
#include <QImage>
#include <QLabel>
#include <QListWidget>
#include <QMetaObject>
#include <QMimeData>
#include <QPixmap>
#include <QPushButton>
#include <QUrl>
#include <QVBoxLayout>

namespace
{
QString formatBytes(uint64_t bytes)
{
    if (bytes < 1024ULL)
    {
        return QString::number(bytes) + " B";
    }
    if (bytes < 1024ULL * 1024ULL)
    {
        return QString::number(static_cast<double>(bytes) / 1024.0, 'f', 1) + " KB";
    }
    if (bytes < 1024ULL * 1024ULL * 1024ULL)
    {
        return QString::number(static_cast<double>(bytes) / (1024.0 * 1024.0), 'f', 2) + " MB";
    }
    return QString::number(static_cast<double>(bytes) / (1024.0 * 1024.0 * 1024.0), 'f', 2) + " GB";
}

QPixmap renderQrPixmap(const std::string &text, int targetPixels)
{
    const QrCodeLite qr = QrCodeLite::encodeText(text);
    if (qr.size <= 0)
    {
        return {};
    }
    const int quiet = 2;
    const int total = qr.size + quiet * 2;
    QImage img(total, total, QImage::Format_RGB32);
    img.fill(Qt::white);
    for (int y = 0; y < qr.size; ++y)
    {
        for (int x = 0; x < qr.size; ++x)
        {
            if (qr.get(x, y))
            {
                img.setPixel(x + quiet, y + quiet, qRgb(15, 20, 30));
            }
        }
    }
    const int scale = std::max(1, targetPixels / total);
    return QPixmap::fromImage(img.scaled(total * scale, total * scale, Qt::KeepAspectRatio, Qt::FastTransformation));
}
} // namespace

MobileDropDialog::MobileDropDialog(const QString &receiveDir, QWidget *parent)
    : QDialog(parent),
      receiveDirPath(receiveDir.isEmpty() ? QStringLiteral("RemoteControl_Received") : receiveDir)
{
    setWindowTitle("手机扫码互传");
    resize(740, 520);
    setMinimumSize(660, 480);
    setAcceptDrops(true);

    server.setReceiveDir(receiveDirPath.toStdString());
    server.setCallbacks(
        [this](const std::string &savedPath, const std::string &fileName, uint64_t bytes) {
            const QString qName = QString::fromUtf8(fileName.c_str(), static_cast<int>(fileName.size()));
            const QString qPath = QString::fromUtf8(savedPath.c_str(), static_cast<int>(savedPath.size()));
            QMetaObject::invokeMethod(
                this,
                [this, qName, qPath, bytes]() {
                    const QString stamp = QDateTime::currentDateTime().toString("HH:mm:ss");
                    auto *item = new QListWidgetItem(
                        QString("[%1] 文件：%2 (%3)").arg(stamp, qName, formatBytes(bytes)));
                    item->setToolTip(qPath);
                    receivedList->insertItem(0, item);
                },
                Qt::QueuedConnection);
        },
        [this](const std::string &utf8Text) {
            const QString qText = QString::fromUtf8(utf8Text.c_str(), static_cast<int>(utf8Text.size()));
            QMetaObject::invokeMethod(
                this,
                [this, qText]() {
                    if (QClipboard *cb = QApplication::clipboard())
                    {
                        cb->setText(qText);
                    }
                    const QString stamp = QDateTime::currentDateTime().toString("HH:mm:ss");
                    QString preview = qText;
                    preview.replace('\n', ' ');
                    if (preview.size() > 42)
                    {
                        preview = preview.left(42) + "...";
                    }
                    auto *item = new QListWidgetItem(
                        QString("[%1] 剪贴板：%2").arg(stamp, preview));
                    item->setToolTip(qText);
                    receivedList->insertItem(0, item);
                },
                Qt::QueuedConnection);
        },
        []() -> std::string {
            std::string result;
            QMetaObject::invokeMethod(
                qApp,
                [&result]() {
                    if (QClipboard *cb = QApplication::clipboard())
                    {
                        result = cb->text().toStdString();
                    }
                },
                Qt::BlockingQueuedConnection);
            return result;
        });

    buildUi();

    if (server.start(9010))
    {
        statusLabel->setText(QString("● 服务运行中 · 端口 %1").arg(server.port()));
        statusLabel->setStyleSheet("color: #34d399; font-weight: 600; font-size: 13px; background: transparent;");
    }
    else
    {
        statusLabel->setText("● 服务启动失败，请检查防火墙或端口占用");
        statusLabel->setStyleSheet("color: #f87171; font-weight: 600; font-size: 13px; background: transparent;");
    }
    refreshQr();
}

MobileDropDialog::~MobileDropDialog()
{
    server.stop();
}

void MobileDropDialog::buildUi()
{
    setStyleSheet(
        "QDialog { background: #0f141e; color: #f1f5f9; }"
        "QFrame#panelCard { background: #181f2c; border: 1px solid #2d384d; border-radius: 14px; }"
        "QFrame#qrCard { background: #ffffff; border-radius: 14px; }"
        "QLabel#sectionTitle { font-size: 14px; font-weight: 700; color: #f8fafc; background: transparent; }"
        "QLabel#hintText { font-size: 12px; color: #94a3b8; background: transparent; }"
        "QComboBox { background: #101622; color: #f8fafc; border: 1px solid #2d384d; border-radius: 8px; padding: 6px 10px; font-size: 13px; }"
        "QListWidget { background: #101622; color: #e2e8f0; border: 1px solid #263147; border-radius: 10px; padding: 6px; font-size: 12px; }"
        "QListWidget::item { padding: 6px 8px; border-radius: 6px; }"
        "QListWidget::item:selected { background: #24334d; }"
        "QPushButton { background: #232d40; color: #e2e8f0; border: 1px solid #33415c; border-radius: 8px; padding: 7px 14px; font-size: 13px; font-weight: 600; }"
        "QPushButton:hover { background: #2c384f; }"
        "QPushButton#primaryBtn { background: #3b82f6; color: #ffffff; border: none; }"
        "QPushButton#primaryBtn:hover { background: #2563eb; }");

    auto *root = new QHBoxLayout(this);
    root->setContentsMargins(18, 18, 18, 18);
    root->setSpacing(16);

    // 左侧：扫码与服务控制卡片
    auto *leftCard = new QFrame;
    leftCard->setObjectName("panelCard");
    leftCard->setFixedWidth(290);
    auto *leftLayout = new QVBoxLayout(leftCard);
    leftLayout->setContentsMargins(16, 16, 16, 16);
    leftLayout->setSpacing(10);

    auto *leftTitle = new QLabel("手机扫码互传");
    leftTitle->setObjectName("sectionTitle");
    leftLayout->addWidget(leftTitle);

    statusLabel = new QLabel("正在启动服务...");
    leftLayout->addWidget(statusLabel);

    auto *ipHint = new QLabel("选择局域网网卡 IP（手机需与电脑同 Wi-Fi）：");
    ipHint->setObjectName("hintText");
    ipHint->setWordWrap(true);
    leftLayout->addWidget(ipHint);

    ipCombo = new QComboBox;
    for (const std::string &ip : MobileDropServer::enumerateLanIPv4s())
    {
        ipCombo->addItem(QString::fromStdString(ip));
    }
    connect(ipCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) {
        refreshQr();
    });
    leftLayout->addWidget(ipCombo);

    auto *qrCard = new QFrame;
    qrCard->setObjectName("qrCard");
    qrCard->setFixedSize(232, 232);
    auto *qrLayout = new QVBoxLayout(qrCard);
    qrLayout->setContentsMargins(12, 12, 12, 12);
    qrLabel = new QLabel;
    qrLabel->setAlignment(Qt::AlignCenter);
    qrLayout->addWidget(qrLabel);

    auto *qrCenter = new QHBoxLayout;
    qrCenter->addStretch(1);
    qrCenter->addWidget(qrCard);
    qrCenter->addStretch(1);
    leftLayout->addLayout(qrCenter);

    urlLabel = new QLabel;
    urlLabel->setObjectName("hintText");
    urlLabel->setAlignment(Qt::AlignCenter);
    urlLabel->setWordWrap(true);
    urlLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    leftLayout->addWidget(urlLabel);

    auto *leftBtns = new QHBoxLayout;
    leftBtns->setSpacing(8);
    copyUrlBtn = new QPushButton("复制链接");
    copyUrlBtn->setObjectName("primaryBtn");
    copyUrlBtn->setCursor(Qt::PointingHandCursor);
    connect(copyUrlBtn, &QPushButton::clicked, this, &MobileDropDialog::onCopyUrlClicked);

    auto *openDirBtn = new QPushButton("接收目录");
    openDirBtn->setCursor(Qt::PointingHandCursor);
    connect(openDirBtn, &QPushButton::clicked, this, &MobileDropDialog::onOpenReceiveDirClicked);

    leftBtns->addWidget(copyUrlBtn);
    leftBtns->addWidget(openDirBtn);
    leftLayout->addLayout(leftBtns);
    leftLayout->addStretch(1);

    // 右侧：双向文件区
    auto *rightCol = new QVBoxLayout;
    rightCol->setSpacing(14);

    // 分享给手机
    auto *shareCard = new QFrame;
    shareCard->setObjectName("panelCard");
    auto *shareLayout = new QVBoxLayout(shareCard);
    shareLayout->setContentsMargins(14, 14, 14, 14);
    shareLayout->setSpacing(8);

    auto *shareHead = new QHBoxLayout;
    auto *shareTitle = new QLabel("分享给手机下载（支持直接拖入文件）");
    shareTitle->setObjectName("sectionTitle");
    auto *addBtn = new QPushButton("添加文件");
    addBtn->setObjectName("primaryBtn");
    addBtn->setCursor(Qt::PointingHandCursor);
    connect(addBtn, &QPushButton::clicked, this, &MobileDropDialog::onAddFilesClicked);
    auto *rmBtn = new QPushButton("移除");
    rmBtn->setCursor(Qt::PointingHandCursor);
    connect(rmBtn, &QPushButton::clicked, this, &MobileDropDialog::onRemoveSelectedShared);
    shareHead->addWidget(shareTitle);
    shareHead->addStretch(1);
    shareHead->addWidget(addBtn);
    shareHead->addWidget(rmBtn);
    shareLayout->addLayout(shareHead);

    sharedList = new QListWidget;
    sharedList->setMinimumHeight(140);
    shareLayout->addWidget(sharedList);

    // 手机发来的记录
    auto *recvCard = new QFrame;
    recvCard->setObjectName("panelCard");
    auto *recvLayout = new QVBoxLayout(recvCard);
    recvLayout->setContentsMargins(14, 14, 14, 14);
    recvLayout->setSpacing(8);

    auto *recvTitle = new QLabel("手机发来的文件与剪贴板记录");
    recvTitle->setObjectName("sectionTitle");
    recvLayout->addWidget(recvTitle);

    auto *recvHint = new QLabel("手机上传的文件会自动保存到接收目录；手机发送的文本会自动写入电脑剪贴板。");
    recvHint->setObjectName("hintText");
    recvHint->setWordWrap(true);
    recvLayout->addWidget(recvHint);

    receivedList = new QListWidget;
    receivedList->setMinimumHeight(140);
    recvLayout->addWidget(receivedList);

    rightCol->addWidget(shareCard, 1);
    rightCol->addWidget(recvCard, 1);

    root->addWidget(leftCard);
    root->addLayout(rightCol, 1);
}

void MobileDropDialog::refreshQr()
{
    if (!server.isRunning() || ipCombo == nullptr)
    {
        return;
    }
    const std::string ip = ipCombo->currentText().toStdString();
    const std::string url = server.urlForHost(ip);
    urlLabel->setText(QString::fromStdString(url));
    qrLabel->setPixmap(renderQrPixmap(url, 204));
}

void MobileDropDialog::refreshSharedList()
{
    sharedList->clear();
    for (const auto &f : server.listSharedFiles())
    {
        auto *item = new QListWidgetItem(
            QString("%1  (%2)").arg(QString::fromUtf8(f.name.c_str()), formatBytes(f.size)));
        item->setData(Qt::UserRole, static_cast<qulonglong>(f.id));
        item->setToolTip(QString::fromUtf8(f.fullPath.c_str()));
        sharedList->addItem(item);
    }
}

void MobileDropDialog::addSharedFiles(const QStringList &paths)
{
    for (const QString &p : paths)
    {
        const QFileInfo fi(p);
        if (fi.exists() && fi.isFile())
        {
            server.addSharedFile(p.toStdString());
        }
    }
    refreshSharedList();
}

void MobileDropDialog::onAddFilesClicked()
{
    const QStringList files = QFileDialog::getOpenFileNames(this, "选择要分享给手机的文件");
    if (!files.isEmpty())
    {
        addSharedFiles(files);
    }
}

void MobileDropDialog::onRemoveSelectedShared()
{
    auto *item = sharedList->currentItem();
    if (item == nullptr)
    {
        return;
    }
    const uint32_t id = static_cast<uint32_t>(item->data(Qt::UserRole).toULongLong());
    server.removeSharedFile(id);
    refreshSharedList();
}

void MobileDropDialog::onCopyUrlClicked()
{
    if (QClipboard *cb = QApplication::clipboard())
    {
        cb->setText(urlLabel->text());
    }
    copyUrlBtn->setText("已复制");
}

void MobileDropDialog::onOpenReceiveDirClicked()
{
    QDir dir(receiveDirPath);
    if (!dir.exists())
    {
        dir.mkpath(".");
    }
    QDesktopServices::openUrl(QUrl::fromLocalFile(dir.absolutePath()));
}

void MobileDropDialog::dragEnterEvent(QDragEnterEvent *event)
{
    if (event->mimeData() != nullptr && event->mimeData()->hasUrls())
    {
        event->acceptProposedAction();
        return;
    }
    QDialog::dragEnterEvent(event);
}

void MobileDropDialog::dropEvent(QDropEvent *event)
{
    if (event->mimeData() != nullptr && event->mimeData()->hasUrls())
    {
        QStringList paths;
        for (const QUrl &url : event->mimeData()->urls())
        {
            if (url.isLocalFile())
            {
                paths.append(url.toLocalFile());
            }
        }
        if (!paths.isEmpty())
        {
            addSharedFiles(paths);
            event->acceptProposedAction();
            return;
        }
    }
    QDialog::dropEvent(event);
}
