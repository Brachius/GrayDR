#ifndef HIGHLIGHTALIGN_H
#define HIGHLIGHTALIGN_H

#include <QString>
#include <QVector>

// Keeps a highlight span from cutting an HTML element in half.
//
// A rule that colors to the end of the row ("starting with") matched
// inside the room window's bold "(At feet:)": the span opened inside
// <b> and closed after </b>. Qt closes such a span where the bold ends
// and lets the stray </span> close the window's own wrapper, so every
// later line lost its line break and ran into that one (user 2026-09-08).
//
// [start, end) is widened outward: an element open at start that closes
// before end pulls start back to its opening tag; an element opened
// after start that is still open at end pulls end back to that opening
// tag. Elements enclosing the whole range are untouched.
namespace HighlightAlign {

inline void alignToElements(const QString& text, int& start, int& end) {
    QVector<int> open;
    QVector<int> openAtStart;
    bool startSeen = false;
    int i = 0;
    const int limit = qMin(end, text.size());
    while(i < limit) {
        if(!startSeen && i >= start) {
            openAtStart = open;
            startSeen = true;
        }
        if(text.at(i) != QLatin1Char('<')) { ++i; continue; }
        const int close = text.indexOf(QLatin1Char('>'), i);
        if(close < 0) break;
        const bool closing = i + 1 < text.size()
                && text.at(i + 1) == QLatin1Char('/');
        const bool selfClosing = close > 0
                && text.at(close - 1) == QLatin1Char('/');
        if(closing) {
            if(!open.isEmpty()) open.removeLast();
        } else if(!selfClosing) {
            open.append(i);
        }
        i = close + 1;
    }
    if(!startSeen) openAtStart = open;

    int newStart = start;
    for(int position : openAtStart) {
        if(!open.contains(position) && position < newStart) newStart = position;
    }
    int newEnd = end;
    for(int position : open) {
        if(!openAtStart.contains(position) && position < newEnd) newEnd = position;
    }
    start = newStart;
    end = newEnd;
}

} // namespace HighlightAlign

#endif // HIGHLIGHTALIGN_H
