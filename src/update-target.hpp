#pragma once
#include <QString>
#include <QRegularExpression>
#include <QStringList>
#include <QJsonArray>
#include <QJsonObject>
#include <QSet>
#include <QJsonDocument>
#include <QElapsedTimer>

namespace CompanionUpdate {
struct FeedCache {
    QJsonDocument data;
    QElapsedTimer age;
    bool fresh() const { return age.isValid() && age.elapsed() < 15 * 60 * 1000; }
};

inline qint64 retryTime(int status, const QByteArray &remaining, const QByteArray &reset,
                        const QByteArray &after, const QString &message, qint64 now)
{
    if (status != 429 && status != 403) return 0;
    const bool exhausted = remaining == "0";
    if (status == 403 && !exhausted && after.isEmpty() &&
        !message.contains("rate limit", Qt::CaseInsensitive)) return 0;
    const auto until = qMax(exhausted ? reset.toLongLong() : 0LL, now + after.toUInt());
    return until > now ? until : now + 60;
}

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

inline bool validManifest(const QJsonObject &release)
{
    static const QRegularExpression stable("^v[0-9]{2}[.](?:0[1-9]|1[0-2])[.][1-9][0-9]{0,8}$");
    const auto tag = release["tag_name"].toString();
    if (!stable.match(tag).hasMatch() || release["draft"].toBool(true) ||
        release["prerelease"].toBool(true)) return false;
    const auto assets = release["assets"].toArray();
    if (assets.isEmpty()) return false;
    bool hasZip = false;
    for (const auto &item : assets) {
        const auto asset = item.toObject();
        const auto name = asset["name"].toString();
        if (!name.startsWith("creatora-obs-companion-" + tag + "-obs") ||
            asset["state"] != "uploaded" || asset["size"].toInteger() <= 0) return false;
        if (name.endsWith("-win64.zip")) hasZip = true;
    }
    return hasZip;
}

inline bool hasSignedArchive(const QJsonArray &assets, const QString &archive)
{
    if (archive.isEmpty()) return false;
    QSet<QString> required{archive, archive + ".sha256", archive + ".sig"};
    for (const auto &value : assets) {
        const auto asset = value.toObject();
        const auto size = asset["size"].toInteger();
        const auto name = asset["name"].toString();
        if (asset["state"] == "uploaded" && size > 0 && size <= (name == archive ? 32 * 1024 * 1024 : 4096))
            required.remove(name);
    }
    return required.isEmpty();
}

inline bool signedPackage(const QJsonArray &assets, const QString &tag, const QString &obsTarget)
{
    return !obsTarget.isEmpty() && hasSignedArchive(assets, packageName(tag, obsTarget));
}

inline QString nativeArchive(const QJsonArray &assets, const QString &tag, const QString &obs,
                             const QString &qt, const QString &platform)
{
    if (!tag.startsWith('v') || !obs.startsWith("33.0.")) return {};
    const auto base = "creatora-obs-companion-" + tag + "-obs33.0-" + platform + "-experimental";
    if (platform == "macos-arm64") {
        if (!qt.startsWith("6.11.")) return {};
        const auto installer = base + ".pkg";
        if (hasSignedArchive(assets, installer)) return installer;
    } else if (platform != "linux-x86_64") {
        return {};
    }
    const auto archive = base + ".tar.gz";
    return hasSignedArchive(assets, archive) ? archive : QString{};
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
