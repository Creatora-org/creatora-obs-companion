#include "source-recording.hpp"
#include "recording-session.hpp"
#include "recording-encoder.hpp"
#include <util/config-file.h>
#include <QCheckBox>
#include <QComboBox>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFormLayout>
#include <QGridLayout>
#include <QInputDialog>
#include <QMap>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QThread>
#include <QPushButton>
#include <QSettings>
#include <QScrollArea>
#include <QSpinBox>
#include <QStandardPaths>
#include <QStorageInfo>
#include <QTabWidget>
#include <QTimer>
#include <QUrl>

char *creatoraModuleConfigPath(const char *file);

namespace {
QString preferredEncoder()
{
    const auto ids = recordingEncoders(OBS_ENCODER_VIDEO);
    for (const auto &id : ids)
        if (QByteArray(obs_get_encoder_codec(id.toUtf8().constData())) == "av1" &&
            !id.contains("svt", Qt::CaseInsensitive) && !id.contains("aom", Qt::CaseInsensitive))
            return id;
    return ids.contains("obs_x264") ? QString("obs_x264") : ids.value(0);
}

QJsonObject defaultProfile()
{
    return {{"folder", QStandardPaths::writableLocation(QStandardPaths::MoviesLocation)},
            {"video", QJsonArray{QJsonObject{{"name", "Program"}, {"source", "program"},
                                             {"encoder", preferredEncoder()}, {"useDefaults", true}}}},
            {"audio", QJsonArray{QJsonObject{{"mixer", 0}, {"name", "Mix 1"}}}}};
}

bool appendSource(void *context, obs_source_t *source)
{
    if (obs_source_get_output_flags(source) & OBS_SOURCE_VIDEO)
        static_cast<QComboBox *>(context)->addItem(QString::fromUtf8(obs_source_get_name(source)),
                                                   QString::fromUtf8(obs_source_get_uuid(source)));
    return true;
}

void setVideoItem(QListWidgetItem *item, const QJsonObject &track, bool blankWhenHidden)
{
    const bool program = track["source"].toString() == "program";
    item->setText(track["name"].toString() + (track["useDefaults"].toBool() ? " · Profile defaults" : " · Custom"));
    item->setData(Qt::UserRole, track);
    item->setFlags(item->flags().setFlag(Qt::ItemIsUserCheckable, !program));
    if (program) item->setData(Qt::CheckStateRole, QVariant());
    else item->setCheckState(blankWhenHidden ? Qt::Checked : Qt::Unchecked);
    item->setToolTip(program ? "Program always records the main output."
                             : "Check to save storage by recording black frames when hidden on Program.");
}

QComboBox *audioBitrate(int value, bool allowDefault)
{
    auto *rate = new QComboBox;
    if (allowDefault) rate->addItem("Profile default", 0);
    for (int kbps : {64, 96, 128, 160, 192, 224, 256, 320})
        rate->addItem(QString("%1 kbps").arg(kbps), kbps);
    rate->setCurrentIndex(rate->findData(value));
    return rate;
}

auto videoFields(QFormLayout *form, const QJsonObject &previous)
{
    auto *encoder = new QComboBox;
    for (const auto &id : recordingEncoders(OBS_ENCODER_VIDEO)) {
        const auto key = id.toUtf8();
        encoder->addItem(QString("%1 (%2)").arg(QString::fromUtf8(obs_encoder_get_display_name(key.constData())),
                                                 QString::fromUtf8(obs_get_encoder_codec(key.constData()))), id);
    }
    encoder->setCurrentIndex(encoder->findData(previous["encoder"].toString(preferredEncoder())));
    encoder->setPlaceholderText("Select encoder");
    form->addRow("Encoder", encoder);
    auto *kbps = new QSpinBox;
    kbps->setRange(100, 500000);
    kbps->setValue(previous["kbps"].toInt(12000));
    kbps->setSuffix(" kbps");
    form->addRow("Bitrate target", kbps);
    auto *advanced = new QPushButton;
    form->addRow("Rate control", advanced);
    // Keep an independent draft for each encoder while this editor is open.
    constexpr int optionsRole = Qt::UserRole + 1;
    encoder->setItemData(encoder->currentIndex(), previous["options"].toObject(), optionsRole);
    auto refreshOptions = [=] {
        const auto options = encoder->currentData(optionsRole).toJsonObject();
        const auto mode = options["rate_control"].toString("Automatic");
        advanced->setEnabled(encoder->currentIndex() >= 0);
        advanced->setText(mode + " · Advanced…");
        kbps->setEnabled(!QStringList{"CRF", "CQP", "ICQ", "CQVBR", "LOSSLESS"}.contains(mode.toUpper()));
    };
    QObject::connect(encoder, &QComboBox::currentIndexChanged, advanced, refreshOptions);
    QObject::connect(advanced, &QPushButton::clicked, advanced, [=] {
        auto options = encoder->currentData(optionsRole).toJsonObject();
        if (editRecordingEncoder(advanced, encoder->currentData().toByteArray(), options)) {
            encoder->setItemData(encoder->currentIndex(), options, optionsRole);
            refreshOptions();
        }
    });
    refreshOptions();
    auto *size = new QComboBox;
    size->addItem("Original", 0);
    for (int h : {480, 720, 1080, 1440, 2160}) size->addItem(QString::number(h) + "p", h);
    size->setCurrentIndex(size->findData(previous["height"].toInt()));
    form->addRow("Height (keep aspect)", size);
    auto *fps = new QSpinBox;
    fps->setRange(1, 16);
    fps->setValue(previous["divisor"].toInt(1));
    form->addRow("OBS frame rate divided by", fps);
    return [=] {
        return QJsonObject{{"encoder", encoder->currentData().toString()}, {"kbps", kbps->value()},
                           {"options", encoder->currentData(optionsRole).toJsonObject()},
                           {"height", size->currentData().toInt()}, {"divisor", fps->value()}};
    };
}

void editTrack(QListWidget *list, QListWidgetItem *item, const QJsonObject &defaults)
{
    const auto previous = item ? item->data(Qt::UserRole).toJsonObject() : QJsonObject{};
    QDialog dialog(list);
    dialog.setWindowTitle("Video track");
    auto *form = new QFormLayout(&dialog);
    auto *source = new QComboBox;
    source->addItem("OBS Program", "program");
    obs_enum_scenes(appendSource, source);
    obs_enum_sources(appendSource, source);
    source->setCurrentIndex(source->findData(previous["source"].toString("program")));
    source->setPlaceholderText("Missing source - select another");
    form->addRow("Source or scene", source);
    auto *name = new QLineEdit(previous["name"].toString());
    name->setPlaceholderText("Use source name");
    form->addRow("Track name", name);
    auto *inherit = new QCheckBox("Use profile defaults");
    inherit->setChecked(!item || previous["useDefaults"].toBool());
    form->addRow(inherit);
    auto *custom = new QWidget;
    auto *customForm = new QFormLayout(custom);
    customForm->setContentsMargins(0, 0, 0, 0);
    const auto values = videoFields(customForm, inherit->isChecked() ? defaults : previous);
    custom->setVisible(!inherit->isChecked());
    QObject::connect(inherit, &QCheckBox::toggled, custom, &QWidget::setHidden);
    form->addRow(custom);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel);
    form->addRow(buttons);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, [&] {
        if (source->currentIndex() < 0 || (inherit->isChecked() ? defaults : values())["encoder"].toString().isEmpty()) {
            QMessageBox::warning(&dialog, "Video track", "Select an available source and encoder.");
            return;
        }
        dialog.accept();
    });
    if (!dialog.exec()) return;
    if (!item) item = new QListWidgetItem(list);
    const auto label = name->text().trimmed().isEmpty() ? source->currentText() : name->text().trimmed();
    auto track = inherit->isChecked() ? defaults : values();
    track["useDefaults"] = inherit->isChecked();
    track["name"] = label;
    track["source"] = source->currentData().toString();
    setVideoItem(item, track, item->checkState() == Qt::Checked);
    list->setCurrentItem(item);
}
} // namespace

QJsonObject SourceRecordingDock::profile() const
{
    return profiles.value(selector->currentText()).toObject();
}

void SourceRecordingDock::save()
{
    if (!settings) return;
    settings->setValue("profiles", QJsonDocument(profiles).toJson(QJsonDocument::Compact));
    settings->setValue("current", selector->currentText());
    settings->sync();
    if (settings->status() != QSettings::NoError) showStatus("Could not save recording profiles.");
}

void SourceRecordingDock::configure()
{
    editing = true;
    refresh();
    const auto current = profile();
    QDialog dialog(this);
    dialog.setWindowTitle("Source Recording settings");
    auto *layout = new QVBoxLayout(&dialog);
    auto *form = new QFormLayout;
    layout->addLayout(form);
    auto *name = new QLineEdit(selector->currentText());
    name->setToolTip("Enter a new name to save a copy.");
    form->addRow("Profile (new name saves a copy)", name);
    auto *folder = new QLineEdit(current["folder"].toString());
    auto *browse = new QPushButton("Browse...");
    form->addRow(browse, folder);
    connect(browse, &QPushButton::clicked, &dialog, [&] {
        const auto path = QFileDialog::getExistingDirectory(&dialog, "Recording folder", folder->text());
        if (!path.isEmpty()) folder->setText(path);
    });
    auto *format = new QComboBox;
    format->addItems({"MP4 (Hybrid capture)", "MKV (remux after stop)"});
    format->setCurrentIndex(current["mkv"].toBool() ? 1 : 0);
    form->addRow("Format", format);
    auto *follow = new QCheckBox("Start and stop with streaming");
    follow->setChecked(current["follow"].toBool());
    form->addRow(follow);
    auto *followRecording = new QCheckBox("Follow OBS recording start/stop (records both files)");
    followRecording->setChecked(current["followRecording"].toBool());
    form->addRow(followRecording);
    connect(followRecording, &QCheckBox::toggled, follow, [follow](bool on) { if (on) follow->setChecked(false); });
    connect(follow, &QCheckBox::toggled, followRecording, [followRecording](bool on) {
        if (on) followRecording->setChecked(false);
    });
    auto *scenes = new QCheckBox("Add chapters on program scene changes");
    scenes->setChecked(current["scenes"].toBool());
    form->addRow(scenes);
    auto *tabs = new QTabWidget;
    layout->addWidget(tabs);
    auto *video = new QWidget;
    tabs->addTab(video, "Video tracks");
    auto *defaults = new QWidget;
    tabs->addTab(defaults, "Profile defaults");
    auto *defaultsForm = new QFormLayout(defaults);
    auto *defaultsHint = new QLabel("New video tracks use these settings. Edit a track to switch between profile defaults and custom settings.");
    defaultsHint->setWordWrap(true);
    defaultsForm->addRow(defaultsHint);
    const auto videoDefaults = videoFields(defaultsForm, current["videoDefaults"].toObject());
    auto *audioDefault = audioBitrate(current["audioKbps"].toInt(320), false);
    defaultsForm->addRow("AAC bitrate", audioDefault);
    auto *box = new QVBoxLayout(video);
    auto *list = new QListWidget;
    list->setDragDropMode(QAbstractItemView::InternalMove);
    box->addWidget(new QLabel("Drag to reorder. The first track is the primary video."));
    auto *storageHint = new QLabel("Save storage by checking tracks to blank when hidden on Program. "
                                   "Unchecked tracks keep recording.");
    storageHint->setWordWrap(true);
    box->addWidget(storageHint);
    box->addWidget(list);
    for (const auto &value : current["video"].toArray()) {
        const auto track = value.toObject();
        setVideoItem(new QListWidgetItem(list), track, track["saveStorage"].toBool(current["saveStorage"].toBool()));
    }
    list->setCurrentRow(0);
    auto *applyAll = new QPushButton("Use profile defaults for all video tracks");
    defaultsForm->addRow(applyAll);
    connect(applyAll, &QPushButton::clicked, &dialog, [list] {
        for (int i = 0; i < list->count(); ++i) {
            auto *item = list->item(i);
            auto track = item->data(Qt::UserRole).toJsonObject();
            track["useDefaults"] = true;
            setVideoItem(item, track, item->checkState() == Qt::Checked);
        }
    });
    auto *actions = new QHBoxLayout;
    box->addLayout(actions);
    auto *add = new QPushButton("Add");
    auto *change = new QPushButton("Edit");
    auto *remove = new QPushButton("Remove");
    for (auto *button : {add, change, remove}) actions->addWidget(button);
    connect(add, &QPushButton::clicked, &dialog, [=] {
        if (list->count() < MAX_OUTPUT_VIDEO_ENCODERS) editTrack(list, nullptr, videoDefaults());
        else QMessageBox::information(list, "Video", "OBS video track limit reached.");
    });
    connect(change, &QPushButton::clicked, &dialog, [=] {
        if (list->currentItem()) editTrack(list, list->currentItem(), videoDefaults());
    });
    connect(list, &QListWidget::itemDoubleClicked, &dialog, [=](auto *item) { editTrack(list, item, videoDefaults()); });
    connect(remove, &QPushButton::clicked, &dialog, [=] { delete list->takeItem(list->currentRow()); });
    auto *audio = new QWidget;
    auto *scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setWidget(audio);
    tabs->addTab(scroll, "Audio tracks");
    auto *mixes = new QGridLayout(audio);
    auto *hint = new QLabel("Choose up to 10 tracks from six OBS mixes or individual sources. "
                            "Source tracks follow mute and volume, even when the scene changes. "
                            "For 7–10 tracks, keep OBS open after stopping while the files are combined.");
    hint->setWordWrap(true);
    mixes->addWidget(hint, 0, 0, 1, 4);
    mixes->addWidget(new QLabel("Input"), 1, 1);
    mixes->addWidget(new QLabel("Track name"), 1, 2);
    mixes->addWidget(new QLabel("AAC bitrate"), 1, 3);
    QComboBox *rates[RecordingSession::maxAudioTracks];
    QMap<QString, QString> sources;
    obs_enum_sources([](void *data, obs_source_t *source) {
        if ((obs_source_get_output_flags(source) & OBS_SOURCE_AUDIO) && !obs_source_removed(source))
            static_cast<QMap<QString, QString> *>(data)->insert(QString::fromUtf8(obs_source_get_name(source)),
                                                               QString::fromUtf8(obs_source_get_uuid(source)));
        return true;
    }, &sources);
    QComboBox *inputs[RecordingSession::maxAudioTracks];
    QLineEdit *labels[RecordingSession::maxAudioTracks];
    const auto saved = current["audio"].toArray();
    for (int i = 0; i < RecordingSession::maxAudioTracks; ++i) {
        auto *input = inputs[i] = new QComboBox;
        input->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        input->setMinimumContentsLength(22);
        input->addItem("Off");
        for (int j = 0; j < MAX_AUDIO_MIXES; ++j) input->addItem(QString("OBS mix %1").arg(j + 1), j);
        if (!sources.isEmpty()) input->insertSeparator(input->count());
        for (auto it = sources.cbegin(); it != sources.cend(); ++it)
            input->addItem("Source: " + it.key(), it.value());
        const auto track = saved.at(i).toObject();
        if (!track.isEmpty()) {
            const auto key = track.contains("source") ? track["source"].toVariant() : QVariant(track["mixer"].toInt(-1));
            input->setCurrentIndex(input->findData(key));
            input->setPlaceholderText("Missing input - reselect");
        }
        const auto savedName = track["name"].toString();
        const bool defaultName = savedName == input->currentText() ||
            (track.contains("mixer") && savedName == QString("Mix %1").arg(track["mixer"].toInt() + 1));
        auto *label = labels[i] = new QLineEdit(defaultName ? QString() : savedName);
        auto *rate = rates[i] = audioBitrate(track["kbps"].toInt(), true);
        auto updateLabel = [input, label, rate] {
            rate->setEnabled(input->currentIndex() > 0);
            label->setEnabled(input->currentIndex() > 0);
            label->setPlaceholderText(input->currentIndex() > 0 ? input->currentText() : QString());
        };
        updateLabel();
        connect(input, &QComboBox::currentIndexChanged, label, updateLabel);
        mixes->addWidget(new QLabel(QString::number(i + 1)), i + 2, 0);
        mixes->addWidget(input, i + 2, 1);
        mixes->addWidget(label, i + 2, 2);
        mixes->addWidget(rate, i + 2, 3);
    }
    auto *chaptersPage = new QWidget;
    tabs->addTab(chaptersPage, "Chapter hotkeys");
    auto *chapterLayout = new QVBoxLayout(chaptersPage);
    auto *chapterHint = new QLabel("Add labels shared by all recording profiles. After saving, open OBS Settings → Hotkeys "
                                  "and search for “Creatora: Chapter” to assign shortcuts.");
    chapterHint->setWordWrap(true);
    chapterLayout->addWidget(chapterHint);
    auto *presets = new QListWidget;
    chapterLayout->addWidget(presets);
    for (const auto &value : chapterPresets) {
        const auto preset = value.toObject();
        auto *item = new QListWidgetItem(preset["label"].toString(), presets);
        item->setData(Qt::UserRole, preset["id"].toString());
    }
    auto *chapterActions = new QHBoxLayout;
    chapterLayout->addLayout(chapterActions);
    auto *addLabel = new QPushButton("Add label");
    auto *renameLabel = new QPushButton("Rename");
    auto *removeLabel = new QPushButton("Remove");
    for (auto *button : {addLabel, renameLabel, removeLabel}) chapterActions->addWidget(button);
    auto selectionChanged = [=](int row) {
        renameLabel->setEnabled(row >= 0);
        removeLabel->setEnabled(row >= 0);
    };
    connect(presets, &QListWidget::currentRowChanged, &dialog, selectionChanged);
    selectionChanged(presets->currentRow());
    auto editLabel = [presets](QListWidgetItem *item) {
        bool ok = false;
        const auto text = QInputDialog::getText(presets, "Chapter hotkey", "Chapter label", QLineEdit::Normal,
                                                item ? item->text() : QString(), &ok).trimmed();
        if (!ok) return;
        const auto matches = presets->findItems(text, Qt::MatchFixedString);
        if (text.isEmpty() || (!matches.isEmpty() && matches.first() != item)) {
            QMessageBox::warning(presets, "Chapter hotkey", "Enter a unique, non-empty chapter label.");
            return;
        }
        if (!item) {
            item = new QListWidgetItem(presets);
            item->setData(Qt::UserRole, QUuid::createUuid().toString(QUuid::WithoutBraces));
        }
        item->setText(text);
        presets->setCurrentItem(item);
    };
    connect(addLabel, &QPushButton::clicked, &dialog, [=] { editLabel(nullptr); });
    connect(renameLabel, &QPushButton::clicked, &dialog, [=] { editLabel(presets->currentItem()); });
    connect(presets, &QListWidget::itemDoubleClicked, &dialog, editLabel);
    connect(removeLabel, &QPushButton::clicked, &dialog, [=] { delete presets->takeItem(presets->currentRow()); });
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, [&] {
        QJsonArray videos, audioTracks;
        const auto shared = videoDefaults();
        if (shared["encoder"].toString().isEmpty()) {
            tabs->setCurrentWidget(defaults);
            QMessageBox::warning(&dialog, "Profile defaults", "Select an available encoder.");
            return;
        }
        for (int i = 0; i < list->count(); ++i) {
            const auto *item = list->item(i);
            auto track = recordingVideoTrack(item->data(Qt::UserRole).toJsonObject(), shared);
            track["saveStorage"] = item->checkState() == Qt::Checked;
            videos.append(track);
        }
        for (int i = 0; i < RecordingSession::maxAudioTracks; ++i) {
            auto *input = inputs[i];
            if (input->currentIndex() < 0) {
                QMessageBox::warning(&dialog, "Audio tracks", QString("Select a replacement or Off for track %1.").arg(i + 1));
                return;
            }
            if (!input->currentIndex()) continue;
            const auto label = labels[i]->text().trimmed();
            const auto key = input->currentData();
            QJsonObject track{{"name", label.isEmpty() ? input->currentText() : label}};
            if (const int rate = rates[i]->currentData().toInt()) track["kbps"] = rate;
            if (key.typeId() == QMetaType::Int) track["mixer"] = key.toInt();
            else track["source"] = key.toString();
            audioTracks.append(track);
        }
        const auto key = name->text().trimmed();
        if (key.isEmpty() || (profiles.contains(key) && selector->currentText() != key)) {
            QMessageBox::warning(&dialog, "Profile", "Choose a unique profile name.");
            return;
        }
        if (videos.isEmpty() || audioTracks.isEmpty() || !QDir::isAbsolutePath(folder->text()) || !QDir(folder->text()).exists()) {
            QMessageBox::warning(&dialog, "Profile", "Choose a recording folder, video and audio tracks.");
            return;
        }
        QJsonArray updated;
        for (int i = 0; i < presets->count(); ++i) {
            const auto *item = presets->item(i);
            updated.append(QJsonObject{{"id", item->data(Qt::UserRole).toString()}, {"label", item->text()}});
        }
        if (updated != chapterPresets) {
            auto *config = obs_frontend_get_profile_config();
            if (!settings || !chapterKeys.load(updated, config, hotkey, this)) {
                chapterKeys.load(chapterPresets, config, hotkey, this);
                QMessageBox::warning(&dialog, "Chapter hotkeys", "Could not register the chapter hotkeys.");
                return;
            }
            chapterPresets = updated;
            settings->setValue("chapterPresets", QJsonDocument(chapterPresets).toJson(QJsonDocument::Compact));
        }
        profiles[key] = QJsonObject{{"folder", folder->text()}, {"video", videos}, {"audio", audioTracks},
                                    {"videoDefaults", shared}, {"audioKbps", audioDefault->currentData().toInt()},
                                    {"mkv", format->currentIndex() == 1}, {"follow", follow->isChecked()},
                                    {"followRecording", followRecording->isChecked()}, {"scenes", scenes->isChecked()}};
        if (selector->findText(key) < 0) selector->addItem(key);
        selector->setCurrentText(key);
        save();
        dialog.accept();
    });
    dialog.exec();
    editing = false;
    refresh();
}

SourceRecordingDock::SourceRecordingDock()
{
    if (auto *path = creatoraModuleConfigPath("source-recording.ini")) {
        settings = std::make_unique<QSettings>(QString::fromUtf8(path), QSettings::IniFormat);
        bfree(path);
        profiles = QJsonDocument::fromJson(settings->value("profiles").toByteArray()).object();
        chapterPresets = QJsonDocument::fromJson(settings->value("chapterPresets").toByteArray()).array();
    }
    auto *layout = new QVBoxLayout(this);
    auto *row = new QHBoxLayout;
    selector = new QComboBox;
    selector->addItems(profiles.isEmpty() ? QStringList{"Default"} : profiles.keys());
    if (settings) selector->setCurrentText(settings->value("current").toString());
    edit = new QPushButton("Settings");
    auto *folder = new QPushButton("Folder");
    row->addWidget(selector, 1);
    row->addWidget(edit);
    row->addWidget(folder);
    layout->addLayout(row);
    summary = new QLabel;
    status = new QLabel;
    status->hide();
    for (auto *label : {summary, status}) {
        label->setWordWrap(true);
        label->setTextFormat(Qt::PlainText);
        label->setTextInteractionFlags(Qt::TextSelectableByMouse);
        layout->addWidget(label);
    }
    layout->addStretch();
    auto *splitHint = new QLabel("Use this if your video editor only sees the first video track.");
    auto hintFont = splitHint->font();
    if (hintFont.pointSizeF() > 0) hintFont.setPointSizeF(hintFont.pointSizeF() * 0.9);
    else if (hintFont.pixelSize() > 0) hintFont.setPixelSize(qRound(hintFont.pixelSize() * 0.9));
    splitHint->setFont(hintFont);
    splitHint->setTextFormat(Qt::PlainText);
    splitHint->setWordWrap(true);
    splitHint->setForegroundRole(QPalette::PlaceholderText);
    split = new QPushButton("Split video files");
    layout->addWidget(split);
    connect(split, &QPushButton::clicked, this, [this, splitHint] {
        const auto file = QFileDialog::getOpenFileName(this, "Split video files", profile()["folder"].toString(),
                                                       "Recordings (*.mp4 *.mkv)");
        if (file.isEmpty() || session || remux || closed || splitter.busy()) return;
        splitHint->setText("Splitting tracks without re-encoding. Keep OBS open...");
        splitter.start(file, {});
        refresh();
    });
    layout->addWidget(splitHint);
    connect(&splitter, &RecordingSplitter::completed, this, [this, splitHint](
                bool ok, const QString &result, const QString &projectError) {
        splitHint->setText(ok ? "Tracks saved in " + QDir::toNativeSeparators(result) : result);
        if (!projectError.isEmpty()) splitHint->setText(splitHint->text() + "\n" + projectError);
        refresh();
        if (ok) QDesktopServices::openUrl(QUrl::fromLocalFile(result));
    });
    auto *markers = new QHBoxLayout;
    title = new QLineEdit;
    title->setPlaceholderText("Optional chapter name");
    mark = new QPushButton("Add chapter");
    markers->addWidget(title);
    markers->addWidget(mark);
    layout->addLayout(markers);
    auto *controls = new QHBoxLayout;
    toggle = new QPushButton;
    pause = new QPushButton("Pause");
    controls->addWidget(toggle, 1);
    controls->addWidget(pause);
    layout->addLayout(controls);
    connect(selector, &QComboBox::currentTextChanged, this, [this] { save(); refresh(); });
    connect(edit, &QPushButton::clicked, this, &SourceRecordingDock::configure);
    connect(folder, &QPushButton::clicked, this, [this] {
        QDesktopServices::openUrl(QUrl::fromLocalFile(profile()["folder"].toString()));
    });
    connect(toggle, &QPushButton::clicked, this, [this] {
        control(!session);
    });
    connect(pause, &QPushButton::clicked, this, [this] {
        if (!session || !session->pause(pausedAt < 0)) return;
        if (pausedAt < 0) pausedAt = clock.elapsed();
        else {
            pausedMs += clock.elapsed() - pausedAt;
            pausedAt = -1;
        }
        refresh();
        tick();
    });
    connect(mark, &QPushButton::clicked, this, [this] { chapter(title->text().trimmed()); title->clear(); });
    connect(title, &QLineEdit::returnPressed, mark, &QPushButton::click);
    auto *timer = new QTimer(this);
    connect(timer, &QTimer::timeout, this, &SourceRecordingDock::tick);
    timer->start(1000);
    toggleKey = obs_hotkey_register_frontend("Creatora.SourceRecord", "Creatora: Toggle source recording", hotkey, this);
    chapterKey = obs_hotkey_register_frontend("Creatora.SourceChapter", "Creatora: Add recording chapter", hotkey, this);
    obs_frontend_add_event_callback(eventCallback, this);
    refresh();
}

void SourceRecordingDock::showStatus(const QString &message)
{
    status->setText(message);
    status->show();
}

void SourceRecordingDock::refresh()
{
    const bool idle = !session && !remux && !editing && !closed;
    const bool active = session && !session->stopping;
    edit->setEnabled(idle);
    split->setEnabled(idle && !splitter.busy());
    selector->setEnabled(idle);
    toggle->setEnabled(idle || active);
    toggle->setText(!session ? "Start recording" : active ? "Stop recording" : "Finalizing...");
    toggle->setStyleSheet(active ? "QPushButton { background-color: #ba2938; color: white; }"
                                   "QPushButton:hover { background-color: #d03242; }"
                                   "QPushButton:pressed { background-color: #941f2b; }" : "");
    pause->setEnabled(active && session->canPause);
    pause->setToolTip(session && !session->canPause ? "Pause requires every frame rate divisor to be 1." : "");
    pause->setText(pausedAt < 0 ? "Pause" : "Resume");
    mark->setEnabled(active && pausedAt < 0);
    title->setEnabled(mark->isEnabled());
    const auto config = profile();
    QStringList names;
    for (const auto &track : config["video"].toArray()) names << track.toObject()["name"].toString();
    summary->setText(QString("%1  |  %2 video, %3 audio%4\n%5")
        .arg(config["mkv"].toBool() ? "MKV" : config["audio"].toArray().size() > MAX_OUTPUT_AUDIO_ENCODERS ? "MP4" : "Hybrid MP4").arg(names.size()).arg(config["audio"].toArray().size())
        .arg(config["followRecording"].toBool() ? "  |  Follow OBS" : config["follow"].toBool() ? "  |  Auto" : "", names.join(" / ")));
}

QString SourceRecordingDock::control(bool startRecording, const QString &subfolder, const QString &prefix)
{
    if (closed) return "source_recording_disabled";
    if (startRecording) return start(Trigger::Manual, subfolder, prefix);
    if (!session) return "not_recording";
    if (session->stopping || session->finished()) return "finalizing";
    session->stop();
    refresh();
    return {};
}

QString SourceRecordingDock::start(Trigger source, const QString &subfolder, const QString &prefix)
{
    if (closed || editing || remux) return "busy";
    if (session) return session->stopping || session->finished() ? "finalizing" : "already_recording";
    auto next = std::make_unique<RecordingSession>();
    auto config = profile();
    config["subfolder"] = subfolder;
    config["filenamePrefix"] = prefix;
    const auto error = next->start(config);
    if (!error.isEmpty()) {
        showStatus(error);
        blog(LOG_WARNING, "[Creatora] %s", error.toUtf8().constData());
        return "start_failed";
    }
    session = std::move(next);
    trigger = source;
    pausedAt = -1;
    pausedMs = 0;
    clock.start();
    refresh();
    tick();
    return {};
}

void SourceRecordingDock::chapter(const QString &name)
{
    if (session && session->chapter(name)) tick();
}

void SourceRecordingDock::tick()
{
    if (closed || !session) return;
    if (session->finished()) {
        const auto path = session->path;
        const bool failed = session->failed();
        const auto extra = session->extraPath;
        const auto offset = session->extraOffsetUs();
        session.reset();
        if (failed) showStatus("Recording interrupted. Check the OBS log and files: " + path + " " + extra);
        else if (!extra.isEmpty() || profile()["mkv"].toBool()) convert(path, extra, offset);
        else showStatus("Saved " + path);
        refresh();
        return;
    }
    if (session->stopping) return;
    if (session->interrupted()) {
        session->stop();
        refresh();
        return;
    }
    const auto seconds = ((pausedAt < 0 ? clock.elapsed() : pausedAt) - pausedMs) / 1000;
    const QStorageInfo disk(profile()["folder"].toString());
    if (disk.isReady() && disk.bytesAvailable() < 512LL * 1024 * 1024) {
        showStatus("Low disk space. Finalizing recording...");
        session->stop();
        refresh();
        return;
    }
    showStatus(QString("%1 %2:%3:%4  |  %5 chapters\n%6 MiB written  |  %7 GiB free")
        .arg(pausedAt < 0 ? "Recording" : "Paused").arg(seconds / 3600, 2, 10, QChar('0'))
        .arg(seconds / 60 % 60, 2, 10, QChar('0')).arg(seconds % 60, 2, 10, QChar('0')).arg(session->chapterCount())
        .arg(session->bytes() / 1048576).arg(disk.bytesAvailable() / 1073741824));
}

void SourceRecordingDock::convert(const QString &path, const QString &extra, int64_t offsetUs)
{
    const auto target = path.chopped(4) + (profile()["mkv"].toBool() ? ".mkv" : "-merged.mp4");
    const auto originals = extra.isEmpty() ? path : path + " and " + extra;
    const auto required = QFileInfo(path).size() + (extra.isEmpty() ? 0 : QFileInfo(extra).size());
    if (QStorageInfo(path).bytesAvailable() < required + 512LL * 1024 * 1024) {
        showStatus("Not enough space to finalize. Kept " + originals);
        return;
    }
    showStatus("Combining tracks without re-encoding. Keep OBS open...");
    const auto names = [this](const QString &kind) {
        QStringList result;
        const auto tracks = profile()[kind].toArray();
        for (const auto &track : tracks) result << track.toObject()["name"].toString();
        return result;
    };
    const auto ok = std::make_shared<bool>(false);
    remux = QThread::create([path, extra, offsetUs, target, ok, video = names("video"), audio = names("audio")] {
        *ok = RecordingSplitter::remux(path, target, video, audio, extra, offsetUs);
    });
    remux->setParent(this);
    connect(remux, &QThread::finished, this, [this, path, extra, originals, target, ok] {
        if (*ok && QFileInfo(target).size() > 0) {
            QString message = "Saved " + target;
            for (const auto &file : {path, extra})
                if (!file.isEmpty() && !QFile::remove(file)) message += "\nRetained " + file;
            showStatus(message);
        } else {
            showStatus("Remux failed. Kept " + originals);
        }
        remux->deleteLater();
        remux = nullptr;
        refresh();
    });
    remux->start();
}

void SourceRecordingDock::activateProfile()
{
    if (profiles.isEmpty()) profiles.insert("Default", defaultProfile());
    loadKeys();
    refresh();
}

void SourceRecordingDock::loadKeys()
{
    auto *config = obs_frontend_get_profile_config();
    if (!config) return;
    loadRecordingBinding(config, toggleKey, "Creatora.SourceRecord");
    loadRecordingBinding(config, chapterKey, "Creatora.SourceChapter");
    if (!chapterKeys.load(chapterPresets, config, hotkey, this))
        showStatus("Could not register the chapter hotkeys.");
}

void SourceRecordingDock::hotkey(void *data, obs_hotkey_id id, obs_hotkey_t *, bool pressed)
{
    if (!pressed) return;
    auto *dock = static_cast<SourceRecordingDock *>(data);
    QMetaObject::invokeMethod(dock, [dock, id] {
        if (dock->closed) return;
        if (id == dock->toggleKey) dock->toggle->click();
        else if (id == dock->chapterKey) dock->mark->click();
        else if (dock->mark->isEnabled()) {
            const auto label = dock->chapterKeys.label(id);
            if (!label.isEmpty()) dock->chapter(label);
        }
    }, Qt::QueuedConnection);
}

void SourceRecordingDock::eventCallback(obs_frontend_event event, void *data)
{
    auto *dock = static_cast<SourceRecordingDock *>(data);
    if (event == OBS_FRONTEND_EVENT_EXIT || event == OBS_FRONTEND_EVENT_SCRIPTING_SHUTDOWN) {
        dock->shutdown();
        return;
    }
    // OBS checks for live source references before loading the next collection.
    if (event == OBS_FRONTEND_EVENT_SCENE_COLLECTION_CLEANUP && dock->session) {
        const auto path = dock->session->path;
        dock->session.reset();
        dock->showStatus("Scene collection changed. Check recording: " + path);
        dock->refresh();
        return;
    }
    QMetaObject::invokeMethod(dock, [dock, event] {
        if (dock->closed) return;
        if (event == OBS_FRONTEND_EVENT_FINISHED_LOADING || event == OBS_FRONTEND_EVENT_PROFILE_CHANGED) {
            dock->activateProfile();
        } else if (event == OBS_FRONTEND_EVENT_STREAMING_STARTED && dock->profile()["follow"].toBool() &&
                   obs_frontend_streaming_active()) {
            dock->start(Trigger::Streaming);
        } else if (event == OBS_FRONTEND_EVENT_RECORDING_STARTED && dock->profile()["followRecording"].toBool() &&
                   obs_frontend_recording_active()) {
            dock->start(Trigger::Recording);
        } else if ((event == OBS_FRONTEND_EVENT_STREAMING_STOPPING && dock->trigger == Trigger::Streaming) ||
                   ((event == OBS_FRONTEND_EVENT_RECORDING_STOPPING || event == OBS_FRONTEND_EVENT_RECORDING_STOPPED) &&
                    dock->trigger == Trigger::Recording)) {
            dock->control(false);
        } else if (event == OBS_FRONTEND_EVENT_SCENE_CHANGED && dock->session && dock->profile()["scenes"].toBool()) {
            OBSSourceAutoRelease scene = obs_frontend_get_current_scene();
            if (scene) dock->chapter(QString::fromUtf8(obs_source_get_name(scene)));
        }
    }, Qt::QueuedConnection);
}

void SourceRecordingDock::shutdown()
{
    if (closed) return;
    closed = true;
    obs_frontend_remove_event_callback(eventCallback, this);
    obs_hotkey_unregister(toggleKey);
    obs_hotkey_unregister(chapterKey);
    chapterKeys.clear();
    splitter.cancel();
    if (remux) {
        remux->disconnect(this);
        remux->requestInterruption();
        remux->wait();
    }
    session.reset();
}

SourceRecordingDock::~SourceRecordingDock() { shutdown(); }
