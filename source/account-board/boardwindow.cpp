#include "boardwindow.h"

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QDialog>
#include <QDir>
#include <QListWidget>
#include <QListWidgetItem>
#include <QPair>
#include <QSpinBox>
#include <QStyle>
#include <QTimer>
#include <QFont>
#include <QFontDatabase>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QKeySequence>
#include <QLabel>
#include <QMenu>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QToolBar>
#include <QToolButton>
#include <QVBoxLayout>

#include <cmath>
#include <utility>

namespace accountboard {

QString ageText(const QDateTime& then, const QDateTime& now) {
    if (!then.isValid())
        return QStringLiteral("never");
    const qint64 seconds = then.secsTo(now);
    if (seconds < 0)
        return QStringLiteral("just now");
    if (seconds < 60)
        return QStringLiteral("%1 s ago").arg(seconds);
    if (seconds < 3600)
        return QStringLiteral("%1 min ago").arg(seconds / 60);
    return QStringLiteral("%1 h %2 min ago").arg(seconds / 3600).arg((seconds % 3600) / 60);
}

namespace {

bool quiet(const SessionSnapshot& snapshot, const QDateTime& now) {
    return snapshot.lastInboundAt.isValid() && snapshot.lastInboundAt.secsTo(now) > kQuietSeconds;
}

}  // namespace

bool linkHealthy(const SessionSnapshot& snapshot, const QDateTime& now) {
    return snapshot.windowOpen && snapshot.link == LinkState::Connected && !quiet(snapshot, now);
}

QString connectionText(const SessionSnapshot& snapshot, const QDateTime& now) {
    const QString clock = QStringLiteral("HH:mm:ss");
    if (!snapshot.files.found())
        return QStringLiteral("DISCONNECTED - no session logs");
    if (snapshot.windowOpen && snapshot.link == LinkState::Connected && quiet(snapshot, now)) {
        return QStringLiteral("NO TRAFFIC for %1 - window open - last game traffic %2 (frozen or dropped?)")
            .arg(ageText(snapshot.lastInboundAt, now).replace(QStringLiteral(" ago"), QString()),
                 snapshot.lastInboundAt.toString(clock));
    }
    if (!snapshot.windowOpen) {
        // stamp: yyyy-MM-dd_HH-mm-ss-zzz -> "yyyy-MM-dd HH:mm"
        const QString session = snapshot.files.stamp.left(10) + QLatin1Char(' ')
            + snapshot.files.stamp.mid(11, 5).replace(QLatin1Char('-'), QLatin1Char(':'));
        return QStringLiteral("DISCONNECTED - window closed - last session %1, last activity %2")
            .arg(session, ageText(snapshot.lastActivity, now));
    }
    switch (snapshot.link) {
    case LinkState::Connected:
        if (snapshot.linkChangedAt.isValid()) {
            return QStringLiteral("Connected since %1 - game traffic %2")
                .arg(snapshot.linkChangedAt.toString(clock), ageText(snapshot.lastInboundAt, now));
        }
        return QStringLiteral("Connected - game traffic %1").arg(ageText(snapshot.lastInboundAt, now));
    case LinkState::Disconnected:
        return QStringLiteral("DISCONNECTED - window open - dropped at %1")
            .arg(snapshot.linkChangedAt.toString(clock));
    case LinkState::Unknown:
        return QStringLiteral("DISCONNECTED - window open - no game traffic in the recent log (last record %1)")
            .arg(ageText(snapshot.lastActivity, now));
    case LinkState::NoSession:
        break;
    }
    return QStringLiteral("DISCONNECTED - window open");
}

QList<Probe> defaultProbes() {
    QList<Probe> probes;
    probes << Probe{QStringLiteral("Doing"), [](const SessionSnapshot& s, const QDateTime& now) {
        if (s.activity.isEmpty())
            return QStringLiteral("no master-train activity in the recent log");
        return QStringLiteral("%1 - since %2 (%3)")
            .arg(s.activity, s.activityAt.toString(QStringLiteral("HH:mm:ss")), ageText(s.activityAt, now));
    }, true, [](const SessionSnapshot& s, const QDateTime& now) {
        // Yellow only while master-train is running on a live link.
        return s.activityRunning && linkHealthy(s, now);
    }};
    probes << Probe{QStringLiteral("Last command"), [](const SessionSnapshot& s, const QDateTime& now) {
        if (s.lastScript.isEmpty())
            return QStringLiteral("none in the recent log");
        return QStringLiteral("[%1] %2 - %3").arg(s.lastScript, s.lastCommand, ageText(s.lastCommandAt, now));
    }, false, nullptr};
    return probes;
}

QString boardStyleSheet() {
    return QStringLiteral(
        "QMainWindow, QWidget { background: #000000; color: #f2f2f2; }"
        "QToolBar { background: #000000; border-bottom: 1px solid #555555; spacing: 8px; padding: 4px; }"
        "QPushButton, QToolButton { background: #1c1c1c; color: #ffffff; border: 1px solid #8a8a8a;"
        "  padding: 5px 16px; font-weight: bold; }"
        "QPushButton:hover, QToolButton:hover { background: #333333; }"
        "QPushButton:pressed, QToolButton:pressed { background: #555555; }"
        "QToolButton::menu-indicator { image: none; }"
        "QMenu { background: #1c1c1c; color: #ffffff; border: 1px solid #8a8a8a; }"
        "QMenu::item:selected { background: #444444; }"
        "QFrame#tile { background: #0a0a0a; border: 1px solid #6a6a6a; }"
        "QLabel { color: #f2f2f2; background: transparent; }"
        "QLabel#doing { background: #ffe600; color: #000000; font-weight: bold; padding: 3px 4px; }"
        "QLabel#doingStopped { background: #d40000; color: #ffffff; font-weight: bold; padding: 3px 4px; }"
        "QCheckBox { color: #ffffff; font-weight: bold; spacing: 6px; }"
        "QCheckBox::indicator { width: 16px; height: 16px; border: 1px solid #8a8a8a; background: #1c1c1c; }"
        "QCheckBox::indicator:checked { background: #39ff5c; }"
        "QSpinBox { background: #1c1c1c; color: #ffffff; border: 1px solid #8a8a8a; padding: 3px 4px;"
        "  font-weight: bold; min-width: 70px; }"
        "QPlainTextEdit { background: #000000; color: #f2f2f2; border: 1px solid #555555;"
        "  selection-background-color: #ffe600; selection-color: #000000; }"
        "QPushButton#hide { padding: 1px 8px; font-weight: normal; color: #cccccc; }"
        "QPushButton#notifications { padding: 1px 8px; }"
        "QListWidget { background: #000000; color: #f2f2f2; border: 1px solid #555555; }"
        "QListWidget::item:selected { background: #ffe600; color: #000000; }"
        "QDialog { background: #000000; color: #f2f2f2; }");
}

namespace {

const QString kGreen = QStringLiteral("#39ff5c");
const QString kRed = QStringLiteral("#ff3b3b");

// "Connected ..." / "DISCONNECTED ..." -> first word coloured, rest plain.
QString colourConnection(const QString& text) {
    const int space = text.indexOf(QLatin1Char(' '));
    const QString head = space < 0 ? text : text.left(space);
    const QString rest = space < 0 ? QString() : text.mid(space);
    const QString colour = head == QLatin1String("Connected") ? kGreen : kRed;
    return QStringLiteral("<span style=\"color:%1;font-weight:bold\">%2</span>%3")
        .arg(colour, head.toHtmlEscaped(), rest.toHtmlEscaped());
}

}  // namespace

QString noticeLine(const NoticeEntry& entry) {
    QString line = entry.notice.at.toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"));
    if (!entry.notice.activity.isEmpty())
        line += QStringLiteral("  [") + entry.notice.activity + QLatin1Char(']');
    return line + QStringLiteral("  ") + entry.notice.text;
}

// One character's kept notices: three groups, each entry selectable so it
// can be copied or deleted on its own; Clear empties the character's list.
class NotificationsWindow : public QDialog {
public:
    NotificationsWindow(BoardSettings* settings, const std::function<void()>& onChanged, QWidget* parent)
        : QDialog(parent), settings_(settings), onChanged_(onChanged) {
        setModal(false);
        resize(1100, 600);
        auto* layout = new QVBoxLayout(this);
        list_ = new QListWidget(this);
        list_->setSelectionMode(QAbstractItemView::ExtendedSelection);
        list_->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
        list_->setWordWrap(true);
        layout->addWidget(list_, 1);
        note_ = new QLabel(this);
        note_->setWordWrap(true);
        layout->addWidget(note_);

        auto* buttons = new QHBoxLayout();
        auto* deleteSelected = new QPushButton(QStringLiteral("Delete selected"), this);
        deleteSelected->setToolTip(QStringLiteral("Remove the highlighted entries (Delete key)"));
        connect(deleteSelected, &QPushButton::clicked, this, [this]() { deleteSelectedEntries(); });
        buttons->addWidget(deleteSelected);
        auto* copySelected = new QPushButton(QStringLiteral("Copy selected"), this);
        copySelected->setToolTip(QStringLiteral("Copy the highlighted entries as text (Ctrl+C)"));
        connect(copySelected, &QPushButton::clicked, this, [this]() { copyEntries(true); });
        buttons->addWidget(copySelected);
        auto* copyAll = new QPushButton(QStringLiteral("Copy all"), this);
        connect(copyAll, &QPushButton::clicked, this, [this]() { copyEntries(false); });
        buttons->addWidget(copyAll);
        buttons->addStretch(1);
        auto* clear = new QPushButton(QStringLiteral("Clear"), this);
        clear->setToolTip(QStringLiteral("Remove every entry for this character"));
        connect(clear, &QPushButton::clicked, this, [this]() {
            settings_->clearNotices(character_);
            rebuild();
            onChanged_();
        });
        buttons->addWidget(clear);
        auto* close = new QPushButton(QStringLiteral("Close"), this);
        connect(close, &QPushButton::clicked, this, &QDialog::close);
        buttons->addWidget(close);
        layout->addLayout(buttons);

        auto* deleteKey = new QAction(this);
        deleteKey->setShortcut(QKeySequence::Delete);
        deleteKey->setShortcutContext(Qt::WindowShortcut);
        connect(deleteKey, &QAction::triggered, this, [this]() { deleteSelectedEntries(); });
        addAction(deleteKey);
        auto* copyKey = new QAction(this);
        copyKey->setShortcut(QKeySequence::Copy);
        copyKey->setShortcutContext(Qt::WindowShortcut);
        connect(copyKey, &QAction::triggered, this, [this]() { copyEntries(true); });
        addAction(copyKey);
    }

    void openFor(const QString& character) {
        character_ = character;
        setWindowTitle(QStringLiteral("%1 - notifications").arg(character));
        settings_->markRead(character_);
        rebuild();
        show();
        raise();
        activateWindow();
    }

    QString character() const { return character_; }

    void rebuild() {
        list_->clear();
        const QList<NoticeEntry> entries = settings_->notices(character_);
        const QList<QPair<QString, QString>> groups{
            {QStringLiteral("warning"), QStringLiteral("Warnings")},
            {QStringLiteral("error"), QStringLiteral("Errors")},
            {QStringLiteral("fatal"), QStringLiteral("Fatal (a script died)")},
            {QStringLiteral("reconnect"), QStringLiteral("Disconnects and reconnects")}};
        for (const auto& group : groups) {
            QList<const NoticeEntry*> members;
            for (const NoticeEntry& entry : entries) {
                if (entry.notice.level == group.first)
                    members << &entry;
            }
            auto* header = new QListWidgetItem(QStringLiteral("%1 (%2)").arg(group.second).arg(members.size()));
            header->setFlags(Qt::NoItemFlags);
            QFont font = header->font();
            font.setBold(true);
            header->setFont(font);
            list_->addItem(header);
            for (const NoticeEntry* entry : members) {
                auto* item = new QListWidgetItem(QStringLiteral("    ") + noticeLine(*entry));
                item->setData(Qt::UserRole, static_cast<qlonglong>(entry->id));
                list_->addItem(item);
            }
        }
        const int dropped = settings_->droppedCount(character_);
        note_->setText(dropped > 0
            ? QStringLiteral("%1 entries, newest %2 kept; %3 older ones were dropped.")
                  .arg(entries.size()).arg(kMaxNoticesPerCharacter).arg(dropped)
            : QStringLiteral("%1 entries.").arg(entries.size()));
    }

private:
    void deleteSelectedEntries() {
        const QList<QListWidgetItem*> selected = list_->selectedItems();
        if (selected.isEmpty())
            return;
        for (QListWidgetItem* item : selected)
            settings_->removeNotice(character_, item->data(Qt::UserRole).toLongLong());
        rebuild();
        onChanged_();
    }

    void copyEntries(bool selectedOnly) {
        QStringList lines;
        for (int index = 0; index < list_->count(); ++index) {
            QListWidgetItem* item = list_->item(index);
            if (!item->data(Qt::UserRole).isValid())
                continue;
            if (selectedOnly && !item->isSelected())
                continue;
            lines << item->text().trimmed();
        }
        if (!lines.isEmpty())
            QApplication::clipboard()->setText(lines.join(QLatin1Char('\n')));
    }

    BoardSettings* settings_;
    std::function<void()> onChanged_;
    QString character_;
    QListWidget* list_ = nullptr;
    QLabel* note_ = nullptr;
};

class CharacterTile : public QFrame {
public:
    CharacterTile(const QList<Probe>& probes, const std::function<void()>& onHide,
                  const std::function<void()>& onNotifications, QWidget* parent)
        : QFrame(parent), probes_(probes) {
        setObjectName(QStringLiteral("tile"));
        setFrameShape(QFrame::StyledPanel);
        auto* layout = new QVBoxLayout(this);
        layout->setContentsMargins(8, 6, 8, 6);
        layout->setSpacing(4);

        auto* header = new QHBoxLayout();
        name_ = new QLabel(this);
        QFont nameFont = name_->font();
        nameFont.setPointSize(nameFont.pointSize() + 4);
        nameFont.setBold(true);
        name_->setFont(nameFont);
        name_->setTextFormat(Qt::RichText);
        header->addWidget(name_, 1);
        notifications_ = new QPushButton(QStringLiteral("Notifications"), this);
        notifications_->setObjectName(QStringLiteral("notifications"));
        notifications_->setToolTip(QStringLiteral("Warnings, errors, script deaths and disconnects kept from this character's log"));
        notifications_->setFocusPolicy(Qt::NoFocus);
        QObject::connect(notifications_, &QPushButton::clicked, notifications_,
                         [onNotifications]() { onNotifications(); });
        header->addWidget(notifications_, 0);
        auto* hide = new QPushButton(QStringLiteral("Hide"), this);
        hide->setObjectName(QStringLiteral("hide"));
        hide->setToolTip(QStringLiteral("Take this character off the board (undo from the Hidden menu)"));
        hide->setFocusPolicy(Qt::NoFocus);
        QObject::connect(hide, &QPushButton::clicked, hide, [onHide]() { onHide(); });
        header->addWidget(hide, 0);
        layout->addLayout(header);

        connection_ = new QLabel(this);
        connection_->setWordWrap(true);
        connection_->setTextFormat(Qt::RichText);
        layout->addWidget(connection_);

        for (const Probe& probe : probes_) {
            auto* label = new QLabel(this);
            label->setWordWrap(true);
            label->setTextFormat(Qt::RichText);
            label->setTextInteractionFlags(Qt::TextSelectableByMouse);
            if (probe.highlight)
                label->setObjectName(QStringLiteral("doing"));
            probeLabels_ << label;
            layout->addWidget(label);
        }

        story_ = new QPlainTextEdit(this);
        story_->setReadOnly(true);
        story_->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
        story_->setLineWrapMode(QPlainTextEdit::WidgetWidth);
        story_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
        // Ten story lines must stay readable whatever the labels above need.
        story_->setMinimumHeight(story_->fontMetrics().lineSpacing() * 11 + 8);
        layout->addWidget(story_, 1);
    }

    void show(const SessionSnapshot& snapshot, const QDateTime& now) {
        const bool up = linkHealthy(snapshot, now);
        name_->setText(QStringLiteral("<span style=\"color:%1\">&#9679;</span> %2")
                           .arg(up ? kGreen : kRed, snapshot.character.toHtmlEscaped()));
        QString connection = colourConnection(connectionText(snapshot, now));
        if (!snapshot.problem.isEmpty())
            connection += QStringLiteral(" [") + snapshot.problem.toHtmlEscaped() + QLatin1Char(']');
        connection_->setText(connection);
        for (int index = 0; index < probes_.size(); ++index) {
            const Probe& probe = probes_.at(index);
            const QString value = snapshot.files.found() ? probe.value(snapshot, now) : QStringLiteral("-");
            QLabel* label = probeLabels_.at(index);
            label->setText(QStringLiteral("<b>%1:</b> %2")
                               .arg(probe.title.toHtmlEscaped(), value.toHtmlEscaped()));
            if (probe.highlight) {
                const bool healthy = !probe.healthy || probe.healthy(snapshot, now);
                const QString wanted = healthy ? QStringLiteral("doing") : QStringLiteral("doingStopped");
                if (label->objectName() != wanted) {
                    label->setObjectName(wanted);
                    // Object-name based styles only re-apply after a repolish.
                    label->style()->unpolish(label);
                    label->style()->polish(label);
                }
            }
        }
        story_->setPlainText(snapshot.lastLines.join(QLatin1Char('\n')));
        story_->moveCursor(QTextCursor::End);
    }

    void showNotificationCount(int unread) {
        notifications_->setText(unread > 0 ? QStringLiteral("Notifications (%1 new)").arg(unread)
                                           : QStringLiteral("Notifications"));
    }

private:
    QList<Probe> probes_;
    QLabel* name_ = nullptr;
    QPushButton* notifications_ = nullptr;
    QLabel* connection_ = nullptr;
    QList<QLabel*> probeLabels_;
    QPlainTextEdit* story_ = nullptr;
};

BoardWindow::BoardWindow(const QString& logRoot, const QString& settingsPath, QList<Probe> probes,
                         QWidget* parent)
    : QMainWindow(parent), logRoot_(logRoot), settings_(settingsPath), probes_(std::move(probes)) {
    setWindowTitle(QStringLiteral("GrayDR Account Board"));
    setStyleSheet(boardStyleSheet());
    // A real normal size first; showMaximized() on a never-sized window
    // leaves it tiny on Qt 5.12 / Windows.
    resize(1600, 900);

    auto* toolbar = addToolBar(QStringLiteral("Board"));
    toolbar->setMovable(false);
    auto* update = new QPushButton(QStringLiteral("Update"), toolbar);
    update->setDefault(true);
    toolbar->addWidget(update);
    connect(update, &QPushButton::clicked, this, &BoardWindow::refresh);
    auto* refreshAction = new QAction(this);
    refreshAction->setShortcut(QKeySequence::Refresh);
    connect(refreshAction, &QAction::triggered, this, &BoardWindow::refresh);
    addAction(refreshAction);

    hiddenButton_ = new QToolButton(toolbar);
    hiddenButton_->setPopupMode(QToolButton::InstantPopup);
    hiddenButton_->setMenu(new QMenu(hiddenButton_));
    toolbar->addWidget(hiddenButton_);
    rebuildHiddenMenu();

    // Auto-update: checkbox + seconds. Off by default; remembered in the ini.
    autoUpdate_ = new QCheckBox(QStringLiteral("Auto-update every"), toolbar);
    autoUpdate_->setChecked(settings_.autoUpdate());
    toolbar->addWidget(autoUpdate_);
    autoSeconds_ = new QSpinBox(toolbar);
    autoSeconds_->setRange(1, 24 * 3600);
    autoSeconds_->setSuffix(QStringLiteral(" s"));
    autoSeconds_->setValue(settings_.autoUpdateSeconds());
    autoSeconds_->setFocusPolicy(Qt::ClickFocus);
    toolbar->addWidget(autoSeconds_);
    autoTimer_ = new QTimer(this);
    connect(autoTimer_, &QTimer::timeout, this, &BoardWindow::refresh);
    connect(autoUpdate_, &QCheckBox::toggled, this, &BoardWindow::applyAutoUpdate);
    connect(autoSeconds_, QOverload<int>::of(&QSpinBox::valueChanged), this, &BoardWindow::applyAutoUpdate);
    applyAutoUpdate();

    auto* clearAll = new QPushButton(QStringLiteral("Clear all notifications"), toolbar);
    clearAll->setToolTip(QStringLiteral("Remove every kept warning, error and script death for every character"));
    toolbar->addWidget(clearAll);
    connect(clearAll, &QPushButton::clicked, this, &BoardWindow::clearAllNotifications);

    summary_ = new QLabel(toolbar);
    summary_->setContentsMargins(12, 0, 0, 0);
    toolbar->addWidget(summary_);

    notifications_ = new NotificationsWindow(&settings_, [this]() { refreshNotificationCounts(); }, this);

    board_ = new QWidget(this);
    grid_ = new QGridLayout(board_);
    grid_->setContentsMargins(6, 6, 6, 6);
    grid_->setSpacing(6);
    setCentralWidget(board_);
}

void BoardWindow::rebuildHiddenMenu() {
    QMenu* menu = hiddenButton_->menu();
    menu->clear();
    const QStringList hidden = settings_.hiddenCharacters();
    hiddenButton_->setText(hidden.isEmpty() ? QStringLiteral("Hidden: none")
                                            : QStringLiteral("Hidden: %1").arg(hidden.join(QStringLiteral(", "))));
    hiddenButton_->setEnabled(!hidden.isEmpty());
    for (const QString& character : hidden) {
        QAction* action = menu->addAction(QStringLiteral("Show %1 again").arg(character));
        connect(action, &QAction::triggered, this, [this, character]() { showCharacter(character); });
    }
}

void BoardWindow::applyAutoUpdate() {
    const bool enabled = autoUpdate_->isChecked();
    const int seconds = autoSeconds_->value();
    settings_.setAutoUpdate(enabled, seconds);
    autoTimer_->stop();
    if (enabled)
        autoTimer_->start(seconds * 1000);
}

void BoardWindow::openNotifications(const QString& character) {
    notifications_->openFor(character);
    refreshNotificationCounts();
}

void BoardWindow::clearAllNotifications() {
    settings_.clearAllNotices();
    if (notifications_->isVisible())
        notifications_->rebuild();
    refreshNotificationCounts();
}

void BoardWindow::refreshNotificationCounts() {
    for (int index = 0; index < tiles_.size() && index < tileCharacters_.size(); ++index)
        tiles_.at(index)->showNotificationCount(settings_.unreadCount(tileCharacters_.at(index)));
}

void BoardWindow::hideCharacter(const QString& character) {
    settings_.setHidden(character, true);
    rebuildHiddenMenu();
    refresh();
}

void BoardWindow::showCharacter(const QString& character) {
    settings_.setHidden(character, false);
    rebuildHiddenMenu();
    refresh();
}

void BoardWindow::rebuildTiles(const QStringList& characters) {
    for (CharacterTile* tile : tiles_) {
        grid_->removeWidget(tile);
        tile->deleteLater();
    }
    tiles_.clear();
    tileCharacters_ = characters;
    const int count = characters.size();
    const int columns = count <= 5 ? qMax(1, count) : static_cast<int>(std::ceil(count / 2.0));
    for (int index = 0; index < count; ++index) {
        const QString character = characters.at(index);
        auto* tile = new CharacterTile(probes_, [this, character]() { hideCharacter(character); },
                                       [this, character]() { openNotifications(character); }, board_);
        grid_->addWidget(tile, index / columns, index % columns);
        tiles_ << tile;
    }
    for (int column = 0; column < columns; ++column)
        grid_->setColumnStretch(column, 1);
    const int rows = columns == 0 ? 0 : (count + columns - 1) / columns;
    for (int row = 0; row < rows; ++row)
        grid_->setRowStretch(row, 1);
}

void BoardWindow::refresh() {
    const QDateTime now = QDateTime::currentDateTime();
    QStringList characters;
    for (const QString& character : discoverCharacters(logRoot_)) {
        if (!settings_.isHidden(character))
            characters << character;
    }
    if (characters != tileCharacters_)
        rebuildTiles(characters);
    int connected = 0;
    for (int index = 0; index < characters.size(); ++index) {
        const QString& character = characters.at(index);
        if (!trackers_.contains(character))
            trackers_.insert(character, CharacterTracker(character));
        const SessionSnapshot snapshot = trackers_[character].update(logRoot_);
        if (linkHealthy(snapshot, now))
            ++connected;
        tiles_.at(index)->show(snapshot, now);
        if (settings_.addNotices(character, snapshot.newNotices) > 0
                && notifications_->isVisible() && notifications_->character() == character) {
            notifications_->rebuild();
        }
        tiles_.at(index)->showNotificationCount(settings_.unreadCount(character));
    }
    summary_->setText(QStringLiteral("Updated %1 - %2 of %3 connected - reading %4")
                          .arg(now.toString(QStringLiteral("HH:mm:ss")))
                          .arg(connected).arg(characters.size())
                          .arg(QDir::toNativeSeparators(logRoot_)));
}

}  // namespace accountboard
