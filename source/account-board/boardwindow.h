#ifndef ACCOUNT_BOARD_BOARDWINDOW_H
#define ACCOUNT_BOARD_BOARDWINDOW_H

#include "boardsettings.h"
#include "logsnapshot.h"

#include <QDateTime>
#include <QHash>
#include <QList>
#include <QMainWindow>
#include <QString>

#include <functional>

class QCheckBox;
class QGridLayout;
class QLabel;
class QSpinBox;
class QTimer;
class QToolButton;
class QWidget;

namespace accountboard {

// One line of a character tile. Add a probe to show one more thing per
// character; the tile renders every probe in order, above the story tail.
// A highlighted probe is painted black on yellow so it stands out, or white
// on red when its `healthy` check says no (null check = always yellow).
// No member defaults: C++11 aggregates cannot carry them.
struct Probe {
    QString title;
    std::function<QString(const SessionSnapshot&, const QDateTime& now)> value;
    bool highlight;
    std::function<bool(const SessionSnapshot&, const QDateTime& now)> healthy;
};

QList<Probe> defaultProbes();

// Quiet rule (user 2026-09-15): a window that has had no game traffic for
// this long is treated as down (a frozen GrayDR keeps its log open but
// writes nothing).
const int kQuietSeconds = 5 * 60;

// Text helpers shared by the tiles (exposed for tests). connectionText is
// plain text and starts with "Connected" only when the link is healthy; any
// other first word is painted red by the tile.
QString ageText(const QDateTime& then, const QDateTime& now);
bool linkHealthy(const SessionSnapshot& snapshot, const QDateTime& now);
QString connectionText(const SessionSnapshot& snapshot, const QDateTime& now);

// The one fixed look: dark, high contrast (user 2026-09-15, not configurable).
QString boardStyleSheet();

class CharacterTile;
class NotificationsWindow;

// One notice as a line of text: "HH:mm:ss  [activity]  text" (exposed for
// tests and for the copy buttons).
QString noticeLine(const NoticeEntry& entry);

class BoardWindow : public QMainWindow {
    Q_OBJECT
public:
    BoardWindow(const QString& logRoot, const QString& settingsPath,
                QList<Probe> probes = defaultProbes(), QWidget* parent = nullptr);

    // The kept notices (exposed for tests).
    const BoardSettings& settings() const { return settings_; }

public slots:
    // The only work this window ever does: one pass over the log files.
    void refresh();
    void hideCharacter(const QString& character);
    void showCharacter(const QString& character);
    // Auto-update: a timer that clicks Update every N seconds while checked.
    void applyAutoUpdate();
    // The notifications window for one character (marks its notices read).
    void openNotifications(const QString& character);
    void clearAllNotifications();

private:
    void rebuildTiles(const QStringList& characters);
    void rebuildHiddenMenu();
    void refreshNotificationCounts();

    QString logRoot_;
    BoardSettings settings_;
    QList<Probe> probes_;
    QLabel* summary_ = nullptr;
    QToolButton* hiddenButton_ = nullptr;
    NotificationsWindow* notifications_ = nullptr;
    QCheckBox* autoUpdate_ = nullptr;
    QSpinBox* autoSeconds_ = nullptr;
    QTimer* autoTimer_ = nullptr;
    QWidget* board_ = nullptr;
    QGridLayout* grid_ = nullptr;
    QList<CharacterTile*> tiles_;
    QStringList tileCharacters_;
    QHash<QString, CharacterTracker> trackers_;  // one memory per character
};

}  // namespace accountboard

#endif
