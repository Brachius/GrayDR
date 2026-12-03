#include "mappicturewindow.h"

#include "../engine/travelgraph.h"

#include <QApplication>
#include <QCloseEvent>
#include <QFileInfo>
#include <QFont>
#include <QFontMetrics>
#include <QGraphicsEllipseItem>
#include <QGraphicsLineItem>
#include <QGraphicsPixmapItem>
#include <QGraphicsPolygonItem>
#include <QGraphicsRectItem>
#include <QGraphicsScene>
#include <QGraphicsSimpleTextItem>
#include <QHBoxLayout>
#include <QImage>
#include <QKeyEvent>
#include <QLabel>
#include <QMouseEvent>
#include <QPen>
#include <QPixmap>
#include <QPolygonF>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollBar>
#include <QSet>
#include <QSignalBlocker>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <cmath>

namespace {

// Room ids live on the items themselves, so a click is a lookup rather
// than a search through every box on the picture. Arrows carry the room
// on the next map to walk to; tabs carry the command to send.
const int kRoomIdKey = 0;
const int kPictureLinkKey = 1;   // a picture name: "Look at" it (drawn-map border names)
const int kGuessedKey = 2;
const int kLinkRoomKey = 3;      // an arrow: the room on the next map to walk to
const int kExitKey = 4;          // an exit tab: the command to send

const qreal kMinimumZoom = 0.25;
const qreal kMaximumZoom = 6.0;

// A click within this many SCREEN pixels of a square counts as a click
// on it; a press that moves further than kDragSlack before release is a
// drag, whatever it started on.
const int kClickReach = 14;
const int kDragSlack = 4;

// Drawn map geometry (scene units at zoom 1).
const int kCellPitch = 64;
const int kSquare = 22;
const int kArrow = 16;
const int kTabHeight = 13;
const int kTabGap = 5;
const int kBadge = 12;

QColor roomOutline() { return QColor(59, 167, 216); }
QColor roomFill() { return QColor(59, 167, 216, 60); }
QColor currentOutline() { return QColor(255, 107, 74); }
QColor waterFill() { return QColor(40, 90, 255); }
QColor darkFill() { return QColor(120, 120, 120); }
QColor linkYellow() { return QColor(255, 230, 0); }

// A room square painted blue on the community pictures is water.
bool looksBlue(const QColor& color)
{
    return color.blue() >= 150 && color.red() <= 110 && color.green() <= 120;
}

// The room you are in for the top line: its number (h249 on an event
// island, where the game prints "(**)"; Brachius 2026-11-01) and its title.
QString hereText(const QString& title, qint64 roomId)
{
    const QString label = GrayEngine::roomLabel(roomId);
    return title.isEmpty() ? label : label + QStringLiteral("  ") + title;
}

} // namespace

MapPictureView::MapPictureView(QWidget* parent) : QGraphicsView(parent) {
    setDragMode(QGraphicsView::ScrollHandDrag);
    setRenderHint(QPainter::SmoothPixmapTransform, true);
    setRenderHint(QPainter::Antialiasing, true);
    setTransformationAnchor(QGraphicsView::AnchorUnderMouse);
    viewport()->setMouseTracking(true);
}

void MapPictureView::setZoom(qreal factor) {
    factor = qBound(kMinimumZoom, factor, kMaximumZoom);
    if (qFuzzyCompare(factor, zoom_)) return;
    zoom_ = factor;
    QTransform transform;
    transform.scale(zoom_, zoom_);
    setTransform(transform);
    emit zoomChanged(zoom_);
}

void MapPictureView::fitWhole() {
    if (scene() == nullptr || scene()->sceneRect().isEmpty()) return;
    const QRectF whole = scene()->sceneRect();
    const QSize port = viewport()->size();
    if (port.isEmpty()) return;
    const qreal factor = qMin(port.width() / whole.width(), port.height() / whole.height());
    setZoom(qBound(kMinimumZoom, factor * 0.98, qreal(1.0)));
    centerOn(whole.center());
}

void MapPictureView::wheelEvent(QWheelEvent* event) {
    const int steps = event->angleDelta().y();
    if (steps == 0) {
        QGraphicsView::wheelEvent(event);
        return;
    }
    setZoom(zoom_ * (steps > 0 ? 1.15 : 1.0 / 1.15));
    event->accept();
}

QGraphicsItem* MapPictureView::targetNear(const QPoint& viewportPoint) const {
    if (scene() == nullptr) return nullptr;
    const QPointF point = mapToScene(viewportPoint);
    const qreal reach = kClickReach / zoom_;
    const QRectF window(point.x() - reach, point.y() - reach, reach * 2, reach * 2);
    QGraphicsItem* best = nullptr;
    qreal bestDistance = 0;
    const QList<QGraphicsItem*> candidates = scene()->items(window);
    for (QGraphicsItem* item : candidates) {
        if (!item->data(kRoomIdKey).isValid() && !item->data(kPictureLinkKey).isValid()
                && !item->data(kLinkRoomKey).isValid() && !item->data(kExitKey).isValid())
            continue;
        const QRectF box = item->sceneBoundingRect();
        // Distance from the point to the box (zero inside it).
        const qreal dx = qMax(qMax(box.left() - point.x(), point.x() - box.right()), qreal(0));
        const qreal dy = qMax(qMax(box.top() - point.y(), point.y() - box.bottom()), qreal(0));
        const qreal distance = std::sqrt(dx * dx + dy * dy);
        if (distance > reach) continue;
        if (best == nullptr || distance < bestDistance
                || (qFuzzyCompare(distance, bestDistance) && item->zValue() > best->zValue())) {
            best = item;
            bestDistance = distance;
        }
    }
    return best;
}

void MapPictureView::mousePressEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton) {
        pressed_ = true;
        pressPoint_ = event->pos();
    }
    // The base class starts the hand drag; a short press-and-release is
    // turned into a click on release.
    QGraphicsView::mousePressEvent(event);
}

void MapPictureView::mouseMoveEvent(QMouseEvent* event) {
    QGraphicsView::mouseMoveEvent(event);
    // Show the pointing hand whenever a square is within reach, not only
    // when the cursor sits on the square itself.
    if (pressed_) return;
    if (targetNear(event->pos()) != nullptr)
        viewport()->setCursor(Qt::PointingHandCursor);
    else
        viewport()->setCursor(Qt::OpenHandCursor);
}

void MapPictureView::mouseReleaseEvent(QMouseEvent* event) {
    QGraphicsView::mouseReleaseEvent(event);
    if (event->button() != Qt::LeftButton || !pressed_) return;
    pressed_ = false;
    const QPoint moved = event->pos() - pressPoint_;
    if (moved.manhattanLength() > kDragSlack) return;  // a drag, not a click
    QGraphicsItem* item = targetNear(event->pos());
    if (item == nullptr) return;
    const QVariant exitCommand = item->data(kExitKey);
    if (exitCommand.isValid()) {
        emit exitClicked(exitCommand.toString());
        return;
    }
    const QVariant linkRoom = item->data(kLinkRoomKey);
    if (linkRoom.isValid()) {
        // An arrow where the map changes: walk onto the next map.
        emit roomClicked(linkRoom.toLongLong());
        return;
    }
    const QVariant image = item->data(kPictureLinkKey);
    if (image.isValid()) {
        emit pictureLinkClicked(image.toString());
        return;
    }
    const QVariant stored = item->data(kRoomIdKey);
    if (stored.isValid())
        emit roomClicked(stored.toLongLong());
}

MapPictureWindow::MapPictureWindow(QWidget* parent)
    : QWidget(parent, Qt::Window) {
    setWindowTitle(tr("Map"));
    resize(900, 760);

    scene_ = new QGraphicsScene(this);
    view_ = new MapPictureView(this);
    view_->setScene(scene_);

    status_ = new QLabel(this);
    status_->setTextInteractionFlags(Qt::TextSelectableByMouse);

    homeButton_ = new QPushButton(tr("Where I am"), this);
    homeButton_->setToolTip(tr("Back to the map your room is on, centred on you"));
    drawnButton_ = new QPushButton(tr("Drawn"), this);
    drawnButton_->setCheckable(true);
    drawnButton_->setToolTip(tr("Show the map drawn from the travel data instead of the picture"));
    QPushButton* zoomOut = new QPushButton(tr("-"), this);
    QPushButton* zoomReset = new QPushButton(tr("100%"), this);
    QPushButton* zoomIn = new QPushButton(tr("+"), this);
    zoomOut->setFixedWidth(34);
    zoomIn->setFixedWidth(34);
    zoomReset->setFixedWidth(56);
    for (QPushButton* button : { homeButton_, drawnButton_, zoomOut, zoomReset, zoomIn })
        button->setFocusPolicy(Qt::NoFocus);  // keys stay with the map (and go to the game)

    QHBoxLayout* bar = new QHBoxLayout();
    bar->setContentsMargins(6, 4, 6, 4);
    bar->addWidget(status_, 1);
    bar->addWidget(homeButton_);
    bar->addWidget(drawnButton_);
    bar->addWidget(zoomOut);
    bar->addWidget(zoomReset);
    bar->addWidget(zoomIn);

    // The "Look at:" row: one button per picture that joins this one.
    nextRow_ = new QWidget(this);
    nextBar_ = new QHBoxLayout(nextRow_);
    nextBar_->setContentsMargins(6, 0, 6, 4);
    nextBar_->addWidget(new QLabel(tr("Look at:"), nextRow_));
    nextBar_->addStretch(1);
    nextRow_->hide();

    QVBoxLayout* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addLayout(bar);
    layout->addWidget(nextRow_);
    layout->addWidget(view_, 1);

    connect(view_, &MapPictureView::roomClicked,
            this, &MapPictureWindow::handleRoomClicked);
    connect(view_, &MapPictureView::pictureLinkClicked,
            this, &MapPictureWindow::pictureRequested);
    connect(view_, &MapPictureView::exitClicked,
            this, &MapPictureWindow::commandRequested);
    connect(homeButton_, &QPushButton::clicked, this, [this]() {
        centredRoomId_ = 0;  // force a re-centre on the next paint
        emit homeRequested();
    });
    connect(drawnButton_, &QPushButton::toggled, this, [this](bool wanted) {
        centredRoomId_ = 0;
        emit drawnMapToggled(wanted);
    });
    connect(zoomIn, &QPushButton::clicked, this,
            [this]() { view_->setZoom(view_->zoom() * 1.25); });
    connect(zoomOut, &QPushButton::clicked, this,
            [this]() { view_->setZoom(view_->zoom() / 1.25); });
    connect(zoomReset, &QPushButton::clicked, this,
            [this]() { view_->setZoom(1.0); });
    // The view must not eat keys the game wants.
    view_->setFocusPolicy(Qt::NoFocus);
    setFocusPolicy(Qt::StrongFocus);
}

MapPictureWindow::~MapPictureWindow() = default;

bool MapPictureWindow::drawnMapWanted() const {
    return drawnButton_ != nullptr && drawnButton_->isChecked();
}

void MapPictureWindow::setDrawnMapWanted(bool wanted) {
    if (drawnButton_ == nullptr) return;
    const QSignalBlocker blocker(drawnButton_);
    drawnButton_->setChecked(wanted);
}

void MapPictureWindow::clearNeighbourButtons() {
    for (QPushButton* button : nextButtons_) {
        nextBar_->removeWidget(button);
        button->deleteLater();
    }
    nextButtons_.clear();
    nextRow_->hide();
}

void MapPictureWindow::setNeighbourMaps(const QList<QPair<QString, QString>>& maps) {
    clearNeighbourButtons();
    if (maps.isEmpty()) return;
    int position = 1;  // after the "Look at:" label
    for (const QPair<QString, QString>& map : maps) {
        QPushButton* button = new QPushButton(map.second, nextRow_);
        button->setFocusPolicy(Qt::NoFocus);
        button->setToolTip(tr("Show the %1 map (this does not move you)").arg(map.second));
        const QString image = map.first;
        connect(button, &QPushButton::clicked, this,
                [this, image]() { emit pictureRequested(image); });
        nextBar_->insertWidget(position++, button);
        nextButtons_.append(button);
    }
    nextRow_->show();
}

void MapPictureWindow::clearScene() {
    scene_->clear();
    // scene()->clear() deletes the items, so these are dangling otherwise.
    picture_ = nullptr;
    currentRing_ = nullptr;
    boxes_.clear();
    guessedItems_.clear();
    exitItems_.clear();
    arrowSides_.clear();
    markRects_.clear();
    markTargets_.clear();
    drawnBoxes_.clear();
    pictureWaterRooms_.clear();
    pictureImage_ = QImage();
    drawnRootRoomId_ = 0;
    showingDrawn_ = false;
    scene_->setBackgroundBrush(Qt::NoBrush);
}

void MapPictureWindow::showNoMap(const QString& reason) {
    clearScene();
    clearNeighbourButtons();
    pictureName_.clear();
    currentRoomId_ = 0;
    centredRoomId_ = 0;
    status_->setText(reason);
}

QString MapPictureWindow::shortMapName(const QString& image) const {
    // "Zoluren, 60b, Segoltha River.png" -> "Segoltha River";
    // "therengia-30-riverhaven-1377284766.png" -> "riverhaven".
    QString name = QFileInfo(image).completeBaseName();
    if (name.contains(QStringLiteral(", "))) {
        name = name.section(QStringLiteral(", "), -1);
    } else if (name.contains(QLatin1Char('-'))) {
        QStringList parts = name.split(QLatin1Char('-'), QString::SkipEmptyParts);
        static const QRegularExpression digits(QStringLiteral("^\\d+[a-z]?$"));
        while (!parts.isEmpty() && digits.match(parts.last()).hasMatch()) parts.removeLast();
        if (parts.size() > 1) parts.removeFirst();          // region
        while (!parts.isEmpty() && digits.match(parts.first()).hasMatch()) parts.removeFirst();
        name = parts.join(QLatin1Char(' ')).replace(QLatin1Char('_'), QLatin1Char(' '));
    }
    return name.trimmed();
}

QRect MapPictureWindow::arrowBounds(const QRect& square, int dx, int dy) {
    const QPointF centre(square.left() + square.width() / 2.0, square.top() + square.height() / 2.0);
    const qreal length = std::sqrt(qreal(dx * dx + dy * dy));
    if (length <= 0) return QRect();
    const qreal ux = dx / length, uy = dy / length;
    const QPointF base = centre + QPointF(ux * (square.width() / 2.0 + 2), uy * (square.height() / 2.0 + 2));
    const QPointF tip = base + QPointF(ux * kArrow, uy * kArrow);
    const QPointF side(-uy * kArrow * 0.45, ux * kArrow * 0.45);
    QPolygonF arrow;
    arrow << tip << (base + side) << (base - side);
    return arrow.boundingRect().toAlignedRect();
}

bool MapPictureWindow::destinationAdjacent(const QRect& ring, const QRect& destination) {
    const int reach = kTabGap + kTabHeight + 14;
    return destination.intersects(ring.adjusted(-reach, -reach, reach, reach));
}

QSize MapPictureWindow::tabSize(const QString& label) {
    QFont font;
    font.setPointSizeF(7.5);
    font.setBold(true);
    const QFontMetrics metrics(font);
    return QSize(metrics.horizontalAdvance(label) + 8, kTabHeight);
}

// Where the map changes: one mark per square and target map. A compass
// move gets an arrow on that side of the square, pointing the way. A
// "go" move has no direction, so it gets a round yellow badge at the
// square's emptiest corner instead of a guessed arrow (Brachius 2026-10-11:
// every "go" arrow pointed east). Click either to walk onto that map;
// the name is on hover.
void MapPictureWindow::drawPictureLinks(const QList<MapPictureLink>& links) {
    QSet<QString> drawn;
    const PictureProbe probe(pictureImage_.isNull() ? nullptr : &pictureImage_);
    for (const MapPictureLink& link : links) {
        if (!boxes_.contains(link.fromRoomId) || link.image.isEmpty()) continue;
        const QString key = QString::number(link.fromRoomId) + QLatin1Char('|') + link.image;
        if (drawn.contains(key)) continue;
        drawn.insert(key);
        const MapRoomBox room = boxes_.value(link.fromRoomId);
        const QRect square(QPoint(room.x1, room.y1),
                           QSize(qMax(4, room.x2 - room.x1), qMax(4, room.y2 - room.y1)));
        const QString tip = tr("%1: onto the %2 map").arg(link.command, shortMapName(link.image));
        markTargets_[link.fromRoomId].insert(link.toRoomId);
        if (link.dx == 0 && link.dy == 0) {
            QList<QRect> obstacles = markRects_.value(link.fromRoomId);
            for (auto it = boxes_.begin(); it != boxes_.end(); ++it)
                if (it.key() != link.fromRoomId)
                    obstacles.append(QRect(QPoint(it->x1, it->y1), QPoint(it->x2, it->y2)));
            const QRect badge = MapPlacement::badgeRect(probe, square, kBadge, obstacles);
            markRects_[link.fromRoomId].append(badge);
            QGraphicsEllipseItem* item = scene_->addEllipse(
                badge, QPen(QColor(70, 50, 0), 1.2), QBrush(linkYellow()));
            item->setZValue(3);
            item->setData(kLinkRoomKey, QVariant(link.toRoomId));
            item->setToolTip(tip);
            continue;
        }
        const QPointF centre(square.left() + square.width() / 2.0, square.top() + square.height() / 2.0);
        const qreal length = std::sqrt(qreal(link.dx * link.dx + link.dy * link.dy));
        const qreal ux = link.dx / length, uy = link.dy / length;
        const QPointF base = centre + QPointF(ux * (square.width() / 2.0 + 2), uy * (square.height() / 2.0 + 2));
        const QPointF tipPoint = base + QPointF(ux * kArrow, uy * kArrow);
        const QPointF side(-uy * kArrow * 0.45, ux * kArrow * 0.45);
        QPolygonF arrow;
        arrow << tipPoint << (base + side) << (base - side);
        QGraphicsPolygonItem* item = scene_->addPolygon(
            arrow, QPen(QColor(70, 50, 0), 1.2), QBrush(linkYellow()));
        item->setZValue(3);
        item->setData(kLinkRoomKey, QVariant(link.toRoomId));
        item->setToolTip(tip);
        arrowSides_[link.fromRoomId].append(qMakePair(link.dx, link.dy));
        markRects_[link.fromRoomId].append(arrow.boundingRect().toAlignedRect());
    }
}

void MapPictureWindow::addRoomBox(const MapRoomBox& given, const QImage* picture) {
    MapRoomBox room = given;
    const int width = qMax(4, room.x2 - room.x1);
    const int height = qMax(4, room.y2 - room.y1);
    QColor fill = roomFill();
    QColor outline = roomOutline();
    const QPoint centre(room.x1 + width / 2, room.y1 + height / 2);
    if (!room.guessed && !room.water && picture != nullptr && picture->valid(centre)
            && looksBlue(picture->pixelColor(centre))) {
        room.water = true;
        pictureWaterRooms_.append(room.roomId);
    }
    if (room.water) outline = waterFill();
    if (room.dark) fill = darkFill();
    QPen pen(outline, 1.0);
    if (room.guessed) {
        // No good spot in the data: dashed and hollow, beside the room
        // it hangs off.
        pen = QPen(roomOutline(), 2.5, Qt::DashLine);
        fill = Qt::transparent;
    }
    QGraphicsRectItem* item = scene_->addRect(
            room.x1, room.y1, width, height, pen, QBrush(fill));
    item->setZValue(room.guessed ? 2 : 1);
    item->setData(kRoomIdKey, QVariant(room.roomId));
    if (room.guessed) {
        item->setData(kGuessedKey, QVariant(true));
        guessedItems_.append(item);
    }
    const QString title = room.title.isEmpty() ? QString::number(room.roomId) : room.title;
    item->setToolTip(room.guessed
                         ? tr("%1  —  the map data has no spot for this room; drawn beside the room it hangs off").arg(title)
                         : title);
    boxes_.insert(room.roomId, room);
}

void MapPictureWindow::replaceGuessedBoxes(const QList<MapRoomBox>& rooms) {
    for (QGraphicsRectItem* item : guessedItems_) {
        boxes_.remove(item->data(kRoomIdKey).toLongLong());
        scene_->removeItem(item);
        delete item;
    }
    guessedItems_.clear();
    for (const MapRoomBox& room : rooms)
        if (room.guessed && !boxes_.contains(room.roomId))
            addRoomBox(room, nullptr);
}

void MapPictureWindow::showMap(const QString& pictureName,
                               const QString& picturePath,
                               const QList<MapRoomBox>& rooms,
                               const QList<MapPictureLink>& links,
                               qint64 currentRoomId) {
    // Walking around a single map must not reload the picture: only the
    // ring moves. Reloading on every step would decode the image again on
    // every room change, which is the one expensive thing here.
    if (!showingDrawn_ && pictureName == pictureName_ && picture_ != nullptr) {
        const bool changed = currentRoomId != currentRoomId_;
        currentRoomId_ = currentRoomId;
        // The dashed box follows the character, so it is redrawn even
        // though the picture is not.
        replaceGuessedBoxes(rooms);
        if (boxes_.contains(currentRoomId_)) {
            const MapRoomBox room = boxes_.value(currentRoomId_);
            placeCurrentRoomRing(QRectF(room.x1, room.y1,
                                        qMax(4, room.x2 - room.x1),
                                        qMax(4, room.y2 - room.y1)),
                                 changed || centredRoomId_ != currentRoomId_);
            status_->setText(tr("%1  —  %2").arg(pictureName_, hereText(room.title, currentRoomId_)));
        } else {
            placeCurrentRoomRing(QRectF(), false);
            status_->setText(tr("%1  —  you are not on this map").arg(pictureName_));
        }
        return;
    }

    clearScene();
    pictureName_ = pictureName;
    currentRoomId_ = currentRoomId;

    QPixmap pixmap(picturePath);
    if (pixmap.isNull()) {
        pictureName_.clear();
        status_->setText(tr("Could not read the map picture %1").arg(pictureName));
        return;
    }
    picture_ = scene_->addPixmap(pixmap);
    picture_->setZValue(0);
    scene_->setSceneRect(pixmap.rect());

    // Read the water rooms off the picture: a blue square is water. The
    // picture is kept to place badges and tabs on empty paper.
    pictureImage_ = pixmap.toImage();
    for (const MapRoomBox& room : rooms)
        addRoomBox(room, &pictureImage_);
    drawPictureLinks(links);

    if (boxes_.contains(currentRoomId_)) {
        const MapRoomBox room = boxes_.value(currentRoomId_);
        view_->setZoom(1.0);
        placeCurrentRoomRing(QRectF(room.x1, room.y1,
                                    qMax(4, room.x2 - room.x1),
                                    qMax(4, room.y2 - room.y1)), true);
        status_->setText(tr("%1  —  %2").arg(pictureName_, hereText(room.title, currentRoomId_)));
    } else {
        // A map the user asked to look at: show it whole, no ring.
        placeCurrentRoomRing(QRectF(), false);
        view_->fitWhole();
        status_->setText(tr("%1  —  you are not on this map").arg(pictureName_));
    }
    if (!pictureWaterRooms_.isEmpty())
        emit waterRoomsSeen(pictureWaterRooms_);
}

void MapPictureWindow::showDrawnMap(const GrayEngine::DrawnMap& map,
                                    qint64 currentRoomId) {
    const bool sameDrawing = showingDrawn_ && drawnRootRoomId_ == map.rootRoomId
        && drawnBoxes_.size() == map.rooms.size();
    const int scrollX = view_->horizontalScrollBar()->value();
    const int scrollY = view_->verticalScrollBar()->value();
    const bool changed = currentRoomId != currentRoomId_;

    clearScene();
    clearNeighbourButtons();
    showingDrawn_ = true;
    drawnRootRoomId_ = map.rootRoomId;
    pictureName_.clear();
    currentRoomId_ = currentRoomId;
    scene_->setBackgroundBrush(QBrush(Qt::black));

    QFont labelFont;
    labelFont.setPointSize(8);
    QFont nameFont;
    nameFont.setPointSize(8);
    nameFont.setBold(true);

    QHash<qint64, QPointF> centres;
    for (const GrayEngine::DrawnRoom& room : map.rooms) {
        const qreal x = room.column * kCellPitch - kSquare / 2.0;
        const qreal y = room.row * kCellPitch - kSquare / 2.0;
        centres.insert(room.roomId, QPointF(x + kSquare / 2.0, y + kSquare / 2.0));
        drawnBoxes_.insert(room.roomId, QRectF(x, y, kSquare, kSquare));
    }

    // Lines first so the squares sit on top of them.
    for (const GrayEngine::DrawnLink& link : map.links) {
        if (!centres.contains(link.fromRoomId) || !centres.contains(link.toRoomId)) continue;
        const QPointF a = centres.value(link.fromRoomId);
        const QPointF b = centres.value(link.toRoomId);
        QGraphicsLineItem* line = scene_->addLine(QLineF(a, b), QPen(Qt::white, 1.0));
        line->setZValue(1);
        if (link.label.isEmpty()) continue;
        QGraphicsSimpleTextItem* text = scene_->addSimpleText(link.label, labelFont);
        text->setBrush(QBrush(linkYellow()));
        text->setZValue(2);
        const QPointF middle((a.x() + b.x()) / 2, (a.y() + b.y()) / 2);
        text->setPos(middle.x() - text->boundingRect().width() / 2,
                     middle.y() - text->boundingRect().height() / 2);
    }

    for (const GrayEngine::DrawnRoom& room : map.rooms) {
        const QRectF box = drawnBoxes_.value(room.roomId);
        QColor fill = Qt::black;
        if (room.water) fill = waterFill();
        else if (room.dark) fill = darkFill();
        const bool boundary = room.image != map.rootImage;
        QGraphicsRectItem* item = scene_->addRect(
            box, QPen(boundary ? linkYellow() : Qt::white, boundary ? 2.0 : 1.5), QBrush(fill));
        item->setZValue(3);
        item->setData(kRoomIdKey, QVariant(room.roomId));
        const QString title = room.title.isEmpty() ? QString::number(room.roomId) : room.title;
        item->setToolTip(boundary && !room.image.isEmpty()
                             ? tr("%1  (on map %2)").arg(title, shortMapName(room.image))
                             : title);
        if (boundary && !room.image.isEmpty()) {
            // The edge of the drawing: say which picture continues here,
            // and let a click on the name open that picture.
            QGraphicsSimpleTextItem* text = scene_->addSimpleText(shortMapName(room.image), nameFont);
            text->setBrush(QBrush(linkYellow()));
            text->setZValue(3);
            text->setPos(box.right() + 3, box.top() - 2);
            text->setData(kPictureLinkKey, QVariant(room.image));
            text->setToolTip(tr("Show the %1 map").arg(shortMapName(room.image)));
        }
    }
    scene_->setSceneRect(scene_->itemsBoundingRect().adjusted(-kCellPitch, -kCellPitch,
                                                             kCellPitch, kCellPitch));

    if (drawnBoxes_.contains(currentRoomId_)) {
        placeCurrentRoomRing(drawnBoxes_.value(currentRoomId_),
                             changed || !sameDrawing || centredRoomId_ != currentRoomId_);
    } else {
        placeCurrentRoomRing(QRectF(), false);
    }
    if (sameDrawing && !changed) {
        view_->horizontalScrollBar()->setValue(scrollX);
        view_->verticalScrollBar()->setValue(scrollY);
    }
    const QString title = drawnBoxes_.contains(currentRoomId_)
        ? QString() : tr("you are not on this drawing");
    QString here;
    for (const GrayEngine::DrawnRoom& room : map.rooms)
        if (room.roomId == currentRoomId_) here = hereText(room.title, room.roomId);
    status_->setText(tr("Drawn from the travel data (%1 rooms)%2%3")
                         .arg(map.rooms.size())
                         .arg(here.isEmpty() ? QString() : QStringLiteral("  —  ") + here)
                         .arg(title.isEmpty() ? QString() : QStringLiteral("  —  ") + title));
}

void MapPictureWindow::placeCurrentRoomRing(const QRectF& box, bool recentre) {
    if (currentRing_ != nullptr) {
        scene_->removeItem(currentRing_);
        delete currentRing_;
        currentRing_ = nullptr;
    }
    clearExitTabs();
    if (box.isNull()) return;
    currentRing_ = scene_->addRect(
            box.adjusted(-4, -4, 4, 4),
            QPen(currentOutline(), 2.0), QBrush(Qt::NoBrush));
    currentRing_->setZValue(4);
    drawExitTabs(box.adjusted(-4, -4, 4, 4));
    // Only a room change re-centres: a map the user dragged somewhere
    // stays there while the game keeps sending room updates about
    // arrivals and departures (Brachius 2026-10-11: "snaps back").
    if (recentre) {
        view_->centerOn(currentRing_);
        centredRoomId_ = currentRoomId_;
    }
}

void MapPictureWindow::setExits(const QList<MapExit>& exits) {
    exits_ = exits;
    if (currentRing_ != nullptr)
        drawExitTabs(currentRing_->rect());
}

void MapPictureWindow::clearExitTabs() {
    for (QGraphicsItem* item : exitItems_) {
        scene_->removeItem(item);
        delete item;
    }
    exitItems_.clear();
}

QList<QRect> MapPictureWindow::obstaclesFor(qint64 roomId) const {
    QList<QRect> obstacles = markRects_.value(roomId);
    for (auto it = boxes_.begin(); it != boxes_.end(); ++it)
        if (it.key() != roomId)
            obstacles.append(QRect(QPoint(it->x1, it->y1),
                                   QSize(qMax(4, it->x2 - it->x1), qMax(4, it->y2 - it->y1))));
    return obstacles;
}

// Small tabs around the ring: compass exits on their side of it (slid
// aside when a neighbour's square is in the way), odd moves ("go gate")
// on whichever spot around the ring has the emptiest paper and no square
// under it, read from the picture. Each tab is one click, one command.
void MapPictureWindow::drawExitTabs(const QRectF& ring) {
    clearExitTabs();
    if (exits_.isEmpty()) return;
    QFont font;
    font.setPointSizeF(7.5);
    font.setBold(true);
    const QRect ringRect = ring.toAlignedRect();
    const QList<QPair<int, int>> arrows = arrowSides_.value(currentRoomId_);
    const PictureProbe probe(pictureImage_.isNull() ? nullptr : &pictureImage_);
    QList<QRect> obstacles = obstaclesFor(currentRoomId_);
    QList<QPair<int, int>> takenSides;
    for (const MapExit& exit : exits_)
        if (exit.compass) takenSides.append(qMakePair(exit.dx, exit.dy));
    for (const QPair<int, int>& arrow : arrows)
        takenSides.append(arrow);
    const QSet<qint64> marked = markTargets_.value(currentRoomId_);
    for (const MapExit& exit : exits_) {
        // An arrow or badge already leads where this tab would: one
        // control per move, so the tab is left out.
        if (marked.contains(exit.toRoomId)) continue;
        if (boxes_.contains(exit.toRoomId)) {
            const MapRoomBox to = boxes_.value(exit.toRoomId);
            const QRect destination(QPoint(to.x1, to.y1), QSize(qMax(4, to.x2 - to.x1), qMax(4, to.y2 - to.y1)));
            if (destinationAdjacent(ringRect, destination)) continue;   // the square is the control
        }
        QGraphicsSimpleTextItem* text = scene_->addSimpleText(exit.label, font);
        const QSize size(int(text->boundingRect().width()) + 8, kTabHeight);
        QRect spot;
        if (exit.compass) {
            // An arrow where the map changes sits on this side already:
            // the tab goes out past it rather than on top of it.
            const int past = arrows.contains(qMakePair(exit.dx, exit.dy)) ? kArrow + 6 : 0;
            spot = MapPlacement::compassTabRect(ringRect, size, kTabGap, past, exit.dx, exit.dy, obstacles);
        } else {
            int dx = 0, dy = 1;
            spot = MapPlacement::tabRect(probe, ringRect, size, kTabGap, takenSides, obstacles, &dx, &dy);
            takenSides.append(qMakePair(dx, dy));
        }
        obstacles.append(spot);
        QGraphicsRectItem* tab = scene_->addRect(
            spot, QPen(currentOutline(), 1.0), QBrush(QColor(20, 20, 20, 235)));
        tab->setZValue(6);
        tab->setData(kExitKey, QVariant(exit.command));
        tab->setToolTip(tr("Send: %1").arg(exit.command));
        text->setParentItem(tab);
        text->setBrush(QBrush(Qt::white));
        text->setPos(spot.left() + 4, spot.top() + (kTabHeight - text->boundingRect().height()) / 2);
        text->setData(kExitKey, QVariant(exit.command));
        exitItems_.append(tab);
    }
}

void MapPictureWindow::zoomOnCurrentRoom(qreal factor) {
    view_->setZoom(factor);
    if (currentRing_ != nullptr) view_->centerOn(currentRing_);
}

void MapPictureWindow::handleRoomClicked(qint64 roomId) {
    if (roomId == currentRoomId_) return;
    emit travelRequested(roomId);
}

void MapPictureWindow::keyPressEvent(QKeyEvent* event) {
    // Keys typed over the map belong to the game. Hand the command line
    // a copy; it handles typing, Enter and history exactly as if it had
    // focus. Only the plain Escape stays here (closes nothing, clears
    // nothing: there is nothing to clear on a map).
    if (keyboardTarget_ != nullptr && event->key() != Qt::Key_Escape) {
        QKeyEvent copy(QEvent::KeyPress, event->key(), event->modifiers(),
                       event->text(), event->isAutoRepeat(), event->count());
        QApplication::sendEvent(keyboardTarget_, &copy);
        event->accept();
        return;
    }
    QWidget::keyPressEvent(event);
}

void MapPictureWindow::closeEvent(QCloseEvent* event) {
    // Release the picture the moment the window shuts; a decoded map is
    // several megabytes and there is no reason to hold it while closed.
    clearScene();
    pictureName_.clear();
    centredRoomId_ = 0;
    QWidget::closeEvent(event);
}
