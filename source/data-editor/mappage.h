// The Map tab: the links that failed in play (Problems), the links a room
// has and the way to change them (Links), and the button that rebuilds
// the travel map (Apply). All file knowledge lives in mapdata.*.
#ifndef DATAEDITOR_MAPPAGE_H
#define DATAEDITOR_MAPPAGE_H

#include "mapdata.h"

#include <QWidget>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QPlainTextEdit;
class QProcess;
class QPushButton;
class QStackedWidget;

namespace DataEditor {

class MapPage : public QWidget {
    Q_OBJECT
public:
    MapPage(const MapPaths& paths, const QString& backupDirectory,
            QWidget* parent = nullptr);
    ~MapPage() override;

    void reload();                         // files and the pack, from disk
    bool modified() const { return edits_.modified(); }
    SaveOutcome save(const SaveOptions& options);
    MapEdits* edits() { return &edits_; }
    const MapPaths& paths() const { return paths_; }
    bool selectSection(const QString& name);   // "Problems", "Links", "Apply"
    QStringList listedProblems() const;
    void setRoomSearch(const QString& text);   // the Links search box
    void selectRoom(qint64 key);
    QStringList listedExits() const;
    QStringList listedWalks() const;

signals:
    void changed();
    void saveRequested();                  // Apply wants the files on disk

private:
    QWidget* buildProblems();
    QWidget* buildLinks();
    QWidget* buildApply();
    QWidget* buildWalks();
    QWidget* buildCrossings();
    void showCrossingTemplate();
    void previewCrossing();
    void addCrossing();
    CrossingDraft crossingDraft() const;
    void fillWalks();
    void showWalk();
    void applyWalk();
    void dropWalk();
    void addAllWalks();
    void placeWalk(const WalkRow& walk, const QString& command, bool dark);
    void fillProblems();
    void showProblem();
    void applyProblemFix();
    void benchProblem();
    void ignoreProblem();
    void retryProblem();
    void searchRooms();
    void showRoom();
    void showExit();
    void changeExit();
    void benchExit();
    void addExit();
    void toggleDark();
    void runApply();
    QList<LinkRequirement> requirementsFrom(QPlainTextEdit* box, QString* bad) const;
    QString roomWords(qint64 key) const;

    MapPaths paths_;
    QString backupDirectory_;
    RoomBook book_;
    MapEdits edits_;
    QList<MapProblem> problems_;
    QList<WalkRow> walks_;
    RoomInfo room_;
    // Walks
    QListWidget* walkList_;
    QLabel* walkDetail_;
    QLineEdit* walkCommand_;
    QCheckBox* walkDarkBox_;
    QPushButton* applyWalkButton_;
    QPushButton* dropWalkButton_;
    QPushButton* addAllWalksButton_;
    // Crossings
    QComboBox* crossingKind_;
    QLineEdit* crossingName_;
    QLineEdit* crossingFrom_;
    QLineEdit* crossingTo_;
    QWidget* crossingFieldsBox_;
    QHash<QString, QLineEdit*> crossingInputs_;
    QPlainTextEdit* crossingPreview_;
    QLabel* crossingProblem_;
    QPushButton* addCrossingButton_;

    QLabel* notice_;
    QComboBox* sectionBox_;
    QStackedWidget* stack_;
    // Problems
    QListWidget* problemList_;
    QLabel* problemDetail_;
    QLineEdit* fixCommand_;
    QPlainTextEdit* fixRequires_;
    QPushButton* fixButton_;
    QPushButton* benchButton_;
    QPushButton* ignoreButton_;
    QPushButton* retryButton_;
    // Links
    QLineEdit* roomSearch_;
    QListWidget* roomResults_;
    QLabel* roomHeading_;
    QCheckBox* darkBox_;
    QListWidget* exitList_;
    QLabel* exitDetail_;
    QLineEdit* exitCommand_;
    QPlainTextEdit* exitRequires_;
    QPushButton* changeExitButton_;
    QPushButton* benchExitButton_;
    QLineEdit* newTo_;
    QLineEdit* newCommand_;
    QPlainTextEdit* newRequires_;
    QPushButton* addExitButton_;
    // Apply
    QPushButton* applyButton_;
    QPlainTextEdit* applyOutput_;
    QProcess* applyProcess_ = nullptr;
};

} // namespace DataEditor

#endif // DATAEDITOR_MAPPAGE_H
