#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalServer>
#include <QLocalSocket>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QtTest>

#include "backend.h"
#include "theme.h"
#include "translator.h"

namespace {

bool write(const QString &path, const QByteArray &contents) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(contents) == contents.size();
}

QString writeScript(const QString &path, const QByteArray &body) {
    write(path, body);
    QFile::setPermissions(path, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    return path;
}

int lines(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll().count('\n') : 0;
}

QQuickItem *item(QQuickItem *from, const QString &name) {
    for (auto *child : from->childItems()) {
        if (child->objectName() == name)
            return child;
        if (auto *found = item(child, name))
            return found;
    }
    return nullptr;
}

QString fakeHyprctl(const QString &directory) {
    return writeScript(directory + "/hyprctl",
                       "#!/bin/bash\necho >> '" + directory.toUtf8() + "/calls'\ncat '" + directory.toUtf8()
                           + "/response.json'\n");
}

QJsonObject readCatalog(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(file.readAll()).object() : QJsonObject();
}

QStringList placeholders(const QString &text) {
    static const QRegularExpression placeholder("%L?(?:[1-9][0-9]?|n)");
    QStringList found;
    for (auto it = placeholder.globalMatch(text); it.hasNext();)
        found << it.next().captured();
    found.sort();
    return found;
}

QMap<QString, bool> translatables(const QString &folder, QStringList *problems) {
    QMap<QString, bool> found;
    for (const QFileInfo &info : QDir(folder).entryInfoList({"*.qml", "*.js", "*.cpp", "*.h"}, QDir::Files)) {
        QFile file(info.filePath());
        if (!file.open(QIODevice::ReadOnly))
            continue;
        const QString code = QString::fromUtf8(file.readAll());
        qsizetype i = 0;
        auto literal = [&](QString *text) {
            const QChar quote = code[i++];
            for (; i < code.size() && code[i] != quote; ++i) {
                if (code[i] == '\\' && i + 1 < code.size()) {
                    const QChar escaped = code[++i];
                    const int digits = escaped == 'u' ? 4 : escaped == 'x' ? 2 : 0;
                    bool hex = false;
                    const ushort unit = code.mid(i + 1, digits).toUShort(&hex, 16);
                    if (digits && hex) {
                        *text += QChar(unit);
                        i += digits;
                    } else {
                        *text += escaped == 'n' ? QChar('\n') : escaped == 't' ? QChar('\t') : escaped;
                    }
                } else {
                    *text += code[i];
                }
            }
            ++i;
        };
        auto skipSpace = [&] {
            while (i < code.size() && code[i].isSpace())
                ++i;
        };
        while (i < code.size()) {
            const QChar c = code[i];
            if (code.mid(i, 2) == "//") {
                i = code.indexOf('\n', i);
                if (i < 0)
                    break;
            } else if (code.mid(i, 2) == "/*") {
                i = code.indexOf("*/", i + 2);
                if (i < 0)
                    break;
                i += 2;
            } else if (c == '"' || c == '\'') {
                QString skipped;
                literal(&skipped);
            } else if (c.isLetter() || c == '_') {
                const qsizetype start = i;
                while (i < code.size() && (code[i].isLetterOrNumber() || code[i] == '_'))
                    ++i;
                const QString word = code.mid(start, i - start);
                skipSpace();
                if ((word != "qsTr" && word != "tr") || i >= code.size() || code[i] != '(')
                    continue;
                ++i;
                skipSpace();
                if (i >= code.size() || (code[i] != '"' && code[i] != '\'')) {
                    *problems << info.fileName() + ": not a literal: " + code.mid(start, 40);
                    continue;
                }
                QString text;
                do {
                    literal(&text);
                    skipSpace();
                } while (i < code.size() && code[i] == '"');
                int depth = 0, commas = 0;
                while (i < code.size()) {
                    const QChar d = code[i];
                    if (d == '"' || d == '\'') {
                        QString skipped;
                        literal(&skipped);
                        continue;
                    }
                    if (d == '(' || d == '[' || d == '{')
                        ++depth;
                    else if ((d == ')' || d == ']' || d == '}') && depth-- == 0)
                        break;
                    else if (d == ',' && depth == 0)
                        ++commas;
                    ++i;
                }
                found[text] = found.value(text) || commas >= 2;
            } else {
                ++i;
            }
        }
    }
    return found;
}

// Seeds a recording entry directly into dataDir/index.json and writes a dummy file.
void seedIndex(const QString &dataDir, const QJsonArray &recordings, const QJsonArray &categories = {}) {
    QDir().mkpath(dataDir + "/recordings");
    QDir().mkpath(dataDir + "/trash");
    QJsonObject root;
    root["version"] = 1;
    root["categories"] = categories.isEmpty() ? QJsonArray{"Uncategorized", "Interviews"} : categories;
    root["recordings"] = recordings;
    write(dataDir + "/index.json", QJsonDocument(root).toJson());
}

} // namespace

class VoiceNoteTests : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() { QQuickStyle::setStyle("Material"); }

    void libraryLoadsFiltersSortsAndPersists() {
        QTemporaryDir dir;
        seedIndex(dir.path(), {
            QJsonObject{{"id", "1"}, {"title", "Standup"}, {"filename", "a.m4a"}, {"category", "Work"},
                        {"durationMs", 60000}, {"createdAt", "2026-12-10T10:00:00Z"},
                        {"transcript", "Quarterly roadmap discussion"}},
            QJsonObject{{"id", "2"}, {"title", "Grocery list"}, {"filename", "b.m4a"}, {"category", "Uncategorized"},
                        {"durationMs", 15000}, {"createdAt", "2026-12-12T10:00:00Z"}}
        }, {"Uncategorized", "Interviews", "Work"});
        QVERIFY(write(dir.filePath("recordings/a.m4a"), "audio-a"));
        QVERIFY(write(dir.filePath("recordings/b.m4a"), "audio-b"));

        Backend backend(dir.path());
        QCOMPARE(backend.activeCount(), 2);
        QCOMPARE(backend.trashCount(), 0);
        // Default sort is date_desc.
        QCOMPARE(backend.recordings().at(0).toMap().value("id").toString(), QString("2"));

        backend.setSortBy("duration_desc");
        QCOMPARE(backend.recordings().at(0).toMap().value("id").toString(), QString("1"));

        backend.setSortBy("name_asc");
        QCOMPARE(backend.recordings().at(0).toMap().value("title").toString(), QString("Grocery list"));

        backend.setActiveCategory("Work");
        QCOMPARE(backend.recordings().size(), 1);
        QCOMPARE(backend.recordings().at(0).toMap().value("id").toString(), QString("1"));

        backend.setActiveCategory("");
        backend.setSearchQuery("roadmap");
        QCOMPARE(backend.recordings().size(), 1);
        QCOMPARE(backend.recordings().at(0).toMap().value("id").toString(), QString("1"));

        QVERIFY(backend.renameRecording("1", "Weekly Standup"));
        Backend reloaded(dir.path());
        reloaded.selectRecording("1");
        QCOMPARE(reloaded.selectedRecording().value("title").toString(), QString("Weekly Standup"));
    }

    void categoriesAndBookmarksWork() {
        QTemporaryDir dir;
        seedIndex(dir.path(), {
            QJsonObject{{"id", "1"}, {"title", "Memo"}, {"filename", "a.m4a"}, {"durationMs", 30000}}
        });
        QVERIFY(write(dir.filePath("recordings/a.m4a"), "audio"));

        Backend backend(dir.path());
        QVERIFY(backend.addCategory("Ideas"));
        QVERIFY(!backend.addCategory("ideas"));
        QVERIFY(backend.setRecordingCategory("1", "Ideas"));
        QVERIFY(backend.renameCategory("Ideas", "Notes"));
        backend.selectRecording("1");
        QCOMPARE(backend.selectedRecording().value("category").toString(), QString("Notes"));

        QVERIFY(!backend.deleteCategory("Uncategorized"));
        QVERIFY(backend.deleteCategory("Notes"));
        QCOMPARE(backend.selectedRecording().value("category").toString(), QString("Uncategorized"));

        const QString bm1 = backend.addBookmark("1", 12000, "Key point");
        const QString bm2 = backend.addBookmark("1", 4000, "Intro");
        QVERIFY(!bm1.isEmpty() && !bm2.isEmpty());
        // Sorted by timeMs.
        const QVariantList bms = backend.selectedRecording().value("bookmarks").toList();
        QCOMPARE(bms.size(), 2);
        QCOMPARE(bms.at(0).toMap().value("id").toString(), bm2);
        QVERIFY(backend.updateBookmark("1", bm1, "Updated point"));
        QVERIFY(backend.deleteBookmark("1", bm2));
        QCOMPARE(backend.selectedRecording().value("bookmarkCount").toInt(), 1);
    }

    void trashRestoreAndAutoPurge() {
        QTemporaryDir dir;
        const QString expired = QDateTime::currentDateTimeUtc().addDays(-45).toString(Qt::ISODate);
        seedIndex(dir.path(), {
            QJsonObject{{"id", "1"}, {"title", "Keep"}, {"filename", "a.m4a"}, {"durationMs", 5000}},
            QJsonObject{{"id", "old"}, {"title", "Expired"}, {"filename", "old.m4a"},
                        {"trashed", true}, {"trashedAt", expired}}
        });
        QVERIFY(write(dir.filePath("recordings/a.m4a"), "audio-a"));
        QVERIFY(write(dir.filePath("trash/old.m4a"), "audio-old"));

        Backend backend(dir.path());
        // Expired trash entry is purged on startup.
        QCOMPARE(backend.activeCount(), 1);
        QCOMPARE(backend.trashCount(), 0);
        QVERIFY(!QFile::exists(dir.filePath("trash/old.m4a")));

        QVERIFY(backend.trashRecording("1"));
        QCOMPARE(backend.activeCount(), 0);
        QCOMPARE(backend.trashCount(), 1);
        QVERIFY(QFile::exists(dir.filePath("trash/a.m4a")));

        QVERIFY(backend.restoreRecording("1"));
        QCOMPARE(backend.activeCount(), 1);
        QCOMPARE(backend.trashCount(), 0);
        QVERIFY(QFile::exists(dir.filePath("recordings/a.m4a")));

        QVERIFY(backend.trashRecording("1"));
        backend.emptyTrash();
        QCOMPARE(backend.trashCount(), 0);
        QVERIFY(!QFile::exists(dir.filePath("trash/a.m4a")));
    }

    void recordPauseResumeSaveAndCancelWithFakes() {
        QTemporaryDir dir, bin;
        // Emit 0.2s of non-zero s16le mono PCM (48000 * 0.2 * 2 = 19200 bytes) then sleep.
        const QString fakeParecord = writeScript(bin.filePath("parecord"),
            "#!/bin/bash\n"
            "python3 -c 'import sys, struct; sys.stdout.buffer.write(struct.pack(\"<9600h\", *([12000]*9600))); sys.stdout.buffer.flush()'\n"
            "sleep 10\n");
        const QString fakeFfmpeg = writeScript(bin.filePath("ffmpeg"),
            "#!/bin/bash\n"
            "out=\"${@: -1}\"\n"
            "if [ \"$out\" = \"-\" ]; then exit 0; fi\n"
            "printf 'FAKE-M4A' > \"$out\"\n");

        Backend backend(dir.path());
        backend.setCommandOverrides(fakeParecord, fakeFfmpeg, {}, {}, {});

        QSignalSpy savedSpy(&backend, &Backend::recordingSaved);
        backend.startRecording();
        QCOMPARE(backend.recorderState(), QString("recording"));
        QTRY_VERIFY_WITH_TIMEOUT(backend.recordingElapsedMs() >= 150, 3000);
        QVERIFY(!backend.livePeaks().isEmpty());

        backend.addDraftBookmark("First marker");
        backend.pauseRecording();
        QCOMPARE(backend.recorderState(), QString("paused"));
        const qint64 pausedMs = backend.recordingElapsedMs();

        backend.resumeRecording();
        QTRY_VERIFY_WITH_TIMEOUT(backend.recordingElapsedMs() > pausedMs, 3000);

        backend.saveRecording("Test Memo", "Work");
        QTRY_COMPARE_WITH_TIMEOUT(savedSpy.count(), 1, 5000);
        QCOMPARE(backend.recorderState(), QString("idle"));
        QCOMPARE(backend.activeCount(), 1);
        QCOMPARE(backend.selectedRecording().value("title").toString(), QString("Test Memo"));
        QCOMPARE(backend.selectedRecording().value("category").toString(), QString("Work"));
        QCOMPARE(backend.selectedRecording().value("bookmarkCount").toInt(), 1);

        // Cancel cleans up without saving.
        backend.clearSelection();
        backend.startRecording();
        QTRY_VERIFY_WITH_TIMEOUT(backend.recordingElapsedMs() >= 100, 3000);
        backend.cancelRecording();
        QCOMPARE(backend.recorderState(), QString("idle"));
        QCOMPARE(backend.recordingElapsedMs(), 0);
        QCOMPARE(backend.activeCount(), 1);
    }

    void trimAndTranscribeWithFakes() {
        QTemporaryDir dir, bin;
        seedIndex(dir.path(), {
            QJsonObject{{"id", "1"}, {"title", "Talk"}, {"filename", "a.m4a"}, {"durationMs", 10000},
                        {"bookmarks", QJsonArray{
                            QJsonObject{{"id", "b1"}, {"timeMs", 1000}, {"note", "Early"}},
                            QJsonObject{{"id", "b2"}, {"timeMs", 4000}, {"note", "Mid"}},
                            QJsonObject{{"id", "b3"}, {"timeMs", 9000}, {"note", "Late"}}
                        }}}
        });
        QVERIFY(write(dir.filePath("recordings/a.m4a"), "orig-audio"));

        const QString fakeFfmpeg = writeScript(bin.filePath("ffmpeg"),
            "#!/bin/bash\n"
            "out=\"${@: -1}\"\n"
            "if [ \"$out\" = \"-\" ]; then exit 0; fi\n"
            "printf 'TRIMMED' > \"$out\"\n");
        const QString fakeWhisper = writeScript(bin.filePath("superwhisper"),
            "#!/bin/bash\n"
            "echo 'Hello from Superwhisper.'\n");

        Backend backend(dir.path());
        backend.setCommandOverrides({}, fakeFfmpeg, {}, fakeWhisper, {});

        QSignalSpy editSpy(&backend, &Backend::editFinished);
        backend.trimRecording("1", 2000, 7000, false);
        QTRY_COMPARE_WITH_TIMEOUT(editSpy.count(), 1, 5000);
        QCOMPARE(backend.activeCount(), 2);
        QCOMPARE(backend.selectedRecording().value("durationMs").toLongLong(), 5000);
        // Only the bookmark inside [2000, 7000] survives, shifted to 2000.
        const QVariantList bms = backend.selectedRecording().value("bookmarks").toList();
        QCOMPARE(bms.size(), 1);
        QCOMPARE(bms.at(0).toMap().value("timeMs").toLongLong(), 2000);

        QSignalSpy trSpy(&backend, &Backend::transcriptionFinished);
        backend.transcribeRecording("1");
        QTRY_COMPARE_WITH_TIMEOUT(trSpy.count(), 1, 5000);
        backend.selectRecording("1");
        QCOMPARE(backend.selectedRecording().value("transcript").toString(), QString("Hello from Superwhisper."));
    }

    void skipMutedAndSettings() {
        QTemporaryDir dir;
        seedIndex(dir.path(), {
            QJsonObject{{"id", "1"}, {"title", "Pauses"}, {"filename", "a.m4a"}, {"durationMs", 10000},
                        {"peaks", QJsonArray{0.5, 0.01, 0.01, 0.01, 0.6, 0.6, 0.01, 0.6, 0.01, 0.01}}}
        });
        QVERIFY(write(dir.filePath("recordings/a.m4a"), "audio"));

        Backend backend(dir.path());
        QCOMPARE(backend.nextNonSilentPosition("1", 0, 0.04), -1);      // audible
        QCOMPARE(backend.nextNonSilentPosition("1", 1500, 0.04), 4000); // inside 3-bin silence
        QCOMPARE(backend.nextNonSilentPosition("1", 6500, 0.04), -1);   // single-bin pause kept
        QCOMPARE(backend.nextNonSilentPosition("1", 8500, 0.04), 10000);// trailing silence -> end

        backend.setQuality("high");
        backend.setStereo(true);
        backend.setPlayContinuously(true);
        Backend reloaded(dir.path());
        QCOMPARE(reloaded.quality(), QString("high"));
        QVERIFY(reloaded.stereo());
        QVERIFY(reloaded.playContinuously());
    }

    void themeFallsBack() {
        QTemporaryDir dir;
        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QColor("#FFD60A"));
        QCOMPARE(theme.accentForeground(), QColor("black"));
        QVERIFY(!theme.light());
        QCOMPARE(theme.radius(), 0);
    }

    void themeReadsThePalette() {
        QTemporaryDir dir;
        QVERIFY(QDir(dir.path()).mkpath("theme"));
        QVERIFY(write(dir.path() + "/theme/colors.toml", "mode = \"light\"\n"
                                                         "theme_type = \"dark\"\n"
                                                         "accent = \"#112233\"\n"
                                                         "bg = #fafafa # paper\n"
                                                         "foreground = '#202020'\n"
                                                         "color1 = \"#aa0000\"\n"));

        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QColor("#112233"));
        QCOMPARE(theme.accentForeground(), QColor("white"));
        QCOMPARE(theme.background(), QColor("#fafafa"));
        QCOMPARE(theme.foreground(), QColor("#202020"));
        QCOMPARE(theme.colors().value("red").value<QColor>(), QColor("#aa0000"));
        QVERIFY(theme.light());
    }

    void themeAsksHyprlandAgainOnlyWhenItReloads() {
        QTemporaryDir dir, hypr;
        const QString command = fakeHyprctl(hypr.path());
        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":4}"));
        QLocalServer events;
        QVERIFY(events.listen(hypr.filePath("events.sock")));

        Theme theme(dir.path(), nullptr, command, events.fullServerName());
        QTRY_VERIFY(events.hasPendingConnections());
        QLocalSocket *hyprland = events.nextPendingConnection();
        QTRY_COMPARE(lines(hypr.filePath("calls")), 2);
        QTRY_COMPARE(theme.radius(), 4);

        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":10}"));
        QTest::qWait(300);
        QCOMPARE(lines(hypr.filePath("calls")), 2);
        hyprland->write("activewindow>>kitty,~\nconfigrel");
        hyprland->flush();
        QTest::qWait(100);
        QCOMPARE(lines(hypr.filePath("calls")), 2);
        hyprland->write("oaded>>\n");
        QTRY_COMPARE(theme.radius(), 10);
        QCOMPARE(lines(hypr.filePath("calls")), 3);
    }

    void translatorFallsBackAndFollowsFile() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("en"));
        QVERIFY(translator.translate("Main", "Save").isNull());

        QVERIFY(write(dir.path() + "/pt.json", R"({"Save": "Guardar", "Open": "Abrir"})"));
        QVERIFY(write(dir.path() + "/pt-BR.json", R"({"Save": "Salvar"})"));
        QVERIFY(write(dir.path() + "/language", "pt-BR\n"));
        QTRY_COMPARE(translator.translate("Main", "Save"), QString("Salvar"));
        QCOMPARE(translator.translate("Main", "Open"), QString("Abrir"));
    }

    void englishCatalogListsEveryString() {
        const QString sources = QFileInfo(QFINDTESTDATA("../src/Main.qml")).absolutePath();
        QStringList problems;
        const QMap<QString, bool> used = translatables(sources, &problems);
        const QJsonObject english = readCatalog(sources + "/i18n/en.json");
        for (auto it = used.begin(); it != used.end(); ++it) {
            const QJsonValue value = english.value(it.key());
            if (value.isUndefined())
                problems << "missing from en.json: " + it.key();
            else if (it.value() && (value.toObject().keys() != QStringList{"one", "other"}
                                    || value.toObject().value("other").toString() != it.key()))
                problems << "counted, so needs its one and other forms: " + it.key();
            else if (!it.value() && value.toString() != it.key())
                problems << "should be itself: " + it.key();
        }
        for (const QString &key : english.keys())
            if (!used.contains(key))
                problems << "in en.json but no source translates it: " + key;
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join('\n')));
    }

    void catalogsMatchTheEnglishOne() {
        const QString folder = QFileInfo(QFINDTESTDATA("../src/i18n/en.json")).absolutePath();
        const QJsonObject english = readCatalog(folder + "/en.json");
        QStringList problems;
        for (const QFileInfo &file : QDir(folder).entryInfoList({"*.json"}, QDir::Files)) {
            const QString code = file.completeBaseName();
            const QJsonObject catalog = readCatalog(file.filePath());
            if (catalog.isEmpty())
                problems << code + ": not a JSON object, or empty";
            QSet<QString> categories{"other", Translator::pluralCategory(code, 1000000)};
            for (long long n = 0; n <= 1000; ++n)
                categories << Translator::pluralCategory(code, n);
            for (auto it = catalog.begin(); it != catalog.end(); ++it) {
                const QString where = code + ": " + it.key() + ": ";
                const QJsonValue source = english.value(it.key());
                if (source.isUndefined()) {
                    problems << where + "not in en.json";
                } else if (source.isString()) {
                    if (!it.value().isString() || it.value().toString().isEmpty())
                        problems << where + "needs a translation";
                    else if (placeholders(it.value().toString()) != placeholders(it.key()))
                        problems << where + "has other placeholders than the English";
                } else {
                    const QJsonObject forms = it.value().toObject();
                    const QStringList wanted = placeholders(source.toObject().value("other").toString());
                    for (const QString &category : categories)
                        if (forms.value(category).toString().isEmpty())
                            problems << where + "needs its " + category + " form";
                    for (auto form = forms.begin(); form != forms.end(); ++form) {
                        const QStringList has = placeholders(form.value().toString());
                        QStringList needed = wanted;
                        if (form.key() != "other")
                            needed.removeIf([&](const QString &p) { return p.endsWith('n') && !has.contains(p); });
                        if (has != needed)
                            problems << where + form.key() + " has other placeholders than the English";
                    }
                }
            }
        }
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join('\n')));
    }

    void windowLoadsAndAnswersTheKeyboard() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Backend backend(dir.path() + "/data");

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));

        QVERIFY(item(window->contentItem(), "recorderPage"));
        QVERIFY(item(window->contentItem(), "recordButton"));
        auto *timer = item(window->contentItem(), "recorderTimer");
        QVERIFY(timer);
        QCOMPARE(timer->property("text").toString(), QString("00:00.0"));

        // Switch to Interview mode via button click.
        auto *interviewBtn = item(window->contentItem(), "interviewModeButton");
        QVERIFY(interviewBtn);
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                          interviewBtn->mapToScene(QPointF(interviewBtn->width() / 2, interviewBtn->height() / 2)).toPoint());
        QCOMPARE(backend.recordingMode(), QString("interview"));

        // Help overlay opens on '?' and closes on Escape.
        auto *help = window->findChild<QObject *>("help");
        QVERIFY(help);
        QTest::keyClick(window, '?');
        QTRY_VERIFY(help->property("opened").toBool());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!help->property("visible").toBool());

        // Settings dialog opens on ',' and closes on Escape.
        auto *settings = window->findChild<QObject *>("settingsDialog");
        QVERIFY(settings);
        QTest::keyClick(window, ',');
        QTRY_VERIFY(settings->property("opened").toBool());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!settings->property("visible").toBool());

        // Compact width collapses sidebar into an overlay so the stage keeps full width.
        auto *sidebar = item(window->contentItem(), "sidebar");
        auto *recorder = item(window->contentItem(), "recorderPage");
        QVERIFY(sidebar && recorder);
        QTRY_VERIFY(sidebar->isVisible());
        window->resize(645, 718);
        QTRY_VERIFY(window->property("compact").toBool());
        QTRY_VERIFY(!sidebar->isVisible());
        QTRY_VERIFY(recorder->width() >= 640);
        QTest::keyClick(window, 'L');
        QTRY_VERIFY(sidebar->isVisible());
        QCOMPARE(recorder->width(), qreal(645));
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!sidebar->isVisible());

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }
};

QTEST_MAIN(VoiceNoteTests)
#include "voicenote_tests.moc"
