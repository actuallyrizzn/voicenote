#include "backend.h"

#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>
#include <QUrl>
#include <QUuid>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace {

constexpr const char *kDefaultCategory = "Uncategorized";
constexpr const char *kInterviewsCategory = "Interviews";

bool isBuiltinCategory(const QString &name) {
    return name == kDefaultCategory || name == kInterviewsCategory;
}

bool writeJsonAtomic(const QString &path, const QJsonObject &root) {
    QSaveFile file(path);
    file.setDirectWriteFallback(false);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return false;
    const QByteArray bytes = QJsonDocument(root).toJson(QJsonDocument::Indented);
    if (file.write(bytes) != bytes.size())
        return false;
    return file.commit();
}

bool copyFileAtomic(const QString &srcPath, const QString &dstPath) {
    QFile src(srcPath);
    if (!src.open(QIODevice::ReadOnly))
        return false;
    QSaveFile dst(dstPath);
    dst.setDirectWriteFallback(false);
    if (!dst.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return false;
    while (!src.atEnd()) {
        const QByteArray chunk = src.read(65536);
        if (dst.write(chunk) != chunk.size())
            return false;
    }
    return dst.commit();
}

bool moveOrCopyFile(const QString &srcPath, const QString &dstPath) {
    if (srcPath == dstPath)
        return true;
    if (QFile::exists(dstPath))
        QFile::remove(dstPath);
    if (QFile::rename(srcPath, dstPath))
        return true;
    if (!copyFileAtomic(srcPath, dstPath))
        return false;
    QFile::remove(srcPath);
    return true;
}

double rmsToNormalized(double sumSq, qint64 count) {
    if (count <= 0)
        return 0.0;
    const double rms = std::sqrt(sumSq / static_cast<double>(count)) / 32768.0;
    // Slight perceptual boost so normal speech reads clearly on the waveform.
    const double boosted = std::pow(std::clamp(rms * 2.2, 0.0, 1.0), 0.72);
    return std::clamp(boosted, 0.0, 1.0);
}

QString formatSecondsForFfmpeg(qint64 ms) {
    const qint64 clamped = std::max<qint64>(0, ms);
    return QString::number(static_cast<double>(clamped) / 1000.0, 'f', 3);
}

} // namespace

Backend::Backend(const QString &dataDir, QObject *parent) : QObject(parent) {
    m_dataDir = dataDir.isEmpty() ? QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) : dataDir;
    m_recordingsDir = m_dataDir + "/recordings";
    m_trashDir = m_dataDir + "/trash";
    m_tmpDir = m_dataDir + "/tmp";
    m_indexPath = m_dataDir + "/index.json";
    m_settingsPath = m_dataDir + "/settings.json";

    m_categories = {QString::fromLatin1(kDefaultCategory), QString::fromLatin1(kInterviewsCategory)};
    ensureDirectories();
    loadSettings();
    loadIndex();
    purgeExpiredTrash();
}

Backend::~Backend() {
    if (m_captureProcess) {
        m_stoppingCapture = true;
        m_captureProcess->disconnect(this);
        if (m_captureProcess->state() != QProcess::NotRunning) {
            m_captureProcess->terminate();
            if (!m_captureProcess->waitForFinished(1000))
                m_captureProcess->kill();
        }
        m_captureProcess->deleteLater();
        m_captureProcess = nullptr;
    }
    if (m_draftFile.isOpen())
        m_draftFile.close();
    if (!m_draftPcmPath.isEmpty())
        QFile::remove(m_draftPcmPath);
}

void Backend::setCommandOverrides(const QString &parecord, const QString &ffmpeg, const QString &ffprobe,
                                  const QString &superwhisper, const QString &pactl) {
    if (!parecord.isEmpty())
        m_parecordCmd = parecord;
    if (!ffmpeg.isEmpty())
        m_ffmpegCmd = ffmpeg;
    if (!ffprobe.isEmpty())
        m_ffprobeCmd = ffprobe;
    if (!superwhisper.isEmpty())
        m_superwhisperCmd = superwhisper;
    if (!pactl.isEmpty())
        m_pactlCmd = pactl;
}

void Backend::ensureDirectories() const {
    QDir().mkpath(m_recordingsDir);
    QDir().mkpath(m_trashDir);
    QDir().mkpath(m_tmpDir);
}

int Backend::findIndexById(const QString &id) const {
    for (int i = 0; i < m_recordings.size(); ++i) {
        if (m_recordings[i].id == id)
            return i;
    }
    return -1;
}

QString Backend::recordingFilePath(const Recording &rec) const {
    return (rec.trashed ? m_trashDir : m_recordingsDir) + "/" + rec.filename;
}

QVariantMap Backend::toVariantMap(const Recording &rec) const {
    QVariantMap map;
    map["id"] = rec.id;
    map["title"] = rec.title;
    map["filename"] = rec.filename;
    map["filePath"] = recordingFilePath(rec);
    map["fileUrl"] = QUrl::fromLocalFile(recordingFilePath(rec));
    map["category"] = rec.category.isEmpty() ? QString::fromLatin1(kDefaultCategory) : rec.category;
    map["mode"] = rec.mode.isEmpty() ? QStringLiteral("standard") : rec.mode;
    map["durationMs"] = rec.durationMs;
    map["sizeBytes"] = rec.sizeBytes;
    map["createdAt"] = rec.createdAt;
    map["quality"] = rec.quality.isEmpty() ? QStringLiteral("medium") : rec.quality;

    QVariantList peaks;
    peaks.reserve(rec.peaks.size());
    for (double v : rec.peaks)
        peaks.append(v);
    map["peaks"] = peaks;

    QVariantList peaksR;
    peaksR.reserve(rec.peaksRight.size());
    for (double v : rec.peaksRight)
        peaksR.append(v);
    map["peaksRight"] = peaksR;

    QVariantList bookmarks;
    bookmarks.reserve(rec.bookmarks.size());
    for (const Bookmark &bm : rec.bookmarks) {
        QVariantMap b;
        b["id"] = bm.id;
        b["timeMs"] = bm.timeMs;
        b["note"] = bm.note;
        bookmarks.append(b);
    }
    map["bookmarks"] = bookmarks;
    map["bookmarkCount"] = rec.bookmarks.size();
    map["transcript"] = rec.transcript;
    map["hasTranscript"] = !rec.transcript.trimmed().isEmpty();
    map["trashed"] = rec.trashed;
    map["trashedAt"] = rec.trashedAt;

    int daysLeft = kTrashRetentionDays;
    if (rec.trashed && !rec.trashedAt.isEmpty()) {
        const QDateTime deleted = QDateTime::fromString(rec.trashedAt, Qt::ISODate);
        if (deleted.isValid()) {
            const qint64 elapsedDays = deleted.daysTo(QDateTime::currentDateTimeUtc());
            daysLeft = static_cast<int>(std::max<qint64>(0, kTrashRetentionDays - elapsedDays));
        }
    }
    map["daysUntilPurge"] = daysLeft;
    return map;
}

QVariantList Backend::recordings() const {
    const QString needle = m_searchQuery.trimmed();
    QVector<const Recording *> filtered;
    filtered.reserve(m_recordings.size());
    for (const Recording &rec : m_recordings) {
        if (rec.trashed != m_viewingTrash)
            continue;
        if (!m_viewingTrash && !m_activeCategory.isEmpty()) {
            const QString cat = rec.category.isEmpty() ? QString::fromLatin1(kDefaultCategory) : rec.category;
            if (cat != m_activeCategory)
                continue;
        }
        if (!needle.isEmpty()) {
            const bool matchTitle = rec.title.contains(needle, Qt::CaseInsensitive);
            const bool matchCategory = rec.category.contains(needle, Qt::CaseInsensitive);
            const bool matchTranscript = rec.transcript.contains(needle, Qt::CaseInsensitive);
            bool matchBookmark = false;
            for (const Bookmark &bm : rec.bookmarks) {
                if (bm.note.contains(needle, Qt::CaseInsensitive)) {
                    matchBookmark = true;
                    break;
                }
            }
            if (!matchTitle && !matchCategory && !matchTranscript && !matchBookmark)
                continue;
        }
        filtered.append(&rec);
    }

    std::stable_sort(filtered.begin(), filtered.end(), [&](const Recording *a, const Recording *b) {
        if (m_sortBy == "date_asc")
            return a->createdAt < b->createdAt;
        if (m_sortBy == "name_asc")
            return a->title.compare(b->title, Qt::CaseInsensitive) < 0;
        if (m_sortBy == "name_desc")
            return a->title.compare(b->title, Qt::CaseInsensitive) > 0;
        if (m_sortBy == "duration_desc")
            return a->durationMs > b->durationMs;
        if (m_sortBy == "duration_asc")
            return a->durationMs < b->durationMs;
        return a->createdAt > b->createdAt; // default: date_desc
    });

    QVariantList result;
    result.reserve(filtered.size());
    for (const Recording *rec : filtered)
        result.append(toVariantMap(*rec));
    return result;
}

QVariantMap Backend::selectedRecording() const {
    const int idx = findIndexById(m_selectedId);
    if (idx < 0)
        return {};
    return toVariantMap(m_recordings[idx]);
}

int Backend::activeCount() const {
    int count = 0;
    for (const Recording &rec : m_recordings) {
        if (!rec.trashed)
            ++count;
    }
    return count;
}

int Backend::trashCount() const {
    int count = 0;
    for (const Recording &rec : m_recordings) {
        if (rec.trashed)
            ++count;
    }
    return count;
}

void Backend::setViewingTrash(bool viewing) {
    if (m_viewingTrash == viewing)
        return;
    m_viewingTrash = viewing;
    emit filterChanged();
    emit recordingsChanged();
}

void Backend::setActiveCategory(const QString &category) {
    if (m_activeCategory == category && !m_viewingTrash)
        return;
    m_activeCategory = category;
    if (m_viewingTrash)
        m_viewingTrash = false;
    emit filterChanged();
    emit recordingsChanged();
}

void Backend::setSearchQuery(const QString &query) {
    if (m_searchQuery == query)
        return;
    m_searchQuery = query;
    emit filterChanged();
    emit recordingsChanged();
}

void Backend::setSortBy(const QString &sortBy) {
    if (m_sortBy == sortBy)
        return;
    m_sortBy = sortBy;
    emit filterChanged();
    emit recordingsChanged();
}

void Backend::setRecordingMode(const QString &mode) {
    if (m_recorderState != "idle")
        return;
    const QString normalized = (mode == "interview") ? QStringLiteral("interview") : QStringLiteral("standard");
    if (m_recordingMode == normalized)
        return;
    m_recordingMode = normalized;
    emit recorderChanged();
}

QString Backend::suggestedTitle() const {
    static const QRegularExpression pattern("^Voice\\s+(\\d+)$", QRegularExpression::CaseInsensitiveOption);
    int maxNum = 0;
    for (const Recording &rec : m_recordings) {
        const auto match = pattern.match(rec.title.trimmed());
        if (match.hasMatch())
            maxNum = std::max(maxNum, match.captured(1).toInt());
    }
    return QString("Voice %1").arg(maxNum + 1, 3, 10, QLatin1Char('0'));
}

void Backend::setQuality(const QString &quality) {
    const QStringList allowed = {"low", "medium", "high", "lossless"};
    if (!allowed.contains(quality) || m_quality == quality)
        return;
    m_quality = quality;
    saveSettings();
    emit settingsChanged();
}

void Backend::setStereo(bool stereo) {
    if (m_stereo == stereo)
        return;
    m_stereo = stereo;
    saveSettings();
    emit settingsChanged();
}

void Backend::setPlayContinuously(bool enabled) {
    if (m_playContinuously == enabled)
        return;
    m_playContinuously = enabled;
    saveSettings();
    emit settingsChanged();
}

void Backend::setInputDevice(const QString &device) {
    if (m_inputDevice == device)
        return;
    m_inputDevice = device;
    saveSettings();
    emit settingsChanged();
}

void Backend::setSecondaryInputDevice(const QString &device) {
    if (m_secondaryInputDevice == device)
        return;
    m_secondaryInputDevice = device;
    saveSettings();
    emit settingsChanged();
}

QString Backend::sanitizedSlug(const QString &text) const {
    QString slug = text.trimmed().toLower();
    slug.replace(QRegularExpression("[^a-z0-9]+"), "-");
    slug.remove(QRegularExpression("^-+|-+$"));
    if (slug.isEmpty())
        slug = "voice";
    return slug.left(48);
}

QString Backend::uniqueFilename(const QString &directory, const QString &baseName, const QString &extension) const {
    const QString slug = sanitizedSlug(baseName);
    const QString stamp = QDateTime::currentDateTimeUtc().toString("yyyyMMdd-HHmmss");
    QString candidate = QString("%1-%2.%3").arg(slug, stamp, extension);
    int suffix = 1;
    while (QFileInfo::exists(directory + "/" + candidate))
        candidate = QString("%1-%2-%3.%4").arg(slug, stamp).arg(suffix++).arg(extension);
    return candidate;
}

QString Backend::extensionForQuality(const QString &quality) const {
    return quality == "lossless" ? QStringLiteral("wav") : QStringLiteral("m4a");
}

QStringList Backend::encodeArgsForQuality(const QString &quality) const {
    if (quality == "lossless")
        return {"-c:a", "pcm_s16le"};
    if (quality == "low")
        return {"-c:a", "aac", "-b:a", "64k", "-movflags", "+faststart"};
    if (quality == "high")
        return {"-c:a", "aac", "-b:a", "256k", "-movflags", "+faststart"};
    return {"-c:a", "aac", "-b:a", "128k", "-movflags", "+faststart"};
}

int Backend::activeChannelCount() const {
    if (m_recordingMode == "interview")
        return 2;
    return m_stereo ? 2 : 1;
}

QString Backend::generateId() {
    return QUuid::createUuid().toString(QUuid::WithoutBraces);
}

QVector<double> Backend::parseDoubleList(const QJsonArray &array) {
    QVector<double> out;
    out.reserve(array.size());
    for (const QJsonValue &v : array)
        out.append(std::clamp(v.toDouble(), 0.0, 1.0));
    return out;
}

QJsonArray Backend::toJsonArray(const QVector<double> &values) {
    QJsonArray array;
    for (double v : values)
        array.append(std::round(std::clamp(v, 0.0, 1.0) * 1000.0) / 1000.0);
    return array;
}

QVector<double> Backend::downsamplePeaks(const QVector<double> &input, int targetBins) {
    if (input.isEmpty() || targetBins <= 0)
        return {};
    if (input.size() <= targetBins)
        return input;
    QVector<double> out(targetBins, 0.0);
    const double step = static_cast<double>(input.size()) / static_cast<double>(targetBins);
    for (int i = 0; i < targetBins; ++i) {
        const int start = static_cast<int>(i * step);
        const int end = std::min(static_cast<int>(input.size()), std::max(start + 1, static_cast<int>((i + 1) * step)));
        double peak = 0.0;
        for (int j = start; j < end; ++j)
            peak = std::max(peak, input[j]);
        out[i] = peak;
    }
    return out;
}

void Backend::loadIndex() {
    m_recordings.clear();
    m_categories = {QString::fromLatin1(kDefaultCategory), QString::fromLatin1(kInterviewsCategory)};

    QFile file(m_indexPath);
    if (!file.open(QIODevice::ReadOnly))
        return;
    const QJsonObject root = QJsonDocument::fromJson(file.readAll()).object();

    for (const QJsonValue &v : root.value("categories").toArray()) {
        const QString name = v.toString().trimmed();
        if (!name.isEmpty() && !m_categories.contains(name))
            m_categories.append(name);
    }

    for (const QJsonValue &v : root.value("recordings").toArray()) {
        const QJsonObject obj = v.toObject();
        Recording rec;
        rec.id = obj.value("id").toString();
        if (rec.id.isEmpty())
            rec.id = generateId();
        rec.title = obj.value("title").toString();
        rec.filename = obj.value("filename").toString();
        rec.category = obj.value("category").toString(QString::fromLatin1(kDefaultCategory));
        if (!rec.category.isEmpty() && !m_categories.contains(rec.category))
            m_categories.append(rec.category);
        rec.mode = obj.value("mode").toString("standard");
        rec.durationMs = static_cast<qint64>(obj.value("durationMs").toDouble());
        rec.sizeBytes = static_cast<qint64>(obj.value("sizeBytes").toDouble());
        rec.createdAt = obj.value("createdAt").toString();
        rec.quality = obj.value("quality").toString("medium");
        rec.peaks = parseDoubleList(obj.value("peaks").toArray());
        rec.peaksRight = parseDoubleList(obj.value("peaksRight").toArray());
        rec.transcript = obj.value("transcript").toString();
        rec.trashed = obj.value("trashed").toBool(false);
        rec.trashedAt = obj.value("trashedAt").toString();

        for (const QJsonValue &bv : obj.value("bookmarks").toArray()) {
            const QJsonObject bo = bv.toObject();
            Bookmark bm;
            bm.id = bo.value("id").toString();
            if (bm.id.isEmpty())
                bm.id = generateId();
            bm.timeMs = static_cast<qint64>(bo.value("timeMs").toDouble());
            bm.note = bo.value("note").toString();
            rec.bookmarks.append(bm);
        }
        std::stable_sort(rec.bookmarks.begin(), rec.bookmarks.end(),
                         [](const Bookmark &a, const Bookmark &b) { return a.timeMs < b.timeMs; });
        m_recordings.append(rec);
    }
}

bool Backend::saveIndex() const {
    ensureDirectories();
    QJsonObject root;
    root["version"] = 1;

    QJsonArray cats;
    for (const QString &c : m_categories)
        cats.append(c);
    root["categories"] = cats;

    QJsonArray recs;
    for (const Recording &rec : m_recordings) {
        QJsonObject obj;
        obj["id"] = rec.id;
        obj["title"] = rec.title;
        obj["filename"] = rec.filename;
        obj["category"] = rec.category;
        obj["mode"] = rec.mode;
        obj["durationMs"] = static_cast<double>(rec.durationMs);
        obj["sizeBytes"] = static_cast<double>(rec.sizeBytes);
        obj["createdAt"] = rec.createdAt;
        obj["quality"] = rec.quality;
        obj["peaks"] = toJsonArray(rec.peaks);
        if (!rec.peaksRight.isEmpty())
            obj["peaksRight"] = toJsonArray(rec.peaksRight);
        obj["transcript"] = rec.transcript;
        obj["trashed"] = rec.trashed;
        if (!rec.trashedAt.isEmpty())
            obj["trashedAt"] = rec.trashedAt;

        QJsonArray bms;
        for (const Bookmark &bm : rec.bookmarks) {
            QJsonObject bo;
            bo["id"] = bm.id;
            bo["timeMs"] = static_cast<double>(bm.timeMs);
            bo["note"] = bm.note;
            bms.append(bo);
        }
        obj["bookmarks"] = bms;
        recs.append(obj);
    }
    root["recordings"] = recs;
    return writeJsonAtomic(m_indexPath, root);
}

void Backend::loadSettings() {
    QFile file(m_settingsPath);
    if (!file.open(QIODevice::ReadOnly))
        return;
    const QJsonObject root = QJsonDocument::fromJson(file.readAll()).object();
    const QString q = root.value("quality").toString("medium");
    if (QStringList{"low", "medium", "high", "lossless"}.contains(q))
        m_quality = q;
    m_stereo = root.value("stereo").toBool(false);
    m_playContinuously = root.value("playContinuously").toBool(false);
    m_inputDevice = root.value("inputDevice").toString();
    m_secondaryInputDevice = root.value("secondaryInputDevice").toString();
}

bool Backend::saveSettings() const {
    ensureDirectories();
    QJsonObject root;
    root["quality"] = m_quality;
    root["stereo"] = m_stereo;
    root["playContinuously"] = m_playContinuously;
    root["inputDevice"] = m_inputDevice;
    root["secondaryInputDevice"] = m_secondaryInputDevice;
    return writeJsonAtomic(m_settingsPath, root);
}

void Backend::purgeExpiredTrash() {
    const QDateTime now = QDateTime::currentDateTimeUtc();
    bool removedAny = false;
    for (int i = m_recordings.size() - 1; i >= 0; --i) {
        const Recording &rec = m_recordings[i];
        if (!rec.trashed || rec.trashedAt.isEmpty())
            continue;
        const QDateTime deleted = QDateTime::fromString(rec.trashedAt, Qt::ISODate);
        if (deleted.isValid() && deleted.daysTo(now) >= kTrashRetentionDays) {
            QFile::remove(recordingFilePath(rec));
            m_recordings.removeAt(i);
            removedAny = true;
        }
    }
    if (removedAny)
        saveIndex();
}

void Backend::beginBusy(const QString &kind) {
    ++m_busyCount;
    m_busyKind = kind;
    emit statusChanged();
}

void Backend::endBusy() {
    if (m_busyCount > 0)
        --m_busyCount;
    if (m_busyCount == 0)
        m_busyKind.clear();
    emit statusChanged();
}

void Backend::setError(const QString &message) {
    m_statusError = message;
    emit statusChanged();
}

void Backend::setNotice(const QString &message) {
    m_statusNotice = message;
    emit statusChanged();
}

void Backend::clearError() {
    if (m_statusError.isEmpty())
        return;
    m_statusError.clear();
    emit statusChanged();
}

void Backend::clearNotice() {
    if (m_statusNotice.isEmpty())
        return;
    m_statusNotice.clear();
    emit statusChanged();
}

void Backend::resetDraft() {
    if (m_draftFile.isOpen())
        m_draftFile.close();
    if (!m_draftPcmPath.isEmpty()) {
        QFile::remove(m_draftPcmPath);
        m_draftPcmPath.clear();
    }
    m_totalDraftFrames = 0;
    m_recordingElapsedMs = 0;
    m_pcmRemainder.clear();
    m_windowFrames = 0;
    m_windowSumSqL = 0.0;
    m_windowSumSqR = 0.0;
    m_fullPeaksL.clear();
    m_fullPeaksR.clear();
    m_livePeaks.clear();
    m_livePeaksRight.clear();
    m_draftBookmarks.clear();
}

void Backend::startRecording() {
    if (m_recorderState != "idle")
        return;
    clearError();
    ensureDirectories();
    resetDraft();

    m_draftChannels = activeChannelCount();
    m_draftPcmPath = m_tmpDir + "/draft-" + generateId() + ".pcm";
    m_draftFile.setFileName(m_draftPcmPath);
    if (!m_draftFile.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        setError(tr("Could not open a temporary file for recording."));
        return;
    }

    if (!m_selectedId.isEmpty()) {
        m_selectedId.clear();
        emit selectedChanged();
    }

    m_recorderState = "recording";
    emit recorderChanged();
    emit recorderProgressChanged();
    launchCaptureProcess();
}

void Backend::launchCaptureProcess() {
    if (m_captureProcess) {
        m_captureProcess->deleteLater();
        m_captureProcess = nullptr;
    }
    m_stoppingCapture = false;
    m_captureProcess = new QProcess(this);

    connect(m_captureProcess, &QProcess::readyReadStandardOutput, this, &Backend::consumeCaptureBytes);
    connect(m_captureProcess, &QProcess::errorOccurred, this, [this](QProcess::ProcessError err) {
        if (m_stoppingCapture)
            return;
        if (err == QProcess::FailedToStart) {
            setError(tr("Could not start audio capture (%1). Check that PipeWire or PulseAudio is running.")
                         .arg(m_captureProcess ? m_captureProcess->program() : m_parecordCmd));
            cancelRecording();
        }
    });
    connect(m_captureProcess, qOverload<int, QProcess::ExitStatus>(&QProcess::finished), this,
            [this](int exitCode, QProcess::ExitStatus status) {
                consumeCaptureBytes();
                if (m_stoppingCapture)
                    return;
                if (m_recorderState == "recording" && (status != QProcess::NormalExit || exitCode != 0)) {
                    const QString stderrText =
                        m_captureProcess ? QString::fromUtf8(m_captureProcess->readAllStandardError()).trimmed() : QString();
                    setError(stderrText.isEmpty() ? tr("Audio capture stopped unexpectedly.") : stderrText);
                    m_recorderState = m_totalDraftFrames > 0 ? QStringLiteral("paused") : QStringLiteral("idle");
                    if (m_recorderState == "idle")
                        resetDraft();
                    emit recorderChanged();
                }
            });

    // In interview mode with an explicit secondary input, merge both Pulse
    // sources into stereo left/right so the waveform separates each speaker.
    if (m_recordingMode == "interview" && !m_secondaryInputDevice.isEmpty()) {
        const QString primary = m_inputDevice.isEmpty() ? QStringLiteral("default") : m_inputDevice;
        const QStringList args = {
            "-hide_banner", "-loglevel", "error",
            "-f", "pulse", "-i", primary,
            "-f", "pulse", "-i", m_secondaryInputDevice,
            "-filter_complex", "[0:a]pan=mono|c0=c0[l];[1:a]pan=mono|c0=c0[r];[l][r]join=inputs=2:channel_layout=stereo[a]",
            "-map", "[a]", "-ar", QString::number(kSampleRate), "-ac", "2", "-f", "s16le", "-"
        };
        m_captureProcess->start(m_ffmpegCmd, args);
    } else {
        QStringList args = {
            "--raw", "--format=s16le",
            QString("--rate=%1").arg(kSampleRate),
            QString("--channels=%1").arg(m_draftChannels),
            "--latency-msec=40"
        };
        if (!m_inputDevice.isEmpty())
            args << ("--device=" + m_inputDevice);
        m_captureProcess->start(m_parecordCmd, args);
    }
}

void Backend::stopCaptureProcess() {
    if (!m_captureProcess)
        return;
    m_stoppingCapture = true;
    consumeCaptureBytes();
    if (m_captureProcess->state() != QProcess::NotRunning) {
        m_captureProcess->terminate();
        if (!m_captureProcess->waitForFinished(1500)) {
            m_captureProcess->kill();
            m_captureProcess->waitForFinished(500);
        }
    }
    consumeCaptureBytes();
    m_captureProcess->deleteLater();
    m_captureProcess = nullptr;
}

void Backend::consumeCaptureBytes() {
    if (!m_captureProcess || !m_draftFile.isOpen())
        return;
    const QByteArray incoming = m_captureProcess->readAllStandardOutput();
    if (incoming.isEmpty())
        return;

    m_draftFile.write(incoming);
    m_pcmRemainder.append(incoming);

    const int frameBytes = m_draftChannels * static_cast<int>(sizeof(int16_t));
    const qint64 usableBytes = (m_pcmRemainder.size() / frameBytes) * frameBytes;
    if (usableBytes <= 0)
        return;

    const auto *samples = reinterpret_cast<const int16_t *>(m_pcmRemainder.constData());
    const qint64 frameCount = usableBytes / frameBytes;
    constexpr qint64 kWindowSize = kSampleRate / 20; // 50 ms per bar (20 Hz).

    bool updated = false;
    for (qint64 i = 0; i < frameCount; ++i) {
        const double left = static_cast<double>(samples[i * m_draftChannels]);
        m_windowSumSqL += left * left;
        if (m_draftChannels >= 2) {
            const double right = static_cast<double>(samples[i * m_draftChannels + 1]);
            m_windowSumSqR += right * right;
        }
        ++m_windowFrames;
        ++m_totalDraftFrames;

        if (m_windowFrames >= kWindowSize) {
            const double pL = rmsToNormalized(m_windowSumSqL, m_windowFrames);
            m_fullPeaksL.append(pL);
            m_livePeaks.append(pL);
            if (m_livePeaks.size() > kMaxLivePeaks)
                m_livePeaks.removeFirst();

            if (m_draftChannels >= 2) {
                const double pR = rmsToNormalized(m_windowSumSqR, m_windowFrames);
                m_fullPeaksR.append(pR);
                m_livePeaksRight.append(pR);
                if (m_livePeaksRight.size() > kMaxLivePeaks)
                    m_livePeaksRight.removeFirst();
            }

            m_windowFrames = 0;
            m_windowSumSqL = 0.0;
            m_windowSumSqR = 0.0;
            updated = true;
        }
    }

    m_pcmRemainder.remove(0, static_cast<int>(usableBytes));
    const qint64 elapsed = (m_totalDraftFrames * 1000) / kSampleRate;
    if (elapsed != m_recordingElapsedMs || updated) {
        m_recordingElapsedMs = elapsed;
        emit recorderProgressChanged();
    }
}

void Backend::pauseRecording() {
    if (m_recorderState != "recording")
        return;
    stopCaptureProcess();
    if (m_draftFile.isOpen())
        m_draftFile.flush();
    m_recorderState = "paused";
    emit recorderChanged();
}

void Backend::resumeRecording() {
    if (m_recorderState != "paused")
        return;
    clearError();
    if (!m_draftFile.isOpen() && !m_draftPcmPath.isEmpty()) {
        m_draftFile.setFileName(m_draftPcmPath);
        if (!m_draftFile.open(QIODevice::WriteOnly | QIODevice::Append)) {
            setError(tr("Could not reopen the recording buffer."));
            return;
        }
    }
    m_recorderState = "recording";
    emit recorderChanged();
    launchCaptureProcess();
}

void Backend::cancelRecording() {
    if (m_recorderState == "idle")
        return;
    stopCaptureProcess();
    resetDraft();
    m_recorderState = "idle";
    emit recorderChanged();
    emit recorderProgressChanged();
}

void Backend::addDraftBookmark(const QString &note) {
    if (m_recorderState != "recording" && m_recorderState != "paused")
        return;
    QVariantMap bm;
    bm["id"] = generateId();
    bm["timeMs"] = m_recordingElapsedMs;
    bm["note"] = note.trimmed();
    m_draftBookmarks.append(bm);
    emit recorderChanged();
}

void Backend::saveRecording(const QString &title, const QString &category) {
    if (m_recorderState != "recording" && m_recorderState != "paused")
        return;
    if (m_recorderState == "recording")
        stopCaptureProcess();

    if (m_windowFrames > 0) {
        m_fullPeaksL.append(rmsToNormalized(m_windowSumSqL, m_windowFrames));
        if (m_draftChannels >= 2)
            m_fullPeaksR.append(rmsToNormalized(m_windowSumSqR, m_windowFrames));
        m_windowFrames = 0;
        m_windowSumSqL = 0.0;
        m_windowSumSqR = 0.0;
    }

    if (m_draftFile.isOpen()) {
        m_draftFile.flush();
        m_draftFile.close();
    }

    const QString finalTitle = title.trimmed().isEmpty() ? suggestedTitle() : title.trimmed();
    const QString defaultCat = m_recordingMode == "interview" ? QString::fromLatin1(kInterviewsCategory)
                                                              : QString::fromLatin1(kDefaultCategory);
    const QString finalCategory = category.trimmed().isEmpty() ? defaultCat : category.trimmed();
    if (!m_categories.contains(finalCategory)) {
        m_categories.append(finalCategory);
        emit categoriesChanged();
    }

    const QString pcmPath = m_draftPcmPath;
    const QString quality = m_quality;
    const QString ext = extensionForQuality(quality);
    const QString filename = uniqueFilename(m_recordingsDir, finalTitle, ext);
    const QString finalPath = m_recordingsDir + "/" + filename;
    const QString mode = m_recordingMode;
    const int channels = m_draftChannels;
    const qint64 durationMs = m_recordingElapsedMs;
    const QVector<double> peaksL = downsamplePeaks(m_fullPeaksL, kPeakBins);
    const QVector<double> peaksR = (channels >= 2) ? downsamplePeaks(m_fullPeaksR, kPeakBins) : QVector<double>{};
    const QVariantList draftBms = m_draftBookmarks;

    // Detach draft path so resetDraft won't delete it while ffmpeg reads it.
    m_draftPcmPath.clear();
    m_recorderState = "saving";
    emit recorderChanged();
    beginBusy("saving");

    QStringList args = {
        "-y", "-hide_banner", "-loglevel", "error",
        "-f", "s16le", "-ar", QString::number(kSampleRate), "-ac", QString::number(channels),
        "-i", pcmPath
    };
    args << encodeArgsForQuality(quality) << finalPath;

    auto locker = std::make_shared<QEventLoopLocker>();
    auto *proc = new QProcess(this);
    connect(proc, &QProcess::errorOccurred, this, [this, proc, pcmPath, finalPath, locker](QProcess::ProcessError err) {
        if (err != QProcess::FailedToStart)
            return;
        QFile::remove(pcmPath);
        QFile::remove(finalPath);
        resetDraft();
        m_recorderState = "idle";
        setError(tr("Could not start ffmpeg to save the recording."));
        emit recorderChanged();
        emit recorderProgressChanged();
        endBusy();
        proc->deleteLater();
        Q_UNUSED(locker);
    });
    connect(proc, qOverload<int, QProcess::ExitStatus>(&QProcess::finished), this,
            [this, proc, pcmPath, finalPath, filename, finalTitle, finalCategory, mode, quality, durationMs, peaksL,
             peaksR, draftBms, locker](int exitCode, QProcess::ExitStatus status) {
                const QString errText = QString::fromUtf8(proc->readAllStandardError()).trimmed();
                QFile::remove(pcmPath);
                resetDraft();
                m_recorderState = "idle";

                if (status != QProcess::NormalExit || exitCode != 0 || !QFileInfo::exists(finalPath)) {
                    QFile::remove(finalPath);
                    setError(errText.isEmpty() ? tr("Saving the recording failed.") : errText);
                    emit recorderChanged();
                    emit recorderProgressChanged();
                    endBusy();
                    proc->deleteLater();
                    Q_UNUSED(locker);
                    return;
                }

                Recording rec;
                rec.id = generateId();
                rec.title = finalTitle;
                rec.filename = filename;
                rec.category = finalCategory;
                rec.mode = mode;
                rec.durationMs = durationMs;
                rec.sizeBytes = QFileInfo(finalPath).size();
                rec.createdAt = QDateTime::currentDateTimeUtc().toString(Qt::ISODate);
                rec.quality = quality;
                rec.peaks = peaksL;
                rec.peaksRight = peaksR;
                for (const QVariant &v : draftBms) {
                    const QVariantMap m = v.toMap();
                    Bookmark bm;
                    bm.id = m.value("id").toString();
                    if (bm.id.isEmpty())
                        bm.id = generateId();
                    bm.timeMs = m.value("timeMs").toLongLong();
                    bm.note = m.value("note").toString();
                    rec.bookmarks.append(bm);
                }

                m_recordings.prepend(rec);
                if (!saveIndex())
                    setError(tr("Saved the audio file, but could not update the library index."));

                m_viewingTrash = false;
                m_selectedId = rec.id;
                emit filterChanged();
                emit recordingsChanged();
                emit selectedChanged();
                emit recorderChanged();
                emit recorderProgressChanged();
                emit recordingSaved(rec.id);
                endBusy();
                proc->deleteLater();
                Q_UNUSED(locker);
            });
    proc->start(m_ffmpegCmd, args);
}

void Backend::selectRecording(const QString &id) {
    if (m_selectedId == id)
        return;
    if (!id.isEmpty() && findIndexById(id) < 0)
        return;
    m_selectedId = id;
    emit selectedChanged();
}

void Backend::clearSelection() {
    selectRecording({});
}

void Backend::selectNextRecording() {
    const QVariantList list = recordings();
    if (list.isEmpty())
        return;
    int idx = -1;
    for (int i = 0; i < list.size(); ++i) {
        if (list[i].toMap().value("id").toString() == m_selectedId) {
            idx = i;
            break;
        }
    }
    const int next = (idx + 1) < list.size() ? idx + 1 : 0;
    selectRecording(list[next].toMap().value("id").toString());
}

void Backend::selectPreviousRecording() {
    const QVariantList list = recordings();
    if (list.isEmpty())
        return;
    int idx = -1;
    for (int i = 0; i < list.size(); ++i) {
        if (list[i].toMap().value("id").toString() == m_selectedId) {
            idx = i;
            break;
        }
    }
    const int prev = (idx > 0) ? idx - 1 : list.size() - 1;
    selectRecording(list[prev].toMap().value("id").toString());
}

bool Backend::renameRecording(const QString &id, const QString &newTitle) {
    const QString trimmed = newTitle.trimmed();
    const int idx = findIndexById(id);
    if (idx < 0 || trimmed.isEmpty())
        return false;
    m_recordings[idx].title = trimmed;
    if (!saveIndex()) {
        setError(tr("Could not save the new recording name."));
        return false;
    }
    emit recordingsChanged();
    if (m_selectedId == id)
        emit selectedChanged();
    return true;
}

bool Backend::setRecordingCategory(const QString &id, const QString &category) {
    const int idx = findIndexById(id);
    if (idx < 0)
        return false;
    const QString cat = category.trimmed().isEmpty() ? QString::fromLatin1(kDefaultCategory) : category.trimmed();
    if (!m_categories.contains(cat)) {
        m_categories.append(cat);
        emit categoriesChanged();
    }
    m_recordings[idx].category = cat;
    if (!saveIndex()) {
        setError(tr("Could not save the category change."));
        return false;
    }
    emit recordingsChanged();
    if (m_selectedId == id)
        emit selectedChanged();
    return true;
}

bool Backend::trashRecording(const QString &id) {
    const int idx = findIndexById(id);
    if (idx < 0 || m_recordings[idx].trashed)
        return false;
    ensureDirectories();
    const QString src = recordingFilePath(m_recordings[idx]);
    const QString dst = m_trashDir + "/" + m_recordings[idx].filename;
    if (QFileInfo::exists(src) && !moveOrCopyFile(src, dst)) {
        setError(tr("Could not move the recording to the trash."));
        return false;
    }
    m_recordings[idx].trashed = true;
    m_recordings[idx].trashedAt = QDateTime::currentDateTimeUtc().toString(Qt::ISODate);
    saveIndex();
    if (m_selectedId == id)
        m_selectedId.clear();
    emit recordingsChanged();
    emit selectedChanged();
    return true;
}

bool Backend::restoreRecording(const QString &id) {
    const int idx = findIndexById(id);
    if (idx < 0 || !m_recordings[idx].trashed)
        return false;
    ensureDirectories();
    const QString src = recordingFilePath(m_recordings[idx]);
    const QString dst = m_recordingsDir + "/" + m_recordings[idx].filename;
    if (QFileInfo::exists(src) && !moveOrCopyFile(src, dst)) {
        setError(tr("Could not restore the recording from the trash."));
        return false;
    }
    m_recordings[idx].trashed = false;
    m_recordings[idx].trashedAt.clear();
    saveIndex();
    if (m_selectedId == id)
        m_selectedId.clear();
    emit recordingsChanged();
    emit selectedChanged();
    return true;
}

bool Backend::deleteRecordingPermanently(const QString &id) {
    const int idx = findIndexById(id);
    if (idx < 0)
        return false;
    QFile::remove(recordingFilePath(m_recordings[idx]));
    m_recordings.removeAt(idx);
    saveIndex();
    if (m_selectedId == id)
        m_selectedId.clear();
    emit recordingsChanged();
    emit selectedChanged();
    return true;
}

void Backend::emptyTrash() {
    bool changed = false;
    for (int i = m_recordings.size() - 1; i >= 0; --i) {
        if (!m_recordings[i].trashed)
            continue;
        if (m_selectedId == m_recordings[i].id)
            m_selectedId.clear();
        QFile::remove(recordingFilePath(m_recordings[i]));
        m_recordings.removeAt(i);
        changed = true;
    }
    if (changed) {
        saveIndex();
        emit recordingsChanged();
        emit selectedChanged();
    }
}

void Backend::restoreAllTrash() {
    bool changed = false;
    ensureDirectories();
    for (Recording &rec : m_recordings) {
        if (!rec.trashed)
            continue;
        const QString src = recordingFilePath(rec);
        const QString dst = m_recordingsDir + "/" + rec.filename;
        if (!QFileInfo::exists(src) || moveOrCopyFile(src, dst)) {
            rec.trashed = false;
            rec.trashedAt.clear();
            changed = true;
        }
    }
    if (changed) {
        m_selectedId.clear();
        saveIndex();
        emit recordingsChanged();
        emit selectedChanged();
    }
}

bool Backend::addCategory(const QString &name) {
    const QString trimmed = name.trimmed();
    if (trimmed.isEmpty() || m_categories.contains(trimmed, Qt::CaseInsensitive))
        return false;
    m_categories.append(trimmed);
    saveIndex();
    emit categoriesChanged();
    return true;
}

bool Backend::renameCategory(const QString &oldName, const QString &newName) {
    const QString trimmed = newName.trimmed();
    if (isBuiltinCategory(oldName) || trimmed.isEmpty() || !m_categories.contains(oldName))
        return false;
    if (oldName.compare(trimmed, Qt::CaseInsensitive) != 0 && m_categories.contains(trimmed, Qt::CaseInsensitive))
        return false;
    const int idx = m_categories.indexOf(oldName);
    m_categories[idx] = trimmed;
    for (Recording &rec : m_recordings) {
        if (rec.category == oldName)
            rec.category = trimmed;
    }
    if (m_activeCategory == oldName) {
        m_activeCategory = trimmed;
        emit filterChanged();
    }
    saveIndex();
    emit categoriesChanged();
    emit recordingsChanged();
    emit selectedChanged();
    return true;
}

bool Backend::deleteCategory(const QString &name) {
    if (isBuiltinCategory(name) || !m_categories.contains(name))
        return false;
    m_categories.removeAll(name);
    for (Recording &rec : m_recordings) {
        if (rec.category == name)
            rec.category = QString::fromLatin1(kDefaultCategory);
    }
    if (m_activeCategory == name) {
        m_activeCategory.clear();
        emit filterChanged();
    }
    saveIndex();
    emit categoriesChanged();
    emit recordingsChanged();
    emit selectedChanged();
    return true;
}

QString Backend::addBookmark(const QString &recordingId, qint64 timeMs, const QString &note) {
    const int idx = findIndexById(recordingId);
    if (idx < 0)
        return {};
    Bookmark bm;
    bm.id = generateId();
    bm.timeMs = std::clamp<qint64>(timeMs, 0, std::max<qint64>(0, m_recordings[idx].durationMs));
    bm.note = note.trimmed();
    m_recordings[idx].bookmarks.append(bm);
    std::stable_sort(m_recordings[idx].bookmarks.begin(), m_recordings[idx].bookmarks.end(),
                     [](const Bookmark &a, const Bookmark &b) { return a.timeMs < b.timeMs; });
    saveIndex();
    emit recordingsChanged();
    if (m_selectedId == recordingId)
        emit selectedChanged();
    return bm.id;
}

bool Backend::updateBookmark(const QString &recordingId, const QString &bookmarkId, const QString &note) {
    const int idx = findIndexById(recordingId);
    if (idx < 0)
        return false;
    for (Bookmark &bm : m_recordings[idx].bookmarks) {
        if (bm.id == bookmarkId) {
            bm.note = note.trimmed();
            saveIndex();
            emit recordingsChanged();
            if (m_selectedId == recordingId)
                emit selectedChanged();
            return true;
        }
    }
    return false;
}

bool Backend::deleteBookmark(const QString &recordingId, const QString &bookmarkId) {
    const int idx = findIndexById(recordingId);
    if (idx < 0)
        return false;
    auto &list = m_recordings[idx].bookmarks;
    for (int i = 0; i < list.size(); ++i) {
        if (list[i].id == bookmarkId) {
            list.removeAt(i);
            saveIndex();
            emit recordingsChanged();
            if (m_selectedId == recordingId)
                emit selectedChanged();
            return true;
        }
    }
    return false;
}

void Backend::refreshAudioSources() {
    auto *proc = new QProcess(this);
    connect(proc, &QProcess::errorOccurred, proc, &QObject::deleteLater);
    connect(proc, qOverload<int, QProcess::ExitStatus>(&QProcess::finished), this,
            [this, proc](int exitCode, QProcess::ExitStatus status) {
                QVariantList sources;
                if (status == QProcess::NormalExit && exitCode == 0) {
                    const QString out = QString::fromUtf8(proc->readAllStandardOutput());
                    for (const QString &line : out.split('\n', Qt::SkipEmptyParts)) {
                        const QStringList cols = line.split('\t');
                        if (cols.size() < 2)
                            continue;
                        const QString name = cols[1].trimmed();
                        if (name.isEmpty())
                            continue;
                        const bool isMonitor = name.endsWith(".monitor");
                        QString label = name;
                        if (label.startsWith("alsa_input."))
                            label = label.mid(11);
                        else if (label.startsWith("alsa_output."))
                            label = label.mid(12);
                        label.replace('.', ' ');
                        label.replace('_', ' ');
                        QVariantMap item;
                        item["name"] = name;
                        item["label"] = label;
                        item["isMonitor"] = isMonitor;
                        sources.append(item);
                    }
                }
                m_audioSources = sources;
                emit audioSourcesChanged();
                proc->deleteLater();
            });
    proc->start(m_pactlCmd, {"list", "short", "sources"});
}

void Backend::extractPeaksAsync(const QString &filePath, bool stereo,
                                std::function<void(QVector<double>, QVector<double>)> done) {
    const int channels = stereo ? 2 : 1;
    auto *proc = new QProcess(this);
    connect(proc, &QProcess::errorOccurred, this, [proc, done](QProcess::ProcessError) {
        done({}, {});
        proc->deleteLater();
    });
    connect(proc, qOverload<int, QProcess::ExitStatus>(&QProcess::finished), this,
            [proc, channels, done](int exitCode, QProcess::ExitStatus status) {
                QVector<double> pL, pR;
                if (status == QProcess::NormalExit && exitCode == 0) {
                    const QByteArray raw = proc->readAllStandardOutput();
                    const int frameBytes = channels * static_cast<int>(sizeof(int16_t));
                    const qint64 frames = raw.size() / frameBytes;
                    if (frames > 0) {
                        const auto *samples = reinterpret_cast<const int16_t *>(raw.constData());
                        const qint64 binFrames = std::max<qint64>(1, frames / kPeakBins);
                        for (qint64 offset = 0; offset < frames; offset += binFrames) {
                            const qint64 count = std::min(binFrames, frames - offset);
                            double sumL = 0.0, sumR = 0.0;
                            for (qint64 i = 0; i < count; ++i) {
                                const double l = static_cast<double>(samples[(offset + i) * channels]);
                                sumL += l * l;
                                if (channels >= 2) {
                                    const double r = static_cast<double>(samples[(offset + i) * channels + 1]);
                                    sumR += r * r;
                                }
                            }
                            pL.append(rmsToNormalized(sumL, count));
                            if (channels >= 2)
                                pR.append(rmsToNormalized(sumR, count));
                        }
                    }
                }
                done(downsamplePeaks(pL, kPeakBins), downsamplePeaks(pR, kPeakBins));
                proc->deleteLater();
            });
    proc->start(m_ffmpegCmd, {"-hide_banner", "-loglevel", "error", "-i", filePath,
                              "-ar", "4000", "-ac", QString::number(channels), "-f", "s16le", "-"});
}

void Backend::importFile(const QString &filePath) {
    const QFileInfo info(filePath);
    if (!info.exists() || !info.isFile()) {
        setError(tr("The selected audio file could not be found."));
        return;
    }
    clearError();
    ensureDirectories();

    const QString title = info.completeBaseName().isEmpty() ? suggestedTitle() : info.completeBaseName();
    const QString ext = info.suffix().isEmpty() ? QStringLiteral("m4a") : info.suffix().toLower();
    const QString filename = uniqueFilename(m_recordingsDir, title, ext);
    const QString dstPath = m_recordingsDir + "/" + filename;

    if (!copyFileAtomic(info.absoluteFilePath(), dstPath)) {
        setError(tr("Could not copy the audio file into VoiceNote."));
        return;
    }

    beginBusy("importing");
    auto locker = std::make_shared<QEventLoopLocker>();
    auto *probe = new QProcess(this);
    connect(probe, &QProcess::errorOccurred, this, [this, probe, dstPath, locker](QProcess::ProcessError) {
        QFile::remove(dstPath);
        setError(tr("Could not inspect the audio file with ffprobe."));
        endBusy();
        probe->deleteLater();
        Q_UNUSED(locker);
    });
    connect(probe, qOverload<int, QProcess::ExitStatus>(&QProcess::finished), this,
            [this, probe, dstPath, filename, title, locker](int, QProcess::ExitStatus) {
                const QString out = QString::fromUtf8(probe->readAllStandardOutput()).trimmed();
                const qint64 durationMs = static_cast<qint64>(std::max(0.0, out.toDouble()) * 1000.0);
                probe->deleteLater();

                extractPeaksAsync(dstPath, false, [this, dstPath, filename, title, durationMs, locker](QVector<double> pL, QVector<double>) {
                    Recording rec;
                    rec.id = generateId();
                    rec.title = title;
                    rec.filename = filename;
                    rec.category = QString::fromLatin1(kDefaultCategory);
                    rec.mode = "standard";
                    rec.durationMs = durationMs;
                    rec.sizeBytes = QFileInfo(dstPath).size();
                    rec.createdAt = QDateTime::currentDateTimeUtc().toString(Qt::ISODate);
                    rec.quality = dstPath.endsWith(".wav") ? QStringLiteral("lossless") : QStringLiteral("medium");
                    rec.peaks = pL;

                    m_recordings.prepend(rec);
                    saveIndex();
                    m_viewingTrash = false;
                    m_selectedId = rec.id;
                    emit filterChanged();
                    emit recordingsChanged();
                    emit selectedChanged();
                    endBusy();
                    Q_UNUSED(locker);
                });
            });
    probe->start(m_ffprobeCmd, {"-v", "error", "-show_entries", "format=duration",
                                "-of", "default=noprint_wrappers=1:nokey=1", dstPath});
}

void Backend::exportToDownloads(const QString &id) {
    const int idx = findIndexById(id);
    if (idx < 0)
        return;
    const Recording &rec = m_recordings[idx];
    const QString src = recordingFilePath(rec);
    if (!QFileInfo::exists(src)) {
        setError(tr("The recording file is missing from disk."));
        return;
    }
    QString downloads = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
    if (downloads.isEmpty())
        downloads = QDir::homePath();
    QDir().mkpath(downloads);

    const QString ext = QFileInfo(rec.filename).suffix().isEmpty() ? QStringLiteral("m4a") : QFileInfo(rec.filename).suffix();
    const QString dstName = uniqueFilename(downloads, rec.title, ext);
    const QString dst = downloads + "/" + dstName;
    if (!copyFileAtomic(src, dst)) {
        setError(tr("Could not export a copy to %1.").arg(downloads));
        return;
    }
    setNotice(tr("Exported copy to %1").arg(dst));
}

void Backend::runFfmpegEdit(const QString &id, const QStringList &args, const QString &outExt,
                            const QString &outTempPath, bool overwrite, const QString &newTitle,
                            std::function<qint64(qint64)> adjustDuration,
                            std::function<QVector<Bookmark>(const QVector<Bookmark> &)> adjustBookmarks) {
    const int idx = findIndexById(id);
    if (idx < 0)
        return;
    clearError();
    beginBusy("editing");
    auto locker = std::make_shared<QEventLoopLocker>();
    auto *proc = new QProcess(this);
    const bool isStereo = m_recordings[idx].mode == "interview" || !m_recordings[idx].peaksRight.isEmpty();

    connect(proc, &QProcess::errorOccurred, this, [this, proc, outTempPath, locker](QProcess::ProcessError err) {
        if (err != QProcess::FailedToStart)
            return;
        QFile::remove(outTempPath);
        setError(tr("Could not start ffmpeg to edit the recording."));
        endBusy();
        proc->deleteLater();
        Q_UNUSED(locker);
    });
    connect(proc, qOverload<int, QProcess::ExitStatus>(&QProcess::finished), this,
            [this, proc, id, outExt, outTempPath, overwrite, newTitle, isStereo, adjustDuration, adjustBookmarks,
             locker](int exitCode, QProcess::ExitStatus status) {
                const QString errText = QString::fromUtf8(proc->readAllStandardError()).trimmed();
                proc->deleteLater();
                if (status != QProcess::NormalExit || exitCode != 0 || !QFileInfo::exists(outTempPath)) {
                    QFile::remove(outTempPath);
                    setError(errText.isEmpty() ? tr("Editing the recording failed.") : errText);
                    endBusy();
                    Q_UNUSED(locker);
                    return;
                }

                extractPeaksAsync(outTempPath, isStereo,
                                  [this, id, outExt, outTempPath, overwrite, newTitle, adjustDuration, adjustBookmarks,
                                   locker](QVector<double> pL, QVector<double> pR) {
                                      const int currentIdx = findIndexById(id);
                                      if (currentIdx < 0) {
                                          QFile::remove(outTempPath);
                                          endBusy();
                                          Q_UNUSED(locker);
                                          return;
                                      }
                                      if (overwrite) {
                                          Recording &rec = m_recordings[currentIdx];
                                          const QString targetPath = recordingFilePath(rec);
                                          if (!moveOrCopyFile(outTempPath, targetPath)) {
                                              QFile::remove(outTempPath);
                                              setError(tr("Could not replace the recording file."));
                                              endBusy();
                                              Q_UNUSED(locker);
                                              return;
                                          }
                                          rec.durationMs = adjustDuration(rec.durationMs);
                                          rec.sizeBytes = QFileInfo(targetPath).size();
                                          rec.bookmarks = adjustBookmarks(rec.bookmarks);
                                          if (!pL.isEmpty())
                                              rec.peaks = pL;
                                          if (!pR.isEmpty())
                                              rec.peaksRight = pR;
                                          saveIndex();
                                          emit recordingsChanged();
                                          emit selectedChanged();
                                          emit editFinished(rec.id);
                                      } else {
                                          const Recording orig = m_recordings[currentIdx];
                                          const QString copyTitle =
                                              newTitle.trimmed().isEmpty() ? tr("%1 (edited)").arg(orig.title) : newTitle.trimmed();
                                          const QString copyFilename = uniqueFilename(m_recordingsDir, copyTitle, outExt);
                                          const QString copyPath = m_recordingsDir + "/" + copyFilename;
                                          if (!moveOrCopyFile(outTempPath, copyPath)) {
                                              QFile::remove(outTempPath);
                                              setError(tr("Could not save the edited copy."));
                                              endBusy();
                                              Q_UNUSED(locker);
                                              return;
                                          }
                                          Recording copy = orig;
                                          copy.id = generateId();
                                          copy.title = copyTitle;
                                          copy.filename = copyFilename;
                                          copy.durationMs = adjustDuration(orig.durationMs);
                                          copy.sizeBytes = QFileInfo(copyPath).size();
                                          copy.createdAt = QDateTime::currentDateTimeUtc().toString(Qt::ISODate);
                                          copy.bookmarks = adjustBookmarks(orig.bookmarks);
                                          if (!pL.isEmpty())
                                              copy.peaks = pL;
                                          if (!pR.isEmpty())
                                              copy.peaksRight = pR;
                                          copy.trashed = false;
                                          copy.trashedAt.clear();
                                          m_recordings.prepend(copy);
                                          saveIndex();
                                          m_selectedId = copy.id;
                                          emit recordingsChanged();
                                          emit selectedChanged();
                                          emit editFinished(copy.id);
                                      }
                                      endBusy();
                                      Q_UNUSED(locker);
                                  });
            });
    proc->start(m_ffmpegCmd, args);
}

void Backend::trimRecording(const QString &id, qint64 startMs, qint64 endMs, bool overwrite, const QString &newTitle) {
    const int idx = findIndexById(id);
    if (idx < 0)
        return;
    const Recording &rec = m_recordings[idx];
    const qint64 s = std::clamp<qint64>(startMs, 0, rec.durationMs);
    const qint64 e = std::clamp<qint64>(endMs, 0, rec.durationMs);
    if (e - s < 200) {
        setError(tr("Select at least a short section to keep."));
        return;
    }
    ensureDirectories();
    const QString ext = QFileInfo(rec.filename).suffix().isEmpty() ? extensionForQuality(rec.quality)
                                                                   : QFileInfo(rec.filename).suffix();
    const QString tempOut = m_tmpDir + "/edit-" + generateId() + "." + ext;
    QStringList args = {
        "-y", "-hide_banner", "-loglevel", "error",
        "-i", recordingFilePath(rec),
        "-ss", formatSecondsForFfmpeg(s),
        "-to", formatSecondsForFfmpeg(e)
    };
    args << encodeArgsForQuality(rec.quality) << tempOut;

    runFfmpegEdit(
        id, args, ext, tempOut, overwrite, newTitle,
        [s, e](qint64) { return e - s; },
        [s, e](const QVector<Bookmark> &bms) {
            QVector<Bookmark> out;
            for (Bookmark bm : bms) {
                if (bm.timeMs >= s && bm.timeMs <= e) {
                    bm.timeMs -= s;
                    out.append(bm);
                }
            }
            return out;
        });
}

void Backend::deleteSection(const QString &id, qint64 startMs, qint64 endMs, bool overwrite, const QString &newTitle) {
    const int idx = findIndexById(id);
    if (idx < 0)
        return;
    const Recording &rec = m_recordings[idx];
    const qint64 s = std::clamp<qint64>(startMs, 0, rec.durationMs);
    const qint64 e = std::clamp<qint64>(endMs, 0, rec.durationMs);
    const qint64 removed = e - s;
    if (removed < 200 || rec.durationMs - removed < 200) {
        setError(tr("Choose a section shorter than the full recording to remove."));
        return;
    }
    ensureDirectories();
    const QString ext = QFileInfo(rec.filename).suffix().isEmpty() ? extensionForQuality(rec.quality)
                                                                   : QFileInfo(rec.filename).suffix();
    const QString tempOut = m_tmpDir + "/edit-" + generateId() + "." + ext;

    QStringList args = {"-y", "-hide_banner", "-loglevel", "error", "-i", recordingFilePath(rec)};
    if (s <= 50) {
        args << "-ss" << formatSecondsForFfmpeg(e);
    } else if (e >= rec.durationMs - 50) {
        args << "-to" << formatSecondsForFfmpeg(s);
    } else {
        const QString filter = QString("[0:a]atrim=end=%1,asetpts=PTS-STARTPTS[a0];"
                                       "[0:a]atrim=start=%2,asetpts=PTS-STARTPTS[a1];"
                                       "[a0][a1]concat=n=2:v=0:a=1[out]")
                                   .arg(formatSecondsForFfmpeg(s), formatSecondsForFfmpeg(e));
        args << "-filter_complex" << filter << "-map" << "[out]";
    }
    args << encodeArgsForQuality(rec.quality) << tempOut;

    runFfmpegEdit(
        id, args, ext, tempOut, overwrite, newTitle,
        [removed](qint64 dur) { return std::max<qint64>(0, dur - removed); },
        [s, e, removed](const QVector<Bookmark> &bms) {
            QVector<Bookmark> out;
            for (Bookmark bm : bms) {
                if (bm.timeMs < s)
                    out.append(bm);
                else if (bm.timeMs > e) {
                    bm.timeMs -= removed;
                    out.append(bm);
                }
            }
            return out;
        });
}

void Backend::reduceNoise(const QString &id, bool overwrite, const QString &newTitle) {
    const int idx = findIndexById(id);
    if (idx < 0)
        return;
    const Recording &rec = m_recordings[idx];
    ensureDirectories();
    const QString ext = QFileInfo(rec.filename).suffix().isEmpty() ? extensionForQuality(rec.quality)
                                                                   : QFileInfo(rec.filename).suffix();
    const QString tempOut = m_tmpDir + "/edit-" + generateId() + "." + ext;
    const QString defaultTitle = newTitle.trimmed().isEmpty() ? tr("%1 (cleaned)").arg(rec.title) : newTitle.trimmed();

    QStringList args = {
        "-y", "-hide_banner", "-loglevel", "error",
        "-i", recordingFilePath(rec),
        "-af", "highpass=f=80,afftdn=nf=-25"
    };
    args << encodeArgsForQuality(rec.quality) << tempOut;

    runFfmpegEdit(
        id, args, ext, tempOut, overwrite, defaultTitle,
        [](qint64 dur) { return dur; },
        [](const QVector<Bookmark> &bms) { return bms; });
}

void Backend::transcribeRecording(const QString &id) {
    const int idx = findIndexById(id);
    if (idx < 0 || m_transcribing)
        return;
    const QString filePath = recordingFilePath(m_recordings[idx]);
    if (!QFileInfo::exists(filePath)) {
        setError(tr("The recording file is missing from disk."));
        return;
    }
    clearError();
    m_transcribing = true;
    beginBusy("transcribing");

    auto locker = std::make_shared<QEventLoopLocker>();
    auto *proc = new QProcess(this);
    connect(proc, &QProcess::errorOccurred, this, [this, proc, locker](QProcess::ProcessError err) {
        if (err != QProcess::FailedToStart)
            return;
        m_transcribing = false;
        setError(tr("Superwhisper is not installed or could not be started."));
        endBusy();
        proc->deleteLater();
        Q_UNUSED(locker);
    });
    connect(proc, qOverload<int, QProcess::ExitStatus>(&QProcess::finished), this,
            [this, proc, id, locker](int exitCode, QProcess::ExitStatus status) {
                const QString stdoutText = QString::fromUtf8(proc->readAllStandardOutput()).trimmed();
                const QString stderrText = QString::fromUtf8(proc->readAllStandardError()).trimmed();
                m_transcribing = false;
                if (status != QProcess::NormalExit || exitCode != 0) {
                    setError(stderrText.isEmpty() ? tr("Transcription failed.") : stderrText);
                } else {
                    const int currentIdx = findIndexById(id);
                    if (currentIdx >= 0) {
                        m_recordings[currentIdx].transcript = stdoutText;
                        saveIndex();
                        emit recordingsChanged();
                        if (m_selectedId == id)
                            emit selectedChanged();
                        emit transcriptionFinished(id);
                    }
                }
                endBusy();
                proc->deleteLater();
                Q_UNUSED(locker);
            });
    proc->start(m_superwhisperCmd, {"transcribe", filePath});
}

bool Backend::updateTranscript(const QString &id, const QString &text) {
    const int idx = findIndexById(id);
    if (idx < 0)
        return false;
    m_recordings[idx].transcript = text;
    if (!saveIndex()) {
        setError(tr("Could not save the transcript."));
        return false;
    }
    emit recordingsChanged();
    if (m_selectedId == id)
        emit selectedChanged();
    return true;
}

qint64 Backend::nextNonSilentPosition(const QString &id, qint64 currentMs, double threshold) const {
    const int idx = findIndexById(id);
    if (idx < 0)
        return -1;
    const Recording &rec = m_recordings[idx];
    if (rec.peaks.isEmpty() || rec.durationMs <= 0)
        return -1;

    const int n = static_cast<int>(rec.peaks.size());
    const int curBin = std::clamp(static_cast<int>((static_cast<double>(currentMs) / rec.durationMs) * n), 0, n - 1);
    auto binLevel = [&](int i) {
        double v = rec.peaks[i];
        if (i < rec.peaksRight.size())
            v = std::max(v, rec.peaksRight[i]);
        return v;
    };

    if (binLevel(curBin) >= threshold)
        return -1;

    // Require at least 2 consecutive silent bins before jumping so natural
    // brief pauses between words are preserved.
    int runEnd = curBin;
    while (runEnd < n && binLevel(runEnd) < threshold)
        ++runEnd;
    if (runEnd - curBin < 2)
        return -1;
    if (runEnd >= n)
        return rec.durationMs;
    return static_cast<qint64>((static_cast<double>(runEnd) / n) * rec.durationMs);
}

QString Backend::formatDuration(qint64 ms, bool withTenths) const {
    const qint64 clamped = std::max<qint64>(0, ms);
    const qint64 totalSeconds = clamped / 1000;
    const qint64 hours = totalSeconds / 3600;
    const qint64 minutes = (totalSeconds % 3600) / 60;
    const qint64 seconds = totalSeconds % 60;
    const qint64 tenths = (clamped % 1000) / 100;

    if (hours > 0) {
        if (withTenths)
            return QString("%1:%2:%3.%4")
                .arg(hours)
                .arg(minutes, 2, 10, QLatin1Char('0'))
                .arg(seconds, 2, 10, QLatin1Char('0'))
                .arg(tenths);
        return QString("%1:%2:%3")
            .arg(hours)
            .arg(minutes, 2, 10, QLatin1Char('0'))
            .arg(seconds, 2, 10, QLatin1Char('0'));
    }
    if (withTenths)
        return QString("%1:%2.%3")
            .arg(minutes, 2, 10, QLatin1Char('0'))
            .arg(seconds, 2, 10, QLatin1Char('0'))
            .arg(tenths);
    return QString("%1:%2")
        .arg(minutes, 2, 10, QLatin1Char('0'))
        .arg(seconds, 2, 10, QLatin1Char('0'));
}

QString Backend::formatFileSize(qint64 bytes) const {
    if (bytes < 1024)
        return tr("%1 B").arg(bytes);
    if (bytes < 1024 * 1024)
        return tr("%1 KB").arg(QLocale().toString(static_cast<double>(bytes) / 1024.0, 'f', 1));
    return tr("%1 MB").arg(QLocale().toString(static_cast<double>(bytes) / (1024.0 * 1024.0), 'f', 1));
}
