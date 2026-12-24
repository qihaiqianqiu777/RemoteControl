#pragma once

#include "config.hpp"
#include "recent_store.hpp"

#include <QWidget>

class QCheckBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QSpinBox;
class QVBoxLayout;

// 连接页。用户填地址和密钥，下面是最近连接。
// 最近连接只回填地址，不回填密钥。
struct ConnectRequest
{
    bool useRelay = false;
    std::string host;
    unsigned short port = 9999;
    std::string relayHost;
    unsigned short relayPort = 9999;
    std::string room;
    std::string secret;
    bool useTls = false;
    std::string tlsCa;
    bool saveDevice = true;
    std::string deviceAlias;
    std::string error;
};

class ConnectPage : public QWidget
{
    Q_OBJECT

public:
    explicit ConnectPage(const AppConfig &seed, QWidget *parent = nullptr);

    ConnectRequest readForm() const;
    void setError(const QString &text);
    void focusSecret();
    // 成功连上之后调用。写入的结构里没有密钥。
    void rememberSuccessful(const ConnectRequest &used);
    void applyRecentTarget(const RecentTarget &item);
    bool applyPairingUri(const QString &uri);

signals:
    void submitRequested();
    void backRequested();

private:
    void setMode(bool direct);
    void reloadRecent();
    void applyRecent(const RecentTarget &item);

    bool directMode = true;
    QPushButton *directTab = nullptr;
    QPushButton *relayTab = nullptr;
    QWidget *directFields = nullptr;
    QWidget *relayFields = nullptr;
    QWidget *tlsFields = nullptr;
    QLineEdit *hostEdit = nullptr;
    QSpinBox *portSpin = nullptr;
    QLineEdit *secretEdit = nullptr;
    QPushButton *toggleSecretBtn = nullptr;
    QLineEdit *relayHostEdit = nullptr;
    QSpinBox *relayPortSpin = nullptr;
    QLineEdit *roomEdit = nullptr;
    QCheckBox *saveDeviceCheck = nullptr;
    QLineEdit *aliasEdit = nullptr;
    QCheckBox *tlsCheck = nullptr;
    QLineEdit *caEdit = nullptr;
    QPushButton *browseCaBtn = nullptr;
    QLabel *formError = nullptr;
    QWidget *recentBox = nullptr;
    QVBoxLayout *recentLayout = nullptr;
    std::string storePath;
};
