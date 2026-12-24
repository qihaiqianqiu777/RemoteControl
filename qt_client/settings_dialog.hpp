#pragma once

#include "config.hpp"

#include <QDialog>

class QCheckBox;
class QLineEdit;
class QSpinBox;

// 右上角设置弹窗：图形化编辑常用配置并写回 config.ini。
class SettingsDialog : public QDialog
{
    Q_OBJECT

public:
    explicit SettingsDialog(const AppConfig &current, QWidget *parent = nullptr);

    AppConfig updatedConfig() const { return resultConfig; }

private:
    void buildUi();
    void onBrowseReceiveDir();
    void onSaveClicked();

    AppConfig resultConfig;
    QSpinBox *portSpin = nullptr;
    QSpinBox *fpsSpin = nullptr;
    QSpinBox *bitrateSpin = nullptr;
    QLineEdit *receiveDirEdit = nullptr;
    QCheckBox *hwEncodeCheck = nullptr;
    QCheckBox *tlsCheck = nullptr;
};
