#pragma once

#include <obs.h>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMap>
#include <QRegularExpression>

namespace PluginInventory {
using Plugins = QMap<QString, QJsonObject>;

inline QJsonDocument readJson(const QString &path, qint64 limit)
{
    if (path.isEmpty()) return {};
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() > limit) return {};
    return QJsonDocument::fromJson(file.read(limit));
}

inline QString repository(const QString &url)
{
    // Only send owner/repository, never a raw URL, token, or local path.
    static const QRegularExpression github(
        R"(^https://github\.com/([a-zA-Z0-9][a-zA-Z0-9-]{0,38}/[a-zA-Z0-9_.-]{1,100}?)(?:\.git)?/?$)",
        QRegularExpression::CaseInsensitiveOption);
    const auto slug = github.match(url.trimmed()).captured(1);
    return slug.endsWith("/.") || slug.endsWith("/..") ? QString{} : slug;
}

inline QString kindFromBinaryPath(QString path)
{
    const auto parts = QDir::cleanPath(path.replace('\\', '/')).toLower().split('/', Qt::SkipEmptyParts);
    // Use the nearest matching directory, excluding the binary's own name.
    for (auto i = parts.size() - 2; i >= 0; --i) {
        if (parts[i] == "obs-plugins") return "legacy";
        if (parts[i] != "plugins") continue;
        // Older per-user packages also live in plugins/<name>/bin/[64bit/].
        if (i + 3 < parts.size() && parts[i + 2] == "bin") return "legacy";
        return "modern";
    }
    return "unknown";
}

inline void add(Plugins &plugins, obs_module_t *module, bool disabled = false)
{
    if (!module) return;
    const auto file = QString::fromUtf8(obs_get_module_file_name(module));
    // macOS bundle executables may be extensionless and contain dots.
    QString name = QFileInfo(file).fileName();
    static const QRegularExpression suffix(R"(\.(dll|so|dylib)$)", QRegularExpression::CaseInsensitiveOption);
    name.remove(suffix);
    if (name.isEmpty() || name.size() > 255 || plugins.contains(name) ||
        !obs_get_module_allow_disable(name.toUtf8().constData())) return;
    QString kind = "legacy";
#if LIBOBS_API_MAJOR_VER >= 33
    if (obs_is_core_module(module)) return;
    // Some disabled modules are registered before OBS assigns their module type.
    if (!obs_is_legacy_module(module))
        kind = disabled ? kindFromBinaryPath(QString::fromUtf8(obs_get_module_binary_path(module))) : "modern";
#endif
    QJsonObject detail{{"kind", kind}};
    if (disabled) detail.insert("disabled", true);
    const auto dir = QString::fromUtf8(obs_get_module_data_path(module));
    if (!dir.isEmpty()) {
        const auto manifest = readJson(QDir(dir).filePath("manifest.json"), 256 * 1024).object();
        const auto label = manifest.value("display_name").toString().simplified();
        if (!label.isEmpty() && label.size() <= 120) detail.insert("label", label);
        const auto repo = repository(manifest.value("urls").toObject().value("repository").toString());
        if (!repo.isEmpty()) detail.insert("repository", repo);
    }
    plugins.insert(name, detail);
}

inline Plugins collect(const QString &managerFile)
{
    Plugins plugins;
    obs_enum_modules([](void *data, obs_module_t *module) {
        add(*static_cast<Plugins *>(data), module);
    }, &plugins);
    // The manager cache can contain removed plugins. Only use names that OBS
    // also recognizes as disabled in this session, never arbitrary folder entries.
    for (const auto &entry : readJson(managerFile, 4 * 1024 * 1024).array()) {
        const auto name = entry.toObject().value("module_name").toString();
        if (!name.isEmpty() && !plugins.contains(name))
            add(plugins, obs_get_disabled_module(name.toUtf8().constData()), true);
    }
    return plugins;
}
} // namespace PluginInventory
