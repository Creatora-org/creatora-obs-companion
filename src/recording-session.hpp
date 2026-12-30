#pragma once
#include <QJsonObject>
#include <QStringList>
#include <obs.hpp>
#include <atomic>
#include <memory>
#include <vector>

QStringList recordingEncoders(obs_encoder_type type);

inline QJsonObject recordingVideoTrack(QJsonObject track, const QJsonObject &defaults)
{
    if (track["useDefaults"].toBool()) {
        for (const auto key : {"encoder", "kbps", "height", "divisor", "options"})
            if (defaults.contains(key)) track[key] = defaults[key];
    }
    return track;
}

class RecordingSession final {
public:
    static constexpr int maxAudioTracks = 10;
    RecordingSession();
    ~RecordingSession();
    QString start(const QJsonObject &profile);
    bool chapter(const QString &name);
    int chapterCount() const { return chapters.load(); }
    static void requestChapter(obs_data_t *request, obs_data_t *response, void *);
    bool pause(bool paused);
    void stop();
    int64_t extraOffsetUs() const { return extraStart.load() - mainStart.load(); }
    QString extraPath;
    bool finished() const;
    bool interrupted() const { return extra && !stopping && obs_output_active(output) != obs_output_active(extra); }
    uint64_t bytes() const { return obs_output_get_total_bytes(output) + (extra ? obs_output_get_total_bytes(extra) : 0); }
    bool failed() const { return result.load() != OBS_OUTPUT_SUCCESS || (extra && (!mainStart || !extraStart)); }

    QString path;
    OBSOutputAutoRelease output;
    bool stopping = false;
    bool canPause = true;

private:
    struct View {
        obs_view_t *handle = obs_view_create();
        OBSSourceAutoRelease source;
        bool visible = false;
        bool attached = false;
        ~View();
    };
    std::vector<std::unique_ptr<View>> views;
    bool watchingProgram = false;
    static void updateVisibility(void *, float);
    void visitProgram(obs_source_t *source);
    struct SourceAudio;
    std::unique_ptr<SourceAudio> sourceAudio, extraAudio;
    OBSOutputAutoRelease extra;
    std::atomic<int64_t> mainStart{0}, extraStart{0};
    static void firstPacket(obs_output_t *, encoder_packet *, encoder_packet_time *, void *);
    std::unique_ptr<obs_encoder_group_t, decltype(&obs_encoder_group_destroy)> group{
        obs_encoder_group_create(), obs_encoder_group_destroy};
    std::atomic<int> chapters{0};
    std::atomic<int> result{OBS_OUTPUT_SUCCESS};
    static void stopped(void *, calldata_t *);
    QString addVideo(const QJsonObject &track, int index, bool saveStorage);
};
