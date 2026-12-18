#pragma once

#include <QEventLoopLocker>
#include <QFile>
#include <QJsonArray>
#include <QObject>
#include <QProcess>
#include <QString>
#include <QStringList>
#include <QVariantList>
#include <QVariantMap>

#include <functional>
#include <memory>

// Owns VoiceNote's library, recording pipeline, async ffmpeg editing, and
// Superwhisper transcription. Everything shown in QML is exposed as a
// Q_PROPERTY with a NOTIFY signal so bindings never go stale.
class Backend : public QObject {
    Q_OBJECT

    // Library state.
    Q_PROPERTY(QVariantList recordings READ recordings NOTIFY recordingsChanged)
    Q_PROPERTY(QStringList categories READ categories NOTIFY categoriesChanged)
    Q_PROPERTY(QString selectedId READ selectedId NOTIFY selectedChanged)
    Q_PROPERTY(QVariantMap selectedRecording READ selectedRecording NOTIFY selectedChanged)
    Q_PROPERTY(bool hasSelection READ hasSelection NOTIFY selectedChanged)
    Q_PROPERTY(bool viewingTrash READ viewingTrash WRITE setViewingTrash NOTIFY filterChanged)
    Q_PROPERTY(QString activeCategory READ activeCategory WRITE setActiveCategory NOTIFY filterChanged)
    Q_PROPERTY(QString searchQuery READ searchQuery WRITE setSearchQuery NOTIFY filterChanged)
    Q_PROPERTY(QString sortBy READ sortBy WRITE setSortBy NOTIFY filterChanged)
    Q_PROPERTY(int activeCount READ activeCount NOTIFY recordingsChanged)
    Q_PROPERTY(int trashCount READ trashCount NOTIFY recordingsChanged)

    // Recorder state.
    Q_PROPERTY(QString recorderState READ recorderState NOTIFY recorderChanged)
    Q_PROPERTY(QString recordingMode READ recordingMode WRITE setRecordingMode NOTIFY recorderChanged)
    Q_PROPERTY(qint64 recordingElapsedMs READ recordingElapsedMs NOTIFY recorderProgressChanged)
    Q_PROPERTY(QVariantList livePeaks READ livePeaks NOTIFY recorderProgressChanged)
    Q_PROPERTY(QVariantList livePeaksRight READ livePeaksRight NOTIFY recorderProgressChanged)
    Q_PROPERTY(QVariantList draftBookmarks READ draftBookmarks NOTIFY recorderChanged)
    Q_PROPERTY(QString suggestedTitle READ suggestedTitle NOTIFY recordingsChanged)
    Q_PROPERTY(bool hasUnsavedRecording READ hasUnsavedRecording NOTIFY recorderChanged)

    // Settings.
    Q_PROPERTY(QString quality READ quality WRITE setQuality NOTIFY settingsChanged)
    Q_PROPERTY(bool stereo READ stereo WRITE setStereo NOTIFY settingsChanged)
    Q_PROPERTY(bool playContinuously READ playContinuously WRITE setPlayContinuously NOTIFY settingsChanged)
    Q_PROPERTY(QString inputDevice READ inputDevice WRITE setInputDevice NOTIFY settingsChanged)
    Q_PROPERTY(QString secondaryInputDevice READ secondaryInputDevice WRITE setSecondaryInputDevice NOTIFY settingsChanged)
    Q_PROPERTY(QVariantList audioSources READ audioSources NOTIFY audioSourcesChanged)
    Q_PROPERTY(QString storagePath READ storagePath CONSTANT)

    // Async activity and errors (translated in QML via busyKind so language
    // switches update live without restarting).
    Q_PROPERTY(bool busy READ busy NOTIFY statusChanged)
    Q_PROPERTY(QString busyKind READ busyKind NOTIFY statusChanged)
    Q_PROPERTY(bool transcribing READ transcribing NOTIFY statusChanged)
    Q_PROPERTY(QString statusError READ statusError NOTIFY statusChanged)
    Q_PROPERTY(QString statusNotice READ statusNotice NOTIFY statusChanged)

public:
    explicit Backend(const QString &dataDir = {}, QObject *parent = nullptr);
    ~Backend() override;

    // Tests override external tools so no microphone or network is touched.
    void setCommandOverrides(const QString &parecord, const QString &ffmpeg, const QString &ffprobe,
                             const QString &superwhisper, const QString &pactl = {});

    QVariantList recordings() const;
    QStringList categories() const { return m_categories; }
    QString selectedId() const { return m_selectedId; }
    QVariantMap selectedRecording() const;
    bool hasSelection() const { return !m_selectedId.isEmpty() && findIndexById(m_selectedId) >= 0; }
    bool viewingTrash() const { return m_viewingTrash; }
    void setViewingTrash(bool viewing);
    QString activeCategory() const { return m_activeCategory; }
    void setActiveCategory(const QString &category);
    QString searchQuery() const { return m_searchQuery; }
    void setSearchQuery(const QString &query);
    QString sortBy() const { return m_sortBy; }
    void setSortBy(const QString &sortBy);
    int activeCount() const;
    int trashCount() const;

    QString recorderState() const { return m_recorderState; }
    QString recordingMode() const { return m_recordingMode; }
    void setRecordingMode(const QString &mode);
    qint64 recordingElapsedMs() const { return m_recordingElapsedMs; }
    QVariantList livePeaks() const { return m_livePeaks; }
    QVariantList livePeaksRight() const { return m_livePeaksRight; }
    QVariantList draftBookmarks() const { return m_draftBookmarks; }
    QString suggestedTitle() const;
    bool hasUnsavedRecording() const { return m_recorderState == "recording" || m_recorderState == "paused"; }

    QString quality() const { return m_quality; }
    void setQuality(const QString &quality);
    bool stereo() const { return m_stereo; }
    void setStereo(bool stereo);
    bool playContinuously() const { return m_playContinuously; }
    void setPlayContinuously(bool enabled);
    QString inputDevice() const { return m_inputDevice; }
    void setInputDevice(const QString &device);
    QString secondaryInputDevice() const { return m_secondaryInputDevice; }
    void setSecondaryInputDevice(const QString &device);
    QVariantList audioSources() const { return m_audioSources; }
    QString storagePath() const { return m_recordingsDir; }

    bool busy() const { return m_busyCount > 0; }
    QString busyKind() const { return m_busyKind; }
    bool transcribing() const { return m_transcribing; }
    QString statusError() const { return m_statusError; }
    QString statusNotice() const { return m_statusNotice; }

    // Recording lifecycle.
    Q_INVOKABLE void startRecording();
    Q_INVOKABLE void pauseRecording();
    Q_INVOKABLE void resumeRecording();
    Q_INVOKABLE void cancelRecording();
    Q_INVOKABLE void saveRecording(const QString &title, const QString &category = {});
    Q_INVOKABLE void addDraftBookmark(const QString &note = {});

    // Library operations.
    Q_INVOKABLE void selectRecording(const QString &id);
    Q_INVOKABLE void clearSelection();
    Q_INVOKABLE void selectNextRecording();
    Q_INVOKABLE void selectPreviousRecording();
    Q_INVOKABLE bool renameRecording(const QString &id, const QString &newTitle);
    Q_INVOKABLE bool setRecordingCategory(const QString &id, const QString &category);
    Q_INVOKABLE bool trashRecording(const QString &id);
    Q_INVOKABLE bool restoreRecording(const QString &id);
    Q_INVOKABLE bool deleteRecordingPermanently(const QString &id);
    Q_INVOKABLE void emptyTrash();
    Q_INVOKABLE void restoreAllTrash();
    Q_INVOKABLE void refreshAudioSources();
    Q_INVOKABLE void importFile(const QString &filePath);
    Q_INVOKABLE void exportToDownloads(const QString &id);

    // Categories.
    Q_INVOKABLE bool addCategory(const QString &name);
    Q_INVOKABLE bool renameCategory(const QString &oldName, const QString &newName);
    Q_INVOKABLE bool deleteCategory(const QString &name);

    // Bookmarks.
    Q_INVOKABLE QString addBookmark(const QString &recordingId, qint64 timeMs, const QString &note = {});
    Q_INVOKABLE bool updateBookmark(const QString &recordingId, const QString &bookmarkId, const QString &note);
    Q_INVOKABLE bool deleteBookmark(const QString &recordingId, const QString &bookmarkId);

    // Async audio editing (ffmpeg).
    Q_INVOKABLE void trimRecording(const QString &id, qint64 startMs, qint64 endMs, bool overwrite,
                                   const QString &newTitle = {});
    Q_INVOKABLE void deleteSection(const QString &id, qint64 startMs, qint64 endMs, bool overwrite,
                                   const QString &newTitle = {});
    Q_INVOKABLE void reduceNoise(const QString &id, bool overwrite, const QString &newTitle = {});

    // Transcription (Superwhisper CLI).
    Q_INVOKABLE void transcribeRecording(const QString &id);
    Q_INVOKABLE bool updateTranscript(const QString &id, const QString &text);

    // Playback helper: returns the next position (ms) with peak >= threshold
    // when currentMs sits inside a silent run, or -1 if already audible or done.
    Q_INVOKABLE qint64 nextNonSilentPosition(const QString &id, qint64 currentMs, double threshold = 0.04) const;

    // Formatting helpers safe to call from QML bindings.
    Q_INVOKABLE QString formatDuration(qint64 ms, bool withTenths = false) const;
    Q_INVOKABLE QString formatFileSize(qint64 bytes) const;
    Q_INVOKABLE void clearError();
    Q_INVOKABLE void clearNotice();

signals:
    void recordingsChanged();
    void categoriesChanged();
    void selectedChanged();
    void filterChanged();
    void recorderChanged();
    void recorderProgressChanged();
    void settingsChanged();
    void audioSourcesChanged();
    void statusChanged();
    void recordingSaved(const QString &id);
    void editFinished(const QString &id);
    void transcriptionFinished(const QString &id);

private:
    struct Bookmark {
        QString id;
        qint64 timeMs = 0;
        QString note;
    };

    struct Recording {
        QString id;
        QString title;
        QString filename;
        QString category;
        QString mode; // "standard" or "interview"
        qint64 durationMs = 0;
        qint64 sizeBytes = 0;
        QString createdAt; // ISO-8601 UTC
        QString quality;
        QVector<double> peaks;
        QVector<double> peaksRight;
        QVector<Bookmark> bookmarks;
        QString transcript;
        bool trashed = false;
        QString trashedAt;
    };

    static constexpr int kSampleRate = 48000;
    static constexpr int kPeakBins = 220;
    static constexpr int kTrashRetentionDays = 30;
    static constexpr int kMaxLivePeaks = 600;

    int findIndexById(const QString &id) const;
    QString recordingFilePath(const Recording &rec) const;
    QVariantMap toVariantMap(const Recording &rec) const;
    QString uniqueFilename(const QString &directory, const QString &baseName, const QString &extension) const;
    QString sanitizedSlug(const QString &text) const;
    QString extensionForQuality(const QString &quality) const;
    QStringList encodeArgsForQuality(const QString &quality) const;
    int activeChannelCount() const;
    void ensureDirectories() const;
    void loadIndex();
    bool saveIndex() const;
    void loadSettings();
    bool saveSettings() const;
    void purgeExpiredTrash();
    void launchCaptureProcess();
    void stopCaptureProcess();
    void consumeCaptureBytes();
    void resetDraft();
    void beginBusy(const QString &kind);
    void endBusy();
    void setError(const QString &message);
    void setNotice(const QString &message);
    static QVector<double> downsamplePeaks(const QVector<double> &input, int targetBins);
    static QVector<double> parseDoubleList(const QJsonArray &array);
    static QJsonArray toJsonArray(const QVector<double> &values);
    static QString generateId();
    void extractPeaksAsync(const QString &filePath, bool stereo,
                           std::function<void(QVector<double>, QVector<double>)> done);
    void runFfmpegEdit(const QString &id, const QStringList &argsBuilder, const QString &outExt,
                       const QString &outTempPath, bool overwrite, const QString &newTitle,
                       std::function<qint64(qint64)> adjustDuration,
                       std::function<QVector<Bookmark>(const QVector<Bookmark> &)> adjustBookmarks);

    QString m_dataDir;
    QString m_recordingsDir;
    QString m_trashDir;
    QString m_tmpDir;
    QString m_indexPath;
    QString m_settingsPath;

    // External commands (overridable by tests).
    QString m_parecordCmd = "parecord";
    QString m_ffmpegCmd = "ffmpeg";
    QString m_ffprobeCmd = "ffprobe";
    QString m_superwhisperCmd = "superwhisper";
    QString m_pactlCmd = "pactl";

    QVector<Recording> m_recordings;
    QStringList m_categories;
    QString m_selectedId;
    bool m_viewingTrash = false;
    QString m_activeCategory;
    QString m_searchQuery;
    QString m_sortBy = "date_desc";

    // Recording draft state.
    QString m_recorderState = "idle";
    QString m_recordingMode = "standard";
    int m_draftChannels = 1;
    qint64 m_recordingElapsedMs = 0;
    qint64 m_totalDraftFrames = 0;
    QByteArray m_pcmRemainder;
    qint64 m_windowFrames = 0;
    double m_windowSumSqL = 0.0;
    double m_windowSumSqR = 0.0;
    QVector<double> m_fullPeaksL;
    QVector<double> m_fullPeaksR;
    QVariantList m_livePeaks;
    QVariantList m_livePeaksRight;
    QVariantList m_draftBookmarks;
    QString m_draftPcmPath;
    QFile m_draftFile;
    QProcess *m_captureProcess = nullptr;
    bool m_stoppingCapture = false;

    // Settings.
    QString m_quality = "medium";
    bool m_stereo = false;
    bool m_playContinuously = false;
    QString m_inputDevice;
    QString m_secondaryInputDevice;
    QVariantList m_audioSources;

    // Status.
    int m_busyCount = 0;
    QString m_busyKind;
    bool m_transcribing = false;
    QString m_statusError;
    QString m_statusNotice;
};
