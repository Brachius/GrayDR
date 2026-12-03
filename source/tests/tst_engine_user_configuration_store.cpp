#include <QtTest>

#include <QFile>
#include <QJsonObject>
#include <QTemporaryDir>

#include <limits>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

#include "userconfigurationstore.h"

using namespace GrayEngine;

namespace {

void writeFile(const QString &path, const QByteArray &bytes) {
    QFile file(path);
    QVERIFY2(file.open(QIODevice::WriteOnly | QIODevice::Truncate),
             qPrintable(file.errorString()));
    QCOMPARE(file.write(bytes), qint64(bytes.size()));
    file.close();
}

QByteArray readFile(const QString &path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return QByteArray();
    return file.readAll();
}

} // namespace

class EngineUserConfigurationStoreTest : public QObject {
    Q_OBJECT

private slots:
    void hasNoDocumentBeforeExplicitStartupLoad();
    void loadsOneCanonicalDocumentAtStartup();
    void malformedStartupLoadPublishesNoPartialState();
    void failedReloadRetainsLastKnownGoodRevision();
    void explicitReloadPublishesHandEditedFile();
    void saveAtomicallyRewritesTheWholeFile();
    void rejectedSaveLeavesFileAndRevisionUntouched();
    void failedFilesystemSaveLeavesFileAndRevisionUntouched();
    void missingAndOversizedFilesFailCleanly();
    void retainedServiceShellIsSmallAndHasNoPollingObjects();
    void saveCopiesThePreviousFileToTheBackupDirectory();
};

void EngineUserConfigurationStoreTest::saveCopiesThePreviousFileToTheBackupDirectory() {
    // User 2026-09-08: engine.yaml was in no backup; a Studio save that
    // wiped Tirax's buff sets had nothing to restore from. Every save now
    // copies the file as it was to the backup directory first.
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    const QString backups = temporary.filePath(QStringLiteral("backups"));
    qputenv("GRAYDR_SETTINGS_BACKUP_DIR", backups.toLocal8Bit());
    const QString path = temporary.filePath(QStringLiteral("engine.yaml"));
    writeFile(path, "schema_version: 1\nname: before\n");
    UserConfigurationStore store(path);
    QVERIFY(store.reload().ok);

    QJsonObject replacement;
    replacement.insert(QStringLiteral("schema_version"), 1);
    replacement.insert(QStringLiteral("name"), QStringLiteral("after"));
    QVERIFY(store.save(replacement).ok);
    qunsetenv("GRAYDR_SETTINGS_BACKUP_DIR");

    const QFileInfoList copies = QDir(backups).entryInfoList(
        QStringList() << QStringLiteral("engine-*.yaml"), QDir::Files);
    QCOMPARE(copies.size(), 1);
    QVERIFY(readFile(copies.first().absoluteFilePath()).contains("name: before"));
    QVERIFY(readFile(path).contains("name: after"));
}

void EngineUserConfigurationStoreTest::hasNoDocumentBeforeExplicitStartupLoad() {
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    UserConfigurationStore store(temporary.filePath(QStringLiteral("engine.yaml")));

    QVERIFY(!store.document().valid());
    QCOMPARE(store.revision(), quint64(0));
}

void EngineUserConfigurationStoreTest::loadsOneCanonicalDocumentAtStartup() {
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    const QString path = temporary.filePath(QStringLiteral("engine.yaml"));
    writeFile(path,
              "schema_version: 1\n"
              "characters:\n"
              "  Luxur:\n"
              "    hometown: Crossing\n");

    UserConfigurationStore store(path);
    const UserConfigurationOperationResult result = store.reload();

    QVERIFY2(result.ok, qPrintable(result.diagnostic.message));
    QVERIFY(result.changed);
    QCOMPARE(result.revision, quint64(1));
    const ConfigurationDocument document = store.document();
    QVERIFY(document.valid());
    QCOMPARE(document.revision, quint64(1));
    QCOMPARE(document.provenance, path);
    QCOMPARE(document.root->value(QStringLiteral("schema_version")).toDouble(), 1.0);
    QCOMPARE(document.root->value(QStringLiteral("characters")).toObject()
             .value(QStringLiteral("Luxur")).toObject()
             .value(QStringLiteral("hometown")).toString(),
             QStringLiteral("Crossing"));
    QVERIFY(store.lastParseStatistics().parserPeakBytes > 0);
}

void EngineUserConfigurationStoreTest::malformedStartupLoadPublishesNoPartialState() {
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    const QString path = temporary.filePath(QStringLiteral("engine.yaml"));
    writeFile(path,
              "characters:\n"
              "  Luxur:\n"
              "    hometown: Crossing\n"
              "   broken: true\n");

    UserConfigurationStore store(path);
    const UserConfigurationOperationResult result = store.reload();

    QVERIFY(!result.ok);
    QCOMPARE(result.diagnostic.code, QStringLiteral("syntax_error"));
    QCOMPARE(result.diagnostic.sourceName, path);
    QVERIFY(result.diagnostic.line > 0);
    QVERIFY(!store.document().valid());
    QCOMPARE(store.revision(), quint64(0));
}

void EngineUserConfigurationStoreTest::failedReloadRetainsLastKnownGoodRevision() {
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    const QString path = temporary.filePath(QStringLiteral("engine.yaml"));
    writeFile(path, "schema_version: 1\nname: first\n");
    UserConfigurationStore store(path);
    QVERIFY(store.reload().ok);

    const ConfigurationDocument before = store.document();
    writeFile(path, "schema_version: 1\n  invalid: indentation\n");
    const UserConfigurationOperationResult result = store.reload();

    QVERIFY(!result.ok);
    QCOMPARE(result.revision, quint64(1));
    QCOMPARE(store.revision(), quint64(1));
    QCOMPARE(store.document().root.data(), before.root.data());
    QCOMPARE(store.document().root->value(QStringLiteral("name")).toString(),
             QStringLiteral("first"));
}

void EngineUserConfigurationStoreTest::explicitReloadPublishesHandEditedFile() {
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    const QString path = temporary.filePath(QStringLiteral("engine.yaml"));
    writeFile(path, "schema_version: 1\nname: first\n");
    UserConfigurationStore store(path);
    QVERIFY(store.reload().ok);
    const QJsonObject *first = store.document().root.data();

    writeFile(path, "schema_version: 1\nname: hand-edited\n");
    const UserConfigurationOperationResult result = store.reload();

    QVERIFY2(result.ok, qPrintable(result.diagnostic.message));
    QCOMPARE(result.revision, quint64(2));
    QVERIFY(store.document().root.data() != first);
    QCOMPARE(store.document().root->value(QStringLiteral("name")).toString(),
             QStringLiteral("hand-edited"));
}

void EngineUserConfigurationStoreTest::saveAtomicallyRewritesTheWholeFile() {
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    const QString path = temporary.filePath(QStringLiteral("engine.yaml"));
    writeFile(path,
              "# handwritten comment intentionally replaced on Save\n"
              "schema_version: 1\n"
              "obsolete: remove-me\n");
    UserConfigurationStore store(path);
    QVERIFY(store.reload().ok);

    QJsonObject replacement;
    replacement.insert(QStringLiteral("schema_version"), 1);
    replacement.insert(QStringLiteral("name"), QStringLiteral("saved"));
    const UserConfigurationOperationResult result = store.save(replacement);

    QVERIFY2(result.ok, qPrintable(result.diagnostic.message));
    QCOMPARE(result.revision, quint64(2));
    const QByteArray bytes = readFile(path);
    QVERIFY(bytes.endsWith('\n'));
    QVERIFY(!bytes.contains("handwritten comment"));
    QVERIFY(!bytes.contains("obsolete"));
    QVERIFY(bytes.contains("name: saved"));

    UserConfigurationStore restarted(path);
    const UserConfigurationOperationResult restartedResult = restarted.reload();
    QVERIFY2(restartedResult.ok,
             qPrintable(restartedResult.diagnostic.message));
    QCOMPARE(*restarted.document().root, replacement);
}

void EngineUserConfigurationStoreTest::rejectedSaveLeavesFileAndRevisionUntouched() {
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    const QString path = temporary.filePath(QStringLiteral("engine.yaml"));
    writeFile(path, "schema_version: 1\nname: safe\n");
    UserConfigurationStore store(path);
    QVERIFY(store.reload().ok);
    const QByteArray beforeBytes = readFile(path);
    const QJsonObject *beforeRoot = store.document().root.data();

    QJsonObject invalid;
    invalid.insert(QStringLiteral("unsafe"),
                   std::numeric_limits<double>::infinity());
    const UserConfigurationOperationResult result = store.save(invalid);

    QVERIFY(!result.ok);
    QCOMPARE(result.diagnostic.code, QStringLiteral("non_finite_number"));
    QCOMPARE(result.revision, quint64(1));
    QCOMPARE(readFile(path), beforeBytes);
    QCOMPARE(store.revision(), quint64(1));
    QCOMPARE(store.document().root.data(), beforeRoot);
}

void EngineUserConfigurationStoreTest::failedFilesystemSaveLeavesFileAndRevisionUntouched() {
#ifndef Q_OS_WIN
    QSKIP("The deterministic replacement-lock fixture is Windows-specific");
#else
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    const QString path = temporary.filePath(QStringLiteral("engine.yaml"));
    const QByteArray before("schema_version: 1\nname: before\n");
    writeFile(path, before);

    UserConfigurationStore store(path);
    QVERIFY(store.reload().ok);
    const quint64 revision = store.revision();
    const QJsonObject active = *store.document().root;

    const HANDLE locked = CreateFileW(
            reinterpret_cast<LPCWSTR>(path.utf16()), GENERIC_READ,
            FILE_SHARE_READ, nullptr, OPEN_EXISTING,
            FILE_ATTRIBUTE_NORMAL, nullptr);
    QVERIFY2(locked != INVALID_HANDLE_VALUE,
             "Could not establish the deterministic engine.yaml lock");

    QJsonObject replacement = active;
    replacement.insert(QStringLiteral("name"), QStringLiteral("after"));
    const UserConfigurationOperationResult result = store.save(replacement);
    CloseHandle(locked);

    QVERIFY(!result.ok);
    QCOMPARE(result.diagnostic.code, QStringLiteral("commit_failed"));
    QCOMPARE(store.revision(), revision);
    QCOMPARE(*store.document().root, active);
    QCOMPARE(readFile(path), before);
#endif
}

void EngineUserConfigurationStoreTest::missingAndOversizedFilesFailCleanly() {
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    const QString missing = temporary.filePath(QStringLiteral("missing.yaml"));
    UserConfigurationStore missingStore(missing);
    UserConfigurationOperationResult result = missingStore.reload();
    QVERIFY(!result.ok);
    QCOMPARE(result.diagnostic.code, QStringLiteral("open_failed"));
    QCOMPARE(result.diagnostic.sourceName, missing);

    const QString large = temporary.filePath(QStringLiteral("large.yaml"));
    writeFile(large, QByteArray(128, 'x'));
    UserYamlLimits limits;
    limits.maximumSourceBytes = 32;
    UserConfigurationStore largeStore(large, limits);
    result = largeStore.reload();
    QVERIFY(!result.ok);
    QCOMPARE(result.diagnostic.code, QStringLiteral("source_too_large"));
    QVERIFY(!largeStore.document().valid());
}

void EngineUserConfigurationStoreTest::retainedServiceShellIsSmallAndHasNoPollingObjects() {
    qInfo().noquote()
            << QStringLiteral("user-configuration-cost|store_bytes=%1")
               .arg(sizeof(UserConfigurationStore));
    QVERIFY(sizeof(UserConfigurationStore) <= 256);
    QVERIFY(!UserConfigurationStore::usesAutomaticFileWatching());
}

QTEST_APPLESS_MAIN(EngineUserConfigurationStoreTest)

#include "tst_engine_user_configuration_store.moc"
