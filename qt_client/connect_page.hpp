#pragma once

#include "config.hpp"
#include "recent_store.hpp"

#include <QWidget>

class QCheckBox;
class QLabel;
class QLineEdit;
class QRadioButton;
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
    std::string error;
};

class ConnectPage : public QWidget
{
    Q_OBJECT

public:
    explicit ConnectPage(const AppConfig &seed, QWidget *parent = nullptr);

    ConnectRequest readForm() const;
    void setError(const QString &text);
    // 成功连上之后调用。写入的结构里没有密钥。
    void rememberSuccessful(const ConnectRequest &used);

signals:
    void submitRequested();

private:
    void setMode(bool direct);
    void reloadRecent();
    void applyRecent(const RecentTarget &item);

    QRadioButton *directRadio = nullptr;
    QRadioButton *relayRadio = nullptr;
    QWidget *directFields = nullptr;
    QWidget *relayFields = nullptr;
    QWidget *tlsFields = nullptr;
    QLineEdit *hostEdit = nullptr;
    QSpinBox *portSpin = nullptr;
    QLineEdit *secretEdit = nullptr;
    QLineEdit *relayHostEdit = nullptr;
    QSpinBox *relayPortSpin = nullptr;
    QLineEdit *roomEdit = nullptr;
    QCheckBox *tlsCheck = nullptr;
    QLineEdit *caEdit = nullptr;
    QLabel *formError = nullptr;
    QWidget *recentBox = nullptr;
    QVBoxLayout *recentLayout = nullptr;
    std::string storePath;
};
