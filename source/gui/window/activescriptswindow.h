#ifndef ACTIVESCRIPTSWINDOW_H
#define ACTIVESCRIPTSWINDOW_H

#include <QDockWidget>
#include <QList>
#include <QObject>
#include <QString>
#include <QTreeWidget>

class MainWindow;
class WindowFacade;
class Highlighter;

// One display row of the Active Scripts tree (list_issues.md; window
// name chosen by the user 2026-08-22). Rows are display-only: no kill
// semantics live here, and module rows never pretend to be actors.
struct ActiveScriptRow {
    int depth = 0;          // 0 = top-level Lua actor
    QString label;
    QString state;          // running/active/ready/waiting/cooldown/...
    QString elapsed;        // HH:MM:SS since activation
    QString detail;         // concise phase/reason text, may be empty
};

// Dockable tree of every engine Lua actor for this character and the
// nested module rows its scripts publish. Fed by Session from the
// engine's ModuleStatusRegistry and script supervisor; updates arrive
// as complete snapshots so the view can never disagree with .list.
//
// Rows paint as rich text: each line runs through the same Highlighter
// the text windows use (user request 2026-09-08: "current activity"
// must be able to stand out). Highlighting re-runs only for a row whose
// text changed, so the once-a-second clock refresh stays cheap.
class ActiveScriptsWindow : public QObject {
    Q_OBJECT

public:
    explicit ActiveScriptsWindow(MainWindow* parent);
    QDockWidget* getDockWidget();

public slots:
    void setRows(const QList<ActiveScriptRow>& rows);
    // Font/colors: this window's own when set, else the shared dock default.
    void reloadAppearance();
    // Highlight rules changed: re-render every row.
    void reloadHighlights();

protected:
    // Row-height hints wrap to the dock's width; recompute them when the
    // dock is resized so rows never keep stale tall heights.
    bool eventFilter(QObject* watched, QEvent* event) override;

private slots:
    void selectFont();
    void clearFont();
    void copySelected();

private:
    void buildContextMenu(MainWindow* mainWindow);
    QString rowPlainText(const ActiveScriptRow& row) const;
    QString rowHtml(const QString& plainText) const;

    WindowFacade* facade = nullptr;
    Highlighter* highlighter = nullptr;
    QDockWidget* dock = nullptr;
    QTreeWidget* tree = nullptr;
    class QAction* fontAct = nullptr;
    const QString windowId = QStringLiteral("ActiveScriptsWindow");

    // Profiler finding (2026-08-26): the once-a-second refresh cleared
    // and reallocated the whole tree even when only clock digits moved
    // (~30ms per session per second). When the tree SHAPE (depth+label
    // sequence) is unchanged, update item texts in place instead.
    QStringList lastShape;
    QList<QTreeWidgetItem*> flatItems;
};

#endif // ACTIVESCRIPTSWINDOW_H
