#include "broadcast-order.hpp"
#include "chat-dock.hpp"
#include "twitch-raid.hpp"
#include <QLabel>
#include "event-dock.hpp"
#include <QDialogButtonBox>
#include <QPushButton>
#include <QCheckBox>
#include <QComboBox>
#include <QLineEdit>
#include <QVBoxLayout>
#include <QMessageBox>
#include <QStackedWidget>
#include <QSpinBox>
#include <QTabBar>
#include <QtTest>

class ChatTests : public QObject {
    Q_OBJECT
private slots:
    void centeredPlatformTabs()
    {
        ChatDock chat(nullptr);
        EventDock events(nullptr, [](const QJsonObject &) { return true; });
        for (auto *dock : {static_cast<QTabWidget *>(&chat), static_cast<QTabWidget *>(&events)}) {
            dock->setStyleSheet("QTabBar::tab { background: #282828; border: 1px solid #282828;"
                                "min-width: 50px; padding: 2px 16px; margin-right: 2px; }"
                                "QTabBar::tab:selected { background: #284078; }");
            dock->resize(440, 220);
            dock->show();
            auto *bar = dock->tabBar();
            for (int selected : {1, 2}) {
                dock->setCurrentIndex(selected);
                QImage image(bar->size(), QImage::Format_RGB32);
                bar->render(&image);
                for (int i : {1, 2}) {
                    const QRect tab = bar->tabRect(i);
                    QRect pixels;
                    for (int y = tab.top(); y <= tab.bottom(); ++y)
                        for (int x = tab.left(); x <= tab.right(); ++x) {
                            const QColor c = image.pixelColor(x, y);
                            if (c.red() > 130 && c.green() < 150)
                                pixels |= QRect(x, y, 1, 1);
                        }
                    QVERIFY(!pixels.isEmpty());
                    QVERIFY(qAbs(pixels.center().x() - tab.center().x()) <= 1);
                    QVERIFY(qAbs(pixels.center().y() - tab.center().y()) <= 1);
                }
            }
        }
    }

    void twitchRaid()
    {
        QVERIFY(TwitchRaid::matches("/raid"));
        QVERIFY(TwitchRaid::matches("/RAID @Target_1"));
        QVERIFY(!TwitchRaid::matches("hello /raid user"));
        QVERIFY(!TwitchRaid::matches("/raider"));
        QString error, notice;
        QList<QUrl> urls;
        QList<bool> posts;
        int status = 200;
        QString id = "456";
        const auto run = [&](const QString &text, bool allowed = true) {
            urls.clear();
            posts.clear();
            error.clear();
            notice.clear();
            TwitchRaid::start(text, "123", allowed ? QJsonArray{"channel:manage:raids"} : QJsonArray{},
                [&](const QUrl &url, bool post, TwitchRaid::Reply reply) {
                    urls << url;
                    posts << post;
                    if (post) reply(status, {});
                    else reply(200, {{"data", QJsonArray{QJsonObject{{"id", id}}}}});
                }, [&](const QString &failure, const QString &success) { error = failure; notice = success; });
        };
        run("/raid @Target_1");
        QCOMPARE(urls.size(), 2);
        QCOMPARE(urls.first().toString(), "https://api.twitch.tv/helix/users?login=target_1");
        QCOMPARE(urls.last().toString(), "https://api.twitch.tv/helix/raids?from_broadcaster_id=123&to_broadcaster_id=456");
        QCOMPARE(posts, QList<bool>({false, true}));
        QVERIFY(error.isEmpty());
        QVERIFY(notice.contains("target_1"));
        for (const auto *invalid : {"/raid", "/raid foo bar", "/raid ?login=foo"}) {
            run(invalid);
            QVERIFY(urls.isEmpty() && !error.isEmpty());
        }
        run("/raid target", false);
        QVERIFY(urls.isEmpty() && error.contains("Chat access"));
        status = 409;
        run("/raid target");
        QVERIFY(error.contains("already") && notice.isEmpty());
        id = "123";
        run("/raid self");
        QVERIFY(urls.size() == 1 && error.contains("own channel"));
        id.clear();
        run("/raid missing");
        QVERIFY(urls.size() == 1 && error.contains("not found"));
    }

    void raidControls()
    {
        QWidget panel;
        ChatDock dock(&panel);
        auto *composer = dock.composer(&panel);
        QSignalSpy opened(&dock, &ChatDock::openRaidControls);
        QPushButton *button = nullptr;
        for (auto *candidate : composer->findChildren<QPushButton *>())
            if (candidate->text() == "Open Twitch raid controls") button = candidate;
        QVERIFY(button && button->isHidden());
        dock.showRaidControls("broadcaster_1");
        dock.sent({}, "Raid requested");
        dock.sent({});
        QVERIFY(!button->isHidden());
        button->click();
        QCOMPARE(opened.count(), 1);
        QCOMPARE(opened.first().first().toUrl(), QUrl("https://www.twitch.tv/popout/broadcaster_1/chat?darkpopout"));
        dock.showRaidControls("../invalid");
        QVERIFY(button->isHidden());
        dock.showRaidControls("broadcaster_2");
        dock.clearHistory();
        QVERIFY(button->isHidden());
        button->click();
        QCOMPARE(opened.count(), 1);
    }

    void overlap()
    {
        auto broadcast = [](QString id, QString start, QString end = {}) {
            return QJsonObject{{"id", id}, {"contentDetails", QJsonObject{{"boundStreamId", "shared"}}},
                {"snippet", QJsonObject{{"actualStartTime", start}, {"actualEndTime", end}}}};
        };
        auto old = broadcast("old", "2026-03-01T10:00:00Z");
        auto fresh = broadcast("new", "2026-03-01T12:01:00+02:00");
        auto ended = broadcast("ended", "2026-03-01T10:02:00Z", "2026-03-01T10:03:00Z");
        QCOMPARE(newestBroadcasts({old, fresh, ended}), QJsonArray({fresh, old}));
        QCOMPARE(newestBroadcasts({fresh, old}), QJsonArray({fresh, old}));
    }
    void broadcastNotifications()
    {
        EventDock dock(nullptr, [](const QJsonObject &) { return true; });
        auto *feed = qobject_cast<QTextBrowser *>(dock.widget(2));
        QVERIFY(feed);
        YouTubeBroadcastEvents state;
        const QString start = "2026-03-01T10:00:00Z";
        auto observe = [&](const QString &id, const QString &name) {
            state.observe(id, name, start, [&](const QString &type, const QString &time,
                                               const QString &text, const QString &key) {
                if (type == "stream.online") QCOMPARE(time, start);
                dock.append("YouTube", type, time, text, key);
            });
        };
        observe("one", "Raid");
        observe("one", "Raid");
        observe({}, {});
        observe("one", "Raid");
        QCOMPARE(feed->document()->blockCount(), 1);
        state = {}; // Rediscovery after a full reconnect must also deduplicate.
        observe("one", "Raid");
        QCOMPARE(feed->document()->blockCount(), 1);
        observe("one", "Raid updated");
        QVERIFY(feed->toPlainText().contains("Stream updated · Raid updated"));
        observe({}, {});
        QCOMPARE(feed->document()->blockCount(), 2);
        observe({}, {});
        observe({}, {});
        QCOMPARE(feed->toPlainText().count("Broadcast ended"), 1);
        observe("two", "Raid updated");
        QCOMPARE(feed->toPlainText().count("Broadcast live"), 2);
        dock.configure({});
        state = {};
        observe("two", "Raid updated");
        QCOMPARE(feed->toPlainText().count("Broadcast live"), 1);
    }
    void eventTabs()
    {
        QJsonObject saved;
        EventDock dock(nullptr, [&](const QJsonObject &options) { saved = options; return true; });
        dock.resize(420, 230);
        dock.show();
        QCOMPARE(dock.count(), 3);
        auto feed = [&](int i) {
            return i < 3 ? qobject_cast<QTextBrowser *>(dock.widget(i)) : dock.widget(i)->findChild<QTextBrowser *>();
        };
        dock.append("Twitch", "channel.subscribe", {}, "Alice", "1");
        dock.append("Twitch", "channel.subscription.message", {}, "Resub", "2");
        dock.append("Twitch", "gift.received", {}, "Gift", "3");
        dock.append("YouTube", "newSponsorEvent", {}, "Bob", "1");
        dock.append("YouTube", "membership.upgrade", {}, "Upgrade", "2");
        QVERIFY(!feed(1)->toPlainText().contains("Bob"));
        QVERIFY(!feed(2)->toPlainText().contains("Alice"));
        QPushButton *add = nullptr, *gear = nullptr;
        for (auto *button : dock.cornerWidget()->findChildren<QPushButton *>()) {
            if (button->text() == "+") add = button;
            if (button->toolTip() == "Event settings") gear = button;
        }
        QVERIFY(add && gear && gear->isVisible() && !gear->icon().isNull());
        auto create = [&](QString name, int service) {
            add->click();
            auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
            QVERIFY(dialog);
            dialog->findChild<QLineEdit *>()->setText(name);
            dialog->findChild<QComboBox *>()->setCurrentIndex(service);
            for (auto *box : dialog->findChildren<QCheckBox *>())
                if (box->text() == "New subs / members") box->setChecked(true);
            dialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok)->click();
        };
        create("New subs", 0);
        gear->click();
        auto *settings = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        QVERIFY(settings);
        QCOMPARE(settings->windowTitle(), "Event settings");
        settings->findChild<QSpinBox *>()->setValue(16);
        settings->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok)->click();
        QCOMPARE(saved["tabs"].toArray().size(), 1);
        QCOMPARE(feed(3)->font().pointSize(), 16);
        create("Twitch subs", 1);
        QCOMPARE(saved["size"].toInt(), 16);
        QCOMPARE(feed(4)->font().pointSize(), 16);
        QCOMPARE(dock.count(), 5);
        QCOMPARE(feed(3)->document()->blockCount(), 2);
        QVERIFY(feed(3)->toPlainText().contains("Alice"));
        QVERIFY(feed(3)->toPlainText().contains("Bob"));
        QCOMPARE(feed(4)->document()->blockCount(), 1);
        QVERIFY(feed(4)->toPlainText().contains("Alice"));
        dock.setCurrentIndex(3);
        for (auto *button : dock.widget(3)->findChildren<QPushButton *>())
            if (button->text() == "Clear list") button->click();
        dock.append("Twitch", "channel.subscribe", {}, "Alice", "1");
        QVERIFY(feed(3)->toPlainText().isEmpty());
        QVERIFY(feed(4)->toPlainText().contains("Alice"));
        QCOMPARE(feed(0)->document()->blockCount(), 5);
        dock.append("Twitch", "channel.subscribe", {}, "<Carol>", "4");
        QVERIFY(feed(3)->toPlainText().contains("<Carol>"));
        QCOMPARE(feed(3)->document()->blockCount(), 1);
        dock.configure({});
        QCOMPARE(dock.count(), 3);
        QVERIFY(feed(0)->toPlainText().isEmpty());
        dock.configure(saved);
        QCOMPARE(feed(0)->font().pointSize(), 16);
        QCOMPARE(dock.count(), 5);
        QCOMPARE(dock.tabText(3), "New subs");
        dock.append("YouTube", "newSponsorEvent", {}, "Bob", "1");
        QVERIFY(feed(3)->toPlainText().contains("Bob"));
        QVERIFY(feed(4)->toPlainText().isEmpty());
    }
    void composer()
    {
        QWidget panel;
        auto *layout = new QVBoxLayout(&panel);
        ChatDock dock(&panel);
        layout->addWidget(&dock);
        auto *composer = dock.composer(&panel);
        layout->addWidget(composer);
        auto *field = composer->findChild<QLineEdit *>();
        auto *target = composer->findChild<QComboBox *>();
        QSignalSpy sent(&dock, &ChatDock::sendChat);
        dock.setCurrentIndex(2);
        QVERIFY(!target->isEnabled());
        field->setText("hello");
        emit field->returnPressed();
        QCOMPARE(sent.count(), 1);
        QCOMPARE(sent.first().at(0).toString(), "YouTube");
        dock.sent("Failed");
        QCOMPARE(field->text(), "hello");
        dock.setCurrentIndex(0);
        QVERIFY(target->isEnabled());
        target->setCurrentIndex(0);
        emit field->returnPressed();
        QVERIFY(!sent.isEmpty());
        QCOMPARE(sent.last().at(0).toString(), "Twitch");
        dock.sent({});
        QVERIFY(field->text().isEmpty());
        field->setText("/raid @Target_1");
        emit field->returnPressed();
        QCOMPARE(sent.last().at(1).toString(), "/raid @Target_1");
        dock.sent("Raid failed");
        QCOMPARE(field->text(), "/raid @Target_1");
        dock.sent({}, "Raid requested");
        QVERIFY(field->text().isEmpty());
        QVERIFY(composer->findChild<QLabel *>()->text() == "Raid requested");
        dock.sent({});
        panel.resize(420, 220);
        panel.show();
        dock.findChild<QCheckBox *>()->setChecked(true);
        dock.append("YouTube", "2026-03-01T10:00:00Z", "@User", "test", "1", "u", "r", {"Owner", "Verified"});
        dock.append("Twitch", "2026-03-01T10:00:01Z", "Streamer", "hello", "2", "u", "t", {"t/artist/1"});
        QImage badge(36, 36, QImage::Format_RGB32);
        badge.fill(Qt::magenta);
        dock.badgeReady("t/artist/1", "Artist", badge);
        auto *feed = dock.widget(0)->findChild<QTextBrowser *>();
        QTRY_VERIFY(feed->toHtml().contains("icon:t/artist/1"));
        QVERIFY(feed->toHtml().contains("icon:Owner"));
        auto cursor = feed->document()->find(QString(QChar::ObjectReplacementCharacter));
        QVERIFY(!cursor.isNull());
        if (qEnvironmentVariableIsSet("CHAT_PREVIEW")) panel.grab().save(qEnvironmentVariable("CHAT_PREVIEW"));
        QCOMPARE(cursor.charFormat().verticalAlignment(), QTextCharFormat::AlignMiddle);
        QSet<QString> links;
        for (int y = 0; y < feed->viewport()->height(); y += 3)
            for (int x = 0; x < feed->viewport()->width(); x += 3)
                links.insert(feed->anchorAt({x,y}));
        QVERIFY(links.contains("ban:1"));
        QVERIFY(links.contains("timeout:1"));
        QVERIFY(links.contains("delete:1"));
        QVERIFY(links.contains("ban:2"));
        QVERIFY(links.contains("timeout:2"));
        QVERIFY(links.contains("delete:2"));
        QVERIFY(!links.contains("warn:1"));
        QVERIFY(links.contains("warn:2"));
    }
    void chats()
    {
        ChatDock dock(nullptr);
        auto feed = [&](int i) { return dock.widget(i)->findChild<QTextBrowser *>(); };
        QCOMPARE(dock.count(), 3);
        dock.append("Twitch", {}, "User", "<b>hello</b>", "1", "u", "r");
        dock.append("YouTube", {}, "Nightbot", "automated", "1", "u", "y");
        dock.append("YouTube", {}, "User", "!command", "2", "u", "y");
        QVERIFY(feed(0)->toPlainText().contains("<b>hello</b>"));
        QVERIFY(!feed(1)->toPlainText().contains("automated"));
        QVERIFY(!feed(2)->toPlainText().contains("hello"));
        QVERIFY(feed(2)->toPlainText().contains("automated"));
        dock.configure({{"commands", false}, {"showBots", false}, {"size", 16}});
        QCOMPARE(feed(0)->font().pointSize(), 16);
        QVERIFY(feed(2)->toPlainText().isEmpty());
        QVERIFY(!feed(0)->toHtml().contains("delete:1"));
        dock.findChild<QCheckBox *>()->setChecked(true);
        QVERIFY(feed(0)->toHtml().contains("delete:1"));
        QSignalSpy action(&dock, &ChatDock::moderate);
        emit feed(1)->anchorClicked(QUrl("delete:1"));
        auto *confirm = dock.findChild<QMessageBox *>();
        QVERIFY(confirm);
        QCOMPARE(action.count(), 0);
        confirm->done(QMessageBox::Yes);
        QCOMPARE(action.count(), 1);
        QCOMPARE(action.first().at(2).toString(), "1");
        QCOMPARE(action.first().at(4).toString(), "delete");
        emit feed(0)->anchorClicked(QUrl("timeout:1"));
        for (auto *box : dock.findChildren<QMessageBox *>())
            if (box->isVisible()) box->done(QMessageBox::Yes);
        QCOMPARE(action.count(), 2);
        QCOMPARE(action.last().at(4).toString(), "timeout");
        dock.removeMessage("Twitch", "r", "1");
        QVERIFY(feed(0)->toPlainText().isEmpty());
        dock.configure({});
        QVERIFY(feed(0)->toPlainText().contains("automated"));
        dock.clearHistory();
        QVERIFY(feed(2)->toPlainText().isEmpty());
        for (int i = 0; i <= 500; ++i)
            dock.append(i == 0 ? "YouTube" : "Twitch", {}, "User", QString::number(i), {}, {}, {});
        QVERIFY(feed(2)->toPlainText().isEmpty());
        QCOMPARE(feed(0)->document()->blockCount(), 500);
    }
};
QTEST_MAIN(ChatTests)
#include "chat-tests.moc"
