#pragma once
#include "recording-timeline.hpp"

struct FilmCraftProject : RecordingTimeline {
    static QString executable();
    QString write(const QString &path) const;
};
