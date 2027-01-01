#include "companion.hpp"
#include "debug-report.hpp"
#include <QPlainTextEdit>
#include "live-viewer.hpp"
#include "viewer-login.hpp"
#include "twitch-raid.hpp"
#include "multistream.hpp"
#include "source-recording.hpp"
#include "update-target.hpp"
#include <QTemporaryDir>
#include <QProcess>
#include <QApplication>
#include <QFile>
#include <QDir>
#include "companion-applications.hpp"
#include <obs.h>
#include "plugin-inventory.hpp"
#include <obs-frontend-api.h>
#include <util/platform.h>
#include <util/config-file.h>
#include <graphics/vec2.h>
#include <graphics/matrix4.h>
#include <obs-audio-controls.h>
#include <QCheckBox>
#include <QClipboard>
#include <QGuiApplication>
#include <QCloseEvent>
#include <QComboBox>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDesktopServices>
#include <QDialog>
#include <QStackedWidget>
#include <QTabBar>
#include <QFormLayout>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QDir>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QJsonArray>
#include <QJsonDocument>
#include <QStringList>
#include <QLabel>
#include <QLineEdit>
#include <QNetworkInformation>
#include <QListWidget>
#include <QMap>
#include <QMenu>
#include <QMessageBox>
#include <QMainWindow>
#include <QNetworkReply>
#include <QUrlQuery>
#include <QVersionNumber>
#include <QNetworkRequest>
#include <QPushButton>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QSettings>
#include "chat-dock.hpp"
#include "event-dock.hpp"
#ifdef CREATORA_BROWSER_PANELS
#include <browser-panel.hpp>
#endif
#include <QScopeGuard>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QStatusBar>
#include <QUrl>
#include <QVBoxLayout>
#include <QTableWidget>
#include <QPointer>
#include <QUuid>
#include <limits>
#include <QByteArray>
#include <QUrlQuery>
#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <wincrypt.h>
#endif
#include <algorithm>
#include <atomic>
#include <cmath>
#include <functional>
#include <memory>

// OBS_DECLARE_MODULE() lives in plugin.cpp, so resolve the module's path there.
char *creatoraModuleConfigPath(const char *file);
QString creatoraPluginPath();
#ifndef CREATORA_UPDATE_MODULUS
#define CREATORA_UPDATE_MODULUS ""
#endif

namespace {
#if defined(Q_OS_WIN)
constexpr auto devicePlatform = "Windows";
#elif defined(Q_OS_MACOS)
constexpr auto devicePlatform = "macOS";
#elif defined(Q_OS_LINUX)
constexpr auto devicePlatform = "Linux";
#else
constexpr auto devicePlatform = "Unknown";
#endif

#ifndef Q_OS_WIN
#if defined(Q_OS_MACOS) && defined(Q_PROCESSOR_ARM_64)
constexpr auto nativePlatform = "macos-arm64";
constexpr auto nativeLabel = "macOS (Apple Silicon)";
#elif defined(Q_OS_LINUX) && defined(Q_PROCESSOR_X86_64)
constexpr auto nativePlatform = "linux-x86_64";
constexpr auto nativeLabel = "Linux (x86_64)";
#else
constexpr auto nativePlatform = "";
constexpr auto nativeLabel = "Unsupported platform";
#endif
#endif

obs_sceneitem_t *findControlItem(obs_scene_t *scene, const QJsonObject &args)
{
    const auto groups = args.value("groups").toArray();
    if (groups.size() > 20) return nullptr;
    for (const auto &group : groups) {
        bool valid = false;
        const auto id = group.toString().toLongLong(&valid);
        auto *item = scene && valid && id > 0 ? obs_scene_find_sceneitem_by_id(scene, id) : nullptr;
        if (!item || !obs_sceneitem_is_group(item)) return nullptr;
        scene = obs_sceneitem_group_get_scene(item);
    }
    if (!scene) return nullptr;
    if (!args.contains("itemId"))
        return groups.isEmpty() ? obs_scene_find_source(scene, args.value("source").toString().toUtf8().constData()) : nullptr;
    bool valid = false;
    const auto id = args.value("itemId").toString().toLongLong(&valid);
    return valid && id > 0 ? obs_scene_find_sceneitem_by_id(scene, id) : nullptr;
}

const struct {
    const char *id;
    const char *label;
} statusMetricsOptions[] = {
    {"ram", "OBS RAM usage"},
    {"render", "Frames missed due to rendering lag"},
    {"encoding", "Frames skipped due to encoding lag"},
    {"network", "Stream frames dropped due to network"},
    {"renderTime", "Average frame render time"}
};

QString frameMetric(const QString &label, qint64 count, qint64 total)
{
    const double percent = total > 0 ? 100.0 * count / total : 0.0;
    return QString("%1 %2 (%3%)").arg(label).arg(count).arg(percent, 0, 'f', 1);
}
constexpr bool bitrateSwitchesAfterStableSamples()
{
    BitrateSwitcher state;
    if (state.observe(2, 2) || state.observe(4, 2)) return false;
    state.interrupt();
    if (state.observe(4, 2) || !state.observe(4, 2)) return false;
    state.applied = 4;
    return !state.observe(4, 2) && !state.observe(0, 2) && state.observe(0, 2);
}
static_assert(bitrateSwitchesAfterStableSamples());

QJsonObject comparableAutomation(QJsonObject settings)
{
    settings.remove("version");
    settings.remove("deviceId");
    return settings;
}

QString statsEndpointKey(const QJsonObject &source)
{
    const auto url = source.value("url").toString();
    if (url.isEmpty()) return {};
    return QString::fromLatin1(QCryptographicHash::hash(
        (source.value("type").toString() + '\n' + url).toUtf8(), QCryptographicHash::Sha256).toHex());
}

QString switchScene(const QString &name)
{
    if (name.isEmpty() || name.size() > 256) return "invalid_scene";
    obs_source_t *scene = obs_get_source_by_name(name.toUtf8().constData());
    if (!scene) return "scene_not_found";
    const bool valid = obs_source_get_type(scene) == OBS_SOURCE_TYPE_SCENE;
    if (valid) obs_frontend_set_current_scene(scene);
    obs_source_release(scene);
    return valid ? QStringLiteral("ok") : QStringLiteral("not_a_scene");
}

QString activatePanicScene(const QJsonObject &args)
{
    const auto sceneName = args.value("scene").toString().toUtf8();
    const auto cameraName = args.value("camera").toString().toUtf8();
    const auto micName = args.value("microphone").toString().toUtf8();
    if (sceneName.isEmpty() || cameraName.isEmpty() || micName.isEmpty() ||
        sceneName.size() > 1024 || cameraName.size() > 1024 || micName.size() > 1024)
        return "invalid_arguments";

    using Source = std::unique_ptr<obs_source_t, decltype(&obs_source_release)>;
    Source sceneSource(obs_get_source_by_name(sceneName.constData()), obs_source_release);
    Source camera(obs_get_source_by_name(cameraName.constData()), obs_source_release);
    Source mic(obs_get_source_by_name(micName.constData()), obs_source_release);
    auto *scene = sceneSource ? obs_scene_from_source(sceneSource.get()) : nullptr;
    if (!scene || obs_source_get_type(sceneSource.get()) != OBS_SOURCE_TYPE_SCENE) return "scene_not_found";
    if (!camera || obs_source_get_type(camera.get()) != OBS_SOURCE_TYPE_INPUT ||
        !(obs_source_get_output_flags(camera.get()) & OBS_SOURCE_VIDEO)) return "camera_not_found";
    if (!mic || obs_source_get_type(mic.get()) != OBS_SOURCE_TYPE_INPUT ||
        !(obs_source_get_output_flags(mic.get()) & OBS_SOURCE_AUDIO) ||
        (obs_source_get_output_flags(mic.get()) & OBS_SOURCE_VIDEO)) return "microphone_not_found";

    struct Selection {
        obs_source_t *camera;
        obs_source_t *mic;
        obs_sceneitem_t *cameraItem = nullptr;
        obs_sceneitem_t *micItem = nullptr;
    } selected{camera.get(), mic.get()};
    obs_scene_enum_items(scene, [](obs_scene_t *, obs_sceneitem_t *item, void *data) {
        auto &selection = *static_cast<Selection *>(data);
        auto *source = obs_sceneitem_get_source(item);
        if (source == selection.camera) selection.cameraItem = item;
        if (source == selection.mic) selection.micItem = item;
        return true;
    }, &selected);
    if (!selected.cameraItem) return "camera_not_in_scene";
    bool globalMic = false;
    for (uint32_t index = 1; index < MAX_CHANNELS; ++index) {
        Source output(obs_get_output_source(index), obs_source_release);
        if (output.get() == mic.get()) globalMic = true;
    }
    if (!selected.micItem && !globalMic) return "microphone_not_in_scene";

    Source transition(obs_get_output_source(0), obs_source_release);
    if (!transition) return "transition_not_found";
    const auto transitionTime = obs_transition_get_time(transition.get());
    if (transitionTime > 0.0f && transitionTime < 1.0f) return "transition_in_progress";
    obs_frontend_source_list transitions{};
    obs_frontend_get_transitions(&transitions);
    QByteArray cut;
    for (size_t index = 0; index < transitions.sources.num; ++index) {
        auto *source = transitions.sources.array[index];
        if (qstrcmp(obs_source_get_id(source), "cut_transition") == 0) {
            cut = obs_source_get_name(source);
            break;
        }
    }
    obs_frontend_source_list_free(&transitions);
    if (cut.isEmpty()) return "cut_transition_not_found";

    obs_enum_sources([](void *data, obs_source_t *source) {
        if (obs_source_get_output_flags(source) & OBS_SOURCE_AUDIO)
            obs_source_set_muted(source, source != data);
        return true;
    }, mic.get());
    for (uint32_t index = 1; index < MAX_CHANNELS; ++index) {
        Source output(obs_get_output_source(index), obs_source_release);
        if (output && (obs_source_get_output_flags(output.get()) & OBS_SOURCE_AUDIO))
            obs_source_set_muted(output.get(), output.get() != mic.get());
    }
    obs_scene_enum_items(scene, [](obs_scene_t *, obs_sceneitem_t *item, void *data) {
        const auto &selection = *static_cast<Selection *>(data);
        obs_sceneitem_set_visible(item, item == selection.cameraItem || item == selection.micItem);
        return true;
    }, &selected);
    std::unique_ptr<obs_data_t, decltype(&obs_data_release)> settings(
        obs_source_get_private_settings(sceneSource.get()), obs_data_release);
    const bool hadOverride = obs_data_has_user_value(settings.get(), "transition");
    const QByteArray previousTransition = obs_data_get_string(settings.get(), "transition");
    obs_data_set_string(settings.get(), "transition", cut.constData());
    obs_frontend_set_current_scene(sceneSource.get());
    if (hadOverride) obs_data_set_string(settings.get(), "transition", previousTransition.constData());
    else obs_data_unset_user_value(settings.get(), "transition");
    return "ok";
}

// Use OBS's own config root: a portable OBS installation keeps this file
// alongside its own config, independently of other OBS installations.
std::unique_ptr<QSettings> companionSettings()
{
    char *rawPath = creatoraModuleConfigPath("settings.ini");
    if (!rawPath) {
        blog(LOG_ERROR, "[Creatora] Unable to resolve OBS plugin configuration path");
        return {};
    }
    const QString path = QString::fromUtf8(rawPath);
    bfree(rawPath);
    if (!QDir().mkpath(QFileInfo(path).absolutePath())) {
        blog(LOG_ERROR, "[Creatora] Unable to create OBS plugin configuration directory");
        return {};
    }
    auto settings = std::make_unique<QSettings>(path, QSettings::IniFormat);
    // Only migrate when this OBS instance has no configuration yet. This also
    // handles an empty settings.ini without overwriting populated settings.
    // The old QSettings constructor is deliberately used only for migration.
    if (settings->status() == QSettings::NoError && settings->allKeys().isEmpty()) {
        QSettings legacy("Creatora", "CreatoraObsCompanion");
        legacy.setFallbacksEnabled(false);
        // Copy only keys used by previous releases. Preserve the DPAPI blob
        // without decrypting it, and keep the original settings untouched.
        static const char *const keys[] = {
            "url", "auto_connect", "allowed_files", "encrypted_credentials"
        };
        int imported = 0;
        for (const char *key : keys) {
            if (!legacy.contains(QLatin1String(key))) continue;
            settings->setValue(QLatin1String(key), legacy.value(QLatin1String(key)));
            ++imported;
        }
        if (imported > 0) {
            settings->sync();
            if (settings->status() == QSettings::NoError) {
                blog(LOG_INFO, "[Creatora] Imported legacy global settings into OBS-local config");
            } else {
                blog(LOG_ERROR, "[Creatora] Failed to persist migrated OBS-local settings");
            }
        }
    }
    return settings;
}

constexpr int kMaxReplyBytes = 32768;
constexpr int kMaxClockSkewMs = 5000;
constexpr int kMaxScreenshotBytes = 2000000;
#ifndef CREATORA_PLUGIN_VERSION
#define CREATORA_PLUGIN_VERSION "0.0.0"
#endif

QJsonArray jsonNames(QStringList names)
{
    std::sort(names.begin(), names.end(), [](const QString &left, const QString &right) {
        return left.compare(right, Qt::CaseInsensitive) < 0;
    });
    names.removeDuplicates();
    QJsonArray result;
    for (const auto &name : names) result.append(name);
    return result;
}

void setAllowedFileLabel(QListWidgetItem *item, const QString &name, const QString &path)
{
    item->setData(Qt::UserRole + 2, name);
    item->setText(QString("%1 (%2)").arg(name, path));
    item->setToolTip(path);
}

QJsonObject obsInventory()
{
    QStringList scenes, sources, inputs;
    obs_frontend_source_list sceneList{};
    obs_frontend_get_scenes(&sceneList);
    for (size_t index = 0; index < sceneList.sources.num; ++index) {
        const char *name = obs_source_get_name(sceneList.sources.array[index]);
        if (name && *name) scenes.append(QString::fromUtf8(name));
    }
    obs_frontend_source_list_free(&sceneList);
    struct InventoryLists { QStringList *sources; QStringList *inputs; } lists{&sources, &inputs};
    obs_enum_sources([](void *data, obs_source_t *source) {
        auto *inventory = static_cast<InventoryLists *>(data);
        const char *name = obs_source_get_name(source);
        if (!name || !*name || obs_source_get_type(source) == OBS_SOURCE_TYPE_SCENE) return true;
        inventory->sources->append(QString::fromUtf8(name));
        if (obs_source_get_output_flags(source) & OBS_SOURCE_AUDIO)
            inventory->inputs->append(QString::fromUtf8(name));
        return true;
    }, &lists);
    return {{"scenes", jsonNames(scenes)}, {"sources", jsonNames(sources)}, {"inputs", jsonNames(inputs)}};
}
#ifndef CREATORA_RELEASE_REPOSITORY
#define CREATORA_RELEASE_REPOSITORY ""
#endif

// OBS WebSocket exposes its request API to in-process OBS plugins via the
// global OBS proc handler. This does not require a second local socket/password.
struct ScreenshotResponse {
    unsigned int status_code;
    char *comment;
    char *response_data;
};

QJsonObject obsScreenshot(const QJsonObject &args, QString &error)
{
    proc_handler_t *global = obs_get_proc_handler();
    calldata_t getApi{};
    if (!global || !proc_handler_call(global, "obs_websocket_api_get_ph", &getApi)) {
        error = "OBS WebSocket unavailable";
        calldata_free(&getApi);
        return {};
    }
    auto *handler = static_cast<proc_handler_t *>(calldata_ptr(&getApi, "ph"));
    calldata_free(&getApi);
    if (!handler) { error = "OBS WebSocket unavailable"; return {}; }

    QJsonObject request{{"sourceName", args.value("source_name")},
        {"imageFormat", args.value("image_format")},
        {"imageWidth", args.value("image_width")},
        {"imageHeight", args.value("image_height")},
        {"imageCompressionQuality", args.value("image_compression_quality")}};
    const QByteArray json = QJsonDocument(request).toJson(QJsonDocument::Compact);
    calldata_t data{};
    calldata_set_string(&data, "request_type", "GetSourceScreenshot");
    calldata_set_string(&data, "request_data", json.constData());
    const bool called = proc_handler_call(handler, "call_request", &data);
    auto *response = static_cast<ScreenshotResponse *>(calldata_ptr(&data, "response"));
    QJsonObject result;
    if (called && response && response->status_code == 100 && response->response_data) {
        const auto parsed = QJsonDocument::fromJson(QByteArray(response->response_data));
        if (parsed.isObject()) result = parsed.object();
        else error = "OBS screenshot failed";
    } else error = response && response->status_code == 600 ? "Source not found" : "OBS screenshot failed";
    if (response) {
        if (response->comment) bfree(response->comment);
        if (response->response_data) bfree(response->response_data);
        bfree(response);
    }
    calldata_free(&data);
    return result;
}

bool isUuid(const QString &text)
{
    static const QRegularExpression re("^[0-9a-fA-F]{8}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{12}$");
    return re.match(text).hasMatch() && !QUuid(text).isNull();
}

bool validUploadPath(const QString &path, const QString &captureId)
{
    const QString expected = "/api/obs-companion/v1/polaroid/captures/" + captureId + "/upload";
    // Exact match excludes URL schemes, hosts, escapes, traversal, query and fragment.
    return path == expected;
}

bool validScreenshotArgs(const QString &id, const QJsonObject &args)
{
    const QString captureId = args.value("capture_id").toString();
    const QString name = args.value("source_name").toString();
    const QString format = args.value("image_format").toString();
    const QString token = args.value("upload_token").toString();
    static const QRegularExpression tokenRe("^[A-Za-z0-9_-]{43}$");
    auto numberInRange = [&args](const char *key, int lo, int hi) {
        const auto value = args.value(QLatin1String(key));
        return value.isDouble() && value.toDouble() >= lo && value.toDouble() <= hi &&
               value.toDouble() == int(value.toDouble());
    };
    return isUuid(id) && isUuid(captureId) && !name.trimmed().isEmpty() && name.size() <= 256 &&
           (format == "png" || format == "jpeg") &&
           numberInRange("image_width", 160, 1920) && numberInRange("image_height", 90, 1080) &&
           numberInRange("image_compression_quality", 30, 100) &&
           validUploadPath(args.value("upload_path").toString(), captureId) &&
           tokenRe.match(token).hasMatch();
}

// Per-OS-user credential encryption. Windows only for this initial release.
QByteArray protect(QByteArray data)
{
#ifdef Q_OS_WIN
    DATA_BLOB in{DWORD(data.size()), reinterpret_cast<BYTE *>(data.data())};
    DATA_BLOB out{};
    if (!CryptProtectData(&in, L"Creatora OBS Companion", nullptr, nullptr, nullptr,
                          CRYPTPROTECT_UI_FORBIDDEN, &out)) return {};
    QByteArray encrypted(reinterpret_cast<char *>(out.pbData), int(out.cbData));
    LocalFree(out.pbData);
    return encrypted;
#else
    Q_UNUSED(data);
    return {};
#endif
}
QByteArray unprotect(QByteArray data)
{
#ifdef Q_OS_WIN
    DATA_BLOB in{DWORD(data.size()), reinterpret_cast<BYTE *>(data.data())};
    DATA_BLOB out{};
    if (!CryptUnprotectData(&in, nullptr, nullptr, nullptr, nullptr,
                            CRYPTPROTECT_UI_FORBIDDEN, &out)) return {};
    QByteArray plain(reinterpret_cast<char *>(out.pbData), int(out.cbData));
    LocalFree(out.pbData);
    return plain;
#else
    Q_UNUSED(data);
    return {};
#endif
}
bool writeProtectedSetting(const QString &key, const QJsonObject &data)
{
    const QByteArray cipher = protect(QJsonDocument(data).toJson(QJsonDocument::Compact));
    auto settings = companionSettings();
    if (!settings || cipher.isEmpty()) return false;
    settings->setValue(key, cipher.toBase64());
    settings->sync();
    return settings->status() == QSettings::NoError;
}
}

bool saveMultistreamSettings(const QJsonObject &data)
{
    return writeProtectedSetting("encrypted_multistream", data);
}

bool loadMultistreamSettings(QJsonObject &data)
{
    auto settings = companionSettings();
    if (!settings || settings->status() != QSettings::NoError) return false;
    if (!settings->contains("encrypted_multistream")) return true;
    const auto encrypted = settings->value("encrypted_multistream").toByteArray();
    const auto document = QJsonDocument::fromJson(unprotect(QByteArray::fromBase64(encrypted)));
    if (!document.isObject()) return false;
    data = document.object();
    return true;
}

QString CreatoraCompanion::randomString()
{
    quint32 words[8]{};
    // QRandomGenerator::system is backed by the OS entropy source.
    QRandomGenerator::system()->fillRange(words, 8);
    QByteArray bytes(reinterpret_cast<const char *>(words), sizeof(words));
    return QString::fromLatin1(bytes.toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals));
}

static QWidget *createChatBrowser(QWidget *parent, const QString &url)
{
#ifdef CREATORA_BROWSER_PANELS
    std::unique_ptr<QCef> cef(obs_browser_init_panel());
    if (cef && obs_browser_qcef_version() >= 2) {
        cef->init_browser();
        return cef->create_widget(parent, url.toStdString());
    }
#else
    Q_UNUSED(parent)
    Q_UNUSED(url)
#endif
    return nullptr;
}

void CreatoraCompanion::setChatSource(const QString &platform, const QString &url, bool)
{
    if (!chat_) return;
    if (chat_->property(platform.toLatin1().constData()).toString() == url) return;
    chat_->setProperty(platform.toLatin1().constData(), url);
    if (!url.isEmpty()) {
        auto *page = new QWidget(chat_);
        auto *layout = new QVBoxLayout(page);
        layout->setContentsMargins(0, 0, 0, 0);
        if (auto *browser = createChatBrowser(page, url)) layout->addWidget(browser);
        if (!layout->count()) {
            auto *open = new QPushButton("Open " + platform + " chat in browser", page);
            connect(open, &QPushButton::clicked, page, [url] { QDesktopServices::openUrl(QUrl(url)); });
            layout->addWidget(open);
        }
        chat_->setPanel(platform, page);
    } else chat_->setPanel(platform, nullptr);
}

void CreatoraCompanion::registerViewers()
{
    auto add = [this](const char *id, const char *title, bool chat) {
        auto *panel = new QWidget;
        auto *layout = new QVBoxLayout(panel);
        layout->setContentsMargins(4, 4, 4, 4);
        if (chat) {
            chat_ = new ChatDock(panel);
            layout->addWidget(chat_);
            layout->addWidget(chat_->composer(panel));
        } else {
            events_ = new EventDock(panel, [this](const QJsonObject &options) {
                return !viewerKey_.isEmpty() && writeProtectedSetting(viewerKey_ + "-Events", options);
            });
            layout->addWidget(events_);
        }
        if (!obs_frontend_add_dock_by_id(id, title, panel)) {
            delete panel;
            blog(LOG_WARNING, "[Creatora] Failed to register %s", title);
        }
    };
    if (!chat_ && features_.contains("Chat")) add("creatora-chat", "Creatora Chat", true);
    if (!events_ && features_.contains("Events")) add("creatora-events", "Creatora Events", false);
    if (!chat_ && !events_) return;
    viewer_ = new LiveViewer(!chat_.isNull(), !events_.isNull(), this);
    if (chat_) {
        connect(viewer_, &LiveViewer::chatMessage, chat_, &ChatDock::append);
        connect(viewer_, &LiveViewer::badgeReady, chat_, &ChatDock::badgeReady);
        connect(viewer_, &LiveViewer::sent, chat_, &ChatDock::sent);
        connect(viewer_, &LiveViewer::raidControls, chat_, &ChatDock::showRaidControls);
        connect(chat_, &ChatDock::openRaidControls, viewer_, [this](const QUrl &url) {
            if (auto *existing = chat_->findChild<QDialog *>("creatoraRaidControls")) {
                if (existing->property("chatUrl").toUrl() == url && existing->isVisible()) {
                    existing->raise();
                    existing->activateWindow();
                    return;
                }
                existing->close();
            }
            auto *dialog = new QDialog(chat_);
            dialog->setObjectName("creatoraRaidControls");
            dialog->setProperty("chatUrl", url);
            dialog->setAttribute(Qt::WA_DeleteOnClose);
            dialog->setWindowTitle("Twitch raid controls");
            auto *browser = createChatBrowser(dialog, url.toString());
            if (!browser) {
                delete dialog;
                QDesktopServices::openUrl(url);
                return;
            }
            auto *layout = new QVBoxLayout(dialog);
            auto *hint = new QLabel("Sign in as the broadcaster and select Raid Now at the top of Twitch chat.", dialog);
            hint->setWordWrap(true);
            layout->addWidget(hint);
            layout->addWidget(browser, 1);
            auto *open = new QPushButton("Open in browser", dialog);
            connect(open, &QPushButton::clicked, dialog, [url] { QDesktopServices::openUrl(url); });
            layout->addWidget(open);
            dialog->resize(440, 600);
            dialog->show();
        });
        connect(chat_, &ChatDock::sendChat, viewer_, [this](const QString &platform, const QString &text) {
            auto *login = platform == "Twitch" ? twitchLogin_ : youtubeLogin_;
            if (!login->canSend()) {
                chat_->sent(platform == "Twitch" && TwitchRaid::matches(text) ? QString(TwitchRaid::accessHint)
                    : "Enable " + platform + " in Settings → Viewer → Chat access.");
                return;
            }
            viewer_->sendChat(platform, text);
        });
        connect(viewer_, &LiveViewer::removed, chat_, &ChatDock::removeMessage);
        connect(viewer_, &LiveViewer::moderationError, chat_, [this](const QString &reason) {
            QMessageBox::warning(chat_, "Moderation", reason);
        });
        connect(chat_, &ChatDock::moderate, viewer_, [this](const QString &platform, const QString &room,
                                                       const QString &id, const QString &author, const QString &action, const QString &reason) {
            auto *login = platform == "Twitch" ? twitchLogin_ : youtubeLogin_;
            if (!login->moderationGranted() || (action == "warn" && !login->canWarn())) {
                QMessageBox::information(chat_, "Moderation", "Open Settings → Viewer → " + platform + " → Chat access → Send messages and moderate.");
                return;
            }
            viewer_->moderate(platform, room, id, author, action, reason);
        });
        connect(chat_, &ChatDock::saveOptions, viewer_, [this](const QJsonObject &options) {
            if (viewerKey_.isEmpty() || !writeProtectedSetting(viewerKey_ + "-Chat", options)) {
                QMessageBox::warning(chat_, "Chat settings", "Could not save chat settings for this profile.");
                return;
            }
            chat_->configure(options);
        });
    }
    connect(viewer_, &LiveViewer::chatSource, this, &CreatoraCompanion::setChatSource);
    connect(viewer_, &LiveViewer::status, viewerStatus_, &QLabel::setText);
    connect(viewer_, &LiveViewer::twitchPermissions, this, [this](const QStringList &missing) {
        QStringList names;
        for (const auto &entry : missing) names << entry.section(" (", 0, 0);
        if (events_) events_->setPlaceholderText(missing.isEmpty() ? "Waiting for live activity…"
            : "Twitch permissions needed for " + names.join(", ") + ".\nSettings → Viewer → Reconnect Twitch");
    });
    connect(viewer_, &LiveViewer::unauthorized, this, [this](bool twitch) {
        (twitch ? twitchLogin_ : youtubeLogin_)->refresh();
    });
    if (events_) connect(viewer_, &LiveViewer::item, events_, &EventDock::append);
}

QString CreatoraCompanion::controlSourceRecording(bool start, const QString &subfolder, const QString &prefix)
{
    if (shuttingDown_ || !recording_) return "source_recording_disabled";
    return recording_->control(start, subfolder, prefix);
}

void CreatoraCompanion::registerDocks()
{
    auto add = [](auto *dock, const char *id, const char *title) {
        if (!obs_frontend_add_dock_by_id(id, title, dock)) {
            delete dock;
            blog(LOG_WARNING, "[Creatora] Failed to register %s", title);
            return;
        }
        QObject::connect(QCoreApplication::instance(), &QCoreApplication::aboutToQuit, dock, [dock] { dock->shutdown(); });
    };
    if (!recording_ && features_.contains("Source Recording")) {
        recording_ = new SourceRecordingDock;
        add(recording_.data(), "creatora-source-recording", "Creatora Source Recording");
    }
    if (!multistream_ && features_.contains("Multistream")) {
        multistream_ = new MultistreamDock;
        add(multistream_.data(), "creatora-multistream-dock", "Creatora Multistream");
    }
    if (!viewer_) registerViewers();
}

void CreatoraCompanion::buildViewerSettings(QWidget *container)
{
    auto *layout = container->layout();
    if (layout->count()) {
        auto *item = layout->takeAt(0);
        delete item->widget();
        delete item;
    }
    twitchLogin_ = youtubeLogin_ = nullptr;
    viewerStatus_ = nullptr;
    videoId_ = nullptr;
    if (!features_.contains("Chat") && !features_.contains("Events")) return;
    auto *page = new QWidget(container);
    layout->addWidget(page);
    auto *form = new QFormLayout(page);
    viewerStatus_ = new QLabel("Checking connected accounts…", page);
    viewerStatus_->setTextFormat(Qt::PlainText);
    viewerStatus_->setWordWrap(true);
    form->addRow(viewerStatus_);
    auto loginRow = [this, page, form](bool twitch) {
        auto *login = new ViewerLogin(twitch, features_.contains("Chat"), features_.contains("Events"),
                                      writeProtectedSetting, page);
        form->addRow(login);
        connect(login, &ViewerLogin::changed, this, &CreatoraCompanion::refreshViewer);
        return login;
    };
    twitchLogin_ = loginRow(true);
    youtubeLogin_ = loginRow(false);
    videoId_ = new QLineEdit(page);
    videoId_->setPlaceholderText("Fallback only · sign in for automatic live detection");
    form->addRow("YouTube live video", videoId_);
    auto *apply = new QPushButton("Save live link", page);
    form->addRow(apply);
    connect(apply, &QPushButton::clicked, this, [this] {
        if (viewerKey_.isEmpty()) return;
        const auto video = LiveViewer::youtubeVideoId(videoId_->text());
        if (!videoId_->text().trimmed().isEmpty() && video.isEmpty()) {
            QMessageBox::warning(this, "Viewer", "Enter a YouTube live link or 11-character video ID.");
            return;
        }
        const QJsonObject options{{"video", video}};
        if (!writeProtectedSetting(viewerKey_, options)) {
            QMessageBox::warning(this, "Viewer", "Could not save encrypted viewer settings.");
            return;
        }
        videoId_->setText(video);
        viewerOptions_ = options;
        refreshViewer();
    });
}

bool CreatoraCompanion::setFeature(const QString &name, bool enabled, QWidget *viewerPage)
{
    if (shuttingDown_) return false;
    if (name == "Applications" && !applications_->setFeatureEnabled(enabled)) return false;
    if (!enabled) {
        if (name == "Multistream" && multistream_) {
            if (multistream_->busy()) return false;
            multistream_->shutdown();
            obs_frontend_remove_dock("creatora-multistream-dock");
            multistream_ = nullptr;
        } else if (name == "Source Recording" && recording_) {
            if (recording_->busy()) return false;
            recording_->shutdown();
            obs_frontend_remove_dock("creatora-source-recording");
            recording_ = nullptr;
        }
        features_.remove(name);
    } else {
        features_.insert(name);
    }
    if (name == "Chat" || name == "Events") {
        viewerTimer_.stop();
        delete viewer_;
        viewer_ = nullptr;
        viewerKey_.clear();
        if (!enabled && name == "Chat" && chat_) {
            obs_frontend_remove_dock("creatora-chat");
            chat_ = nullptr;
        }
        if (!enabled && name == "Events" && events_) {
            obs_frontend_remove_dock("creatora-events");
            events_ = nullptr;
        }
        buildViewerSettings(viewerPage);
        registerViewers();
        if (enabled && (name == "Chat" ? !chat_ : !events_)) {
            features_.remove(name);
            delete viewer_;
            viewer_ = nullptr;
            buildViewerSettings(viewerPage);
            registerViewers();
        }
        if (viewer_) {
            refreshViewer();
            viewerTimer_.start(15000);
        }
        return enabled == features_.contains(name);
    } else if (name == "Multistream" || name == "Source Recording") {
        if (enabled) registerDocks();
        if (enabled && (name == "Multistream" ? !multistream_ : !recording_)) {
            features_.remove(name);
            return false;
        }
        if (name == "Multistream") refreshViewer();
        if (name == "Source Recording" && enabled) recording_->activateProfile();
    } else if (name == "Status bar") {
        updateStatusMetrics();
    } else if (name == "Allowed files") {
        if (enabled) fileSyncTimer_.start();
        else fileSyncTimer_.stop();
        lastFileHashes_.clear();
        // The server receives the file inventory in the connection handshake.
        if (socket_.state() == QAbstractSocket::ConnectedState) socket_.close();
    } else if (name == "Stream automation") {
        resetBitrate();
        if (enabled) {
            bitrateTimer_.start(1000);
            if (helloAccepted_) requestAutomationSync();
        } else {
            bitrateTimer_.stop();
            automationSyncTimeout_.stop();
            automationSaving_ = false;
            automation_ = {};
        }
    } else if (name == "Applications") {
        applications_->setRemoteConnected(enabled && helloAccepted_ &&
            grantedPermissions_.contains(QJsonValue(QStringLiteral("application.manage"))));
        if (enabled) sendApplicationSnapshot();
        else if (helloAccepted_) socket_.sendTextMessage(QStringLiteral("{\"type\":\"application.snapshot\",\"applications\":[]}"));
    }
    return true;
}

void CreatoraCompanion::refreshViewer()
{
    if (!viewer_ || shuttingDown_) return;
    auto *profile = obs_frontend_get_profile_config();
    if (!profile) return;
    char *raw = obs_frontend_get_current_profile_path();
    if (!raw) return;
    const auto key = "viewer/" + QString::fromLatin1(QCryptographicHash::hash(QByteArray(raw), QCryptographicHash::Sha256).toHex());
    bfree(raw);
    if (viewerKey_ != key) {
        viewerKey_ = key;
        auto settings = companionSettings();
        auto read = [&settings](const QString &name) {
            if (!settings) return QJsonObject{};
            const auto data = settings->value(name).toByteArray();
            if (data.isEmpty()) return QJsonObject{};
            return QJsonDocument::fromJson(unprotect(QByteArray::fromBase64(data))).object();
        };
        viewerOptions_ = {{"video", read(key)["video"].toString()}};
        if (chat_) chat_->configure(read(key + "-Chat"));
        if (events_) events_->configure(read(key + "-Events"));
        twitchLogin_->load(key + "-Twitch", read(key + "-Twitch"), read(key + "-Twitch-Access")["mode"].toString());
        youtubeLogin_->load(key + "-YouTube", read(key + "-YouTube"), read(key + "-YouTube-Access")["mode"].toString());
        videoId_->setText(viewerOptions_["video"].toString());
    }
    const auto twitch = twitchLogin_->accessToken();
    const auto youtube = youtubeLogin_->accessToken();
    const auto target = multistream_ ? multistream_->youtubeTarget() : MultistreamDock::YouTubeTarget{};
    auto video = viewerOptions_["video"].toString();
    if (video.isEmpty()) video = target.videoId;
    // Match a running output. Otherwise discover the signed-in channel’s active broadcast.
    const bool useTarget = target.running || youtube.isEmpty();
    viewer_->configure(twitch, youtube, {}, video,
                       useTarget ? target.keyDigest : QByteArray{});
}

CreatoraCompanion::CreatoraCompanion(QWidget *parent) : QWidget(parent)
{
    background_ = new QObject;
    background_->moveToThread(&backgroundThread_);
    backgroundThread_.setObjectName("Creatora background");
    connect(&backgroundThread_, &QThread::finished, background_, &QObject::deleteLater);
    backgroundThread_.start();
    setObjectName("CreatoraCompanion");
    auto *layout = new QVBoxLayout(this);
    status_ = new QLabel("Disconnected", this);
    status_->setWordWrap(true);
    layout->addWidget(status_);
    auto *settings = new QDialog(this, Qt::Window);
    settings->setWindowTitle("Creatora Companion settings");
    settings->resize(780, 520);
    auto *settingsLayout = new QHBoxLayout(settings);
    auto *sidebar = new QListWidget(settings);
    sidebar->setAccessibleName("Settings navigation");
    sidebar->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    sidebar->setSpacing(2);
    settingsLayout->addWidget(sidebar);
    auto *content = new QVBoxLayout;
    settingsLayout->addLayout(content, 1);
    auto *heading = new QLabel(settings);
    auto headingFont = heading->font();
    headingFont.setBold(true);
    heading->setFont(headingFont);
    heading->setMargin(8);
    content->addWidget(heading);
    auto *pages = new QStackedWidget(settings);
    content->addWidget(pages, 1);
    auto addPage = [sidebar, pages](QWidget *page, const QString &name) {
        auto *item = new QListWidgetItem(name, sidebar);
        const auto metrics = sidebar->fontMetrics();
        item->setSizeHint(QSize(metrics.horizontalAdvance(name) + 32, metrics.height() + 18));
        return pages->addWidget(page);
    };
    auto *general = new QWidget(pages);
    auto *generalLayout = new QVBoxLayout(general);
    addPage(general, "Connection");
    auto *features = new QWidget(pages);
    addPage(features, "Features");
    auto *choices = new QVBoxLayout(features);
    auto *viewerPage = new QWidget(pages);
    auto *viewerLayout = new QVBoxLayout(viewerPage);
    viewerLayout->setContentsMargins(0, 0, 0, 0);
    auto *hint = new QLabel("Open enabled docks from the OBS Docks menu. Auto reconnect applies from the next stream start. Other changes apply immediately.", features);
    hint->setWordWrap(true);
    choices->addWidget(hint);
    auto config = companionSettings();
    const bool upgrading = config && (config->contains("url") || config->contains("encrypted_credentials"));
    for (QString name : QStringList{"Chat", "Events", "Multistream", "Source Recording", "Allowed files", "Stream automation", "Auto reconnect main stream", "Applications", "Status bar"}) {
        const bool dock = name == "Chat" || name == "Events" || name == "Multistream" || name == "Source Recording";
        auto *box = new QCheckBox(dock ? name + " (as separate dock)" : name, features);
        const bool reconnect = name == "Auto reconnect main stream";
        if (reconnect)
            box->setToolTip("Configure automatic retries and Twitch chat alerts in the settings sidebar.");
        choices->addWidget(box);
        const auto key = "features/" + name;
        const bool legacy = name == "Multistream" ? config && config->contains("encrypted_multistream")
            : upgrading && !reconnect && name != "Chat" && name != "Events" && name != "Source Recording";
        if (config && !config->contains(key)) config->setValue(key, legacy);
        if (config && config->value(key).toBool()) {
            features_.insert(name);
            box->setChecked(true);
        }
        connect(box, &QCheckBox::toggled, this, [this, key, box, name, sidebar, viewerPage](bool checked) {
            if (!setFeature(name, checked, viewerPage)) {
                const QSignalBlocker block(box);
                box->setChecked(!checked);
                QMessageBox::warning(this, name, checked ? "OBS could not register this dock."
                    : "Wait for active work to finish before disabling this feature.");
                return;
            }
            for (int i = 0; i < sidebar->count(); ++i) {
                auto *item = sidebar->item(i);
                if (item->text() == name) item->setHidden(!checked);
                if (item->text() == "Viewer")
                    item->setHidden(!features_.contains("Chat") && !features_.contains("Events"));
            }
            if (auto settings = companionSettings()) settings->setValue(key, checked);
        });
    }
    choices->addStretch();
    auto *updates = new QWidget(pages);
    auto *updateLayout = new QVBoxLayout(updates);
    auto *updateRow = new QHBoxLayout;
    updateInfo_ = new QLabel(QString("Version %1").arg(QStringLiteral(CREATORA_PLUGIN_VERSION)), this);
    updateInfo_->setWordWrap(true);
    updateInfo_->setTextInteractionFlags(Qt::TextBrowserInteraction);
    updateInfo_->setOpenExternalLinks(true);
    auto *checkUpdatesButton = new QPushButton("Check updates", this);
    updateRow->addWidget(updateInfo_, 1);
    updateRow->addWidget(checkUpdatesButton);
    updateLayout->addLayout(updateRow);
    runtimeInfo_ = new QLabel(updates);
    runtimeInfo_->setWordWrap(true);
    runtimeInfo_->setTextFormat(Qt::PlainText);
    updateLayout->addWidget(runtimeInfo_);
#ifdef Q_OS_WIN
    showUpdateTarget(CompanionUpdate::target(QString::fromUtf8(obs_get_version_string()), QString::fromLatin1(qVersion())));
#else
    showUpdateTarget({});
#endif
    auto option = [this, updates, updateLayout, &config](const QString &id, const QString &text, bool fallback) {
        auto *box = new QCheckBox(text, updates);
        const auto key = "updates/" + id;
        box->setChecked(config ? config->value(key, fallback).toBool() : fallback);
        connect(box, &QCheckBox::toggled, this, [key](bool checked) {
            if (auto settings = companionSettings()) settings->setValue(key, checked);
        });
        updateLayout->addWidget(box);
        return box;
    };
    autoCheck_ = option("check", "Check for updates at startup", true);
    autoDownload_ = option("download", "Download compatible signed updates automatically", true);
    autoInstall_ = option("install", "Install downloaded updates when OBS closes", true);
    testUpdates_ = option("test", "Include experimental releases", QStringLiteral(CREATORA_RELEASE_CHANNEL) == "test");
    notifyUpdates_ = option("notify", "Notify me after installation", true);
#ifndef Q_OS_WIN
    autoDownload_->hide();
    autoInstall_->hide();
    notifyUpdates_->hide();
#endif
    download_ = new QPushButton("Download update", updates);
    restart_ = new QPushButton("Restart OBS and update", updates);
    download_->hide();
    restart_->hide();
    updateLayout->addWidget(download_);
    updateLayout->addWidget(restart_);
    updateLayout->addStretch();
    if (auto *receipt = creatoraModuleConfigPath("update-result.txt")) {
        updateReceipt_ = QString::fromUtf8(receipt);
        bfree(receipt);
        QFile result(updateReceipt_);
        if (result.open(QIODevice::ReadOnly)) {
            const auto message = QString::fromUtf8(result.read(512));
            result.close();
            if (notifyUpdates_->isChecked() || !message.startsWith("Installed")) {
                auto *notice = new QLabel(message, updates);
                notice->setTextFormat(Qt::PlainText);
                notice->setWordWrap(true);
                updateLayout->insertWidget(0, notice);
                auto *banner = new QLabel(message, this);
                banner->setTextFormat(Qt::PlainText);
                banner->setWordWrap(true);
                layout->addWidget(banner);
                QTimer::singleShot(15000, banner, &QObject::deleteLater);
            }
            result.remove();
        }
    }
    connect(download_, &QPushButton::clicked, this, &CreatoraCompanion::downloadUpdate);
    connect(testUpdates_, &QCheckBox::toggled, this, [this] {
        updateReady_ = false;
        restart_->hide();
        checkForUpdates();
    });
    connect(restart_, &QPushButton::clicked, this, [this] {
        if (!updateReady_ || shuttingDown_) return;
        if (obs_frontend_streaming_active() || obs_frontend_recording_active() || obs_frontend_replay_buffer_active() ||
            obs_frontend_virtualcam_active() || (recording_ && recording_->busy()) || (multistream_ && multistream_->busy())) {
            QMessageBox::information(this, "Update", "Stop active outputs and finish processing recordings first.");
            return;
        }
        auto *window = static_cast<QWidget *>(obs_frontend_get_main_window());
        restartRequested_ = true;
        const QPointer<CreatoraCompanion> guard(this);
        if ((!window || !window->close()) && guard) restartRequested_ = false;
    });
    connect(checkUpdatesButton, &QPushButton::clicked, this, &CreatoraCompanion::checkForUpdates);

    urlInput_ = new QLineEdit(this);
    urlInput_->setPlaceholderText("https://creatora.example.com");
    auto *form = new QFormLayout;
    form->addRow("Server URL", urlInput_);
    generalLayout->addLayout(form);
    pairingCode_ = new QLabel("", this);
    pairingCode_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    pairingCode_->setWordWrap(true);
    layout->addWidget(pairingCode_);
    auto *copyCodeButton = new QPushButton("Copy pairing code", this);
    copyCodeButton->setObjectName("copyPairingCodeButton");
    copyCodeButton->hide();
    layout->addWidget(copyCodeButton);
    connect(copyCodeButton, &QPushButton::clicked, this, [this] {
        const QString code = pairingCode_->property("pairing_code").toString();
        if (code.isEmpty()) return;
        QGuiApplication::clipboard()->setText(code);
        setStatus("Pairing code copied to clipboard. Waiting for account approval…");
    });
    auto *buttons = new QHBoxLayout;
    pairButton_ = new QPushButton("Pair this OBS", this);
    connectButton_ = new QPushButton("Connect", this);
    disconnectButton_ = new QPushButton("Disconnect", this);
    unpairButton_ = new QPushButton("Unpair", this);
    auto *settingsButton = new QPushButton("Settings…", this);
    buttons->addWidget(pairButton_);
    buttons->addWidget(connectButton_);
    buttons->addWidget(disconnectButton_);
    buttons->addWidget(unpairButton_);
    buttons->addWidget(settingsButton);
    layout->addLayout(buttons);
    connect(settingsButton, &QPushButton::clicked, this, [settings] {
        settings->show();
        settings->raise();
        settings->activateWindow();
    });
    autoConnect_ = new QCheckBox("Connect automatically when OBS starts (security risk)", this);
    autoConnect_->setChecked(false);
    generalLayout->addWidget(autoConnect_);
    generalLayout->addStretch();
    auto *files = new QWidget(pages);
    auto *filesLayout = new QVBoxLayout(files);
    addPage(files, "Allowed files");
    filesLayout->addWidget(new QLabel("Paths stay on this computer", files));
    allowedFilesList_ = new QListWidget(this);
    allowedFilesList_->setWordWrap(false);
    filesLayout->addWidget(allowedFilesList_, 1);
    auto *fileButtons = new QHBoxLayout;
    auto *addFileButton = new QPushButton("Allow file…", this);
    auto *renameFileButton = new QPushButton("Rename selected…", this);
    auto *removeFileButton = new QPushButton("Remove selected", this);
    fileButtons->addWidget(addFileButton);
    fileButtons->addWidget(renameFileButton);
    fileButtons->addWidget(removeFileButton);
    filesLayout->addLayout(fileButtons);
    const int automationPage = addPage(buildAutomationTab(pages), "Stream automation");
    addPage(buildReconnectTab(pages), "Auto reconnect main stream");
    applications_ = new CompanionApplications(pages);
    // Stop the worker before loading saved programs, so disabled profiles
    // are preserved without scanning or closing any applications.
    applications_->setFeatureEnabled(features_.contains("Applications"));
    addPage(applications_, "Applications");
    auto *statusMetrics = new QWidget(pages);
    auto *metricsLayout = new QVBoxLayout(statusMetrics);
    for (const auto &option : statusMetricsOptions) {
        auto *checkbox = new QCheckBox(QString::fromUtf8(option.label), statusMetrics);
        statusMetricOptions_.insert(QString::fromLatin1(option.id), checkbox);
        metricsLayout->addWidget(checkbox);
        connect(checkbox, &QCheckBox::toggled, this, [this] {
            statusMetrics_.clear();
            for (const auto &metric : statusMetricsOptions) {
                const auto id = QString::fromLatin1(metric.id);
                if (statusMetricOptions_.value(id)->isChecked()) statusMetrics_.append(id);
            }
            updateStatusMetrics();
            saveSettings();
        });
    }
    metricsLayout->addStretch();
    addPage(statusMetrics, "Status bar");
    for (int i = 2; i < sidebar->count(); ++i)
        sidebar->item(i)->setHidden(!features_.contains(sidebar->item(i)->text()));
    addPage(updates, "Updates");
    auto *debugPage = new QWidget(pages);
    auto *debugLayout = new QVBoxLayout(debugPage);
    auto *report = new QPlainTextEdit(debugPage);
    report->setReadOnly(true);
    auto *feedback = new QLabel(debugPage);
    feedback->setWordWrap(true);
    debugLayout->addWidget(feedback);
    debugLayout->addWidget(report);
    auto *actions = new QHBoxLayout;
    auto *refresh = new QPushButton("Refresh", debugPage);
    auto *copy = new QPushButton("Copy report", debugPage);
    actions->addWidget(refresh);
    actions->addWidget(copy);
    actions->addStretch();
    debugLayout->addLayout(actions);
    const int debugIndex = addPage(debugPage, "Debug");
    auto refreshDebug = [report, feedback] {
        auto *path = creatoraModuleConfigPath("../../logs");
        const auto logs = path ? QDir::cleanPath(QString::fromUtf8(path)) : QString{};
        bfree(path);
        report->setPlainText(CompanionDebug::report(QStringLiteral(CREATORA_PLUGIN_VERSION),
            QString::fromUtf8(obs_get_version_string()), creatoraPluginPath(), logs));
        feedback->setText("Review local paths before sharing this report.");
    };
    connect(refresh, &QPushButton::clicked, debugPage, refreshDebug);
    connect(copy, &QPushButton::clicked, debugPage, [report, feedback] {
        QApplication::clipboard()->setText(report->toPlainText());
        feedback->setText("Report copied.");
    });
    connect(pages, &QStackedWidget::currentChanged, debugPage, [debugIndex, refreshDebug](int index) {
        if (index == debugIndex) refreshDebug();
    });
    connect(settingsButton, &QPushButton::clicked, debugPage, [pages, debugIndex, refreshDebug] {
        if (pages->currentIndex() == debugIndex) refreshDebug();
    });
    const auto viewerIndex = addPage(viewerPage, "Viewer");
    sidebar->item(viewerIndex)->setHidden(!features_.contains("Chat") && !features_.contains("Events"));
    buildViewerSettings(viewerPage);
    connect(&viewerTimer_, &QTimer::timeout, this, &CreatoraCompanion::refreshViewer);
    statusMetricsTimer_.setInterval(1000);
    connect(&statusMetricsTimer_, &QTimer::timeout, this, &CreatoraCompanion::updateStatusMetrics);
    connect(applications_, &CompanionApplications::settingsChanged, this, &CreatoraCompanion::saveSettings);
    connect(applications_, &CompanionApplications::snapshotChanged, this, &CreatoraCompanion::sendApplicationSnapshot);
    sidebar->setFixedWidth(qMax(160, sidebar->sizeHintForColumn(0) + 24));
    connect(sidebar, &QListWidget::currentTextChanged, heading, &QLabel::setText);
    connect(sidebar, &QListWidget::currentRowChanged, pages, &QStackedWidget::setCurrentIndex);
    sidebar->setCurrentRow(0);
    connect(pages, &QStackedWidget::currentChanged, this, [this, automationPage](int index) {
        if (index == automationPage) requestAutomationRelays();
    });
    connect(settingsButton, &QPushButton::clicked, this, [this, pages, automationPage] {
        if (pages->currentIndex() == automationPage) requestAutomationRelays();
    });
    layout->addStretch();
    setStatus("Loading companion settings…");
    connect(pairButton_, &QPushButton::clicked, this, &CreatoraCompanion::startPairing);
    connect(connectButton_, &QPushButton::clicked, this, &CreatoraCompanion::connectNow);
    connect(disconnectButton_, &QPushButton::clicked, this, [this] {
        desiredConnected_ = false;
        applications_->setRemoteConnected(false);
        retryTimer_.stop();
        socket_.close();
        setStatus("Disconnected");
    });
    connect(unpairButton_, &QPushButton::clicked, this, [this] {
        const auto reply = QMessageBox::warning(this, "Unpair OBS companion",
            "Remove local credentials? You must ALSO revoke this device in Creatora → Account → OBS Companion to invalidate it on the server.",
            QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
        if (reply != QMessageBox::Yes) return;
        desiredConnected_ = false;
        retryTimer_.stop(); pairingPoll_.stop(); tokenRefresh_.stop();
        socket_.close();
        forgetSecrets();
        pairingCode_->clear();
        pairingCode_->setProperty("pairing_code", QString());
        findChild<QPushButton *>("copyPairingCodeButton")->hide();
        autoConnect_->setChecked(false);
        saveSettings();
        setStatus("Local pairing removed. Revoke device in Creatora dashboard.");
    });
    connect(addFileButton, &QPushButton::clicked, this, [this, addFileButton] {
        if (allowedFilesList_->count() >= 20) {
            QMessageBox::warning(this, "File limit", "At most 20 files can be allowed.");
            return;
        }
        const QString path = QFileDialog::getOpenFileName(this, "Allow text file");
        if (path.isEmpty()) return;
        addFileButton->setEnabled(false);
        QMetaObject::invokeMethod(background_, [this, path, addFileButton] {
            if (QThread::currentThread()->isInterruptionRequested()) return;
            beginAllowedFileIo();
            const auto finish = qScopeGuard([this] { endAllowedFileIo(); });
            const QString canonical = QFileInfo(path).canonicalFilePath();
            QMetaObject::invokeMethod(this, [this, canonical, addFileButton] {
                if (shuttingDown_) return;
                addFileButton->setEnabled(true);
                if (canonical.isEmpty()) return;
                for (int index = 0; index < allowedFilesList_->count(); ++index) {
                    if (allowedFilesList_->item(index)->data(Qt::UserRole + 1).toString() == canonical) return;
                }
                bool accepted = false;
                const QString name = QInputDialog::getText(this, "File display name", "Name shown in Creatora:",
                    QLineEdit::Normal, QFileInfo(canonical).fileName(), &accepted).trimmed().left(100);
                if (!accepted || name.isEmpty()) return;
                auto *item = new QListWidgetItem(allowedFilesList_);
                item->setData(Qt::UserRole, QUuid::createUuid().toString(QUuid::WithoutBraces));
                item->setData(Qt::UserRole + 1, canonical);
                setAllowedFileLabel(item, name, canonical);
                saveSettings();
                if (socket_.state() == QAbstractSocket::ConnectedState) socket_.close();
            }, Qt::QueuedConnection);
        }, Qt::QueuedConnection);
    });
    connect(renameFileButton, &QPushButton::clicked, this, [this] {
        auto *item = allowedFilesList_->currentItem();
        if (!item) return;
        const QString currentName = item->data(Qt::UserRole + 2).toString();
        bool accepted = false;
        const QString name = QInputDialog::getText(this, "File display name", "Name shown in Creatora:",
            QLineEdit::Normal, currentName, &accepted).trimmed().left(100);
        if (!accepted || name.isEmpty() || name == currentName) return;
        setAllowedFileLabel(item, name, item->data(Qt::UserRole + 1).toString());
        saveSettings();
        if (socket_.state() == QAbstractSocket::ConnectedState) socket_.close();
    });
    connect(removeFileButton, &QPushButton::clicked, this, [this] {
        delete allowedFilesList_->takeItem(allowedFilesList_->currentRow());
        saveSettings();
        if (socket_.state() == QAbstractSocket::ConnectedState) socket_.close();
    });
    connect(autoConnect_, &QCheckBox::toggled, this, [this](bool checked) {
        if (checked) {
            const auto answer = QMessageBox::warning(this, "Auto-connect security warning",
                "With auto-connect enabled, Creatora may control permitted OBS functions every time OBS launches. "
                "A compromised Creatora account or device session could trigger actions while you are away. "
                "Enable only on a trusted computer. Continue?",
                QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
            if (answer != QMessageBox::Yes) {
                autoConnect_->setChecked(false);
                return;
            }
        }
        saveSettings();
    });
    connect(urlInput_, &QLineEdit::editingFinished, this, [this] {
        const QString next = urlInput_->text().trimmed().remove(QRegularExpression("/+$"));
        if (next != baseUrl_ && (!deviceId_.isEmpty() || !refreshToken_.isEmpty())) {
            QMessageBox::information(this, "Server is paired", "Disconnect and unpair before changing the server URL.");
            urlInput_->setText(baseUrl_);
            return;
        }
        if (!next.startsWith("https://")) {
            QMessageBox::warning(this, "HTTPS required", "Only HTTPS server URLs are accepted.");
            urlInput_->setText(baseUrl_);
            return;
        }
        baseUrl_ = next;
        saveSettings();
    });
    connect(&pairingPoll_, &QTimer::timeout, this, &CreatoraCompanion::pollPairing);
    pairingPoll_.setInterval(3000);
    connect(&retryTimer_, &QTimer::timeout, this, [this] {
        retryTimer_.stop();
        if (desiredConnected_) refreshCredentials();
    });
    retryTimer_.setSingleShot(true);
    connect(&tokenRefresh_, &QTimer::timeout, this, [this] {
        if (desiredConnected_ && !refreshing_) refreshCredentials();
    });
    tokenRefresh_.setInterval(8 * 60 * 1000);
    connect(&fileSyncTimer_, &QTimer::timeout, this, &CreatoraCompanion::sendAllowedFileValues);
    fileSyncTimer_.setInterval(1000);
    if (features_.contains("Allowed files")) fileSyncTimer_.start();
    connect(&bitrateTimer_, &QTimer::timeout, this, &CreatoraCompanion::sampleBitrate);
    if (features_.contains("Stream automation")) bitrateTimer_.start(1000);
    obs_frontend_add_event_callback(&CreatoraCompanion::frontendEvent, this);
    connect(&socket_, &CompanionIo::connected, this, [this] {
        retryAttempt_ = 0;
        helloAccepted_ = false;
        tokenRefresh_.start();
        setStatus("Connecting…");
        QJsonObject inventory = obsInventory();
        inventory.insert("files", allowedFileInventory());
        QJsonObject hello{{"type", "hello"}, {"protocol", 1}, {"device_id", deviceId_},
                          {"stream_automation", true}, {"stream_automation_editor", true},
                          {"application_launcher", true},
                          {"capabilities", QJsonArray{"scene.switch", "sceneitem.visibility", "input.mute", "source.screenshot",
                                                     "file.read", "sceneitem.move", "output.control", "input.volume", "scene.panic"}},
                          {"inventory", inventory}};
        socket_.sendTextMessage(QString::fromUtf8(QJsonDocument(hello).toJson(QJsonDocument::Compact)));
    });
    connect(&socket_, &CompanionIo::disconnected, this, [this] {
        if (helloAccepted_ && desiredConnected_) connectionLost_.start();
        helloAccepted_ = false;
        updateOutageStatus();
        controlSnapshotTimer_.stop();
        controlAudioMeters_.clear();
        applications_->setRemoteConnected(false);
        ++fileSession_;
        grantedPermissions_ = {};
        automation_ = {};
        automationCloud_ = {};
        receivedAutomationVersion_ = -1;
        automationRelayRefresh_ = false;
        automationManualSync_ = false;
        automationRelays_ = {};
        updateAutomationRelays(automationRelay_->currentData().toString());
        automationEditable_ = false;
        if (automationResyncRequested_) automationSyncStatus_->setText("Reconnecting to resync…");
        else if (automationSaving_ || !automationDraft_.isEmpty() || automationNeedsResync_)
            warnAutomationSync("Disconnected before settings could sync.");
        else automationSyncStatus_->setText("Disconnected from Creatora.");
        resetBitrate();
        tokenRefresh_.stop();
        if (!desiredConnected_ || shuttingDown_) return;
        setStatus("Connection lost; retrying with bounded backoff");
        const int delay = std::min(60000, 2000 * (1 << std::min(retryAttempt_++, 5)));
        retryTimer_.start(delay);
    });
    connect(&socket_, &CompanionIo::messageReceived, this, [this](const QJsonObject &payload) {
        if (!desiredConnected_ || shuttingDown_) return;
        if (payload.value("type").toString() == "hello.accepted") {
            helloAccepted_ = true;
            streamStartReports_ = payload.value("stream_start_reports").toBool();
            if (obs_frontend_streaming_active()) reportStreamStart();
            grantedPermissions_ = payload.value("permissions").toArray();
            outageSupported_ = payload.value("custom_outage_messages").toBool();
            updateOutageStatus();
            sendOutage();
            applications_->setRemoteConnected(features_.contains("Applications") && grantedPermissions_.contains(QJsonValue(QStringLiteral("application.manage"))));
            setStatus("Connected");
            if (payload.value("device_info").toBool()) {
                char *config = creatoraModuleConfigPath("../../plugin_manager/modules.json");
                const auto inventory = PluginInventory::collect(config ? QDir::cleanPath(QString::fromUtf8(config)) : QString{});
                bfree(config);
                const auto plugins = inventory.keys();
                for (int offset = 0; offset < qMax(1, int(plugins.size())); offset += 4) {
                    QJsonArray names, details;
                    for (int i = offset; i < qMin(offset + 4, int(plugins.size())); ++i) {
                        names.append(plugins.at(i));
                        details.append(inventory.value(plugins.at(i)));
                    }
                    QJsonObject info{{"type", "device.info"}, {"index", offset / 4},
                                     {"last", offset + 4 >= plugins.size()},
                                     {"companion_version", QStringLiteral(CREATORA_PLUGIN_VERSION)},
                                     {"platform", QString::fromLatin1(devicePlatform)},
                                     {"obs_version", QString::fromUtf8(obs_get_version_string())},
                                     {"plugins", names}, {"plugin_details", details}};
                    socket_.sendTextMessage(QString::fromUtf8(QJsonDocument(info).toJson(QJsonDocument::Compact)));
                }
            }
            lastFileHashes_.clear();
            sendAllowedFileValues();
            sendApplicationSnapshot();
            controlSnapshotTimer_.stop();
            controlSnapshotParts_ = payload.value("control_snapshot_parts").toBool();
            if (payload.value("control_snapshots").toBool()) {
                sendControlSnapshot();
                controlSnapshotTimer_.start(1200);
            }
        } else if (payload.value("type").toString() == "stream.outage.result" && helloAccepted_) {
            if (!outageId_.isEmpty() && payload.value("id").toString() == outageId_) {
                outageId_.clear();
                if (payload.value("status").toString() == "invalid")
                    outageStatus_->setText("Use a single line of up to 500 characters for each alert.");
                else if (payload.value("status").toString() == "failed")
                    outageStatus_->setText("Creatora Bot could not send the alert. Check the Twitch bot connection.");
                else updateOutageStatus();
            }
        } else if (payload.value("type").toString() == "stream.automation" && helloAccepted_) {
            if (features_.contains("Stream automation")) receiveAutomation(payload);
        } else if (payload.value("type").toString() == "stream.relays" && helloAccepted_) {
            automationRelays_ = payload.value("relays").toArray();
            updateAutomationRelays(automationRelay_->currentData().toString());
        } else if (payload.value("type").toString() == "stream.automation.error" && helloAccepted_) {
            warnAutomationSync(payload.value("message").toString());
        } else if (payload.value("type").toString() == "stream.sample" && helloAccepted_) {
            if (cloudSampleWait_.isValid() && payload.value("id").toDouble() == double(sampleId_)) {
                cloudSampleWait_.invalidate();
                if (obs_frontend_streaming_active()) sampleMediaMtx(payload.value("sample").toObject());
            }
        } else if (payload.value("type").toString() == "command" && helloAccepted_) {
            processCommand(payload);
        }
        else if (payload.value("type").toString() == "ping")
            socket_.sendTextMessage(QStringLiteral("{\"type\":\"pong\"}"));
    });
    connect(&controlSnapshotTimer_, &QTimer::timeout, this, &CreatoraCompanion::sendControlSnapshot);
    QTimer::singleShot(5000, this, [this] { if (autoCheck_->isChecked() && !updateCheck_) checkForUpdates(); });
    loadSettings();
}

CreatoraCompanion::~CreatoraCompanion() { shutdown(); }

void CreatoraCompanion::shutdown()
{
    if (shuttingDown_) return;
    shuttingDown_ = true;
    clearReconnect();
    installOnExit();
    viewerTimer_.stop();
    if (twitchLogin_) twitchLogin_->load({}, {});
    if (youtubeLogin_) youtubeLogin_->load({}, {});
    delete viewer_;
    viewer_ = nullptr;
    statusMetricsTimer_.stop();
    controlSnapshotTimer_.stop();
    controlAudioMeters_.clear();
    delete statusMetricsLabel_.data();
    obs_frontend_remove_event_callback(&CreatoraCompanion::frontendEvent, this);
    bitrateTimer_.stop();
    desiredConnected_ = false;
    pairingPoll_.stop();
    retryTimer_.stop();
    tokenRefresh_.stop();
    automationSyncTimeout_.stop();
    fileSyncTimer_.stop();
    socket_.stop();
    applications_->shutdown();
    backgroundThread_.requestInterruption();
    QMetaObject::invokeMethod(background_, [] { QThread::currentThread()->quit(); }, Qt::QueuedConnection);
#ifdef Q_OS_WIN
    while (!backgroundThread_.wait(50)) {
        const QMutexLocker lock(&allowedFileIoMutex_);
        if (allowedFileIoThread_) CancelSynchronousIo(allowedFileIoThread_);
    }
#else
    backgroundThread_.wait();
#endif
}
void CreatoraCompanion::setStatus(const QString &text)
{
    status_->setText(text);
    const bool paired = !deviceId_.isEmpty() && !refreshToken_.isEmpty();
    pairButton_->setVisible(!paired);
    unpairButton_->setVisible(paired);
    connectButton_->setVisible(paired && !desiredConnected_);
    disconnectButton_->setVisible(paired && desiredConnected_);
    pairingCode_->setVisible(!pairingCode_->text().isEmpty());
}

QWidget *CreatoraCompanion::buildAutomationTab(QWidget *parent)
{
    auto *page = new QWidget(parent);
    auto *layout = new QVBoxLayout(page);
    automationStatus_ = new QLabel(page);
    automationStatus_->setTextFormat(Qt::PlainText);
    automationStatus_->setWordWrap(true);
    layout->addWidget(automationStatus_);
    automationEnabled_ = new QCheckBox("Switch scenes based on bitrate", page);
    layout->addWidget(automationEnabled_);
    auto *form = new QFormLayout;
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    automationForm_ = form;
    layout->addLayout(form);
    automationSource_ = new QComboBox(page);
    automationSource_->addItem("OBS output", "obs");
    automationSource_->addItem("Creatora MediaMTX", "bundled-mediamtx");
    automationSource_->addItem("External MediaMTX", "mediamtx");
    automationSource_->addItem("BELABOX Cloud", "belabox");
    automationSource_->addItem("JSON statistics", "json");
    form->addRow("Bitrate source", automationSource_);
    automationRelay_ = new QComboBox(page);
    form->addRow("Creatora relay", automationRelay_);
    automationUrl_ = new QLineEdit(page);
    automationUrl_->setMaxLength(2048);
    automationUrl_->setEchoMode(QLineEdit::Password);
    form->addRow("Statistics URL", automationUrl_);
    automationSourceHint_ = new QLabel(page);
    automationSourceHint_->setWordWrap(true);
    form->addRow(automationSourceHint_);
    automationApprove_ = new QPushButton(page);
    form->addRow(automationApprove_);
    automationDelay_ = new QSpinBox(page);
    automationDelay_->setRange(2, 60);
    form->addRow("Stable samples (about one per second)", automationDelay_);

    automationLevels_ = new QTableWidget(0, 3, page);
    automationLevels_->setHorizontalHeaderLabels({"From (kbps)", "OBS scene", ""});
    automationLevels_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    automationLevels_->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    automationLevels_->horizontalHeader()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    automationLevels_->verticalHeader()->hide();
    automationLevels_->setSelectionBehavior(QAbstractItemView::SelectRows);
    automationLevels_->setSelectionMode(QAbstractItemView::SingleSelection);
    automationLevels_->setMinimumHeight(125);
    layout->addWidget(automationLevels_, 1);
    automationAdd_ = new QPushButton("Add level", page);
    layout->addWidget(automationAdd_, 0, Qt::AlignLeft);
    automationRaid_ = new QCheckBox("Stop streaming after a confirmed outgoing Twitch raid", page);
    automationClose_ = new QCheckBox("Close OBS after the stream ends", page);
    layout->addWidget(automationRaid_);
    layout->addWidget(automationClose_);

    automationSyncStatus_ = new QLabel("Connect to sync with Creatora.", page);
    automationSyncStatus_->setTextFormat(Qt::PlainText);
    automationSyncStatus_->setWordWrap(true);
    layout->addWidget(automationSyncStatus_);
    auto *syncButtons = new QHBoxLayout;
    automationSave_ = new QPushButton("Save settings", page);
    automationResync_ = new QPushButton("Resync", page);
    automationConflictMenu_ = new QMenu(automationResync_);
    auto *useLocal = automationConflictMenu_->addAction("Use local settings");
    auto *useCloud = automationConflictMenu_->addAction("Use cloud settings");
    syncButtons->addWidget(automationSave_);
    syncButtons->addWidget(automationResync_);
    syncButtons->addStretch();
    layout->addLayout(syncButtons);
    automationResync_->hide();
    automationSyncTimeout_.setSingleShot(true);
    connect(&automationSyncTimeout_, &QTimer::timeout, this, [this] {
        warnAutomationSync("Creatora did not confirm the settings in time.");
    });

    const auto edited = [this] { if (!loadingAutomationForm_) editingAutomationForm_ = true; };
    for (auto *check : {automationEnabled_, automationRaid_, automationClose_})
        connect(check, &QCheckBox::toggled, this, edited);
    connect(automationDelay_, &QSpinBox::valueChanged, this, edited);
    connect(automationRelay_, &QComboBox::currentIndexChanged, this, edited);
    connect(automationLevels_, &QTableWidget::cellChanged, this, [this, edited](int, int column) {
        edited();
        if (column == 0) automationLevels_->sortItems(0, Qt::AscendingOrder);
    });
    connect(automationSource_, &QComboBox::currentIndexChanged, this, [this, edited] {
        edited();
        updateAutomationSourceFields();
        requestAutomationRelays();
    });
    connect(automationUrl_, &QLineEdit::textChanged, this, [this, edited] {
        edited();
        updateAutomationSourceFields();
    });
    connect(automationAdd_, &QPushButton::clicked, this, [this, edited] {
        appendAutomationLevel(0, {});
        auto *threshold = automationLevels_->item(automationLevels_->rowCount() - 1, 0);
        automationLevels_->sortItems(0, Qt::AscendingOrder);
        automationLevels_->editItem(threshold);
        edited();
    });
    connect(automationSave_, &QPushButton::clicked, this, &CreatoraCompanion::saveAutomationForm);
    connect(useLocal, &QAction::triggered, this, [this] {
        if (automationCloud_.isEmpty() || !automationEditable_) return;
        automationBase_ = automationCloud_;
        automationNeedsResync_ = false;
        persistAutomation();
        syncAutomationDraft();
    });
    connect(useCloud, &QAction::triggered, this, [this] {
        if (automationCloud_.isEmpty() || !automationEditable_) return;
        automationDraft_ = {};
        editingAutomationForm_ = false;
        persistAutomation();
        requestAutomationSync();
    });
    connect(automationResync_, &QPushButton::clicked, this, &CreatoraCompanion::requestAutomationSync);
    connect(automationApprove_, &QPushButton::clicked, this, [this, page] {
        const QString url = automationUrl_->text().trimmed();
        const auto key = statsEndpointKey({{"type", automationSource_->currentData().toString()}, {"url", url}});
        if (key.isEmpty()) return;
        if (key == approvedStatsEndpoint_) approvedStatsEndpoint_.clear();
        else {
            QUrl endpoint(url, QUrl::StrictMode);
            if (!endpoint.isValid() || endpoint.host().isEmpty() ||
                (endpoint.scheme() != "http" && endpoint.scheme() != "https")) return;
            endpoint.setUserInfo(QString());
            QMessageBox confirmation(QMessageBox::Question, "Allow statistics source",
                "Allow this OBS installation to request statistics from " + endpoint.authority() + "?",
                QMessageBox::Yes | QMessageBox::No, page);
            confirmation.setTextFormat(Qt::PlainText);
            confirmation.setDefaultButton(QMessageBox::No);
            if (confirmation.exec() != QMessageBox::Yes) return;
            approvedStatsEndpoint_ = key;
        }
        persistAutomation();
        resetBitrate();
        updateAutomationSourceFields();
    });
    return page;
}

void CreatoraCompanion::appendAutomationLevel(int minimum, const QString &scene)
{
    const QSignalBlocker block(automationLevels_);
    const int row = automationLevels_->rowCount();
    automationLevels_->insertRow(row);
    auto *threshold = new QTableWidgetItem;
    threshold->setData(Qt::EditRole, minimum);
    automationLevels_->setItem(row, 0, threshold);
    auto *scenes = new QComboBox(automationLevels_);
    scenes->setEditable(true);
    scenes->setInsertPolicy(QComboBox::NoInsert);
    scenes->lineEdit()->setMaxLength(256);
    for (const auto name : obsInventory().value("scenes").toArray()) scenes->addItem(name.toString());
    scenes->setEditText(scene);
    connect(scenes, &QComboBox::currentTextChanged, this, [this] {
        if (!loadingAutomationForm_) editingAutomationForm_ = true;
    });
    automationLevels_->setCellWidget(row, 1, scenes);
    auto *remove = new QPushButton("Remove", automationLevels_);
    automationLevels_->setCellWidget(row, 2, remove);
    connect(remove, &QPushButton::clicked, this, [this, remove] {
        for (int row = 0; row < automationLevels_->rowCount(); ++row) {
            if (automationLevels_->cellWidget(row, 2) != remove) continue;
            automationLevels_->removeRow(row);
            automationAdd_->setEnabled(true);
            editingAutomationForm_ = true;
            break;
        }
    });
    automationAdd_->setEnabled(row + 1 < 12);
}

void CreatoraCompanion::showAutomationForm(const QJsonObject &settings)
{
    loadingAutomationForm_ = true;
    automationEnabled_->setChecked(settings.value("bitrateEnabled").toBool());
    automationRaid_->setChecked(settings.value("stopAfterRaid").toBool());
    automationClose_->setChecked(settings.value("closeAfterStream").toBool());
    automationDelay_->setValue(settings.value("stableSeconds").toInt(5));
    const auto source = settings.value("source").toObject();
    automationSource_->setCurrentIndex(std::max(0, automationSource_->findData(source.value("type").toString())));
    automationUrl_->setText(source.value("url").toString());
    updateAutomationRelays(source.value("relayId").toString());
    automationLevels_->setRowCount(0);
    automationAdd_->setEnabled(true);
    if (settings.isEmpty()) appendAutomationLevel(0, {});
    for (const auto value : settings.value("levels").toArray()) {
        const auto level = value.toObject();
        appendAutomationLevel(level.value("minKbps").toInt(), level.value("scene").toString());
    }
    automationLevels_->sortItems(0, Qt::AscendingOrder);
    loadingAutomationForm_ = false;
    editingAutomationForm_ = false;
    updateAutomationSourceFields();
}

void CreatoraCompanion::updateAutomationRelays(const QString &selected)
{
    const QSignalBlocker block(automationRelay_);
    automationRelay_->clear();
    automationRelay_->addItem(!helloAccepted_ ? "Connect to Creatora to discover relays"
        : automationRelays_.isEmpty() ? "No Creatora relays found" : "Select a relay", QString());
    for (const auto value : automationRelays_) {
        const auto relay = value.toObject();
        automationRelay_->addItem(relay.value("path").toString(), relay.value("id").toString());
    }
    if (!selected.isEmpty() && automationRelay_->findData(selected) < 0)
        automationRelay_->addItem("Saved relay", selected);
    automationRelay_->setCurrentIndex(selected.isEmpty() ? (automationRelay_->count() == 2 ? 1 : 0)
                                                          : automationRelay_->findData(selected));
}

void CreatoraCompanion::requestAutomationRelays()
{
    if (!loadingAutomationForm_ && helloAccepted_ && automationRelayRefresh_ &&
        automationSource_->currentData().toString() == "bundled-mediamtx")
        socket_.sendTextMessage(QStringLiteral("{\"type\":\"stream.relays.request\"}"));
}

void CreatoraCompanion::updateAutomationSourceFields()
{
    const auto type = automationSource_->currentData().toString();
    const bool external = type != "obs" && type != "bundled-mediamtx";
    automationForm_->setRowVisible(automationRelay_, type == "bundled-mediamtx");
    automationForm_->setRowVisible(automationUrl_, external);
    automationSourceHint_->setVisible(external);
    automationSourceHint_->setText(type == "mediamtx" ? "Use the full Control API URL for the path, such as http://localhost:9997/v3/paths/get/live."
        : type == "belabox" ? "Use the personal statistics URL from BELABOX Cloud."
                            : "Use an HTTP(S) endpoint with a numeric bitrate field in kbps.");
    const auto key = statsEndpointKey({{"type", type}, {"url", automationUrl_->text().trimmed()}});
    automationApprove_->setVisible(external);
    automationApprove_->setEnabled(!key.isEmpty());
    automationApprove_->setText(!key.isEmpty() && key == approvedStatsEndpoint_
                                   ? "Revoke access on this computer" : "Allow this statistics URL on this computer…");
}

void CreatoraCompanion::saveAutomationForm()
{
    if (automationSaving_) return;
    const auto type = automationSource_->currentData().toString();
    QJsonObject source{{"type", type}};
    if (type == "bundled-mediamtx") source.insert("relayId", automationRelay_->currentData().toString());
    else if (type != "obs") source.insert("url", automationUrl_->text().trimmed());
    const bool enabled = automationEnabled_->isChecked();
    QMap<int, QString> levels;
    for (int row = 0; row < automationLevels_->rowCount(); ++row) {
        bool valid;
        const int minimum = automationLevels_->item(row, 0)->text().toInt(&valid);
        const auto scene = qobject_cast<QComboBox *>(automationLevels_->cellWidget(row, 1))->currentText().trimmed();
        if (!valid || minimum < 0 || minimum > 100000 || levels.contains(minimum) || (enabled && scene.isEmpty())) {
            automationSyncStatus_->setText("Use a unique whole number from 0 to 100000 for each level and choose an OBS scene.");
            return;
        }
        levels.insert(minimum, scene);
    }
    if (enabled && (levels.isEmpty() ||
        (type == "bundled-mediamtx" && source.value("relayId").toString().isEmpty()) ||
        (type != "obs" && type != "bundled-mediamtx" && source.value("url").toString().isEmpty()))) {
        automationSyncStatus_->setText("Choose a bitrate source and add at least one level.");
        return;
    }
    QJsonArray rows;
    for (auto it = levels.cbegin(); it != levels.cend(); ++it)
        rows.append(QJsonObject{{"minKbps", it.key()}, {"scene", it.value()}});
    automationDraft_ = QJsonObject{
        {"source", source}, {"levels", rows}, {"bitrateEnabled", enabled}, {"stableSeconds", automationDelay_->value()},
        {"stopAfterRaid", automationRaid_->isChecked()}, {"closeAfterStream", automationClose_->isChecked()}
    };
    editingAutomationForm_ = false;
    persistAutomation();
    syncAutomationDraft();
}

void CreatoraCompanion::receiveAutomation(const QJsonObject &message)
{
    const auto version = message.value("version").toDouble(-1);
    if (version < receivedAutomationVersion_) return;
    receivedAutomationVersion_ = version;
    const auto cloud = message.value("cloud").toObject();
    automationEditable_ = message.value("editable").toBool();
    automationCloud_ = cloud;
    automationResyncRequested_ = false;
    automationRelayRefresh_ = message.value("relayRefresh").toBool();
    automationManualSync_ = message.value("manualSync").toBool();
    automationRelays_ = message.value("relays").toArray();
    updateAutomationRelays(automationRelay_->currentData().toString());
    automationSaving_ = false;
    automationSyncTimeout_.stop();
    automationSave_->setEnabled(true);
    auto effective = message.value("settings").toObject();
    if (!message.contains("editable")) {
        effective.insert("source", QJsonObject{{"type", "obs"}});
        effective.insert("levels", QJsonArray{
            QJsonObject{{"minKbps", 0}, {"scene", effective.value("offlineScene")}},
            QJsonObject{{"minKbps", effective.value("offlineKbps").toInt() + 1}, {"scene", effective.value("lowScene")}},
            QJsonObject{{"minKbps", effective.value("lowKbps")}, {"scene", effective.value("normalScene")}}
        });
    }
    if (effective != automation_) {
        automation_ = effective;
        resetBitrate();
    }
    if (!automationEditable_) {
        warnAutomationSync(message.contains("editable") ? "Automation is assigned to another OBS device. Change the device in Creatora."
                                                         : "This Creatora server does not support editing from OBS.");
        return;
    }
    syncAutomationDraft();
}

void CreatoraCompanion::syncAutomationDraft()
{
    if (!helloAccepted_ || !automationEditable_ || automationCloud_.isEmpty()) {
        warnAutomationSync("Local settings will sync after connecting to Creatora.");
        return;
    }
    if (!automationDraft_.isEmpty() &&
        comparableAutomation(automationDraft_) == comparableAutomation(automationCloud_) &&
        !automationCloud_.value("deviceId").toString().isEmpty()) automationDraft_ = {};
    if (automationDraft_.isEmpty()) {
        automationNeedsResync_ = false;
        automationResync_->hide();
        automationSyncStatus_->setToolTip({});
        if (!editingAutomationForm_) {
            automationBase_ = automationCloud_;
            showAutomationForm(automationBase_);
        }
        persistAutomation();
        automationSyncStatus_->setText(editingAutomationForm_ ? "Unsaved edits. Save to sync with Creatora." : "Synced with Creatora.");
        return;
    }
    const auto version = automationCloud_.value("version").toDouble();
    const bool changedInCloud = automationBase_.isEmpty()
        ? version != 0 || !automationCloud_.value("deviceId").toString().isEmpty()
        : comparableAutomation(automationBase_) != comparableAutomation(automationCloud_);
    if (changedInCloud) {
        warnAutomationSync("Local and cloud settings differ.", true);
        return;
    }
    if (automationNeedsResync_) return;
    QJsonObject write = automationDraft_;
    write.insert("version", version);
    const auto json = QJsonDocument(QJsonObject{{"type", "stream.automation.update"}, {"settings", write}})
                          .toJson(QJsonDocument::Compact);
    if (json.size() > 8192) {
        warnAutomationSync("Shorten the scene names or statistics URL before syncing.");
        return;
    }
    automationSaving_ = true;
    automationSave_->setEnabled(false);
    automationResync_->hide();
    automationSyncStatus_->setText("Syncing with Creatora…");
    automationSyncTimeout_.start(12000);
    socket_.sendTextMessage(QString::fromUtf8(json));
}

void CreatoraCompanion::requestAutomationSync()
{
    if (deviceId_.isEmpty()) return warnAutomationSync("Pair this OBS with Creatora first.");
    automationNeedsResync_ = false;
    automationResyncRequested_ = true;
    automationSaving_ = true;
    automationSave_->setEnabled(false);
    automationResync_->hide();
    automationSyncStatus_->setText("Resyncing with Creatora…");
    automationSyncTimeout_.start(12000);
    if (!helloAccepted_ || socket_.state() != QAbstractSocket::ConnectedState) connectNow();
    else if (automationManualSync_) socket_.sendTextMessage(QStringLiteral("{\"type\":\"stream.automation.request\"}"));
    else socket_.close();
}

void CreatoraCompanion::warnAutomationSync(const QString &details, bool conflict)
{
    automationSyncTimeout_.stop();
    automationSaving_ = false;
    automationNeedsResync_ = true;
    automationResyncRequested_ = false;
    automationSave_->setEnabled(true);
    automationSyncStatus_->setText(conflict ? "⚠ Settings differ." : "⚠ Settings are not synced.");
    automationSyncStatus_->setToolTip(details);
    automationResync_->setToolTip(details);
    automationResync_->setMenu(conflict ? automationConflictMenu_ : nullptr);
    automationResync_->show();
}

void CreatoraCompanion::resetBitrate()
{
    bitrateClock_.invalidate();
    cloudSampleWait_.invalidate();
    ++statsGeneration_;
    socket_.cancel(statsReply_);
    statsReply_ = 0;
    bitrateSwitcher_ = {};
}

void CreatoraCompanion::sampleBitrate()
{
    const bool enabled = helloAccepted_ && automation_.value("bitrateEnabled").toBool() &&
        grantedPermissions_.contains(QJsonValue(QStringLiteral("scene.switch")));
    if (!enabled || !obs_frontend_streaming_active()) {
        if (bitrateClock_.isValid() || cloudSampleWait_.isValid() || statsReply_) resetBitrate();
        const bool streamEndEnabled = helloAccepted_ &&
            (automation_.value("stopAfterRaid").toBool() || automation_.value("closeAfterStream").toBool());
        automationStatus_->setText(enabled ? "Waiting for OBS to stream." : streamEndEnabled
            ? "Stream-end automation enabled. Bitrate switching is off."
            : "Bitrate switching is off.");
        return;
    }
    const auto source = automation_.value("source").toObject();
    const auto type = source.value("type").toString();
    if (type == "bundled-mediamtx") {
        if (cloudSampleWait_.isValid() && cloudSampleWait_.elapsed() < 3500) return;
        if (cloudSampleWait_.isValid()) sampleUnavailable("Creatora MediaMTX statistics unavailable.");
        cloudSampleWait_.start();
        const QJsonObject request{{"type", "stream.sample.request"}, {"id", double(++sampleId_)}};
        socket_.sendTextMessage(QString::fromUtf8(QJsonDocument(request).toJson(QJsonDocument::Compact)));
        return;
    }
    if (type != "obs") {
        if (!statsReply_) sampleExternal(source);
        return;
    }
    obs_output_t *output = obs_frontend_get_streaming_output();
    if (!output) return sampleUnavailable("OBS output statistics unavailable.");
    const auto bytes = obs_output_get_total_bytes(output);
    const bool reconnecting = obs_output_reconnecting(output);
    obs_output_release(output);
    if (reconnecting) {
        bitrateClock_.invalidate();
        return applyBitrate(0);
    }
    sampleCounter(bytes);
}

void CreatoraCompanion::sampleCounter(quint64 bytes)
{
    const auto elapsed = bitrateClock_.isValid() ? bitrateClock_.elapsed() : 0;
    const auto previousBytes = lastOutputBytes_;
    bitrateClock_.start();
    lastOutputBytes_ = bytes;
    if (elapsed < 500 || elapsed > 4000 || bytes < previousBytes) {
        bitrateSwitcher_.interrupt();
        return;
    }
    applyBitrate(double(bytes - previousBytes) * 8 / double(elapsed));
}

void CreatoraCompanion::sampleUnavailable(const QString &status)
{
    bitrateClock_.invalidate();
    bitrateSwitcher_.interrupt();
    automationStatus_->setText(status);
}

void CreatoraCompanion::sampleMediaMtx(const QJsonObject &sample)
{
    const auto online = sample.value("online");
    if (online.isBool() && !online.toBool()) {
        bitrateClock_.invalidate();
        return applyBitrate(0);
    }
    const auto bytes = sample.value("bytes").toDouble(-1);
    if (online.toBool() && bytes >= 0 && bytes <= 9007199254740991.0 && std::floor(bytes) == bytes)
        return sampleCounter(quint64(bytes));
    sampleUnavailable("MediaMTX statistics unavailable.");
}

void CreatoraCompanion::sampleExternal(const QJsonObject &source)
{
    if (approvedStatsEndpoint_.isEmpty() || statsEndpointKey(source) != approvedStatsEndpoint_)
        return sampleUnavailable("Allow the statistics URL on this computer to start monitoring.");
    QUrl url(source.value("url").toString(), QUrl::StrictMode);
    if (!url.isValid() || url.host().isEmpty() || (url.scheme() != "https" && url.scheme() != "http"))
        return sampleUnavailable("Invalid statistics URL.");
    const auto credentials = url.userInfo().isEmpty() ? QString() : url.userName() + ':' + url.password();
    if (!credentials.isEmpty() && url.scheme() != "https") return sampleUnavailable("Statistics credentials require HTTPS.");
    const auto publisher = url.path().section('/', -1);
    url.setUserInfo(QString());
    QNetworkRequest request(url);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    request.setAttribute(QNetworkRequest::CookieLoadControlAttribute, QNetworkRequest::Manual);
    request.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);
    request.setAttribute(QNetworkRequest::AuthenticationReuseAttribute, QNetworkRequest::Manual);
    request.setRawHeader("Accept", "application/json");
    if (!credentials.isEmpty()) request.setRawHeader("Authorization", "Basic " + credentials.toUtf8().toBase64());
    statsReply_ = socket_.request(request, {}, 2500, 65536,
        [this, generation = statsGeneration_, type = source.value("type").toString(), publisher](const CompanionResponse &reply) {
        if (generation != statsGeneration_) return;
        statsReply_ = 0;
        if (!obs_frontend_streaming_active()) return;
        const auto status = reply.status;
        if (type == "mediamtx" && status == 404) return sampleMediaMtx({{"online", false}});
        if (status != 200 || reply.networkError != QNetworkReply::NoError || reply.tooLarge)
            return sampleUnavailable("External statistics unavailable.");
        const auto data = reply.json.object();
        if (type == "mediamtx") {
            return sampleMediaMtx({{"online", data.value(data.contains("online") ? "online" : "ready")},
                                   {"bytes", data.value(data.contains("inboundBytes") ? "inboundBytes" : "bytesReceived")}});
        }
        auto stats = data;
        if (type == "belabox" && data.value("publishers").isObject()) {
            const auto publishers = data.value("publishers").toObject();
            if (publishers.isEmpty()) return applyBitrate(0);
            if (publishers.contains(publisher)) stats = publishers.value(publisher).toObject();
            else if (publishers.size() == 1) stats = publishers.begin().value().toObject();
            else return sampleUnavailable("BELABOX statistics contain multiple feeds without a matching publisher.");
        }
        const auto kbps = stats.value("bitrate").toDouble(-1);
        if (!std::isfinite(kbps) || kbps < 0 || (type == "belabox" && kbps == 1))
            return sampleUnavailable("No usable bitrate in the external statistics.");
        applyBitrate(kbps);
    });
}

void CreatoraCompanion::applyBitrate(double kbps)
{
    const int delay = automation_.value("stableSeconds").toInt();
    if (delay < 2 || delay > 60) return;
    int band = -1;
    QString scene;
    for (const auto value : automation_.value("levels").toArray()) {
        const auto level = value.toObject();
        const int minimum = level.value("minKbps").toInt(-1);
        if (minimum <= kbps && minimum > band) {
            band = minimum;
            scene = level.value("scene").toString();
        }
    }
    if (band < 0 || scene.isEmpty()) {
        bitrateSwitcher_ = {};
        automationStatus_->setText(QString("%1 kbps · Below all configured levels").arg(kbps, 0, 'f', 0));
        return;
    }
    automationStatus_->setText(QString("%1 kbps · %2").arg(kbps, 0, 'f', 0).arg(scene));
    if (!bitrateSwitcher_.observe(band, delay)) return;
    const auto result = switchScene(scene);
    if (result == "ok") bitrateSwitcher_.applied = band;
    else {
        bitrateSwitcher_.interrupt();
        automationStatus_->setText("Automatic scene switch failed: " + result);
    }
}

QWidget *CreatoraCompanion::buildReconnectTab(QWidget *parent)
{
    auto *page = new QWidget(parent);
    auto *layout = new QVBoxLayout(page);
    auto *hint = new QLabel("Retry settings override the OBS profile for the next main stream. "
                            "OBS increases the delay after repeated failures. Stop Streaming cancels retries.", page);
    hint->setWordWrap(true);
    layout->addWidget(hint);
    auto *form = new QFormLayout;
    layout->addLayout(form);
    auto settings = companionSettings();
    auto number = [&](QString key, int fallback, int maximum) {
        auto *box = new QSpinBox(page);
        box->setRange(1, maximum);
        box->setValue(settings ? settings->value(key, fallback).toInt() : fallback);
        connect(box, &QSpinBox::valueChanged, this, [key](int value) {
            if (auto config = companionSettings()) config->setValue(key, value);
        });
        return box;
    };
    auto option = [&](QString key, QString label, bool fallback) {
        auto *box = new QCheckBox(label, page);
        box->setChecked(settings ? settings->value(key, fallback).toBool() : fallback);
        connect(box, &QCheckBox::toggled, this, [key](bool checked) {
            if (auto config = companionSettings()) config->setValue(key, checked);
        });
        layout->addWidget(box);
        return box;
    };
    retryDelay_ = number("reconnect/delay", 2, 900);
    retryDelay_->setSuffix(" s");
    form->addRow("Initial retry delay", retryDelay_);
    retryLimit_ = number("reconnect/limit", 60, 10000);
    form->addRow("Maximum retries", retryLimit_);
    unlimitedRetries_ = option("reconnect/unlimited", "Unlimited retries", false);
    retryLimit_->setDisabled(unlimitedRetries_->isChecked());
    connect(unlimitedRetries_, &QCheckBox::toggled, retryLimit_, &QWidget::setDisabled);
    retryTwitch_ = option("reconnect/twitch", "Reconnect after Twitch disconnect", true);
    retryTwitch_->setToolTip("Turning this off disables all retries for Twitch, including network drops.");
    alertChat_ = option("reconnect/chat", "Send a Twitch chat alert through Creatora Bot", false);
    alertChat_->setEnabled(retryTwitch_->isChecked());
    connect(retryTwitch_, &QCheckBox::toggled, alertChat_, &QWidget::setEnabled);
    auto *messages = new QFormLayout;
    messages->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    layout->addLayout(messages);
    auto message = [&](QString key, QString label, QString fallback) {
        auto *edit = new QLineEdit(page);
        edit->setMaxLength(500);
        edit->setPlaceholderText(fallback);
        edit->setText(settings ? settings->value(key, fallback).toString() : fallback);
        edit->setCursorPosition(0);
        edit->setToolTip("Up to 500 characters. Clear the field to use the default message.");
        connect(edit, &QLineEdit::editingFinished, this, [edit, key, fallback] {
            const auto text = edit->text().trimmed();
            edit->setText(text.isEmpty() ? fallback : text);
            if (auto config = companionSettings()) config->setValue(key, edit->text());
        });
        messages->addRow(label, edit);
        return edit;
    };
    internetMessage_ = message("reconnect/internetMessage", "Internet outage",
        "Our internet connection dropped. Thanks for hanging in there!");
    hostMessage_ = message("reconnect/hostMessage", "Twitch disconnect",
        "The stream lost its connection to Twitch. We're reconnecting!");
    unknownMessage_ = message("reconnect/unknownMessage", "Unclear cause",
        "The stream connection was interrupted. Thanks for your patience while it recovers!");
    auto *note = new QLabel("OBS does not report who disconnected. Companion estimates the cause using "
                            "network status and a connection check to Creatora.", page);
    note->setWordWrap(true);
    layout->addWidget(note);
    connect(&socket_, &CompanionIo::pong, this, [this](const QByteArray &id) {
        if (!outageId_.isEmpty() && id == outageId_.toLatin1()) classifyOutage(true);
    });
    outageStatus_ = new QLabel(page);
    outageStatus_->setWordWrap(true);
    outageStatus_->setTextInteractionFlags(Qt::TextBrowserInteraction);
    connect(outageStatus_, &QLabel::linkActivated, this, [this](const QString &) {
        if (!isSecureEndpoint()) return;
        QUrl settingsUrl(baseUrl_);
        settingsUrl.setQuery("accountSection=companion");
        settingsUrl.setFragment("account");
        QDesktopServices::openUrl(settingsUrl);
    });
    layout->addWidget(outageStatus_);
    connect(alertChat_, &QCheckBox::toggled, this, &CreatoraCompanion::updateOutageStatus);
    connect(retryTwitch_, &QCheckBox::toggled, this, &CreatoraCompanion::updateOutageStatus);
    updateOutageStatus();
    layout->addStretch();
    return page;
}

void CreatoraCompanion::updateOutageStatus()
{
    for (auto *edit : {internetMessage_, hostMessage_, unknownMessage_})
        edit->setEnabled(alertChat_->isChecked() && retryTwitch_->isChecked());
    if (!alertChat_->isChecked() || !retryTwitch_->isChecked()) {
        outageId_.clear();
        outageStatus_->clear();
    } else if (!helloAccepted_) {
        outageStatus_->setText("Connect Companion to Creatora to deliver alerts.");
    } else if (!grantedPermissions_.contains(QJsonValue(QStringLiteral("stream.alert")))) {
        outageStatus_->setText("Open <a href=\"companion\">Companion App settings</a>, select "
                               "<b>Bearbeiten</b> for this device, enable <b>Stream-Abbrüche im Twitch-Chat melden</b> "
                               "and save.");
    } else if (!outageSupported_) {
        outageStatus_->setText("Alerts require an updated Creatora server with Twitch chat enabled.");
    } else {
        outageStatus_->setText("One alert per interruption in the paired Twitch channel, at most once per minute.");
    }
}

void CreatoraCompanion::configureReconnect()
{
    clearReconnect();
    if (!features_.contains("Auto reconnect main stream")) return;
    auto *output = obs_frontend_get_streaming_output();
    if (!output) return;
    // Enhanced Broadcasting may replace the output service with a custom RTMP
    // endpoint. The frontend still knows the selected provider.
    auto *service = obs_frontend_get_streaming_service();
    std::unique_ptr<obs_data_t, decltype(&obs_data_release)> settings(
        service ? obs_service_get_settings(service) : nullptr, obs_data_release);
    const auto host = settings ? QUrl(QString::fromUtf8(obs_data_get_string(settings.get(), "server"))).host() : QString{};
    const bool twitch = settings && (QString::fromUtf8(obs_data_get_string(settings.get(), "service"))
        .compare("Twitch", Qt::CaseInsensitive) == 0 || host.endsWith(".twitch.tv") || host.endsWith(".contribute.live-video.net"));
    // OBS reloads its profile immediately before every start. Keep Stop Streaming
    // and backoff in libobs, which accepts only a finite signed retry count.
    const int limit = unlimitedRetries_->isChecked() ? std::numeric_limits<int>::max() : retryLimit_->value();
    obs_output_set_reconnect_settings(output, twitch && !retryTwitch_->isChecked() ? 0 : limit, retryDelay_->value());
    if (!twitch || !retryTwitch_->isChecked()) {
        obs_output_release(output);
        return;
    }
    watchedOutput_ = output;
    QNetworkInformation::loadDefaultBackend();
    auto *handler = obs_output_get_signal_handler(output);
    signal_handler_connect(handler, "reconnect", reconnectAttempt, this);
    signal_handler_connect(handler, "reconnect_success", reconnectSuccess, this);
}

void CreatoraCompanion::clearReconnect()
{
    if (!watchedOutput_) return;
    auto *handler = obs_output_get_signal_handler(watchedOutput_);
    signal_handler_disconnect(handler, "reconnect", reconnectAttempt, this);
    signal_handler_disconnect(handler, "reconnect_success", reconnectSuccess, this);
    ++watchGeneration_;
    obs_output_release(watchedOutput_);
    watchedOutput_ = nullptr;
    outageActive_ = false;
    outageId_.clear();
}

void CreatoraCompanion::reconnectAttempt(void *data, calldata_t *)
{
    auto *self = static_cast<CreatoraCompanion *>(data);
    QMetaObject::invokeMethod(self, [self, generation = self->watchGeneration_] {
        if (generation != self->watchGeneration_ || self->outageActive_) return;
        self->outageActive_ = true;
        if (!self->alertChat_->isChecked() || !self->retryTwitch_->isChecked() || self->deviceId_.isEmpty()) return;
        self->outageDevice_ = self->deviceId_;
        self->outageId_ = QUuid::createUuid().toString(QUuid::WithoutBraces);
        self->outageMessage_.clear();
        if (!self->helloAccepted_) {
            self->classifyOutage(false, false);
            return;
        }
        // A connected socket can be stale during a network failure.
        self->socket_.ping(self->outageId_.toLatin1());
        QTimer::singleShot(3000, self, [self, id = self->outageId_] {
            if (self->outageId_ == id) self->classifyOutage(false);
        });
    }, Qt::QueuedConnection);
}

void CreatoraCompanion::reconnectSuccess(void *data, calldata_t *)
{
    auto *self = static_cast<CreatoraCompanion *>(data);
    QMetaObject::invokeMethod(self, [self, generation = self->watchGeneration_] {
        if (generation != self->watchGeneration_) return;
        self->outageActive_ = false;
        self->sinceRecovery_.start();
    }, Qt::QueuedConnection);
}

namespace {
enum class OutageCause { Internet, Twitch, Unknown };
constexpr OutageCause outageCause(bool offline, bool lostConnection, bool receivedPong)
{
    if (receivedPong) return offline ? OutageCause::Unknown : OutageCause::Twitch;
    return offline || lostConnection ? OutageCause::Internet : OutageCause::Unknown;
}
static_assert(outageCause(false, false, true) == OutageCause::Twitch);
static_assert(outageCause(true, false, false) == OutageCause::Internet);
static_assert(outageCause(false, true, false) == OutageCause::Internet);
static_assert(outageCause(false, false, false) == OutageCause::Unknown);
static_assert(outageCause(true, false, true) == OutageCause::Unknown);
}

void CreatoraCompanion::classifyOutage(bool receivedPong, bool attemptedPing)
{
    if (!outageMessage_.isEmpty()) return;
    using Reachability = QNetworkInformation::Reachability;
    const auto *network = QNetworkInformation::instance();
    const auto state = network ? network->reachability() : Reachability::Unknown;
    const bool offline = state == Reachability::Disconnected || state == Reachability::Local ||
                         state == Reachability::Site;
    const bool simultaneousLoss = connectionLost_.isValid() && !connectionLost_.hasExpired(30000);
    const auto cause = outageCause(offline, simultaneousLoss || (attemptedPing && !receivedPong), receivedPong);
    const auto *edit = cause == OutageCause::Internet ? internetMessage_
        : cause == OutageCause::Twitch ? hostMessage_ : unknownMessage_;
    outageMessage_ = edit->text().trimmed();
    if (outageMessage_.isEmpty()) outageMessage_ = edit->placeholderText();
    sendOutage();
}

void CreatoraCompanion::sendOutage()
{
    // Retain the report until acknowledged if the same outage took down the socket.
    if (outageId_.isEmpty() || outageMessage_.isEmpty() || !helloAccepted_ || !outageSupported_ || outageDevice_ != deviceId_ ||
        (!outageActive_ && sinceRecovery_.hasExpired(120000))) return;
    socket_.sendTextMessage(QString::fromUtf8(QJsonDocument(QJsonObject{
        {"type", "stream.outage"}, {"id", outageId_}, {"message", outageMessage_}}).toJson(QJsonDocument::Compact)));
}

void CreatoraCompanion::frontendEvent(enum obs_frontend_event event, void *data)
{
    auto *self = static_cast<CreatoraCompanion *>(data);
    if (self->viewer_ && event == OBS_FRONTEND_EVENT_PROFILE_CHANGING) {
        self->viewerTimer_.stop();
        self->viewer_->configure({}, {}, {}, {});
        self->viewerKey_.clear();
        self->viewerOptions_ = {};
        self->twitchLogin_->load({}, {});
        self->youtubeLogin_->load({}, {});
        self->videoId_->clear();
        if (self->chat_) self->chat_->clearHistory();
        if (self->events_) self->events_->configure({});
    }
    if (self->viewer_ && (event == OBS_FRONTEND_EVENT_FINISHED_LOADING || event == OBS_FRONTEND_EVENT_PROFILE_CHANGED)) {
        self->refreshViewer();
        self->viewerTimer_.start(15000);
    }
    if (event == OBS_FRONTEND_EVENT_FINISHED_LOADING) {
        QMetaObject::invokeMethod(self, [self] {
            if (self->features_.contains("Applications")) self->applications_->startup(static_cast<QWidget *>(obs_frontend_get_main_window()));
        }, Qt::QueuedConnection);
        return;
    }
    if (event == OBS_FRONTEND_EVENT_STREAMING_STARTED) {
        self->configureReconnect();
        self->streamStartedAtMs_ = QDateTime::currentMSecsSinceEpoch();
        QMetaObject::invokeMethod(self, [self] { self->reportStreamStart(); }, Qt::QueuedConnection);
        return;
    }
    if (event != OBS_FRONTEND_EVENT_STREAMING_STOPPED) return;
    self->clearReconnect();
    QTimer::singleShot(0, self, [self] {
        self->resetBitrate();
        if (self->shuttingDown_ || !self->helloAccepted_ || !self->automation_.value("closeAfterStream").toBool() ||
            !self->grantedPermissions_.contains(QJsonValue(QStringLiteral("stream.control")))) return;
        if (obs_frontend_streaming_active() || obs_frontend_recording_active() ||
            obs_frontend_replay_buffer_active() || obs_frontend_virtualcam_active()) return;
        if (auto *window = static_cast<QWidget *>(obs_frontend_get_main_window())) window->close();
    });
}
void CreatoraCompanion::reportStreamStart()
{
    if (!helloAccepted_ || !streamStartReports_ || shuttingDown_) return;
    socket_.sendTextMessage(QStringLiteral("{\"type\":\"stream.started\"}"));
}
bool CreatoraCompanion::isSecureEndpoint() const
{
    const QUrl url(baseUrl_);
    return url.isValid() && url.scheme() == "https" && !url.host().isEmpty() &&
           url.userInfo().isEmpty() && !url.hasQuery() && !url.hasFragment();
}
void CreatoraCompanion::request(const QString &path, const QJsonObject &body,
                                const std::function<void(int, QJsonObject)> &done,
                                const QString &bearer)
{
    if (!isSecureEndpoint()) { done(0, {{"error", "invalid_https_url"}}); return; }
    const QUrl url(baseUrl_ + path);
    QNetworkRequest req(url);
    req.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    req.setRawHeader("Cache-Control", "no-store");
    if (!bearer.isEmpty()) req.setRawHeader("Authorization", "Bearer " + bearer.toUtf8());
    socket_.request(req, QJsonDocument(body).toJson(QJsonDocument::Compact), 12000, kMaxReplyBytes,
        [done](const CompanionResponse &reply) {
        const int status = reply.status;
        // Preserve HTTP response codes even if Qt reports an HTTP error.
        // For transport/TLS failures, surface the actual Qt error to the user.
        if (reply.tooLarge) {
            done(0, {{"error", "response_too_large"},
                     {"message", "Server response exceeds 32 KiB"}});
        } else if (status == 0) {
            done(0, {{"error", "transport_error"},
                     {"message", reply.error}, {"timed_out", reply.timedOut},
                     {"qt_network_error", static_cast<int>(reply.networkError)}});
        } else {
            done(status, reply.json.object());
        }
    });
}
void CreatoraCompanion::startPairing()
{
    if (!isSecureEndpoint()) { setStatus("HTTPS URL required"); return; }
    if (!deviceId_.isEmpty()) {
        const auto answer = QMessageBox::question(this, "Replace pairing?",
            "This OBS instance is already paired. Pairing again replaces its saved credentials. Proceed?");
        if (answer != QMessageBox::Yes) return;
    }
    pairingCode_->clear();
    pairingCode_->setProperty("pairing_code", QString());
    findChild<QPushButton *>("copyPairingCodeButton")->hide();
    verifier_ = randomString();
    const QString challenge = QString::fromLatin1(QCryptographicHash::hash(
        verifier_.toUtf8(), QCryptographicHash::Sha256).toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals));
    pairingPoll_.stop();
    pairButton_->setEnabled(false);
    request("/api/companion/pair/start", {{"protocol", 1}, {"challenge", challenge}, {"device_name", "OBS Studio"}},
        [this](int status, QJsonObject data) {
            pairButton_->setEnabled(true);
            if (status != 201) {
                const QString errorCode = data.value("error").toString();
                const QString details = errorCode.isEmpty() ? QString() : " (" + errorCode.left(64) + ")";
                if (status == 0) {
                    const QString transportCode = data.value("error").toString();
                    const QString reason = data.value("message").toString().left(240);
                    const int qtCode = data.value("qt_network_error").toInt(-1);
                    setStatus("Pairing failed: " + transportCode +
                              " (Qt network error " + QString::number(qtCode) + ")" +
                              (reason.isEmpty() ? QString() : " — " + reason));
                } else {
                    setStatus("Pairing failed: HTTP " + QString::number(status) + details);
                }
                verifier_.clear();
                return;
            }
            pairingId_ = data.value("pairing_id").toString();
            const QString code = data.value("user_code").toString();
            if (pairingId_.isEmpty() || code.isEmpty()) { setStatus("Invalid pairing response"); return; }
            pairButton_->setEnabled(false);
            pairingCode_->setProperty("pairing_code", code);
            findChild<QPushButton *>("copyPairingCodeButton")->show();
            pairingCode_->setText("Open Creatora → Account → OBS Companion and enter code: " + code +
                                  "\nExpires in 5 minutes. Never share this code.");
            setStatus("Waiting for account approval…");
            pairingPoll_.start();
            QTimer::singleShot(5 * 60 * 1000, this, [this, id = pairingId_] {
                if (pairingId_ == id) { pairingPoll_.stop(); pairingId_.clear(); verifier_.clear();
                    pairButton_->setEnabled(true);
                    pairingCode_->clear();
                    pairingCode_->setProperty("pairing_code", QString());
                    findChild<QPushButton *>("copyPairingCodeButton")->hide();
                    setStatus("Pairing expired"); }
            });
        });
}
void CreatoraCompanion::pollPairing()
{
    if (pairingId_.isEmpty() || verifier_.isEmpty()) { pairingPoll_.stop(); return; }
    request("/api/obs-companion/v1/pairing/poll", {{"pairing_id", pairingId_}, {"verifier", verifier_}},
        [this, pairing = pairingId_](int status, QJsonObject data) {
            if (pairing != pairingId_) return;
            if (status == 202 || status == 429 || status == 0) return;
            if (status != 200) { pairingPoll_.stop(); pairingId_.clear(); verifier_.clear();
                pairButton_->setEnabled(true);
                pairingCode_->clear();
                pairingCode_->setProperty("pairing_code", QString());
                findChild<QPushButton *>("copyPairingCodeButton")->hide();
                setStatus("Pairing failed or expired"); return; }
            const auto device = data.value("device_id").toString();
            const auto token = data.value("access_token").toString();
            const auto refresh = data.value("refresh_token").toString();
            pairingPoll_.stop();
            pairingId_.clear(); verifier_.clear();
            pairingCode_->clear();
            pairingCode_->setProperty("pairing_code", QString());
            findChild<QPushButton *>("copyPairingCodeButton")->hide();
            if (device.isEmpty() || token.isEmpty() || refresh.isEmpty()) {
                pairButton_->setEnabled(true);
                setStatus("Invalid credentials");
                return;
            }
            persistSecrets(data, [this, device, token, refresh](bool saved) {
                pairButton_->setEnabled(true);
                if (!saved) { setStatus("Secure credential storage unavailable. Pairing refused."); return; }
                deviceId_ = device; accessToken_ = token; refreshToken_ = refresh;
                refreshRequestId_.clear();
                if (!automationDraft_.isEmpty()) persistAutomation();
                setStatus("Paired (disconnected)");
            });
        });
}
void CreatoraCompanion::connectNow()
{
    if (shuttingDown_) return;
    if (refreshToken_.isEmpty() || deviceId_.isEmpty()) { setStatus("Pair OBS first"); return; }
    if (!isSecureEndpoint()) { setStatus("HTTPS URL required"); return; }
    desiredConnected_ = true;
    setStatus("Connecting…");
    retryTimer_.stop();
    refreshCredentials();
}
void CreatoraCompanion::refreshCredentials()
{
    if (refreshing_ || refreshToken_.isEmpty()) return;
    refreshing_ = true;
    if (!refreshRequestId_.isEmpty()) {
        requestCredentialRefresh();
        return;
    }
    const auto requestId = randomString();
    // Save the request ID before sending so a retry after an OBS restart uses the same ID.
    persistSecrets({{"device_id", deviceId_}, {"access_token", accessToken_}, {"refresh_token", refreshToken_},
                    {"refresh_request_id", requestId}},
        [this, device = deviceId_, token = refreshToken_, requestId](bool saved) {
            if (device != deviceId_ || token != refreshToken_) return;
            if (!saved) {
                refreshing_ = false;
                setStatus("Could not save refresh request securely");
                if (desiredConnected_) retryTimer_.start(10000);
                return;
            }
            refreshRequestId_ = requestId;
            requestCredentialRefresh();
        });
}

void CreatoraCompanion::requestCredentialRefresh()
{
    request("/api/obs-companion/v1/device/refresh", {{"device_id", deviceId_}, {"refresh_token", refreshToken_},
                {"request_id", refreshRequestId_}},
        [this, device = deviceId_, token = refreshToken_](int status, QJsonObject data) {
            refreshing_ = false;
            if (device != deviceId_ || token != refreshToken_) return;
            if (status == 401 || status == 403) {
                desiredConnected_ = false;
                socket_.close();
                setStatus("Server rejected this pairing. Check your account or pair again.");
                return;
            }
            const QString access = data.value("access_token").toString();
            const QString refresh = data.value("refresh_token").toString();
            if (status != 200 || access.isEmpty() || refresh.isEmpty()) {
                if (!desiredConnected_) return;
                QString reason;
                if (status == 200) reason = "Invalid token response";
                else if (status >= 500) reason = QString("Server unavailable (HTTP %1)").arg(status);
                else if (status > 0) reason = QString("Token refresh failed (HTTP %1)").arg(status);
                else if (data.value("timed_out").toBool()) reason = "Connection timed out";
                else if (data.value("error") == "response_too_large") reason = "Server response too large";
                else reason = QString("Network error (Qt %1)").arg(data.value("qt_network_error").toInt(-1));
                setStatus(reason + ". Retrying in 10 s.");
                retryTimer_.start(10000);
                return;
            }
            refreshing_ = true;
            persistSecrets({{"device_id", device}, {"access_token", access}, {"refresh_token", refresh}},
                [this, device, token, access, refresh](bool saved) {
                    if (device != deviceId_ || token != refreshToken_) return;
                    refreshing_ = false;
                    if (!saved) {
                        setStatus("Could not store rotated credentials securely");
                        if (desiredConnected_) retryTimer_.start(10000);
                        return;
                    }
                    accessToken_ = access; refreshToken_ = refresh;
                    refreshRequestId_.clear();
                    if (desiredConnected_ && socket_.state() == QAbstractSocket::UnconnectedState) {
                        retryTimer_.stop();
                        openSocket();
                    } else if (desiredConnected_ && socket_.state() == QAbstractSocket::ConnectedState) {
                        // Never continue a live session under credentials that may have been revoked.
                        socket_.close();
                    }
                });
        });
}
void CreatoraCompanion::openSocket()
{
    if (!desiredConnected_ || accessToken_.isEmpty()) return;
    if (socket_.state() != QAbstractSocket::UnconnectedState) return;
    QUrl url(baseUrl_);
    url.setScheme("wss");
    url.setPath("/api/obs-companion/v1/connect");
    QNetworkRequest req(url);
    req.setRawHeader("Authorization", "Bearer " + accessToken_.toUtf8());
    req.setRawHeader("Cache-Control", "no-store");
    socket_.open(req);
    setStatus("Connecting to Creatora…");
}
void CreatoraCompanion::sendResult(const QString &id, bool ok, const QString &reason)
{
    QJsonObject value{{"type", "result"}, {"id", id}, {"ok", ok}, {"reason", reason}};
    if (socket_.state() == QAbstractSocket::ConnectedState)
        socket_.sendTextMessage(QString::fromUtf8(QJsonDocument(value).toJson(QJsonDocument::Compact)));
}
void CreatoraCompanion::sendApplicationSnapshot()
{
    if (!features_.contains("Applications")) return;
    if (shuttingDown_ || !helloAccepted_ || !grantedPermissions_.contains(QJsonValue(QStringLiteral("application.manage"))) ||
        socket_.state() != QAbstractSocket::ConnectedState) return;
    const auto data = QJsonDocument(QJsonObject{{"type", "application.snapshot"}, {"applications", applications_->snapshot()}});
    socket_.sendTextMessage(QString::fromUtf8(data.toJson(QJsonDocument::Compact)));
}

void CreatoraCompanion::processCommand(const QJsonObject &message)
{
    const QString id = message.value("id").toString();
    const QString action = message.value("action").toString();
    const qint64 expiry = qint64(message.value("expires_at_ms").toDouble());
    if (id.size() < 16 || id.size() > 128 || !message.value("args").isObject()) return;
    if (action == "source.screenshot" && recentScreenshots_.contains(id) &&
        recentScreenshots_.value(id) >= QDateTime::currentMSecsSinceEpoch() - 60000) return;
    if (seen_.contains(id)) { if (action != "source.screenshot") sendResult(id, false, "duplicate"); return; }
    seen_.insert(id); seenOrder_.enqueue(id);
    while (seenOrder_.size() > 512) seen_.remove(seenOrder_.dequeue());
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (expiry < now - (action == "source.screenshot" ? 0 : kMaxClockSkewMs) || expiry > now + 30000) { sendResult(id, false, "expired_or_invalid_ttl"); return; }
    const QJsonObject args = message.value("args").toObject();
    if (action == "application.start" || action == "application.restart") {
        const auto applicationId = args.value("applicationId").toString();
        if (!features_.contains("Applications") || expiry <= now || args.size() != 1 || !isUuid(applicationId) ||
            !grantedPermissions_.contains(QJsonValue(QStringLiteral("application.manage")))) {
            sendResult(id, false, "application_not_allowed");
            return;
        }
        applications_->command(applicationId, action == "application.restart", expiry, [this, id, session = fileSession_](const QString &reason) {
            if (session == fileSession_ && helloAccepted_ && !shuttingDown_) sendResult(id, reason.isEmpty(), reason);
        });
        return;
    }
    if (action == "source.screenshot") {
        captureScreenshot(id, expiry, args);
        return;
    }
    if (action == "control.preview") {
        const auto scene = args.value("scene").toString();
        if (!grantedPermissions_.contains(QJsonValue(QStringLiteral("source.screenshot"))) ||
            scene.isEmpty() || scene.size() > 256 || expiry <= now) {
            sendResult(id, false, "preview_not_allowed");
            return;
        }
        std::unique_ptr<obs_source_t, decltype(&obs_source_release)> source(
            obs_get_source_by_name(scene.toUtf8().constData()), obs_source_release);
        if (!source || !obs_scene_from_source(source.get())) {
            sendResult(id, false, "scene_not_found");
            return;
        }
        QString error;
        const auto image = obsScreenshot({{"source_name", scene}, {"image_format", "jpeg"},
            {"image_width", 640}, {"image_compression_quality", 55}}, error).value("imageData").toString();
        const QString prefix = "data:image/jpeg;base64,";
        const auto bytes = image.startsWith(prefix) ? image.mid(prefix.size()) : QString{};
        if (bytes.isEmpty() || bytes.size() > 144000) {
            sendResult(id, false, "preview_unavailable");
            return;
        }
        for (qsizetype offset = 0; offset < bytes.size(); offset += 6000) {
            const QJsonObject fragment{{"type", "control.preview"}, {"id", id}, {"index", int(offset / 6000)},
                {"last", offset + 6000 >= bytes.size()}, {"data", bytes.mid(offset, 6000)}};
            socket_.sendTextMessage(QString::fromUtf8(QJsonDocument(fragment).toJson(QJsonDocument::Compact)));
        }
        sendResult(id, true, "ok");
        return;
    }
    bool ok = false;
    QString reason = "unsupported_action";
    if (action == "scene.switch") {
        reason = switchScene(args.value("scene").toString());
        ok = reason == "ok";
    } else if (action == "output.control") {
        const auto output = args.value("output").toString();
        const bool active = args.value("active").toBool();
        if (!grantedPermissions_.contains(QJsonValue(QStringLiteral("output.control"))))
            reason = "permission_denied";
        else if (!args.value("active").isBool()) reason = "invalid_arguments";
        else if (output == "stream") {
            if (active != obs_frontend_streaming_active())
                active ? obs_frontend_streaming_start() : obs_frontend_streaming_stop();
            ok = true;
        } else if (output == "recording") {
            if (active != obs_frontend_recording_active())
                active ? obs_frontend_recording_start() : obs_frontend_recording_stop();
            ok = true;
        } else if (output == "virtualCamera") {
            if (active != obs_frontend_virtualcam_active())
                active ? obs_frontend_start_virtualcam() : obs_frontend_stop_virtualcam();
            ok = true;
        }
        if (ok) reason = "requested";
    } else if (action == "sceneitem.move") {
        const auto scene = args.value("scene").toString();
        bool validId = false;
        const auto itemId = args.value("itemId").toString().toLongLong(&validId);
        const auto x = args.value("x").toDouble(qQNaN()), y = args.value("y").toDouble(qQNaN());
        if (!grantedPermissions_.contains(QJsonValue(QStringLiteral("sceneitem.move"))))
            reason = "permission_denied";
        else if (validId && itemId > 0 && !scene.isEmpty() && scene.size() <= 256 &&
                 std::abs(x) <= 100000 && std::abs(y) <= 100000) {
            std::unique_ptr<obs_source_t, decltype(&obs_source_release)> source(
                obs_frontend_get_current_scene(), obs_source_release);
            auto *target = source && QString::fromUtf8(obs_source_get_name(source.get())) == scene
                ? obs_scene_from_source(source.get()) : nullptr;
            auto *item = findControlItem(target, args);
            if (!item || obs_sceneitem_locked(item)) reason = "scene_item_unavailable";
            else {
                vec2 position;
                vec2_set(&position, float(x), float(y));
                obs_sceneitem_set_pos(item, &position);
                ok = true;
                reason = "ok";
            }
        } else reason = "invalid_arguments";
    } else if (action == "stream.stop") {
        const auto raidOccurredAt = args.value("raidOccurredAtMs").toDouble();
        if (!grantedPermissions_.contains(QJsonValue(QStringLiteral("stream.control"))))
            reason = "permission_denied";
        else if (!automation_.value("stopAfterRaid").toBool()) reason = "raid_stop_disabled";
        else if (raidOccurredAt <= 0 || raidOccurredAt < streamStartedAtMs_) reason = "raid_from_previous_stream";
        else if (!obs_frontend_streaming_active()) reason = "not_streaming";
        else { obs_frontend_streaming_stop(); ok = true; reason = "ok"; }
    } else if (action == "scene.panic") {
        reason = grantedPermissions_.contains(QJsonValue(QStringLiteral("scene.panic")))
            ? activatePanicScene(args) : QStringLiteral("permission_denied");
        ok = reason == "ok";
    } else if (action == "input.volume") {
        const auto name = args.value("input").toString();
        const auto mode = args.value("mode").toString();
        const auto percent = args.value("value").toDouble(-1);
        if (!grantedPermissions_.contains(QJsonValue(QStringLiteral("input.volume"))))
            reason = "permission_denied";
        else if (name.isEmpty() || name.size() > 256 || !std::isfinite(percent) || percent < 0 || percent > 100 ||
            (mode != "set" && mode != "increase" && mode != "decrease")) reason = "invalid_arguments";
        else {
            std::unique_ptr<obs_source_t, decltype(&obs_source_release)> source(
                obs_get_source_by_name(name.toUtf8().constData()), obs_source_release);
            if (!source) reason = "input_not_found";
            else if (!(obs_source_get_output_flags(source.get()) & OBS_SOURCE_AUDIO)) reason = "not_audio_input";
            else {
                const auto amount = float(percent / 100);
                const auto current = obs_source_get_volume(source.get());
                const auto volume = mode == "set" ? amount : mode == "increase" ? current + amount : current - amount;
                const auto maximum = mode == "set" ? 1.0f : std::max(1.0f, current);
                obs_source_set_volume(source.get(), std::clamp(volume, 0.0f, maximum));
                ok = true; reason = "ok";
            }
        }
    } else if (action == "input.mute") {
        const QString name = args.value("input").toString();
        if (!name.isEmpty() && name.size() <= 256 && args.value("muted").isBool()) {
            const QByteArray utf8 = name.toUtf8();
            obs_source_t *source = obs_get_source_by_name(utf8.constData());
            if (source) {
                if (obs_source_get_output_flags(source) & OBS_SOURCE_AUDIO) {
                    obs_source_set_muted(source, args.value("muted").toBool());
                    ok = true; reason = "ok";
                } else reason = "not_audio_input";
                obs_source_release(source);
            } else reason = "input_not_found";
        } else reason = "invalid_arguments";
    } else if (action == "sceneitem.visibility") {
        const QString sceneName = args.value("scene").toString();
        const QString sourceName = args.value("source").toString();
        if (!grantedPermissions_.contains(QJsonValue(QStringLiteral("sceneitem.visibility"))))
            reason = "permission_denied";
        else if (sceneName.size() <= 256 && sourceName.size() <= 256 && !sceneName.isEmpty() && !sourceName.isEmpty() && args.value("visible").isBool()) {
            const auto s = sceneName.toUtf8();
            obs_source_t *source = obs_get_source_by_name(s.constData());
            if (source) {
                obs_scene_t *scene = obs_scene_from_source(source);
                if (scene) {
                    obs_sceneitem_t *item = findControlItem(scene, args);
                    if (item) { obs_sceneitem_set_visible(item, args.value("visible").toBool()); ok = true; reason = "ok"; }
                    else reason = "scene_item_not_found";
                } else reason = "not_a_scene";
                obs_source_release(source);
            } else reason = "scene_not_found";
        } else reason = "invalid_arguments";
    }
    sendResult(id, ok, reason);
}
void CreatoraCompanion::captureScreenshot(const QString &id, qint64 expiry, const QJsonObject &args)
{
    // Keep screenshot command ids for at least one minute even if 512 other
    // commands arrive. Never re-execute a redelivered screenshot.
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    for (auto it = recentScreenshots_.begin(); it != recentScreenshots_.end();) {
        if (it.value() < now - 60000) it = recentScreenshots_.erase(it);
        else ++it;
    }
    recentScreenshots_.insert(id, now);
    auto fail = [this, id](const QString &reason) {
        blog(LOG_WARNING, "[Creatora] Polaroid: %s", reason.toUtf8().constData());
        sendResult(id, false, reason.left(100));
    };
    if (!validScreenshotArgs(id, args)) { fail("Invalid screenshot command"); return; }
    if (expiry <= now) { fail("Command expired"); return; }
    if (socket_.state() != QAbstractSocket::ConnectedState || !desiredConnected_) {
        fail("Companion disconnected"); return;
    }
    if (!isSecureEndpoint()) { fail("Invalid HTTPS server"); return; }

    const auto name = args.value("source_name").toString().toUtf8();
    auto *source = obs_get_source_by_name(name.constData());
    if (!source) { fail("Source not found"); return; }
    const bool needsWarmup = !obs_source_showing(source);
    // Hold an auxiliary showing reference so OBS can resume the source without changing Program.
    obs_source_inc_showing(source);
    const auto showing = std::shared_ptr<obs_source_t>(source, [](obs_source_t *held) {
        obs_source_dec_showing(held);
        obs_source_release(held);
    });
    if (!needsWarmup) {
        takeScreenshot(id, expiry, args, showing);
        return;
    }

    constexpr int sourceWarmupMs = 1500;
    if (expiry - now <= sourceWarmupMs) { fail("Command expired before source could warm up"); return; }
    QTimer::singleShot(sourceWarmupMs, this, [this, id, expiry, args, showing, endpoint = baseUrl_] {
        if (endpoint != baseUrl_) { sendResult(id, false, "Companion server changed"); return; }
        if (obs_source_removed(showing.get())) { sendResult(id, false, "Source not found"); return; }
        takeScreenshot(id, expiry, args, showing);
    });
}

void CreatoraCompanion::takeScreenshot(const QString &id, qint64 expiry, const QJsonObject &args,
                                        std::shared_ptr<obs_source_t> showing)
{
    if (expiry <= QDateTime::currentMSecsSinceEpoch()) { sendResult(id, false, "Command expired"); return; }
    if (!helloAccepted_ || !desiredConnected_ || shuttingDown_) return;
    if (screenshotPending_) { sendResult(id, false, "Another screenshot is in progress"); return; }
    if (!isSecureEndpoint()) { sendResult(id, false, "Invalid HTTPS server"); return; }

    QUrl base(baseUrl_);
    base.setPath(args.value("upload_path").toString());
    base.setQuery(QString());
    base.setFragment(QString());
    QNetworkRequest request(base);
    request.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    request.setRawHeader("Cache-Control", "no-store");
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    screenshotPending_ = true;
    const auto session = fileSession_;
    QMetaObject::invokeMethod(background_, [this, id, expiry, args, request, session, showing = std::move(showing)] {
        if (QThread::currentThread()->isInterruptionRequested()) return;
        QString error;
        QByteArray body;
        if (expiry <= QDateTime::currentMSecsSinceEpoch()) error = "Command expired";
        else if (obs_source_removed(showing.get())) error = "Source not found";
        else {
            // The OBS screenshot API renders with its own graphics context.
            const auto captured = obsScreenshot(args, error);
            const QString data = captured.value("imageData").toString();
            const QString mime = args.value("image_format").toString() == "jpeg" ? "image/jpeg" : "image/png";
            const QString prefix = "data:" + mime + ";base64,";
            if (error.isEmpty() && !data.startsWith(prefix)) error = "Invalid screenshot image";
            if (error.isEmpty()) {
                const auto encoded = QStringView(data).sliced(prefix.size());
                if (encoded.isEmpty() || encoded.size() > ((kMaxScreenshotBytes + 2) / 3) * 4 + 4)
                    error = "Screenshot exceeds 2 MB";
                else {
                    const QByteArray bytes = QByteArray::fromBase64(encoded.toLatin1(), QByteArray::AbortOnBase64DecodingErrors);
                    if (bytes.isEmpty() || bytes.size() > kMaxScreenshotBytes) error = "Invalid screenshot image";
                }
            }
            if (error.isEmpty()) body = QJsonDocument(QJsonObject{
                {"upload_token", args.value("upload_token")}, {"mime_type", mime}, {"data", data}
            }).toJson(QJsonDocument::Compact);
        }
        QMetaObject::invokeMethod(this, [this, id, expiry, request, session, body, error, showing] {
            screenshotPending_ = false;
            if (shuttingDown_ || session != fileSession_ || !helloAccepted_) return;
            if (!error.isEmpty()) {
                blog(LOG_WARNING, "[Creatora] Polaroid: %s", error.toUtf8().constData());
                sendResult(id, false, error.left(100));
                return;
            }
            uploadScreenshot(request, body, id, expiry, session, true);
        }, Qt::QueuedConnection);
    }, Qt::QueuedConnection);
}

void CreatoraCompanion::uploadScreenshot(const QNetworkRequest &request, const QByteArray &body, const QString &id,
                                          qint64 expiry, quint64 session, bool retry)
{
    if (!helloAccepted_ || session != fileSession_ || socket_.state() != QAbstractSocket::ConnectedState) return;
    if (expiry <= QDateTime::currentMSecsSinceEpoch()) { sendResult(id, false, "Upload expired"); return; }
    socket_.request(request, body, 10000, kMaxReplyBytes,
        [this, request, body, id, expiry, session, retry](const CompanionResponse &reply) {
        if (session != fileSession_ || !helloAccepted_) return;
        const int status = reply.status;
        if (status >= 200 && status < 300) sendResult(id, true, "");
        else if (retry && (status == 0 || (status >= 500 && status <= 599)) && QDateTime::currentMSecsSinceEpoch() < expiry)
            uploadScreenshot(request, body, id, expiry, session, false);
        else {
            const QString reason = status == 410 ? "Upload expired" : status == 0 ? "Upload failed (network)"
                                                                                 : QString("Upload failed (HTTP %1)").arg(status);
            blog(LOG_WARNING, "[Creatora] Polaroid: upload failed with HTTP %d", status);
            sendResult(id, false, reason);
        }
    });
}

QJsonArray CreatoraCompanion::allowedFileInventory() const
{
    if (!features_.contains("Allowed files")) return {};
    QJsonArray files;
    for (int index = 0; index < allowedFilesList_->count(); ++index) {
        const auto *item = allowedFilesList_->item(index);
        files.append(QJsonObject{{"id", item->data(Qt::UserRole).toString()},
                                 {"name", item->data(Qt::UserRole + 2).toString()}});
    }
    return files;
}

void CreatoraCompanion::beginAllowedFileIo()
{
#ifdef Q_OS_WIN
    const QMutexLocker lock(&allowedFileIoMutex_);
    allowedFileIoThread_ = OpenThread(THREAD_TERMINATE, FALSE, GetCurrentThreadId());
#endif
}

void CreatoraCompanion::endAllowedFileIo()
{
#ifdef Q_OS_WIN
    const QMutexLocker lock(&allowedFileIoMutex_);
    if (allowedFileIoThread_) CloseHandle(allowedFileIoThread_);
    allowedFileIoThread_ = nullptr;
#endif
}

void CreatoraCompanion::sendAllowedFileValues()
{
    if (!features_.contains("Allowed files")) return;
    if (!helloAccepted_ || socket_.state() != QAbstractSocket::ConnectedState || fileReadPending_ ||
        !grantedPermissions_.contains(QJsonValue(QStringLiteral("file.read")))) return;
    QList<QPair<QString, QString>> paths;
    for (int index = 0; index < allowedFilesList_->count(); ++index) {
        const auto *item = allowedFilesList_->item(index);
        paths.append({item->data(Qt::UserRole).toString(), item->data(Qt::UserRole + 1).toString()});
    }
    if (paths.isEmpty()) return;
    fileReadPending_ = true;
    const auto session = fileSession_;
    const auto previousHashes = lastFileHashes_;
    QMetaObject::invokeMethod(background_, [this, paths, session, previousHashes] {
        beginAllowedFileIo();
        const auto finish = qScopeGuard([this] { endAllowedFileIo(); });
        QHash<QString, QPair<QByteArray, QString>> updates;
        static const QRegularExpression controls("[\\x{0000}-\\x{0008}\\x{000B}\\x{000C}\\x{000E}-\\x{001F}\\x{007F}]");
        for (const auto &[id, path] : paths) {
            if (QThread::currentThread()->isInterruptionRequested()) break;
            QFile file(path);
            QString content, error;
            if (!QFileInfo(path).isFile() || !file.open(QIODevice::ReadOnly)) error = "File is unavailable";
            else {
                const QByteArray bytes = file.read(24001);
                content = QString::fromUtf8(bytes.left(24000));
                if (bytes.size() > 24000) content.append("\n…");
                content.remove(controls);
                if (content.size() > 6000) content = content.left(5999) + QStringLiteral("…");
            }
            const auto digest = QCryptographicHash::hash((content + QChar(0) + error).toUtf8(), QCryptographicHash::Sha256);
            if (previousHashes.value(id) == digest) continue;
            QJsonObject value{{"type", "file.value"}, {"id", id}, {"content", content}, {"error", error},
                              {"updated_at", QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs)}};
            auto payload = QJsonDocument(value).toJson(QJsonDocument::Compact);
            while (payload.size() > 7500 && !content.isEmpty()) {
                content.chop(std::min<qsizetype>(256, content.size()));
                value.insert("content", content + QStringLiteral("…"));
                payload = QJsonDocument(value).toJson(QJsonDocument::Compact);
            }
            if (payload.size() <= 7500) updates.insert(id, {digest, QString::fromUtf8(payload)});
        }
        QMetaObject::invokeMethod(this, [this, session, updates] {
            fileReadPending_ = false;
            if (shuttingDown_ || !features_.contains("Allowed files") || session != fileSession_ || !helloAccepted_ ||
                socket_.state() != QAbstractSocket::ConnectedState) return;
            for (auto update = updates.cbegin(); update != updates.cend(); ++update) {
                socket_.sendTextMessage(update.value().second);
                lastFileHashes_.insert(update.key(), update.value().first);
            }
        }, Qt::QueuedConnection);
    }, Qt::QueuedConnection);
}

void CreatoraCompanion::loadSettings()
{
    setEnabled(false);
    QMetaObject::invokeMethod(background_, [this, defaultUrl = baseUrl_] {
        QString url = defaultUrl;
        QJsonArray files;
        QJsonObject credentials, automation, applications;
        bool autoConnect = false;
        QStringList statusMetrics{"ram", "render"};
        if (auto settings = companionSettings()) {
            url = settings->value("url", url).toString();
            const auto encryptedCredentials = settings->value("encrypted_credentials").toByteArray();
            const QString previousUrl = url.trimmed().remove(QRegularExpression("/+$"));
            if (previousUrl == QLatin1String("https://aattest.akurosia.de") && encryptedCredentials.isEmpty()) {
                url = QStringLiteral("https://creatora.org");
                settings->setValue("url", url);
                settings->sync();
                blog(LOG_INFO, "[Creatora] Replaced legacy unpaired test URL with production URL");
            }
            autoConnect = settings->value("auto_connect", false).toBool();
            statusMetrics = settings->value("status_metrics", statusMetrics).toStringList();
            files = QJsonDocument::fromJson(settings->value("allowed_files").toByteArray()).array();
            applications = QJsonDocument::fromJson(settings->value("applications").toByteArray()).object();
            if (!encryptedCredentials.isEmpty())
                credentials = QJsonDocument::fromJson(unprotect(QByteArray::fromBase64(encryptedCredentials))).object();
            const auto encryptedAutomation = settings->value("encrypted_automation").toByteArray();
            if (!encryptedAutomation.isEmpty())
                automation = QJsonDocument::fromJson(unprotect(QByteArray::fromBase64(encryptedAutomation))).object();
        }
        QMetaObject::invokeMethod(this, [this, url, autoConnect, files, credentials, automation, applications, statusMetrics] {
            if (shuttingDown_) return;
            baseUrl_ = url;
            urlInput_->setText(url);
            const QSignalBlocker block(autoConnect_);
            autoConnect_->setChecked(autoConnect);
            for (const auto value : files) {
                const auto file = value.toObject();
                const QString id = file.value("id").toString(), path = file.value("path").toString();
                if (QUuid(id).isNull() || path.isEmpty() || allowedFilesList_->count() >= 20) continue;
                const QString name = file.value("name").toString().trimmed().left(100);
                auto *item = new QListWidgetItem(allowedFilesList_);
                item->setData(Qt::UserRole, id);
                item->setData(Qt::UserRole + 1, path);
                setAllowedFileLabel(item, name.isEmpty() ? QFileInfo(path).fileName() : name, path);
            }
            deviceId_ = credentials.value("device_id").toString();
            accessToken_ = credentials.value("access_token").toString();
            refreshToken_ = credentials.value("refresh_token").toString();
            refreshRequestId_ = credentials.value("refresh_request_id").toString();
            if (automation.value("deviceId").toString() == deviceId_ && automation.value("server").toString() == baseUrl_) {
                automationBase_ = automation.value("base").toObject();
                automationDraft_ = automation.value("draft").toObject();
                approvedStatsEndpoint_ = automation.value("approvedEndpoint").toString();
            }
            showAutomationForm(automationDraft_.isEmpty() ? automationBase_ : automationDraft_);
            applications_->load(applications);
            statusMetrics_.clear();
            for (const auto &metric : statusMetricsOptions) {
                const auto id = QString::fromLatin1(metric.id);
                auto *checkbox = statusMetricOptions_.value(id);
                const QSignalBlocker blocked(checkbox);
                const bool enabled = statusMetrics.contains(id);
                checkbox->setChecked(enabled);
                if (enabled) statusMetrics_.append(id);
            }
            updateStatusMetrics();
            setEnabled(true);
            setStatus(deviceId_.isEmpty() ? "Not paired" : "Paired · disconnected");
            if (autoConnect && !refreshToken_.isEmpty())
                QTimer::singleShot(1500, this, &CreatoraCompanion::connectNow);
        }, Qt::QueuedConnection);
    }, Qt::QueuedConnection);
}

void CreatoraCompanion::saveSettings()
{
    QJsonArray files;
    for (int index = 0; index < allowedFilesList_->count(); ++index) {
        const auto *item = allowedFilesList_->item(index);
        files.append(QJsonObject{{"id", item->data(Qt::UserRole).toString()},
                                 {"name", item->data(Qt::UserRole + 2).toString()},
                                 {"path", item->data(Qt::UserRole + 1).toString()}});
    }
    QMetaObject::invokeMethod(background_, [url = baseUrl_, autoConnect = autoConnect_->isChecked(), files,
                                           applications = applications_->settings(), statusMetrics = statusMetrics_] {
        if (auto settings = companionSettings()) {
            settings->setValue("url", url);
            settings->setValue("auto_connect", autoConnect);
            settings->setValue("allowed_files", QJsonDocument(files).toJson(QJsonDocument::Compact));
            settings->setValue("applications", QJsonDocument(applications).toJson(QJsonDocument::Compact));
            settings->setValue("status_metrics", statusMetrics);
        }
    }, Qt::QueuedConnection);
}

struct CreatoraCompanion::ControlAudioMeter {
    obs_volmeter_t *meter;
    obs_weak_source_t *source;
    std::atomic<float> peak{-96.0f};
    std::atomic<qint64> updated{0};

    explicit ControlAudioMeter(obs_source_t *input)
        : meter(obs_volmeter_create(OBS_FADER_LOG)), source(obs_source_get_weak_source(input))
    {
        if (meter && obs_volmeter_attach_source(meter, input))
            obs_volmeter_add_callback(meter, sample, this);
    }

    ~ControlAudioMeter()
    {
        if (meter) {
            obs_volmeter_remove_callback(meter, sample, this);
            obs_volmeter_destroy(meter);
        }
        obs_weak_source_release(source);
    }

    static void sample(void *data, const float *, const float *peaks, const float *)
    {
        auto *self = static_cast<ControlAudioMeter *>(data);
        float current = -96.0f;
        for (int i = 0; i < MAX_AUDIO_CHANNELS; ++i)
            if (std::isfinite(peaks[i])) current = std::max(current, peaks[i]);
        self->peak.store(std::min(current, 20.0f));
        self->updated.store(QDateTime::currentMSecsSinceEpoch());
    }
};

namespace {
struct ProgramAudioSources {
    QSet<obs_scene_t *> scenes;
    QSet<QString> names;

    void collect(obs_scene_t *scene)
    {
        if (!scene || scenes.contains(scene)) return;
        scenes.insert(scene);
        obs_scene_enum_items(scene, [](obs_scene_t *, obs_sceneitem_t *item, void *data) {
            if (!obs_sceneitem_visible(item)) return true;
            auto &audio = *static_cast<ProgramAudioSources *>(data);
            auto *source = obs_sceneitem_get_source(item);
            if (source && (obs_source_get_output_flags(source) & OBS_SOURCE_AUDIO))
                audio.names.insert(QString::fromUtf8(obs_source_get_name(source)));
            if (obs_sceneitem_is_group(item)) audio.collect(obs_sceneitem_group_get_scene(item));
            else if (source) audio.collect(obs_scene_from_source(source));
            return true;
        }, this);
    }
};

QJsonArray controlSceneItems(obs_scene_t *scene, const QJsonArray &groups, int &remaining, const matrix4 &parentTransform)
{
    struct Branch { QJsonArray items; const QJsonArray &groups; int &remaining; const matrix4 &transform; };
    Branch branch{{}, groups, remaining, parentTransform};
    obs_scene_enum_items(scene, [](obs_scene_t *, obs_sceneitem_t *item, void *data) {
        auto &branch = *static_cast<Branch *>(data);
        if (branch.remaining <= 0) return false;
        auto *source = obs_sceneitem_get_source(item);
        const auto name = QString::fromUtf8(obs_source_get_name(source));
        if (name.isEmpty() || name.size() > 256) return true;
        vec2 position;
        obs_sceneitem_get_pos(item, &position);
        QJsonObject entry{{"name", name}, {"visible", obs_sceneitem_visible(item)},
            {"locked", obs_sceneitem_locked(item)}, {"id", QString::number(obs_sceneitem_get_id(item))},
            {"x", std::clamp(double(position.x), -100000.0, 100000.0)},
            {"y", std::clamp(double(position.y), -100000.0, 100000.0)}};
        const bool group = obs_sceneitem_is_group(item);
        if (group) entry["isGroup"] = true;
        if (!branch.groups.isEmpty()) entry["groups"] = branch.groups;
        if (!group) {
            obs_sceneitem_crop crop{};
            obs_sceneitem_get_crop(item, &crop);
            const bool cropped = crop.left > 0 || crop.top > 0 || crop.right > 0 || crop.bottom > 0;
            if (cropped) entry["crop"] = QJsonObject{{"left", qMax(0, crop.left)}, {"top", qMax(0, crop.top)},
                {"right", qMax(0, crop.right)}, {"bottom", qMax(0, crop.bottom)}};
            matrix4 transform;
            obs_sceneitem_get_box_transform(item, &transform);
            double width = 1, height = 1;
            if (cropped && !obs_sceneitem_get_bounds_crop(item)) {
                width = qMax<qint64>(0, qint64(obs_source_get_width(source)) - crop.left - crop.right);
                height = qMax<qint64>(0, qint64(obs_source_get_height(source)) - crop.top - crop.bottom);
                obs_sceneitem_get_draw_transform(item, &transform);
            }
            matrix4_mul(&transform, &transform, &branch.transform);
            const double box[] = {transform.t.x, transform.t.y, transform.x.x * width,
                transform.x.y * width, transform.y.x * height, transform.y.y * height};
            QJsonArray outline;
            for (double value : box) {
                if (!std::isfinite(value)) break;
                outline.append(std::round(value * 100.0) / 100.0);
            }
            if (outline.size() == 6) entry["box"] = outline;
            if (!branch.groups.isEmpty()) {
                const auto &parent = branch.transform;
                entry["moveBasis"] = QJsonArray{parent.x.x, parent.x.y, parent.y.x, parent.y.y};
            }
        }
        --branch.remaining;
        if (group && branch.groups.size() < 20 && branch.remaining > 0) {
            auto path = branch.groups;
            path.append(entry.value("id"));
            matrix4 transform;
            obs_sceneitem_get_draw_transform(item, &transform);
            obs_sceneitem_crop crop{};
            obs_sceneitem_get_crop(item, &crop);
            transform.t.x -= crop.left * transform.x.x + crop.top * transform.y.x;
            transform.t.y -= crop.left * transform.x.y + crop.top * transform.y.y;
            matrix4_mul(&transform, &transform, &branch.transform);
            const auto children = controlSceneItems(obs_sceneitem_group_get_scene(item), path, branch.remaining, transform);
            for (qsizetype i = children.size(); i-- > 0;) branch.items.prepend(children[i]);
        }
        branch.items.prepend(entry);
        return branch.remaining > 0;
    }, &branch);
    return branch.items;
}

}

void CreatoraCompanion::sendControlSnapshot()
{
    if (!helloAccepted_ || !desiredConnected_ || shuttingDown_) return;
    std::unique_ptr<obs_source_t, decltype(&obs_source_release)> program(
        obs_frontend_get_current_scene(), obs_source_release);
    QJsonArray sources, inputs, scenes;
    ProgramAudioSources programAudio;
    if (program) {
        if (auto *scene = obs_scene_from_source(program.get())) {
            programAudio.collect(scene);
            int remaining = controlSnapshotParts_ ? 120 : 60;
            matrix4 transform;
            matrix4_identity(&transform);
            sources = controlSceneItems(scene, {}, remaining, transform);
        }
    }
    ProgramAudioSources previewAudio;
    if (obs_frontend_preview_program_mode_active()) {
        std::unique_ptr<obs_source_t, decltype(&obs_source_release)> preview(
            obs_frontend_get_current_preview_scene(), obs_source_release);
        if (preview) previewAudio.collect(obs_scene_from_source(preview.get()));
    }
    auto *config = obs_frontend_get_user_config();
    const bool showHidden = config && config_get_bool(config, "BasicWindow", "MixerShowHidden");
    const bool showInactive = config && config_get_bool(config, "BasicWindow", "MixerShowInactive");
    struct MeterSnapshot { QJsonArray &values; QHash<QString, std::shared_ptr<ControlAudioMeter>> &meters;
        const QSet<QString> &inProgramScene, &inPreview; bool showHidden, showInactive, enabled;
        QSet<QString> seen; qint64 now; };
    MeterSnapshot audio{inputs, controlAudioMeters_, programAudio.names, previewAudio.names, showHidden, showInactive,
        grantedPermissions_.contains(QJsonValue(QStringLiteral("input.mute"))), {}, QDateTime::currentMSecsSinceEpoch()};
    obs_enum_sources([](void *data, obs_source_t *source) {
        auto &audio = *static_cast<MeterSnapshot *>(data);
        const auto name = QString::fromUtf8(obs_source_get_name(source));
        if (!name.isEmpty() && name.size() <= 256 && (obs_source_get_output_flags(source) & OBS_SOURCE_AUDIO)) {
            std::unique_ptr<obs_data_t, decltype(&obs_data_release)> settings(
                obs_source_get_private_settings(source), obs_data_release);
            const bool hidden = obs_data_get_bool(settings.get(), "mixer_hidden");
            const bool pinned = obs_data_get_bool(settings.get(), "mixer_pinned");
            const bool audioActive = obs_source_audio_active(source);
            const bool inMixer = audioActive && (pinned || (hidden ? audio.showHidden :
                obs_source_active(source) || audio.showInactive || audio.inPreview.contains(name)));
            QJsonObject input{{"name", name}, {"muted", obs_source_muted(source)},
                {"inProgramScene", audio.inProgramScene.contains(name)}, {"inMixer", inMixer}};
            if (audio.enabled) {
                audio.seen.insert(name);
                auto &meter = audio.meters[name];
                if (!meter || !obs_weak_source_references_source(meter->source, source))
                    meter = std::make_shared<ControlAudioMeter>(source);
                input["peak"] = audio.now - meter->updated.load() <= 1500 ? meter->peak.load() : -96.0;
            }
            audio.values.append(input);
        }
        return audio.values.size() < 60;
    }, &audio);
    for (auto it = controlAudioMeters_.begin(); it != controlAudioMeters_.end();)
        if (!audio.seen.contains(it.key())) it = controlAudioMeters_.erase(it);
        else ++it;
    obs_frontend_source_list list{};
    obs_frontend_get_scenes(&list);
    for (size_t i = 0; i < list.sources.num && scenes.size() < 100; ++i) {
        const auto name = QString::fromUtf8(obs_source_get_name(list.sources.array[i]));
        if (!name.isEmpty() && name.size() <= 256) scenes.append(name);
    }
    obs_frontend_source_list_free(&list);
    const auto name = program ? QString::fromUtf8(obs_source_get_name(program.get())) : QString{};
    std::unique_ptr<obs_output_t, decltype(&obs_output_release)> output(
        obs_frontend_get_streaming_output(), obs_output_release);
    QJsonObject snapshot{{"type", "control.snapshot"},
        {"program", name.isEmpty() || name.size() > 256 ? QJsonValue(QJsonValue::Null) : QJsonValue(name)},
        {"streaming", obs_frontend_streaming_active()}, {"recording", obs_frontend_recording_active()},
        {"virtualCamera", obs_frontend_virtualcam_active()}, {"fps", obs_get_active_fps()},
        {"dropped", output && obs_output_active(output.get()) ? qMax(0, obs_output_get_frames_dropped(output.get())) : 0}};
    obs_video_info video{};
    if (obs_get_video_info(&video) && video.base_width > 0 && video.base_height > 0) {
        snapshot["width"] = int(video.base_width);
        snapshot["height"] = int(video.base_height);
    }
    for (;;) {
        snapshot["scenes"] = scenes;
        snapshot["sources"] = sources;
        snapshot["inputs"] = inputs;
        const auto bytes = QJsonDocument(snapshot).toJson(QJsonDocument::Compact);
        if (bytes.size() <= 7500) {
            socket_.sendTextMessage(QString::fromUtf8(bytes));
            return;
        }
        constexpr qsizetype partSize = 4500;
        if (controlSnapshotParts_ && bytes.size() <= 32 * partSize) {
            for (qsizetype offset = 0; offset < bytes.size(); offset += partSize) {
                const QJsonObject part{{"type", "control.snapshot.part"}, {"index", int(offset / partSize)},
                    {"last", offset + partSize >= bytes.size()},
                    {"data", QString::fromLatin1(bytes.mid(offset, partSize).toBase64())}};
                socket_.sendTextMessage(QString::fromUtf8(QJsonDocument(part).toJson(QJsonDocument::Compact)));
            }
            return;
        }
        if (scenes.size() >= sources.size() && scenes.size() >= inputs.size()) scenes.removeLast();
        else if (sources.size() >= inputs.size()) sources.removeLast();
        else inputs.removeLast();
    }
}

void CreatoraCompanion::updateStatusMetrics()
{
    if (shuttingDown_) return;
    if (!features_.contains("Status bar") || statusMetrics_.isEmpty()) {
        statusMetricsTimer_.stop();
        if (statusMetricsLabel_) statusMetricsLabel_->hide();
        return;
    }
    if (!statusMetricsTimer_.isActive()) statusMetricsTimer_.start();
    if (!statusMetricsLabel_) {
        auto *window = qobject_cast<QMainWindow *>(static_cast<QWidget *>(obs_frontend_get_main_window()));
        auto *bar = window ? window->findChild<QStatusBar *>(Qt::FindDirectChildrenOnly) : nullptr;
        if (!bar) return;
        statusMetricsLabel_ = new QLabel(bar);
        statusMetricsLabel_->setObjectName("creatoraStatusMetrics");
        bar->addPermanentWidget(statusMetricsLabel_);
    }
    QStringList values, descriptions;
    for (const auto &metric : statusMetricsOptions) {
        const auto id = QString::fromLatin1(metric.id);
        if (!statusMetrics_.contains(id)) continue;
        QString value;
        if (id == "ram") {
            value = QString("RAM %1 MiB").arg(os_get_proc_resident_size() / 1048576.0, 0, 'f', 0);
        } else if (id == "render") {
            value = frameMetric("Render missed", obs_get_lagged_frames(), obs_get_total_frames());
        } else if (id == "encoding") {
            auto *video = obs_get_video();
            value = video ? frameMetric("Encode skipped", video_output_get_skipped_frames(video),
                                        video_output_get_total_frames(video)) : QString("Encode skipped —");
        } else if (id == "network") {
            std::unique_ptr<obs_output_t, decltype(&obs_output_release)> output(
                obs_frontend_get_streaming_output(), obs_output_release);
            value = output && obs_output_active(output.get())
                ? frameMetric("Network dropped", obs_output_get_frames_dropped(output.get()),
                              obs_output_get_total_frames(output.get()))
                : QString("Network dropped —");
        } else if (id == "renderTime") {
            value = QString("Render %1 ms").arg(obs_get_average_frame_time_ns() / 1000000.0, 0, 'f', 1);
        }
        values.append(value);
        descriptions.append(QString::fromUtf8(metric.label));
    }
    statusMetricsLabel_->setText(values.join("  ·  "));
    statusMetricsLabel_->setToolTip(descriptions.join("\n") +
        "\nFrame counts use OBS counters and are independent of resets in the Statistics dock.");
    statusMetricsLabel_->show();
}

void CreatoraCompanion::persistSecrets(const QJsonObject &data, std::function<void(bool)> done)
{
    const QJsonObject credentials{{"device_id", data.value("device_id")}, {"access_token", data.value("access_token")},
                                  {"refresh_token", data.value("refresh_token")},
                                  {"refresh_request_id", data.value("refresh_request_id").toString()}};
    QMetaObject::invokeMethod(background_, [this, credentials, done = std::move(done)] {
        const bool saved = writeProtectedSetting("encrypted_credentials", credentials);
        QMetaObject::invokeMethod(this, [this, done, saved] {
            if (!shuttingDown_) done(saved);
        }, Qt::QueuedConnection);
    }, Qt::QueuedConnection);
}

void CreatoraCompanion::persistAutomation()
{
    const QJsonObject data{{"deviceId", deviceId_}, {"server", baseUrl_}, {"base", automationBase_},
                           {"draft", automationDraft_}, {"approvedEndpoint", approvedStatsEndpoint_}};
    QMetaObject::invokeMethod(background_, [this, data] {
        if (writeProtectedSetting("encrypted_automation", data)) return;
        QMetaObject::invokeMethod(this, [this, data] {
            if (!shuttingDown_ && data.value("deviceId").toString() == deviceId_ && data.value("server").toString() == baseUrl_)
                warnAutomationSync("Could not save settings on this computer.");
        }, Qt::QueuedConnection);
    }, Qt::QueuedConnection);
}

void CreatoraCompanion::forgetSecrets()
{
    deviceId_.clear(); accessToken_.clear(); refreshToken_.clear();
    refreshRequestId_.clear();
    applications_->revokeRemoteAccess();
    refreshing_ = false;
    automation_ = {};
    automationBase_ = {};
    automationDraft_ = {};
    automationCloud_ = {};
    automationRelays_ = {};
    approvedStatsEndpoint_.clear();
    automationEditable_ = automationSaving_ = automationNeedsResync_ = false;
    automationResyncRequested_ = false;
    automationSyncTimeout_.stop();
    automationResync_->hide();
    automationSave_->setEnabled(true);
    showAutomationForm({});
    resetBitrate();
    QMetaObject::invokeMethod(background_, [] {
        if (auto settings = companionSettings()) {
            settings->remove("encrypted_credentials");
            settings->remove("encrypted_automation");
            settings->sync();
        }
    }, Qt::QueuedConnection);
}

void CreatoraCompanion::showUpdateTarget(const QString &target)
{
    updateTarget_ = target;
    const auto obs = QString::fromUtf8(obs_get_version_string());
#ifdef Q_OS_WIN
    QString label = target.isEmpty() ? "No compatible Windows package" : "Package for OBS " + target;
    if (!target.isEmpty() && obs.contains('-') && target != obs)
        label += " (stable fallback, preview compatibility unverified)";
#else
    const auto label = QString::fromLatin1(nativeLabel) + " · Manual installation";
#endif
    runtimeInfo_->setText(QString("OBS %1 · Qt %2 · %3").arg(obs, QString::fromLatin1(qVersion()), label));
}

bool CreatoraCompanion::showApiCooldown()
{
    if (apiRetryAt_ <= QDateTime::currentSecsSinceEpoch()) return false;
    const auto retry = QDateTime::fromSecsSinceEpoch(apiRetryAt_).toLocalTime().toString("HH:mm:ss");
    updateInfo_->setText(QString("Version %1 — GitHub rate limit reached. Try again after %2 (local time).")
                             .arg(QStringLiteral(CREATORA_PLUGIN_VERSION), retry));
    return true;
}

void CreatoraCompanion::fetchUpdateFeed(bool testChannel, bool manifest, quint64 requestId,
                                        std::function<void(const CompanionResponse &)> done)
{
    const auto &cache = updateFeeds_[testChannel];
    if (cache.fresh()) {
        CompanionResponse cached;
        cached.status = 200;
        cached.json = cache.data;
        done(cached);
        return;
    }

    if (!manifest && showApiCooldown()) return;
    const QString repository = QStringLiteral(CREATORA_RELEASE_REPOSITORY);
    const QString endpoint = testChannel ? "/releases?per_page=30" : "/releases/latest";
    const QUrl url(manifest ? "https://github.com/" + repository + "/releases/latest/download/latest.json"
                            : "https://api.github.com/repos/" + repository + endpoint);
    QNetworkRequest request(url);
    if (!manifest) {
        request.setRawHeader("Accept", "application/vnd.github+json");
        request.setRawHeader("X-GitHub-Api-Version", "2022-11-28");
    }
    request.setRawHeader("User-Agent", "Creatora-OBS-Companion/" CREATORA_PLUGIN_VERSION);
    socket_.request(request, {}, 10000, manifest ? 65536 : 4 * 1024 * 1024,
                    [this, testChannel, manifest, requestId, done](const CompanionResponse &reply) {
        if (shuttingDown_ || requestId != updateCheck_) return;
        const bool ok = reply.status == 200 && reply.networkError == QNetworkReply::NoError && !reply.tooLarge;
        if (manifest && (!ok || !CompanionUpdate::validManifest(reply.json.object()))) {
            fetchUpdateFeed(testChannel, false, requestId, done);
            return;
        }
        if (!manifest && !ok) {
            apiRetryAt_ = CompanionUpdate::retryTime(reply.status, reply.rateRemaining, reply.rateReset,
                                                     reply.retryAfter, reply.json.object()["message"].toString(),
                                                     QDateTime::currentSecsSinceEpoch());
            if (showApiCooldown()) return;
        }
        done(reply);
    });
}

void CreatoraCompanion::checkForUpdates()
{
    if (shuttingDown_ || downloadProcess_ || updateReady_) return;
    const auto requestId = ++updateCheck_;
    updateTag_.clear();
    download_->hide();
    const QString repository = QStringLiteral(CREATORA_RELEASE_REPOSITORY);
    static const QRegularExpression validRepo("^[A-Za-z0-9_.-]+/[A-Za-z0-9_.-]+$");
    if (!validRepo.match(repository).hasMatch()) {
        updateInfo_->setText(QString("Version %1 — release repository not configured")
                                 .arg(QStringLiteral(CREATORA_PLUGIN_VERSION)));
        return;
    }

    const bool testChannel = testUpdates_->isChecked();
    updateInfo_->setText(QString("Version %1 — checking %2 releases…")
                             .arg(QStringLiteral(CREATORA_PLUGIN_VERSION),
                                  testChannel ? "test and stable" : "stable"));
    fetchUpdateFeed(testChannel, !testChannel, requestId, [this, repository, testChannel, requestId](const CompanionResponse &reply) {
        if (shuttingDown_ || requestId != updateCheck_) return;
        const int httpStatus = reply.status;
        const auto networkError = reply.networkError;
        if (networkError != QNetworkReply::NoError || httpStatus != 200 || reply.tooLarge) {
            const QString details = reply.error.left(160);
            blog(LOG_WARNING, "[Creatora] Update check failed: Qt network error=%d, HTTP=%d, timeout=%d, reason=%s",
                 int(networkError), httpStatus, int(reply.timedOut), details.toUtf8().constData());
            QString reason;
            if (reply.timedOut) {
                reason = "timed out";
            } else if (reply.tooLarge) {
                reason = "response too large";
            } else if (httpStatus != 200 && networkError == QNetworkReply::NoError) {
                reason = QString("HTTP %1").arg(httpStatus);
            } else {
                reason = QString("Qt error %1: %2").arg(int(networkError)).arg(details);
            }
            updateInfo_->setText(QString("Version %1 — update check failed (%2)")
                                     .arg(QStringLiteral(CREATORA_PLUGIN_VERSION), reason.toHtmlEscaped()));
            return;
        }

        const auto &document = reply.json;
        if (testChannel ? !document.isArray() : !document.isObject()) {
            blog(LOG_WARNING, "[Creatora] Invalid GitHub release JSON response");
            updateInfo_->setText(QString("Version %1 — invalid GitHub release response")
                                     .arg(QStringLiteral(CREATORA_PLUGIN_VERSION)));
            return;
        }

        QJsonArray releases;
        if (testChannel) {
            releases = document.array();
        } else {
            releases.append(document.object());
        }

        static const QRegularExpression validTag("^[vt]([0-9]{2}[.](?:0[1-9]|1[0-2])[.][1-9][0-9]{0,8})$");
        QJsonArray bestAssets;
        const auto obs = QString::fromUtf8(obs_get_version_string());
        const auto qt = QString::fromLatin1(qVersion());
        QString bestTarget;
        const QVersionNumber current = QVersionNumber::fromString(QStringLiteral(CREATORA_PLUGIN_VERSION));
        QVersionNumber best;
        QString bestTag;
        bool bestIsStable = false;
        for (const auto &value : releases) {
            const QJsonObject release = value.toObject();
            if (release.isEmpty() || release.value("draft").toBool()) continue;
            const QString tag = release.value("tag_name").toString();
            const auto match = validTag.match(tag);
            if (!match.hasMatch()) continue;
            const bool stable = tag.startsWith('v');
            if (!testChannel && !stable) continue;
            // Only consider our official v-tags and t-tag prereleases.
            if (release.value("prerelease").toBool() == stable) continue;
            const QString versionText = match.captured(1);
            const QVersionNumber candidate = QVersionNumber::fromString(versionText);
            if (candidate.segmentCount() != 3) continue;
            const auto assets = release.value("assets").toArray();
#ifdef Q_OS_WIN
            const auto selected = CompanionUpdate::selectPackage(assets, tag, obs, qt);
#else
            const auto selected = CompanionUpdate::nativeArchive(assets, tag, obs, qt, nativePlatform);
#endif
            // A Companion prerelease may only ship a subset of the OBS packages.
            if (!stable && selected.isEmpty()) continue;
            const int comparison = QVersionNumber::compare(candidate, best);
            if (bestTag.isEmpty() || comparison > 0 ||
                (comparison == 0 && stable && !bestIsStable)) {
                best = candidate;
                bestTag = tag;
                bestAssets = assets;
                bestTarget = selected;
                bestIsStable = stable;
            }
        }

        if (current.isNull() || bestTag.isEmpty()) {
            updateInfo_->setText(QString("Version %1 — no compatible release found")
                                     .arg(QStringLiteral(CREATORA_PLUGIN_VERSION)));
        } else {
            auto &feed = updateFeeds_[testChannel];
            // The first stable manifest can precede the Mac and Linux uploads.
            if (!feed.fresh() && !bestTarget.isEmpty()) {
                feed.data = document;
                feed.age.start();
            }
            showUpdateTarget(bestTarget);
            const int comparison = QVersionNumber::compare(best, current);
            const bool stablePromotion = QStringLiteral(CREATORA_RELEASE_CHANNEL) == "test" && bestIsStable && comparison == 0;
            if (comparison > 0 || stablePromotion) {
                const QString releaseUrl = "https://github.com/" + repository + "/releases/tag/" +
                                           QString::fromUtf8(QUrl::toPercentEncoding(bestTag));
                const auto link = QString("Version %1 — <a href=\"%2\">View %3 release notes</a>")
                    .arg(QStringLiteral(CREATORA_PLUGIN_VERSION), releaseUrl.toHtmlEscaped(), bestTag.toHtmlEscaped());
#ifdef Q_OS_WIN
                if (updateTarget_.isEmpty()) {
                    updateInfo_->setText(link + "<br>No matching OBS and Qt build. Automatic installation skipped.");
                } else if (QStringLiteral(CREATORA_UPDATE_MODULUS).isEmpty()) {
                    updateInfo_->setText(link + "<br>Manual installation required. This build has no update verification key.");
                } else if (!CompanionUpdate::signedPackage(bestAssets, bestTag, updateTarget_)) {
                    updateInfo_->setText(link + "<br>Manual installation required. The package checksum or signature is missing or invalid.");
                } else {
                    updateInfo_->setText(link);
                    updateTag_ = bestTag;
                    download_->show();
                    if (autoDownload_->isChecked()) downloadUpdate();
                }
#else
                if (bestTarget.isEmpty()) {
                    updateInfo_->setText(link + "<br>No matching package with a checksum and signature is listed for this platform.");
                } else {
                    const auto url = "https://github.com/" + repository + "/releases/download/" + bestTag + "/" + bestTarget;
                    updateInfo_->setText(link + QString("<br><a href=\"%1\">Download for %2</a> (experimental)"
                                                       " · <a href=\"%1.sha256\">Checksum</a>"
                                                       " · <a href=\"%1.sig\">Signature</a>")
                                                   .arg(url.toHtmlEscaped(), QString::fromLatin1(nativeLabel)));
                }
#endif
            } else {
                updateInfo_->setText(QString("Version %1 — up to date (%2 channel)")
                                         .arg(QStringLiteral(CREATORA_PLUGIN_VERSION),
                                              testChannel ? "test" : "stable"));
            }
        }
    });
}

void CreatoraCompanion::downloadUpdate()
{
#ifdef Q_OS_WIN
    if (downloadProcess_ || updateTag_.isEmpty() || updateReady_ || shuttingDown_) return;
    auto digest = [](const QString &path) {
        QFile file(path);
        QCryptographicHash sha(QCryptographicHash::Sha256);
        if (!file.open(QIODevice::ReadOnly) || !sha.addData(&file)) return QString{};
        return QString::fromLatin1(sha.result().toHex());
    };
    const auto plugin = creatoraPluginPath();
    const auto obs = QCoreApplication::applicationFilePath();
    const auto pluginHash = digest(plugin);
    const auto obsHash = digest(obs);
    updateStage_ = std::make_unique<QTemporaryDir>(QDir::temp().filePath("creatora-update-XXXXXX"));
    const auto script = updateStage_->filePath("apply-update.ps1");
    if (pluginHash.isEmpty() || obsHash.isEmpty() || updateReceipt_.isEmpty() || !updateStage_->isValid() ||
        !QFile::copy(":/creatora/scripts/apply-update.ps1", script) ||
        !QFile::setPermissions(script, QFile::ReadOwner | QFile::WriteOwner)) {
        updateInfo_->setText("Could not prepare the update. Check local file permissions.");
        return;
    }
    wchar_t systemDir[MAX_PATH]{};
    const auto length = GetSystemDirectoryW(systemDir, MAX_PATH);
    if (!length || length >= MAX_PATH) return;
    updateProgram_ = QString::fromWCharArray(systemDir) + "/WindowsPowerShell/v1.0/powershell.exe";
    updateArgs_ = {"-NoLogo", "-NoProfile", "-NonInteractive", "-WindowStyle", "Hidden", "-File", script,
                   "-Repository", QStringLiteral(CREATORA_RELEASE_REPOSITORY), "-Tag", updateTag_,
                   "-Target", updateTarget_, "-Modulus", QStringLiteral(CREATORA_UPDATE_MODULUS),
                   "-Plugin", plugin, "-OriginalHash", pluginHash, "-Obs", obs, "-ObsHash", obsHash,
                   "-ParentId", QString::number(QCoreApplication::applicationPid()), "-Receipt", updateReceipt_};
    const auto args = QCoreApplication::arguments();
    if (args.contains("--portable") || args.contains("-p")) updateArgs_ << "-Portable";
    auto *process = new QProcess(this);
    downloadProcess_ = process;
    testUpdates_->setEnabled(false);
    download_->hide();
    updateInfo_->setText(QString("Downloading and verifying %1 for OBS %2…").arg(updateTag_, updateTarget_));
    auto finish = [this, process](bool ok) {
        if (downloadProcess_ != process) return;
        downloadProcess_ = nullptr;
        process->deleteLater();
        if (shuttingDown_) return;
        testUpdates_->setEnabled(true);
        updateReady_ = ok;
        restart_->setVisible(ok);
        download_->setVisible(!ok);
        if (ok) {
            updateInfo_->setText(QString("Verified %1 for OBS %2. Restart now or enable installation on exit.")
                                 .arg(updateTag_, updateTarget_));
        } else {
            updateInfo_->setText("Download or verification failed. No files were installed. Check the release and PowerShell policy.");
        }
    };
    connect(process, &QProcess::errorOccurred, this, [finish](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) finish(false);
    });
    connect(process, &QProcess::finished, this, [finish](int code, QProcess::ExitStatus status) {
        finish(code == 0 && status == QProcess::NormalExit);
    });
    process->start(updateProgram_, updateArgs_ + QStringList{"-Mode", "Download"});
#endif
}

void CreatoraCompanion::installOnExit()
{
#ifdef Q_OS_WIN
    if (downloadProcess_) {
        auto *process = downloadProcess_;
        process->kill();
        process->waitForFinished();
    }
    if (!updateReady_ || (!restartRequested_ && !autoInstall_->isChecked())) return;
    if (QProcess::startDetached(updateProgram_, updateArgs_ +
            QStringList{"-Mode", restartRequested_ ? "Restart" : "Install"}, QDir::tempPath())) {
        updateStage_->setAutoRemove(false);
    } else {
        blog(LOG_WARNING, "[Creatora] Failed to start update helper");
    }
#endif
}
