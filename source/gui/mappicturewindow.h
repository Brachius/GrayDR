#ifndef MAPPICTUREWINDOW_H
#define MAPPICTUREWINDOW_H

#include <QGraphicsView>
#include <QHash>
#include <QSet>
#include <QList>
#include <QPair>
#include <QPoint>
#include <QString>
#include <QWidget>
#include <QtGlobal>

#include "../engine/drawnmap.h"
#include "mapplacement.h"

#include <QImage>

class QGraphicsScene;
class QGraphicsPixmapItem;
class QGraphicsRectItem;
class QHBoxLayout;
class QImage;
class QLabel;
class QPushButton;

// One room's box on a community-drawn map picture, already resolved by the
// caller. The window is a dumb view: it never touches the travel pack, it
// is handed a picture and a list of boxes and paints them.
//
// guessed: the data has no good spot for this room (none, or one on
// blank paper). Only the room the character stands in is ever drawn this
// way, dashed beside the room it hangs off, so the ring has a home.
struct MapRoomBox {
    qint64 roomId = 0;
    QString title;
    int x1 = 0;
    int y1 = 0;
    int x2 = 0;
    int y2 = 0;
    bool water = false;
    bool dark = false;
    bool guessed = false;
};

// One exit of the room the character stands in, drawn as a small tab on
// the ring: click N and GrayDR sends "north". The tabs work however
// wrong the picture's coordinates are (Brachius 2026-10-11: "I STILL CAN'T
// GO NORTH HERE").
struct MapExit {
    qint64 toRoomId = 0;   // where the move lands (its square, if drawn, is the control)
    QString command;   // what gets sent: "north", "go gate", "climb ladder"
    QString label;     // what the tab says: "N", "GO GATE"
    int dx = 0;        // compass side of the ring (-1, 0, 1); 0,0 = odd move
    int dy = 0;
    bool compass = false;
};

// A place where the map changes: a move that leaves this picture for
// another one. Drawn as an arrow on the edge of the square it leaves
// from, pointing the way; clicking it walks you onto that map (Brachius
// 2026-10-11: "it knows where it changes maps, make something to click").
struct MapPictureLink {
    qint64 fromRoomId = 0;
    qint64 toRoomId = 0;
    QString command;     // the move as typed ("north", "go trail")
    QString image;       // the picture the move lands on
    int dx = 0;          // -1, 0, 1: which side of the square the arrow sits on
    int dy = 0;
};

// The view. Split out so wheel-zoom and click-to-room stay off the window
// class, which only wires the furniture around it.
class MapPictureView : public QGraphicsView {
    Q_OBJECT

public:
    explicit MapPictureView(QWidget* parent = nullptr);

    void setZoom(qreal factor);
    qreal zoom() const { return zoom_; }
    // Zoom out until the whole scene fits the viewport (a map you are
    // not on opens readable, not at the last map's zoom).
    void fitWhole();

signals:
    void roomClicked(qint64 roomId);
    void pictureLinkClicked(QString image);
    // An exit tab on the ring: send this one command.
    void exitClicked(QString command);
    void zoomChanged(qreal factor);

protected:
    void wheelEvent(QWheelEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;

private:
    // The room box, arrow or tab nearest the viewport point, within a
    // few screen pixels, or nullptr. A click no longer has to land on the
    // 4-pixel square itself (Brachius 2026-10-11).
    QGraphicsItem* targetNear(const QPoint& viewportPoint) const;

    qreal zoom_ = 1.0;
    QPoint pressPoint_;
    bool pressed_ = false;
};

// A community map picture with your room ringed on it, or, where no
// picture exists (or on request), a map drawn from the travel data.
//
// Deliberately a plain top-level window, never a modal dialog. Lich's map
// takes the keyboard hostage until you close it, because theirs is a
// script holding a GTK loop; ours is part of the program, so it opens
// beside the game and you keep typing (user complaint 2026-09-14). Keys
// typed with this window in front go to the game's command line
// (setKeyboardTarget), so "n" and Enter walk you without clicking back.
//
// Memory: exactly one picture is held, and it is released when the window
// closes. The largest picture in the corpus is about 11 MB uncompressed,
// a typical one under 4 MB, and nothing is held for a character that
// never opens a map. A drawn map is a few hundred small shapes.
class MapPictureWindow : public QWidget {
    Q_OBJECT

public:
    explicit MapPictureWindow(QWidget* parent = nullptr);
    ~MapPictureWindow() override;

    // Paint a picture and its rooms. Called again whenever the character
    // moves; when the picture is unchanged this only moves the ring, so
    // walking around does not reload the image. The view re-centres only
    // when the room changes: a dragged map stays where you left it.
    void showMap(const QString& pictureName, const QString& picturePath,
                 const QList<MapRoomBox>& rooms,
                 const QList<MapPictureLink>& links, qint64 currentRoomId);

    // The exits of the current room, drawn as tabs on the ring. Set
    // before showMap/showDrawnMap for the room about to be ringed.
    void setExits(const QList<MapExit>& exits);

    // The "Look at:" buttons: every picture that joins the one on show
    // (image, short name). Set with each showMap.
    void setNeighbourMaps(const QList<QPair<QString, QString>>& maps);

    // Paint a map drawn from the travel data (engine/drawnmap.h).
    void showDrawnMap(const GrayEngine::DrawnMap& map, qint64 currentRoomId);

    // The character is somewhere with no picture at all (about a quarter
    // of the game). Say so rather than showing a stale map.
    void showNoMap(const QString& reason);

    QString currentPicture() const { return pictureName_; }
    // Zoom and centre on the ring (tests render close-ups with this).
    void zoomOnCurrentRoom(qreal factor);

    // Geometry shared with the all-map audit (tests/engine-map-window):
    // where a compass arrow, a "go" badge and a tab land for a square.
    static QRect arrowBounds(const QRect& square, int dx, int dy);
    static int badgeSize() { return 12; }
    static int tabHeight() { return 13; }
    static int tabGap() { return 5; }
    static QSize tabSize(const QString& label);
    // A compass tab is left out when the destination's square is drawn
    // this close to the ring: clicking the square is the same one step,
    // and the tab would only cover it (tight-packed maps).
    static bool destinationAdjacent(const QRect& ring, const QRect& destination);
    // The "Drawn" button: show the drawn map even where a picture exists.
    bool drawnMapWanted() const;
    void setDrawnMapWanted(bool wanted);

    // Where keys typed over the map go (the game's command line).
    void setKeyboardTarget(QWidget* target) { keyboardTarget_ = target; }

signals:
    // A room the user clicked, for the caller to travel to.
    void travelRequested(qint64 roomId);
    // An exit tab the user clicked: send this one command to the game.
    void commandRequested(QString command);
    // A "Look at:" button or a drawn-map border name: show this picture.
    void pictureRequested(QString image);
    // "Where I am": back to the picture (or drawn map) of the current room.
    void homeRequested();
    // The "Drawn" button changed.
    void drawnMapToggled(bool wanted);
    // Blue squares read off a freshly loaded picture.
    void waterRoomsSeen(QList<qint64> roomIds);

protected:
    void closeEvent(QCloseEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;

private slots:
    void handleRoomClicked(qint64 roomId);

private:
    void clearScene();
    void placeCurrentRoomRing(const QRectF& box, bool recentre);
    void drawPictureLinks(const QList<MapPictureLink>& links);
    // Paint one room box; the dashed one is tracked so a room change on
    // the same picture can swap it without reloading the picture.
    void addRoomBox(const MapRoomBox& room, const QImage* picture);
    void replaceGuessedBoxes(const QList<MapRoomBox>& rooms);
    void drawExitTabs(const QRectF& ring);
    void clearExitTabs();
    void clearNeighbourButtons();
    QString shortMapName(const QString& image) const;

    MapPictureView* view_ = nullptr;
    QGraphicsScene* scene_ = nullptr;
    QGraphicsPixmapItem* picture_ = nullptr;
    QGraphicsRectItem* currentRing_ = nullptr;
    QLabel* status_ = nullptr;
    QPushButton* drawnButton_ = nullptr;
    QPushButton* homeButton_ = nullptr;
    QHBoxLayout* nextBar_ = nullptr;
    QWidget* nextRow_ = nullptr;
    QList<QPushButton*> nextButtons_;
    QWidget* keyboardTarget_ = nullptr;

    QString pictureName_;
    QHash<qint64, MapRoomBox> boxes_;
    QList<QGraphicsRectItem*> guessedItems_;
    QList<MapExit> exits_;
    QHash<qint64, QList<QPair<int, int>>> arrowSides_;   // room -> sides with an arrow
    QHash<qint64, QList<QRect>> markRects_;              // room -> its arrows and badges
    QHash<qint64, QSet<qint64>> markTargets_;            // room -> where those marks lead
    QList<QRect> obstaclesFor(qint64 roomId) const;      // every other square + the room's marks
    QList<QGraphicsItem*> exitItems_;
    QHash<qint64, QRectF> drawnBoxes_;
    QList<qint64> pictureWaterRooms_;
    QImage pictureImage_;   // the loaded picture, for placing badges and tabs on empty paper
    qint64 drawnRootRoomId_ = 0;
    qint64 currentRoomId_ = 0;
    qint64 centredRoomId_ = 0;
    bool showingDrawn_ = false;
};

#endif // MAPPICTUREWINDOW_H
