#pragma once

#include <obs.hpp>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMap>
#include <QSpinBox>
#include <memory>

// Use the installed encoder's choices and callbacks. In particular, quality
// controls differ between x264, NVENC, AMF and Quick Sync.
inline bool editRecordingEncoder(QWidget *parent, const QByteArray &id, QJsonObject &options)
{
    std::unique_ptr<obs_properties_t, decltype(&obs_properties_destroy)> props(
        obs_get_encoder_properties(id.constData()), obs_properties_destroy);
    OBSDataAutoRelease settings = obs_encoder_defaults(id.constData());
    if (!props || !settings) return false;
    obs_data_set_int(settings, "keyint_sec", 2);
    OBSDataAutoRelease saved = obs_data_create_from_json(QJsonDocument(options).toJson().constData());
    obs_data_apply(settings, saved);

    QDialog dialog(parent);
    dialog.setWindowTitle("Advanced encoder settings");
    auto *form = new QFormLayout(&dialog);
    QMap<QString, QWidget *> fields;
    QComboBox *rate = nullptr;
    for (const auto key : {"rate_control", "max_bitrate", "cqp", "crf", "target_quality", "icq_quality",
                           "qp", "qpi", "qpp", "qpb", "keyint_sec", "preset", "preset2", "target_usage",
                           "tune", "multipass", "profile", "bf", "bframes"}) {
        auto *property = obs_properties_get(props.get(), key);
        if (!property) continue;
        QWidget *field = nullptr;
        if (obs_property_get_type(property) == OBS_PROPERTY_INT) {
            auto *spin = new QSpinBox;
            spin->setRange(obs_property_int_min(property), obs_property_int_max(property));
            spin->setSingleStep(qMax(1, obs_property_int_step(property)));
            spin->setSuffix(QString::fromUtf8(obs_property_int_suffix(property)));
            spin->setValue(int(obs_data_get_int(settings, key)));
            field = spin;
        } else if (obs_property_get_type(property) == OBS_PROPERTY_LIST) {
            const auto format = obs_property_list_format(property);
            if (format != OBS_COMBO_FORMAT_STRING && format != OBS_COMBO_FORMAT_INT) continue;
            auto *combo = new QComboBox;
            if (QByteArray(key) == "rate_control") {
                rate = combo;
                combo->addItem("Automatic (CBR or storage-saving VBR)");
            }
            for (size_t i = 0; i < obs_property_list_item_count(property); ++i) {
                if (obs_property_list_item_disabled(property, i)) continue;
                const QVariant value = format == OBS_COMBO_FORMAT_INT
                    ? QVariant(qlonglong(obs_property_list_item_int(property, i)))
                    : QVariant(QString::fromUtf8(obs_property_list_item_string(property, i)));
                combo->addItem(QString::fromUtf8(obs_property_list_item_name(property, i)), value);
            }
            const QVariant value = format == OBS_COMBO_FORMAT_INT
                ? QVariant(qlonglong(obs_data_get_int(settings, key)))
                : QVariant(QString::fromUtf8(obs_data_get_string(settings, key)));
            if (combo != rate || options.contains(key)) combo->setCurrentIndex(qMax(0, combo->findData(value)));
            field = combo;
        }
        if (!field) continue;
        fields.insert(key, field);
        form->addRow(QString::fromUtf8(obs_property_description(property)), field);
    }
    auto update = [&] {
        if (rate) {
            const auto mode = rate->currentData().toByteArray();
            obs_data_set_string(settings, "rate_control", mode.isEmpty() ? "CBR" : mode.constData());
        }
        obs_properties_apply_settings(props.get(), settings);
        for (auto it = fields.begin(); it != fields.end(); ++it) {
            auto *property = obs_properties_get(props.get(), it.key().toUtf8().constData());
            form->setRowVisible(it.value(), property && obs_property_visible(property));
        }
    };
    if (rate) QObject::connect(rate, &QComboBox::currentIndexChanged, &dialog, update);
    update();
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel |
                                         QDialogButtonBox::RestoreDefaults);
    form->addRow(buttons);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    QObject::connect(buttons, &QDialogButtonBox::clicked, &dialog, [&](QAbstractButton *button) {
        if (buttons->buttonRole(button) == QDialogButtonBox::ResetRole) dialog.done(2);
    });
    const int result = dialog.exec();
    if (!result) return false;
    options = {};
    if (result == QDialog::Accepted) {
        for (auto it = fields.begin(); it != fields.end(); ++it) {
            if (!form->isRowVisible(it.value())) continue;
            if (auto *spin = qobject_cast<QSpinBox *>(it.value())) options[it.key()] = spin->value();
            else if (auto *combo = qobject_cast<QComboBox *>(it.value()); combo->currentData().isValid())
                options[it.key()] = QJsonValue::fromVariant(combo->currentData());
        }
    }
    return true;
}
