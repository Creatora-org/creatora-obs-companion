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
