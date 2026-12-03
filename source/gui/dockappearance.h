#ifndef DOCKAPPEARANCE_H
#define DOCKAPPEARANCE_H

#include <QColor>
#include <QFont>
#include <QString>

#include <functional>

class QMenu;
class QWidget;
class WindowFacade;

// Per-dock-window appearance (user request 2026-09-08: "each docked
// window independently formatted"). Every dock resolves its font, text
// color and background here: a per-window value saved under
// "<windowId>/font|fontColor|background" wins; otherwise the shared
// dock default the Appearance dialog edits (held live by WindowFacade so
// its preview applies before Apply saves). A dock reapplies whenever
// WindowFacade::dockAppearanceChanged fires, so the shared default only
// moves windows that never chose their own look.
namespace DockAppearance {

QFont font(WindowFacade* facade, const QString& windowId);
QColor textColor(WindowFacade* facade, const QString& windowId);
QColor background(WindowFacade* facade, const QString& windowId);

bool hasOwnTextColor(const QString& windowId);
bool hasOwnBackground(const QString& windowId);

// Appends "Set Text Color", "Set Background" and "Clear Colors" to a dock's
// context menu. Selections persist per window and call reapply().
void addColorActions(QMenu* menu, QWidget* dialogParent,
                     const QString& windowId, WindowFacade* facade,
                     std::function<void()> reapply);

} // namespace DockAppearance

#endif // DOCKAPPEARANCE_H
