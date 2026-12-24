#pragma once
#include <QString>
#include <QRegularExpression>
#include <QStringList>
#include <QJsonArray>
#include <QJsonObject>
#include <QSet>

namespace CompanionUpdate {
inline QString target(const QString &obs, const QString &qt)
{
    static const QRegularExpression version(R"(^([0-9]+\.[0-9]+)\.[0-9]+(?:-(?:beta|rc)[1-9][0-9]*)?$)");
    const auto series = version.match(obs).captured(1);
    if (series == "32.1" && qt.startsWith("6.8.")) return series;
    if (!qt.startsWith("6.11.")) return {};
    if (series == "32.2" || series == "33.0") return series;
    // The 33.1 preview uses the same Windows Qt archive as 33.0.
    if (series == "33.1") return "33.0";
    return {};
}

inline QString packageName(const QString &tag, const QString &obsTarget)
{
    return "creatora-obs-companion-v" + tag.mid(1) + "-obs" + obsTarget + "-win64.zip";
}

inline bool signedPackage(const QJsonArray &assets, const QString &tag, const QString &obsTarget)
{
    if (obsTarget.isEmpty()) return false;
    const auto zip = packageName(tag, obsTarget);
    QSet<QString> required{zip, zip + ".sha256", zip + ".sig"};
    for (const auto &value : assets) {
        const auto asset = value.toObject();
        const auto size = asset["size"].toInteger();
        const auto name = asset["name"].toString();
        if (asset["state"] == "uploaded" && size > 0 && size <= (name == zip ? 32 * 1024 * 1024 : 4096))
            required.remove(name);
    }
    return required.isEmpty();
}

inline QString selectPackage(const QJsonArray &assets, const QString &tag, const QString &obs, const QString &qt)
{
    const auto normal = target(obs, qt);
    if (normal.isEmpty()) return {};
    QStringList candidates;
    if (obs.contains('-')) candidates << obs;
    candidates << normal;
    // Existing published releases use the exact SDK version in their filenames.
    candidates << (normal == "32.1" ? "32.1.2" : normal == "32.2" ? "32.2.2" : "33.0.1");
    for (const auto &candidate : candidates)
        if (signedPackage(assets, tag, candidate)) return candidate;
    // Manual releases have no signature. Never pass them to the installer.
    for (const auto &candidate : candidates) {
        const auto zip = packageName(tag, candidate);
        for (const auto &value : assets) {
            const auto asset = value.toObject();
            if (asset["name"] == zip && asset["state"] == "uploaded" && asset["size"].toInteger() > 0)
                return candidate;
        }
    }
    return {};
}
}
