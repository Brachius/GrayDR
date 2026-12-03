#ifndef MAPPLACEMENT_H
#define MAPPLACEMENT_H

#include <QColor>
#include <QImage>
#include <QList>
#include <QPair>
#include <QRect>
#include <QSize>

// Reads a community map picture so marks can be placed where the artist
// left room: a "go" badge at the emptiest corner of its square, a tab on
// the emptiest side of the ring, never on another square (Brachius
// 2026-10-11: "why did you write that over the road when there's tons
// of empty space to the east").
class PictureProbe {
public:
    explicit PictureProbe(const QImage* image);

    bool valid() const { return image_ != nullptr && !image_->isNull(); }
    // The picture's paper colour: the most common colour, coarsely binned.
    QColor background() const { return background_; }
    // Fraction (0..1) of the area's pixels that are not paper: squares,
    // lines, text, trees, water. Off-picture pixels count as content so
    // nothing is pushed off the edge.
    double content(const QRect& area) const;

private:
    const QImage* image_ = nullptr;
    QColor background_;
};

namespace MapPlacement {

// How much a candidate spot costs: the paper content under it plus a
// heavy penalty per obstacle (square, badge, other tab) it overlaps.
double cost(const PictureProbe& probe, const QRect& spot, const QList<QRect>& obstacles);

// A "go" badge at the cheapest of the four corners of a square.
QRect badgeRect(const PictureProbe& probe, const QRect& square, int size,
                const QList<QRect>& obstacles);

// A tab for a move with no direction: the cheapest spot around the ring
// among the four sides, the four corners and the four sides further out,
// skipping sides already taken (dx,dy pairs: E=1,0 W=-1,0 S=0,1 N=0,-1).
QRect tabRect(const PictureProbe& probe, const QRect& ring, const QSize& tab, int gap,
              const QList<QPair<int, int>>& takenSides, const QList<QRect>& obstacles,
              int* chosenDx, int* chosenDy);

// A compass tab: on its side of the ring, pushed `past` further out when
// an arrow sits there; if that lands on an obstacle, slid sideways or
// further out until clear.
QRect compassTabRect(const QRect& ring, const QSize& tab, int gap, int past, int dx, int dy,
                     const QList<QRect>& obstacles);

} // namespace MapPlacement

#endif // MAPPLACEMENT_H
