// The Data Editor's window: one tab per data file, a list of entries on
// the left and that entry's fields on the right. All file knowledge lives
// in datafiles.*; this only shows it and writes edits into the model.
#ifndef DATAEDITOR_EDITORWINDOW_H
#define DATAEDITOR_EDITORWINDOW_H

#include "datafiles.h"
#include "mappage.h"

#include <QMainWindow>
#include <QWidget>

class QAction;
class QComboBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;
class QScrollArea;
class QTabWidget;

namespace DataEditor {

// A list of rows with Add / Remove / Up / Down. Rows are edited in place;
// Add takes one or many pasted lines.
class LinesEditor : public QWidget {
    Q_OBJECT
public:
    enum Mode { GameLines, ShortNames, RoomNumbers };
    explicit LinesEditor(Mode mode, QWidget* parent = nullptr);

    void setValues(const QStringList& values);
    QStringList values() const;
    // What Add does with pasted text (also the tests' way in).
    void addText(const QString& pasted);

signals:
    void edited();

private:
    void fitHeight();
    void moveRow(int delta);

    Mode mode_;
    QListWidget* list_;
    bool loading_ = false;
};

class EntryPage : public QWidget {
    Q_OBJECT
public:
    EntryPage(const FileSpec& spec, EditorDocument* document,
              QWidget* parent = nullptr);

    // Rebuilds everything from the document (after a load or a save).
    void reload();
    bool selectSection(const QString& topKeyOrLabel);
    bool selectEntry(const QString& name);
    QString currentEntry() const;
    QStringList listedEntries() const;
    void setFilter(const QString& text);
    const FileSpec& spec() const { return spec_; }

signals:
    void changed();

private:
    const SectionSpec* currentSection() const;
    void fillList();
    void showCurrent();
    QWidget* buildForm(const SectionSpec& section, const YamlNodePtr& entry);
    void addFieldRows(QWidget* form, const SectionSpec& section,
                      const YamlNodePtr& entry);
    QStringList suggestions(const SectionSpec& section, const FieldSpec& field) const;
    void newEntry();
    void renameEntry();
    void deleteEntry();

    FileSpec spec_;
    EditorDocument* document_;
    QList<SectionSpec> sections_;
    QLabel* problem_;
    QWidget* body_;
    QComboBox* sectionBox_;
    QLineEdit* filter_;
    QListWidget* list_;
    QWidget* listPanel_;
    QPushButton* newButton_;
    QPushButton* renameButton_;
    QPushButton* deleteButton_;
    QScrollArea* scroll_;
    bool filling_ = false;
};

class EditorWindow : public QMainWindow {
    Q_OBJECT
public:
    // applicationDirectory: where the editor runs from (a package folder);
    // the Map tab finds the travel map and the failure capture from it.
    EditorWindow(const QString& dataDirectory, const QString& backupDirectory,
                 QWidget* parent = nullptr,
                 const QString& applicationDirectory = QString());
    ~EditorWindow() override;

    // The file tabs; the Map tab comes after them.
    int pageCount() const { return pages_.size(); }
    EntryPage* page(int index) const { return pages_.at(index); }
    EditorDocument* document(int index) const { return documents_.at(index); }
    MapPage* mapPage() const { return mapPage_; }
    void showPage(int index);
    bool anyModified() const;
    // With quiet on, no dialogs: problems land in lastMessages() and
    // warnings are accepted (tests, and the --screenshot run).
    void setQuiet(bool quiet) { quiet_ = quiet; }
    QStringList lastMessages() const { return lastMessages_; }
    bool saveAll();
    void reloadAll();

    // The wheel scrolls the page and nothing else (Brachius 2026-10-05: "the
    // scroll wheel can inadvertently change settings"). No dropdown, text
    // box, row list or tab reacts to it; the list of names on the left
    // still scrolls itself.
    bool eventFilter(QObject* watched, QEvent* event) override;

protected:
    void closeEvent(QCloseEvent* event) override;

private:
    void updateState();

    QString dataDirectory_;
    QString backupDirectory_;
    QList<FileSpec> specs_;
    QList<EditorDocument*> documents_;
    QList<EntryPage*> pages_;
    MapPage* mapPage_ = nullptr;
    QTabWidget* tabs_;
    QAction* saveAction_;
    QPushButton* saveButton_;
    QLabel* unsaved_;
    QLabel* status_;
    bool quiet_ = false;
    QStringList lastMessages_;
};

} // namespace DataEditor

#endif // DATAEDITOR_EDITORWINDOW_H
