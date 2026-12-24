#pragma once
#include <obs.hpp>
#include <util/config-file.h>
#include <QJsonArray>
#include <QJsonObject>
#include <QMap>
#include <QUuid>

inline void loadRecordingBinding(config_t *config, obs_hotkey_id id, const char *name)
{
    const auto *json = config ? config_get_string(config, "Hotkeys", name) : nullptr;
    OBSDataAutoRelease data = json ? obs_data_create_from_json(json) : nullptr;
    OBSDataArrayAutoRelease bindings = data ? obs_data_get_array(data, "bindings") : nullptr;
    obs_hotkey_load(id, bindings);
}

class ChapterHotkeys {
public:
    ChapterHotkeys() = default;
    ChapterHotkeys(const ChapterHotkeys &) = delete;
    ChapterHotkeys &operator=(const ChapterHotkeys &) = delete;
    ~ChapterHotkeys() { clear(); }

    void clear()
    {
        for (auto id : labels.keys()) obs_hotkey_unregister(id);
        labels.clear();
    }

    bool load(const QJsonArray &presets, config_t *config, obs_hotkey_func callback, void *owner)
    {
        clear();
        for (const auto &value : presets) {
            const auto preset = value.toObject();
            const auto label = preset["label"].toString().trimmed();
            const QUuid uuid(preset["id"].toString());
            if (uuid.isNull() || label.isEmpty()) continue;
            // OBS stores bindings by action name. Keep this independent of the editable label.
            const auto key = "Creatora.SourceChapter." + uuid.toByteArray(QUuid::WithoutBraces);
            const auto description = "Creatora: Chapter - " + label.toUtf8();
            const auto id = obs_hotkey_register_frontend(key.constData(), description.constData(), callback, owner);
            if (id == OBS_INVALID_HOTKEY_ID) {
                clear();
                return false;
            }
            labels.insert(id, label);
            loadRecordingBinding(config, id, key.constData());
        }
        return true;
    }

    QString label(obs_hotkey_id id) const { return labels.value(id); }

private:
    QMap<obs_hotkey_id, QString> labels;
};
