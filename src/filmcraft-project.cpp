#include "filmcraft-project.hpp"
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QThread>

QString FilmCraftProject::executable()
{
#ifdef Q_OS_WIN
    for (const auto &root : {qEnvironmentVariable("ProgramFiles"), qEnvironmentVariable("LOCALAPPDATA") + "/Programs"}) {
        const auto cli = QDir(root).filePath("FilmCraft/filmcraft-cli.exe");
        if (QDir::isAbsolutePath(cli) && QFileInfo(cli).isFile()) return cli;
    }
#endif
    return QStandardPaths::findExecutable("filmcraft-cli");
}

namespace {
QByteArray command(const QString &id, const QJsonObject &params)
{
    return QJsonDocument(QJsonObject{{"id", id}, {"params", params}}).toJson(QJsonDocument::Compact) + '\n';
}

// Use the installed editor's native writer instead of depending on a particular
// .fcproj schema. Each invocation runs headlessly in its own project.
bool run(const QString &cli, QStringList args, const QByteArray &commands, QList<QJsonObject> &results)
{
    QProcess process;
    process.start(cli, args << "--compact" << "run" << "-");
    if (!process.waitForStarted() || process.write(commands) != commands.size()) return false;
    process.closeWriteChannel();
    while (!process.waitForFinished(250) && process.state() != QProcess::NotRunning) {
        if (QThread::currentThread()->isInterruptionRequested()) {
            process.kill();
            process.waitForFinished();
            return false;
        }
    }
    if (process.exitStatus() != QProcess::NormalExit || process.exitCode()) return false;
    results.clear();
    for (const auto &line : process.readAllStandardOutput().split('\n')) {
        if (line.trimmed().isEmpty()) continue;
        const auto reply = QJsonDocument::fromJson(line).object();
        if (!reply["ok"].toBool()) return false;
        results.append(reply["result"].toObject());
    }
    return results.size() == commands.count('\n');
}
} // namespace

QString FilmCraftProject::write(const QString &path) const
{
    const auto cli = executable();
    if (cli.isEmpty()) return "FilmCraft CLI was not found.";
    if (width <= 0 || height <= 0 || fps <= 0) return "Cannot determine the recording's frame size or rate.";
    QTemporaryDir work(QFileInfo(path).dir().filePath(".project-XXXXXX"));
    if (!work.isValid()) return "Cannot create the temporary FilmCraft project.";
    const auto imported = work.filePath("media.fcproj");
    QByteArray commands;
    int videos = 0;
    for (const auto &track : tracks) {
        if (track.video) ++videos;
        commands += command("file.import", {{"paths", QJsonArray{track.path}}, {"imageSequence", false}});
    }
    QList<QJsonObject> results;
    if (!run(cli, {"--save-as", imported}, commands, results)) return "FilmCraft could not import the split files.";

    QJsonObject sequence{{"name", QFileInfo(path).completeBaseName()}, {"video", videos},
                         {"audio", int(tracks.size()) - videos}, {"width", width}, {"height", height}, {"fps", fps}};
    if (sampleRate > 0) sequence["sampleRate"] = sampleRate;
    commands = command("file.newSequence", sequence);
    int video = 0, audio = 0;
    for (int i = 0; i < tracks.size(); ++i) {
        const auto &track = tracks[i];
        const auto items = results[i]["items"].toArray();
        if (items.size() != 1 || !items.first().isDouble() || !results[i]["errors"].toArray().isEmpty())
            return "FilmCraft could not import " + QFileInfo(track.path).fileName();
        const auto row = track.video ? QString("V%1").arg(++video) : QString("A%1").arg(++audio);
        commands += command("timeline.setTrack", {{"track", row}, {"name", track.name}});
        commands += command("timeline.place", {{"item", items.first()}, {"track", row}, {"time", 0},
                                                {"video", track.video}, {"audio", !track.video}, {"insert", false}});
    }
    const auto project = work.filePath(QFileInfo(path).fileName());
    if (!run(cli, {"--project", imported, "--save-as", project}, commands, results))
        return "FilmCraft could not assemble the timeline.";
    for (int i = 2; i < results.size(); i += 2)
        if (results[i]["clips"].toArray().size() != 1) return "FilmCraft did not place every track.";
    if (!QFile::rename(project, path)) return "Cannot save the FilmCraft project.";
    return {};
}
