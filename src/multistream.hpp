#pragma once

#include <QWidget>
#include <memory>

class MultistreamDock : public QWidget {
public:
    MultistreamDock();
    ~MultistreamDock() override;
    void shutdown();
    bool busy() const;
    struct YouTubeTarget {
        QByteArray keyDigest;
        QString videoId;
        bool running = false;
    };
    YouTubeTarget youtubeTarget() const;

private:
    struct State;
    std::unique_ptr<State> state_;
};
