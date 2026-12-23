#pragma once
#include <QList>
#include <QString>

struct RecordingTimeline {
    struct Track {
        QString path, name;
        bool video;
        int width, height;
        qint64 durationUs = 0;
    };
    QList<Track> tracks;
    int width = 0, height = 0, sampleRate = 0;
    double fps = 0;

    QString writeResolve(const QString &path) const;
    QString writeCapCut(const QString &folder, const QString &name) const;
};
