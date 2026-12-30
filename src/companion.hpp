#pragma once
#include <QWidget>
#include <QTimer>
#include <QJsonObject>
#include <QJsonArray>
#include <QMutex>
#include <QSet>
#include <QQueue>
#include <QHash>
#include <QElapsedTimer>
#include <QPointer>
#include <QStringList>
#include <memory>
#include <obs-frontend-api.h>
#include "bitrate-switcher.hpp"
#include "companion-io.hpp"
#include "update-target.hpp"

class EventDock;
class ChatDock;
class QLineEdit;
class QLabel;
class QPushButton;
class QCheckBox;
class QListWidget;
class QComboBox;
class QSpinBox;
class QTableWidget;
class QFormLayout;
class QMenu;
class CompanionApplications;
class LiveViewer;
class ViewerLogin;
class MultistreamDock;
class SourceRecordingDock;
class QTemporaryDir;
class QProcess;

class CreatoraCompanion final : public QWidget {
    Q_OBJECT
public:
    explicit CreatoraCompanion(QWidget *parent = nullptr);
    ~CreatoraCompanion() override;
    void shutdown();
    void registerDocks();
    QString controlSourceRecording(bool start, const QString &subfolder = {}, const QString &prefix = {});
private:
    QPointer<SourceRecordingDock> recording_;
    void registerViewers();
    void buildViewerSettings(QWidget *page);
    bool setFeature(const QString &name, bool enabled, QWidget *viewerPage);
    QSet<QString> features_;
    LiveViewer *viewer_ = nullptr;
    QTimer viewerTimer_;
    QPointer<MultistreamDock> multistream_;
    ViewerLogin *twitchLogin_ = nullptr, *youtubeLogin_ = nullptr;
    QLineEdit *videoId_ = nullptr;
    QString viewerKey_;
    QJsonObject viewerOptions_;
    void refreshViewer();
    QPointer<ChatDock> chat_;
    QPointer<EventDock> events_;
    void setChatSource(const QString &platform, const QString &url, bool native);
    QLabel *viewerStatus_ = nullptr;
    QString baseUrl_ = "https://creatora.org";
    QString deviceId_, accessToken_, refreshToken_, refreshRequestId_, pairingId_, verifier_;
    QLabel *status_ = nullptr, *pairingCode_ = nullptr, *updateInfo_ = nullptr;
    QLineEdit *urlInput_ = nullptr;
    QListWidget *allowedFilesList_ = nullptr;
    QPushButton *pairButton_ = nullptr, *connectButton_ = nullptr, *disconnectButton_ = nullptr, *unpairButton_ = nullptr;
    QCheckBox *autoConnect_ = nullptr;
    CompanionIo socket_;
    CompanionApplications *applications_ = nullptr;
    QThread backgroundThread_;
    QObject *background_ = nullptr;
#ifdef Q_OS_WIN
    QMutex allowedFileIoMutex_;
    void *allowedFileIoThread_ = nullptr;
#endif
    QTimer pairingPoll_, retryTimer_, tokenRefresh_, fileSyncTimer_;
    QTimer statusMetricsTimer_;
    QTimer controlSnapshotTimer_;
    bool controlSnapshotParts_ = false;
    struct ControlAudioMeter;
    QHash<QString, std::shared_ptr<ControlAudioMeter>> controlAudioMeters_;
    void sendControlSnapshot();
    QStringList statusMetrics_;
    QHash<QString, QCheckBox *> statusMetricOptions_;
    QPointer<QLabel> statusMetricsLabel_;
    void updateStatusMetrics();
    QSet<QString> seen_;
    QQueue<QString> seenOrder_;
    QHash<QString, qint64> recentScreenshots_;
    QHash<QString, QByteArray> lastFileHashes_;
    bool fileReadPending_ = false, screenshotPending_ = false;
    quint64 fileSession_ = 0;
    bool desiredConnected_ = false, shuttingDown_ = false, refreshing_ = false, helloAccepted_ = false;
    QJsonObject automation_;
    QJsonObject automationBase_, automationDraft_, automationCloud_;
    QJsonArray automationRelays_;
    bool automationRelayRefresh_ = false;
    bool automationManualSync_ = false, automationNeedsResync_ = false, automationResyncRequested_ = false;
    bool automationEditable_ = false, automationSaving_ = false;
    bool loadingAutomationForm_ = false, editingAutomationForm_ = false;
    double receivedAutomationVersion_ = -1;
    QString approvedStatsEndpoint_;
    QComboBox *automationSource_ = nullptr, *automationRelay_ = nullptr;
    QLineEdit *automationUrl_ = nullptr;
    QFormLayout *automationForm_ = nullptr;
    QTableWidget *automationLevels_ = nullptr;
    QSpinBox *automationDelay_ = nullptr;
    QCheckBox *automationEnabled_ = nullptr, *automationRaid_ = nullptr, *automationClose_ = nullptr;
    QPushButton *automationAdd_ = nullptr, *automationSave_ = nullptr, *automationApprove_ = nullptr;
    QPushButton *automationResync_ = nullptr;
    QMenu *automationConflictMenu_ = nullptr;
    QTimer automationSyncTimeout_;
    QLabel *automationSyncStatus_ = nullptr, *automationSourceHint_ = nullptr;
    quint64 sampleId_ = 0;
    QElapsedTimer cloudSampleWait_;
    quint64 statsReply_ = 0;
    quint64 statsGeneration_ = 0;
    QJsonArray grantedPermissions_;
    QTimer bitrateTimer_;
    QElapsedTimer bitrateClock_;
    quint64 lastOutputBytes_ = 0;
    qint64 streamStartedAtMs_ = 0;
    bool streamStartReports_ = false;
    void reportStreamStart();
    QWidget *buildReconnectTab(QWidget *parent);
    void configureReconnect();
    void clearReconnect();
    void sendOutage();
    void classifyOutage(bool receivedPong, bool attemptedPing = true);
    void updateOutageStatus();
    static void reconnectAttempt(void *data, calldata_t *);
    static void reconnectSuccess(void *data, calldata_t *);
    QSpinBox *retryDelay_ = nullptr, *retryLimit_ = nullptr;
    QCheckBox *unlimitedRetries_ = nullptr, *retryTwitch_ = nullptr, *alertChat_ = nullptr;
    QLabel *outageStatus_ = nullptr;
    QLineEdit *internetMessage_ = nullptr, *hostMessage_ = nullptr, *unknownMessage_ = nullptr;
    obs_output_t *watchedOutput_ = nullptr;
    quint64 watchGeneration_ = 0;
    bool outageActive_ = false, outageSupported_ = false;
    QString outageId_, outageDevice_, outageMessage_;
    QElapsedTimer connectionLost_;
    QElapsedTimer sinceRecovery_;
    BitrateSwitcher bitrateSwitcher_;
    QLabel *automationStatus_ = nullptr;
    int retryAttempt_ = 0;
    void setStatus(const QString &text);
    void sampleBitrate();
    void resetBitrate();
    void applyBitrate(double kbps);
    void sampleMediaMtx(const QJsonObject &sample);
    void sampleExternal(const QJsonObject &source);
    void sampleCounter(quint64 bytes);
    void sampleUnavailable(const QString &status);
    QWidget *buildAutomationTab(QWidget *parent);
    void showAutomationForm(const QJsonObject &settings);
    void appendAutomationLevel(int minimum, const QString &scene);
    void updateAutomationSourceFields();
    void updateAutomationRelays(const QString &selected);
    void requestAutomationRelays();
    void saveAutomationForm();
    void receiveAutomation(const QJsonObject &message);
    void syncAutomationDraft();
    void requestAutomationSync();
    void warnAutomationSync(const QString &details, bool conflict = false);
    void persistAutomation();
    static void frontendEvent(enum obs_frontend_event event, void *data);
    void checkForUpdates();
    void fetchUpdateFeed(bool testChannel, bool manifest, quint64 requestId,
                         std::function<void(const CompanionResponse &)> done);
    CompanionUpdate::FeedCache updateFeeds_[2];
    qint64 apiRetryAt_ = 0;
    bool showApiCooldown();
    QLabel *runtimeInfo_ = nullptr;
    void showUpdateTarget(const QString &target);
    void downloadUpdate();
    void installOnExit();
    QCheckBox *autoCheck_, *autoDownload_, *autoInstall_, *testUpdates_, *notifyUpdates_;
    QPushButton *download_, *restart_;
    QProcess *downloadProcess_ = nullptr;
    std::unique_ptr<QTemporaryDir> updateStage_;
    QString updateTag_, updateTarget_, updateReceipt_, updateProgram_;
    QStringList updateArgs_;
    bool updateReady_ = false, restartRequested_ = false;
    quint64 updateCheck_ = 0;
    void startPairing();
    void pollPairing();
    void connectNow();
    void openSocket();
    void refreshCredentials();
    void requestCredentialRefresh();
    void processCommand(const QJsonObject &command);
    void captureScreenshot(const QString &id, qint64 expiry, const QJsonObject &args);
    void takeScreenshot(const QString &id, qint64 expiry, const QJsonObject &args, std::shared_ptr<obs_source_t> showing);
    void uploadScreenshot(const QNetworkRequest &request, const QByteArray &body, const QString &id,
                          qint64 expiry, quint64 session, bool retry);
    void sendResult(const QString &id, bool ok, const QString &reason);
    void sendApplicationSnapshot();
    void request(const QString &path, const QJsonObject &body,
                 const std::function<void(int, QJsonObject)> &done,
                 const QString &bearer = {});
    void loadSettings();
    void saveSettings();
    void persistSecrets(const QJsonObject &data, std::function<void(bool)> done);
    void forgetSecrets();
    QJsonArray allowedFileInventory() const;
    void sendAllowedFileValues();
    void beginAllowedFileIo();
    void endAllowedFileIo();
    bool isSecureEndpoint() const;
    static QString randomString();
};
