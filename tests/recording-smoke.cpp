// Run from the OBS runtime bin/64bit directory with the runtime on PATH.
#include "recording-session.hpp"
#include "recording-splitter.hpp"
#include "chapter-hotkeys.hpp"
#include <QTimer>
#include <QCoreApplication>
#include <QDir>
#include <QJsonArray>
#include <QThread>
#include <QDebug>
#include <windows.h>
#include <util/platform.h>
#include <cmath>

static bool testChapterHotkeys(RecordingSession &session)
{
    config_t *raw = nullptr;
    if (config_open_string(&raw, "[Hotkeys]\n") != CONFIG_SUCCESS) return false;
    std::unique_ptr<config_t, decltype(&config_close)> config(raw, config_close);
    const auto uuid = QUuid::createUuid().toString(QUuid::WithoutBraces);
    const auto key = ("Creatora.SourceChapter." + uuid).toUtf8();
    config_set_string(raw, "Hotkeys", key.constData(), R"({"bindings":[{"key":"OBS_KEY_F13"}]})");
    struct Probe {
        ChapterHotkeys keys;
        QStringList labels;
    } probe;
    auto callback = [](void *data, obs_hotkey_id id, obs_hotkey_t *, bool pressed) {
        auto *probe = static_cast<Probe *>(data);
        if (pressed) probe->labels << probe->keys.label(id);
    };
    auto reload = [&](const QString &label, config_t *profile) {
        QJsonArray presets{QJsonObject{{"id", uuid}, {"label", label}},
                           QJsonObject{{"id", QUuid::createUuid().toString()}, {"label", "Other"}}};
        if (!probe.keys.load(presets, profile, callback, &probe)) return false;
        obs_hotkey_inject_event({0, OBS_KEY_F13}, true);
        return true;
    };
    if (!reload("Highlight", raw) || !reload("Best play", raw) || !reload("Unbound", nullptr)) return false;
    probe.keys.clear();
    obs_hotkey_inject_event({0, OBS_KEY_F13}, true);
    if (probe.labels != QStringList{"Highlight", "Best play"}) return false;
    return session.chapter(probe.labels.last());
}

static void tones(obs_source_t *low, obs_source_t *high, int blocks)
{
    const auto start = os_gettime_ns();
    float samples[480];
    obs_source_audio packet{};
    packet.data[0] = packet.data[1] = reinterpret_cast<const uint8_t *>(samples);
    packet.frames = 480;
    packet.samples_per_sec = 48000;
    packet.format = AUDIO_FORMAT_FLOAT_PLANAR;
    packet.speakers = SPEAKERS_STEREO;
    for (int block = 0; block < blocks; ++block) {
        packet.timestamp = start + block * 10000000ULL;
        for (auto *source : {low, high}) {
            const double frequency = source == low ? 440 : 880;
            for (int i = 0; i < 480; ++i)
                samples[i] = float(0.5 * std::sin(6.283185307 * frequency * (block * 480 + i) / 48000));
            obs_source_output_audio(source, &packet);
        }
        os_sleepto_ns(packet.timestamp + 10000000ULL);
    }
}

static bool record(const QString &folder, const QString &encoder, bool pause)
{
    obs_audio_info audio{48000, SPEAKERS_STEREO};
    obs_video_info video{};
    const auto graphics = QDir::current().absoluteFilePath("libobs-d3d11.dll").toUtf8();
    video.graphics_module = graphics.constData();
    video.base_width = video.output_width = 1920;
    video.base_height = video.output_height = 1080;
    video.fps_num = 30;
    video.fps_den = 1;
    video.output_format = VIDEO_FORMAT_NV12;
    video.colorspace = VIDEO_CS_709;
    video.range = VIDEO_RANGE_PARTIAL;
    video.gpu_conversion = true;
    video.scale_type = OBS_SCALE_BICUBIC;
    if (!obs_reset_audio(&audio) || obs_reset_video(&video) != OBS_VIDEO_SUCCESS) return false;
    QList<QByteArray> modules{"obs-outputs", "obs-x264", "obs-ffmpeg", "image-source"};
    const bool storage = QCoreApplication::arguments().contains("--save-storage");
    const bool mixed = QCoreApplication::arguments().contains("--mixed-storage");
    const bool switchScenes = storage || mixed || QCoreApplication::arguments().contains("--switch-scenes");
    if (switchScenes) modules.append("obs-transitions");
    if (encoder.startsWith("obs_nvenc")) modules.append("obs-nvenc");
    for (const auto &name : modules) {
        obs_module_t *module = nullptr;
        const auto base = "../../core/" + name + "/";
        if (obs_open_module(&module, (base + name + ".dll").constData(), (base + "data").constData()) != MODULE_SUCCESS ||
            !obs_init_module(module)) return false;
    }
    obs_post_load_modules();
    OBSSceneAutoRelease scene = obs_scene_create("Test scene");
    OBSDataAutoRelease settings = obs_data_create();
    obs_data_set_int(settings, "width", 960);
    obs_data_set_int(settings, "height", 540);
    obs_data_set_int(settings, "color", 0xff0000ff);
    OBSSourceAutoRelease red = obs_source_create("color_source_v3", "Red", settings, nullptr);
    if (!scene || !red) return false;
    auto *camera = obs_scene_add(scene, red);
    if (!camera) return false;
    const auto uuid = QString::fromUtf8(obs_source_get_uuid(obs_scene_get_source(scene)));
    QJsonArray tracks{QJsonObject{{"name", "Program"}, {"source", "program"}, {"encoder", encoder}},
                      QJsonObject{{"name", "Scene"}, {"source", uuid}, {"encoder", encoder}, {"height", 720}, {"divisor", pause ? 1 : 2}},
                      QJsonObject{{"name", "Red"}, {"source", QString::fromUtf8(obs_source_get_uuid(red))}, {"encoder", encoder}}};
    if (mixed) {
        for (int i : {1, 2}) {
            auto track = tracks[i].toObject();
            track["saveStorage"] = i == 1;
            tracks[i] = track;
        }
    }
    obs_source_info tone{};
    tone.id = "creatora_test_tone";
    tone.type = OBS_SOURCE_TYPE_INPUT;
    tone.output_flags = OBS_SOURCE_AUDIO;
    tone.get_name = [](void *) { return "Test tone"; };
    tone.create = [](obs_data_t *, obs_source_t *source) -> void * { return source; };
    tone.destroy = [](void *) {};
    obs_register_source(&tone);
    OBSSourceAutoRelease low = obs_source_create(tone.id, "Low", nullptr, nullptr);
    OBSSourceAutoRelease high = obs_source_create(tone.id, "High", nullptr, nullptr);
    if (!low || !high) return false;
    QJsonArray mixes;
    if (!QCoreApplication::arguments().contains("--sources-only")) {
        for (int i = 0; i < 4; ++i)
            mixes.append(QJsonObject{{"mixer", i}, {"name", QString("Mix %1").arg(i + 1)}});
    }
    for (auto *source : {low.Get(), high.Get()}) {
        if (!obs_scene_add(scene, source)) return false;
        obs_source_set_audio_mixers(source, 0);
        mixes.append(QJsonObject{{"source", QString::fromUtf8(obs_source_get_uuid(source))},
                                 {"name", QString::fromUtf8(obs_source_get_name(source))}});
    }
    OBSSceneAutoRelease live, away;
    OBSSourceAutoRelease transition;
    if (switchScenes) {
        live = obs_scene_create("Live");
        away = obs_scene_create("Break");
        transition = obs_source_create_private("cut_transition", "Program cut", nullptr);
        if (!live || !away || !transition || !obs_scene_add(live, obs_scene_get_source(scene))) return false;
        obs_transition_set_size(transition, 1920, 1080);
        obs_transition_set(transition, obs_scene_get_source(away));
        obs_set_output_source(0, transition);
    }
    RecordingSession session;
    const auto error = session.start({{"folder", folder}, {"video", tracks}, {"audio", mixes},
                                      {"saveStorage", storage}});
    if (!error.isEmpty()) {
        qWarning() << error << recordingEncoders(OBS_ENCODER_VIDEO);
        return false;
    }
    if (switchScenes) {
        tones(low, high, 60);
        obs_transition_set(transition, obs_scene_get_source(live));
        tones(low, high, 90);
    } else {
        tones(low, high, 150);
    }
    const bool inserted = QCoreApplication::arguments().contains("--chapter-hotkeys")
        ? testChapterHotkeys(session) : session.chapter("Test marker");
    if (session.canPause != pause) return false;
    if (pause) {
        if (!obs_output_pause(session.output, true) || session.chapter("Paused")) return false;
        QThread::msleep(500);
        if (!obs_output_pause(session.output, false)) return false;
    }
    obs_source_set_muted(low, true);
    if (switchScenes) {
        obs_sceneitem_set_visible(camera, false);
        tones(low, high, 60);
        obs_sceneitem_set_visible(camera, true);
        tones(low, high, 60);
        obs_transition_set(transition, obs_scene_get_source(away));
        tones(low, high, 60);
    } else {
        tones(low, high, 180);
    }
    if (obs_source_get_audio_mixers(low) || obs_source_get_audio_mixers(high)) return false;
    session.stop();
    for (int i = 0; i < 100 && !session.finished(); ++i) QThread::msleep(50);
    if (switchScenes) obs_set_output_source(0, nullptr);
    qInfo() << session.path;
    return inserted && session.finished() && !session.failed() && QFileInfo(session.path).size() > 0;
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    const auto mode = app.arguments().value(1);
    if (argc == 4 && mode == "--remux") {
        return RecordingSplitter::remuxMkv(app.arguments().at(2), app.arguments().at(3),
            {"Program", "Scene", "Red"}, {"Mix 1", "Mix 2", "Mix 3", "Mix 4", "Low", "High"}) ? 0 : 1;
    }
    const bool all = mode == "--all-projects";
    const RecordingSplitter::Exports formats{all || mode == "--project", all || mode == "--resolve", all || mode == "--capcut"};
    if (argc == 3 && (mode == "--split" || formats.any())) {
        RecordingSplitter splitter;
        bool success = false;
        QObject::connect(&splitter, &RecordingSplitter::completed, &app, [&](bool ok, const QString &result, const QString &error) {
            success = ok && error.isEmpty();
            qInfo() << result << error;
            app.quit();
        });
        QTimer::singleShot(0, &app, [&] { splitter.start(app.arguments().at(2), formats); });
        app.exec();
        return success ? 0 : 1;
    }
    AddDllDirectory(QDir::toNativeSeparators(QDir::currentPath()).toStdWString().c_str());
    if (argc < 2 || !QDir::isAbsolutePath(argv[1]) || !obs_startup("en-US", nullptr, nullptr)) return 2;
    const bool ok = record(argv[1], argc > 2 ? argv[2] : "obs_x264", app.arguments().contains("--pause"));
    // Mirror OBS collection teardown. The main canvas retains its scenes until removal.
    auto remove = [](void *, obs_source_t *source) { obs_source_remove(source); return true; };
    obs_enum_scenes(remove, nullptr);
    obs_enum_sources(remove, nullptr);
    while (obs_wait_for_destroy_queue()) {}
    obs_shutdown();
    return ok ? 0 : 1;
}
