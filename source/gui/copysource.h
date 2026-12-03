#pragma once

#include <QWidget>
#include <functional>

// Ctrl-C copies from the window that most recently gained a highlight —
// the same window right-click Copy would use. Before (user 2026-09-13)
// the command line guessed in a fixed order (itself, story, side
// windows), so a stale highlight in an earlier window stole every copy
// from Room/Spells, and the scripts tree and Experience were never
// reachable by keyboard at all.
class CopySource {
public:
    // The widget now holds a highlight; copier performs its copy.
    static void note(QWidget* widget, std::function<void()> copier);
    // The widget lost its highlight.
    static void forget(QWidget* widget);
    // Copies from the most recent highlighted widget. False when none.
    static bool copyCurrent();
};
