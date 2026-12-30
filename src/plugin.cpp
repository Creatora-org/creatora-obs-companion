#include "companion.hpp"
#include "recording-session.hpp"
#include <obs-module.h>
#include <obs-frontend-api.h>
#include <QApplication>
#include <QPointer>
#include <QThread>
#include <QFileInfo>
#ifdef Q_OS_MACOS
#include <QDir>
#include <QSslSocket>
#endif
#include <QVersionNumber>
#include <QtGlobal>

OBS_DECLARE_MODULE()
OBS_MODULE_USE_DEFAULT_LOCALE("creatora-obs-companion", "en-US")
MODULE_EXPORT const char *obs_module_description(void) { return "Creatora secure OBS companion"; }

// The OBS_CURRENT_MODULE accessor is defined by OBS_DECLARE_MODULE in this
// translation unit. Other source files should not call obs_module_config_path.
char *creatoraModuleConfigPath(const char *file)
{
    return obs_module_get_config_path(obs_current_module(), file);
}

QString creatoraPluginPath()
{
    return QString::fromUtf8(obs_get_module_binary_path(obs_current_module()));
}

// OBS owns the dock widget after obs_frontend_add_dock_by_id().
// QPointer becomes null when OBS destroys the widget during shutdown.
static QPointer<CreatoraCompanion> companion;

bool obs_module_load(void)
{
    blog(LOG_INFO, "[Creatora] Loading companion: compiled Qt %s, runtime Qt %s", QT_VERSION_STR, qVersion());
    if (!QApplication::instance()) {
        blog(LOG_ERROR, "[Creatora] Could not initialize: QApplication instance not available");
        return false;
    }
    const auto moduleDir = QFileInfo(creatoraPluginPath()).absolutePath();
#ifdef Q_OS_MACOS
    const auto plugins = QDir::cleanPath(moduleDir + "/../PlugIns");
    QApplication::addLibraryPath(plugins);
    if (!QSslSocket::supportsSsl()) {
        blog(LOG_WARNING, "[Creatora] Qt TLS initialization failed. Plugin directory: %s, available backends: %s",
             qUtf8Printable(plugins), qUtf8Printable(QSslSocket::availableBackends().join(", ")));
    } else {
        blog(LOG_INFO, "[Creatora] Qt TLS backend: %s", qUtf8Printable(QSslSocket::activeBackend()));
    }
#else
    QApplication::addLibraryPath(moduleDir);
#endif
    companion = new CreatoraCompanion;
    if (!obs_frontend_add_dock_by_id("creatora-companion-dock", "Creatora Companion", companion)) {
        delete companion;
        companion = nullptr;
        blog(LOG_ERROR, "[Creatora] Failed to register dock creatora-companion-dock (duplicate dock ID or unsupported frontend)");
        return false;
    }
    // Save settings and close connections before OBS dismantles its UI.
    // QObject's receiver context ensures this runs only while the dock exists.
    QObject::connect(QApplication::instance(), &QCoreApplication::aboutToQuit,
                     companion.data(), [] {
                         if (companion) companion->shutdown();
                     });
    companion->registerDocks();
    blog(LOG_INFO, "[Creatora] Companion loaded (manual connection default)");
    return true;
}

static void recordingRequest(obs_data_t *request, obs_data_t *response, void *operation)
{
    auto *app = QCoreApplication::instance();
    QString error = "source_recording_disabled";
    const bool start = operation != nullptr;
    if (app && !QCoreApplication::closingDown()) {
        // Resolve the dock on the UI thread, including after a feature toggle.
        QMetaObject::invokeMethod(app, [&] {
            if (companion) error = companion->controlSourceRecording(start,
                QString::fromUtf8(obs_data_get_string(request, "subfolder")),
                QString::fromUtf8(obs_data_get_string(request, "filenamePrefix")));
        }, QThread::currentThread() == app->thread() ? Qt::DirectConnection : Qt::BlockingQueuedConnection);
    }
    obs_data_set_bool(response, "success", error.isEmpty());
    if (!error.isEmpty()) obs_data_set_string(response, "error", error.toUtf8().constData());
}

void obs_module_post_load(void)
{
    // Use the optional obs-websocket vendor API, just as the screenshot
    // request uses its proc handler. OBS owns the native CreateRecordChapter.
    calldata_t data{};
    proc_handler_call(obs_get_proc_handler(), "obs_websocket_api_get_ph", &data);
    auto *api = static_cast<proc_handler_t *>(calldata_ptr(&data, "ph"));
    calldata_free(&data);
    if (!api) return;

    calldata_t vendorData{};
    calldata_set_string(&vendorData, "name", "creatora-companion");
    proc_handler_call(api, "vendor_register", &vendorData);
    auto *vendor = calldata_ptr(&vendorData, "vendor");
    calldata_free(&vendorData);
    if (!vendor) return;

    // Layout of obs_websocket_request_callback from obs-websocket-api.h.
    struct RequestCallback {
        void (*callback)(obs_data_t *, obs_data_t *, void *);
        void *priv_data;
    };
    auto add = [api, vendor](const char *type, RequestCallback callback) {
        calldata_t registration{};
        calldata_set_ptr(&registration, "vendor", vendor);
        calldata_set_string(&registration, "type", type);
        calldata_set_ptr(&registration, "callback", &callback);
        proc_handler_call(api, "vendor_request_register", &registration);
        const bool registered = calldata_bool(&registration, "success");
        calldata_free(&registration);
        if (!registered) {
            blog(LOG_WARNING, "[Creatora] Could not register %s", type);
            return;
        }
        QObject::connect(QCoreApplication::instance(), &QCoreApplication::aboutToQuit, [api, vendor, type] {
            calldata_t removal{};
            calldata_set_ptr(&removal, "vendor", vendor);
            calldata_set_string(&removal, "type", type);
            proc_handler_call(api, "vendor_request_unregister", &removal);
            calldata_free(&removal);
        });
    };
    add("CreateRecordChapter", {RecordingSession::requestChapter, nullptr});
    add("StartRecord", {recordingRequest, vendor});
    add("StopRecord", {recordingRequest, nullptr});
}

void obs_module_unload(void)
{
    // OBS calls module unload from obs_shutdown(), after frontend teardown.
    // Do NOT call obs_frontend_remove_dock() here: that accesses an OBS main
    // window which may already have been destroyed (shutdown crash).
    // OBS owns and destroys the dock widget with its main window.
    companion = nullptr;
}
