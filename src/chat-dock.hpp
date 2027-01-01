#pragma once
#include <QJsonObject>
#include <QTabBar>
#include <QTabWidget>
#include <QTextBrowser>

class QCheckBox;
class QLineEdit;
class QComboBox;
class QPushButton;
class QLabel;
class QTimer;

class PlatformTabBar final : public QTabBar {
public:
    using QTabBar::QTabBar;
protected:
    void initStyleOption(QStyleOptionTab *option, int index) const override;
    void paintEvent(QPaintEvent *event) override;
private:
    bool paintingTabs_ = false;
};

class ChatDock final : public QTabWidget {
    Q_OBJECT
public:
    explicit ChatDock(QWidget *parent);
    void configure(const QJsonObject &options);
    void clearHistory();
    void append(const QString &platform, const QString &time, const QString &author, const QString &text,
                const QString &id, const QString &authorId, const QString &room, const QStringList &badges = {});
    void badgeReady(const QString &key, const QString &title, const QImage &image);
    QWidget *composer(QWidget *parent);
    void sent(const QString &error, const QString &notice = {});
    void removeMessage(const QString &platform, const QString &room, const QString &id);
    void showRaidControls(const QString &broadcaster);
    void setPanel(const QString &platform, QWidget *panel);
    static QIcon platformIcon(bool twitch);
    static QPushButton *settingsButton(QWidget *parent, const QString &title);
    static void prepare(QTextBrowser *feed);
    static QString prefix(const QString &platform, const QString &at, bool timestamp = true);
signals:
    void saveOptions(const QJsonObject &options);
    void moderate(const QString &platform, const QString &room, const QString &message, const QString &author, const QString &action, const QString &reason);
    void openRaidControls(const QUrl &url);
    void sendChat(const QString &platform, const QString &text);
private:
    struct Message {
        QString platform, time, author, text, id, authorId, room;
        quint64 serial;
        QStringList badges;
    };
    QList<Message> history_;
    quint64 serial_ = 0;
    QJsonObject options_;
    QStringList bots_;
    QTextBrowser *feeds_[3];
    QCheckBox *mod_;
    QMap<QString, QPair<QString, QImage>> badges_;
    QLineEdit *input_ = nullptr;
    QComboBox *target_ = nullptr;
    QPushButton *send_ = nullptr;
    QPushButton *raid_ = nullptr;
    QTimer *raidTimeout_ = nullptr;
    QUrl raidUrl_;
    QLabel *error_ = nullptr;
    bool repaintPending_ = false;
    bool visible(const Message &message) const;
    void render(const Message &message);
    void redraw();
    void settings();
    void action(const QUrl &link);
};
