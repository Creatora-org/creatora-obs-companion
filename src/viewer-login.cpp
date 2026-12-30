#include "viewer-login.hpp"
#include "twitch-raid.hpp"
#include <QActionGroup>
#include <QMenu>
#include <QMessageBox>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDesktopServices>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QNetworkReply>
#include <QPushButton>
#include <QRandomGenerator>
#include <QTcpSocket>
#include <QUrlQuery>
#include <QVBoxLayout>

namespace {
QString nonce()
{
    quint32 words[8]{};
    QRandomGenerator::system()->fillRange(words, 8);
    return QString::fromLatin1(QByteArray(reinterpret_cast<const char *>(words), sizeof(words))
        .toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals));
}

QByteArray form(const QMap<QString, QString> &fields)
{
    QByteArray result;
    for (auto it = fields.cbegin(); it != fields.cend(); ++it) {
        if (!result.isEmpty()) result += '&';
        result += QUrl::toPercentEncoding(it.key()) + "=" + QUrl::toPercentEncoding(it.value());
    }
    return result;
}
}

ViewerLogin::ViewerLogin(bool twitch, bool chat, bool events, Store store, QWidget *parent)
    : QWidget(parent), twitch_(twitch), provider_(twitch ? "Twitch" : "YouTube"), store_(std::move(store))
{
    if (twitch) {
        app_.insert("client_id", "59aovwtb29wwelsvqq0o3gqhpegp2i");
        if (chat) scopes_ << "user:read:chat";
        if (events) scopes_ << "moderator:read:followers" << "channel:read:subscriptions"
                            << "bits:read" << "channel:read:redemptions";
    } else {
#ifdef CREATORA_YOUTUBE_DESKTOP_ID
        app_.insert("client_id", QStringLiteral(CREATORA_YOUTUBE_DESKTOP_ID));
        app_.insert("client_secret", QStringLiteral(CREATORA_YOUTUBE_DESKTOP_SECRET));
#else
        webYouTube_ = true;
        app_.insert("client_id", "creatora-youtube-web-v1");
#endif
        scopes_ << "https://www.googleapis.com/auth/youtube.readonly";
    }

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    auto *buttons = new QHBoxLayout;
    layout->addLayout(buttons);
    login_ = new QPushButton(this);
    account_ = new QPushButton(webYouTube_ ? "Account" : "Sign out", this);
    buttons->addWidget(login_, 4);
    if (chat) {
        auto *mod = new QPushButton("Chat access", this);
        mod->setAccessibleName(provider_ + " chat access");
        auto *menu = new QMenu(mod);
        access_ = new QActionGroup(menu);
        auto option = [&](const QString &id, const QString &label, bool moderate, bool write, bool raid = false) {
            auto *action = menu->addAction(label);
            access_->addAction(action);
            action->setCheckable(true);
            action->setData(id);
            QString summary = write ? "Chat" : "Read only";
            if (moderate) summary += " + moderation";
            if (raid) summary += " + raids";
            connect(action, &QAction::toggled, mod, [mod, label, summary](bool checked) {
                if (!checked) return;
                mod->setText(summary);
                mod->setToolTip("Chat access · " + label);
            });
            connect(action, &QAction::triggered, this, [this, id, moderate, write, raid] {
                if (key_.isEmpty() || busy_) return;
                if (!store_(key_ + "-Access", {{"mode", id}}))
                    QMessageBox::warning(this, "Chat access", "Could not save this permission choice.");
                begin(moderate, write, raid);
            });
        };
        option("read", "Read only", false, false);
        if (twitch) option("write", "Send messages", false, true);
        option("moderate", "Send messages and moderate", true, true);
        if (twitch) {
            option("raid", "Send messages and raid", false, true, true);
            option("moderate-raid", "Send messages, moderate and raid", true, true, true);
        }
        mod->setMenu(menu);
        buttons->addWidget(mod, 5);
    }
    buttons->addWidget(account_, 3);
    message_ = new QLabel(this);
    message_->setTextFormat(Qt::PlainText);
    message_->setWordWrap(true);
    layout->addWidget(message_);
    timeout_.setSingleShot(true);
    renew_.setSingleShot(true);
    connect(&timeout_, &QTimer::timeout, this, [this] { finish("Sign-in timed out. Try again."); });
    connect(&renew_, &QTimer::timeout, this, &ViewerLogin::refresh);
    connect(&listener_, &QTcpServer::newConnection, this, &ViewerLogin::acceptCallback);
    connect(login_, &QPushButton::clicked, this, [this] {
        if (listener_.isListening()) { finish("Sign-in canceled."); return; }
        if (busy_ || app_.isEmpty()) return;
        if (access_ && access_->checkedAction()) access_->checkedAction()->trigger();
        else begin();
    });
    auto signOut = [this] { forgetLogin("Signed out on this profile."); };
    if (!webYouTube_) {
        connect(account_, &QPushButton::clicked, this, signOut);
    } else {
        auto *menu = new QMenu(account_);
        account_->setMenu(menu);
        menu->addAction("Sign out", this, signOut);
        menu->addSeparator();
        revoke_ = menu->addAction("Revoke YouTube access");
        connect(revoke_, &QAction::triggered, this, [this] {
            const int run = generation_;
            if (QMessageBox::question(this, "Revoke YouTube access",
                    "Revoke Creatora’s Google permissions for this account, including other profiles? "
                    "This removes the saved login here. Delete dashboard data separately in Creatora.",
                    QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes ||
                generation_ != run || busy_) return;
            busy_ = true;
            if (access_) access_->setEnabled(false);
            renew_.stop();
            login_->setEnabled(false);
            account_->setEnabled(false);
            revoke_->setEnabled(false);
            QNetworkRequest request(QUrl("https://creatora.org/api/obs-companion/v1/youtube/token"));
            request.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
            request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
            request.setTransferTimeout(15000);
            const QJsonObject grant{{"grant_type", "revoke"}, {"refresh_token", saved_["refresh"].toString()}};
            auto *reply = network_.post(request, QJsonDocument(grant).toJson(QJsonDocument::Compact));
            connect(reply, &QNetworkReply::finished, this, [this, reply, run] {
                reply->deleteLater();
                if (generation_ != run) return;
                if (reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() == 204)
                    forgetLogin("Google access revoked.");
                else finish("Revocation not confirmed. Retry or remove Creatora in Google Account → Connections.");
            });
        });
    }
    setEnabled(false);
}

void ViewerLogin::forgetLogin(const QString &message)
{
    if (!store_(key_, {})) {
        blocked_ = true;
        finish("Could not erase the saved login. Retry Sign out.");
        emit changed();
        return;
    }
    saved_ = {};
    blocked_ = false;
    finish(message);
    emit changed();
}

bool ViewerLogin::canSend() const
{
    return twitch_ ? saved_["scopes"].toArray().contains("user:write:chat") : moderationGranted();
}

bool ViewerLogin::canWarn() const
{
    return saved_["scopes"].toArray().contains("moderator:manage:warnings");
}

bool ViewerLogin::moderationGranted() const
{
    const auto granted = saved_["scopes"].toArray();
    return twitch_ ? granted.contains("moderator:manage:chat_messages") && granted.contains("moderator:manage:banned_users")
                   : granted.contains("https://www.googleapis.com/auth/youtube.force-ssl");
}

void ViewerLogin::load(const QString &key, const QJsonObject &saved, const QString &access)
{
    key_ = key;
    saved_ = saved;
    if (access_) {
        const auto defaultMode = twitch_ ? "moderate-raid" : "moderate";
        for (auto *action : access_->actions())
            if (action->data().toString() == defaultMode) action->setChecked(true);
        for (auto *action : access_->actions())
            if (action->data().toString() == access) action->setChecked(true);
    }
    blocked_ = false;
    setEnabled(!key.isEmpty() && !app_.isEmpty());
    const auto granted = saved["scopes"].toArray();
    if (webYouTube_ && granted.size() != 1) blocked_ = true;
    for (const auto &scope : scopes_)
        if (!granted.contains(scope) && (twitch_ || !moderationGranted())) blocked_ = true;
    if (app_.isEmpty() || saved["client_id"] != app_["client_id"]) blocked_ = true;
    finish(!saved_.isEmpty() && blocked_ ? "Sign in again to authorize the enabled features." : QString());
}

QString ViewerLogin::accessToken() const
{
    if (blocked_ || saved_["expires"].toInteger() <= QDateTime::currentSecsSinceEpoch()) return {};
    return saved_["access"].toString();
}

void ViewerLogin::schedule()
{
    renew_.stop();
    if (blocked_ || saved_.isEmpty() || key_.isEmpty()) return;
    const auto remaining = saved_["expires"].toInteger() - QDateTime::currentSecsSinceEpoch();
    renew_.start(int(qBound(0LL, remaining - qMin(120LL, remaining / 2), 86400LL)) * 1000);
}

void ViewerLogin::finish(const QString &message)
{
    ++generation_;
    timeout_.stop();
    listener_.close();
    state_.clear();
    verifier_.clear();
    busy_ = false;
    if (access_) access_->setEnabled(true);
    login_->setEnabled(true);
    login_->setText(saved_.isEmpty() ? "Sign in with " + provider_ : "Reconnect " + provider_);
    account_->setVisible(!saved_.isEmpty());
    account_->setEnabled(true);
    if (revoke_) {
        revoke_->setVisible(!saved_.isEmpty() && saved_["client_id"] == app_["client_id"]);
        revoke_->setEnabled(true);
    }
    message_->setText(message);
    message_->setVisible(!message.isEmpty());
    schedule();
}

QStringList ViewerLogin::requestedScopes(bool moderate) const
{
    if (!moderate) return scopes_;
    if (!twitch_) return {"https://www.googleapis.com/auth/youtube.force-ssl"};
    return scopes_ + QStringList{"moderator:manage:chat_messages", "moderator:manage:banned_users"};
}

void ViewerLogin::begin(bool moderate, bool write, bool raid)
{
    if (key_.isEmpty() || busy_) return;
    moderating_ = moderate;
    writing_ = write;
    raiding_ = raid;
    auto requested = requestedScopes(moderate);
    if (twitch_ && raid) requested << TwitchRaid::scope;
    if (twitch_ && write) requested << "user:write:chat";
    if (twitch_ && moderate) requested << "moderator:manage:warnings";
    if (!listener_.listen(QHostAddress::LocalHost, twitch_ ? 17563 : webYouTube_ ? 17564 : 0)) {
        finish("Cannot open the local sign-in callback. Close other pending sign-ins and retry.");
        return;
    }
    busy_ = true;
    if (access_) access_->setEnabled(false);
    renew_.stop();
    state_ = nonce();
    verifier_ = nonce();
    redirect_ = twitch_ ? "http://localhost:17563/twitch"
                        : QString("http://127.0.0.1:%1/").arg(listener_.serverPort());
    const auto challenge = QCryptographicHash::hash(verifier_.toLatin1(), QCryptographicHash::Sha256)
        .toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals);
    QMap<QString, QString> params{{"client_id", app_["client_id"].toString()}, {"response_type", "code"},
        {"scope", requested.join(' ')}, {"redirect_uri", redirect_}, {"state", state_},
        {"code_challenge", QString::fromLatin1(challenge)}, {"code_challenge_method", "S256"}};
    if (twitch_) params.insert("force_verify", "true");
    else {
        params.insert("access_type", "offline");
        params.insert("prompt", "consent select_account");
    }
    QByteArray endpoint = twitch_ ? "https://id.twitch.tv/oauth2/authorize?" : "https://accounts.google.com/o/oauth2/v2/auth?";
    if (webYouTube_) {
        endpoint = "https://creatora.org/api/obs-companion/v1/youtube/start?";
        params = {{"state", state_}, {"challenge", QString::fromLatin1(challenge)}};
        if (moderate) params.insert("moderate", "1");
    }
    account_->setEnabled(false);
    if (revoke_) revoke_->setEnabled(false);
    login_->setText("Cancel sign-in");
    message_->setText("Complete " + provider_ + " sign-in in your browser.");
    message_->show();
    timeout_.start(300000);
    if (!QDesktopServices::openUrl(QUrl::fromEncoded(endpoint + form(params)))) finish("Could not open your browser.");
}

void ViewerLogin::acceptCallback()
{
    while (auto *socket = listener_.nextPendingConnection()) {
        socket->setReadBufferSize(16384);
        connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
        QTimer::singleShot(10000, socket, &QTcpSocket::abort);
        connect(socket, &QTcpSocket::readyRead, this, [this, socket, run = generation_] {
            if (run != generation_ || !listener_.isListening()) { socket->abort(); return; }
            const auto buffer = socket->peek(16384);
            if (!buffer.contains("\r\n\r\n")) return;
            socket->readAll();
            const auto lines = buffer.split('\n');
            const auto first = lines.first().trimmed().split(' ');
            const auto expected = QUrl(redirect_);
            const auto url = QUrl::fromEncoded(first.value(1), QUrl::StrictMode);
            const QUrlQuery query(url);
            int hosts = 0;
            for (const auto &line : lines) {
                if (!line.toLower().startsWith("host:")) continue;
                if (line.mid(5).trimmed().toLower() != expected.authority().toLatin1()) { hosts = -1; break; }
                ++hosts;
            }
            const bool valid = hosts == 1 && first.value(0) == "GET" && url.isRelative() && url.authority().isEmpty() &&
                url.path() == expected.path() && query.allQueryItemValues("state") == QStringList{state_} &&
                query.allQueryItemValues("code").size() <= 1;
            const auto code = query.queryItemValue("code", QUrl::FullyDecoded);
            const bool accepted = valid && !code.isEmpty() && !query.hasQueryItem("error");
            socket->write(accepted ? "HTTP/1.1 200 OK\r\n" : "HTTP/1.1 400 Bad Request\r\n");
            socket->write("Content-Type: text/plain; charset=utf-8\r\nCache-Control: no-store\r\n"
                          "Referrer-Policy: no-referrer\r\nConnection: close\r\n\r\n");
            socket->write(accepted ? "Return to Creatora Companion in OBS to check sign-in. You may close this tab."
                                   : "Sign-in was not completed. Return to OBS.");
            socket->disconnectFromHost();
            if (!valid) return;
            listener_.close();
            timeout_.stop();
            if (!accepted) { finish("Authorization canceled. Your previous login was kept."); return; }
            exchange(code);
        });
    }
}

void ViewerLogin::refresh()
{
    if (busy_ || blocked_ || key_.isEmpty() || saved_.isEmpty()) return;
    exchange({});
}

void ViewerLogin::exchange(const QString &code)
{
    const bool renewing = code.isEmpty();
    const int run = generation_;
    busy_ = true;
    if (access_) access_->setEnabled(false);
    renew_.stop();
    login_->setEnabled(false);
    account_->setEnabled(false);
    if (revoke_) revoke_->setEnabled(false);
    QMap<QString, QString> fields{{"client_id", app_["client_id"].toString()}};
    if (!twitch_ && !webYouTube_) fields.insert("client_secret", app_["client_secret"].toString());
    if (renewing) {
        fields.insert("grant_type", "refresh_token");
        fields.insert("refresh_token", saved_["refresh"].toString());
    } else {
        fields.insert("grant_type", "authorization_code");
        fields.insert("code", code);
        fields.insert("code_verifier", verifier_);
        fields.insert("redirect_uri", redirect_);
    }
    QNetworkRequest request(QUrl(webYouTube_ ? "https://creatora.org/api/obs-companion/v1/youtube/token" :
                                twitch_ ? "https://id.twitch.tv/oauth2/token" : "https://oauth2.googleapis.com/token"));
    request.setHeader(QNetworkRequest::ContentTypeHeader, webYouTube_ ? "application/json" : "application/x-www-form-urlencoded");
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    request.setTransferTimeout(20000);
    QByteArray body;
    if (webYouTube_) {
        fields.remove("client_id");
        fields.remove("redirect_uri");
        QJsonObject payload;
        for (auto it = fields.cbegin(); it != fields.cend(); ++it) payload.insert(it.key(), it.value());
        body = QJsonDocument(payload).toJson(QJsonDocument::Compact);
    } else body = form(fields);
    auto *reply = network_.post(request, body);
    connect(reply, &QNetworkReply::finished, this, [this, reply, run, renewing] {
        reply->deleteLater();
        if (generation_ != run) return;
        const int http = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const auto data = QJsonDocument::fromJson(reply->readAll()).object();
        if (http != 200) {
            if (webYouTube_ && renewing && http == 400 && data["expired"].toBool()) {
                forgetLogin("Google access expired or was revoked. Sign in again.");
                return;
            }
            const bool retry = renewing && (!http || http == 429 || http >= 500);
            if (renewing && !retry) blocked_ = true;
            QString reason = provider_ + " authorization failed (HTTP " + QString::number(http) + ").";
            const auto error = data["message"].toString().toLower();
            if (!http) reason = "Cannot reach the sign-in service. Check your network.";
            else if (twitch_ && (error.contains("client secret") || error.contains("client_secret")))
                reason = "Twitch requires a confidential client secret. Creatora needs a Public desktop app ID.";
            else if (twitch_ && error.contains("redirect")) reason = "Twitch rejected the registered callback URL.";
            else if (webYouTube_ && (http == 404 || http == 503)) reason = "YouTube sign-in is unavailable on Creatora.";
            finish(retry ? "Refresh unavailable. Retrying in one minute." : reason);
            if (retry) renew_.start(60000);
            emit changed();
            return;
        }
        auto granted = data["scope"].toArray();
        if (data["scope"].isString())
            granted = QJsonArray::fromStringList(data["scope"].toString().split(' ', Qt::SkipEmptyParts));
        if (renewing && !data.contains("scope")) granted = saved_["scopes"].toArray();
        const auto refreshToken = data["refresh_token"].toString(renewing ? saved_["refresh"].toString() : QString());
        const auto token = data["access_token"].toString();
        const int lifetime = data["expires_in"].toInt();
        QStringList missing;
        auto expected = requestedScopes(renewing ? moderationGranted() : moderating_);
        if (twitch_ && (renewing ? saved_["scopes"].toArray().contains(TwitchRaid::scope) : raiding_))
            expected << TwitchRaid::scope;
        if (twitch_ && (renewing ? canSend() : writing_)) expected << "user:write:chat";
        if (twitch_ && (renewing ? canWarn() : moderating_)) expected << "moderator:manage:warnings";
        for (const auto &scope : expected) if (!granted.contains(scope)) missing << scope;
        if (refreshToken.isEmpty() || token.isEmpty() || lifetime <= 0 || !missing.isEmpty()) {
            if (renewing) blocked_ = true;
            finish(missing.isEmpty() ? "No renewable login returned. Sign in again."
                                     : "Sign in again and allow " + missing.join(", "));
            emit changed();
            return;
        }
        saved_ = {{"client_id", app_["client_id"]}, {"access", token}, {"refresh", refreshToken},
                  {"scopes", granted}, {"expires", QDateTime::currentSecsSinceEpoch() + lifetime}};
        blocked_ = false;
        const bool persisted = store_(key_, saved_);
        finish(persisted ? QString() : "Encrypted save failed. This login is temporary.");
        emit changed();
    });
}
