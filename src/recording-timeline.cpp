#include "recording-timeline.hpp"
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QTemporaryDir>
#include <QUrl>
#include <QUuid>

namespace {
bool saveJson(const QString &path, const QJsonObject &object)
{
    QSaveFile file(path);
    const auto data = QJsonDocument(object).toJson(QJsonDocument::Compact);
    return file.open(QIODevice::WriteOnly) && file.write(data) == data.size() && file.commit();
}

QString uuid()
{
    return QUuid::createUuid().toString(QUuid::WithoutBraces).toUpper();
}

QJsonObject timeAt(double value, double rate)
{
    return {{"OTIO_SCHEMA", "RationalTime.1"}, {"value", value}, {"rate", rate}};
}
}

QString RecordingTimeline::writeResolve(const QString &path) const
{
    QJsonArray rows;
    for (const auto &track : tracks) {
        const double rate = track.video || sampleRate <= 0 ? fps : sampleRate;
        const auto length = qMax<qint64>(1, qRound64(track.durationUs * rate / 1000000.0));
        QJsonObject range{{"OTIO_SCHEMA", "TimeRange.1"}, {"start_time", timeAt(0, rate)},
                          {"duration", timeAt(length, rate)}};
        QJsonObject media{{"OTIO_SCHEMA", "ExternalReference.1"}, {"available_range", range},
                          {"target_url", QUrl::fromLocalFile(track.path).toString(QUrl::FullyEncoded)}};
        QJsonObject clip{{"OTIO_SCHEMA", "Clip.2"}, {"name", track.name}, {"source_range", range},
                         {"active_media_reference_key", "DEFAULT_MEDIA"},
                         {"media_references", QJsonObject{{"DEFAULT_MEDIA", media}}}};
        rows.append(QJsonObject{{"OTIO_SCHEMA", "Track.1"}, {"name", track.name},
                                {"kind", track.video ? "Video" : "Audio"}, {"children", QJsonArray{clip}}});
    }
    QJsonObject stack{{"OTIO_SCHEMA", "Stack.1"}, {"name", "tracks"}, {"children", rows}};
    QJsonObject timeline{{"OTIO_SCHEMA", "Timeline.1"}, {"name", QFileInfo(path).completeBaseName()},
                         {"global_start_time", timeAt(0, fps)}, {"tracks", stack}};
    if (!saveJson(path, timeline)) return "Cannot save the DaVinci Resolve timeline.";
    return {};
}

QString RecordingTimeline::writeCapCut(const QString &folder, const QString &name) const
{
    // Stage both files together. Never modify CapCut's own draft index.
    QTemporaryDir stage(QFileInfo(folder).dir().filePath(".capcut-XXXXXX"));
    if (!stage.isValid()) return "Cannot create the CapCut draft folder.";
    QJsonArray videos, audios, speeds, rows;
    qint64 duration = 0;
    for (const auto &track : tracks) {
        duration = qMax(duration, track.durationUs);
        const auto id = uuid();
        const auto speed = uuid();
        speeds.append(QJsonObject{{"id", speed}, {"type", "speed"}, {"mode", 0}, {"speed", 1},
                                  {"curve_speed", QJsonValue::Null}});
        QJsonObject range{{"start", 0}, {"duration", track.durationUs}};
        QJsonObject segment{{"id", uuid()}, {"material_id", id}, {"extra_material_refs", QJsonArray{speed}},
                            {"source_timerange", range}, {"target_timerange", range}, {"visible", true},
                            {"render_index", int(rows.size())}, {"track_render_index", 0}, {"track_attribute", 0},
                            {"volume", 1}, {"last_nonzero_volume", 1}, {"speed", 1}, {"reverse", false},
                            {"keyframe_refs", QJsonArray{}}, {"common_keyframes", QJsonArray{}}};
        QJsonObject media{{"id", id}, {"path", track.path}, {"duration", track.durationUs}, {"category_name", "local"}};
        if (track.video) {
            media["type"] = "video";
            media["material_id"] = id;
            media["material_name"] = track.name;
            media["width"] = track.width;
            media["height"] = track.height;
            media["has_audio"] = false;
            media["check_flag"] = 63487;
            media["crop_ratio"] = "free";
            media["crop_scale"] = 1;
            media["crop"] = QJsonObject{{"upper_left_x", 0}, {"upper_left_y", 0}, {"upper_right_x", 1},
                                        {"upper_right_y", 0}, {"lower_left_x", 0}, {"lower_left_y", 1},
                                        {"lower_right_x", 1}, {"lower_right_y", 1}};
            videos.append(media);
            segment["clip"] = QJsonObject{{"alpha", 1}, {"rotation", 0},
                                          {"flip", QJsonObject{{"horizontal", false}, {"vertical", false}}},
                                          {"scale", QJsonObject{{"x", 1}, {"y", 1}}},
                                          {"transform", QJsonObject{{"x", 0}, {"y", 0}}}};
        } else {
            media["type"] = "extract_music";
            media["name"] = track.name;
            media["music_id"] = id;
            media["local_material_id"] = id;
            media["check_flag"] = 3;
            audios.append(media);
        }
        rows.append(QJsonObject{{"id", uuid()}, {"name", track.name}, {"type", track.video ? "video" : "audio"},
                                {"attribute", 0}, {"flag", 0}, {"is_default_name", false},
                                {"segments", QJsonArray{segment}}});
    }
    const auto id = uuid();
    const auto now = QDateTime::currentMSecsSinceEpoch() * 1000;
    QJsonObject platform{{"app_id", 359289}, {"app_source", "cc"}, {"app_version", "6.7.0"}, {"os", "windows"}};
    QJsonObject canvas{{"width", width}, {"height", height}, {"ratio", "original"}, {"background", QJsonValue::Null}};
    QJsonObject materials{{"videos", videos}, {"audios", audios}, {"speeds", speeds}};
    QJsonObject draft{{"id", id}, {"name", name}, {"version", 360000}, {"new_version", "140.0.0"},
                      {"source", "default"}, {"platform", platform}, {"last_modified_platform", platform},
                      {"duration", duration}, {"fps", fps}, {"canvas_config", canvas}, {"color_space", 0},
                      {"config", QJsonObject{{"video_mute", false}, {"maintrack_adsorb", true}}},
                      {"keyframes", QJsonObject{}}, {"materials", materials}, {"tracks", rows}};
    QJsonArray groups;
    for (int type : {0, 1, 2, 3, 6, 7, 8})
        groups.append(QJsonObject{{"type", type}, {"value", QJsonArray{}}});
    QJsonObject meta{{"draft_id", id}, {"draft_name", name}, {"draft_fold_path", folder},
                     {"draft_root_path", QFileInfo(folder).absolutePath()}, {"draft_is_invisible", false},
                     {"draft_materials", groups}, {"tm_duration", duration},
                     {"tm_draft_create", now}, {"tm_draft_modified", now}};
    if (!saveJson(stage.filePath("draft_content.json"), draft) ||
        !saveJson(stage.filePath("draft_meta_info.json"), meta) || !QDir().rename(stage.path(), folder))
        return "Cannot save the CapCut draft.";
    stage.setAutoRemove(false);
    return {};
}
