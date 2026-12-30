#pragma once
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QTcpServer>
#include <QTimer>
#include <QWidget>
#include <functional>

class QLabel;
class QAction;
class QActionGroup;
class QPushButton;

// Credentials belong to this OBS profile, independently of Creatora pairing.
class ViewerLogin final : public QWidget {
    Q_OBJECT
public:
    using Store = std::function<bool(const QString &, const QJsonObject &)>;
    ViewerLogin(bool twitch, bool chat, bool events, Store store, QWidget *parent);
    void load(const QString &key, const QJsonObject &saved, const QString &access = {});
    QString accessToken() const;
    void refresh();
    bool moderationGranted() const;
    bool canSend() const;
    bool canWarn() const;
signals:
    void changed();
private:
    bool twitch_, webYouTube_ = false;
    QString provider_, key_, state_, verifier_, redirect_;
    QStringList scopes_;
    Store store_;
    QJsonObject app_, saved_;
    QPushButton *login_, *account_;
    QAction *revoke_ = nullptr;
    QActionGroup *access_ = nullptr;
    QLabel *message_;
    QNetworkAccessManager network_;
    QTcpServer listener_;
    QTimer timeout_, renew_;
    int generation_ = 0;
    bool busy_ = false, blocked_ = false;
    QStringList requestedScopes(bool moderate) const;
    bool moderating_ = false;
    bool writing_ = false;
    bool raiding_ = false;
    void begin(bool moderate = false, bool write = false, bool raid = false);
    void acceptCallback();
    void exchange(const QString &code);
    void finish(const QString &message);
    void schedule();
    void forgetLogin(const QString &message);
};
