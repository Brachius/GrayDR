#ifndef MAPCOMPOSER_H
#define MAPCOMPOSER_H

#include <QHash>
#include <QImage>
#include <QList>
#include <QPair>
#include <QRect>
#include <QSet>
#include <QString>
#include <QtGlobal>

#include "mappicturewindow.h"

namespace GrayEngine {
class RoomMarkStore;
class TravelPackRuntime;
}

// Everything the map window needs for one picture, worked out from the
// travel pack and the learned marks. Pure data in, pure data out: the
// window paints it, a test can render it without a game session.
struct MapComposition {
    QString image;
    QList<MapRoomBox> boxes;
    QList<MapPictureLink> links;                 // the arrows where the map changes
    QList<QPair<QString, QString>> neighbours;   // (image, short name) for "Look at:"
    bool currentOnPicture = false;
};

class MapComposer {
public:
    MapComposer(const GrayEngine::TravelPackRuntime* pack,
                GrayEngine::RoomMarkStore* marks);

    // The folder the pictures live in (game-data/maps). With it set, a
    // data square that sits on no block the artist drew is treated as
    // unplaced: the community data puts some rooms in the wrong corner
    // of a picture (Brachius 2026-10-11: "that's definitely not harmless").
    void setPictureDirectory(const QString& directory) { pictureDirectory_ = directory; }
    // Rooms whose data square floats on nothing, found once per picture.
    QSet<qint64> floatingSquares(const QString& image);
    // True when the pixels under the box differ from the pixels around
    // it (a drawn block), false when it sits on plain background.
    static bool looksDrawn(const QImage& picture, const QRect& box);

    // Which picture a room is drawn on ("" for none); one pack query per
    // room, ever.
    QString imageOfRoom(qint64 roomId);
    // The picture one move away from a room that is on none: the first
    // exit that lands on a pictured room decides.
    QString nearbyPicture(qint64 roomId);

    MapComposition compose(const QString& image, qint64 currentRoomId);
    // The exits of a room as tabs for the ring (compass first).
    QList<MapExit> exits(qint64 roomId);

    // "Zoluren, 60b, Segoltha River.png" -> "Segoltha River";
    // "therengia-30-riverhaven-1377284766.png" -> "riverhaven".
    static QString shortMapName(const QString& image);

private:
    QList<MapPictureLink> pictureLinks(const QString& image);

    const GrayEngine::TravelPackRuntime* pack_ = nullptr;
    GrayEngine::RoomMarkStore* marks_ = nullptr;
    QString pictureDirectory_;
    QHash<qint64, QString> imageOfRoom_;
    QHash<QString, QList<MapPictureLink>> links_;
    QHash<QString, QSet<qint64>> floating_;
};

#endif // MAPCOMPOSER_H
