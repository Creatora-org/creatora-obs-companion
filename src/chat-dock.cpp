#include "chat-dock.hpp"
#include <QCheckBox>
#include <QDateTime>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFontComboBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLineEdit>
#include <QLabel>
#include <QInputDialog>
#include <QTimer>
#include <QRegularExpression>
#include <QVBoxLayout>
#include <QMessageBox>
#include <QPainter>
#include <QPushButton>
#include <QScopedValueRollback>
#include <QScrollBar>
#include <QSpinBox>
#include <QStackedWidget>
#include <QStyleOptionTab>

namespace {
QPixmap icon(bool twitch)
{
    QPixmap image(48, 48);
    image.fill(Qt::transparent);
    QPainter p(&image);
    p.setRenderHint(QPainter::Antialiasing);
    p.scale(2, 2);
    p.setPen(Qt::NoPen);
    if (twitch) {
        p.setBrush(QColor("#a970ff"));
        p.drawPolygon(QPolygon{{2,5},{6,1},{22,1},{22,12},{15,19},{12,19},{7,24},{7,19},{2,19}});
        p.setBrush(Qt::white);
        p.drawPolygon(QPolygon{{7,3},{20,3},{20,11},{16,15},{13,15},{10,18},{10,15},{7,15}});
        p.setBrush(QColor("#673ab7"));
        p.drawRect(11,5,2,6);
        p.drawRect(16,5,2,6);
    } else {
        p.setBrush(QColor("#ff3030"));
        p.drawRoundedRect(0,4,24,16,4,4);
        p.setBrush(Qt::white);
        p.drawPolygon(QPolygon{{10,8},{17,12},{10,16}});
    }
    return image;
}
QPixmap glyph(const QString &name, const QColor &ink)
{
    QPixmap image(48, 48);
    image.fill(Qt::transparent);
    QPainter p(&image);
    p.setRenderHint(QPainter::Antialiasing);
    p.scale(2, 2);
    p.setPen(QPen(ink, 2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    if (name == "ban") {
        p.drawEllipse(3,3,18,18);
        p.drawLine(6,6,18,18);
    } else if (name == "timeout") {
        p.drawEllipse(3,3,18,18);
        p.drawPolyline(QPolygon{{12,6},{12,12},{16,15}});
    } else if (name == "warn") {
        p.drawPolygon(QPolygon{{12,3},{22,20},{2,20}});
        p.drawLine(12,9,12,13);
        p.drawPoint(12,17);
    } else if (name == "delete") {
        p.drawLine(3,6,21,6);
        p.drawRect(9,3,6,3);
        p.drawPolyline(QPolygon{{5,6},{6,21},{18,21},{19,6}});
        p.drawLine(10,10,10,17);
        p.drawLine(14,10,14,17);
    } else if (name == "settings") {
        p.drawEllipse(5,5,14,14);
        p.drawEllipse(9,9,6,6);
        p.translate(12,12);
        for (int i = 0; i < 8; ++i) { p.drawLine(0,7,0,10); p.rotate(45); }
    } else {
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(name == "Owner" ? "#ffbf24" : name == "Member" ? "#26a269" :
                          name == "Verified" ? "#777f8c" : "#488af4"));
        p.drawRoundedRect(1,1,22,22,5,5);
        p.setBrush(name == "Owner" ? Qt::black : Qt::white);
        if (name == "Owner") p.drawPolygon(QPolygon{{4,7},{9,11},{12,5},{15,11},{20,7},{18,18},{6,18}});
        else if (name == "Member") p.drawPolygon(QPolygon{{12,3},{15,9},{21,10},{16,14},{18,21},{12,17},{6,21},{8,14},{3,10},{9,9}});
        else {
            p.setPen(QPen(Qt::white, 2.5, Qt::SolidLine, Qt::RoundCap));
            if (name == "Moderator") {
                p.drawLine(6,18,18,6);
                p.drawLine(5,12,12,19);
            } else p.drawPolyline(QPolygon{{5,12},{10,17},{19,7}});
        }
    }
    return image;
}

QString inlineIcon(const QString &key, const QString &title, int size)
{
    return QString("<img style='vertical-align:middle' width='%1' height='%1' src='icon:%2' title='%3' alt='%3'>")
        .arg(size).arg(key.toHtmlEscaped(), title.toHtmlEscaped());
}

int indexFor(const QString &platform) { return platform == "Twitch" ? 1 : 2; }
}

void PlatformTabBar::initStyleOption(QStyleOptionTab *option, int index) const
{
    QTabBar::initStyleOption(option, index);
    // Keep Qt's icon size hints, but skip its leading icon when painting icon-only tabs.
    if (paintingTabs_ && option->text.isEmpty()) option->icon = {};
}

void PlatformTabBar::paintEvent(QPaintEvent *event)
{
    QScopedValueRollback<bool> painting(paintingTabs_, true);
    QTabBar::paintEvent(event);
    QPainter painter(this);
    for (int i = 0; i < count(); ++i) {
        if (!tabText(i).isEmpty() || tabIcon(i).isNull() || !isTabVisible(i)) continue;
        const QRect target = QStyle::alignedRect(layoutDirection(), Qt::AlignCenter, iconSize(), tabRect(i));
        tabIcon(i).paint(&painter, target, Qt::AlignCenter, isTabEnabled(i) ? QIcon::Normal : QIcon::Disabled,
                         i == currentIndex() ? QIcon::On : QIcon::Off);
    }
}

QIcon ChatDock::platformIcon(bool twitch) { return QIcon(icon(twitch)); }

QPushButton *ChatDock::settingsButton(QWidget *parent, const QString &title)
{
    auto *button = new QPushButton(QIcon(glyph("settings", parent->palette().color(QPalette::Text))), {}, parent);
    button->setToolTip(title);
    button->setAccessibleName(title);
    button->setFixedWidth(32);
    return button;
}

void ChatDock::prepare(QTextBrowser *feed)
{
    feed->setOpenLinks(false);
    for (const auto name : {"ban", "timeout", "warn", "delete", "Owner", "Moderator", "Verified", "Member"})
        feed->document()->addResource(QTextDocument::ImageResource, QUrl("icon:" + QString(name)),
            glyph(name, feed->palette().color(QPalette::Text)));
    feed->document()->setMaximumBlockCount(500);
    if (feed->placeholderText().isEmpty()) feed->setPlaceholderText("Waiting for live activity…");
    feed->document()->addResource(QTextDocument::ImageResource, QUrl("icon:twitch"), icon(true));
    feed->document()->addResource(QTextDocument::ImageResource, QUrl("icon:youtube"), icon(false));
}

QString ChatDock::prefix(const QString &platform, const QString &at, bool timestamp)
{
    const auto time = QDateTime::fromString(at, Qt::ISODate).toLocalTime().toString("HH:mm");
    return (timestamp ? time + "  " : QString()) +
        inlineIcon(platform.toLower(), platform, 17) + " ";
}

ChatDock::ChatDock(QWidget *parent) : QTabWidget(parent)
{
    setTabBar(new PlatformTabBar(this));
    for (int i = 0; i < 3; ++i) {
        auto *stack = new QStackedWidget(this);
        auto *feed = feeds_[i] = new QTextBrowser(stack);
        prepare(feed);
        stack->addWidget(feed);
        connect(feed, &QTextBrowser::anchorClicked, this, &ChatDock::action);
        if (!i) addTab(stack, "All");
        else {
            addTab(stack, platformIcon(i == 1), {});
            setTabToolTip(i, i == 1 ? "Twitch" : "YouTube");
        }
    }
    auto *tools = new QWidget(this);
    auto *row = new QHBoxLayout(tools);
    row->setContentsMargins(0,0,0,0);
    mod_ = new QCheckBox("Mod", tools);
    mod_->setToolTip("Show delete and 60-second timeout controls");
    row->addWidget(mod_);
    auto *button = settingsButton(tools, "Chat settings");
    row->addWidget(button);
    setCornerWidget(tools);
    connect(button, &QPushButton::clicked, this, &ChatDock::settings);
    connect(mod_, &QCheckBox::toggled, this, &ChatDock::redraw);
    configure({});
}

QWidget *ChatDock::composer(QWidget *parent)
{
    auto *box = new QWidget(parent);
    auto *layout = new QVBoxLayout(box);
    layout->setContentsMargins(0,0,0,0);
    error_ = new QLabel(box);
    error_->setTextFormat(Qt::PlainText);
    error_->setWordWrap(true);
    error_->hide();
    layout->addWidget(error_);
    raid_ = new QPushButton("Open Twitch raid controls", box);
    raid_->setToolTip("Select Raid Now in your Twitch chat to send viewers before the countdown ends.");
    raid_->hide();
    layout->addWidget(raid_);
    raidTimeout_ = new QTimer(raid_);
    raidTimeout_->setSingleShot(true);
    connect(raidTimeout_, &QTimer::timeout, this, [this] { showRaidControls({}); });
    connect(raid_, &QPushButton::clicked, this, [this] {
        if (!raidUrl_.isEmpty()) emit openRaidControls(raidUrl_);
    });
    auto *row = new QHBoxLayout;
    layout->addLayout(row);
    target_ = new QComboBox(box);
    target_->addItem(icon(true), "Twitch");
    target_->addItem(icon(false), "YouTube");
    target_->setToolTip("Send to one chat");
    input_ = new QLineEdit(box);
    input_->setPlaceholderText("Send a message…");
    send_ = new QPushButton("Send", box);
    row->addWidget(target_);
    row->addWidget(input_, 1);
    row->addWidget(send_);
    connect(this, &QTabWidget::currentChanged, this, [this](int index) {
        if (index > 0) target_->setCurrentIndex(index - 1);
        target_->setEnabled(index == 0 && send_->isEnabled());
    });
    connect(input_, &QLineEdit::returnPressed, send_, &QPushButton::click);
    connect(send_, &QPushButton::clicked, this, [this] {
        const auto text = input_->text().trimmed();
        if (text.isEmpty()) return;
        const int limit = target_->currentIndex() == 0 ? 500 : 200;
        if (text.toUcs4().size() > limit) {
            sent("Shorten the message to " + QString::number(limit) + " characters.");
            return;
        }
        error_->hide();
        input_->setReadOnly(true);
        send_->setEnabled(false);
        target_->setEnabled(false);
        emit sendChat(target_->currentText(), text);
    });
    return box;
}

void ChatDock::showRaidControls(const QString &broadcaster)
{
    if (!raid_) return;
    raidTimeout_->stop();
    raidUrl_.clear();
    const bool valid = QRegularExpression("^[a-zA-Z0-9_]{1,25}$").match(broadcaster).hasMatch();
    if (valid) {
        raidUrl_ = QUrl("https://www.twitch.tv/popout/" + broadcaster + "/chat?darkpopout");
        raidTimeout_->start(90000);
    }
    raid_->setVisible(valid);
}

void ChatDock::sent(const QString &error, const QString &notice)
{
    if (!input_) return;
    if (error.isEmpty()) input_->clear();
    error_->setText(error.isEmpty() ? notice : error);
    error_->setVisible(!error_->text().isEmpty());
    send_->setEnabled(true);
    target_->setEnabled(currentIndex() == 0);
    input_->setReadOnly(false);
}

void ChatDock::badgeReady(const QString &key, const QString &title, const QImage &image)
{
    badges_.insert(key, {title, image});
    if (repaintPending_) return;
    repaintPending_ = true;
    QTimer::singleShot(100, this, [this] {
        repaintPending_ = false;
        // A newly downloaded badge must not scroll a moderator away from an older message.
        QList<int> positions;
        for (auto *feed : feeds_) {
            auto *bar = feed->verticalScrollBar();
            positions << (bar->value() == bar->maximum() ? -1 : bar->value());
        }
        redraw();
        for (int i = 0; i < 3; ++i)
            if (positions[i] >= 0) feeds_[i]->verticalScrollBar()->setValue(positions[i]);
    });
}

void ChatDock::setPanel(const QString &platform, QWidget *panel)
{
    auto *stack = static_cast<QStackedWidget *>(widget(indexFor(platform)));
    if (auto *old = stack->widget(1)) delete old;
    if (panel) {
        stack->addWidget(panel);
        stack->setCurrentWidget(panel);
        feeds_[0]->setPlaceholderText("Browser chats are available in their platform tabs.");
    } else if (static_cast<QStackedWidget *>(widget(1))->count() == 1 &&
               static_cast<QStackedWidget *>(widget(2))->count() == 1)
        feeds_[0]->setPlaceholderText("Waiting for live activity…");
}

void ChatDock::configure(const QJsonObject &options)
{
    options_ = options;
    bots_ = options["bots"].toString("Nightbot, StreamElements, Streamlabs, Moobot, Fossabot, CreatoraBot").split(',');
    for (auto &bot : bots_) bot = bot.trimmed();
    auto f = font();
    if (!options["font"].toString().isEmpty()) f.setFamily(options["font"].toString());
    if (options["size"].toInt() > 0) f.setPointSize(options["size"].toInt());
    for (auto *feed : feeds_) feed->setFont(f);
    redraw();
}

void ChatDock::settings()
{
    auto *dialog = new QDialog(this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle("Chat settings");
    auto *form = new QFormLayout(dialog);
    auto *family = new QFontComboBox(dialog);
    family->setCurrentFont(feeds_[0]->font());
    form->addRow("Font", family);
    auto *size = new QSpinBox(dialog);
    size->setRange(6, 48);
    size->setValue(QFontInfo(feeds_[0]->font()).pointSize());
    form->addRow("Size (pt)", size);
    auto toggle = [&](const QString &key, const QString &label) {
        auto *box = new QCheckBox(label, dialog);
        box->setChecked(options_[key].toBool(true));
        form->addRow(box);
        return box;
    };
    auto *time = toggle("timestamps", "Show timestamps");
    auto *commands = toggle("commands", "Show commands (! or /)");
    auto *bots = toggle("showBots", "Show bots");
    auto *names = new QLineEdit(bots_.join(", "), dialog);
    form->addRow("Bot names (comma-separated)", names);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, dialog);
    form->addRow(buttons);
    connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    connect(buttons, &QDialogButtonBox::accepted, dialog, [=] {
        emit saveOptions({{"font", family->currentFont().family()}, {"size", size->value()},
            {"timestamps", time->isChecked()}, {"commands", commands->isChecked()},
            {"showBots", bots->isChecked()}, {"bots", names->text()}});
        dialog->accept();
    });
    dialog->open();
}

void ChatDock::append(const QString &platform, const QString &time, const QString &author, const QString &text,
                      const QString &id, const QString &authorId, const QString &room, const QStringList &badges)
{
    if (!id.isEmpty()) {
        for (const auto &m : history_)
            if (m.platform == platform && m.room == room && m.id == id) return;
    }
    history_.append({platform, time, author, text.left(1200).simplified(), id, authorId, room, ++serial_, badges});
    if (history_.size() > 500) {
        const auto oldest = history_.takeFirst();
        if (visible(oldest)) {
            for (auto *feed : {feeds_[0], feeds_[indexFor(oldest.platform)]}) {
                QTextCursor cursor(feed->document());
                cursor.select(QTextCursor::BlockUnderCursor);
                cursor.removeSelectedText();
                cursor.deleteChar();
            }
        }
    }
    render(history_.last());
}

bool ChatDock::visible(const Message &m) const
{
    if (!options_["showBots"].toBool(true) && bots_.contains(m.author, Qt::CaseInsensitive)) return false;
    return options_["commands"].toBool(true) || (!m.text.startsWith('!') && !m.text.startsWith('/'));
}

void ChatDock::render(const Message &m)
{
    if (!visible(m)) return;
    auto html = prefix(m.platform, m.time, options_["timestamps"].toBool(true));
    if (mod_->isChecked() && !m.id.isEmpty()) {
        const auto key = QString::number(m.serial);
        auto control = [&](const QString &action, const QString &label) {
            html += "<a href='" + action + ":" + key + "' title='" + label + "'>" +
                    inlineIcon(action, label, 17) + "</a>";
        };
        if (!m.authorId.isEmpty()) {
            control("ban", "Ban permanently");
            control("timeout", "Time out for 60 seconds");
            if (m.platform == "Twitch") control("warn", "Warn user");
        }
        control("delete", "Delete message");
        html += " ";
    }
    for (const auto &badge : m.badges) {
        if (m.platform == "YouTube") html += inlineIcon(badge, badge, 17);
        else if (badges_.contains(badge)) html += inlineIcon(badge, badges_.value(badge).first, 17);
    }
    if (!m.badges.isEmpty()) html += " ";
    html += "<b>" + m.author.toHtmlEscaped() + ":</b> " + m.text.toHtmlEscaped();
    for (auto *feed : {feeds_[0], feeds_[indexFor(m.platform)]}) {
        auto *bar = feed->verticalScrollBar();
        const bool follow = bar->value() == bar->maximum();
        feed->append(html);
        if (follow) bar->setValue(bar->maximum());
    }
}

void ChatDock::action(const QUrl &link)
{
    if (!mod_->isChecked()) return;
    const auto action = link.scheme();
    if (action != "timeout" && action != "ban" && action != "warn" && action != "delete") return;
    for (const auto &m : history_) {
        if (m.serial != link.path().toULongLong()) continue;
        if (action == "warn") {
            if (m.platform != "Twitch") return;
            auto *dialog = new QInputDialog(this);
            dialog->setWindowTitle("Warn " + m.author);
            dialog->setLabelText("Warning reason shown to the user");
            dialog->setOkButtonText("Send warning");
            dialog->setAttribute(Qt::WA_DeleteOnClose);
            connect(dialog, &QInputDialog::textValueSelected, this, [this, m, action](const QString &reason) {
                if (mod_->isChecked() && !reason.trimmed().isEmpty())
                    emit moderate(m.platform, m.room, m.id, m.authorId, action, reason.trimmed());
            });
            dialog->open();
            return;
        }
        auto *confirm = new QMessageBox(QMessageBox::Question, m.platform,
            action == "ban" ? "Permanently ban " + m.author + "?" :
            action == "timeout" ? "Time out " + m.author + " for 60 seconds?" : "Delete this message from " + m.author + "?",
            QMessageBox::Yes | QMessageBox::Cancel, this);
        confirm->setTextFormat(Qt::PlainText);
        confirm->setInformativeText(m.text.left(160));
        confirm->setDefaultButton(QMessageBox::Cancel);
        confirm->setAttribute(Qt::WA_DeleteOnClose);
        connect(confirm, &QMessageBox::finished, this, [this, m, action](int result) {
            if (result == QMessageBox::Yes && mod_->isChecked())
                emit moderate(m.platform, m.room, m.id, m.authorId, action, {});
        });
        confirm->open();
        return;
    }
}

void ChatDock::removeMessage(const QString &platform, const QString &room, const QString &id)
{
    history_.removeIf([&](const Message &m) { return m.platform == platform && m.room == room && m.id == id; });
    redraw();
}

void ChatDock::redraw()
{
    for (auto *feed : feeds_) {
        feed->clear();
        prepare(feed);
        for (auto it = badges_.cbegin(); it != badges_.cend(); ++it)
            feed->document()->addResource(QTextDocument::ImageResource, QUrl("icon:" + it.key()), it.value().second);
    }
    for (const auto &m : history_) render(m);
}

void ChatDock::clearHistory()
{
    for (auto *dialog : findChildren<QDialog *>()) dialog->reject();
    history_.clear();
    badges_.clear();
    showRaidControls({});
    sent({});
    if (target_) target_->setCurrentIndex(qMax(0, currentIndex() - 1));
    mod_->setChecked(false);
    redraw();
}
