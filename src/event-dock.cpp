#include "event-dock.hpp"
#include "chat-dock.hpp"
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFontComboBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QScrollBar>
#include <QSpinBox>
#include <QVBoxLayout>

namespace {
constexpr int builtins = 3;
struct Filter {
    const char *label;
    const char *twitch;
    const char *youtube;
};
constexpr Filter filters[] = {
    {"New subs / members", "channel.subscribe", "newSponsorEvent"},
    {"Resubs / member milestones", "channel.subscription.message", "memberMilestoneChatEvent"},
    {"Membership upgrades", nullptr, "membership.upgrade"},
    {"Gifts sent", "channel.subscription.gift", "membershipGiftingEvent"},
    {"Gifts received", "gift.received", "giftMembershipReceivedEvent"},
    {"Follows", "channel.follow", nullptr},
    {"Raids", "channel.raid", nullptr},
    {"Cheers", "channel.cheer", nullptr},
    {"Channel points", "channel.channel_points_custom_reward_redemption.add", nullptr},
    {"Super Chats", nullptr, "superChatEvent"},
    {"Super Stickers", nullptr, "superStickerEvent"},
    {"Stream started", "stream.online", "stream.online"},
    {"Stream ended", "stream.offline", "stream.offline"},
    {"Stream updated", "channel.update", "channel.update"}
};
}

EventDock::EventDock(QWidget *parent, Store store) : QTabWidget(parent), store_(std::move(store))
{
    setTabBar(new PlatformTabBar(this));
    setUsesScrollButtons(true);
    for (int i = 0; i < builtins; ++i) {
        auto *feed = new QTextBrowser(this);
        ChatDock::prepare(feed);
        feeds_.append(feed);
        if (!i) addTab(feed, "All");
        else {
            addTab(feed, ChatDock::platformIcon(i == 1), {});
            setTabToolTip(i, i == 1 ? "Twitch" : "YouTube");
        }
    }
    auto *tools = new QWidget(this);
    auto *row = new QHBoxLayout(tools);
    row->setContentsMargins(0,0,0,0);
    auto *add = new QPushButton("+", tools);
    add->setFixedWidth(32);
    add->setToolTip("Create event tab");
    auto *gear = ChatDock::settingsButton(tools, "Event settings");
    row->addWidget(add);
    row->addWidget(gear);
    setCornerWidget(tools);
    connect(gear, &QPushButton::clicked, this, &EventDock::settings);
    connect(add, &QPushButton::clicked, this, &EventDock::createTab);
}

void EventDock::configure(const QJsonObject &options)
{
    for (auto *dialog : findChildren<QDialog *>()) dialog->reject();
    while (count() > builtins) {
        feeds_.removeLast();
        delete widget(count() - 1);
    }
    history_.clear();
    for (auto *feed : feeds_) {
        feed->clear();
        ChatDock::prepare(feed);
    }
    options_ = options;
    applyFont();
    for (const auto &tab : options.value("tabs").toArray()) addCustom(tab.toObject());
    setCurrentIndex(0);
}

void EventDock::setPlaceholderText(const QString &text)
{
    feeds_[0]->setPlaceholderText(text);
    feeds_[1]->setPlaceholderText(text);
}

void EventDock::applyFont()
{
    auto f = font();
    if (!options_.value("font").toString().isEmpty()) f.setFamily(options_.value("font").toString());
    if (options_.value("size").toInt() > 0) f.setPointSize(options_.value("size").toInt());
    for (auto *feed : feeds_) feed->setFont(f);
}

void EventDock::settings()
{
    auto *dialog = new QDialog(this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle("Event settings");
    auto *form = new QFormLayout(dialog);
    auto *family = new QFontComboBox(dialog);
    family->setCurrentFont(feeds_[0]->font());
    form->addRow("Font", family);
    auto *size = new QSpinBox(dialog);
    size->setRange(6, 48);
    size->setValue(QFontInfo(feeds_[0]->font()).pointSize());
    form->addRow("Size (pt)", size);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, dialog);
    form->addRow(buttons);
    connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    connect(buttons, &QDialogButtonBox::accepted, dialog, [this, dialog, family, size] {
        auto options = options_;
        options["font"] = family->currentFont().family();
        options["size"] = size->value();
        if (!store_(options)) {
            QMessageBox::warning(dialog, "Events", "Could not save event settings for this profile.");
            return;
        }
        options_ = options;
        applyFont();
        dialog->accept();
    });
    dialog->open();
}

bool EventDock::save(const QJsonArray &tabs)
{
    auto options = options_;
    options["tabs"] = tabs;
    if (!store_(options)) {
        QMessageBox::warning(this, "Events", "Could not save event tabs for this profile.");
        return false;
    }
    options_ = options;
    return true;
}

void EventDock::createTab()
{
    auto *dialog = new QDialog(this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle("Create event tab");
    auto *form = new QFormLayout(dialog);
    auto *name = new QLineEdit(dialog);
    name->setMaxLength(32);
    name->setPlaceholderText("e.g. New subs");
    form->addRow("Name", name);
    auto *service = new QComboBox(dialog);
    service->addItems({"Both", "Twitch", "YouTube"});
    form->addRow("Service", service);
    auto *group = new QGroupBox("Include events", dialog);
    auto *list = new QVBoxLayout(group);
    form->addRow(group);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, dialog);
    form->addRow(buttons);
    auto *ok = buttons->button(QDialogButtonBox::Ok);
    ok->setText("Create");
    auto selected = [group] {
        QJsonArray types;
        for (auto *box : group->findChildren<QCheckBox *>())
            if (box->isEnabled() && box->isChecked())
                for (const auto &type : box->property("types").toStringList())
                    if (!types.contains(type)) types.append(type);
        return types;
    };
    auto validate = [this, name, selected, ok] {
        const auto title = name->text().trimmed();
        bool valid = !title.isEmpty() && !selected().isEmpty();
        for (int i = 0; i < count(); ++i)
            if (title.compare(i < builtins && i ? tabToolTip(i) : tabText(i), Qt::CaseInsensitive) == 0) valid = false;
        ok->setEnabled(valid);
    };
    for (const auto &filter : filters) {
        auto *box = new QCheckBox(filter.label, group);
        list->addWidget(box);
        QStringList types;
        if (filter.twitch) types << filter.twitch;
        if (filter.youtube) types << filter.youtube;
        box->setProperty("types", types);
        connect(service, &QComboBox::currentIndexChanged, box, [box, filter](int index) {
            box->setEnabled(index == 0 || (index == 1 ? filter.twitch : filter.youtube) != nullptr);
        });
        connect(box, &QCheckBox::toggled, dialog, validate);
    }
    connect(service, &QComboBox::currentIndexChanged, dialog, validate);
    connect(name, &QLineEdit::textChanged, dialog, validate);
    validate();
    connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    connect(buttons, &QDialogButtonBox::accepted, dialog, [this, dialog, name, service, selected] {
        QJsonObject tab{{"name", name->text().trimmed()}, {"types", selected()},
                        {"service", service->currentIndex() ? service->currentText() : QString()}};
        auto tabs = options_.value("tabs").toArray();
        tabs.append(tab);
        if (!save(tabs)) return;
        addCustom(tab);
        setCurrentIndex(count() - 1);
        dialog->accept();
    });
    dialog->open();
}

void EventDock::addCustom(const QJsonObject &tab)
{
    auto *page = new QWidget(this);
    auto *layout = new QVBoxLayout(page);
    layout->setContentsMargins(0,0,0,0);
    auto *feed = new QTextBrowser(page);
    feed->setFont(feeds_[0]->font());
    ChatDock::prepare(feed);
    feed->setPlaceholderText("Waiting for matching events…");
    feeds_.append(feed);
    layout->addWidget(feed);
    auto *row = new QHBoxLayout;
    layout->addLayout(row);
    auto *remove = new QPushButton("Remove tab", page);
    auto *clear = new QPushButton("Clear list", page);
    row->addWidget(remove);
    row->addStretch();
    row->addWidget(clear);
    const int index = addTab(page, tab["name"].toString());
    setTabToolTip(index, tab["service"].toString().isEmpty() ? "Twitch + YouTube" : tab["service"].toString());
    connect(clear, &QPushButton::clicked, feed, [feed] {
        feed->clear();
        ChatDock::prepare(feed);
    });
    connect(remove, &QPushButton::clicked, page, [this, page] { removeCustom(page); });
    for (const auto &event : std::as_const(history_)) showEvent(index, event);
}

void EventDock::removeCustom(QWidget *page)
{
    const int index = indexOf(page);
    if (index < builtins) return;
    auto *confirm = new QMessageBox(QMessageBox::Question, "Remove event tab",
        "Remove this tab? The other lists will keep their events.", QMessageBox::Yes | QMessageBox::Cancel, this);
    confirm->setDefaultButton(QMessageBox::Cancel);
    confirm->setAttribute(Qt::WA_DeleteOnClose);
    connect(confirm, &QMessageBox::finished, page, [this, page, index](int result) {
        if (result != QMessageBox::Yes || indexOf(page) != index) return;
        auto tabs = options_.value("tabs").toArray();
        tabs.removeAt(index - builtins);
        if (!save(tabs)) return;
        feeds_.removeAt(index);
        removeTab(index);
        page->deleteLater();
    });
    confirm->open();
}

void EventDock::showEvent(int index, const Event &event)
{
    if (index >= builtins) {
        const auto tab = options_.value("tabs").toArray().at(index - builtins).toObject();
        const auto service = tab["service"].toString();
        if (!service.isEmpty() && service != event.platform) return;
        if (!tab["types"].toArray().contains(event.type)) return;
    }
    auto *feed = feeds_[index];
    auto *bar = feed->verticalScrollBar();
    const bool follow = bar->value() == bar->maximum();
    feed->append(event.html);
    if (follow) bar->setValue(bar->maximum());
}

void EventDock::append(const QString &platform, const QString &type, const QString &time,
                       const QString &text, const QString &id)
{
    if (!id.isEmpty())
        for (const auto &previous : std::as_const(history_))
            if (previous.platform == platform && previous.id == id) return;
    QString label;
    if (platform == "YouTube") {
        if (type == "newSponsorEvent") label = "New member";
        else if (type == "membership.upgrade") label = "Membership upgrade";
        else if (type == "memberMilestoneChatEvent") label = "Member milestone";
        else if (type == "membershipGiftingEvent") label = "Membership gift";
        else if (type == "giftMembershipReceivedEvent") label = "Gift received";
        else if (type == "superChatEvent") label = "Super Chat";
        else if (type == "superStickerEvent") label = "Super Sticker";
    }
    const auto html = ChatDock::prefix(platform, time) + (label.isEmpty() ? QString() : label + " · ") +
        text.left(1200).simplified().toHtmlEscaped();
    history_.append({platform, type, html, id});
    if (history_.size() > 500) history_.removeFirst();
    showEvent(0, history_.last());
    showEvent(platform == "Twitch" ? 1 : 2, history_.last());
    for (int i = builtins; i < count(); ++i) showEvent(i, history_.last());
}
