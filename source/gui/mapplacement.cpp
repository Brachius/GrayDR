#include "mapplacement.h"

#include <QHash>

#include <cmath>

PictureProbe::PictureProbe(const QImage* image) : image_(image)
{
    background_ = Qt::white;
    if (!valid()) return;
    // Most common colour on a coarse grid, binned to 16 levels per channel.
    QHash<quint32, int> counts;
    const int step = qMax(1, qMin(image_->width(), image_->height()) / 200);
    for (int y = 0; y < image_->height(); y += step) {
        for (int x = 0; x < image_->width(); x += step) {
            const QColor c = image_->pixelColor(x, y);
            const quint32 key = (quint32(c.red() >> 4) << 8) | (quint32(c.green() >> 4) << 4) | quint32(c.blue() >> 4);
            counts[key] += 1;
        }
    }
    quint32 best = 0;
    int bestCount = -1;
    for (auto it = counts.begin(); it != counts.end(); ++it) {
        if (it.value() > bestCount) { bestCount = it.value(); best = it.key(); }
    }
    background_ = QColor(int((best >> 8) & 15) * 17, int((best >> 4) & 15) * 17, int(best & 15) * 17);
}

double PictureProbe::content(const QRect& area) const
{
    if (!valid() || area.isEmpty()) return 1.0;
    int content = 0, total = 0;
    for (int y = area.top(); y <= area.bottom(); ++y) {
        for (int x = area.left(); x <= area.right(); ++x) {
            ++total;
            if (!image_->valid(x, y)) { ++content; continue; }
            const QColor c = image_->pixelColor(x, y);
            const double dr = c.red() - background_.red();
            const double dg = c.green() - background_.green();
            const double db = c.blue() - background_.blue();
            if (std::sqrt(dr * dr + dg * dg + db * db) > 48.0) ++content;
        }
    }
    return total == 0 ? 1.0 : double(content) / total;
}

namespace MapPlacement {

double cost(const PictureProbe& probe, const QRect& spot, const QList<QRect>& obstacles)
{
    double total = probe.valid() ? probe.content(spot.adjusted(-2, -2, 2, 2)) : 0.0;
    for (const QRect& obstacle : obstacles)
        if (obstacle.intersects(spot)) total += 1.0;
    return total;
}

QRect badgeRect(const PictureProbe& probe, const QRect& square, int size,
                const QList<QRect>& obstacles)
{
    // Corners, outward of the square by 3 px: top-right first so a plain
    // picture always gets the same answer.
    const QList<QPair<int, int>> corners = {
        qMakePair(1, -1), qMakePair(1, 1), qMakePair(-1, -1), qMakePair(-1, 1) };
    QRect best;
    double bestCost = 1e9;
    for (int ring = 0; ring < 2 && (best.isNull() || bestCost >= 1.0); ++ring) {
        for (const QPair<int, int>& corner : corners) {
            const int out = 3 + ring * (size + 2);
            const int x = corner.first > 0 ? square.right() + out : square.left() - out - size;
            const int y = corner.second > 0 ? square.bottom() + out : square.top() - out - size;
            const QRect candidate(x, y, size, size);
            const double c = cost(probe, candidate, obstacles);
            if (c < bestCost - 0.02) { bestCost = c; best = candidate; }
        }
    }
    return best;
}

namespace {

QRect sideRect(const QRect& ring, const QSize& tab, int gap, int dx, int dy)
{
    // dx,dy in {-1,0,1}: a side (one zero) or a corner (none zero).
    int x = 0, y = 0;
    if (dx > 0) x = ring.right() + gap;
    else if (dx < 0) x = ring.left() - gap - tab.width();
    else x = ring.center().x() - tab.width() / 2;
    if (dy > 0) y = ring.bottom() + gap;
    else if (dy < 0) y = ring.top() - gap - tab.height();
    else y = ring.center().y() - tab.height() / 2;
    return QRect(x, y, tab.width(), tab.height());
}

} // namespace

QRect tabRect(const PictureProbe& probe, const QRect& ring, const QSize& tab, int gap,
              const QList<QPair<int, int>>& takenSides, const QList<QRect>& obstacles,
              int* chosenDx, int* chosenDy)
{
    // Sides first (east, west, south, north), then corners, then the sides
    // again further out; earlier spots win ties so placement is stable.
    struct Spot { int dx; int dy; int extra; };
    const QList<Spot> spots = {
        {1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0},
        {1, 1, 0}, {1, -1, 0}, {-1, 1, 0}, {-1, -1, 0},
        {1, 0, 1}, {-1, 0, 1}, {0, 1, 1}, {0, -1, 1},
        {1, 1, 1}, {1, -1, 1}, {-1, 1, 1}, {-1, -1, 1},
        {1, 0, 2}, {-1, 0, 2}, {0, 1, 2}, {0, -1, 2},
        {1, 1, 2}, {1, -1, 2}, {-1, 1, 2}, {-1, -1, 2} };
    QRect best;
    double bestCost = 1e9;
    int bestDx = 0, bestDy = 1;
    for (const Spot& spot : spots) {
        if (takenSides.contains(qMakePair(spot.dx, spot.dy))) continue;
        const int reach = gap + spot.extra * (tab.height() + 4);
        const QRect candidate = sideRect(ring, tab, reach, spot.dx, spot.dy);
        const double c = cost(probe, candidate, obstacles);
        if (c < bestCost - 0.02) { bestCost = c; best = candidate; bestDx = spot.dx; bestDy = spot.dy; }
        if (c <= 0.0) break;   // nothing beats empty paper on the first side
    }
    if (best.isNull()) {
        best = sideRect(ring, tab, gap + 2 * (tab.height() + 4), 0, 1);
        bestDx = 0; bestDy = 1;
    }
    if (chosenDx) *chosenDx = bestDx;
    if (chosenDy) *chosenDy = bestDy;
    return best;
}

QRect compassTabRect(const QRect& ring, const QSize& tab, int gap, int past, int dx, int dy,
                     const QList<QRect>& obstacles)
{
    const auto clear = [&](const QRect& spot) {
        for (const QRect& obstacle : obstacles)
            if (obstacle.intersects(spot)) return false;
        return true;
    };
    const QRect first = sideRect(ring, tab, gap + past, dx, dy);
    if (clear(first)) return first;
    // Slide sideways off the line to the neighbour, then try further out.
    const int slide = tab.width() / 2 + 6;
    const QList<QPoint> shifts = {
        QPoint(-dy * slide, dx * slide), QPoint(dy * slide, -dx * slide),
        QPoint(0, 0) };
    for (int extra = 0; extra <= 2; ++extra) {
        const QRect base = sideRect(ring, tab, gap + past + extra * (tab.height() + 4), dx, dy);
        for (const QPoint& shift : shifts) {
            const QRect candidate = base.translated(shift);
            if (clear(candidate)) return candidate;
        }
    }
    return first;
}

} // namespace MapPlacement
