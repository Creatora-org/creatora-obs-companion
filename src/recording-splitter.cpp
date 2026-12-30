#include "recording-splitter.hpp"
#include "filmcraft-project.hpp"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QStorageInfo>
#include <QTemporaryDir>
#include <memory>
#include <vector>

extern "C" {
#include <libavformat/avformat.h>
}

namespace {
QString trackFileName(const AVStream *stream, bool video, int number)
{
    QString name;
    for (const char *key : {"title", "name", "handler_name"}) {
        const auto *tag = av_dict_get(stream->metadata, key, nullptr, 0);
        if (!tag) continue;
        name = QString::fromUtf8(tag->value).trimmed();
        if (name.isEmpty()) continue;
        if (QByteArray(key) == "handler_name" && (name == "OBS Video Handler" || name == "OBS Audio Handler" ||
            name == "VideoHandler" || name == "SoundHandler")) name.clear();
        break;
    }

    // Treat file metadata as a label only. Always append the type and ordinal
    // so duplicate labels and names that sanitize identically remain distinct.
    static const QRegularExpression invalid(R"([\\/:*?"<>|\x00-\x1f])");
    static const QRegularExpression reserved(R"(^(CON|PRN|AUX|NUL|COM[1-9]|LPT[1-9])\.)",
                                              QRegularExpression::CaseInsensitiveOption);
    name = name.left(100).replace(invalid, "_").trimmed();
    if (!name.isEmpty() && name.back().isHighSurrogate())
        name.chop(1);
    if (reserved.match(name).hasMatch()) name.prepend('_');
    const QString kind = video ? "Video" : "Audio";
    const QString extension = video ? ".mp4" : stream->codecpar->codec_id == AV_CODEC_ID_AAC ? ".m4a" : ".mka";
    if (name.isEmpty()) return QString("%1 %2").arg(kind).arg(number, 2, 10, QChar('0')) + extension;
    return name + " (" + kind + "Track " + QString::number(number) + ")" + extension;
}

struct Track {
    AVFormatContext *mux = nullptr;
    int64_t packets = 0;

    ~Track()
    {
        if (mux) {
            avio_closep(&mux->pb);
            avformat_free_context(mux);
        }
    }

    AVStream *addStream(const AVStream *source)
    {
        auto *stream = avformat_new_stream(mux, nullptr);
        if (!stream || avcodec_parameters_copy(stream->codecpar, source->codecpar) < 0) return nullptr;
        stream->codecpar->codec_tag = 0;
        stream->time_base = source->time_base;
        stream->avg_frame_rate = source->avg_frame_rate;
        return stream;
    }

    bool open(const AVStream *source, const QByteArray &path)
    {
        if (avformat_alloc_output_context2(&mux, nullptr, nullptr, path.constData()) < 0 || !addStream(source))
            return false;
        return avio_open(&mux->pb, path.constData(), AVIO_FLAG_WRITE) >= 0 &&
               avformat_write_header(mux, nullptr) >= 0;
    }
};

struct Input {
    AVFormatContext *file = nullptr;
    AVPacket *packet = av_packet_alloc();
    ~Input()
    {
        av_packet_free(&packet);
        avformat_close_input(&file);
    }
};

QString split(const QFileInfo &original, const QDir &destination, RecordingTimeline *project)
{
    Input in;
    AVDictionary *options = nullptr;
    // OBS Hybrid MP4 writes each encoder name in trak/udta/name. FFmpeg only
    // exposes this tag with export_all. Matroska uses the standard title tag.
    av_dict_set(&options, "export_all", "1", 0);
    av_dict_set(&options, "protocol_whitelist", "file", 0);
    const auto *format = av_find_input_format(original.suffix().compare("mkv", Qt::CaseInsensitive) == 0
                                               ? "matroska" : "mov");
    const int opened = avformat_open_input(&in.file, original.absoluteFilePath().toUtf8().constData(), format, &options);
    av_dict_free(&options);
    if (opened < 0 || !in.packet || avformat_find_stream_info(in.file, nullptr) < 0)
        return "Cannot read recording. Select a finished MP4 or MKV.";

    std::vector<std::unique_ptr<Track>> tracks(in.file->nb_streams);
    int video = 0, audio = 0;
    for (unsigned i = 0; i < in.file->nb_streams; ++i) {
        const auto *stream = in.file->streams[i];
        const bool picture = stream->codecpar->codec_type == AVMEDIA_TYPE_VIDEO;
        if ((!picture && stream->codecpar->codec_type != AVMEDIA_TYPE_AUDIO) ||
            (stream->disposition & AV_DISPOSITION_ATTACHED_PIC)) continue;
        if (video + audio >= 20) return "Unsupported recording layout. Select a Companion MP4 or MKV.";
        const auto label = trackFileName(stream, picture, picture ? ++video : ++audio);
        if (project) {
            if (picture && video == 1) {
                project->width = stream->codecpar->width;
                project->height = stream->codecpar->height;
                const auto rate = av_guess_frame_rate(in.file, in.file->streams[i], nullptr);
                if (rate.den > 0) project->fps = av_q2d(rate);
            }
            if (!picture && audio == 1) project->sampleRate = stream->codecpar->sample_rate;
            auto name = QFileInfo(label).completeBaseName();
            const auto suffix = name.lastIndexOf(picture ? " (VideoTrack " : " (AudioTrack ");
            if (suffix > 0) name.truncate(suffix);
            project->tracks.append({destination.filePath(label), name, picture,
                                    stream->codecpar->width, stream->codecpar->height});
        }
        tracks[i] = std::make_unique<Track>();
        if (!tracks[i]->open(stream, destination.filePath(label).toUtf8())) return "Cannot create " + label;
    }
    if (!video) return "No video tracks found in this recording.";

    int read;
    auto *packet = in.packet;
    while ((read = av_read_frame(in.file, packet)) >= 0) {
        if (QThread::currentThread()->isInterruptionRequested()) return "Split cancelled.";
        const auto index = unsigned(packet->stream_index);
        if (index < tracks.size() && tracks[index]) {
            auto &track = *tracks[index];
            const auto *source = in.file->streams[index];
            // Matroska can omit initial decode timestamps for reordered frames.
            // Use the reported delay only for that prefix, keeping every original PTS.
            const int delay = source->codecpar->video_delay;
            if (packet->dts == AV_NOPTS_VALUE && track.packets < delay &&
                source->start_time != AV_NOPTS_VALUE && source->avg_frame_rate.num > 0) {
                packet->dts = source->start_time + av_rescale_q(track.packets - delay,
                    av_inv_q(source->avg_frame_rate), source->time_base);
            }
            av_packet_rescale_ts(packet, source->time_base, track.mux->streams[0]->time_base);
            packet->stream_index = 0;
            packet->pos = -1;
            if ((packet->flags & AV_PKT_FLAG_CORRUPT) || av_interleaved_write_frame(track.mux, packet) < 0)
                return "Cannot copy track. Check the recording and available disk space.";
            ++track.packets;
        }
        av_packet_unref(packet);
    }
    if (read != AVERROR_EOF || (in.file->pb && in.file->pb->error < 0)) return "Error reading recording.";
    for (auto &track : tracks) {
        if (!track) continue;
        if (!track->packets || av_write_trailer(track->mux) < 0 || avio_closep(&track->mux->pb) < 0)
            return "Cannot finalize a split track. Check the recording and available disk space.";
    }
    return {};
}
} // namespace

bool RecordingSplitter::remux(const QString &file, const QString &target, const QStringList &video,
                              const QStringList &audio, const QString &extra, int64_t offsetUs)
{
    // Publish only a complete file. QFile::rename refuses an existing destination.
    if (QFileInfo::exists(target) || video.isEmpty()) return false;
    QTemporaryDir stage(QFileInfo(target).dir().filePath(".remux-XXXXXX"));
    if (!stage.isValid()) return false;
    const bool mp4 = target.endsWith(".mp4", Qt::CaseInsensitive);
    const auto temp = stage.filePath(mp4 ? "recording.mp4" : "recording.mkv");
    Input in, side;
    const auto open = [](Input &input, const QString &path) {
        return input.packet && avformat_open_input(&input.file, path.toUtf8().constData(), av_find_input_format("mov"), nullptr) >= 0 &&
               avformat_find_stream_info(input.file, nullptr) >= 0;
    };
    if (!open(in, file) || (!extra.isEmpty() && !open(side, extra))) return false;
    Track out;
    if (avformat_alloc_output_context2(&out.mux, nullptr, mp4 ? "mp4" : "matroska", temp.toUtf8().constData()) < 0)
        return false;
    std::vector<AVStream *> mapping(in.file->nb_streams), additional(side.file ? side.file->nb_streams : 0);
    for (auto type : {AVMEDIA_TYPE_VIDEO, AVMEDIA_TYPE_AUDIO}) {
        const auto &names = type == AVMEDIA_TYPE_VIDEO ? video : audio;
        int index = 0;
        for (auto *input : {&in, &side}) {
            if (!input->file || (input == &side && type == AVMEDIA_TYPE_VIDEO)) continue;
            for (unsigned i = 0; i < input->file->nb_streams; ++i) {
                const auto *source = input->file->streams[i];
                if (source->codecpar->codec_type != type || (source->disposition & AV_DISPOSITION_ATTACHED_PIC)) continue;
                if (index >= names.size()) return false;
                auto *stream = out.addStream(source);
                const auto label = names[index++].toUtf8();
                if (!stream || av_dict_set(&stream->metadata, mp4 ? "handler_name" : "title", label.constData(), 0) < 0)
                    return false;
                stream->disposition = source->disposition;
                if (input == &side) stream->disposition &= ~AV_DISPOSITION_DEFAULT;
                (input == &in ? mapping : additional)[i] = stream;
            }
        }
        if (index != names.size()) return false;
    }
    if (in.file->nb_chapters) {
        out.mux->chapters = static_cast<AVChapter **>(av_calloc(in.file->nb_chapters, sizeof(AVChapter *)));
        if (!out.mux->chapters) return false;
        for (unsigned i = 0; i < in.file->nb_chapters; ++i) {
            const auto *source = in.file->chapters[i];
            auto *chapter = static_cast<AVChapter *>(av_memdup(source, sizeof(AVChapter)));
            if (!chapter) return false;
            out.mux->chapters[out.mux->nb_chapters++] = chapter;
            chapter->metadata = nullptr;
            if (av_dict_copy(&chapter->metadata, source->metadata, 0) < 0) return false;
        }
    }
    if (avio_open(&out.mux->pb, temp.toUtf8().constData(), AVIO_FLAG_WRITE) < 0 ||
        avformat_write_header(out.mux, nullptr) < 0) return false;
    std::vector<bool> written(out.mux->nb_streams);
    // Keep only one packet pending per file, even for long recordings.
    auto next = [](Input &input, const std::vector<AVStream *> &map, int64_t offset) {
        if (!input.file) return AVERROR_EOF;
        for (;;) {
            if (QThread::currentThread()->isInterruptionRequested()) return AVERROR_EXIT;
            auto *packet = input.packet;
            const int read = av_read_frame(input.file, packet);
            if (read < 0) return read;
            const auto index = unsigned(packet->stream_index);
            if (index >= map.size() || (packet->flags & AV_PKT_FLAG_CORRUPT)) return AVERROR_INVALIDDATA;
            if (auto *stream = map[index]) {
                av_packet_rescale_ts(packet, input.file->streams[index]->time_base, stream->time_base);
                const auto shift = av_rescale_q(offset, AVRational{1, 1000000}, stream->time_base);
                if (packet->pts != AV_NOPTS_VALUE) packet->pts += shift;
                if (packet->dts != AV_NOPTS_VALUE) packet->dts += shift;
                packet->stream_index = stream->index;
                packet->pos = -1;
                return 0;
            }
            av_packet_unref(packet);
        }
    };
    int first = next(in, mapping, 0), second = next(side, additional, offsetUs);
    while (!first || !second) {
        if ((first && first != AVERROR_EOF) || (second && second != AVERROR_EOF)) return false;
        const bool useSide = first || (!second && av_compare_ts(side.packet->dts,
            out.mux->streams[side.packet->stream_index]->time_base, in.packet->dts,
            out.mux->streams[in.packet->stream_index]->time_base) < 0);
        auto *packet = useSide ? side.packet : in.packet;
        written[packet->stream_index] = true;
        if (av_interleaved_write_frame(out.mux, packet) < 0) return false;
        if (useSide) second = next(side, additional, offsetUs);
        else first = next(in, mapping, 0);
    }
    for (bool present : written) if (!present) return false;
    if (first != AVERROR_EOF || second != AVERROR_EOF || in.file->pb->error < 0 ||
        (side.file && side.file->pb->error < 0) || av_write_trailer(out.mux) < 0 ||
        out.mux->pb->error < 0 || avio_closep(&out.mux->pb) < 0) return false;
    return QFileInfo(temp).size() > 0 && QFile::rename(temp, target);
}

RecordingSplitter::RecordingSplitter()
{
    connect(this, &QThread::finished, this, [this] {
        if (input.isEmpty()) return;
        input.clear();
        emit completed(error.isEmpty(), error.isEmpty() ? folder : error + " Original kept.", projectError);
    });
}

void RecordingSplitter::start(const QString &file, Exports selected)
{
    if (busy() || file.isEmpty()) return;
    input = file;
    formats = selected;
    projectError.clear();
    QThread::start();
}

void RecordingSplitter::cancel()
{
    requestInterruption();
    wait();
    input.clear();
}

void RecordingSplitter::run()
{
    const QFileInfo original(input);
    const QStorageInfo disk(original.absolutePath());
    if (disk.isReady() && disk.bytesAvailable() < original.size()) {
        error = "Not enough space beside the recording for the split files.";
        return;
    }
    QTemporaryDir destination(original.dir().filePath(original.completeBaseName() + " - Tracks XXXXXX"));
    if (!destination.isValid()) {
        error = "Cannot create a folder beside the recording.";
        return;
    }
    folder = destination.path();
    FilmCraftProject project;
    error = split(original, QDir(folder), formats.any() ? &project : nullptr);
    if (!error.isEmpty()) return;
    destination.setAutoRemove(false);
    if (!formats.any() || isInterruptionRequested()) return;
    const auto name = original.completeBaseName();
    const auto base = destination.filePath(name);
    QStringList errors;
    if (formats.resolve || formats.capCut) {
        // Read finalized track lengths, including when Matroska omitted stream durations.
        for (auto &track : project.tracks) {
            if (isInterruptionRequested()) return;
            Input probe;
            if (avformat_open_input(&probe.file, track.path.toUtf8().constData(), nullptr, nullptr) < 0 ||
                avformat_find_stream_info(probe.file, nullptr) < 0 || !probe.file->nb_streams) break;
            const auto *stream = probe.file->streams[0];
            track.durationUs = stream->duration > 0
                ? av_rescale_q(stream->duration, stream->time_base, AVRational{1, 1000000})
                : probe.file->duration;
        }
        bool valid = project.width > 0 && project.height > 0 && project.fps > 0;
        for (const auto &track : project.tracks) valid &= track.durationUs > 0;
        if (!valid) {
            errors << "Cannot determine frame size, frame rate or track lengths for timeline export.";
        } else {
            if (formats.resolve) errors << project.writeResolve(base + ".otio");
            if (formats.capCut) errors << project.writeCapCut(base + " - CapCut", name);
        }
    }
    if (formats.filmCraft && !isInterruptionRequested()) errors << project.write(base + ".fcproj");
    errors.removeAll(QString());
    projectError = errors.join("\n");
}
