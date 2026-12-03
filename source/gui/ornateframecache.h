#ifndef ORNATEFRAMECACHE_H
#define ORNATEFRAMECACHE_H

#include <QPainter>
#include <QPixmap>
#include <QPixmapCache>
#include <QRect>
#include <QString>

// The ornate chrome (0.5.59 bottom-UI redesign) slices and rescales a
// 1024x1024 source image with multiple drawPixmap calls inside
// paintEvent, at every repaint. Roundtime ticks, vitals pushes,
// keystrokes, and dock-title repaints run those paints continuously, and
// with six sessions sharing the GUI thread one hunting character was
// enough to lag typing app-wide (live regression 2026-08-26). Compose
// each chrome piece once per target size, cache it, and blit thereafter;
// the pixels are identical because the caller's own compose function
// draws them.
template <typename Compose>
inline void drawCachedOrnateChrome(QPainter* painter, const QRect& rect,
                                   const QString& siteTag,
                                   Compose compose) {
    if (rect.width() <= 0 || rect.height() <= 0) return;
    const QString key = QStringLiteral("graydr-ornate-%1-%2x%3")
        .arg(siteTag).arg(rect.width()).arg(rect.height());
    QPixmap composed;
    if (!QPixmapCache::find(key, &composed)) {
        composed = QPixmap(rect.size());
        composed.fill(Qt::transparent);
        QPainter composer(&composed);
        compose(&composer, QRect(0, 0, rect.width(), rect.height()));
        composer.end();
        QPixmapCache::insert(key, composed);
    }
    painter->drawPixmap(rect.topLeft(), composed);
}

#endif // ORNATEFRAMECACHE_H
