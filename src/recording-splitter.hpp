#pragma once
#include <QThread>

class RecordingSplitter final : public QThread {
    Q_OBJECT
public:
    RecordingSplitter();
    ~RecordingSplitter() override { cancel(); }
    struct Exports {
        bool filmCraft, resolve, capCut;
        bool any() const { return filmCraft || resolve || capCut; }
    };
    void start(const QString &file, Exports formats);
    static bool remuxMkv(const QString &file, const QString &target, const QStringList &video, const QStringList &audio);
    void cancel();
    bool busy() const { return !input.isEmpty(); }

signals:
    void completed(bool success, const QString &message, const QString &projectError);

private:
    QString input, folder, error, projectError;
    Exports formats{};
    void run() override;
};
