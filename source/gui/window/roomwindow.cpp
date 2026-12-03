#include "roomwindow.h"

#include "mainwindow.h"
#include "windowfacade.h"
#include "genericwindow.h"
#include "windowwriterthread.h"
#include "gamedatacontainer.h"
#include "defaultvalues.h"
#include "genericwindowfactory.h"
#include "textutils.h"

#include <QRegularExpression>
#include <QTimer>

RoomWindow::RoomWindow(QObject *parent) : QObject(parent) {
    mainWindow = (MainWindow*)parent;
    windowFacade = (WindowFacade*)mainWindow->getWindowFacade();
    // This window's session data, not a process-wide singleton — the
    // parser writes the window's container, and with several character
    // windows a singleton would mix sessions.
    gameDataContainer = mainWindow->getGameDataContainer();

    dock = GenericWindowFactory(parent).createWindow(DOCK_TITLE_ROOM);
    window = (GenericWindow*)dock->widget();
    window->setAppend(false);

    writer = new WindowWriterThread(mainWindow, window);

    mainWindow->addDockWidgetMainWindow(Qt::RightDockWidgetArea, dock);

    connect(windowFacade, SIGNAL(updateWindowSettings()), writer, SLOT(updateSettings()));

    renderTimer = new QTimer(this);
    renderTimer->setObjectName(QStringLiteral("room-coalesce"));
    renderTimer->setSingleShot(true);
    renderTimer->setInterval(100);
    connect(renderTimer, &QTimer::timeout, this, &RoomWindow::renderNow);
}

QDockWidget* RoomWindow::getDockWidget() {
    return dock;
}

void RoomWindow::write() {
    if(!renderTimer->isActive()) renderTimer->start();
}

// Splits the game's "You also see A, B and C." list into entries.
// Entries carrying a monsterbold span are creatures; the state suffix
// ("which appears dead", "that is caught in ...") stays attached. The
// final " and " separates the last two entries; a match is only taken
// when followed by an article or a span, so names containing "and"
// ("black and gold ...") stay whole.
static void splitRoomObjs(const QString& objsData,
                          QStringList& enemies, QStringList& items) {
    QString list = objsData.trimmed();
    if(list.isEmpty()) return;
    static const QRegularExpression prefix(
        QStringLiteral("^You (?:also )?(?:see|notice) "));
    list.remove(prefix);
    while(list.endsWith(QLatin1Char('.'))) list.chop(1);

    QStringList parts = list.split(QStringLiteral(", "));
    if(!parts.isEmpty()) {
        QString last = parts.takeLast();
        static const QRegularExpression lastAnd(QStringLiteral(
            "\\s+and\\s+(?=(?:a|an|some|the)\\s|<span)"));
        const QRegularExpressionMatch split = lastAnd.match(last);
        if(split.hasMatch()) {
            parts << last.left(split.capturedStart())
                  << last.mid(split.capturedEnd());
        } else {
            parts << last;
        }
    }
    for(const QString& part : parts) {
        const QString entry = part.trimmed();
        if(entry.isEmpty()) continue;
        if(entry.contains(QStringLiteral("class=\"bold\"")))
            enemies << entry;
        else
            items << entry;
    }
}

// Dense single-line-per-section format (user spec 2026-08-27, WordPad
// mock): headline, Enemies, Items (+ tracked at-feet), players, exits.
// The description is intentionally absent — it lives in the story
// window. No blank lines anywhere.
void RoomWindow::renderNow() {
    QString roomText = "";

    QString name = gameDataContainer->getRoomName().trimmed();
    static const QRegularExpression trailingId(
        QStringLiteral("\\s*\\(\\d+\\)\\s*$"));
    name.remove(trailingId);
    QString headline;
    if(!name.isEmpty()) {
        TextUtils::plainToHtml(name);
        headline += "<span class=\"room-name\">" + name + "</span>";
    }
    QString roomNumber = gameDataContainer->getRoomNumber();
    if(!roomNumber.isEmpty()) {
        if(!headline.isEmpty()) headline += " ";
        headline += "<span class=\"room-number\">Room Number: "
                + roomNumber + "</span>";
    }
    roomText += headline.isEmpty() ? "" : headline + "\n";

    QStringList enemies, items;
    splitRoomObjs(gameDataContainer->getRoomObjsData(), enemies, items);
    if(!enemies.isEmpty())
        roomText += "<b>Enemies:</b> " + enemies.join(QStringLiteral(", ")) + "\n";

    const QStringList feet = gameDataContainer->getFeetItems();
    if(!items.isEmpty() || !feet.isEmpty()) {
        QString itemLine = QStringLiteral("<b>Items:</b>");
        if(!items.isEmpty())
            itemLine += " " + items.join(QStringLiteral(", "));
        if(!feet.isEmpty()) {
            QStringList feetEscaped;
            for(QString entry : feet) {
                TextUtils::plainToHtml(entry);
                feetEscaped << entry;
            }
            itemLine += " <b>(At feet:)</b> "
                    + feetEscaped.join(QStringLiteral(", "));
        }
        roomText += itemLine + "\n";
    }

    QString players = gameDataContainer->getRoomPlayers();
    roomText += players.isEmpty() ? "" : players + "\n";

    QString exits = gameDataContainer->getRoomExits();
    roomText += exits.isEmpty() ? "" : exits + "\n";

    writer->addText(roomText);
    if(!writer->isRunning()) writer->start();
}

void RoomWindow::setTitle(QString title) {
    dock->setWindowTitle(DOCK_TITLE_ROOM + title);
}

RoomWindow::~RoomWindow() {
    delete writer;
}
