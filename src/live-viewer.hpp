#pragma once
#include "broadcast-order.hpp"
#include <QObject>
#include <QImage>
#include <QByteArray>
#include <QString>
#include <QStringList>

// Local viewer connections have no dependency on pairing or CompanionIo.
class LiveViewer : public QObject {
    Q_OBJECT
public:
    LiveViewer(bool chat, bool events, QObject *parent);
    static QString youtubeVideoId(const QString &input);
    void configure(const QString &twitch, const QString &youtube, const QString &apiKey, const QString &videoId,
                   const QByteArray &multistreamKeyDigest = {});
    void moderate(const QString &platform, const QString &room, const QString &message, const QString &author, const QString &action, const QString &reason);
    void sendChat(const QString &platform, const QString &text);
signals:
    void chatMessage(const QString &platform, const QString &time, const QString &author, const QString &text,
                     const QString &id, const QString &authorId, const QString &room, const QStringList &badges);
    void badgeReady(const QString &key, const QString &title, const QImage &image);
    void sent(const QString &error, const QString &notice = {});
    void removed(const QString &platform, const QString &room, const QString &id);
    void moderationError(const QString &reason);
    void chatSource(const QString &platform, const QString &panelUrl, bool native);
    void raidControls(const QString &broadcaster);
    void twitchPermissions(const QStringList &missing);
    void unauthorized(bool twitch);
    void status(const QString &text);
    void item(const QString &platform, const QString &type, const QString &time, const QString &text, const QString &id);
private:
    bool chat_, events_;
    QByteArray multistreamKeyDigest_;
    YouTubeBroadcastEvents broadcasts_;
    QString twitch_, youtube_, apiKey_, videoId_, twitchStatus_, youtubeStatus_;
    QObject *twitchSession_ = nullptr, *youtubeSession_ = nullptr;
    void report();
};
