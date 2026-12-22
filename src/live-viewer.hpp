#pragma once
#include <QObject>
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
signals:
    void chatSource(const QString &platform, const QString &panelUrl, bool native);
    void twitchPermissions(const QStringList &missing);
    void unauthorized(bool twitch);
    void status(const QString &text);
    void item(bool chat, const QString &platform, const QString &time, const QString &text);
private:
    bool chat_, events_;
    QByteArray multistreamKeyDigest_;
    QString twitch_, youtube_, apiKey_, videoId_, twitchStatus_, youtubeStatus_;
    QObject *twitchSession_ = nullptr, *youtubeSession_ = nullptr;
    void report();
};
