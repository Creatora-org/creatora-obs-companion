#pragma once
#include <QWidget>
#include <QJsonObject>
#include <QElapsedTimer>
#include <obs-frontend-api.h>
#include <memory>
#include "recording-splitter.hpp"
#include "chapter-hotkeys.hpp"

class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QThread;
class QSettings;
class RecordingSession;

class SourceRecordingDock final : public QWidget {
public:
    SourceRecordingDock();
    ~SourceRecordingDock() override;
    void shutdown();
    void activateProfile();
    QString control(bool startRecording, const QString &subfolder = {}, const QString &prefix = {});
    bool busy() const { return session || remux || splitter.busy() || editing; }

private:
    std::unique_ptr<QSettings> settings;
    QJsonObject profiles;
    QComboBox *selector;
    QLabel *summary, *status;
    QPushButton *edit, *toggle, *pause, *mark, *split;
    RecordingSplitter splitter;
    QLineEdit *title;
    std::unique_ptr<RecordingSession> session;
    QThread *remux = nullptr;
    QElapsedTimer clock;
    qint64 pausedAt = -1, pausedMs = 0;
    enum class Trigger { Manual, Streaming, Recording };
    Trigger trigger = Trigger::Manual;
    bool closed = false, editing = false;
    obs_hotkey_id toggleKey, chapterKey;
    QJsonArray chapterPresets;
    ChapterHotkeys chapterKeys;

    QJsonObject profile() const;
    void save();
    void configure();
    void refresh();
    void showStatus(const QString &message);
    QString start(Trigger source, const QString &subfolder = {}, const QString &prefix = {});
    void chapter(const QString &name);
    void tick();
    void convert(const QString &path, const QString &extra, int64_t offsetUs);
    void loadKeys();
    static void eventCallback(obs_frontend_event, void *);
    static void hotkey(void *, obs_hotkey_id, obs_hotkey_t *, bool);
};
