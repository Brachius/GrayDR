#include <QCommandLineParser>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTextStream>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>

#include <cstdio>
#include <memory>
#include <functional>
#include <vector>

#ifdef Q_OS_WIN
#include <windows.h>
#include <dbghelp.h>
#include <psapi.h>
#endif

#include "commandrouter.h"
#include "captureproxy.h"
#include "captureworkflow.h"
#include "domainstate.h"
#include "enginesession.h"
#include "fixturemanifest.h"
#include "gamedatacontainer.h"
#include "headlessconnection.h"
#include "luaengine.h"
#include "nativematcher.h"
#include "parsersignalbridge.h"
#include "luaprojectionschema.h"
#include "protocolreplay.h"
#include "qtruntimesafety.h"
#include "sessionstate.h"
#include "userconfigurationschema.h"
#include "userconfigurationservice.h"
#include "travelpackruntime.h"
#include "xml/xmlparserthread.h"

namespace {

#ifdef Q_OS_WIN
LONG WINAPI reportLoadCrash(EXCEPTION_POINTERS* exception) {
    const EXCEPTION_RECORD* record = exception != nullptr ? exception->ExceptionRecord : nullptr;
    fprintf(stderr, "load-crash|thread=%lu|code=0x%08lx|address=%p\n",
            static_cast<unsigned long>(GetCurrentThreadId()),
            record != nullptr ? static_cast<unsigned long>(record->ExceptionCode) : 0UL,
            record != nullptr ? record->ExceptionAddress : nullptr);
    if (exception != nullptr && exception->ContextRecord != nullptr) {
        HANDLE process = GetCurrentProcess();
        HANDLE thread = GetCurrentThread();
        SymSetOptions(SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS);
        if (SymInitialize(process, nullptr, TRUE)) {
            CONTEXT context = *exception->ContextRecord;
            STACKFRAME64 frame = {};
            frame.AddrPC.Offset = context.Rip;
            frame.AddrPC.Mode = AddrModeFlat;
            frame.AddrFrame.Offset = context.Rbp;
            frame.AddrFrame.Mode = AddrModeFlat;
            frame.AddrStack.Offset = context.Rsp;
            frame.AddrStack.Mode = AddrModeFlat;
            for (int index = 0; index < 32 && frame.AddrPC.Offset != 0; ++index) {
                const DWORD64 address = frame.AddrPC.Offset;
                const DWORD64 module = SymGetModuleBase64(process, address);
                unsigned char symbolStorage[sizeof(SYMBOL_INFO) + MAX_SYM_NAME] = {};
                SYMBOL_INFO* symbol = reinterpret_cast<SYMBOL_INFO*>(symbolStorage);
                symbol->SizeOfStruct = sizeof(SYMBOL_INFO);
                symbol->MaxNameLen = MAX_SYM_NAME;
                DWORD64 displacement = 0;
                const BOOL named = SymFromAddr(process, address, &displacement, symbol);
                fprintf(stderr,
                        "load-crash-frame|index=%d|address=%p|module=%p|offset=0x%llx|symbol=%s|displacement=0x%llx\n",
                        index, reinterpret_cast<void*>(address), reinterpret_cast<void*>(module),
                        static_cast<unsigned long long>(module != 0 ? address - module : address),
                        named ? symbol->Name : "?",
                        static_cast<unsigned long long>(named ? displacement : 0));
                if (!StackWalk64(IMAGE_FILE_MACHINE_AMD64, process, thread, &frame,
                                 &context, nullptr, SymFunctionTableAccess64,
                                 SymGetModuleBase64, nullptr)) {
                    break;
                }
            }
            SymCleanup(process);
        }
    }
    fflush(stderr);
    return EXCEPTION_CONTINUE_SEARCH;
}
#endif

QString optionValue(const QStringList& arguments, const QString& name,
                    const QString& defaultValue = QString()) {
    const int index = arguments.indexOf(name);
    return index >= 0 && index + 1 < arguments.size() ? arguments.at(index + 1) : defaultValue;
}

void writeJson(const QJsonObject& object) {
    QTextStream(stdout) << QJsonDocument(object).toJson(QJsonDocument::Compact) << endl;
}

QJsonArray stringArray(const QStringList& values) {
    QJsonArray array;
    for (const QString& value : values) array.append(value);
    return array;
}

QJsonObject stringMap(const QHash<QString, QString>& values) {
    QJsonObject object;
    for (auto it = values.constBegin(); it != values.constEnd(); ++it) object.insert(it.key(), it.value());
    return object;
}

QJsonObject stateJson(const GrayEngine::SessionState& state) {
    QJsonObject room;
    room.insert(QStringLiteral("title"), state.roomTitle());
    room.insert(QStringLiteral("number"), state.roomNumber());
    room.insert(QStringLiteral("description"), state.roomDescription());
    room.insert(QStringLiteral("objects"), state.roomObjects());
    room.insert(QStringLiteral("players"), state.roomPlayers());
    room.insert(QStringLiteral("exits"), state.roomExits());
    room.insert(QStringLiteral("exit_directions"), stringArray(state.roomExitDirections()));
    room.insert(QStringLiteral("extra"), state.roomExtra());
    QJsonObject object;
    object.insert(QStringLiteral("prompt_visible"), state.promptVisible());
    object.insert(QStringLiteral("roundtime_ms"), state.roundtime());
    object.insert(QStringLiteral("room"), room);
    object.insert(QStringLiteral("vitals"), stringMap(state.vitals()));
    object.insert(QStringLiteral("statuses"), stringMap(state.statuses()));
    object.insert(QStringLiteral("combat_text"), state.combatText());
    object.insert(QStringLiteral("inventory"), stringArray(state.inventory()));
    object.insert(QStringLiteral("container"), stringArray(state.container()));
    object.insert(QStringLiteral("structured_state"),
                  GrayEngine::DomainStateProjection::toJson(state));
    return object;
}

QJsonValue valueAtPath(const QJsonObject& object, const QString& path) {
    QJsonValue value(object);
    for (const QString& part : path.split(QLatin1Char('.'))) {
        if (value.isObject()) {
            value = value.toObject().value(part);
            continue;
        }
        if (value.isArray()) {
            bool validIndex = false;
            const int index = part.toInt(&validIndex);
            const QJsonArray values = value.toArray();
            if (!validIndex || index < 0 || index >= values.size())
                return QJsonValue();
            value = values.at(index);
            continue;
        }
        return QJsonValue();
    }
    return value;
}

bool assertionMatches(const QJsonObject& state, const QJsonObject& assertion) {
    const QJsonValue actual = valueAtPath(state, assertion.value(QStringLiteral("path")).toString());
    const QJsonValue expected = assertion.value(QStringLiteral("value"));
    const QString operation = assertion.value(QStringLiteral("operation")).toString();
    if (operation == QStringLiteral("equals")) {
        return actual == expected;
    }
    if (operation == QStringLiteral("within") && actual.isDouble() && expected.isDouble()) {
        const double tolerance = assertion.value(QStringLiteral("tolerance")).toDouble();
        return qAbs(actual.toDouble() - expected.toDouble()) <= tolerance;
    }
    if (actual.isString() && expected.isString()) {
        return actual.toString().contains(expected.toString());
    }
    if (actual.isArray()) {
        for (const QJsonValue& value : actual.toArray()) {
            if (value == expected) return true;
            if (value.isString() && expected.isString() &&
                value.toString().contains(expected.toString())) return true;
        }
    }
    return false;
}

quint64 privateBytes() {
#ifdef Q_OS_WIN
    PROCESS_MEMORY_COUNTERS_EX counters;
    ZeroMemory(&counters, sizeof(counters));
    counters.cb = sizeof(counters);
    if (GetProcessMemoryInfo(GetCurrentProcess(),
                             reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&counters),
                             sizeof(counters))) {
        return static_cast<quint64>(counters.PrivateUsage);
    }
#endif
    return 0;
}

quint64 workingSetBytes() {
#ifdef Q_OS_WIN
    PROCESS_MEMORY_COUNTERS counters;
    ZeroMemory(&counters, sizeof(counters));
    counters.cb = sizeof(counters);
    if (GetProcessMemoryInfo(GetCurrentProcess(), &counters, sizeof(counters))) {
        return static_cast<quint64>(counters.WorkingSetSize);
    }
#endif
    return 0;
}

bool waitUntil(const std::function<bool()>& predicate, int timeoutMilliseconds) {
    QElapsedTimer timer;
    timer.start();
    while (!predicate() && timer.elapsed() < timeoutMilliseconds) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
    }
    return predicate();
}

int validateFixtures(const QStringList& arguments) {
    const QString manifest = optionValue(arguments, QStringLiteral("--manifest"));
    if (manifest.isEmpty()) {
        qCritical("validate-fixtures requires --manifest PATH");
        return 2;
    }
    QStringList files;
    QString error;
    if (!GrayEngine::FixtureManifest::validate(manifest, &files, &error)) {
        qCritical().noquote() << error;
        return 1;
    }
    QJsonObject result;
    result.insert(QStringLiteral("operation"), QStringLiteral("validate-fixtures"));
    result.insert(QStringLiteral("status"), QStringLiteral("ok"));
    result.insert(QStringLiteral("count"), files.size());
    result.insert(QStringLiteral("files"), stringArray(files));
    writeJson(result);
    return 0;
}

// Print the declarative Lua state schema (the same declaration that
// drives the strict reader and dr.schema()), so tooling and script
// authors can check the real field list offline instead of guessing.
int schema(const QStringList&) {
    QJsonObject result;
    result.insert(QStringLiteral("operation"), QStringLiteral("schema"));
    result.insert(QStringLiteral("status"), QStringLiteral("ok"));
    result.insert(QStringLiteral("schema"),
                  GrayEngine::LuaProjectionSchema::toJson());
    writeJson(result);
    return 0;
}

int replay(const QStringList& arguments) {
    const QString fixturePath = optionValue(arguments, QStringLiteral("--fixture"));
    const QString capturePath = optionValue(arguments, QStringLiteral("--capture"));
    if (fixturePath.isEmpty() == capturePath.isEmpty()) {
        qCritical("replay requires exactly one of --fixture PATH or --capture PATH");
        return 2;
    }

    QByteArray inbound;
    int outboundEvents = 0;
    if (!capturePath.isEmpty()) {
        GrayEngine::CaptureFile capture;
        QString error;
        if (!GrayEngine::ProtocolReplay::loadCapture(capturePath, &capture, &error)) {
            qCritical().noquote() << error;
            return 1;
        }
        for (const GrayEngine::CaptureEvent& event : capture.events) {
            if (event.direction == QStringLiteral("inbound")) inbound.append(event.payload);
            else ++outboundEvents;
        }
    } else {
        QFile fixture(fixturePath);
        if (!fixture.open(QIODevice::ReadOnly)) {
            qCritical().noquote() << QStringLiteral("Could not open fixture: %1").arg(fixturePath);
            return 1;
        }
        inbound = fixture.readAll();
        inbound.replace("\n", "\r\n");
    }

    const QString modeName = optionValue(arguments, QStringLiteral("--mode"), QStringLiteral("whole"));
    GrayEngine::ProtocolReplay::ChunkMode mode = GrayEngine::ProtocolReplay::ChunkMode::Whole;
    if (modeName == QStringLiteral("fixed")) mode = GrayEngine::ProtocolReplay::ChunkMode::Fixed;
    else if (modeName == QStringLiteral("random")) mode = GrayEngine::ProtocolReplay::ChunkMode::SeededRandom;
    else if (modeName != QStringLiteral("whole")) {
        qCritical("--mode must be whole, fixed, or random");
        return 2;
    }
    const int chunkSize = qMax(1, optionValue(arguments, QStringLiteral("--chunk-size"), QStringLiteral("1")).toInt());
    const quint32 seed = optionValue(arguments, QStringLiteral("--seed"), QStringLiteral("1")).toUInt();

    GameDataContainer* data = GameDataContainer::Create(QCoreApplication::instance());
    XmlParserThread parser(QCoreApplication::instance(), data);
    GrayEngine::ParserSignalBridge bridge(&parser, data, QCoreApplication::instance());
    const QList<QByteArray> chunks = GrayEngine::ProtocolReplay::chunks(inbound, mode, chunkSize, seed);
    QElapsedTimer timer;
    timer.start();
    for (const QByteArray& chunk : chunks) parser.processReplayData(chunk);

    QJsonObject result;
    result.insert(QStringLiteral("operation"), QStringLiteral("replay"));
    result.insert(QStringLiteral("status"), QStringLiteral("ok"));
    result.insert(QStringLiteral("mode"), modeName);
    result.insert(QStringLiteral("seed"), static_cast<double>(seed));
    result.insert(QStringLiteral("chunks"), chunks.size());
    result.insert(QStringLiteral("inbound_bytes"), inbound.size());
    result.insert(QStringLiteral("outbound_events_ignored"), outboundEvents);
    result.insert(QStringLiteral("elapsed_ms"), timer.elapsed());
    result.insert(QStringLiteral("state"), stateJson(bridge.state()));
    writeJson(result);
    return 0;
}

int verifyReplays(const QStringList& arguments) {
    const QString manifestPath = optionValue(arguments, QStringLiteral("--manifest"));
    if (manifestPath.isEmpty()) {
        qCritical("verify-replays requires --manifest PATH");
        return 2;
    }
    GrayEngine::FixtureManifestData manifest;
    QString error;
    if (!GrayEngine::FixtureManifest::load(manifestPath, &manifest, &error)) {
        qCritical().noquote() << error;
        return 1;
    }
    int replayCount = 0;
    int assertionCount = 0;
    for (const GrayEngine::FixtureRecord& record : manifest.fixtures) {
        QByteArray payload;
        if (!GrayEngine::FixtureManifest::loadReplayPayload(
                manifestPath, record, &payload, nullptr, &error)) {
            qCritical().noquote() << error;
            return 1;
        }
        for (const QJsonValue& planValue : manifest.replayPlans) {
            const QJsonObject plan = planValue.toObject();
            const QString modeName = plan.value(QStringLiteral("mode")).toString();
            QTextStream(stderr) << "verify-replay|fixture=" << record.path
                                << "|mode=" << modeName << endl;
            GrayEngine::ProtocolReplay::ChunkMode mode = GrayEngine::ProtocolReplay::ChunkMode::Whole;
            if (modeName == QStringLiteral("fixed")) mode = GrayEngine::ProtocolReplay::ChunkMode::Fixed;
            if (modeName == QStringLiteral("random")) mode = GrayEngine::ProtocolReplay::ChunkMode::SeededRandom;
            const int chunkSize = qMax(1, plan.value(QStringLiteral("chunk_size")).toInt(1));
            const quint32 seed = static_cast<quint32>(plan.value(QStringLiteral("seed")).toDouble(1));

            GameDataContainer* data = GameDataContainer::Create(QCoreApplication::instance());
            XmlParserThread parser(QCoreApplication::instance(), data);
            GrayEngine::ParserSignalBridge bridge(&parser, data, QCoreApplication::instance());
            const QList<QByteArray> chunks = GrayEngine::ProtocolReplay::chunks(payload, mode, chunkSize, seed);
            int chunkIndex = 0;
            for (const QByteArray& chunk : chunks) {
                if (modeName == QStringLiteral("fixed") && chunkSize == 1 && chunkIndex % 10 == 0) {
                    QTextStream(stderr) << "verify-chunk|fixture=" << record.path
                                        << "|index=" << chunkIndex << endl;
                }
                parser.processReplayData(chunk);
                ++chunkIndex;
            }
            const QJsonObject state = stateJson(bridge.state());
            for (const QJsonValue& assertionValue : record.assertions) {
                const QJsonObject assertion = assertionValue.toObject();
                if (!assertionMatches(state, assertion)) {
                    QTextStream(stderr)
                        << QStringLiteral("Replay assertion failed: fixture=%1 mode=%2 path=%3 actual=%4 expected=%5\n")
                              .arg(record.path, modeName,
                                   assertion.value(QStringLiteral("path")).toString(),
                                   QString::fromUtf8(QJsonDocument(QJsonArray{valueAtPath(
                                       state, assertion.value(QStringLiteral("path")).toString())})
                                       .toJson(QJsonDocument::Compact)),
                                   QString::fromUtf8(QJsonDocument(QJsonArray{assertion.value(
                                       QStringLiteral("value"))}).toJson(QJsonDocument::Compact)));
                    return 1;
                }
                ++assertionCount;
            }
            ++replayCount;
        }
    }
    QJsonObject result;
    result.insert(QStringLiteral("operation"), QStringLiteral("verify-replays"));
    result.insert(QStringLiteral("status"), QStringLiteral("ok"));
    result.insert(QStringLiteral("fixtures"), manifest.fixtures.size());
    result.insert(QStringLiteral("plans"), manifest.replayPlans.size());
    result.insert(QStringLiteral("replays"), replayCount);
    result.insert(QStringLiteral("assertions"), assertionCount);
    writeJson(result);
    return 0;
}

QString responseEventKindName(GrayEngine::ResponseEventKind kind) {
    switch (kind) {
    case GrayEngine::ResponseEventKind::Text: return QStringLiteral("text");
    case GrayEngine::ResponseEventKind::Prompt: return QStringLiteral("prompt");
    case GrayEngine::ResponseEventKind::Room: return QStringLiteral("room");
    case GrayEngine::ResponseEventKind::Inventory: return QStringLiteral("inventory");
    case GrayEngine::ResponseEventKind::Container: return QStringLiteral("container");
    case GrayEngine::ResponseEventKind::Vital: return QStringLiteral("vital");
    case GrayEngine::ResponseEventKind::Status: return QStringLiteral("status");
    case GrayEngine::ResponseEventKind::CommandDispatched: return QStringLiteral("command");
    case GrayEngine::ResponseEventKind::Disconnected: return QStringLiteral("disconnected");
    }
    return QStringLiteral("unknown");
}

// timestampMs is deliberately omitted: a session transcript must be
// byte-identical across runs and builds fed the same capture.
QJsonObject responseEventJson(const GrayEngine::ResponseEvent& event) {
    QJsonObject object;
    object.insert(QStringLiteral("sequence"), static_cast<double>(event.sequence));
    object.insert(QStringLiteral("kind"), responseEventKindName(event.kind));
    switch (event.kind) {
    case GrayEngine::ResponseEventKind::Text:
        object.insert(QStringLiteral("rendered"), event.renderedText);
        if (!event.scriptText.isEmpty())
            object.insert(QStringLiteral("script_text"), event.scriptText);
        object.insert(QStringLiteral("line_complete"), event.lineComplete);
        object.insert(QStringLiteral("starts_line"), event.textStartsLine);
        break;
    case GrayEngine::ResponseEventKind::Vital:
    case GrayEngine::ResponseEventKind::Status:
        object.insert(QStringLiteral("id"), event.domainId);
        object.insert(QStringLiteral("value"), event.domainValue);
        break;
    case GrayEngine::ResponseEventKind::CommandDispatched:
        object.insert(QStringLiteral("command_id"), static_cast<double>(event.commandId));
        object.insert(QStringLiteral("command"), event.commandText);
        object.insert(QStringLiteral("source"), event.commandSource);
        object.insert(QStringLiteral("owner"), event.commandOwner);
        break;
    default:
        break;
    }
    return object;
}

// Full-stack deterministic replay: the complete HeadlessConnection engine
// (parser, bridge, EngineSession, Lua, travel) fed a capture synchronously
// on this thread — no sockets, no wall-clock coupling. The observable is
// the de-timestamped ResponseJournal event stream; its SHA-256 lets two
// runs (or two builds) be compared by a single value.
int sessionReplay(const QStringList& arguments) {
    const QString fixturePath = optionValue(arguments, QStringLiteral("--fixture"));
    const QString capturePath = optionValue(arguments, QStringLiteral("--capture"));
    if (fixturePath.isEmpty() == capturePath.isEmpty()) {
        qCritical("session-replay requires exactly one of --fixture PATH or --capture PATH");
        return 2;
    }

    QByteArray inbound;
    if (!capturePath.isEmpty()) {
        GrayEngine::CaptureFile capture;
        QString error;
        if (!GrayEngine::ProtocolReplay::loadCapture(capturePath, &capture, &error)) {
            qCritical().noquote() << error;
            return 1;
        }
        for (const GrayEngine::CaptureEvent& event : capture.events) {
            if (event.direction == QStringLiteral("inbound")) inbound.append(event.payload);
        }
    } else {
        QFile fixture(fixturePath);
        if (!fixture.open(QIODevice::ReadOnly)) {
            qCritical().noquote() << QStringLiteral("Could not open fixture: %1").arg(fixturePath);
            return 1;
        }
        inbound = fixture.readAll();
        inbound.replace("\r\n", "\n");
        inbound.replace("\n", "\r\n");
    }

    const QString modeName = optionValue(arguments, QStringLiteral("--mode"), QStringLiteral("fixed"));
    GrayEngine::ProtocolReplay::ChunkMode mode = GrayEngine::ProtocolReplay::ChunkMode::Whole;
    if (modeName == QStringLiteral("fixed")) mode = GrayEngine::ProtocolReplay::ChunkMode::Fixed;
    else if (modeName == QStringLiteral("random")) mode = GrayEngine::ProtocolReplay::ChunkMode::SeededRandom;
    else if (modeName != QStringLiteral("whole")) {
        qCritical("--mode must be whole, fixed, or random");
        return 2;
    }
    // The journal is a bounded ring (2048 events); the per-chunk drain below
    // must keep up with it, so cap the bytes parsed between drains.
    const int chunkSize = qBound(64, optionValue(arguments, QStringLiteral("--chunk-size"),
                                                 QStringLiteral("4096")).toInt(), 65536);
    const quint32 seed = optionValue(arguments, QStringLiteral("--seed"), QStringLiteral("1")).toUInt();
    if (mode == GrayEngine::ProtocolReplay::ChunkMode::Whole &&
        inbound.size() > 65536) {
        qCritical("session-replay: --mode whole exceeds the journal drain window "
                  "for payloads over 64KB; use fixed or random chunking.");
        return 2;
    }

    const QString transcriptPath = optionValue(arguments, QStringLiteral("--transcript"));
    QFile transcript(transcriptPath);
    if (!transcriptPath.isEmpty() &&
        !transcript.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        qCritical().noquote() << QStringLiteral("Could not open transcript for writing: %1")
                                     .arg(transcriptPath);
        return 1;
    }

    GrayEngine::HeadlessConnection connection;
    connection.engineSession()->setAutomaticSkillBootstrap(false);
    GrayEngine::ResponseJournal* journal = connection.engineSession()->responseJournal();

    QCryptographicHash transcriptHash(QCryptographicHash::Sha256);
    QCryptographicHash textHash(QCryptographicHash::Sha256);
    qint64 lastSequence = 0;
    qint64 eventCount = 0;
    qint64 textEvents = 0;
    QJsonArray commands;
    bool dataLoss = false;

    const auto drain = [&]() {
        if (journal->hasDataLossAfter(lastSequence)) {
            dataLoss = true;
            return;
        }
        const QList<GrayEngine::ResponseEvent> events = journal->eventsAfter(lastSequence);
        for (const GrayEngine::ResponseEvent& event : events) {
            lastSequence = event.sequence;
            const QByteArray line =
                QJsonDocument(responseEventJson(event)).toJson(QJsonDocument::Compact) + '\n';
            transcriptHash.addData(line);
            if (transcript.isOpen()) transcript.write(line);
            if (event.kind == GrayEngine::ResponseEventKind::Text) {
                textHash.addData(event.renderedText.toUtf8());
                ++textEvents;
            }
            if (event.kind == GrayEngine::ResponseEventKind::CommandDispatched)
                commands.append(event.commandText);
            ++eventCount;
        }
    };

    QElapsedTimer timer;
    timer.start();
    const QList<QByteArray> chunks =
        GrayEngine::ProtocolReplay::chunks(inbound, mode, chunkSize, seed);
    for (const QByteArray& chunk : chunks) {
        connection.parser()->processReplayData(chunk);
        drain();
        if (dataLoss) break;
    }
    // Let deferred zero-length timers (dispatcher re-arm, deferred stops)
    // fire, then drain until the journal is quiet.
    for (int round = 0; round < 50 && !dataLoss; ++round) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
        const qint64 before = lastSequence;
        drain();
        if (lastSequence == before && round >= 2) break;
    }
    if (transcript.isOpen()) transcript.close();
    if (dataLoss) {
        qCritical("session-replay: response journal overflowed between drains; "
                  "reduce --chunk-size.");
        return 1;
    }

    const QString transcriptDigest = QString::fromLatin1(transcriptHash.result().toHex());
    const QString textDigest = QString::fromLatin1(textHash.result().toHex());
    const QString expectedTranscript =
        optionValue(arguments, QStringLiteral("--expect-transcript-digest")).toLower();
    const QString expectedText =
        optionValue(arguments, QStringLiteral("--expect-text-digest")).toLower();
    const bool transcriptMismatch =
        !expectedTranscript.isEmpty() && expectedTranscript != transcriptDigest;
    const bool textMismatch = !expectedText.isEmpty() && expectedText != textDigest;

    QJsonObject result;
    result.insert(QStringLiteral("operation"), QStringLiteral("session-replay"));
    result.insert(QStringLiteral("status"),
                  transcriptMismatch || textMismatch ? QStringLiteral("digest-mismatch")
                                                     : QStringLiteral("ok"));
    result.insert(QStringLiteral("mode"), modeName);
    result.insert(QStringLiteral("seed"), static_cast<double>(seed));
    result.insert(QStringLiteral("chunk_size"), chunkSize);
    result.insert(QStringLiteral("chunks"), chunks.size());
    result.insert(QStringLiteral("inbound_bytes"), inbound.size());
    result.insert(QStringLiteral("events"), static_cast<double>(eventCount));
    result.insert(QStringLiteral("text_events"), static_cast<double>(textEvents));
    result.insert(QStringLiteral("commands"), commands);
    result.insert(QStringLiteral("transcript_sha256"), transcriptDigest);
    result.insert(QStringLiteral("text_sha256"), textDigest);
    if (transcriptMismatch)
        result.insert(QStringLiteral("expected_transcript_sha256"), expectedTranscript);
    if (textMismatch)
        result.insert(QStringLiteral("expected_text_sha256"), expectedText);
    result.insert(QStringLiteral("elapsed_ms"), timer.elapsed());
    result.insert(QStringLiteral("state"), stateJson(*connection.state()));
    writeJson(result);
    return transcriptMismatch || textMismatch ? 1 : 0;
}

struct LuaRuntime {
    GrayEngine::CommandRouter router;
    GrayEngine::SessionState state;
    GrayEngine::LuaEngine lua;

    LuaRuntime() : lua(&router, &state) {}
};

int memory(const QStringList& arguments) {
    const int count = qMax(1, optionValue(arguments, QStringLiteral("--states"), QStringLiteral("6")).toInt());
    const quint64 privateBefore = privateBytes();
    const quint64 workingBefore = workingSetBytes();
    std::vector<std::unique_ptr<LuaRuntime>> runtimes;
    runtimes.reserve(static_cast<size_t>(count));
    for (int index = 0; index < count; ++index) {
        runtimes.emplace_back(new LuaRuntime());
    }
    const quint64 privateAfter = privateBytes();
    const quint64 workingAfter = workingSetBytes();
    QJsonObject result;
    result.insert(QStringLiteral("operation"), QStringLiteral("memory"));
    result.insert(QStringLiteral("status"), QStringLiteral("ok"));
    result.insert(QStringLiteral("lua_states"), count);
    result.insert(QStringLiteral("private_before_bytes"), static_cast<double>(privateBefore));
    result.insert(QStringLiteral("private_after_bytes"), static_cast<double>(privateAfter));
    result.insert(QStringLiteral("private_delta_bytes"), static_cast<double>(privateAfter - privateBefore));
    result.insert(QStringLiteral("private_delta_per_state_bytes"),
                  static_cast<double>((privateAfter - privateBefore) / static_cast<quint64>(count)));
    result.insert(QStringLiteral("working_set_before_bytes"), static_cast<double>(workingBefore));
    result.insert(QStringLiteral("working_set_after_bytes"), static_cast<double>(workingAfter));
    result.insert(QStringLiteral("working_set_delta_bytes"), static_cast<double>(workingAfter - workingBefore));
    writeJson(result);
    return 0;
}

int matchBench(const QStringList& arguments) {
    const int iterations = qBound(1, optionValue(arguments, QStringLiteral("--iterations"),
                                                  QStringLiteral("100000")).toInt(), 10000000);
    GrayEngine::NativeMatcher matcher;
    const QString pattern = QStringLiteral("Room Number:\\s*(\\d+)");
    const QString input = QStringLiteral("Room Number: 2030044");
    GrayEngine::NativeMatchResult warmup = matcher.match(pattern, input);
    if (!warmup.valid || !warmup.matched) {
        qCritical("Native matcher warmup failed.");
        return 1;
    }
    int matches = 0;
    QElapsedTimer timer;
    timer.start();
    for (int index = 0; index < iterations; ++index) {
        if (matcher.match(pattern, input).matched) ++matches;
    }
    const qint64 elapsed = qMax<qint64>(1, timer.elapsed());
    QJsonObject result;
    result.insert(QStringLiteral("operation"), QStringLiteral("match-bench"));
    result.insert(QStringLiteral("status"), QStringLiteral("ok"));
    result.insert(QStringLiteral("iterations"), iterations);
    result.insert(QStringLiteral("matches"), matches);
    result.insert(QStringLiteral("cache_entries"), matcher.cacheSize());
    result.insert(QStringLiteral("elapsed_ms"), elapsed);
    result.insert(QStringLiteral("matches_per_second"),
                  static_cast<double>(static_cast<qint64>(iterations) * 1000 / elapsed));
    writeJson(result);
    return matches == iterations && matcher.cacheSize() == 1 ? 0 : 1;
}

int load(const QStringList& arguments) {
    const int count = qBound(1, optionValue(arguments, QStringLiteral("--connections"), QStringLiteral("6")).toInt(), 256);
    const int messages = qBound(1, optionValue(arguments, QStringLiteral("--messages"), QStringLiteral("100")).toInt(), 100000);
    const bool traceLifecycle = arguments.contains(QStringLiteral("--trace-lifecycle"));
#ifdef Q_OS_WIN
    if (traceLifecycle) {
        SetUnhandledExceptionFilter(reportLoadCrash);
        fprintf(stderr, "load-trace|stage=main-thread|thread=%lu\n",
                static_cast<unsigned long>(GetCurrentThreadId()));
        const char* modules[] = {
            nullptr, "Qt5Core.dll", "Qt5Xml.dll", "Qt5Network.dll",
            "libstdc++-6.dll", "libgcc_s_seh-1.dll"
        };
        for (const char* module : modules) {
            fprintf(stderr, "load-trace|module=%s|base=%p\n",
                    module != nullptr ? module : "EngineDevLab.exe",
                    GetModuleHandleA(module));
        }
        fflush(stderr);
    }
#endif
    const auto traceStage = [traceLifecycle](const char* stage) {
        if (traceLifecycle) QTextStream(stderr) << "load-trace|stage=" << stage << endl;
    };
    traceStage("entered");
    QTcpServer server;
    if (!server.listen(QHostAddress::LocalHost)) {
        qCritical().noquote() << server.errorString();
        return 1;
    }
    traceStage("listening");
    // Signal callbacks retain a reference to these counters. Declare them
    // before their connection owners so reverse destruction disconnects and
    // destroys every sender while the captured storage is still alive.
    std::vector<int> promptCounts(static_cast<size_t>(count), 0);
    std::vector<std::unique_ptr<GrayEngine::HeadlessConnection>> connections;
    connections.reserve(static_cast<size_t>(count));
    for (int index = 0; index < count; ++index) {
        connections.emplace_back(new GrayEngine::HeadlessConnection());
        QObject::connect(connections.back()->parserBridge(),
                         &GrayEngine::ParserSignalBridge::promptReceived,
                         [index, &promptCounts]() {
                             ++promptCounts.at(static_cast<size_t>(index));
        });
        connections.back()->open(QStringLiteral("127.0.0.1"), server.serverPort());
    }
    traceStage("clients-opened");
    if (!waitUntil([&server, count]() { return server.hasPendingConnections() || count == 0; }, 5000)) {
        qCritical("Timed out waiting for local connections.");
        return 1;
    }
    QList<QTcpSocket*> peers;
    if (!waitUntil([&server, &peers, count]() {
            while (server.hasPendingConnections()) peers.append(server.nextPendingConnection());
            return peers.size() == count;
        }, 5000)) {
        qCritical("Timed out accepting local connections.");
        return 1;
    }
    traceStage("peers-accepted");
    for (QTcpSocket* peer : peers) peer->readAll();

    const QByteArray payload("load event\r\n<prompt time='1665949176'>&gt;</prompt>\r\n");
    const quint64 totalBytes = static_cast<quint64>(payload.size()) *
                               static_cast<quint64>(messages) * static_cast<quint64>(count);
    QElapsedTimer timer;
    timer.start();
    for (QTcpSocket* peer : peers) {
        for (int message = 0; message < messages; ++message) peer->write(payload);
        peer->flush();
    }
    traceStage("payload-flushed");
    const bool completed = waitUntil([&promptCounts, messages]() {
        for (const int countForConnection : promptCounts) {
            if (countForConnection < messages) return false;
        }
        return true;
    }, 10000);
    traceStage(completed ? "prompts-complete" : "prompts-timeout");
    const qint64 elapsed = qMax<qint64>(1, timer.elapsed());
    for (const auto& connection : connections) connection->close();
    traceStage("client-close-requested");
    for (QTcpSocket* peer : peers) peer->close();
    traceStage("peer-close-requested");
    if (!completed) {
        qCritical("Synthetic load did not reach prompt state for every connection.");
        return 1;
    }
    QJsonObject result;
    result.insert(QStringLiteral("operation"), QStringLiteral("load"));
    result.insert(QStringLiteral("status"), QStringLiteral("ok"));
    result.insert(QStringLiteral("connections"), count);
    result.insert(QStringLiteral("messages_per_connection"), messages);
    result.insert(QStringLiteral("total_bytes"), static_cast<double>(totalBytes));
    result.insert(QStringLiteral("elapsed_ms"), elapsed);
    result.insert(QStringLiteral("bytes_per_second"), static_cast<double>(totalBytes * 1000 / elapsed));
    writeJson(result);
    traceStage("result-written");
    return 0;
}

int capturePrivate(const QStringList& arguments) {
    if (!arguments.contains(QStringLiteral("--acknowledge-private-capture"))) {
        qCritical("capture-private requires --acknowledge-private-capture");
        return 2;
    }
    const QString host = optionValue(arguments, QStringLiteral("--upstream-host"));
    const quint16 upstreamPort = optionValue(arguments, QStringLiteral("--upstream-port")).toUShort();
    const quint16 listenPort = optionValue(arguments, QStringLiteral("--listen-port"), QStringLiteral("0")).toUShort();
    const QString output = QFileInfo(optionValue(arguments, QStringLiteral("--output"))).absoluteFilePath();
    const QString normalizedOutput = QDir::fromNativeSeparators(output).toLower();
    if (host.isEmpty() || upstreamPort == 0 || output.isEmpty()) {
        qCritical("capture-private requires --upstream-host, --upstream-port, and --output");
        return 2;
    }
    if (normalizedOutput.contains(QStringLiteral("/tests/fixtures/"))) {
        qCritical("Unsanitized private captures cannot be written into tests/fixtures.");
        return 2;
    }
    const int seconds = qBound(1, optionValue(arguments, QStringLiteral("--capture-seconds"),
                                               QStringLiteral("300")).toInt(), 86400);
    GrayEngine::CaptureProxy proxy;
    QString error;
    if (!proxy.start(host, upstreamPort, listenPort, output,
                     optionValue(arguments, QStringLiteral("--description"),
                                 QStringLiteral("private unsanitized capture")), &error)) {
        qCritical().noquote() << error;
        return 1;
    }
    qInfo().noquote() << QStringLiteral("capture-private listening on 127.0.0.1:%1; output=%2; sanitized=false")
                         .arg(proxy.listenPort()).arg(output);
    QObject::connect(&proxy, &GrayEngine::CaptureProxy::finished,
                     [&output](bool success, const QString& message, int events, qint64 bytes) {
        QJsonObject result;
        result.insert(QStringLiteral("operation"), QStringLiteral("capture-private"));
        result.insert(QStringLiteral("status"), success ? QStringLiteral("ok") : QStringLiteral("error"));
        result.insert(QStringLiteral("sanitized"), false);
        result.insert(QStringLiteral("output"), output);
        result.insert(QStringLiteral("events"), events);
        result.insert(QStringLiteral("bytes"), static_cast<double>(bytes));
        result.insert(QStringLiteral("message"), message);
        writeJson(result);
        QCoreApplication::exit(success ? 0 : 1);
    });
    QTimer::singleShot(seconds * 1000, &proxy, [&proxy]() {
        proxy.stop(QStringLiteral("capture duration elapsed"));
    });
    return QCoreApplication::exec();
}

QJsonObject captureWorkflowJson(const QString& operation,
                                const GrayEngine::CaptureWorkflowResult& workflow) {
    QJsonObject result;
    result.insert(QStringLiteral("operation"), operation);
    result.insert(QStringLiteral("status"), QStringLiteral("ok"));
    result.insert(QStringLiteral("output"), workflow.outputPath);
    result.insert(QStringLiteral("sha256"), workflow.sha256);
    result.insert(QStringLiteral("source_sha256"), workflow.sourceSha256);
    result.insert(QStringLiteral("sanitization_plan_sha256"),
                  workflow.sanitizationPlanSha256);
    result.insert(QStringLiteral("events"), workflow.events);
    result.insert(QStringLiteral("redactions"), workflow.redactions);
    return result;
}

int sanitizeCapture(const QStringList& arguments) {
    if (!arguments.contains(QStringLiteral("--acknowledge-reviewed-plan"))) {
        qCritical("sanitize-capture requires --acknowledge-reviewed-plan");
        return 2;
    }
    const QString input = optionValue(arguments, QStringLiteral("--input"));
    const QString plan = optionValue(arguments, QStringLiteral("--plan"));
    const QString output = optionValue(arguments, QStringLiteral("--output"));
    if (input.isEmpty() || plan.isEmpty() || output.isEmpty()) {
        qCritical("sanitize-capture requires --input, --plan, and --output");
        return 2;
    }
    GrayEngine::CaptureWorkflowResult result;
    QString error;
    if (!GrayEngine::CaptureWorkflow::sanitizeCapture(
            input, plan, output, true, &result, &error)) {
        qCritical().noquote() << error;
        return 1;
    }
    writeJson(captureWorkflowJson(QStringLiteral("sanitize-capture"), result));
    return 0;
}

int promoteCapture(const QStringList& arguments) {
    if (!arguments.contains(QStringLiteral("--acknowledge-reviewed-promotion"))) {
        qCritical("promote-capture requires --acknowledge-reviewed-promotion");
        return 2;
    }
    const QString capture = optionValue(arguments, QStringLiteral("--capture"));
    const QString review = optionValue(arguments, QStringLiteral("--review"));
    const QString manifest = optionValue(arguments, QStringLiteral("--manifest"));
    if (capture.isEmpty() || review.isEmpty() || manifest.isEmpty()) {
        qCritical("promote-capture requires --capture, --review, and --manifest");
        return 2;
    }
    GrayEngine::CaptureWorkflowResult result;
    QString error;
    if (!GrayEngine::CaptureWorkflow::promoteCapture(
            capture, review, manifest, true, &result, &error)) {
        qCritical().noquote() << error;
        return 1;
    }
    writeJson(captureWorkflowJson(QStringLiteral("promote-capture"), result));
    return 0;
}

bool loadLabReport(const QString& path, QHash<QString, QJsonObject>* operations, QString* error) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        if (error) *error = QStringLiteral("Could not open lab report: %1").arg(path);
        return false;
    }
    int lineNumber = 0;
    while (!file.atEnd()) {
        const QByteArray line = file.readLine().trimmed();
        ++lineNumber;
        if (line.isEmpty()) continue;
        QJsonParseError parseError;
        const QJsonDocument document = QJsonDocument::fromJson(line, &parseError);
        const QJsonObject row = document.object();
        const QJsonObject result = row.value(QStringLiteral("result")).toObject();
        const QString operation = result.value(QStringLiteral("operation")).toString();
        if (parseError.error != QJsonParseError::NoError || !document.isObject() || operation.isEmpty()) {
            if (error) *error = QStringLiteral("Invalid lab report row %1 in %2").arg(lineNumber).arg(path);
            return false;
        }
        operations->insert(operation, result);
    }
    return true;
}

int compareReports(const QStringList& arguments) {
    const QString baselinePath = optionValue(arguments, QStringLiteral("--baseline"));
    const QString currentPath = optionValue(arguments, QStringLiteral("--current"));
    if (baselinePath.isEmpty() || currentPath.isEmpty()) {
        qCritical("compare-reports requires --baseline PATH and --current PATH");
        return 2;
    }
    QHash<QString, QJsonObject> baseline;
    QHash<QString, QJsonObject> current;
    QString error;
    if (!loadLabReport(baselinePath, &baseline, &error) ||
        !loadLabReport(currentPath, &current, &error)) {
        QTextStream(stderr) << error << endl;
        return 1;
    }
    if (!baseline.contains(QStringLiteral("memory")) || !current.contains(QStringLiteral("memory")) ||
        !baseline.contains(QStringLiteral("load")) || !current.contains(QStringLiteral("load"))) {
        QTextStream(stderr) << "Both reports must contain memory and load operations." << endl;
        return 1;
    }
    const QJsonObject baselineMemory = baseline.value(QStringLiteral("memory"));
    const QJsonObject currentMemory = current.value(QStringLiteral("memory"));
    const QJsonObject baselineLoad = baseline.value(QStringLiteral("load"));
    const QJsonObject currentLoad = current.value(QStringLiteral("load"));
    const bool memoryComparable = baselineMemory.value(QStringLiteral("lua_states")) ==
                                  currentMemory.value(QStringLiteral("lua_states"));
    const bool loadComparable = baselineLoad.value(QStringLiteral("connections")) ==
                                currentLoad.value(QStringLiteral("connections")) &&
                                baselineLoad.value(QStringLiteral("messages_per_connection")) ==
                                currentLoad.value(QStringLiteral("messages_per_connection"));
    const double baselinePerState = baselineMemory.value(QStringLiteral("private_delta_per_state_bytes")).toDouble();
    const double currentPerState = currentMemory.value(QStringLiteral("private_delta_per_state_bytes")).toDouble();
    const double baselineThroughput = baselineLoad.value(QStringLiteral("bytes_per_second")).toDouble();
    const double currentThroughput = currentLoad.value(QStringLiteral("bytes_per_second")).toDouble();
    QJsonObject memoryComparison;
    memoryComparison.insert(QStringLiteral("comparable"), memoryComparable);
    memoryComparison.insert(QStringLiteral("baseline_private_per_state_bytes"), baselinePerState);
    memoryComparison.insert(QStringLiteral("current_private_per_state_bytes"), currentPerState);
    memoryComparison.insert(QStringLiteral("delta_private_per_state_bytes"), currentPerState - baselinePerState);
    QJsonObject loadComparison;
    loadComparison.insert(QStringLiteral("comparable"), loadComparable);
    loadComparison.insert(QStringLiteral("baseline_bytes_per_second"), baselineThroughput);
    loadComparison.insert(QStringLiteral("current_bytes_per_second"), currentThroughput);
    loadComparison.insert(QStringLiteral("delta_percent"), baselineThroughput == 0.0 ? 0.0 :
                          ((currentThroughput - baselineThroughput) / baselineThroughput) * 100.0);
    QJsonObject result;
    result.insert(QStringLiteral("operation"), QStringLiteral("compare-reports"));
    result.insert(QStringLiteral("status"), QStringLiteral("ok"));
    result.insert(QStringLiteral("memory"), memoryComparison);
    result.insert(QStringLiteral("load"), loadComparison);
    if (baseline.contains(QStringLiteral("match-bench")) &&
        current.contains(QStringLiteral("match-bench"))) {
        const QJsonObject baselineMatch = baseline.value(QStringLiteral("match-bench"));
        const QJsonObject currentMatch = current.value(QStringLiteral("match-bench"));
        const double baselineRate = baselineMatch.value(QStringLiteral("matches_per_second")).toDouble();
        const double currentRate = currentMatch.value(QStringLiteral("matches_per_second")).toDouble();
        QJsonObject matchComparison;
        matchComparison.insert(QStringLiteral("comparable"),
                               baselineMatch.value(QStringLiteral("iterations")) ==
                               currentMatch.value(QStringLiteral("iterations")));
        matchComparison.insert(QStringLiteral("baseline_matches_per_second"), baselineRate);
        matchComparison.insert(QStringLiteral("current_matches_per_second"), currentRate);
        matchComparison.insert(QStringLiteral("delta_percent"), baselineRate == 0.0 ? 0.0 :
                               ((currentRate - baselineRate) / baselineRate) * 100.0);
        result.insert(QStringLiteral("matching"), matchComparison);
    }
    result.insert(QStringLiteral("thresholds_enforced"), false);
    writeJson(result);
    return 0;
}

// Offline check of the shared Lua libraries: loads every lib in the
// directory (exactly as the engine does before each script run) and
// optionally runs a probe script against them. A syntax error in any
// library breaks EVERY script, so this gate runs before shipping lib
// edits — no live session needed.
int checkLibraries(const QStringList& arguments) {
    const QString directory = optionValue(arguments, QStringLiteral("--libraries"));
    if (directory.isEmpty()) {
        qCritical("check-libraries requires --libraries PATH");
        return 2;
    }
    GrayEngine::CommandRouter router;
    GrayEngine::SessionState state;
    GrayEngine::LuaEngine engine(&router, &state);
    engine.setLibraryDirectory(directory);

    QString probe = QStringLiteral("return");
    const QString probePath = optionValue(arguments, QStringLiteral("--probe"));
    if (!probePath.isEmpty()) {
        QFile file(probePath);
        if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
            qCritical().noquote() << QStringLiteral("Could not open probe: %1").arg(probePath);
            return 2;
        }
        probe = QString::fromUtf8(file.readAll());
    }

    QStringList output;
    QObject::connect(&engine, &GrayEngine::LuaEngine::scriptOutput,
                     [&output](const QString& text) { output.append(text); });
    QString error;
    const bool ok = engine.run(probe, &error);

    QJsonObject result;
    result.insert(QStringLiteral("operation"), QStringLiteral("check-libraries"));
    result.insert(QStringLiteral("status"), ok ? QStringLiteral("ok") : QStringLiteral("error"));
    result.insert(QStringLiteral("libraries"), directory);
    if (!ok) result.insert(QStringLiteral("error"), error);
    if (!output.isEmpty()) result.insert(QStringLiteral("output"), stringArray(output));
    writeJson(result);
    return ok ? 0 : 1;
}

// Load an engine.yaml through the REAL UserConfigurationService (the
// same validation the GUI's Configuration Studio and EngineHost run at
// startup) and report the exact diagnostic. --schema/--scripts select
// the GUI's packaged Studio schema; omitted, the built-in schema is
// used (EngineHost parity).
int checkConfiguration(const QStringList& arguments) {
    QCommandLineParser parser;
    parser.addOption({QStringLiteral("file"),
                      QStringLiteral("engine.yaml to validate"),
                      QStringLiteral("path")});
    parser.addOption({QStringLiteral("schema"),
                      QStringLiteral("configuration-studio.yaml path"),
                      QStringLiteral("path")});
    parser.addOption({QStringLiteral("scripts"),
                      QStringLiteral("scripts directory for manifests"),
                      QStringLiteral("path")});
    parser.parse(arguments);

    const QString filePath = parser.value(QStringLiteral("file"));
    if (filePath.isEmpty() || !QFileInfo::exists(filePath)) {
        qCritical().noquote()
            << QStringLiteral("check-configuration: --file not found: %1")
               .arg(filePath);
        return 2;
    }

    QList<GrayEngine::ConfigurationFieldSchema> fields;
    QString schemaSource = QStringLiteral("built-in");
    const QString schemaPath = parser.value(QStringLiteral("schema"));
    if (!schemaPath.isEmpty()) {
        QString schemaError;
        fields = GrayEngine::userConfigurationSchema(
            schemaPath, parser.value(QStringLiteral("scripts")), &schemaError);
        schemaSource = schemaPath;
        if (!schemaError.isEmpty())
            schemaSource += QStringLiteral(" (schema error: ") + schemaError
                + QLatin1Char(')');
    } else {
        fields = GrayEngine::builtInUserConfigurationSchema();
    }

    GrayEngine::UserConfigurationService service(filePath, fields);
    const GrayEngine::ConfigurationReloadResult loaded = service.reload();

    QJsonObject result;
    result.insert(QStringLiteral("operation"),
                  QStringLiteral("check-configuration"));
    result.insert(QStringLiteral("file"), filePath);
    result.insert(QStringLiteral("schema"), schemaSource);
    result.insert(QStringLiteral("field_count"), fields.size());
    result.insert(QStringLiteral("status"),
                  loaded.loaded ? QStringLiteral("ok")
                                : QStringLiteral("error"));
    if (!loaded.loaded) {
        result.insert(QStringLiteral("error"), loaded.error);
        result.insert(QStringLiteral("line"), loaded.line);
        result.insert(QStringLiteral("column"), loaded.column);
    }
    writeJson(result);
    return loaded.loaded ? 0 : 1;
}

// Offline run of the Lua configuration checks (scripts/lib/95-validation.lua,
// what `.validate` and the Studio's Save check run) over an engine.yaml,
// for every character or the ones named. Same schema, same libraries, the
// gear and master-train providers; no map here (room numbers report
// "cannot be checked"), no game. One JSON object: findings per character.
int validateConfiguration(const QStringList& arguments) {
    QCommandLineParser parser;
    parser.addOption({QStringLiteral("file"),
                      QStringLiteral("engine.yaml to check"),
                      QStringLiteral("path")});
    parser.addOption({QStringLiteral("schema"),
                      QStringLiteral("configuration-studio.yaml path"),
                      QStringLiteral("path")});
    parser.addOption({QStringLiteral("scripts"),
                      QStringLiteral("scripts directory (manifests + lib)"),
                      QStringLiteral("path")});
    parser.addOption({QStringLiteral("characters"),
                      QStringLiteral("comma-separated character ids (default: all)"),
                      QStringLiteral("names")});
    parser.addOption({QStringLiteral("travel-pack"),
                      QStringLiteral("travel-map.sqlite3 so room numbers are checked"),
                      QStringLiteral("path")});
    parser.parse(arguments);

    const QString filePath = parser.value(QStringLiteral("file"));
    const QString scripts = parser.value(QStringLiteral("scripts"));
    if (filePath.isEmpty() || !QFileInfo::exists(filePath) || scripts.isEmpty()) {
        qCritical("validate-configuration requires --file ENGINE.yaml --scripts DIR");
        return 2;
    }
    GrayEngine::TravelPackRuntime travelPack;
    bool graphLoaded = false;
    const QString travelPackPath = parser.value(QStringLiteral("travel-pack"));
    if (!travelPackPath.isEmpty()) {
        graphLoaded = QFileInfo::exists(travelPackPath)
            && travelPack.load(travelPackPath).ok;
        if (!graphLoaded) {
            qCritical().noquote() << QStringLiteral(
                "validate-configuration: travel pack could not be loaded: %1")
                .arg(travelPackPath);
            return 2;
        }
    }
    QString schemaError;
    const QList<GrayEngine::ConfigurationFieldSchema> fields =
        GrayEngine::userConfigurationSchema(
            parser.value(QStringLiteral("schema")), scripts, &schemaError);
    GrayEngine::UserConfigurationService service(filePath, fields);
    const GrayEngine::ConfigurationReloadResult loaded = service.reload();

    QJsonObject result;
    result.insert(QStringLiteral("operation"),
                  QStringLiteral("validate-configuration"));
    result.insert(QStringLiteral("file"), filePath);
    if (!schemaError.isEmpty())
        result.insert(QStringLiteral("schema_error"), schemaError);
    if (!loaded.loaded) {
        result.insert(QStringLiteral("status"), QStringLiteral("error"));
        result.insert(QStringLiteral("error"), loaded.error);
        writeJson(result);
        return 1;
    }

    QStringList characters = parser.value(QStringLiteral("characters"))
        .split(QLatin1Char(','), QString::SkipEmptyParts);
    if (characters.isEmpty()) characters = service.characterIds();
    const QString libraries = QDir(scripts).filePath(QStringLiteral("lib"));
    QJsonObject findings;
    int total = 0;
    bool ok = true;
    for (const QString& characterId : characters) {
        GrayEngine::CommandRouter router;
        GrayEngine::SessionState state;
        GrayEngine::LuaEngine engine(&router, &state);
        engine.setLibraryDirectory(libraries);
        engine.setConfigurationService(
            &service, QStringLiteral("character:") + characterId);
        GrayEngine::UserConfigurationService* servicePointer = &service;
        engine.setGearProvider([servicePointer, characterId]() {
            return servicePointer->gearConfiguration(characterId);
        });
        engine.setMasterTrainProvider([servicePointer, characterId]() {
            return servicePointer->masterTrainConfiguration(characterId);
        });
        if (graphLoaded) engine.setTravelGraph(&travelPack.graph());
        // Only the findings: libraries print their own notices too.
        QStringList lines;
        const QString marker = QStringLiteral("CONFIG|");
        QObject::connect(&engine, &GrayEngine::LuaEngine::scriptOutput,
                         [&lines, marker](const QString& text) {
            if (text.startsWith(marker)) lines.append(text.mid(marker.size()));
        });
        QString error;
        const bool ran = engine.run(QStringLiteral(
            "local findings = dr.validation.run()\n"
            "for _, finding in ipairs(findings) do\n"
            "  dr.log('CONFIG|' .. dr.validation.format(finding))\n"
            "end\n"), &error);
        if (!ran) {
            ok = false;
            lines.prepend(QStringLiteral("CHECK FAILED: ") + error);
        }
        total += lines.size();
        findings.insert(characterId, stringArray(lines));
    }
    result.insert(QStringLiteral("status"),
                  ok ? QStringLiteral("ok") : QStringLiteral("error"));
    result.insert(QStringLiteral("finding_count"), total);
    result.insert(QStringLiteral("findings"), findings);
    writeJson(result);
    return ok ? 0 : 1;
}

void usage() {
    QTextStream(stderr)
        << "EngineDevLab commands:\n"
        << "  check-configuration --file ENGINE.yaml [--schema STUDIO.yaml --scripts DIR]\n"
        << "  validate-configuration --file ENGINE.yaml --scripts DIR [--schema STUDIO.yaml] [--characters A,B] [--travel-pack travel-map.sqlite3]\n"
        << "  check-libraries --libraries PATH [--probe SCRIPT.lua]\n"
        << "  validate-fixtures --manifest PATH\n"
        << "  verify-replays --manifest PATH\n"
        << "  replay (--fixture PATH | --capture PATH) [--mode whole|fixed|random] [--chunk-size N] [--seed N]\n"
        << "  session-replay (--fixture PATH | --capture PATH) [--mode whole|fixed|random] [--chunk-size N] [--seed N]\n"
        << "                 [--transcript OUT.jsonl] [--expect-transcript-digest HEX] [--expect-text-digest HEX]\n"
        << "  memory [--states N]\n"
        << "  match-bench [--iterations N]\n"
        << "  load [--connections N] [--messages N] [--trace-lifecycle]\n"
        << "  capture-private --acknowledge-private-capture --upstream-host HOST --upstream-port PORT --output PATH [--listen-port PORT] [--capture-seconds N]\n"
        << "  sanitize-capture --acknowledge-reviewed-plan --input PRIVATE.jsonl --plan PLAN.json --output SANITIZED.jsonl\n"
        << "  promote-capture --acknowledge-reviewed-promotion --capture SANITIZED.jsonl --review REVIEW.json --manifest MANIFEST.json\n"
        << "  compare-reports --baseline PATH --current PATH\n";
}

} // namespace

int main(int argc, char* argv[]) {
    GrayEngine::configureQtRuntimeSafety();
    QCoreApplication application(argc, argv);
    const QStringList arguments = application.arguments();
    if (arguments.size() < 2) {
        usage();
        return 2;
    }
    const QString command = arguments.at(1);
    if (command == QStringLiteral("check-configuration"))
        return checkConfiguration(arguments);
    if (command == QStringLiteral("validate-configuration"))
        return validateConfiguration(arguments);
    if (command == QStringLiteral("check-libraries")) return checkLibraries(arguments);
    if (command == QStringLiteral("validate-fixtures")) return validateFixtures(arguments);
    if (command == QStringLiteral("verify-replays")) return verifyReplays(arguments);
    if (command == QStringLiteral("replay")) return replay(arguments);
    if (command == QStringLiteral("session-replay")) return sessionReplay(arguments);
    if (command == QStringLiteral("schema")) return schema(arguments);
    if (command == QStringLiteral("memory")) return memory(arguments);
    if (command == QStringLiteral("match-bench")) return matchBench(arguments);
    if (command == QStringLiteral("load")) return load(arguments);
    if (command == QStringLiteral("capture-private")) return capturePrivate(arguments);
    if (command == QStringLiteral("sanitize-capture")) return sanitizeCapture(arguments);
    if (command == QStringLiteral("promote-capture")) return promoteCapture(arguments);
    if (command == QStringLiteral("compare-reports")) return compareReports(arguments);
    usage();
    return 2;
}
