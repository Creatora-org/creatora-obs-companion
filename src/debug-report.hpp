#pragma once
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QRegularExpression>
#include <QSysInfo>

namespace CompanionDebug {
inline QString recentErrors(const QString &folder)
{
    if (folder.isEmpty()) return "OBS log folder unavailable.";
    const QDir logs(folder);
    const auto files = logs.entryList({"*.txt"}, QDir::Files | QDir::NoSymLinks, QDir::Time);
    if (files.isEmpty()) return "No OBS log found.";
    QFile file(logs.filePath(files.first()));
    if (!file.open(QIODevice::ReadOnly) || !file.seek(qMax<qint64>(0, file.size() - 262144)))
        return "Cannot read the latest OBS log.";

    // OBS shares this file with every plugin. Only copy known diagnostic prefixes,
    // never free-form reasons, user content, URLs or other plugins' log lines.
    static const QRegularExpression error(
        R"(^(\d{2}:\d{2}:\d{2}\.\d+): \[Creatora\] (Update check failed(?:: Qt network error=-?\d+, HTTP=\d+, timeout=\d+)?|Invalid GitHub release JSON response|Failed to start update helper|Failed to register dock|Failed to register|Could not register|Unable to resolve OBS plugin configuration path|Unable to create OBS plugin configuration directory|Failed to persist migrated OBS-local settings|Qt TLS initialization failed|Could not initialize|Polaroid: upload failed with HTTP \d+|Polaroid:|Cannot (?:initialize|create|synchronize) (?:source audio|video (?:view|encoder))|OBS video is unavailable|Source missing|Source has no image yet))");
    QStringList entries;
    const auto lines = QString::fromUtf8(file.read(262144)).split('\n');
    for (auto it = lines.crbegin(); it != lines.crend() && entries.size() < 20; ++it) {
        const auto match = error.match(*it);
        if (match.hasMatch()) entries << match.captured(1) + "  " + match.captured(2);
    }
    return "OBS log: " + files.first() + "\n" +
        (entries.isEmpty() ? "No recent matching Companion errors." : entries.join('\n'));
}

inline QString report(const QString &version, const QString &obsVersion, const QString &plugin, const QString &logs)
{
    return QStringList{
        "Creatora Companion " + version,
        "OS: " + QSysInfo::prettyProductName() + " (" + QSysInfo::currentCpuArchitecture() + ")",
        "Kernel: " + QSysInfo::kernelVersion(),
        "OBS Studio: " + obsVersion + " / Qt " + QString::fromLatin1(qVersion()),
        "Plugin: " + QDir::toNativeSeparators(plugin),
        "OBS executable: " + QDir::toNativeSeparators(QCoreApplication::applicationFilePath()),
        "Startup folder: " + QDir::toNativeSeparators(QFileInfo(plugin).absolutePath()),
        "", "Recent Companion errors and warnings", recentErrors(logs)
    }.join('\n');
}
}

