#include "log_viewer_dialog.hpp"
#include "client_log_store.hpp"

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QDesktopServices>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QTextCursor>
#include <QPushButton>
#include <QUrl>
#include <QVBoxLayout>

LogViewerDialog::LogViewerDialog(QWidget *parent)
    : QDialog(parent)
{
    setWindowTitle(QStringLiteral("运行日志 - RemoteControl"));
    resize(780, 520);
    setMinimumSize(620, 400);
    setStyleSheet(
        "QDialog { background: #121722; color: #e2e8f0; }"
        "QLabel#titleLbl { font-size: 18px; font-weight: 800; color: #f8fafc; }"
        "QLabel#metaLbl { font-size: 12px; color: #94a3b8; }"
        "QCheckBox { font-size: 12.5px; color: #cbd5e1; spacing: 6px; }"
        "QPlainTextEdit { background: #0b0f17; color: #cbd5e1; border: 1px solid #243047; border-radius: 10px; "
        "padding: 10px; font-family: 'Cascadia Mono', 'Consolas', monospace; font-size: 12px; }"
        "QPushButton { background: #1e2638; color: #e2e8f0; border: 1px solid #2f3b52; border-radius: 8px; "
        "padding: 7px 14px; font-size: 12.5px; font-weight: 600; }"
        "QPushButton:hover { background: #29344c; }"
        "QPushButton#primaryBtn { background: #2563eb; border: none; color: #ffffff; }"
        "QPushButton#primaryBtn:hover { background: #3b82f6; }"
        "QPushButton#dangerBtn { background: #3f1d24; border: 1px solid #7f1d1d; color: #fca5a5; }"
        "QPushButton#dangerBtn:hover { background: #5c232d; }");

    auto *lay = new QVBoxLayout(this);
    lay->setContentsMargins(20, 18, 20, 18);
    lay->setSpacing(12);

    auto *headRow = new QHBoxLayout;
    auto *titleLbl = new QLabel(QStringLiteral("运行日志"));
    titleLbl->setObjectName("titleLbl");
    headRow->addWidget(titleLbl);
    headRow->addStretch(1);

    errorsOnlyCheck = new QCheckBox(QStringLiteral("仅显示警告与错误"));
    connect(errorsOnlyCheck, &QCheckBox::toggled, this, [this]() { reloadLogs(); });
    headRow->addWidget(errorsOnlyCheck);
    lay->addLayout(headRow);

    summaryLabel = new QLabel;
    summaryLabel->setObjectName("metaLbl");
    summaryLabel->setWordWrap(true);
    lay->addWidget(summaryLabel);

    logEdit = new QPlainTextEdit;
    logEdit->setReadOnly(true);
    logEdit->setLineWrapMode(QPlainTextEdit::NoWrap);
    lay->addWidget(logEdit, 1);

    auto *btnRow = new QHBoxLayout;
    btnRow->setSpacing(10);

    auto *refreshBtn = new QPushButton(QStringLiteral("刷新"));
    refreshBtn->setCursor(Qt::PointingHandCursor);
    connect(refreshBtn, &QPushButton::clicked, this, &LogViewerDialog::reloadLogs);

    auto *openDirBtn = new QPushButton(QStringLiteral("打开日志目录"));
    openDirBtn->setCursor(Qt::PointingHandCursor);
    connect(openDirBtn, &QPushButton::clicked, this, [this]() {
        const QFileInfo fi(ClientLogStore::instance().logFilePath());
        QDesktopServices::openUrl(QUrl::fromLocalFile(fi.absolutePath()));
    });

    auto *clearBtn = new QPushButton(QStringLiteral("清空日志"));
    clearBtn->setObjectName("dangerBtn");
    clearBtn->setCursor(Qt::PointingHandCursor);
    connect(clearBtn, &QPushButton::clicked, this, [this]() {
        if (QMessageBox::question(this, QStringLiteral("清空日志"), QStringLiteral("确定清空本地保存的运行日志吗？")) ==
            QMessageBox::Yes)
        {
            ClientLogStore::instance().clear();
            ClientLogStore::instance().info(QStringLiteral("Log"), QStringLiteral("用户手动清空了桌面端日志"));
            reloadLogs();
        }
    });

    auto *copyBtn = new QPushButton(QStringLiteral("复制全部日志"));
    copyBtn->setObjectName("primaryBtn");
    copyBtn->setCursor(Qt::PointingHandCursor);
    connect(copyBtn, &QPushButton::clicked, this, [this, copyBtn]() {
        const QString text = ClientLogStore::instance().exportText(errorsOnlyCheck->isChecked());
        if (QClipboard *cb = QApplication::clipboard())
        {
            cb->setText(text);
        }
        copyBtn->setText(QStringLiteral("✓ 已复制"));
    });

    auto *closeBtn = new QPushButton(QStringLiteral("关闭"));
    closeBtn->setCursor(Qt::PointingHandCursor);
    connect(closeBtn, &QPushButton::clicked, this, &QDialog::accept);

    btnRow->addWidget(refreshBtn);
    btnRow->addWidget(openDirBtn);
    btnRow->addWidget(clearBtn);
    btnRow->addStretch(1);
    btnRow->addWidget(copyBtn);
    btnRow->addWidget(closeBtn);
    lay->addLayout(btnRow);

    reloadLogs();
}

void LogViewerDialog::reloadLogs()
{
    auto &store = ClientLogStore::instance();
    const bool errOnly = errorsOnlyCheck->isChecked();
    const QString text = store.exportText(errOnly);
    summaryLabel->setText(QStringLiteral("共 %1 条记录 · 错误 %2 条 · 日志文件：%3（敏感口令已自动脱敏）")
                              .arg(store.totalCount())
                              .arg(store.errorCount())
                              .arg(store.logFilePath()));
    logEdit->setPlainText(text.isEmpty() ? QStringLiteral("（暂无符合条件的运行日志）") : text);
    QTextCursor c = logEdit->textCursor();
    c.movePosition(QTextCursor::End);
    logEdit->setTextCursor(c);
}
