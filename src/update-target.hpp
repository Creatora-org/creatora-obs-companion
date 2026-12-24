#pragma once
#include <QString>
#include <QRegularExpression>
#include <QVersionNumber>
#include <QJsonArray>
#include <QJsonObject>
#include <QSet>

namespace CompanionUpdate {
inline QString target(const QString &obs, const QString &qt)
{
    // Reject previews and unknown ABI lines. Match the Qt minor used by the package.
    static const QRegularExpression stable(R"(^[0-9]+\.[0-9]+\.[0-9]+$)");
    if (!stable.match(obs).hasMatch()) return {};
    if (obs == "32.1.2" && qt.startsWith("6.8.")) return "32.1.2";
    if (!qt.startsWith("6.11.")) return {};
    if (obs.startsWith("32.2.")) return "32.2.2";
    if (obs.startsWith("33.")) return "33.0.1";
    return {};
}

inline bool signedPackage(const QJsonArray &assets, const QString &tag, const QString &obsTarget)
{
    if (obsTarget.isEmpty()) return false;
    const auto zip = "creatora-obs-companion-v" + tag.mid(1) + "-obs" + obsTarget + "-win64.zip";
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
}
