#include "mappage.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QProcess>
#include <QDate>
#include <QPushButton>
#include <QScrollArea>
#include <QSet>
#include <QSplitter>
#include <QStackedWidget>
#include <QVBoxLayout>

namespace DataEditor {

namespace {

QLabel* hint(const QString& text, QWidget* parent) {
    QLabel* label = new QLabel(text, parent);
    label->setWordWrap(true);
    label->setStyleSheet(QStringLiteral("color: #c8c8c8;"));
    return label;
}

QPlainTextEdit* requirementBox(const QString& name, QWidget* parent) {
    QPlainTextEdit* box = new QPlainTextEdit(parent);
    box->setObjectName(name);
    box->setPlaceholderText(QStringLiteral(
        "One requirement per line, for example:\n"
        "athletics at least 150\nguild is Thief\ncitizenship is Ilithi"));
    box->setFixedHeight(70);
    return box;
}

QString stampWords(const QString& iso) {
    if (iso.size() >= 16) return iso.left(16).replace(QLatin1Char('T'), QLatin1Char(' '));
    return iso;
}

} // namespace

MapPage::MapPage(const MapPaths& paths, const QString& backupDirectory, QWidget* parent)
    : QWidget(parent), paths_(paths), backupDirectory_(backupDirectory) {
    QVBoxLayout* root = new QVBoxLayout(this);
    root->addWidget(hint(QStringLiteral(
        "Fix the travel map without touching GrayDR. Problems are the links that "
        "failed while a script walked; Links is any room's ways out; Apply rebuilds "
        "the map from your changes and puts it in the packages."), this));
    notice_ = new QLabel(this);
    notice_->setObjectName(QStringLiteral("mapNotice"));
    notice_->setWordWrap(true);
    notice_->setStyleSheet(QStringLiteral("color: #ff6a6a; font-weight: bold;"));
    notice_->hide();
    root->addWidget(notice_);

    QHBoxLayout* top = new QHBoxLayout();
    top->addWidget(new QLabel(tr("Show:"), this));
    sectionBox_ = new QComboBox(this);
    sectionBox_->setObjectName(QStringLiteral("mapSection"));
    sectionBox_->addItems(QStringList() << tr("Problems") << tr("Links") << tr("Walks")
                                        << tr("Crossings") << tr("Apply"));
    top->addWidget(sectionBox_);
    top->addStretch(1);
    root->addLayout(top);

    stack_ = new QStackedWidget(this);
    stack_->addWidget(buildProblems());
    stack_->addWidget(buildLinks());
    stack_->addWidget(buildWalks());
    stack_->addWidget(buildCrossings());
    stack_->addWidget(buildApply());
    root->addWidget(stack_, 1);
    connect(sectionBox_, QOverload<int>::of(&QComboBox::currentIndexChanged),
            stack_, &QStackedWidget::setCurrentIndex);
    reload();
}

MapPage::~MapPage() {
    if (applyProcess_) {
        applyProcess_->kill();
        applyProcess_->waitForFinished(1000);
    }
}

// ----------------------------------------------------------------- building

QWidget* MapPage::buildProblems() {
    QWidget* page = new QWidget(this);
    QVBoxLayout* layout = new QVBoxLayout(page);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(hint(QStringLiteral(
        "Each row is one link, with every failure since you last decided about it "
        "added up. Pick a row, then Fix it with the right command, Bench it so the "
        "walker stops trying it, or Ignore it. \"Another chance\" removes every bench "
        "on it."), page));
    QSplitter* splitter = new QSplitter(Qt::Horizontal, page);
    problemList_ = new QListWidget(splitter);
    problemList_->setObjectName(QStringLiteral("problemList"));
    problemList_->setAlternatingRowColors(true);
    connect(problemList_, &QListWidget::currentRowChanged, this, [this](int) { showProblem(); });

    QWidget* right = new QWidget(splitter);
    QVBoxLayout* form = new QVBoxLayout(right);
    form->setContentsMargins(8, 0, 0, 0);
    problemDetail_ = new QLabel(right);
    problemDetail_->setObjectName(QStringLiteral("problemDetail"));
    problemDetail_->setWordWrap(true);
    problemDetail_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    form->addWidget(problemDetail_);
    QFormLayout* fields = new QFormLayout();
    fixCommand_ = new QLineEdit(right);
    fixCommand_->setObjectName(QStringLiteral("fixCommand"));
    fixCommand_->setPlaceholderText(tr("the command that works, in game words"));
    fields->addRow(tr("Right command:"), fixCommand_);
    fixRequires_ = requirementBox(QStringLiteral("fixRequires"), right);
    fields->addRow(tr("Requires:"), fixRequires_);
    form->addLayout(fields);
    QHBoxLayout* buttons = new QHBoxLayout();
    fixButton_ = new QPushButton(tr("Fix with this command"), right);
    fixButton_->setObjectName(QStringLiteral("fixButton"));
    benchButton_ = new QPushButton(tr("Bench"), right);
    benchButton_->setObjectName(QStringLiteral("benchButton"));
    ignoreButton_ = new QPushButton(tr("Ignore"), right);
    ignoreButton_->setObjectName(QStringLiteral("ignoreButton"));
    retryButton_ = new QPushButton(tr("Another chance"), right);
    retryButton_->setObjectName(QStringLiteral("retryButton"));
    buttons->addWidget(fixButton_);
    buttons->addWidget(benchButton_);
    buttons->addWidget(ignoreButton_);
    buttons->addWidget(retryButton_);
    buttons->addStretch(1);
    form->addLayout(buttons);
    form->addStretch(1);
    connect(fixButton_, &QPushButton::clicked, this, &MapPage::applyProblemFix);
    connect(benchButton_, &QPushButton::clicked, this, &MapPage::benchProblem);
    connect(ignoreButton_, &QPushButton::clicked, this, &MapPage::ignoreProblem);
    connect(retryButton_, &QPushButton::clicked, this, &MapPage::retryProblem);
    splitter->setStretchFactor(0, 3);
    splitter->setStretchFactor(1, 2);
    layout->addWidget(splitter, 1);
    return page;
}

QWidget* MapPage::buildLinks() {
    QWidget* page = new QWidget(this);
    QVBoxLayout* layout = new QVBoxLayout(page);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(hint(QStringLiteral(
        "Find a room by its number or a word from its name. Its ways out are listed "
        "with the command the walker sends. Change a command, bench a link, or add "
        "a link the map does not have; a compass move gets the way back added too."), page));
    QSplitter* splitter = new QSplitter(Qt::Horizontal, page);
    QWidget* left = new QWidget(splitter);
    QVBoxLayout* leftLayout = new QVBoxLayout(left);
    leftLayout->setContentsMargins(0, 0, 0, 0);
    roomSearch_ = new QLineEdit(left);
    roomSearch_->setObjectName(QStringLiteral("roomSearch"));
    roomSearch_->setPlaceholderText(tr("room number or a word from its name"));
    roomSearch_->setClearButtonEnabled(true);
    leftLayout->addWidget(roomSearch_);
    roomResults_ = new QListWidget(left);
    roomResults_->setObjectName(QStringLiteral("roomResults"));
    leftLayout->addWidget(roomResults_, 1);
    connect(roomSearch_, &QLineEdit::textChanged, this, [this](const QString&) { searchRooms(); });
    connect(roomResults_, &QListWidget::currentRowChanged, this, [this](int) { showRoom(); });

    QWidget* right = new QWidget(splitter);
    QVBoxLayout* rightLayout = new QVBoxLayout(right);
    rightLayout->setContentsMargins(8, 0, 0, 0);
    roomHeading_ = new QLabel(right);
    roomHeading_->setObjectName(QStringLiteral("roomHeading"));
    roomHeading_->setWordWrap(true);
    roomHeading_->setStyleSheet(QStringLiteral("font-weight: bold; font-size: 11pt;"));
    rightLayout->addWidget(roomHeading_);
    darkBox_ = new QCheckBox(tr("Dark room (needs a light to see the exits)"), right);
    darkBox_->setObjectName(QStringLiteral("darkBox"));
    darkBox_->setStyleSheet(QStringLiteral(
        "QCheckBox { color: #f2f2f2; } QCheckBox::indicator { width: 16px; height: 16px;"
        " border: 1px solid #8a8a8a; background: #101010; }"
        "QCheckBox::indicator:checked { background: #ffe600; }"));
    rightLayout->addWidget(darkBox_);
    connect(darkBox_, &QCheckBox::clicked, this, &MapPage::toggleDark);
    exitList_ = new QListWidget(right);
    exitList_->setObjectName(QStringLiteral("exitList"));
    exitList_->setAlternatingRowColors(true);
    rightLayout->addWidget(exitList_, 1);
    connect(exitList_, &QListWidget::currentRowChanged, this, [this](int) { showExit(); });
    exitDetail_ = new QLabel(right);
    exitDetail_->setWordWrap(true);
    rightLayout->addWidget(exitDetail_);
    QFormLayout* exitForm = new QFormLayout();
    exitCommand_ = new QLineEdit(right);
    exitCommand_->setObjectName(QStringLiteral("exitCommand"));
    exitForm->addRow(tr("Command:"), exitCommand_);
    exitRequires_ = requirementBox(QStringLiteral("exitRequires"), right);
    exitForm->addRow(tr("Requires:"), exitRequires_);
    rightLayout->addLayout(exitForm);
    QHBoxLayout* exitButtons = new QHBoxLayout();
    changeExitButton_ = new QPushButton(tr("Change this link"), right);
    changeExitButton_->setObjectName(QStringLiteral("changeExitButton"));
    benchExitButton_ = new QPushButton(tr("Bench this link"), right);
    benchExitButton_->setObjectName(QStringLiteral("benchExitButton"));
    exitButtons->addWidget(changeExitButton_);
    exitButtons->addWidget(benchExitButton_);
    exitButtons->addStretch(1);
    rightLayout->addLayout(exitButtons);
    connect(changeExitButton_, &QPushButton::clicked, this, &MapPage::changeExit);
    connect(benchExitButton_, &QPushButton::clicked, this, &MapPage::benchExit);

    rightLayout->addWidget(hint(QStringLiteral("Add a link from this room:"), right));
    QFormLayout* addForm = new QFormLayout();
    newTo_ = new QLineEdit(right);
    newTo_->setObjectName(QStringLiteral("newTo"));
    newTo_->setPlaceholderText(tr("room number it leads to"));
    addForm->addRow(tr("To room:"), newTo_);
    newCommand_ = new QLineEdit(right);
    newCommand_->setObjectName(QStringLiteral("newCommand"));
    newCommand_->setPlaceholderText(tr("north, go gate, climb wall, search; go hidden entrance"));
    addForm->addRow(tr("Command:"), newCommand_);
    newRequires_ = requirementBox(QStringLiteral("newRequires"), right);
    addForm->addRow(tr("Requires:"), newRequires_);
    rightLayout->addLayout(addForm);
    addExitButton_ = new QPushButton(tr("Add link"), right);
    addExitButton_->setObjectName(QStringLiteral("addExitButton"));
    rightLayout->addWidget(addExitButton_, 0, Qt::AlignLeft);
    connect(addExitButton_, &QPushButton::clicked, this, &MapPage::addExit);
    splitter->setStretchFactor(0, 1);
    splitter->setStretchFactor(1, 2);
    layout->addWidget(splitter, 1);
    return page;
}

QWidget* MapPage::buildWalks() {
    QWidget* page = new QWidget(this);
    QVBoxLayout* layout = new QVBoxLayout(page);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(hint(QStringLiteral(
        "What .automap recorded while you walked by hand: each row is one room "
        "change with the commands you sent to make it. \"Add all\" puts every row "
        "on the map at once (the link, the room when the map lacks it, the dark "
        "mark); a row it is not sure about stays here with the whole typed line "
        "in its command box for you to trim and \"Add to map\" yourself."), page));
    QSplitter* splitter = new QSplitter(Qt::Horizontal, page);
    walkList_ = new QListWidget(splitter);
    walkList_->setObjectName(QStringLiteral("walkList"));
    walkList_->setAlternatingRowColors(true);
    connect(walkList_, &QListWidget::currentRowChanged, this, [this](int) { showWalk(); });
    QWidget* right = new QWidget(splitter);
    QVBoxLayout* form = new QVBoxLayout(right);
    form->setContentsMargins(8, 0, 0, 0);
    walkDetail_ = new QLabel(right);
    walkDetail_->setObjectName(QStringLiteral("walkDetail"));
    walkDetail_->setWordWrap(true);
    walkDetail_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    form->addWidget(walkDetail_);
    QFormLayout* fields = new QFormLayout();
    walkCommand_ = new QLineEdit(right);
    walkCommand_->setObjectName(QStringLiteral("walkCommand"));
    fields->addRow(tr("Link command:"), walkCommand_);
    form->addLayout(fields);
    walkDarkBox_ = new QCheckBox(tr("The room arrived in is dark (needs a light)"), right);
    walkDarkBox_->setObjectName(QStringLiteral("walkDarkBox"));
    walkDarkBox_->setStyleSheet(QStringLiteral(
        "QCheckBox { color: #f2f2f2; } QCheckBox::indicator { width: 16px; height: 16px;"
        " border: 1px solid #8a8a8a; background: #101010; }"
        "QCheckBox::indicator:checked { background: #ffe600; }"));
    form->addWidget(walkDarkBox_);
    QHBoxLayout* buttons = new QHBoxLayout();
    applyWalkButton_ = new QPushButton(tr("Add to map"), right);
    applyWalkButton_->setObjectName(QStringLiteral("applyWalkButton"));
    dropWalkButton_ = new QPushButton(tr("Drop"), right);
    dropWalkButton_->setObjectName(QStringLiteral("dropWalkButton"));
    addAllWalksButton_ = new QPushButton(tr("Add all"), right);
    addAllWalksButton_->setObjectName(QStringLiteral("addAllWalksButton"));
    addAllWalksButton_->setToolTip(tr(
        "Put every row the editor is sure about on the map in one go: the way in, "
        "the room, the dark mark. Rows it is not sure about stay in the list."));
    buttons->addWidget(applyWalkButton_);
    buttons->addWidget(dropWalkButton_);
    buttons->addStretch(1);
    buttons->addWidget(addAllWalksButton_);
    form->addLayout(buttons);
    form->addStretch(1);
    connect(applyWalkButton_, &QPushButton::clicked, this, &MapPage::applyWalk);
    connect(dropWalkButton_, &QPushButton::clicked, this, &MapPage::dropWalk);
    connect(addAllWalksButton_, &QPushButton::clicked, this, &MapPage::addAllWalks);
    splitter->setStretchFactor(0, 3);
    splitter->setStretchFactor(1, 2);
    layout->addWidget(splitter, 1);
    return page;
}

void MapPage::fillWalks() {
    walkList_->clear();
    for (const WalkRow& row : walks_) {
        QString text = QStringLiteral("%1 → %2  %3   [%4]")
            .arg(row.from).arg(row.to).arg(plainTitle(row.title))
            .arg(row.commands.join(QStringLiteral("; ")));
        if (row.darkSteps > 0) text += tr("   dark on the way");
        walkList_->addItem(text);
    }
    if (walks_.isEmpty())
        walkDetail_->setText(tr("No recorded walks waiting. In the game: .automap, walk "
                                "the area one exit at a time with the light off (in a "
                                "dark room: light up, L, light off), then .automap stop."));
    else
        walkList_->setCurrentRow(0);
    showWalk();
}

QStringList MapPage::listedWalks() const {
    QStringList rows;
    for (int i = 0; i < walkList_->count(); ++i) rows << walkList_->item(i)->text();
    return rows;
}

void MapPage::showWalk() {
    const int row = walkList_->currentRow();
    const bool have = row >= 0 && row < walks_.size();
    applyWalkButton_->setEnabled(have);
    dropWalkButton_->setEnabled(have);
    walkCommand_->setEnabled(have);
    walkDarkBox_->setEnabled(have);
    if (!have) {
        walkCommand_->clear();
        walkDarkBox_->setChecked(false);
        return;
    }
    const WalkRow& walk = walks_.at(row);
    QStringList lines;
    lines << tr("From: %1").arg(roomWords(walk.from));
    lines << tr("To: %1 %2").arg(walk.to).arg(plainTitle(walk.title));
    if (!book_.hasRoom(walk.to)) lines << tr("The map does not have this room yet; it is added with the link.");
    if (book_.hasLink(walk.from, walk.to)) {
        const RoomInfo from = book_.room(walk.from);
        for (const RoomExit& exit : from.exits)
            if (exit.to == walk.to)
                lines << tr("The map already links these rooms with \"%1\"; adding replaces it.")
                             .arg(exit.benched ? tr("(benched)") : exit.command);
    }
    lines << tr("Commands sent: %1").arg(walk.commands.join(QStringLiteral("; ")));
    if (!walk.exits.isEmpty()) lines << tr("Exits there: %1").arg(walk.exits.join(QStringLiteral(", ")));
    if (walk.darkSteps > 0) lines << tr("Darkness answered %1 time(s) on the way.").arg(walk.darkSteps);
    lines << tr("Walked %1 by %2").arg(stampWords(walk.when), walk.character);
    walkDetail_->setText(lines.join(QLatin1Char('\n')));
    // The way in alone when the editor can tell it; the whole typed line
    // otherwise, for trimming by hand.
    const QString wayIn = walkMoveCommand(walk, row > 0 ? &walks_.at(row - 1) : nullptr);
    walkCommand_->setText(wayIn.isEmpty() ? walkCommand(walk) : wayIn);
    walkDarkBox_->setChecked(walkLooksLikeDarkRoom(walk));
}

void MapPage::placeWalk(const WalkRow& walk, const QString& command, bool dark) {
    const bool fromKnown = book_.hasRoom(walk.from);
    const bool toKnown = book_.hasRoom(walk.to);
    const bool packHasLink = book_.hasLink(walk.from, walk.to);
    if (packHasLink || !edits_.entryFor(walk.from, walk.to).isEmpty())
        edits_.fixLink(walk.from, walk.to, command, {},
                       tr("from a hand walk, %1").arg(stampWords(walk.when)),
                       packHasLink && fromKnown && toKnown);
    else
        edits_.addLink(walk.from, walk.to, command, {}, fromKnown, toKnown,
                       book_.title(walk.from), walk.title, tr("from a hand walk, %1").arg(stampWords(walk.when)));
    if (dark) edits_.setRoomDark(walk.to, true);
    // A walk that fixes a failing link also settles that problem.
    edits_.decide(walk.from, walk.to, QStringLiteral("fix"), command);
    edits_.markWalk(walk.id, QStringLiteral("added"));
}

void MapPage::applyWalk() {
    const int row = walkList_->currentRow();
    if (row < 0 || row >= walks_.size()) return;
    const WalkRow walk = walks_.at(row);
    const QString command = walkCommand_->text().trimmed();
    if (command.isEmpty()) {
        QMessageBox::warning(this, tr("No command"), tr("The link needs a command."));
        return;
    }
    placeWalk(walk, command, walkDarkBox_->isChecked());
    walks_.removeAt(row);
    fillWalks();
    emit changed();
}

// Every row the editor is sure about goes on the map; the rest stay
// listed (Brachius 2026-10-10: a walk must not turn into hand work).
void MapPage::addAllWalks() {
    QList<WalkRow> left;
    int added = 0;
    for (int i = 0; i < walks_.size(); ++i) {
        const WalkRow& walk = walks_.at(i);
        const QString command = walkMoveCommand(walk, i > 0 ? &walks_.at(i - 1) : nullptr);
        if (command.isEmpty() || walk.from <= 0 || walk.to <= 0) {
            left << walk;
            continue;
        }
        placeWalk(walk, command, walkLooksLikeDarkRoom(walk));
        ++added;
    }
    walks_ = left;
    fillWalks();
    if (added > 0) emit changed();
    QMessageBox::information(this, tr("Add all"),
        left.isEmpty()
            ? tr("%1 walk(s) added to the map. Save, then Apply.").arg(added)
            : tr("%1 walk(s) added to the map; %2 left to look at (no clear way in: "
                 "trim the command box and add each by hand, or drop it). Save, then Apply.")
                  .arg(added).arg(left.size()));
}

void MapPage::dropWalk() {
    const int row = walkList_->currentRow();
    if (row < 0 || row >= walks_.size()) return;
    const WalkRow walk = walks_.at(row);
    edits_.markWalk(walk.id, QStringLiteral("dropped"));
    walks_.removeAt(row);
    fillWalks();
    emit changed();
}

QWidget* MapPage::buildCrossings() {
    QWidget* page = new QWidget(this);
    QVBoxLayout* layout = new QVBoxLayout(page);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(hint(QStringLiteral(
        "A crossing is a move with a wait or an answer in it: a ferry, a searched "
        "entrance, a guarded gate, a slow swim. Pick the kind, fill in the commands "
        "and the game's own lines, and the block is written into the crossings file "
        "and the link between the two rooms points at it."), page));
    QSplitter* splitter = new QSplitter(Qt::Horizontal, page);
    QWidget* left = new QWidget(splitter);
    QVBoxLayout* leftLayout = new QVBoxLayout(left);
    leftLayout->setContentsMargins(0, 0, 0, 0);
    QFormLayout* head = new QFormLayout();
    crossingKind_ = new QComboBox(left);
    crossingKind_->setObjectName(QStringLiteral("crossingKind"));
    for (const QString& name : crossingTemplateNames())
        crossingKind_->addItem(crossingTemplateLabel(name), name);
    head->addRow(tr("Kind:"), crossingKind_);
    crossingName_ = new QLineEdit(left);
    crossingName_->setObjectName(QStringLiteral("crossingName"));
    crossingName_->setPlaceholderText(tr("a name, like shard-ferry-north"));
    head->addRow(tr("Name:"), crossingName_);
    crossingFrom_ = new QLineEdit(left);
    crossingFrom_->setObjectName(QStringLiteral("crossingFrom"));
    crossingFrom_->setPlaceholderText(tr("room number where it starts"));
    head->addRow(tr("From room:"), crossingFrom_);
    crossingTo_ = new QLineEdit(left);
    crossingTo_->setObjectName(QStringLiteral("crossingTo"));
    crossingTo_->setPlaceholderText(tr("room number where it ends"));
    head->addRow(tr("To room:"), crossingTo_);
    leftLayout->addLayout(head);
    crossingFieldsBox_ = new QWidget(left);
    leftLayout->addWidget(crossingFieldsBox_);
    crossingProblem_ = new QLabel(left);
    crossingProblem_->setObjectName(QStringLiteral("crossingProblem"));
    crossingProblem_->setWordWrap(true);
    crossingProblem_->setStyleSheet(QStringLiteral("color: #ffe600;"));
    leftLayout->addWidget(crossingProblem_);
    addCrossingButton_ = new QPushButton(tr("Add this crossing"), left);
    addCrossingButton_->setObjectName(QStringLiteral("addCrossingButton"));
    leftLayout->addWidget(addCrossingButton_, 0, Qt::AlignLeft);
    leftLayout->addStretch(1);
    QScrollArea* scroll = new QScrollArea(splitter);
    scroll->setWidgetResizable(true);
    scroll->setWidget(left);
    QWidget* right = new QWidget(splitter);
    QVBoxLayout* rightLayout = new QVBoxLayout(right);
    rightLayout->setContentsMargins(8, 0, 0, 0);
    rightLayout->addWidget(hint(QStringLiteral("What will be written (read-only):"), right));
    crossingPreview_ = new QPlainTextEdit(right);
    crossingPreview_->setObjectName(QStringLiteral("crossingPreview"));
    crossingPreview_->setReadOnly(true);
    crossingPreview_->setLineWrapMode(QPlainTextEdit::NoWrap);
    rightLayout->addWidget(crossingPreview_, 1);
    splitter->setStretchFactor(0, 3);
    splitter->setStretchFactor(1, 2);
    layout->addWidget(splitter, 1);
    connect(crossingKind_, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            [this](int) { showCrossingTemplate(); });
    connect(crossingName_, &QLineEdit::textChanged, this, [this](const QString&) { previewCrossing(); });
    connect(crossingFrom_, &QLineEdit::textChanged, this, [this](const QString&) { previewCrossing(); });
    connect(crossingTo_, &QLineEdit::textChanged, this, [this](const QString&) { previewCrossing(); });
    connect(addCrossingButton_, &QPushButton::clicked, this, &MapPage::addCrossing);
    showCrossingTemplate();
    return page;
}

void MapPage::showCrossingTemplate() {
    // Rebuild the template's fields.
    QLayout* old = crossingFieldsBox_->layout();
    if (old) {
        QLayoutItem* item;
        while ((item = old->takeAt(0)) != nullptr) {
            if (item->widget()) item->widget()->deleteLater();
            delete item;
        }
        delete old;
    }
    crossingInputs_.clear();
    QFormLayout* form = new QFormLayout(crossingFieldsBox_);
    form->setContentsMargins(0, 6, 0, 0);
    const QString kind = crossingKind_->currentData().toString();
    for (const CrossingField& field : crossingFields(kind)) {
        QLineEdit* input = new QLineEdit(crossingFieldsBox_);
        input->setObjectName(QStringLiteral("crossing.") + field.key);
        input->setText(field.fallback);
        input->setPlaceholderText(field.help);
        input->setToolTip(field.help);
        form->addRow(field.label + (field.required ? QStringLiteral(":") : tr(" (optional):")), input);
        crossingInputs_.insert(field.key, input);
        connect(input, &QLineEdit::textChanged, this, [this](const QString&) { previewCrossing(); });
    }
    previewCrossing();
}

CrossingDraft MapPage::crossingDraft() const {
    CrossingDraft draft;
    draft.templateName = crossingKind_->currentData().toString();
    draft.name = crossingNameFromWords(crossingName_->text());
    draft.from = crossingFrom_->text().trimmed().toLongLong();
    draft.to = crossingTo_->text().trimmed().toLongLong();
    for (auto it = crossingInputs_.constBegin(); it != crossingInputs_.constEnd(); ++it)
        draft.values.insert(it.key(), it.value()->text());
    return draft;
}

void MapPage::previewCrossing() {
    const CrossingDraft draft = crossingDraft();
    const QString problem = crossingDraftProblem(draft);
    crossingProblem_->setText(problem.isEmpty()
        ? (edits_.crossingExists(draft.name)
               ? tr("A crossing named %1 already exists; pick another name.").arg(draft.name)
               : tr("Ready. The link %1 -> %2 will run this crossing.").arg(draft.from).arg(draft.to))
        : tr("Still needed: %1.").arg(problem));
    addCrossingButton_->setEnabled(problem.isEmpty() && !edits_.crossingExists(draft.name));
    crossingPreview_->setPlainText(renderCrossing(draft, QDate::currentDate().toString(Qt::ISODate)));
}

void MapPage::addCrossing() {
    const CrossingDraft draft = crossingDraft();
    QString why;
    const bool linkExists = book_.hasLink(draft.from, draft.to)
                            || !edits_.entryFor(draft.from, draft.to).isEmpty();
    if (!edits_.addCrossing(draft, QDate::currentDate().toString(Qt::ISODate), linkExists, &why)) {
        QMessageBox::warning(this, tr("Not added"), why);
        return;
    }
    crossingProblem_->setText(tr("Added %1. Save, then Apply to put it in the map.").arg(draft.name));
    crossingName_->clear();
    previewCrossing();
    emit changed();
}

QWidget* MapPage::buildApply() {
    QWidget* page = new QWidget(this);
    QVBoxLayout* layout = new QVBoxLayout(page);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(hint(QStringLiteral(
        "Saves your changes, rebuilds the travel map with them, puts it in the kept "
        "packages and writes map-report.txt beside the packages. GrayDR must be closed "
        "while this runs; restart it afterwards and the new map is live."), page));
    applyButton_ = new QPushButton(tr("APPLY TO THE MAP"), page);
    applyButton_->setObjectName(QStringLiteral("applyButton"));
    applyButton_->setMinimumSize(260, 44);
    applyButton_->setStyleSheet(QStringLiteral(
        "QPushButton { background: #ffe600; color: #000000; border: 2px solid #ffffff;"
        " font-size: 12pt; font-weight: bold; }"
        "QPushButton:hover { background: #fff36b; }"
        "QPushButton:disabled { background: #1c1c1c; color: #9a9a9a; border: 1px solid #555555; }"));
    layout->addWidget(applyButton_, 0, Qt::AlignLeft);
    applyOutput_ = new QPlainTextEdit(page);
    applyOutput_->setObjectName(QStringLiteral("applyOutput"));
    applyOutput_->setReadOnly(true);
    layout->addWidget(applyOutput_, 1);
    connect(applyButton_, &QPushButton::clicked, this, &MapPage::runApply);
    return page;
}

// ------------------------------------------------------------------ loading

void MapPage::reload() {
    QStringList notes;
    QString why;
    if (!edits_.load(paths_.dataDirectory, &why))
        notes << why;
    if (!book_.open(paths_.packPath, &why))
        notes << tr("The travel map could not be opened (%1): room names and links are not shown.").arg(why);
    problems_ = readProblems(paths_.issuesPath, edits_.decisions(), &why);
    if (!why.isEmpty()) notes << why;
    why.clear();
    walks_ = readWalks(paths_.automapPath, edits_.walksDone(), &why);
    if (paths_.toolPath.isEmpty())
        notes << tr("The Engine Lab Tool was not found, so Apply is off; the files are still saved.");
    notice_->setText(notes.join(QLatin1Char('\n')));
    notice_->setVisible(!notes.isEmpty());
    applyButton_->setEnabled(!paths_.toolPath.isEmpty());
    fillProblems();
    fillWalks();
    searchRooms();
}

SaveOutcome MapPage::save(const SaveOptions& options) {
    SaveOutcome outcome = edits_.save(options);
    if (outcome.ok) {
        problems_ = readProblems(paths_.issuesPath, edits_.decisions(), nullptr);
        fillProblems();
        if (room_.key > 0) selectRoom(room_.key);
    }
    return outcome;
}

bool MapPage::selectSection(const QString& name) {
    for (int i = 0; i < sectionBox_->count(); ++i) {
        if (sectionBox_->itemText(i).compare(name, Qt::CaseInsensitive) == 0) {
            sectionBox_->setCurrentIndex(i);
            return true;
        }
    }
    return false;
}

QString MapPage::roomWords(qint64 key) const {
    const QString title = plainTitle(book_.title(key));
    return title.isEmpty() ? QString::number(key)
                           : QStringLiteral("%1 %2").arg(key).arg(title);
}

QList<LinkRequirement> MapPage::requirementsFrom(QPlainTextEdit* box, QString* bad) const {
    QList<LinkRequirement> requirements;
    for (const QString& line : box->toPlainText().split(QLatin1Char('\n'))) {
        if (line.trimmed().isEmpty()) continue;
        LinkRequirement requirement;
        if (!parseRequirementWords(line, &requirement)) {
            if (bad) *bad = line.trimmed();
            continue;
        }
        requirements << requirement;
    }
    return requirements;
}

// ----------------------------------------------------------------- problems

void MapPage::fillProblems() {
    problemList_->clear();
    for (const MapProblem& problem : problems_) {
        QString row = QStringLiteral("%1×  %2 → %3   %4")
            .arg(problem.count).arg(problem.from).arg(problem.to).arg(problem.command);
        const QString title = plainTitle(book_.title(problem.from));
        if (!title.isEmpty()) row += QStringLiteral("   ") + title;
        problemList_->addItem(row);
    }
    if (problems_.isEmpty()) {
        problemDetail_->setText(tr("No failing links are waiting. New failures appear "
                                   "here after scripts walk."));
    } else {
        problemList_->setCurrentRow(0);
    }
    showProblem();
}

QStringList MapPage::listedProblems() const {
    QStringList rows;
    for (int i = 0; i < problemList_->count(); ++i) rows << problemList_->item(i)->text();
    return rows;
}

void MapPage::showProblem() {
    const int row = problemList_->currentRow();
    const bool have = row >= 0 && row < problems_.size();
    fixButton_->setEnabled(have);
    benchButton_->setEnabled(have);
    ignoreButton_->setEnabled(have);
    retryButton_->setEnabled(have);
    if (!have) return;
    const MapProblem& problem = problems_.at(row);
    QStringList lines;
    lines << tr("From: %1").arg(roomWords(problem.from));
    lines << tr("To: %1").arg(roomWords(problem.to));
    lines << tr("The walker sent: %1").arg(problem.command);
    lines << tr("Failed %1 time(s), first %2, last %3").arg(problem.count)
                 .arg(stampWords(problem.firstSeen), stampWords(problem.lastSeen));
    lines << tr("What happened: %1").arg(reasonWords(problem.reason, problem.matchedText));
    if (!problem.diagnostic.isEmpty() && problem.reason != 6)
        lines << tr("Engine note: %1").arg(problem.diagnostic);
    if (!problem.characters.isEmpty())
        lines << tr("Hit by: %1").arg(problem.characters.join(QStringLiteral(", ")));
    const QJsonObject entry = edits_.entryFor(problem.from, problem.to);
    if (!entry.isEmpty()) {
        const QString source = entry.value(QStringLiteral("source")).toString();
        if (entry.value(QStringLiteral("benched")).toBool())
            lines << tr("Already benched (%1).").arg(source);
        else if (entry.contains(QStringLiteral("procedure")))
            lines << tr("Already set to the crossing \"%1\" (%2).")
                         .arg(entry.value(QStringLiteral("procedure")).toString(), source);
        else
            lines << tr("Already set to \"%1\" (%2).")
                         .arg(entry.value(QStringLiteral("action")).toString(), source);
    }
    const QString decided = edits_.decisionFor(problem.from, problem.to);
    if (!decided.isEmpty())
        lines << tr("Last decision: %1 (these failures came after it).").arg(decided);
    problemDetail_->setText(lines.join(QLatin1Char('\n')));
    fixCommand_->setText(problem.command);
    fixRequires_->clear();
    if (!entry.isEmpty()) {
        QStringList words;
        for (const LinkRequirement& requirement
             : requirementsFromJson(entry.value(QStringLiteral("conditions")).toArray()))
            words << requirementToWords(requirement);
        fixRequires_->setPlainText(words.join(QLatin1Char('\n')));
    }
}

void MapPage::applyProblemFix() {
    const int row = problemList_->currentRow();
    if (row < 0 || row >= problems_.size()) return;
    const MapProblem problem = problems_.at(row);
    const QString command = fixCommand_->text().trimmed();
    if (command.isEmpty()) {
        QMessageBox::warning(this, tr("No command"), tr("Type the command that works first."));
        return;
    }
    QString bad;
    const QList<LinkRequirement> requirements = requirementsFrom(fixRequires_, &bad);
    if (!bad.isEmpty()) {
        QMessageBox::warning(this, tr("Requirement not understood"),
            tr("\"%1\" is not \"<skill> at least <number>\" or \"<fact> is <value>\".").arg(bad));
        return;
    }
    const bool packHasLink = book_.hasLink(problem.from, problem.to);
    if (book_.isOpen() && !packHasLink && edits_.entryFor(problem.from, problem.to).isEmpty()) {
        edits_.addLink(problem.from, problem.to, command, requirements,
                       book_.hasRoom(problem.from), book_.hasRoom(problem.to),
                       book_.title(problem.from), book_.title(problem.to),
                       tr("fixed from a problem in the Data Editor"));
    } else {
        edits_.fixLink(problem.from, problem.to, command, requirements,
                       tr("fixed in the Data Editor; the walker sent '%1' and the game said: %2")
                           .arg(problem.command, problem.matchedText),
                       packHasLink || !book_.isOpen());
    }
    edits_.decide(problem.from, problem.to, QStringLiteral("fix"), command);
    problems_.removeAt(row);
    fillProblems();
    emit changed();
}

void MapPage::benchProblem() {
    const int row = problemList_->currentRow();
    if (row < 0 || row >= problems_.size()) return;
    const MapProblem problem = problems_.at(row);
    edits_.benchLink(problem.from, problem.to,
                     tr("benched in the Data Editor; '%1' answered: %2")
                         .arg(problem.command, problem.matchedText),
                     book_.hasLink(problem.from, problem.to) || !book_.isOpen());
    edits_.decide(problem.from, problem.to, QStringLiteral("bench"), problem.command);
    problems_.removeAt(row);
    fillProblems();
    emit changed();
}

void MapPage::ignoreProblem() {
    const int row = problemList_->currentRow();
    if (row < 0 || row >= problems_.size()) return;
    const MapProblem problem = problems_.at(row);
    edits_.decide(problem.from, problem.to, QStringLiteral("ignore"), problem.command);
    problems_.removeAt(row);
    fillProblems();
    emit changed();
}

void MapPage::retryProblem() {
    const int row = problemList_->currentRow();
    if (row < 0 || row >= problems_.size()) return;
    const MapProblem problem = problems_.at(row);
    edits_.giveAnotherChance(problem.from, problem.to);
    edits_.decide(problem.from, problem.to, QStringLiteral("retry"), problem.command);
    problems_.removeAt(row);
    fillProblems();
    emit changed();
}

// -------------------------------------------------------------------- links

void MapPage::setRoomSearch(const QString& text) { roomSearch_->setText(text); }

void MapPage::searchRooms() {
    roomResults_->clear();
    const QList<RoomInfo> found = book_.search(roomSearch_->text());
    for (const RoomInfo& room : found) {
        QListWidgetItem* item = new QListWidgetItem(
            QStringLiteral("%1  %2").arg(room.key).arg(plainTitle(room.title)), roomResults_);
        item->setData(Qt::UserRole, static_cast<qlonglong>(room.key));
    }
    if (!found.isEmpty()) roomResults_->setCurrentRow(0);
    else showRoom();
}

void MapPage::selectRoom(qint64 key) {
    roomSearch_->setText(QString::number(key));
    for (int i = 0; i < roomResults_->count(); ++i) {
        if (roomResults_->item(i)->data(Qt::UserRole).toLongLong() == key) {
            roomResults_->setCurrentRow(i);
            return;
        }
    }
}

void MapPage::showRoom() {
    exitList_->clear();
    room_ = RoomInfo();
    QListWidgetItem* item = roomResults_->currentItem();
    if (!item) {
        roomHeading_->setText(tr("No room picked."));
        showExit();
        return;
    }
    room_ = book_.room(item->data(Qt::UserRole).toLongLong());
    const int darkOverride = edits_.roomDarkOverride(room_.key);
    darkBox_->setChecked(darkOverride == 1
                         || (darkOverride < 0 && room_.tags.contains(QStringLiteral("dark"))));
    darkBox_->setEnabled(room_.key > 0);
    roomHeading_->setText(QStringLiteral("%1  %2%3").arg(room_.key).arg(plainTitle(room_.title))
        .arg(room_.tags.isEmpty() ? QString()
                                  : QStringLiteral("   [%1]").arg(room_.tags.join(QStringLiteral(", ")))));
    // The pack's exits, each with what the hand files say about it, then
    // hand/supplement links the pack does not have yet.
    QSet<qint64> shown;
    for (const RoomExit& exit : room_.exits) {
        shown.insert(exit.to);
        QString row = QStringLiteral("%1 → %2 %3")
            .arg(exit.benched ? tr("(benched)") : exit.command).arg(exit.to).arg(plainTitle(book_.title(exit.to)));
        if (!exit.requires.isEmpty())
            row += QStringLiteral("   requires %1").arg(exit.requires.join(QStringLiteral(", ")));
        const QJsonObject entry = edits_.entryFor(room_.key, exit.to);
        if (!entry.isEmpty()) {
            if (entry.value(QStringLiteral("benched")).toBool())
                row += tr("   [bench waiting]");
            else
                row += tr("   [change waiting: %1]").arg(
                    entry.contains(QStringLiteral("procedure"))
                        ? tr("crossing %1").arg(entry.value(QStringLiteral("procedure")).toString())
                        : entry.value(QStringLiteral("action")).toString());
        }
        QListWidgetItem* exitItem = new QListWidgetItem(row, exitList_);
        exitItem->setData(Qt::UserRole, static_cast<qlonglong>(exit.to));
    }
    for (const QJsonObject& entry : edits_.entriesFrom(room_.key)) {
        const qint64 to = static_cast<qint64>(entry.value(QStringLiteral("to")).toDouble());
        if (shown.contains(to)) continue;
        shown.insert(to);
        QListWidgetItem* exitItem = new QListWidgetItem(
            tr("%1 → %2 %3   [new link waiting]")
                .arg(entry.contains(QStringLiteral("procedure"))
                         ? tr("crossing %1").arg(entry.value(QStringLiteral("procedure")).toString())
                         : entry.value(QStringLiteral("action")).toString())
                .arg(to).arg(plainTitle(book_.title(to))),
            exitList_);
        exitItem->setData(Qt::UserRole, static_cast<qlonglong>(to));
    }
    if (exitList_->count() > 0) exitList_->setCurrentRow(0);
    showExit();
}

QStringList MapPage::listedExits() const {
    QStringList rows;
    for (int i = 0; i < exitList_->count(); ++i) rows << exitList_->item(i)->text();
    return rows;
}

void MapPage::showExit() {
    QListWidgetItem* item = exitList_->currentItem();
    const bool have = item != nullptr && room_.key > 0;
    changeExitButton_->setEnabled(have);
    benchExitButton_->setEnabled(have);
    addExitButton_->setEnabled(room_.key > 0);
    exitCommand_->clear();
    exitRequires_->clear();
    exitDetail_->clear();
    if (!have) return;
    const qint64 to = item->data(Qt::UserRole).toLongLong();
    const QJsonObject entry = edits_.entryFor(room_.key, to);
    QString command;
    QStringList requires;
    if (!entry.isEmpty() && !entry.value(QStringLiteral("benched")).toBool()) {
        command = entry.contains(QStringLiteral("procedure"))
            ? QStringLiteral("crossing: ") + entry.value(QStringLiteral("procedure")).toString()
            : entry.value(QStringLiteral("action")).toString();
        for (const LinkRequirement& requirement
             : requirementsFromJson(entry.value(QStringLiteral("conditions")).toArray()))
            requires << requirementToWords(requirement);
    } else {
        for (const RoomExit& exit : room_.exits) {
            if (exit.to != to) continue;
            command = exit.command;
            requires = exit.requires;
        }
    }
    exitDetail_->setText(tr("Link to %1").arg(roomWords(to)));
    exitCommand_->setText(command);
    exitRequires_->setPlainText(requires.join(QLatin1Char('\n')));
}

void MapPage::changeExit() {
    QListWidgetItem* item = exitList_->currentItem();
    if (!item || room_.key <= 0) return;
    const qint64 to = item->data(Qt::UserRole).toLongLong();
    QString command = exitCommand_->text().trimmed();
    if (command.isEmpty()) {
        QMessageBox::warning(this, tr("No command"), tr("Type the command first."));
        return;
    }
    QString bad;
    const QList<LinkRequirement> requirements = requirementsFrom(exitRequires_, &bad);
    if (!bad.isEmpty()) {
        QMessageBox::warning(this, tr("Requirement not understood"),
            tr("\"%1\" is not \"<skill> at least <number>\" or \"<fact> is <value>\".").arg(bad));
        return;
    }
    const bool packHasLink = book_.hasLink(room_.key, to);
    const bool known = packHasLink || !edits_.entryFor(room_.key, to).isEmpty();
    if (command.startsWith(QStringLiteral("crossing:"))) {
        edits_.fixLinkWithProcedure(room_.key, to, command.mid(9).trimmed(), requirements);
    } else if (known) {
        edits_.fixLink(room_.key, to, command, requirements, QString(), packHasLink);
    } else {
        edits_.addLink(room_.key, to, command, requirements, true, book_.hasRoom(to),
                       room_.title, book_.title(to));
    }
    showRoom();
    emit changed();
}

void MapPage::benchExit() {
    QListWidgetItem* item = exitList_->currentItem();
    if (!item || room_.key <= 0) return;
    const qint64 to = item->data(Qt::UserRole).toLongLong();
    edits_.benchLink(room_.key, to, tr("benched on the Links page"), book_.hasLink(room_.key, to));
    showRoom();
    emit changed();
}

void MapPage::addExit() {
    if (room_.key <= 0) return;
    bool ok = false;
    const qint64 to = newTo_->text().trimmed().toLongLong(&ok);
    if (!ok || to <= 0) {
        QMessageBox::warning(this, tr("No room"), tr("Type the number of the room the link leads to."));
        return;
    }
    const QString command = newCommand_->text().trimmed();
    if (command.isEmpty()) {
        QMessageBox::warning(this, tr("No command"), tr("Type the command that makes the move."));
        return;
    }
    QString bad;
    const QList<LinkRequirement> requirements = requirementsFrom(newRequires_, &bad);
    if (!bad.isEmpty()) {
        QMessageBox::warning(this, tr("Requirement not understood"),
            tr("\"%1\" is not \"<skill> at least <number>\" or \"<fact> is <value>\".").arg(bad));
        return;
    }
    const bool toKnown = book_.hasRoom(to);
    if (book_.hasLink(room_.key, to))
        edits_.fixLink(room_.key, to, command, requirements, tr("changed on the Links page"));
    else
        edits_.addLink(room_.key, to, command, requirements, true, toKnown,
                       room_.title, book_.title(to), tr("added on the Links page"));
    const QString back = reverseCommand(command);
    if (!back.isEmpty() && !book_.hasLink(to, room_.key) && edits_.entryFor(to, room_.key).isEmpty())
        edits_.addLink(to, room_.key, back, requirements, toKnown, true,
                       book_.title(to), room_.title, tr("the way back, added on the Links page"));
    newTo_->clear();
    newCommand_->clear();
    newRequires_->clear();
    showRoom();
    emit changed();
}

void MapPage::toggleDark() {
    if (room_.key <= 0) return;
    edits_.setRoomDark(room_.key, darkBox_->isChecked());
    emit changed();
}

// -------------------------------------------------------------------- apply

void MapPage::runApply() {
    if (paths_.toolPath.isEmpty() || applyProcess_) return;
    if (edits_.modified()) {
        emit saveRequested();
        if (edits_.modified()) {
            applyOutput_->appendPlainText(tr("Nothing was applied: the changes could not be saved."));
            return;
        }
    }
    applyOutput_->clear();
    applyOutput_->appendPlainText(tr("Rebuilding the travel map... this takes a minute or two."));
    applyButton_->setEnabled(false);
    // The tool replaces the travel map file: let go of it first (reload
    // opens it again when the tool is done).
    book_.close();
    applyProcess_ = new QProcess(this);
    applyProcess_->setWorkingDirectory(QFileInfo(paths_.toolPath).path());
    applyProcess_->setProcessChannelMode(QProcess::MergedChannels);
    connect(applyProcess_, &QProcess::readyRead, this, [this]() {
        applyOutput_->appendPlainText(QString::fromUtf8(applyProcess_->readAll()).trimmed());
    });
    connect(applyProcess_, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished), this,
            [this](int code, QProcess::ExitStatus status) {
        applyOutput_->appendPlainText(QString::fromUtf8(applyProcess_->readAll()).trimmed());
        applyOutput_->appendPlainText(code == 0 && status == QProcess::NormalExit
            ? tr("\nDone. Restart GrayDR to use the new map. The report is map-report.txt "
                 "beside the packages.")
            : tr("\nThe rebuild did not finish (exit %1). Nothing in the packages changed "
                 "unless the lines above say a package was updated.").arg(code));
        applyProcess_->deleteLater();
        applyProcess_ = nullptr;
        applyButton_->setEnabled(true);
        reload();
    });
    applyProcess_->start(QStringLiteral("ruby"),
                         QStringList() << paths_.toolPath << QStringLiteral("map-rebuild"));
    if (!applyProcess_->waitForStarted(5000)) {
        applyOutput_->appendPlainText(tr("Ruby could not be started. Run this by hand:\n"
                                         "ruby \"%1\" map-rebuild").arg(paths_.toolPath));
        applyProcess_->deleteLater();
        applyProcess_ = nullptr;
        applyButton_->setEnabled(true);
    }
}

} // namespace DataEditor
