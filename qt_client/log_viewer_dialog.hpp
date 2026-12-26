#pragma once

#include <QDialog>

class QCheckBox;
class QLabel;
class QPlainTextEdit;

class LogViewerDialog : public QDialog
{
    Q_OBJECT

public:
    explicit LogViewerDialog(QWidget *parent = nullptr);

private:
    void reloadLogs();

    QLabel *summaryLabel = nullptr;
    QCheckBox *errorsOnlyCheck = nullptr;
    QPlainTextEdit *logEdit = nullptr;
};
