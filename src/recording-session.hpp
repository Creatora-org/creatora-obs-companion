#pragma once
#include <QJsonObject>
#include <QStringList>
#include <obs.hpp>
#include <atomic>
#include <memory>
#include <vector>

QStringList recordingEncoders(obs_encoder_type type);

class RecordingSession final {
public:
    RecordingSession();
    ~RecordingSession();
    QString start(const QJsonObject &profile);
    bool chapter(const QString &name);
    void stop();
    bool finished() const;
    bool failed() const { return result.load() != OBS_OUTPUT_SUCCESS; }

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
    std::unique_ptr<SourceAudio> sourceAudio;
    std::unique_ptr<obs_encoder_group_t, decltype(&obs_encoder_group_destroy)> group{
        obs_encoder_group_create(), obs_encoder_group_destroy};
    std::atomic<int> result{OBS_OUTPUT_SUCCESS};
    static void stopped(void *, calldata_t *);
    QString addVideo(const QJsonObject &track, int index, bool saveStorage);
};
