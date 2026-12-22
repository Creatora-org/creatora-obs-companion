#include "live-viewer.hpp"
#include <QDateTime>
#include <QCryptographicHash>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QQueue>
#include <QRegularExpression>
#include <QTimer>
#include <QUrlQuery>
#include <QWebSocket>
#include <functional>

namespace {
using Json = QJsonObject;
using Result = std::function<void(int, const Json &)>;
using Status = std::function<void(const QString &)>;

class Session : public QObject {
protected:
    LiveViewer *viewer;
    bool chat, events;
    QString token;
    Status status;
    QNetworkAccessManager network;
    QQueue<QString> seen;

    bool duplicate(const QString &id)
    {
        if (id.isEmpty() || seen.contains(id)) return true;
        seen.enqueue(id);
        if (seen.size() > 600) seen.dequeue();
        return false;
    }

    void request(QNetworkRequest req, Result done, const Json &body = {})
    {
        req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
        req.setTransferTimeout(15000);
        if (!token.isEmpty()) req.setRawHeader("Authorization", "Bearer " + token.toUtf8());
        req.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
        auto *reply = body.isEmpty() ? network.get(req) : network.post(req, QJsonDocument(body).toJson(QJsonDocument::Compact));
        connect(reply, &QNetworkReply::finished, this, [this, reply, done] {
            reply->deleteLater();
            const auto code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            if (code == 401 && !token.isEmpty()) emit viewer->unauthorized(reply->url().host() != "www.googleapis.com");
            const auto doc = QJsonDocument::fromJson(reply->readAll());
            done(code >= 200 && code < 300 && !doc.isObject() ? 0 : code, doc.object());
        });
    }
public:
    Session(LiveViewer *parent, bool c, bool e, const QString &t, Status s)
        : QObject(parent), viewer(parent), chat(c), events(e), token(t), status(s) {}
};

class Twitch final : public Session {
    QWebSocket socket, irc;
    QTimer watchdog, retry, revalidate;
    QString user, client, login;
    QJsonArray scopes;
    int generation = 0, pending = 0, backoff = 3000;
    bool canChat = false, legacyChat = false, joined = false;
    QString eventStatus;
    QStringList missing, rejected;

    void selectChat()
    {
        if (!chat) return;
        const bool native = canChat || legacyChat;
        const QString url = !native && QRegularExpression("^[a-zA-Z0-9_]{1,25}$").match(login).hasMatch()
            ? "https://www.twitch.tv/popout/" + login + "/chat?darkpopout" : QString();
        emit viewer->chatSource("Twitch", url, native);
    }

    void report()
    {
        QString text = login;
        if (chat) {
            if (legacyChat) text += joined ? " · chat live" : " · IRC connecting";
            else text += canChat ? " · chat live" : " · Twitch chat panel";
        }
        status(text + eventStatus);
    }

    void receiveIrc(const QString &packet)
    {
        for (const auto &line : packet.split("\r\n", Qt::SkipEmptyParts)) {
            if (line.startsWith("PING ")) {
                irc.sendTextMessage("PONG " + line.mid(5) + "\r\n");
            } else if (line.startsWith(":tmi.twitch.tv 001 ")) {
                irc.sendTextMessage("JOIN #" + login + "\r\n");
                joined = true;
                report();
            } else if (line.startsWith(":tmi.twitch.tv NOTICE * :") || line.startsWith(":tmi.twitch.tv RECONNECT")) {
                reset("IRC login unavailable");
                return;
            } else {
                const auto prefix = " PRIVMSG #" + login + " :";
                const auto start = line.indexOf(prefix);
                const auto endName = line.indexOf('!');
                if (line.startsWith(':') && start > endName && endName > 1)
                    emit viewer->item(true, "Twitch", QDateTime::currentDateTimeUtc().toString(Qt::ISODate),
                                      line.mid(1, endName - 1) + ": " + line.mid(start + prefix.size()));
            }
        }
    }

    void reset(const QString &why)
    {
        if (retry.isActive()) return;
        ++generation;
        watchdog.stop();
        revalidate.stop();
        retry.start(backoff);
        backoff = qMin(120000, backoff * 2);
        socket.abort();
        irc.abort();
        joined = false;
        status(why + " · retrying");
    }

    void validate()
    {
        const int run = generation;
        request(QNetworkRequest(QUrl("https://id.twitch.tv/oauth2/validate")), [this, run](int code, const Json &data) {
            if (generation != run) return;
            if (code != 200 || data["user_id"].toString().isEmpty() || data["client_id"].toString().isEmpty()) {
                reset(code == 401 ? "Refresh your Twitch login" : "Validation unavailable");
                return;
            }
            if (socket.state() == QAbstractSocket::ConnectedState || joined) return;
            user = data["user_id"].toString();
            login = data["login"].toString();
            client = data["client_id"].toString();
            scopes = data["scopes"].toArray();
            missing.clear();
            if (events) {
                if (!scopes.contains("moderator:read:followers")) missing << "Follows (moderator:read:followers)";
                if (!scopes.contains("channel:read:subscriptions")) missing << "Subscriptions (channel:read:subscriptions)";
                if (!scopes.contains("bits:read")) missing << "Cheers (bits:read)";
                if (!scopes.contains("channel:read:redemptions") && !scopes.contains("channel:manage:redemptions"))
                    missing << "Channel points (channel:read:redemptions)";
            }
            emit viewer->twitchPermissions(missing);
            canChat = chat && scopes.contains("user:read:chat");
            legacyChat = chat && !canChat && scopes.contains("chat:read");
            selectChat();
            if (legacyChat) {
                irc.open(QUrl("wss://irc-ws.chat.twitch.tv:443"));
                revalidate.start(55 * 60000);
                QTimer::singleShot(20000, this, [this, run] {
                    if (run == generation && !joined) reset("IRC connection timed out");
                });
                if (!events) return;
            }
            if (!events && !canChat) {
                report();
                return;
            }
            watchdog.start(25000);
            socket.open(QUrl("wss://eventsub.wss.twitch.tv/ws"));
        });
    }

    void subscribe(const QString &session)
    {
        pending = 0;
        rejected.clear();
        eventStatus.clear();
        const Json broadcaster{{"broadcaster_user_id", user}};
        auto add = [this, session](const QString &type, const Json &condition, const QString &version = "1") {
            ++pending;
            QNetworkRequest req(QUrl("https://api.twitch.tv/helix/eventsub/subscriptions"));
            req.setRawHeader("Client-Id", client.toUtf8());
            const int run = generation;
            request(req, [this, run, type](int code, const Json &) {
                if (generation != run) return;
                if (code != 202) {
                    if (code != 400 && code != 403) {
                        reset("Subscription failed (" + QString::number(code) + ")");
                        return;
                    }
                    if (type == "channel.chat.message") {
                        canChat = false;
                        selectChat();
                    }
                    if (type != "channel.chat.message") rejected << type + " (" + QString::number(code) + ")";
                }
                if (--pending) return;
                backoff = 3000;
                if (events && missing.isEmpty() && rejected.isEmpty()) eventStatus = " · events live";
                if (!rejected.isEmpty()) eventStatus = " · Twitch rejected " + rejected.join(", ");
                report();
            }, {{"type", type}, {"version", version}, {"condition", condition},
                {"transport", Json{{"method", "websocket"}, {"session_id", session}}}});
        };
        if (canChat) add("channel.chat.message", {{"broadcaster_user_id", user}, {"user_id", user}});
        if (!events) return;
        add("stream.online", broadcaster);
        add("stream.offline", broadcaster);
        add("channel.update", broadcaster, "2");
        add("channel.raid", {{"to_broadcaster_user_id", user}});
        if (scopes.contains("moderator:read:followers"))
            add("channel.follow", {{"broadcaster_user_id", user}, {"moderator_user_id", user}}, "2");
        if (scopes.contains("channel:read:subscriptions")) {
            add("channel.subscribe", broadcaster);
            add("channel.subscription.gift", broadcaster);
            add("channel.subscription.message", broadcaster);
        }
        if (scopes.contains("bits:read")) add("channel.cheer", broadcaster);
        if (scopes.contains("channel:read:redemptions") || scopes.contains("channel:manage:redemptions"))
            add("channel.channel_points_custom_reward_redemption.add", broadcaster);
    }

    void receive(const QString &raw)
    {
        const auto frame = QJsonDocument::fromJson(raw.toUtf8()).object();
        const auto meta = frame["metadata"].toObject(), payload = frame["payload"].toObject();
        const auto kind = meta["message_type"].toString();
        if (retry.isActive() || duplicate(meta["message_id"].toString())) return;
        watchdog.start(20000);
        if (kind == "session_welcome") {
            subscribe(payload["session"].toObject()["id"].toString());
            revalidate.start(55 * 60000);
            return;
        }
        if (kind == "session_reconnect" || kind == "revocation") {
            reset("Reconnecting");
            return;
        }
        if (kind != "notification") return;
        const auto type = meta["subscription_type"].toString();
        const auto e = payload["event"].toObject();
        const auto name = e["user_name"].toString("Anonymous");
        const bool message = type == "channel.chat.message";
        if (message ? !chat : !events) return;
        QString text;
        if (message) text = e["chatter_user_name"].toString() + ": " + e["message"].toObject()["text"].toString();
        else if (type == "stream.online") text = "Broadcast started";
        else if (type == "stream.offline") text = "Broadcast ended";
        else if (type == "channel.update") text = "Stream updated · " + e["title"].toString() + " · " + e["category_name"].toString();
        else if (type == "channel.raid") text = QString("Raid · %1 (%2)").arg(e["from_broadcaster_user_name"].toString()).arg(e["viewers"].toInt());
        else if (type == "channel.follow") text = "Follow · " + name;
        else if (type == "channel.subscribe") text = "Subscription · " + name;
        else if (type == "channel.subscription.message") text = name + " resubscribed";
        else if (type == "channel.subscription.gift") text = QString("%1 gifted %2 subscriptions").arg(name).arg(e["total"].toInt());
        else if (type == "channel.cheer") text = QString("%1 · %2 bits · ").arg(name).arg(e["bits"].toInt()) + e["message"].toString();
        else if (type == "channel.channel_points_custom_reward_redemption.add")
            text = name + " redeemed " + e["reward"].toObject()["title"].toString();
        if (!text.isEmpty()) emit viewer->item(message, "Twitch", meta["message_timestamp"].toString(), text);
    }
public:
    using Session::Session;
    void start()
    {
        retry.setSingleShot(true);
        watchdog.setSingleShot(true);
        connect(&retry, &QTimer::timeout, this, &Twitch::validate);
        connect(&revalidate, &QTimer::timeout, this, &Twitch::validate);
        connect(&watchdog, &QTimer::timeout, this, [this] { reset("Connection timed out"); });
        connect(&irc, &QWebSocket::connected, this, [this] {
            irc.sendTextMessage("PASS oauth:" + token + "\r\nNICK " + login + "\r\n");
        });
        connect(&irc, &QWebSocket::textMessageReceived, this, &Twitch::receiveIrc);
        connect(&irc, &QWebSocket::disconnected, this, [this] { reset("IRC disconnected"); });
        connect(&socket, &QWebSocket::disconnected, this, [this] { reset("Disconnected"); });
        connect(&socket, &QWebSocket::textMessageReceived, this, &Twitch::receive);
        validate();
    }
    ~Twitch() override { socket.disconnect(this); irc.disconnect(this); }
};

class YouTube final : public Session {
    QTimer discovery, messages;
    QString apiKey, video, active, title, chatId, cursor, matchedStream;
    QByteArray keyDigest;

    void get(const QString &resource, const QUrlQuery &query, Result done)
    {
        QUrl url("https://www.googleapis.com/youtube/v3/" + resource);
        url.setQuery(query);
        QNetworkRequest req(url);
        if (!apiKey.isEmpty()) req.setRawHeader("X-Goog-Api-Key", apiKey.toUtf8());
        request(req, done);
    }

    void failure(int code)
    {
        const auto id = active.isEmpty() ? video : active;
        if (chat && (code == 401 || code == 403) && !LiveViewer::youtubeVideoId(id).isEmpty())
            emit viewer->chatSource("YouTube", "https://www.youtube.com/live_chat?is_popout=1&dark_theme=1&v=" + id, false);
        status(code == 401 ? "Refresh your YouTube login" : code == 403 ? "Access denied or quota exhausted"
            : "Unavailable (" + QString::number(code) + ") · retrying");
        messages.stop();
        chatId.clear();
        discovery.start(code == 403 ? 300000 : 60000);
    }

    void discover()
    {
        const bool oauth = !token.isEmpty();
        QUrlQuery query;
        query.addQueryItem("part", oauth ? "snippet,contentDetails" : "snippet,liveStreamingDetails");
        if (oauth) {
            query.addQueryItem("broadcastStatus", "active");
            query.addQueryItem("broadcastType", "all");
            query.addQueryItem("maxResults", "50");
        } else query.addQueryItem("id", video);
        get(oauth ? "liveBroadcasts" : "videos", query, [this, oauth](int code, const Json &data) {
            if (code != 200) { failure(code); return; }
            const auto items = data["items"].toArray();
            if (!oauth && items.isEmpty()) { failure(404); return; }
            if (oauth && !keyDigest.isEmpty() && !items.isEmpty()) {
                matchBroadcast(items);
                return;
            }
            showBroadcast(items.isEmpty() ? Json{} : items.first().toObject(), oauth);
        });
    }

    void matchBroadcast(const QJsonArray &items)
    {
        QHash<QString, Json> broadcasts;
        for (const auto &value : items) {
            const auto item = value.toObject();
            const auto id = item["contentDetails"].toObject()["boundStreamId"].toString();
            if (id.isEmpty()) continue;
            if (id == matchedStream) {
                showBroadcast(item, true);
                return;
            }
            broadcasts.insert(id, item);
        }
        if (broadcasts.isEmpty()) {
            showBroadcast({}, true);
            return;
        }
        // Only public API resource IDs go into the request. Compare the returned
        // ingestion names locally and retain just the matching stream ID.
        QUrlQuery query;
        query.addQueryItem("part", "cdn");
        query.addQueryItem("id", broadcasts.keys().join(','));
        query.addQueryItem("fields", "items(id,cdn/ingestionInfo/streamName)");
        get("liveStreams", query, [this, broadcasts](int code, const Json &data) {
            if (code != 200) { failure(code); return; }
            for (const auto &value : data["items"].toArray()) {
                const auto stream = value.toObject();
                const auto name = stream["cdn"].toObject()["ingestionInfo"].toObject()["streamName"].toString();
                if (name.isEmpty() || QCryptographicHash::hash(name.toUtf8(), QCryptographicHash::Sha256) != keyDigest) continue;
                matchedStream = stream["id"].toString();
                showBroadcast(broadcasts.value(matchedStream), true);
                return;
            }
            showBroadcast({}, true);
            status("No active broadcast matches the Multistream key");
        });
    }

    void showBroadcast(const Json &item, bool oauth)
    {
        const auto snippet = item["snippet"].toObject(), details = item["liveStreamingDetails"].toObject();
        const bool live = oauth ? !item.isEmpty() : !details.contains("actualEndTime") &&
            (details.contains("actualStartTime") || details.contains("activeLiveChatId"));
        const QString id = live ? item["id"].toString() : QString();
        const auto nextTitle = snippet["title"].toString();
        const auto now = QDateTime::currentDateTimeUtc().toString(Qt::ISODate);
        if (events && active != id && !active.isEmpty()) emit viewer->item(false, "YouTube", now, "Broadcast ended · " + title);
        if (events && !id.isEmpty() && (active != id || title != nextTitle))
            emit viewer->item(false, "YouTube", now, (active != id ? "Broadcast live · " : "Stream updated · ") + nextTitle);
        if (active != id) {
            cursor.clear();
            seen.clear();
        }
        active = id;
        title = nextTitle;
        discovery.start(60000);
        const auto next = oauth ? snippet["liveChatId"].toString() : details["activeLiveChatId"].toString();
        if (!live || !chat || next.isEmpty()) {
            status(!live ? "Waiting for broadcast" : !chat ? "Live" : "Live · chat unavailable");
            messages.stop();
            chatId.clear();
        } else if (chatId != next) {
            chatId = next;
            status("Connecting to chat…");
            read();
        }
    }

    void read()
    {
        QUrlQuery query;
        query.addQueryItem("part", "snippet,authorDetails");
        query.addQueryItem("liveChatId", chatId);
        query.addQueryItem("maxResults", "200");
        if (!cursor.isEmpty()) query.addQueryItem("pageToken", cursor);
        get("liveChat/messages", query, [this, id = chatId](int code, const Json &data) {
            if (chatId != id) return;
            if (code != 200) {
                if (code == 400) cursor.clear();
                failure(code);
                return;
            }
            emit viewer->chatSource("YouTube", {}, true);
            status("Chat live");
            for (const auto value : data["items"].toArray()) {
                const auto message = value.toObject();
                if (duplicate(message["id"].toString())) continue;
                const auto snippet = message["snippet"].toObject();
                const auto text = snippet["displayMessage"].toString();
                if (text.isEmpty() || !snippet["hasDisplayContent"].toBool(true)) continue;
                const auto author = message["authorDetails"].toObject()["displayName"].toString("YouTube");
                const auto time = snippet["publishedAt"].toString();
                emit viewer->item(true, "YouTube", time, author + ": " + text);
                const auto type = snippet["type"].toString();
                if (events && (type == "superChatEvent" || type == "superStickerEvent" ||
                    type == "newSponsorEvent" || type == "membershipGiftingEvent"))
                    emit viewer->item(false, "YouTube", time, author + " · " + text);
            }
            cursor = data["nextPageToken"].toString();
            messages.start(qMax(3000, data["pollingIntervalMillis"].toInt(5000)));
        });
    }
public:
    using Session::Session;
    void start(const QString &key, const QString &id, const QByteArray &digest)
    {
        keyDigest = digest;
        apiKey = key;
        video = id;
        discovery.setSingleShot(true);
        messages.setSingleShot(true);
        connect(&discovery, &QTimer::timeout, this, &YouTube::discover);
        connect(&messages, &QTimer::timeout, this, &YouTube::read);
        discover();
    }
};
}

LiveViewer::LiveViewer(bool chat, bool events, QObject *parent) : QObject(parent), chat_(chat), events_(events) {}

QString LiveViewer::youtubeVideoId(const QString &input)
{
    static const QRegularExpression id("^[A-Za-z0-9_-]{11}$");
    QString value = input.trimmed();
    if (id.match(value).hasMatch()) return value;
    const auto url = QUrl::fromUserInput(value);
    if (url.scheme() != "https" && url.scheme() != "http") return {};
    const auto host = url.host().toLower();
    const auto path = url.path().split('/', Qt::SkipEmptyParts);
    if (host == "youtu.be" && path.size() == 1) value = path.first();
    else if (host == "youtube.com" || host == "www.youtube.com" || host == "m.youtube.com") {
        if (path.size() == 2 && path.first() == "live") value = path.last();
        else if (url.path() == "/watch" || url.path() == "/live_chat") value = QUrlQuery(url).queryItemValue("v");
    }
    return id.match(value).hasMatch() ? value : QString();
}

void LiveViewer::report()
{
    QStringList lines;
    lines << "Twitch · " + (twitchStatus_.isEmpty() ? QStringLiteral("Signed out") : twitchStatus_);
    if (!youtubeStatus_.isEmpty()) lines << "YouTube · " + youtubeStatus_;
    else lines << "YouTube · Signed out";
    emit status(lines.join('\n'));
}

void LiveViewer::configure(const QString &twitch, const QString &youtube, const QString &apiKey, const QString &videoId,
                           const QByteArray &multistreamKeyDigest)
{
    if (twitch_ != twitch) {
        delete twitchSession_;
        twitchSession_ = nullptr;
        twitch_ = twitch;
        twitchStatus_.clear();
        emit twitchPermissions({});
        if (chat_) emit chatSource("Twitch", {}, false);
        if (!twitch.isEmpty()) {
            twitchStatus_ = "Checking access…";
            auto *session = new Twitch(this, chat_, events_, twitch, [this](const QString &s) { twitchStatus_ = s; report(); });
            twitchSession_ = session;
            session->start();
        }
    }
    if (youtube_ != youtube || apiKey_ != apiKey || videoId_ != videoId || multistreamKeyDigest_ != multistreamKeyDigest) {
        multistreamKeyDigest_ = multistreamKeyDigest;
        delete youtubeSession_;
        youtubeSession_ = nullptr;
        youtube_ = youtube;
        apiKey_ = apiKey;
        videoId_ = videoId;
        youtubeStatus_.clear();
        if (chat_) emit chatSource("YouTube", {}, false);
        if (!youtube.isEmpty() || (!apiKey.isEmpty() && videoId.size() == 11)) {
            if (chat_) emit chatSource("YouTube", {}, true);
            youtubeStatus_ = "Checking access…";
            auto *session = new YouTube(this, chat_, events_, youtube, [this](const QString &s) { youtubeStatus_ = s; report(); });
            youtubeSession_ = session;
            session->start(youtube.isEmpty() ? apiKey : QString(), videoId, multistreamKeyDigest);
        } else if (chat_ && !youtubeVideoId(videoId).isEmpty()) {
            emit chatSource("YouTube", "https://www.youtube.com/live_chat?is_popout=1&dark_theme=1&v=" + youtubeVideoId(videoId), false);
            youtubeStatus_ = "Public chat panel";
        } else if (!multistreamKeyDigest.isEmpty()) {
            youtubeStatus_ = "Multistream · Sign in with YouTube or enter a live link";
        } else if (!videoId.isEmpty()) youtubeStatus_ = "Broadcast events require YouTube sign-in";
    }
    report();
}
