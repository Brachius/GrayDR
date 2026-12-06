#include "mainwindow.h"
#include "gamewindow.h"
#include "ui_mainwindow.h"

#include <QVBoxLayout>
#include <QTimer>
#include <QDesktopWidget>
#include <QMouseEvent>
#include <climits>
#include <functional>

#include "windowfacade.h"
#include "toolbar/toolbar.h"
#include "clientsettings.h"
#include "commandline.h"
#include "menuhandler.h"
#include "timerbar.h"
#include "generalsettings.h"
#include "tray.h"
#include "text/alter/substitutionsettings.h"
#include "text/alter/ignoresettings.h"
#include "text/highlight/highlightsettings.h"
#include "session.h"
#include "tcpclient.h"
#include "graytitlebar.h"
#include "configurationstudiomanager.h"
#include "luaconfigurationvalidator.h"
#include "sharedtravelpack.h"
#include "../travelpack/travelpackruntime.h"
#include "../engine/weaponskilldetector.h"

#include <memory>
#include "observedguildstore.h"
#include "gamedatacontainer.h"
#include "gearstudiopage.h"
#include "mastertrainstudiopage.h"
#include "sessionlaunchdialog.h"
#include "mainthreadprofiler.h"
#include "../engine/enginesession.h"
#include "../engine/luaengine.h"
#include "../engine/userconfigurationservice.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

MainWindow::MainWindow(QWidget *parent, const QString& windowKey)
    : QMainWindow(parent), ui(new Ui::MainWindow), exitRequested(false),
      lastNonMinimizedMaximized(false),
      edgeResizeActive(false), edgeResizeCursorSet(false),
      // Per-character windows keep their own geometry/layout; the
      // legacy single window keeps the historical keys.
      windowSettingsPrefix(windowKey.isEmpty()
                               ? QString("MainWindow")
                               : QString("MainWindow-%1").arg(windowKey)) {
    ui->setupUi(this);
    gameDataContainer = GameDataContainer::Create(this);
#ifdef Q_OS_WIN
    setWindowFlags(windowFlags() | Qt::FramelessWindowHint);
    QWidget* menuHost = new QWidget(this);
    QVBoxLayout* menuHostLayout = new QVBoxLayout(menuHost);
    menuHostLayout->setContentsMargins(0, 0, 0, 0);
    menuHostLayout->setSpacing(0);
    grayTitleBar = new GrayTitleBar(this, ui->menuBar);
    // Keep the original menu hierarchy alive while presenting its actions
    // through the compact Options button in the custom header.
    ui->menuBar->setParent(menuHost);
    ui->menuBar->hide();
    menuHostLayout->addWidget(grayTitleBar);
    menuHost->setFixedHeight(grayTitleBar->height());
    setMenuWidget(menuHost);
#else
    grayTitleBar = nullptr;
#endif
    characterKey = windowKey;
    setWindowTitle(windowKey.isEmpty()
                       ? "GrayDR - " + ClientSettings::instanceId()
                       : windowKey + " - GrayDR");

    // register types
    qRegisterMetaType<DirectionsList>("DirectionsList");    
    qRegisterMetaType<GridItems>("GridItems");

    // application settings
    this->appSetup();
    // A character's first window inherits the classic window's maximized
    // flag along with its layout (the release starter profile opens
    // maximized).
    lastNonMinimizedMaximized =
            settings->getParameter(windowSettingsPrefix + "/maximized",
                                   settings->getParameter("MainWindow/maximized", false))
                .toBool();
    // build client content
    this->loadClient();
    // Restore the complete dock hierarchy only after the static dock widgets
    // exist. Late-created stream docks can still use restoreDockWidget().
    if(settings->hasValue(windowSettingsPrefix + "/state")) {
        restoreState(settings->getParameter(windowSettingsPrefix + "/state", "").toByteArray());
        moveMainToolbarToBottom();
    } else if(windowSettingsPrefix != "MainWindow" &&
              settings->hasValue("MainWindow/state")) {
        // First launch of a named window inherits the classic layout.
        restoreState(settings->getParameter("MainWindow/state", "").toByteArray());
        moveMainToolbarToBottom();
    }
    // A saved layout that predates a newly added dock restores WITHOUT
    // it, expelling the dock from the layout entirely — it renders as a
    // dead, undecorated widget pinned at 0,0 (Active Scripts,
    // live-caught 2026-08-23). Re-dock anything the restored layout
    // failed to place so new panels survive old layouts.
    const QList<QDockWidget*> allDocks = findChildren<QDockWidget*>();
    for (QDockWidget* dock : allDocks) {
        if (dockWidgetArea(dock) == Qt::NoDockWidgetArea
                && !dock->isFloating()) {
            addDockWidget(Qt::RightDockWidgetArea, dock);
        }
    }
    // load client settings
    this->initSettings();

    ui->statusBar->hide();
    qApp->installEventFilter(this);

    if(lastNonMinimizedMaximized) {
        setWindowState(windowState() | Qt::WindowMaximized);
    }
}

void MainWindow::appSetup() {
    // does not open on correct screen in 4.8
    // https://bugreports.qt-project.org/browse/QTBUG-21371

    // load client window state
    // workaround:
    // https://bugreports.qt.io/browse/QTBUG-16252
    settings = ClientSettings::getInstance();

    if(settings->hasValue(windowSettingsPrefix + "/geometry")) {
        QVariant::Type t = settings->getParameter(windowSettingsPrefix + "/geometry", "").type();
        if(t == QVariant::Type::Rect) {
            setGeometry(settings->getParameter(windowSettingsPrefix + "/geometry", "").toRect());
        } else if(t == QVariant::Type::ByteArray) {
            restoreGeometry(settings->getParameter(windowSettingsPrefix + "/geometry", "").toByteArray());
        }
    }
    // load general settings
    generalSettings = GeneralSettings::getInstance();

    // One tray icon per character window, each labeled by its
    // character, so several sessions in one process look and act like
    // separate GrayDR instances.
    tray = new Tray(this);
}

void MainWindow::toggleFullScreen() {
    setWindowState(Qt::WindowFullScreen);
}

void MainWindow::toggleMaximized() {
    setWindowState(Qt::WindowMaximized);
}

void MainWindow::restoreWindow() {
    const QRect restoredGeometry = isMaximized() ? normalGeometry() : geometry();
    showNormal();

    const QRect available = QApplication::desktop()->availableGeometry(this);
    const bool fillsAvailableScreen =
            restoredGeometry.width() >= available.width() - 12
            && restoredGeometry.height() >= available.height() - 12;
    if(fillsAvailableScreen) {
        const QSize restoredSize(qMax(900, available.width() * 17 / 20),
                                 qMax(600, available.height() * 17 / 20));
        const QPoint restoredPosition(
                    available.left() + (available.width() - restoredSize.width()) / 2,
                    available.top() + (available.height() - restoredSize.height()) / 2);
        setGeometry(QRect(restoredPosition, restoredSize));
    }

    show();
    raise();
    activateWindow();
}

void MainWindow::toggleDistractionFreeMode() {
    // if no parent in main widget, this means the main widget is
    // maximized
    if (mainWidget->parent()) { 
        distractionFreeModeParams.mainWidgetWindowFlags = mainWidget->windowFlags();
        ui->mainLayout->removeWidget(mainWidget);
        mainWidget->setParent(nullptr);
        mainWidget->setWindowFlags(Qt::WindowStaysOnTopHint | Qt::FramelessWindowHint);
        windowFacade->getGameWindow()->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        hide();
        mainWidget->showFullScreen();
    } else {        
        mainWidget->setParent(this);
        mainWidget->setWindowFlags(distractionFreeModeParams.mainWidgetWindowFlags);
        mainWidget->showNormal();
        windowFacade->getGameWindow()->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
        ui->mainLayout->addWidget(mainWidget);
        cmdLine->focus();
        show();
    }
}

void MainWindow::updateProfileSettings(QString name, QString type) {
    settings->setParameter("Profile/name", name);
    settings->setParameter("Profile/type", type);

    GeneralSettings::getInstance()->reInit();
    SubstitutionSettings::getInstance()->reInit();
    IgnoreSettings::getInstance()->reInit();
    HighlightSettings::getInstance()->reInit();

    emit profileChanged();
}

void MainWindow::reloadSettings() {
    emit profileChanged();
}

void MainWindow::openConnection(QString host, QString port, QString key) {
    session->openConnection(host, port, key);
}

void MainWindow::openLocalConnection(QString port) {
    session->openLocalConnection(port);
}

MenuHandler* MainWindow::getMenuHandler() {
    return menuHandler;
}

void MainWindow::openConnectDialog() {
    menuHandler->openConnectDialog();
}


void MainWindow::openAppearanceDialog() {
    menuHandler->openAppearanceDialog();
}

void MainWindow::openConfigurationStudio() {
    const QString name = gameDataContainer->getCharName().isEmpty()
            ? (characterKey.isEmpty()
               ? windowSettingsPrefix.section(QLatin1Char('-'), 1)
               : characterKey)
            : gameDataContainer->getCharName();
    if (!name.isEmpty()) {
        // Persist detections so the standalone Studio can honor
        // guild-gated fields without a live session (2026-08-23).
        ObservedGuildStore::remember(name, observedGuild);
        configurationStudioManager->setObservedGuild(name, observedGuild);
        configurationStudioManager->open(name);
    }
}

void MainWindow::initSettings() {
    /* set focus to command line at startup */
    cmdLine->setFocus();
}

void MainWindow::loadClient() {
    mainWidget = new QWidget(this);
    mainWidget->setObjectName("graydrMainFrame");
    mainWidget->setContentsMargins(0,0,0,0);
    mainWidgetLayout = new QVBoxLayout(mainWidget);
    mainWidgetLayout->setSpacing(0);
    mainWidgetLayout->setContentsMargins(10,10,10,10);
    ui->mainLayout->addWidget(mainWidget);

    timerBar = new TimerBar(this);
    timerBar->load();

    toolBar = new Toolbar(this);

    windowFacade = new WindowFacade(this);
    windowFacade->loadWindows();

    // add to layout after main window    
    timerBar->add();

    cmdLine = new CommandLine(this);
    addWidgetMainLayout(cmdLine);

    toolBar->loadToolbar();

    // add menu items
    this->addWindowMenuAction(ui->mainToolBar->toggleViewAction());
    ui->menuWindow->addSeparator();

    session = new Session(this, DEBUG);
    // Cache the observed guild from the engine's publication; the Studio
    // opener must not read SessionState across the thread boundary.
    connect(session->getEngineSession(),
            &GrayEngine::EngineSession::characterIdentityObserved,
            this, [this](QString, QString guild) {
        observedGuild = guild;
    });

    configurationStudioManager = new ConfigurationStudioManager(this);
    configurationStudioManager->setEngineSession(session->getEngineSession());
    // Save check (2026-09-28): the Lua configuration checks over the
    // pending document, with the process's shared map.
    {
        bool graphAvailable = false;
        GrayEngine::TravelPackRuntime& pack = sharedTravelPack(&graphAvailable);
        configurationStudioManager->setSaveValidator(
            makeLuaConfigurationValidator(
                configurationStudioManager->service()->fields(),
                QDir(QCoreApplication::applicationDirPath())
                    .filePath(QStringLiteral("scripts/lib")),
                graphAvailable ? &pack.graph() : nullptr));
    }
    // Weapon-training auto-fill: the Studio hands over the weapon list;
    // the detector appraises each one in the live session. Built here
    // because the lean studio test harnesses must not link the session.
    {
        GrayEngine::EngineSession *engineSession = session->getEngineSession();
        auto activeDetector = std::make_shared<
            QPointer<GrayEngine::WeaponSkillDetector>>();
        QObject *guiContext = this;
        configurationStudioManager->setWeaponAppraiser(
            [engineSession, activeDetector, guiContext](
                ConfigurationStudio::WeaponList weapons,
                ConfigurationStudio::WeaponAppraiserFinished finished,
                ConfigurationStudio::WeaponAppraiserFailed failed,
                QString *error) -> bool {
            if (*activeDetector && (*activeDetector)->isRunning()) {
                if (error)
                    *error = tr("A weapon appraisal is already running.");
                return false;
            }
            if (*activeDetector) (*activeDetector)->deleteLater();
            // Parentless and moved: the detector must LIVE on the
            // session's thread (threaded engines, 2026-08-31). The old
            // cross-thread parent was refused by Qt outright. Studio
            // callbacks run on the GUI thread via the queued context.
            GrayEngine::WeaponSkillDetector *detector =
                new GrayEngine::WeaponSkillDetector(engineSession);
            *activeDetector = detector;
            QList<GrayEngine::WeaponSkillDetector::Weapon> list;
            for (const QPair<QString, bool> &entry : weapons) {
                GrayEngine::WeaponSkillDetector::Weapon weapon;
                weapon.name = entry.first;
                weapon.swappable = entry.second;
                list.append(weapon);
            }
            QObject::connect(detector,
                    &GrayEngine::WeaponSkillDetector::finished, guiContext,
                    [finished](QMap<QString, QString> training,
                               QStringList notes) {
                finished(training, notes);
            });
            QObject::connect(detector,
                    &GrayEngine::WeaponSkillDetector::failed, guiContext,
                    [failed](QString message) { failed(message); });
            detector->moveToThread(engineSession->thread());
            QMetaObject::invokeMethod(detector, [detector, list]() {
                detector->startAsync(list);
            }, Qt::QueuedConnection);
            return true;
        });
    }
    if (configurationStudioManager->service() != nullptr) {
        const QString loggerCharacter = characterKey.isEmpty()
            ? gameDataContainer->getCharName() : characterKey;
        session->configureLogger(configurationStudioManager->service(),
                                 loggerCharacter);
        connect(configurationStudioManager,
                &ConfigurationStudioManager::configurationChanged,
                session, &Session::reloadLoggerSettings);
    }

    // Alias expansion, promoted commands, and the script prefix are native
    // typed-input routing. The headless host already supplies this reader;
    // wire the GUI to the same global Configuration Studio values.
    // The setter block below runs on the engine session's thread (a
    // direct call while everything still shares the GUI thread) so these
    // std::function members are never written across a live thread.
    GrayEngine::EngineSession* wiringEngine = session->getEngineSession();
    QMetaObject::invokeMethod(wiringEngine, [this, wiringEngine]() {
    if (GrayEngine::UserConfigurationService* configuration =
            configurationStudioManager->service()) {
        wiringEngine->setInputRoutingConfigReader(
            [configuration](const QString& fieldId) {
                const GrayEngine::ConfigurationLookupResult result =
                    configuration->lookup(QStringLiteral("global"), fieldId);
                return result.ok() ? result.value.toString() : QString();
            });
    }

    // Script-facing services for THIS window's character: gear reads,
    // persistent script vars (both hang off the shared engine.yaml),
    // and the shared helper library directory. Same wiring as the
    // headless CharacterRuntime.
    if (GrayEngine::LuaEngine* lua = wiringEngine->luaEngine()) {
        lua->setLibraryDirectory(
            QDir(QCoreApplication::applicationDirPath())
                .filePath(QStringLiteral("scripts/lib")));
        GrayEngine::UserConfigurationService* configuration =
            configurationStudioManager->service();
        if (configuration != nullptr) {
            const QString configurationCharacter = characterKey.isEmpty()
                ? gameDataContainer->getCharName().trimmed()
                : characterKey.trimmed();
            if (!configurationCharacter.isEmpty()) {
                lua->setConfigurationService(
                    configuration,
                    QStringLiteral("character:%1")
                        .arg(configurationCharacter));
            }
            auto characterName = [this]() {
                return gameDataContainer->getCharName().isEmpty()
                           ? characterKey
                           : gameDataContainer->getCharName();
            };
            lua->setGearProvider([configuration, characterName]() {
                return configuration->gearConfiguration(characterName());
            });
            lua->setMasterTrainProvider(
                [configuration, characterName]() {
                    return configuration->masterTrainConfiguration(
                        characterName());
                });
            lua->setScriptVarsDirectory(
                QFileInfo(configuration->documentPath()).dir().path(),
                characterKey.isEmpty()
                    ? gameDataContainer->getCharName()
                    : characterKey);
            lua->setProfitLedgerDirectory(
                QFileInfo(configuration->documentPath()).dir().path());
        }
    }
    });
    configurationStudioManager->setGearPageBuilder(
        [this](GrayEngine::UserConfigurationService* service,
               const QString& characterId,
               GrayEngine::EngineSession* engineSession)
               -> ConfigurationStudioPage* {
        // Hand ground truth for identity verification comes from the same
        // per-character SessionState used by native scripts.  The legacy
        // GameDataContainer remains display/parser staging, not a second
        // automation authority.
        auto hands = [engineSession]() {
            GrayEngine::GearDetector::HandState state;
            if (engineSession == nullptr || engineSession->state() == nullptr)
                return state;
            const auto right = engineSession->state()->hand(
                QStringLiteral("right"));
            const auto left = engineSession->state()->hand(
                QStringLiteral("left"));
            state.rightText = right.text;
            state.rightId = right.existId;
            state.leftText = left.text;
            state.leftId = left.existId;
            if (right.empty()) {
                state.rightId.clear();
            }
            if (left.empty()) {
                state.leftId.clear();
            }
            return state;
        };
        // Completion lands in the game window too: the studio's status
        // line is invisible when another window has focus.
        auto announce = [this](const QString& text) {
            getWindowFacade()->writeGameWindow(
                QString("%1<br/>").arg(text.toHtmlEscaped()).toUtf8());
        };
        return new GearStudioPage(service, characterId, engineSession,
                                  hands, announce, nullptr);
    });
    configurationStudioManager->setMasterTrainPageBuilder(
        [](GrayEngine::UserConfigurationService* service,
           const QString& characterId) -> ConfigurationStudioPage* {
            return new MasterTrainStudioPage(service, characterId, nullptr);
        });

    QAction* sessionLauncherAction = new QAction(tr("&Sessions Launcher..."), this);
    connect(sessionLauncherAction, &QAction::triggered, this,
            []() { SessionLaunchDialog::showInstance(); });
    this->addWindowMenuAction(sessionLauncherAction);

    QAction* profilerAction = new QAction(tr("Main-&Thread Profiler Log"), this);
    profilerAction->setCheckable(true);
    profilerAction->setChecked(mainThreadProfilerEnabled());
    profilerAction->setToolTip(tr("Record interface-thread timing to "
                                  "D:/GrayDR logs/debug/gui-perf (all "
                                  "sessions in this GrayDR share the "
                                  "switch)"));
    connect(profilerAction, &QAction::toggled, this,
            [](bool enabled) { setMainThreadProfilerEnabled(enabled); });
    this->addWindowMenuAction(profilerAction);

    menuHandler = new MenuHandler(this);
    menuHandler->loadProfilesMenu();

    connect(((GameWindow*)windowFacade->getGameWindow())->getUnstuck(),
            SIGNAL(triggered()), session, SLOT(unstuck()));

#ifdef Q_OS_WIN
    // The compact Options popup reuses the original QMenu/QAction objects,
    // but actions triggered outside QMenuBar do not emit QMenuBar::triggered.
    // Route each leaf action through the same handler explicitly.
    std::function<void(QMenu*)> wireOptionsMenu = [&](QMenu* menu) {
        connect(menu, &QMenu::hovered, menuHandler, &MenuHandler::menuHovered);
        const QList<QAction*> actions = menu->actions();
        for(QAction* action : actions) {
            if(action->menu()) {
                wireOptionsMenu(action->menu());
            } else if(!action->isSeparator()) {
                connect(action, &QAction::triggered, this,
                        [this, action](bool) { menuHandler->menuTriggered(action); });
            }
        }
    };
    const QList<QAction*> topMenus = ui->menuBar->actions();
    for(QAction* topAction : topMenus) {
        if(topAction->menu()) {
            wireOptionsMenu(topAction->menu());
        }
    }
#else
    connect(ui->menuBar, SIGNAL(triggered(QAction*)), menuHandler, SLOT(menuTriggered(QAction*)));
    connect(ui->menuBar, SIGNAL(hovered(QAction*)), menuHandler, SLOT(menuHovered(QAction*)));
#endif
}

WindowFacade* MainWindow::getWindowFacade() {
    return windowFacade;
}

Toolbar* MainWindow::getToolbar() {
    return toolBar;
}

Session* MainWindow::getSession() {
    return session;
}

TcpClient* MainWindow::getTcpClient() {
    return session->getTcpClient();
}

CommandLine* MainWindow::getCommandLine() {
    return cmdLine;
}

TimerBar* MainWindow::getTimerBar() {
    QReadLocker locker(&lock);
    return this->timerBar;
}

Tray* MainWindow::getTray() {
    return this->tray;
}

ConfigurationStudioManager* MainWindow::getConfigurationStudioManager() {
    return configurationStudioManager;
}

void MainWindow::addWidgetMainLayout(QWidget* widget) {
    mainWidgetLayout->addWidget(widget);    
}

void MainWindow::addDockWidgetMainWindow(Qt::DockWidgetArea area, QDockWidget *dock) {
    QAction *action = dock->toggleViewAction();
    action->setText(action->text());
    ui->menuWindow->addAction(action);

    if(!restoreDockWidget(dock)) {
        this->addDockWidget(area, dock);
    }

    connect(dock, SIGNAL(topLevelChanged(bool)),
            this, SLOT(dockTopLevelChanged(bool)));
}

void MainWindow::dockTopLevelChanged(bool floating) {
    if(floating) {
        return;
    }

    QDockWidget* dock = qobject_cast<QDockWidget*>(sender());
    if(!dock) {
        return;
    }

    pendingRedockedDock = dock;
    // Native QMainWindow docking finishes its internal layout/animation after
    // topLevelChanged(false). Repair the resulting split once that settles.
    QTimer::singleShot(300, this, SLOT(repairRedockedDock()));
}

void MainWindow::repairRedockedDock() {
    QDockWidget* dock = pendingRedockedDock.data();
    pendingRedockedDock.clear();
    if(!dock || dock->isFloating() || !dock->isVisible()) {
        return;
    }

    // A deliberate tabbed drop must remain tabbed.
    if(!tabifiedDockWidgets(dock).isEmpty()) {
        return;
    }

    const Qt::DockWidgetArea area = dockWidgetArea(dock);
    if(area == Qt::NoDockWidgetArea) {
        return;
    }

    const QRect dockRect = dock->geometry();
    QDockWidget* neighbor = nullptr;
    Qt::Orientation orientation = Qt::Vertical;
    bool dockComesFirst = false;
    int bestGap = INT_MAX;

    const QList<QDockWidget*> docks = findChildren<QDockWidget*>();
    for(QDockWidget* candidate : docks) {
        if(candidate == dock || candidate->isFloating() || !candidate->isVisible()
                || dockWidgetArea(candidate) != area) {
            continue;
        }

        const QRect candidateRect = candidate->geometry();
        const int overlapX = qMin(dockRect.right(), candidateRect.right())
                           - qMax(dockRect.left(), candidateRect.left()) + 1;
        const int overlapY = qMin(dockRect.bottom(), candidateRect.bottom())
                           - qMax(dockRect.top(), candidateRect.top()) + 1;

        const int verticalGap = qMin(qAbs(dockRect.bottom() - candidateRect.top()),
                                     qAbs(candidateRect.bottom() - dockRect.top()));
        if(overlapX > qMin(dockRect.width(), candidateRect.width()) / 2
                && verticalGap <= 16 && verticalGap < bestGap) {
            neighbor = candidate;
            orientation = Qt::Vertical;
            dockComesFirst = dockRect.center().y() < candidateRect.center().y();
            bestGap = verticalGap;
        }

        const int horizontalGap = qMin(qAbs(dockRect.right() - candidateRect.left()),
                                       qAbs(candidateRect.right() - dockRect.left()));
        if(overlapY > qMin(dockRect.height(), candidateRect.height()) / 2
                && horizontalGap <= 16 && horizontalGap < bestGap) {
            neighbor = candidate;
            orientation = Qt::Horizontal;
            dockComesFirst = dockRect.center().x() < candidateRect.center().x();
            bestGap = horizontalGap;
        }
    }

    if(!neighbor) {
        return;
    }

    QList<QDockWidget*> orderedDocks;
    QList<int> originalSizes;
    if(dockComesFirst) {
        splitDockWidget(dock, neighbor, orientation);
        orderedDocks << dock << neighbor;
        originalSizes << (orientation == Qt::Vertical ? dockRect.height() : dockRect.width())
                      << (orientation == Qt::Vertical ? neighbor->height() : neighbor->width());
    } else {
        splitDockWidget(neighbor, dock, orientation);
        orderedDocks << neighbor << dock;
        originalSizes << (orientation == Qt::Vertical ? neighbor->height() : neighbor->width())
                      << (orientation == Qt::Vertical ? dockRect.height() : dockRect.width());
    }
    resizeDocks(orderedDocks, originalSizes, orientation);
}

void MainWindow::removeDockWidgetMainWindow(QDockWidget* dock) {
    this->removeDockWidget(dock);
}

void MainWindow::addWindowMenuAction(QAction* action) {
   ui->menuWindow->addAction(action);
}

QAction* MainWindow::addToolbarWidget(QWidget *widget) {
    return ui->mainToolBar->addWidget(widget);
}

void MainWindow::insertProfilesMenu(QMenu* menu) {
    ui->actionLoad_profile->setMenu(menu);    
}

void MainWindow::setWindowLocked(bool enabled) {
    ui->actionLockWindows->setChecked(enabled);
}

void MainWindow::setToolbarAllowedAreas(Qt::ToolBarAreas areas) {
    ui->mainToolBar->setAllowedAreas(areas);
}

void MainWindow::moveMainToolbarToBottom() {
    removeToolBar(ui->mainToolBar);
    addToolBar(Qt::BottomToolBarArea, ui->mainToolBar);
    ui->mainToolBar->show();
}

void MainWindow::setMainTitle(QString roomName) {
    setWindowTitle("GrayDR" + roomName);
}

void MainWindow::enableConnectButton(bool enable) {
    ui->actionConnect->setEnabled(enable);
    ui->actionConnectFromSal->setEnabled(enable);
}

void MainWindow::handleAppMessage(const QString& msg) {
    if(msg == "show") {
        this->raise();
        this->activateWindow();
    }
}

void MainWindow::restoreLayout(QString state) {
    restoreState(QByteArray::fromBase64(state.toLocal8Bit()));
    moveMainToolbarToBottom();
}

void MainWindow::saveLayout() {
    emit writeMainWindow("<br/><span class=\"echo\">" + saveState().toBase64() + "</span><br/>");
}

void MainWindow::saveWindow() {
    settings->setParameter(windowSettingsPrefix + "/state", saveState());
    const QRect savedGeometry = (isMaximized() || isMinimized())
            ? normalGeometry() : geometry();
    settings->setParameter(windowSettingsPrefix + "/geometry", QVariant(savedGeometry));
    settings->setParameter(windowSettingsPrefix + "/maximized", lastNonMinimizedMaximized);
}

void MainWindow::changeEvent(QEvent* event) {
    if(event->type() == QEvent::WindowStateChange && !isMinimized()) {
        lastNonMinimizedMaximized = isMaximized();
    }
    QMainWindow::changeEvent(event);
}

void MainWindow::closeEvent(QCloseEvent* event) {
    /* save client window state */
    this->saveWindow();

    if(exitRequested || forceClose) {
        event->accept();
        return;
    }

    if(tray == nullptr) {
        event->accept();
        return;
    }

    event->ignore();
    hide();
}

void MainWindow::forceCloseWindow() {
    forceClose = true;
    // Closing the window is the user's decision; its disconnect must
    // never trigger a reconnect.
    if(session) session->noteUserClose();
    close();
}

bool MainWindow::isGameConnected() const {
    return session != nullptr && session->getTcpClient() != nullptr
        && session->getTcpClient()->isConnected();
}

void MainWindow::onSessionDisconnected() {
    // The window STAYS OPEN on a disconnect (user requirement 2026-09-12):
    // docks, highlights, and script rows stay intact, the title shows the
    // state, and the Session decides whether to reconnect automatically.
    // A window that is already closing keeps closing.
    if(characterKey.isEmpty() || closingRequested()) return;
    setWindowTitle(characterKey + " - GrayDR [disconnected]");
}

bool MainWindow::eventFilter(QObject* watched, QEvent* event) {
#ifdef Q_OS_WIN
    auto clearResizeCursor = [this]() {
        if(edgeResizeCursorSet) {
            QApplication::restoreOverrideCursor();
            edgeResizeCursorSet = false;
        }
    };

    if(event->type() == QEvent::WindowDeactivate && watched == this) {
        if(edgeResizeActive) {
            releaseMouse();
            edgeResizeActive = false;
        }
        clearResizeCursor();
    }

    if(event->type() == QEvent::MouseMove
            || event->type() == QEvent::MouseButtonPress
            || event->type() == QEvent::MouseButtonRelease) {
        QWidget* eventWidget = qobject_cast<QWidget*>(watched);
        if(eventWidget && eventWidget->window() == this) {
            QMouseEvent* mouseEvent = static_cast<QMouseEvent*>(event);
            const QPoint globalPosition = mouseEvent->globalPos();

            auto edgesAt = [this](const QPoint& position) {
                Qt::Edges edges;
                if(isMaximized()) {
                    return edges;
                }

                const QRect frame = frameGeometry();
                const int edgeMargin = 10;
                const int cornerSpan = 26;
                const bool nearLeft = position.x() <= frame.left() + edgeMargin;
                const bool nearRight = position.x() >= frame.right() - edgeMargin;
                const bool nearTop = position.y() <= frame.top() + edgeMargin;
                const bool nearBottom = position.y() >= frame.bottom() - edgeMargin;

                if(nearLeft) edges |= Qt::LeftEdge;
                if(nearRight) edges |= Qt::RightEdge;
                if(nearTop) edges |= Qt::TopEdge;
                if(nearBottom) edges |= Qt::BottomEdge;

                // Make corners easy to acquire without taking a wide strip
                // away from the whole edge.
                if(nearTop || nearBottom) {
                    if(position.x() <= frame.left() + cornerSpan) edges |= Qt::LeftEdge;
                    if(position.x() >= frame.right() - cornerSpan) edges |= Qt::RightEdge;
                }
                if(nearLeft || nearRight) {
                    if(position.y() <= frame.top() + cornerSpan) edges |= Qt::TopEdge;
                    if(position.y() >= frame.bottom() - cornerSpan) edges |= Qt::BottomEdge;
                }
                return edges;
            };

            auto resizeCursor = [](Qt::Edges edges) {
                const bool left = edges.testFlag(Qt::LeftEdge);
                const bool right = edges.testFlag(Qt::RightEdge);
                const bool top = edges.testFlag(Qt::TopEdge);
                const bool bottom = edges.testFlag(Qt::BottomEdge);
                if((left && top) || (right && bottom)) return Qt::SizeFDiagCursor;
                if((right && top) || (left && bottom)) return Qt::SizeBDiagCursor;
                if(left || right) return Qt::SizeHorCursor;
                return Qt::SizeVerCursor;
            };

            if(event->type() == QEvent::MouseButtonPress
                    && mouseEvent->button() == Qt::LeftButton) {
                const Qt::Edges edges = edgesAt(globalPosition);
                if(edges != Qt::Edges()) {
                    edgeResizeActive = true;
                    edgeResizeEdges = edges;
                    edgeResizeStartPosition = globalPosition;
                    edgeResizeStartGeometry = geometry();
                    grabMouse();
                    return true;
                }
            }

            if(event->type() == QEvent::MouseMove && edgeResizeActive) {
                const QPoint delta = globalPosition - edgeResizeStartPosition;
                QRect resized = edgeResizeStartGeometry;
                const int minWidthValue = qMax(minimumWidth(), minimumSizeHint().width());
                const int minHeightValue = qMax(minimumHeight(), minimumSizeHint().height());

                if(edgeResizeEdges.testFlag(Qt::LeftEdge)) {
                    resized.setLeft(qMin(edgeResizeStartGeometry.left() + delta.x(),
                                         edgeResizeStartGeometry.right() - minWidthValue + 1));
                }
                if(edgeResizeEdges.testFlag(Qt::RightEdge)) {
                    resized.setRight(qMax(edgeResizeStartGeometry.right() + delta.x(),
                                          edgeResizeStartGeometry.left() + minWidthValue - 1));
                }
                if(edgeResizeEdges.testFlag(Qt::TopEdge)) {
                    resized.setTop(qMin(edgeResizeStartGeometry.top() + delta.y(),
                                        edgeResizeStartGeometry.bottom() - minHeightValue + 1));
                }
                if(edgeResizeEdges.testFlag(Qt::BottomEdge)) {
                    resized.setBottom(qMax(edgeResizeStartGeometry.bottom() + delta.y(),
                                           edgeResizeStartGeometry.top() + minHeightValue - 1));
                }
                setGeometry(resized);
                return true;
            }

            if(event->type() == QEvent::MouseButtonRelease
                    && mouseEvent->button() == Qt::LeftButton && edgeResizeActive) {
                releaseMouse();
                edgeResizeActive = false;
                return true;
            }

            if(event->type() == QEvent::MouseMove) {
                const Qt::Edges edges = edgesAt(globalPosition);
                if(edges != Qt::Edges()) {
                    const QCursor cursor(resizeCursor(edges));
                    if(edgeResizeCursorSet) {
                        QApplication::changeOverrideCursor(cursor);
                    } else {
                        QApplication::setOverrideCursor(cursor);
                        edgeResizeCursorSet = true;
                    }
                } else {
                    clearResizeCursor();
                }
            }
        }
    }
#endif
    return QMainWindow::eventFilter(watched, event);
}

void MainWindow::exitApplication() {
    if(exitRequested) return;

    exitRequested = true;
    if(session) session->noteUserClose();
    if(session && session->getTcpClient()) {
        session->getTcpClient()->disconnectFromServer();
    }
    close();
}

#ifdef Q_OS_WIN
bool MainWindow::nativeEvent(const QByteArray& eventType, void* message, long* result) {
    Q_UNUSED(eventType)
    MSG* nativeMessage = static_cast<MSG*>(message);
    if(nativeMessage->message == WM_NCHITTEST) {
        const QPoint globalPosition(static_cast<short>(LOWORD(nativeMessage->lParam)),
                                    static_cast<short>(HIWORD(nativeMessage->lParam)));
        const QPoint localPosition = mapFromGlobal(globalPosition);

        if(!isMaximized()) {
            const int resizeBorder = 10;
            const bool resizeRegion = localPosition.x() < resizeBorder
                    || localPosition.x() >= width() - resizeBorder
                    || localPosition.y() < resizeBorder
                    || localPosition.y() >= height() - resizeBorder;
            if(resizeRegion) {
                // Frameless windows have no native resize frame. Keep these
                // pixels in the client area so eventFilter() can resize them.
                *result = HTCLIENT;
                return true;
            }
        }

        if(grayTitleBar && grayTitleBar->isDragRegion(globalPosition)) {
            *result = HTCAPTION;
            return true;
        }
    }

    return QMainWindow::nativeEvent(eventType, message, result);
}
#endif

MainWindow::~MainWindow() {
    delete menuHandler;
    menuHandler = nullptr;
    delete configurationStudioManager;
    configurationStudioManager = nullptr;
    delete ui;
    delete toolBar;
    delete windowFacade;
    delete cmdLine;
    delete timerBar;
}
