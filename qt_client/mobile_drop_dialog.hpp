#pragma once

#include "mobile_drop_server.hpp"

#include <QDialog>
#include <QDragEnterEvent>
#include <QDropEvent>

class QComboBox;
class QLabel;
class QListWidget;
class QPushButton;

// 手机扫码互传弹窗：局域网免装 App，支持手机 <-> 电脑双向传文件与文本/剪贴板。
class MobileDropDialog : public QDialog
{
    Q_OBJECT

public:
    explicit MobileDropDialog(const QString &receiveDir, QWidget *parent = nullptr);
    ~MobileDropDialog() override;

protected:
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dropEvent(QDropEvent *event) override;

private:
    void buildUi();
    void refreshQr();
    void refreshSharedList();
    void addSharedFiles(const QStringList &paths);
    void onAddFilesClicked();
    void onRemoveSelectedShared();
    void onCopyUrlClicked();
    void onOpenReceiveDirClicked();

    QString receiveDirPath;
    MobileDropServer server;

    QComboBox *ipCombo = nullptr;
    QLabel *statusLabel = nullptr;
    QLabel *qrLabel = nullptr;
    QLabel *urlLabel = nullptr;
    QPushButton *copyUrlBtn = nullptr;
    QListWidget *sharedList = nullptr;
    QListWidget *receivedList = nullptr;
};
