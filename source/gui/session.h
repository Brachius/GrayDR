#ifndef SESSION_H
#define SESSION_H

#include <QObject>
#include <QList>
#include <QStringList>
#include <QMetaObject>
#include <QVariant>

#include <functional>

#include "responsepresentationqueue.h"
#include "../engine/modulestatusregistry.h"
#include "../engine/reconnectcontroller.h"
#include "../engine/drawnmap.h"
#include "mappicturewindow.h"
#include "mapcomposer.h"

class QTimer;

class MainWindow;
class TcpClient;
class XmlParserThread;
class Lich;
class GameDataContainer;
class MapPictureWindow;
class LnetClient;

class QThread;

namespace GrayEngine {
class EngineSession;
class PackagedGameDataRuntime;
class ParserSignalBridge;
class SessionLogger;
class RoomMarkWatcher;
class TravelSession;
class UserConfigurationService;
}

class Session : public QObject {
    Q_OBJECT
public:
    Session(MainWindow* parent, bool debug);
    ~Session() override;

    TcpClient* getTcpClient();
    GrayEngine::EngineSession* getEngineSession();
    bool submitCommand(QString text, bool scripted);
    void configureLogger(GrayEngine::UserConfigurationService* configuration,
                         const QString& characterId);

    // Returns false when the socket could not connect (a reconnect
    // attempt then counts as failed).
    bool openConnection(QString host, QString port, QString key);
    void openLocalConnection(QString port);

    // Automatic reconnect (2026-09-12). The user asked this window to
    // close or exit: its coming disconnect is never retried.
    void noteUserClose();
    // The Sessions launcher could not authenticate a reconnect attempt.
    void reconnectAttemptFailed(const QString& reason);
    GrayEngine::ReconnectController* reconnectController() {
        return reconnect_;
    }

public slots:
    void unstuck();
    void reloadLoggerSettings();

private slots:
    // Community map window (.map). The window is a dumb view; Session
    // resolves the picture and the room boxes from the travel pack.
    void openMapWindow(QString argument);
    void refreshMapWindow();
    // The room you are in for the map: the game's number, or an event
    // room's key (h249...) when the game sends "(**)"; 0 when unknown.
    qint64 currentMapRoom();
    void travelToMapRoom(qint64 roomId);
    // The arrow boxes: show a neighbouring picture (or "drawn:<room>" for
    // a neighbour with no picture) until the character arrives on it or
    // "Where I am" is pressed.
    void showMapPicture(QString image);
    void mapHome();
    void onDrawnMapToggled(bool wanted);
    void rememberWaterRooms(QList<qint64> roomIds);
    // An exit tab on the map: send the one command as if typed.
    void onMapCommand(QString command);
    // LNet chat (.chat). The engine owns the word, this owns the client.
    void onChatCommand(QString argument);

private:
    void writeMapLine(const QString& text);
    void showPictureMap(const QString& image, qint64 roomId);
    void showDrawnMapFor(qint64 roomId);
    MapComposer* composer();
    void bindChat();
    void applyChatSettings();
    void maybeAutoConnectChat();
    void writeChatLine(const QString& text);

private slots:
    // The single game-text feed: display first, then the engine.
    void dispatchGameText(QByteArray text, bool prompt);
    // Active Scripts dock: request the engine's status snapshot; the
    // reply renders via renderActiveScripts.
    void refreshActiveScripts();
    void renderActiveScripts(
        QList<GrayEngine::ActiveScriptStatusRow> statusRows);
    // Connect statuses from tcp client
    void connectAvailable(bool);
    void connectStarted();
    void connectSucceeded();
    void writeMessage(QString);

signals:
    void flushCache();

private:
    void writePresentationLines(
        const QList<ResponsePresentationQueue::Line>& lines);
    void bindParserAndClient();
    void bindTravelRuntime();
    void bindToolBar();
    void bindCommandLine();
    void bindWindowFacade();
    void bindWindows();
    void bindMainWindow();
    bool handleLoggerCommand(const QString& text);
    bool persistLoggerSetting(const QString& fieldId, const QVariant& value,
                              QString* error);
    void writeLoggerMessage(const QString& text, bool error = false);
    void rewireLoggerConnections();
    // Automatic login scripts, recomputed once the character's
    // configuration is known.
    void updateAutomaticStartupScripts();

    // Automatic reconnect wiring (GUI thread). The controller owns the
    // policy; these run its requests against the launcher and engine.
    void bindReconnect();
    void handleDisconnected(bool masterTrainWasRunning);
    void startReconnectAttempt(int attempt);
    void runReconnectRecovery();
    void restartMasterTrain();
    void writeReconnectNote(const QString& line);
    bool characterConnectedElsewhere() const;
    GrayEngine::ReconnectController* reconnect_ = nullptr;
    bool reconnectInFlight_ = false;
    // What the reconnect restarts: "master-train" or "zasele".
    QString reconnectScript_;

    Lich* lich;
    TcpClient* tcpClient;
    XmlParserThread* xmlParser;
    GameDataContainer* gameDataContainer;
    GrayEngine::ParserSignalBridge* engineBridge;
    GrayEngine::EngineSession* engineSession;
    GrayEngine::TravelSession* travelSession = nullptr;
    MapPictureWindow* mapWindow = nullptr;
    // Learns water and dark rooms from the game's lines (engine thread).
    GrayEngine::RoomMarkWatcher* roomMarkWatcher = nullptr;
    QString pinnedMapImage;          // a neighbouring picture the user asked for
    qint64 pinnedDrawnRoot = 0;      // or a drawn map rooted elsewhere
    GrayEngine::DrawnMap drawnMap;   // the drawing on screen (kept while you stay inside it)
    MapComposer* mapComposer = nullptr;   // owned; built on first .map
    LnetClient* chatClient = nullptr;
    GrayEngine::SessionLogger* sessionLogger = nullptr;
    // This character's journal doors. Registered against the threads this
    // Session owns (engine + its own parser) so TRAVEL and CLOCK lines reach
    // THIS character's debug log and no other (2026-09-21). Kept as members
    // because map-window travel runs on the shared GUI thread and has to
    // lend that thread this character's sink for the call.
    std::function<void(const QString&)> travelJournalSink;
    std::function<void(const QString&)> clockJournalSink;
    GrayEngine::UserConfigurationService* loggerConfiguration = nullptr;
    QString loggerScopeId;
    QList<QMetaObject::Connection> loggerDataConnections;
    QTimer* travelTickTimer = nullptr;
    qint64 travelTickLastMs = 0;
    QTimer* activeScriptsTimer = nullptr;
    // Memory diagnostics (2026-09-01): Studio-controlled, own settings
    // section - never rides the debug-logging switch again.
    QTimer* memoryDiagnosticsTimer = nullptr;
    QString memoryDiagnosticsCharacter;
    QString memoryDiagnosticsDirectory;
    QString memoryDiagnosticsFallbackDirectory;
    QString memoryDiagnosticsFileDate;
    QString memoryDiagnosticsFileStamp;
    bool memoryHeapWatchEnabled = false;
    bool memoryEngineSnapshotEnabled = false;
    void applyMemoryDiagnosticsSettings(bool heapWatch, bool engineSnapshot,
                                        bool deepTrace);
    void writeMemoryDiagnostics();
    void appendMemoryDiagnosticsLines(const QStringList& lines);
    QString memoryDiagnosticsPath();
    QString memoryProcessDiagnosticsPath();
    ResponsePresentationQueue responsePresentation_;

    // The engine session, parser bridge, and travel session live on their
    // own thread per character (sole mode since 2026-08-30, soak-proven on
    // the DESKTOP bench); every GUI<->engine hop goes through queued
    // signals or invokeMethod.
    QThread* engineThread = nullptr;
    // Per-session game-data runtime: constructed ON the engine thread so
    // the SQLite service's owner-thread affinity lands where queries run;
    // deleted after the thread has stopped.
    GrayEngine::PackagedGameDataRuntime* perSessionGameData = nullptr;

    MainWindow* mainWindow;
};

#endif
