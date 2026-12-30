#pragma once

#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QJsonObject>
#include <QRegularExpression>
#include <QTemporaryFile>

// Rename the reserved file without overwriting an earlier pull. Keep its
// auto-removal enabled until OBS has successfully started.
inline QString applyRecordingName(QTemporaryFile &file, const QJsonObject &profile)
{
    const auto child = profile["subfolder"].toString();
    const auto prefix = profile["filenamePrefix"].toString();
    if (child.isEmpty() && prefix.isEmpty()) return {};

    static const QRegularExpression invalid(
        R"re([<>:"/\\|?*\x00-\x1f]|[. ]$|^(?:con|prn|aux|nul|com[0-9]|lpt[0-9])(?:\.|$))re",
        QRegularExpression::CaseInsensitiveOption);
    if (invalid.match(child).hasMatch() || invalid.match(prefix).hasMatch())
        return "Invalid recording subfolder or filename prefix.";

    QDir dir(profile["folder"].toString());
    if (!child.isEmpty()) {
        const QFileInfo target(dir.filePath(child));
        if (target.isSymLink() || target.isJunction() || !dir.mkpath(child) ||
            target.canonicalFilePath().isEmpty() ||
            QFileInfo(target.canonicalFilePath()).absolutePath() != dir.canonicalPath() || !dir.cd(child))
            return "Cannot use recording subfolder.";
    }
    const auto base = prefix.isEmpty() ? QFileInfo(file.fileName()).completeBaseName()
        : prefix + QDateTime::currentDateTime().toString("yyyy-MM-dd HH-mm-ss");
    for (int i = 0; i < 100; ++i) {
        const auto stem = dir.filePath(i ? base + QString(" (%1)").arg(i) : base);
        if (QFileInfo::exists(stem + ".mkv") || QFileInfo::exists(stem + "-merged.mp4")) continue;
        if (file.rename(stem + ".mp4")) return {};
        if (!QFileInfo::exists(stem + ".mp4")) break;
    }
    return "Cannot reserve recording filename.";
}
