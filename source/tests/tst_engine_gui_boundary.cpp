#include <QtTest/QtTest>

#include <QFile>

class EngineGuiBoundaryTest : public QObject {
    Q_OBJECT

private:
    static QByteArray source(const char* relativePath) {
        const QString path = QFINDTESTDATA(relativePath);
        if (path.isEmpty()) return {};
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly)) return {};
        return file.readAll();
    }

private slots:
    void commandLineCannotWriteDirectlyToTcpClient() {
        const QByteArray commandLine = source("../gui/commandline.cpp");
        QVERIFY(!commandLine.isEmpty());
        QVERIFY(!commandLine.contains("getTcpClient()->writeCommand"));
        QVERIFY(commandLine.contains("getSession()->submitCommand"));
    }

    void sessionUsesFullDispatchProvenanceForTcpWrites() {
        const QByteArray session = source("../gui/session.cpp");
        QVERIFY(!session.isEmpty());
        QVERIFY(session.contains("EngineSession::commandDispatched"));
        QVERIFY(!session.contains("EngineSession::commandReady,\n            tcpClient"));
        QVERIFY(session.contains("recordOutboundBytes"));
        QVERIFY(session.contains("SLOT(notifyConnected())"));
        QVERIFY(!session.contains("&TcpClient::connectSucceeded,\n"
                                  "            engineSession"));
        QVERIFY(session.contains("setAutomaticSkillBootstrap(true)"));
        QVERIFY(session.contains("setAutomaticStartupScripts"));
        QVERIFY(session.contains("QStringLiteral(\"afk\")"));
        QVERIFY(session.contains("engine:skill-bootstrap"));
    }

    void sessionProjectsExactTcpLifecycleIntoTheLedger() {
        const QByteArray session = source("../gui/session.cpp");
        QVERIFY(!session.isEmpty());
        QVERIFY(session.contains("recordInboundBytes"));
        QVERIFY(session.contains("notifyTransportConnected"));
        QVERIFY(session.contains("notifyTransportDisconnected"));
        QVERIFY(session.contains("setRetentionEnabled(false)"));
    }

    void loggerCommandsAreHandledBeforeScriptRouting() {
        // The ordering contract is unchanged; typed-input routing moved
        // to EngineSession::submitFrontendInput (2026-08-29, engine-
        // thread groundwork) so the GUI->engine hop is one-way. Logger
        // commands still resolve GUI-side before the engine hop, and
        // routing still runs before submission inside that hop.
        const QByteArray session = source("../gui/session.cpp");
        QVERIFY(!session.isEmpty());
        const int logger = session.indexOf("handleLoggerCommand(text)");
        const int engineHop = session.indexOf("submitFrontendInput(text");
        QVERIFY(logger >= 0);
        QVERIFY(engineHop >= 0);
        QVERIFY(logger < engineHop);
        const QByteArray engine = source("../engine/enginesession.cpp");
        const int frontendInput =
            engine.indexOf("void EngineSession::submitFrontendInput");
        const int typedRouter = engine.indexOf("routeManualInput(text",
                                               frontendInput);
        const int submission = engine.indexOf("submitCommandIntent(",
                                              frontendInput);
        QVERIFY(frontendInput >= 0);
        QVERIFY(typedRouter > frontendInput);
        QVERIFY(submission > typedRouter);
        QVERIFY(session.contains(".logger status"));
        QVERIFY(session.contains("logging.normal_enabled"));
        QVERIFY(session.contains("logging.error_enabled"));
        QVERIFY(session.contains("logging.debug_enabled"));
    }

    void mainWindowWiresCharacterConfigurationIntoGuiLua() {
        const QByteArray mainWindow = source("../gui/mainwindow.cpp");
        QVERIFY(!mainWindow.isEmpty());
        QVERIFY(mainWindow.contains("lua->setConfigurationService("));
        QVERIFY(mainWindow.contains("QStringLiteral(\"character:%1\")"));
        QVERIFY(mainWindow.contains(".arg(configurationCharacter)"));
        QVERIFY(mainWindow.contains("setInputRoutingConfigReader"));
        QVERIFY(mainWindow.contains("configuration->lookup(QStringLiteral(\"global\")"));
    }

    void visibleLoggerRunsAfterWindowAlterAndIgnoreProcessing() {
        const QByteArray facade = source("../gui/windowfacade.cpp");
        const QByteArray writer = source("../gui/windowwriterthread.cpp");
        QVERIFY(!facade.contains("logSessionText"));
        QVERIFY(facade.contains("visiblePlainText"));
        QVERIFY(writer.contains("alter->ignore"));
        QVERIFY(writer.contains("renderedPlainText(visibleHtml)"));
        QVERIFY(writer.contains("visibleTextPublicationEnabled_.load"));
        QVERIFY(facade.contains("setVisibleTextPublicationEnabled"));
    }

    void storyWindowDropsMarkupResidueLines() {
        // User law 2026-08-26: a line whose tag-stripped content is pure
        // whitespace (empty bold spans etc.) paints NOTHING — Lich shows
        // no filler line there. The emptiness checks must run on
        // tag-stripped text in both the facade (so writePrompt state
        // cannot be re-armed by an invisible line) and the writer (so no
        // addText path can paint residue).
        const QByteArray facade = source("../gui/windowfacade.cpp");
        const QByteArray writer = source("../gui/windowwriterthread.cpp");
        QVERIFY(facade.contains("remove(rxRemoveTags).trimmed().isEmpty()"));
        QVERIFY(writer.contains("plain.remove(anyTag)"));
        QVERIFY(writer.contains("plain.trimmed().isEmpty()"));
        QVERIFY(writer.contains("lastAppendWasBlank_"));

        // Same law, second producer class: announcements (script output,
        // script stopped/finished, travel notes, logger feedback,
        // connection notices) must not end in <br> — every append is
        // already a line, so a trailing break paints a blank line after
        // the message. The deliberate framed disconnect banner in
        // writeMessage is the sole permitted <br> user.
        const QByteArray session = source("../gui/session.cpp");
        QVERIFY(!session.contains("<br/>\").arg"));
        QVERIFY(!session.contains("</font><br>"));
        QVERIFY(!session.contains("</font><br/>"));
        QVERIFY(!session.contains(".<br/>\");"));
    }

    void commandEchoesCarryEchoStyle() {
        // Command echoes are the story window's block boundaries (user
        // request 2026-08-26): script echoes and typed/macro echoes must
        // carry the .echo style class so they stand apart from game text.
        // The script service keeps its distinct "script" style.
        const QByteArray session = source("../gui/session.cpp");
        const QByteArray commandLine = source("../gui/commandline.h");
        QVERIFY(session.contains("<span class=\\\"echo\\\">[%1]&gt;%2</span>"));
        QVERIFY(commandLine.contains("QString style = \"echo\""));
        QVERIFY(!commandLine.contains("QString style = \"body\""));
    }

    void roomWindowUsesDenseSectionsAndFeetTracking() {
        // User spec 2026-08-27: headline (room-name + room-number
        // classes), bold Enemies/Items sections split from monsterbold
        // markup, tracked at-feet items, players+exits kept, description
        // dropped, no blank lines. Feet items come from landing prose
        // (no XML marker exists) and clear at the <nav> room boundary.
        const QByteArray room = source("../gui/window/roomwindow.cpp");
        const QByteArray parser = source("../gui/xml/xmlparserthread.cpp");
        const QByteArray facade = source("../gui/windowfacade.cpp");
        QVERIFY(room.contains("<b>Enemies:</b>"));
        QVERIFY(room.contains("<b>(At feet:)</b>"));
        QVERIFY(room.contains("room-number"));
        QVERIFY(!room.contains("getRoomDesc()"));
        QVERIFY(room.contains("getRoomExits()"));
        QVERIFY(room.contains("getRoomPlayers()"));
        QVERIFY(parser.contains("trackFeetItems"));
        QVERIFY(parser.contains("clearFeetItems()"));
        QVERIFY(facade.contains(".room-number {color: "));
    }

    void appearanceSettingsCoverEchoFont() {
        // Echo font override (user request 2026-08-27): stored under
        // GameWindow/echoFont, null = inherit; the facade folds it into
        // the .echo stylesheet rule and saveChanges rebuilds the style.
        const QByteArray facade = source("../gui/windowfacade.cpp");
        const QByteArray dialog = source("../gui/appearancedialog.cpp");
        QVERIFY(facade.contains("GameWindow/echoFont"));
        QVERIFY(dialog.contains("GameWindow/echoFont"));
        QVERIFY(dialog.contains("updateWindowStyle()"));
    }

    void tcpClientCentralizesAndClassifiesSocketWrites() {
        const QByteArray client = source("../gui/tcpclient.cpp");
        const QByteArray header = source("../gui/tcpclient.h");
        QVERIFY(!client.isEmpty());
        QVERIFY(!header.isEmpty());
        QCOMPARE(client.count("tcpSocket->write("), 1);
        QVERIFY(header.contains("writeDispatchedCommand"));
        QVERIFY(!header.contains("void writeCommand"));
        QVERIFY(client.contains("transportBytesWritten"));
        QVERIFY(client.contains("transportBytesRead"));
        QVERIFY(client.contains("session-key"));
        QVERIFY(client.contains("frontend-handshake"));
        QVERIFY(client.contains("containsAuthenticationSecret"));
    }

    void windowStaysOpenOnDisconnectAndReconnectsThroughTheLauncher() {
        // User requirement 2026-09-12: a game disconnect leaves the
        // character window OPEN in a visible disconnected state; the
        // ReconnectController decides about logging back in, and a
        // reconnect reuses the Sessions launcher's authentication path
        // into the SAME window (never a second login implementation).
        const QByteArray window = source("../gui/mainwindow.cpp");
        QVERIFY(!window.isEmpty());
        const int handler = window.indexOf("void MainWindow::onSessionDisconnected()");
        QVERIFY(handler >= 0);
        const QByteArray body = window.mid(handler, 600);
        QVERIFY(!body.contains("forceCloseWindow()"));
        QVERIFY(body.contains("[disconnected]"));
        // Exit and Close Session mark the drop as the user's own.
        QVERIFY(window.contains("session->noteUserClose()"));

        const QByteArray session = source("../gui/session.cpp");
        QVERIFY(!session.isEmpty());
        QVERIFY(session.contains("ReconnectController"));
        QVERIFY(session.contains("launcher->reconnect(mainWindow"));
        QVERIFY(session.contains("runScriptByName(QStringLiteral(\"reconnect-recovery\")"));
        // The script running at the drop is restarted (master-train or
        // zasele, Brachius 2026-11-01); master-train when none was recorded.
        QVERIFY(session.contains("? QStringLiteral(\"master-train\") : reconnectScript_"));
        QVERIFY(session.contains("engine->runScriptByName(name, {}, &error)"));
        // The master-train snapshot is taken BEFORE the engine learns of
        // the disconnect (connection order = delivery order).
        const int snapshot = session.indexOf("engineSession->runningScripts()");
        const int notify = session.indexOf("&GrayEngine::EngineSession::notifyDisconnected");
        QVERIFY(snapshot >= 0);
        QVERIFY(notify >= 0);
        QVERIFY(snapshot < notify);

        const QByteArray launcher = source("../gui/sessionlaunchdialog.cpp");
        QVERIFY(!launcher.isEmpty());
        QVERIFY(launcher.contains("bool SessionLaunchDialog::reconnect(MainWindow* window"));
        QCOMPARE(launcher.count("new GrayEngine::SessionAuthenticator("), 1);
    }
};

QTEST_APPLESS_MAIN(EngineGuiBoundaryTest)
#include "tst_engine_gui_boundary.moc"
