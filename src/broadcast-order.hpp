#pragma once
#include <QDateTime>
#include <QJsonArray>
#include <QJsonObject>
#include <algorithm>

// Active results may overlap during a restart, including broadcasts bound to the same stream.
inline QJsonArray newestBroadcasts(const QJsonArray &items)
{
    QList<QJsonObject> live;
    for (const auto &value : items) {
        const auto item = value.toObject();
        if (!item["snippet"].toObject()["actualEndTime"].toString().isEmpty()) continue;
        live.append(item);
    }
    auto started = [](const QJsonObject &item) {
        const auto snippet = item["snippet"].toObject();
        for (const auto key : {"actualStartTime", "scheduledStartTime", "publishedAt"}) {
            const auto date = QDateTime::fromString(snippet[key].toString(), Qt::ISODate);
            if (date.isValid()) return date;
        }
        return QDateTime{};
    };
    std::stable_sort(live.begin(), live.end(), [&](const auto &a, const auto &b) { return started(a) > started(b); });
    QJsonArray result;
    for (const auto &item : live) result.append(item);
    return result;
}

// Event state outlives the network session. Chat polling can reconnect independently.
struct YouTubeBroadcastEvents {
    QString active, title;
    bool missing = false;

    template<typename Notify>
    void observe(const QString &id, const QString &name, const QString &started, Notify notify)
    {
        if (id.isEmpty() && !active.isEmpty() && !missing) {
            missing = true;
            return;
        }
        missing = false;
        const auto now = QDateTime::currentDateTimeUtc().toString(Qt::ISODate);
        if (id != active && !active.isEmpty())
            notify("stream.offline", now, "Broadcast ended · " + title, "broadcast:end:" + active);
        if (!id.isEmpty() && id != active) {
            const bool validStart = QDateTime::fromString(started, Qt::ISODate).isValid();
            notify("stream.online", validStart ? started : now, "Broadcast live · " + name, "broadcast:start:" + id);
        } else if (!id.isEmpty() && !name.isEmpty() && name != title) {
            notify("channel.update", now, "Stream updated · " + name, QString{});
        }
        if (id != active || !name.isEmpty()) title = name;
        active = id;
    }
};
