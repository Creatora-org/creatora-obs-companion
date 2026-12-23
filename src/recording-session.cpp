#include "recording-session.hpp"
#include <QDateTime>
#include <QDir>
#include <QJsonArray>
#include <QStorageInfo>
#include <QTemporaryFile>
#include <util/platform.h>
#include <graphics/matrix4.h>
#include <algorithm>
#include <mutex>

// Keep source-only audio separate from OBS's six live mixer buses. The OBS capture
// callback supplies filtered planar floats. A private audio output clocks the AAC
// encoders continuously, including silence when a source stops sending samples.
struct RecordingSession::SourceAudio {
    struct Input {
        OBSSourceAutoRelease source;
        std::mutex mutex;
        std::vector<uint64_t> timestamps;
        std::vector<float> samples;
        size_t channels = 0;
        uint32_t rate = 0;
        int64_t adjustment = 0;
        uint64_t next = 0;

        static void capture(void *data, obs_source_t *source, const audio_data *audio, bool muted)
        {
            auto &in = *static_cast<Input *>(data);
            const auto now = int64_t(os_gettime_ns());
            const auto raw = int64_t(audio->timestamp);
            const float gain = muted ? 0.0f : obs_source_get_volume(source);
            std::lock_guard lock(in.mutex);
            // Media sources may restart their own clock at zero after a seek.
            if (std::abs(raw - now) < 2000000000LL) in.adjustment = 0;
            else if (!in.next || std::abs(raw + in.adjustment - now) > 250000000LL)
                in.adjustment = now - raw;
            auto start = ns_to_audio_frames(in.rate, raw + in.adjustment + obs_source_get_sync_offset(source));
            if (in.next && std::abs(int64_t(start) - int64_t(in.next)) < in.rate / 100) start = in.next;
            in.next = start + audio->frames;
            for (uint32_t i = 0; i < audio->frames; ++i) {
                const auto pos = (start + i) % in.timestamps.size();
                in.timestamps[pos] = start + i;
                for (size_t ch = 0; ch < in.channels; ++ch) {
                    const auto *plane = reinterpret_cast<const float *>(audio->data[ch]);
                    in.samples[pos * in.channels + ch] = plane ? plane[i] * gain : 0.0f;
                }
            }
        }

        ~Input()
        {
            if (timestamps.empty()) return;
            obs_source_remove_audio_capture_callback(source, capture, this);
            obs_source_dec_showing(source);
        }
    };

    Input inputs[MAX_AUDIO_MIXES];
    audio_t *output = nullptr;
    uint64_t delay = 150000000;

    static bool render(void *data, uint64_t start, uint64_t, uint64_t *timestamp,
                       uint32_t active, audio_output_data *mixes)
    {
        auto &bus = *static_cast<SourceAudio *>(data);
        *timestamp = start - bus.delay;
        for (size_t i = 0; i < MAX_AUDIO_MIXES; ++i) {
            auto &in = bus.inputs[i];
            if (!(active & (1u << i)) || !in.source) continue;
            const auto first = ns_to_audio_frames(in.rate, *timestamp + 500000000 / in.rate);
            std::lock_guard lock(in.mutex);
            for (size_t frame = 0; frame < AUDIO_OUTPUT_FRAMES; ++frame) {
                const auto pos = (first + frame) % in.timestamps.size();
                if (in.timestamps[pos] != first + frame) continue;
                for (size_t ch = 0; ch < in.channels; ++ch)
                    mixes[i].data[ch][frame] = in.samples[pos * in.channels + ch];
            }
        }
        return true;
    }

    QString open(const QJsonArray &tracks)
    {
        auto info = *audio_output_get_info(obs_get_audio());
        info.name = "Creatora source audio";
        info.input_callback = render;
        info.input_param = this;
        for (int i = 0; i < tracks.size(); ++i) {
            const auto track = tracks[i].toObject();
            if (!track.contains("source")) continue;
            const auto uuid = track["source"].toString().toUtf8();
            OBSSourceAutoRelease source = obs_get_source_by_uuid(uuid.constData());
            if (!source || obs_source_removed(source) || !(obs_source_get_output_flags(source) & OBS_SOURCE_AUDIO))
                return QString("Audio %1 (%2): source missing. Select another input.").arg(i + 1).arg(track["name"].toString());
            auto &in = inputs[i];
            in.rate = info.samples_per_sec;
            in.channels = get_audio_channels(info.speakers);
            const auto offset = obs_source_get_sync_offset(source);
            if (std::abs(offset) > 10000000000LL) return "Source audio sync offset exceeds 10 seconds.";
            if (offset < 0) delay = qMax(delay, uint64_t(150000000 - offset));
            in.source = std::move(source);
        }
        for (auto &in : inputs) {
            if (!in.source) continue;
            const auto offset = qMax<int64_t>(0, obs_source_get_sync_offset(in.source));
            const auto capacity = in.rate + ns_to_audio_frames(in.rate, delay + offset);
            in.timestamps.resize(capacity);
            in.samples.resize(capacity * in.channels);
            obs_source_inc_showing(in.source);
            obs_source_add_audio_capture_callback(in.source, Input::capture, &in);
        }
        if (audio_output_open(&output, &info) != AUDIO_OUTPUT_SUCCESS) return "Cannot initialize source audio.";
        return {};
    }

    ~SourceAudio() { audio_output_close(output); }
};

RecordingSession::RecordingSession() = default;

QStringList recordingEncoders(obs_encoder_type type)
{
    QStringList ids;
    const char *id = nullptr;
    for (size_t i = 0; obs_enum_encoder_types(i, &id); ++i) {
        if (obs_get_encoder_type(id) != type ||
            (obs_get_encoder_caps(id) & (OBS_ENCODER_CAP_INTERNAL | OBS_ENCODER_CAP_DEPRECATED)))
            continue;
        const QByteArray codec(obs_get_encoder_codec(id));
        if (type == OBS_ENCODER_AUDIO ? codec == "aac" : (codec == "av1" || codec == "hevc" || codec == "h264"))
            ids.append(QString::fromUtf8(id));
    }
    return ids;
}

RecordingSession::View::~View()
{
    if (handle) {
        obs_view_remove(handle);
        obs_view_destroy(handle);
    }
}

void RecordingSession::stopped(void *data, calldata_t *cd)
{
    static_cast<RecordingSession *>(data)->result.store(int(calldata_int(cd, "code")));
}

RecordingSession::~RecordingSession()
{
    if (watchingProgram) obs_remove_tick_callback(updateVisibility, this);
    if (!output) return;
    signal_handler_disconnect(obs_output_get_signal_handler(output), "stop", stopped, this);
    if (obs_output_active(output)) obs_output_force_stop(output);
    output = nullptr;
}

// Only traverse the main Program tree. Preview, projectors and our own auxiliary
// views may keep a source showing while it is absent from the broadcast.
void RecordingSession::visitProgram(obs_source_t *source)
{
    if (!source || obs_source_removed(source)) return;
    for (auto &view : views)
        if (view->source.Get() == source) view->visible = true;

    if (auto *scene = obs_group_or_scene_from_source(source)) {
        obs_scene_enum_items(scene, [](obs_scene_t *parent, obs_sceneitem_t *item, void *data) {
            if (!obs_sceneitem_visible(item)) return true;
            // The box transform maps the unit square into the parent canvas.
            matrix4 box{};
            obs_sceneitem_get_box_transform(item, &box);
            auto *canvas = obs_scene_get_source(parent);
            auto outside = [](float origin, float x, float y, float limit) {
                return origin + qMax(0.f, x) + qMax(0.f, y) <= 0 ||
                       origin + qMin(0.f, x) + qMin(0.f, y) >= limit;
            };
            if (box.x.x * box.y.y == box.x.y * box.y.x ||
                outside(box.t.x, box.x.x, box.y.x, obs_source_get_width(canvas)) ||
                outside(box.t.y, box.x.y, box.y.y, obs_source_get_height(canvas))) return true;
            static_cast<RecordingSession *>(data)->visitProgram(obs_sceneitem_get_source(item));
            return true;
        }, this);
    } else if (obs_source_get_type(source) == OBS_SOURCE_TYPE_TRANSITION) {
        obs_source_enum_active_sources(source, [](obs_source_t *, obs_source_t *child, void *data) {
            static_cast<RecordingSession *>(data)->visitProgram(child);
        }, this);
    }
}

void RecordingSession::updateVisibility(void *data, float)
{
    auto &session = *static_cast<RecordingSession *>(data);
    for (auto &view : session.views) view->visible = false;
    OBSSourceAutoRelease program = obs_get_output_source(0);
    session.visitProgram(program);
    for (auto &view : session.views) {
        if (!view->source || view->attached == view->visible) continue;
        obs_view_set_source(view->handle, 0, view->visible ? view->source.Get() : nullptr);
        view->attached = view->visible;
    }
}

static bool supportsVbr(const char *id)
{
    std::unique_ptr<obs_properties_t, decltype(&obs_properties_destroy)> props(
        obs_get_encoder_properties(id), obs_properties_destroy);
    auto *control = props ? obs_properties_get(props.get(), "rate_control") : nullptr;
    if (!control || obs_property_get_type(control) != OBS_PROPERTY_LIST ||
        obs_property_list_format(control) != OBS_COMBO_FORMAT_STRING) return false;
    for (size_t i = 0; i < obs_property_list_item_count(control); ++i)
        if (QByteArray(obs_property_list_item_string(control, i)) == "VBR") return true;
    return false;
}

QString RecordingSession::addVideo(const QJsonObject &track, int index, bool saveStorage)
{
    const auto id = track["encoder"].toString().toUtf8();
    const auto name = track["name"].toString().toUtf8();
    obs_video_info info{};
    if (!obs_get_video_info(&info)) return "OBS video is unavailable.";
    video_t *video = obs_get_video();
    const auto uuid = track["source"].toString();
    if (uuid != "program") {
        OBSSourceAutoRelease source = obs_get_source_by_uuid(uuid.toUtf8().constData());
        if (!source || obs_source_removed(source) || !(obs_source_get_output_flags(source) & OBS_SOURCE_VIDEO))
            return "Source missing. Select a video source in the current scene collection.";
        auto &view = views.emplace_back(std::make_unique<View>());
        if (!view->handle) return "Cannot create video view.";
        if (!saveStorage) obs_view_set_source(view->handle, 0, source);
        info.base_width = info.output_width = obs_source_get_width(source);
        info.base_height = info.output_height = obs_source_get_height(source);
        if (!info.base_width || !info.base_height) return "Source has no image yet. Activate it and try again.";
        if (saveStorage) view->source = std::move(source);
        video = obs_view_add2(view->handle, &info);
    }
    if (!video) return "Cannot initialize video view.";
    OBSDataAutoRelease settings = obs_data_create();
    const bool variable = saveStorage && uuid != "program" && supportsVbr(id.constData());
    obs_data_set_string(settings, "rate_control", variable ? "VBR" : "CBR");
    if (variable) obs_data_set_int(settings, "max_bitrate", track["kbps"].toInt(12000));
    obs_data_set_int(settings, "bitrate", track["kbps"].toInt(12000));
    obs_data_set_int(settings, "keyint_sec", 2);
    OBSEncoderAutoRelease encoder = obs_video_encoder_create(id.constData(), name.constData(), settings, nullptr);
    if (!encoder) return "Cannot create video encoder.";
    // Raw-video callbacks with a frame divisor can skip the group's exact start timestamp.
    // Let OBS pair those encoders with audio through its normal timestamp handling.
    if ((obs_get_encoder_caps(id.constData()) & OBS_ENCODER_CAP_PASS_TEXTURE) &&
        (!group || !obs_encoder_set_group(encoder, group.get()))) return "Cannot synchronize video encoder.";
    const int height = track["height"].toInt();
    if (height > 0) {
        const auto width = qRound(double(info.output_width) * height / info.output_height / 2) * 2;
        if (width < 2 || width > 16384) return "Invalid scaled width.";
        obs_encoder_set_gpu_scale_type(encoder, OBS_SCALE_BICUBIC);
        obs_encoder_set_scaled_size(encoder, width, height);
    }
    const int divisor = track["divisor"].toInt(1);
    // OBS resumes only on an exact timestamp. A divided track can skip that frame
    // and stall the entire interleaver, including file finalization.
    if (divisor > 1) canPause = false;
    if (divisor > 1 && !obs_encoder_set_frame_rate_divisor(encoder, divisor)) return "Unsupported frame rate.";
    obs_encoder_set_video(encoder, video);
    obs_output_set_video_encoder2(output, encoder, index);
    if (obs_output_get_video_encoder2(output, index) != encoder.Get()) return "Video track rejected by OBS.";
    return {};
}

QString RecordingSession::start(const QJsonObject &profile)
{
    const auto tracks = profile["video"].toArray();
    const auto mixes = profile["audio"].toArray();
    if (tracks.isEmpty() || tracks.size() > MAX_OUTPUT_VIDEO_ENCODERS ||
        mixes.isEmpty() || mixes.size() > MAX_OUTPUT_AUDIO_ENCODERS)
        return "Choose at least one video and one audio track within the OBS track limits.";
    const auto folder = profile["folder"].toString();
    if (folder.isEmpty() || !QDir(folder).exists()) return "Choose an existing recording folder.";
    const QStorageInfo disk(folder);
    if (disk.isReady() && disk.bytesAvailable() < 512LL * 1024 * 1024) return "Less than 512 MiB available.";
    QTemporaryFile file(QDir(folder).filePath(QDateTime::currentDateTime().toString(
        "'Creatora 'yyyy-MM-dd HH-mm-ss'-XXXXXX.mp4'")));
    if (!file.open()) return "Cannot create recording in this folder.";
    path = file.fileName();
    file.close();
    OBSDataAutoRelease settings = obs_data_create();
    obs_data_set_string(settings, "path", path.toUtf8().constData());
    output = obs_output_create("mp4_output", "Creatora Source Recording", settings, nullptr);
    if (!output || !(obs_output_get_flags(output) & OBS_OUTPUT_MULTI_TRACK_VIDEO))
        return "OBS Hybrid MP4 output is unavailable.";
    const auto videos = recordingEncoders(OBS_ENCODER_VIDEO);
    for (int i = 0; i < tracks.size(); ++i) {
        const auto track = tracks[i].toObject();
        // Existing profiles keep the old default until their first per-track save.
        const bool saveStorage = track["saveStorage"].toBool(profile["saveStorage"].toBool());
        const auto error = videos.contains(track["encoder"].toString()) ? addVideo(track, i, saveStorage)
                                                                        : QString("Select an available encoder.");
        if (!error.isEmpty()) return QString("Video %1 (%2): %3").arg(i + 1).arg(track["name"].toString(), error);
    }
    const auto audio = recordingEncoders(OBS_ENCODER_AUDIO);
    if (audio.isEmpty() || !obs_get_audio()) return "OBS AAC encoder or audio unavailable.";
    const auto id = audio.contains("ffmpeg_aac") ? QByteArray("ffmpeg_aac") : audio.first().toUtf8();
    OBSDataAutoRelease params = obs_data_create();
    obs_data_set_int(params, "bitrate", 320);
    for (int i = 0; i < mixes.size(); ++i) {
        const auto mix = mixes[i].toObject();
        const bool direct = mix.contains("source");
        if (direct && !sourceAudio) {
            sourceAudio = std::make_unique<SourceAudio>();
            const auto error = sourceAudio->open(mixes);
            if (!error.isEmpty()) return error;
        }
        const int mixer = direct ? i : mix["mixer"].toInt(-1);
        if (mixer < 0 || mixer >= MAX_AUDIO_MIXES) return "Invalid OBS audio mixer.";
        const auto name = mix["name"].toString().toUtf8();
        OBSEncoderAutoRelease encoder = obs_audio_encoder_create(id.constData(), name.constData(), params, mixer, nullptr);
        if (!encoder) return QString("Cannot create AAC encoder for mixer %1.").arg(mixer + 1);
        obs_encoder_set_audio(encoder, direct ? sourceAudio->output : obs_get_audio());
        obs_output_set_audio_encoder(output, encoder, i);
        if (obs_output_get_audio_encoder(output, i) != encoder.Get()) return "Audio track rejected by OBS.";
    }
    if (std::any_of(views.begin(), views.end(), [](const auto &view) { return view->source.Get() != nullptr; })) {
        updateVisibility(this, 0);
        obs_add_tick_callback(updateVisibility, this);
        watchingProgram = true;
    }
    signal_handler_connect(obs_output_get_signal_handler(output), "stop", stopped, this);
    if (!obs_output_start(output))
        return "Recording failed. Check encoder capacity and OBS log. " + QString::fromUtf8(obs_output_get_last_error(output));
    file.setAutoRemove(false);
    return {};
}

bool RecordingSession::chapter(const QString &name)
{
    if (stopping || finished() || obs_output_paused(output)) return false;
    calldata_t data{};
    calldata_set_string(&data, "chapter_name", name.toUtf8().constData());
    const bool ok = proc_handler_call(obs_output_get_proc_handler(output), "add_chapter", &data);
    calldata_free(&data);
    return ok;
}

void RecordingSession::stop()
{
    if (stopping || finished()) return;
    stopping = true;
    if (obs_output_paused(output)) obs_output_pause(output, false);
    obs_output_stop(output);
}

bool RecordingSession::finished() const
{
    return !obs_output_active(output);
}
