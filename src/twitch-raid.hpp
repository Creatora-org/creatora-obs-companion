#pragma once
#include <QJsonArray>
#include <QJsonObject>
#include <QRegularExpression>
#include <QUrlQuery>
#include <QUrl>
#include <functional>

namespace TwitchRaid {
inline constexpr auto scope = "channel:manage:raids";
inline constexpr auto accessHint = "Enable raids in Settings → Viewer → Twitch → Chat access → Send messages and raid.";
using Reply = std::function<void(int, const QJsonObject &)>;
using Request = std::function<void(const QUrl &, bool post, Reply)>;
using Finish = std::function<void(const QString &error, const QString &notice)>;

inline bool matches(const QString &text)
{
    static const QRegularExpression command(R"(^/raid(?:\s|$))", QRegularExpression::CaseInsensitiveOption);
    return command.match(text).hasMatch();
}

inline void start(const QString &text, const QString &user, const QJsonArray &scopes, Request request, Finish finish)
{
    static const QRegularExpression syntax(R"(^/raid\s+@?([a-zA-Z0-9_]{1,25})$)", QRegularExpression::CaseInsensitiveOption);
    const auto login = syntax.match(text).captured(1).toLower();
    if (login.isEmpty()) return finish("Use /raid channel or /raid @channel.", {});
    if (user.isEmpty()) return finish("Wait for Twitch to connect before starting a raid.", {});
    if (!scopes.contains(scope)) return finish(accessHint, {});

    QUrl lookup("https://api.twitch.tv/helix/users");
    QUrlQuery query;
    query.addQueryItem("login", login);
    lookup.setQuery(query);
    request(lookup, false, [request, finish, user, login](int code, const QJsonObject &data) {
        if (code != 200) return finish("Twitch channel lookup failed (" + QString::number(code) + ").", {});
        const auto users = data["data"].toArray();
        const auto target = users.isEmpty() ? QString() : users.first().toObject()["id"].toString();
        if (target.isEmpty()) return finish("Twitch channel not found: " + login, {});
        if (target == user) return finish("You cannot raid your own channel.", {});

        QUrl raid("https://api.twitch.tv/helix/raids");
        QUrlQuery ids;
        ids.addQueryItem("from_broadcaster_id", user);
        ids.addQueryItem("to_broadcaster_id", target);
        raid.setQuery(ids);
        request(raid, true, [finish, login](int status, const QJsonObject &result) {
            if (status == 200) return finish({}, "Raid requested for " + login + ". Select Raid Now in Twitch chat or wait for the 90-second countdown.");
            if (!status) return finish("Raid status unknown. Check Twitch before retrying.", {});
            if (status == 401) return finish(accessHint, {});
            if (status == 409) return finish("A Twitch raid is already in progress.", {});
            if (status == 429) return finish("Twitch raid limit reached. Try again later.", {});
            finish("Raid failed (" + QString::number(status) + "). " + result["message"].toString().left(200), {});
        });
    });
}
}
