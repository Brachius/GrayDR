#include "editorwindow.h"

#include <QAbstractItemView>
#include <QAction>
#include <QApplication>
#include <QCloseEvent>
#include <QComboBox>
#include <QDir>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QIntValidator>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollArea>
#include <QScrollBar>
#include <QSplitter>
#include <QStatusBar>
#include <QTabBar>
#include <QTabWidget>
#include <QToolBar>
#include <QVBoxLayout>
#include <QWheelEvent>

namespace DataEditor {

namespace {

// Black, high contrast, yellow for what is selected: the same look as the
// Account Board and the Configuration Studio (Brachius 2026-10-05: the default
// light look "is blinding").
QString editorStyleSheet() {
    return QStringLiteral(
        "QMainWindow, QWidget, QDialog { background: #000000; color: #f2f2f2; }"
        "QToolBar { background: #000000; border-bottom: 1px solid #555555; spacing: 10px; padding: 6px; }"
        "QStatusBar { background: #000000; color: #f2f2f2; border-top: 1px solid #555555; }"
        "QLabel { color: #f2f2f2; background: transparent; }"
        "QPushButton { background: #1c1c1c; color: #ffffff; border: 1px solid #8a8a8a;"
        "  padding: 5px 14px; font-weight: bold; }"
        "QPushButton:hover { background: #333333; }"
        "QPushButton:pressed { background: #555555; }"
        "QPushButton:disabled { color: #8a8a8a; border-color: #555555; }"
        "QLineEdit, QPlainTextEdit, QTextEdit { background: #101010; color: #ffffff;"
        "  border: 1px solid #8a8a8a; padding: 3px 4px;"
        "  selection-background-color: #ffe600; selection-color: #000000; }"
        "QLineEdit:focus, QPlainTextEdit:focus, QComboBox:focus { border: 1px solid #ffe600; }"
        "QComboBox { background: #101010; color: #ffffff; border: 1px solid #8a8a8a;"
        "  padding: 3px 6px; }"
        "QComboBox::drop-down { border-left: 1px solid #8a8a8a; width: 22px; }"
        "QComboBox::down-arrow { width: 0px; height: 0px; border-left: 5px solid #101010;"
        "  border-right: 5px solid #101010; border-top: 7px solid #ffffff; }"
        "QComboBox QAbstractItemView { background: #000000; color: #ffffff;"
        "  border: 1px solid #8a8a8a; selection-background-color: #ffe600;"
        "  selection-color: #000000; }"
        "QListWidget { background: #000000; color: #f2f2f2; border: 1px solid #8a8a8a;"
        "  alternate-background-color: #161616; }"
        "QListWidget::item { padding: 2px; }"
        "QListWidget::item:selected { background: #ffe600; color: #000000; }"
        "QTabWidget::pane { border: 1px solid #555555; }"
        "QTabBar::tab { background: #1c1c1c; color: #f2f2f2; border: 1px solid #8a8a8a;"
        "  padding: 6px 18px; }"
        "QTabBar::tab:selected { background: #ffe600; color: #000000; }"
        "QScrollArea { border: none; }"
        "QScrollBar:vertical { background: #1c1c1c; width: 18px; margin: 0; }"
        "QScrollBar::handle:vertical { background: #b0b0b0; min-height: 36px; border: 1px solid #000000; }"
        "QScrollBar::handle:vertical:hover { background: #ffe600; }"
        "QScrollBar:horizontal { background: #1c1c1c; height: 18px; margin: 0; }"
        "QScrollBar::handle:horizontal { background: #b0b0b0; min-width: 36px; border: 1px solid #000000; }"
        "QScrollBar::add-line, QScrollBar::sub-line { width: 0px; height: 0px; }"
        "QScrollBar::add-page, QScrollBar::sub-page { background: #1c1c1c; }"
        "QSplitter::handle { background: #555555; }"
        "QToolTip { background: #ffe600; color: #000000; border: 1px solid #000000; padding: 4px; }");
}

QLabel* hintLabel(const QString& text, QWidget* parent) {
    QLabel* label = new QLabel(text, parent);
    label->setWordWrap(true);
    label->setStyleSheet(QStringLiteral("color: #c8c8c8;"));
    return label;
}

QWidget* keptAsWritten(const YamlNodePtr& node, QWidget* parent) {
    QWidget* box = new QWidget(parent);
    QVBoxLayout* layout = new QVBoxLayout(box);
    layout->setContentsMargins(0, 0, 0, 0);
    QPlainTextEdit* text = new QPlainTextEdit(box);
    text->setReadOnly(true);
    text->setLineWrapMode(QPlainTextEdit::NoWrap);
    text->setPlainText(QString::fromUtf8(
        YamlDocument::renderNode(node, false, false)));
    text->setFixedHeight(110);
    layout->addWidget(text);
    layout->addWidget(hintLabel(QStringLiteral(
        "Kept exactly as written. This part is changed by hand in the file."),
        box));
    return box;
}

QString bulletList(const QStringList& lines) {
    QString text;
    for (const QString& line : lines)
        text += QStringLiteral("\n• ") + line;
    return text;
}

} // namespace

// ---------------------------------------------------------------- LinesEditor

LinesEditor::LinesEditor(Mode mode, QWidget* parent)
    : QWidget(parent), mode_(mode) {
    QHBoxLayout* layout = new QHBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    list_ = new QListWidget(this);
    list_->setObjectName(QStringLiteral("rows"));
    list_->setAlternatingRowColors(true);
    list_->setEditTriggers(QAbstractItemView::DoubleClicked
                           | QAbstractItemView::EditKeyPressed);
    list_->setToolTip(tr("Double-click a row to change it."));
    if (mode_ == GameLines) {
        // Game lines are long: wrap them instead of scrolling sideways.
        list_->setWordWrap(true);
        list_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        list_->setResizeMode(QListView::Adjust);
    }
    layout->addWidget(list_, 1);

    QVBoxLayout* buttons = new QVBoxLayout();
    QPushButton* add = new QPushButton(tr("Add..."), this);
    QPushButton* remove = new QPushButton(tr("Remove"), this);
    QPushButton* up = new QPushButton(tr("Up"), this);
    QPushButton* down = new QPushButton(tr("Down"), this);
    add->setObjectName(QStringLiteral("addRows"));
    buttons->addWidget(add);
    buttons->addWidget(remove);
    buttons->addWidget(up);
    buttons->addWidget(down);
    buttons->addStretch(1);
    layout->addLayout(buttons);

    connect(list_, &QListWidget::itemChanged, this, [this](QListWidgetItem*) {
        if (!loading_) emit edited();
    });
    connect(add, &QPushButton::clicked, this, [this]() {
        QString label;
        if (mode_ == RoomNumbers)
            label = tr("Room numbers. One or many, with commas, spaces or "
                       "new lines between them:");
        else if (mode_ == GameLines)
            label = tr("Paste the game line. For several lines, one per row:");
        else
            label = tr("One name per row:");
        bool ok = false;
        const QString text = QInputDialog::getMultiLineText(
            this, tr("Add"), label, QString(), &ok);
        if (ok) addText(text);
    });
    connect(remove, &QPushButton::clicked, this, [this]() {
        const int row = list_->currentRow();
        if (row < 0) return;
        delete list_->takeItem(row);
        fitHeight();
        emit edited();
    });
    connect(up, &QPushButton::clicked, this, [this]() { moveRow(-1); });
    connect(down, &QPushButton::clicked, this, [this]() { moveRow(1); });
    fitHeight();
}

void LinesEditor::setValues(const QStringList& values) {
    loading_ = true;
    list_->clear();
    for (const QString& value : values) {
        QListWidgetItem* item = new QListWidgetItem(value, list_);
        item->setFlags(item->flags() | Qt::ItemIsEditable);
    }
    loading_ = false;
    fitHeight();
}

QStringList LinesEditor::values() const {
    QStringList out;
    for (int row = 0; row < list_->count(); ++row)
        out << list_->item(row)->text();
    return out;
}

void LinesEditor::addText(const QString& pasted) {
    QStringList pieces;
    if (mode_ == RoomNumbers) {
        pieces = pasted.split(QRegularExpression(QStringLiteral("[\\s,;]+")),
                              QString::SkipEmptyParts);
    } else if (mode_ == GameLines) {
        for (const QString& line : pasted.split(QLatin1Char('\n')))
            pieces << normalizeSpaces(line);
    } else {
        for (const QString& line : pasted.split(QRegularExpression(
                 QStringLiteral("[\\n,]")))) {
            pieces << line.trimmed();
        }
    }
    const QStringList existing = values();
    bool added = false;
    loading_ = true;
    for (const QString& piece : pieces) {
        if (piece.isEmpty()) continue;
        if (mode_ != RoomNumbers && existing.contains(piece)) continue;
        QListWidgetItem* item = new QListWidgetItem(piece, list_);
        item->setFlags(item->flags() | Qt::ItemIsEditable);
        added = true;
    }
    loading_ = false;
    fitHeight();
    if (added) {
        list_->setCurrentRow(list_->count() - 1);
        emit edited();
    }
}

void LinesEditor::fitHeight() {
    const int wanted = mode_ == GameLines ? list_->count() * 2 + 1
                                         : list_->count() + 1;
    const int rows = qBound(5, wanted, 14);
    const int rowHeight = list_->fontMetrics().height() + 6;
    list_->setFixedHeight(rows * rowHeight + 2 * list_->frameWidth() + 4);
}

void LinesEditor::moveRow(int delta) {
    const int row = list_->currentRow();
    const int target = row + delta;
    if (row < 0 || target < 0 || target >= list_->count()) return;
    loading_ = true;
    QListWidgetItem* item = list_->takeItem(row);
    list_->insertItem(target, item);
    list_->setCurrentRow(target);
    loading_ = false;
    emit edited();
}

// ------------------------------------------------------------------ EntryPage

EntryPage::EntryPage(const FileSpec& spec, EditorDocument* document,
                     QWidget* parent)
    : QWidget(parent), spec_(spec), document_(document) {
    QVBoxLayout* root = new QVBoxLayout(this);
    root->addWidget(hintLabel(spec.blurb, this));
    problem_ = new QLabel(this);
    problem_->setWordWrap(true);
    problem_->setStyleSheet(QStringLiteral("color: #ff6a6a; font-weight: bold;"));
    problem_->hide();
    root->addWidget(problem_);

    QSplitter* splitter = new QSplitter(Qt::Horizontal, this);
    body_ = splitter;
    listPanel_ = new QWidget(splitter);
    QVBoxLayout* left = new QVBoxLayout(listPanel_);
    left->setContentsMargins(0, 0, 0, 0);
    sectionBox_ = new QComboBox(listPanel_);
    sectionBox_->setObjectName(QStringLiteral("sectionBox"));
    left->addWidget(sectionBox_);
    filter_ = new QLineEdit(listPanel_);
    filter_->setObjectName(QStringLiteral("entryFilter"));
    filter_->setPlaceholderText(tr("Search names and lines"));
    filter_->setClearButtonEnabled(true);
    left->addWidget(filter_);
    list_ = new QListWidget(listPanel_);
    list_->setObjectName(QStringLiteral("entryList"));
    left->addWidget(list_, 1);
    QHBoxLayout* buttons = new QHBoxLayout();
    newButton_ = new QPushButton(tr("New..."), listPanel_);
    renameButton_ = new QPushButton(tr("Rename..."), listPanel_);
    deleteButton_ = new QPushButton(tr("Delete"), listPanel_);
    buttons->addWidget(newButton_);
    buttons->addWidget(renameButton_);
    buttons->addWidget(deleteButton_);
    left->addLayout(buttons);

    scroll_ = new QScrollArea(splitter);
    scroll_->setWidgetResizable(true);
    scroll_->setFrameShape(QFrame::NoFrame);
    splitter->addWidget(listPanel_);
    splitter->addWidget(scroll_);
    splitter->setStretchFactor(0, 0);
    splitter->setStretchFactor(1, 1);
    splitter->setSizes(QList<int>() << 300 << 860);
    root->addWidget(splitter, 1);

    connect(sectionBox_, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, [this](int) {
        if (filling_) return;
        fillList();
    });
    connect(filter_, &QLineEdit::textChanged, this, [this](const QString&) {
        if (filling_) return;
        const QString keep = currentEntry();
        fillList();
        // Keep the same entry showing when the search still lists it.
        for (int row = 0; row < list_->count(); ++row) {
            if (list_->item(row)->text() == keep) list_->setCurrentRow(row);
        }
    });
    connect(list_, &QListWidget::currentRowChanged, this, [this](int) {
        if (!filling_) showCurrent();
    });
    connect(newButton_, &QPushButton::clicked, this, [this]() { newEntry(); });
    connect(renameButton_, &QPushButton::clicked, this, [this]() { renameEntry(); });
    connect(deleteButton_, &QPushButton::clicked, this, [this]() { deleteEntry(); });
    reload();
}

const SectionSpec* EntryPage::currentSection() const {
    const int index = sectionBox_->currentIndex();
    if (index < 0 || index >= sections_.size()) return nullptr;
    return &sections_.at(index);
}

void EntryPage::reload() {
    const SectionSpec* before = currentSection();
    const QString keepSection = before ? before->topKey : QString();
    const QString keepEntry = currentEntry();

    filling_ = true;
    sections_ = spec_.sections;
    const bool sectioned = !sections_.isEmpty() && !sections_.first().topKey.isEmpty();
    if (document_->loadError.isEmpty() && sectioned) {
        for (const YamlNodePtr& top : document_->doc.top) {
            bool known = false;
            for (const SectionSpec& section : sections_) {
                if (section.topKey == top->key) known = true;
            }
            if (!known) sections_ << genericSection(top);
        }
    }
    sectionBox_->clear();
    int restore = 0;
    for (int i = 0; i < sections_.size(); ++i) {
        sectionBox_->addItem(sections_.at(i).label);
        if (sections_.at(i).topKey == keepSection) restore = i;
    }
    sectionBox_->setCurrentIndex(restore);
    sectionBox_->setVisible(sections_.size() > 1);
    filling_ = false;

    if (!document_->loadError.isEmpty()) {
        problem_->setText(tr("%1 is not open for editing: %2.")
                          .arg(spec_.fileName, document_->loadError));
        problem_->show();
        body_->hide();
        return;
    }
    problem_->hide();
    body_->show();
    fillList();
    if (!keepEntry.isEmpty()) selectEntry(keepEntry);
}

void EntryPage::fillList() {
    const SectionSpec* section = currentSection();
    filling_ = true;
    list_->clear();
    const bool whole = section && section->entryKind == SectionSpec::WholeList;
    filter_->setVisible(!whole);
    list_->setVisible(!whole);
    renameButton_->setVisible(!whole);
    deleteButton_->setVisible(!whole);
    newButton_->setVisible(!whole && section
        && !(section->entryKind == SectionSpec::Fields && section->fields.isEmpty()));
    if (section && !whole) {
        const QString needle = filter_->text().trimmed();
        QList<YamlNodePtr>* entries = sectionEntries(&document_->doc, *section);
        if (entries) {
            for (const YamlNodePtr& node : *entries) {
                if (!needle.isEmpty()
                    && !node->key.contains(needle, Qt::CaseInsensitive)
                    && !QString::fromUtf8(YamlDocument::renderNode(node, false, false))
                            .contains(needle, Qt::CaseInsensitive))
                    continue;
                list_->addItem(node->key);
            }
        }
        if (list_->count() > 0) list_->setCurrentRow(0);
    }
    filling_ = false;
    showCurrent();
}

QString EntryPage::currentEntry() const {
    QListWidgetItem* item = list_->currentItem();
    return item ? item->text() : QString();
}

QStringList EntryPage::listedEntries() const {
    QStringList out;
    for (int row = 0; row < list_->count(); ++row) out << list_->item(row)->text();
    return out;
}

void EntryPage::setFilter(const QString& text) { filter_->setText(text); }

bool EntryPage::selectSection(const QString& topKeyOrLabel) {
    for (int i = 0; i < sections_.size(); ++i) {
        if (sections_.at(i).topKey == topKeyOrLabel
            || sections_.at(i).label == topKeyOrLabel) {
            sectionBox_->setCurrentIndex(i);
            return true;
        }
    }
    return false;
}

bool EntryPage::selectEntry(const QString& name) {
    for (int pass = 0; pass < 2; ++pass) {
        for (int row = 0; row < list_->count(); ++row) {
            if (list_->item(row)->text() == name) {
                list_->setCurrentRow(row);
                list_->scrollToItem(list_->item(row));
                return true;
            }
        }
        if (filter_->text().isEmpty()) break;
        filter_->clear();  // it may only be hidden by the search
    }
    return false;
}

void EntryPage::showCurrent() {
    const SectionSpec* section = currentSection();
    YamlNodePtr entry;
    if (section) {
        const QString name = section->entryKind == SectionSpec::WholeList
            ? section->topKey : currentEntry();
        if (!name.isEmpty() || section->entryKind == SectionSpec::WholeList)
            entry = findEntry(&document_->doc, *section, name);
    }
    if (QWidget* old = scroll_->takeWidget()) old->deleteLater();
    if (!section || !entry) {
        QLabel* empty = new QLabel(
            section ? tr("Pick a %1 on the left, or make a new one.").arg(section->noun)
                    : tr("Nothing to show."));
        empty->setAlignment(Qt::AlignTop | Qt::AlignLeft);
        empty->setMargin(12);
        scroll_->setWidget(empty);
        return;
    }
    scroll_->setWidget(buildForm(*section, entry));
}

QStringList EntryPage::suggestions(const SectionSpec& section,
                                   const FieldSpec& field) const {
    QStringList out = field.choices;
    QStringList found;
    QList<YamlNodePtr>* entries = sectionEntries(&document_->doc, section);
    if (entries) {
        for (const YamlNodePtr& node : *entries) {
            const YamlNodePtr child = node->child(field.key);
            if (child && child->kind == YamlNode::Scalar
                && !child->scalar.isEmpty() && !out.contains(child->scalar)
                && !found.contains(child->scalar))
                found << child->scalar;
        }
    }
    found.sort(Qt::CaseInsensitive);
    return out + found;
}

void EntryPage::addFieldRows(QWidget* form, const SectionSpec& section,
                             const YamlNodePtr& entry) {
    QFormLayout* rows = new QFormLayout();
    rows->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    static_cast<QVBoxLayout*>(form->layout())->addLayout(rows);

    QList<FieldSpec> fields = section.entryKind == SectionSpec::Fields
        ? section.fields : QList<FieldSpec>();
    // Anything the entry holds that the page does not name still shows.
    for (const YamlNodePtr& child : entry->children) {
        bool known = false;
        for (const FieldSpec& spec : fields) {
            if (spec.key == child->key) known = true;
        }
        if (known) continue;
        FieldSpec extra;
        extra.key = child->key;
        extra.label = child->key;
        if (child->kind == YamlNode::BlockList) {
            extra.type = FieldSpec::Lines;
        } else if (child->kind == YamlNode::FlowList) {
            extra.type = FieldSpec::Names;
        } else {
            extra.type = FieldSpec::Text;
            extra.quote = child->quoted;
        }
        fields << extra;
    }

    for (const FieldSpec& spec : fields) {
        const YamlNodePtr child = entry->child(spec.key);
        const QString objectName = QStringLiteral("field.") + spec.key;
        if (child && (child->kind == YamlNode::Opaque
                      || child->kind == YamlNode::Map)) {
            QLabel* label = new QLabel(spec.label, form);
            rows->addRow(label, keptAsWritten(child, form));
            continue;
        }
        if (spec.type == FieldSpec::Lines || spec.type == FieldSpec::Names) {
            QWidget* cell = new QWidget(form);
            QVBoxLayout* cellLayout = new QVBoxLayout(cell);
            cellLayout->setContentsMargins(0, 6, 0, 0);
            QLabel* label = new QLabel(spec.label, cell);
            label->setStyleSheet(QStringLiteral("font-weight: bold;"));
            cellLayout->addWidget(label);
            if (!spec.help.isEmpty()) cellLayout->addWidget(hintLabel(spec.help, cell));
            LinesEditor* editor = new LinesEditor(
                spec.type == FieldSpec::Lines ? LinesEditor::GameLines
                                              : LinesEditor::ShortNames, cell);
            editor->setObjectName(objectName);
            editor->setValues(child ? child->listValues() : QStringList());
            cellLayout->addWidget(editor);
            rows->addRow(cell);
            connect(editor, &LinesEditor::edited, this,
                    [this, editor, entry, section, spec]() {
                if (setFieldLines(entry, section, spec, editor->values()))
                    emit changed();
            });
            continue;
        }
        const QString value = child ? (child->kind == YamlNode::Scalar
            ? child->scalar : child->listValues().join(QStringLiteral(", ")))
            : QString();
        QLabel* label = new QLabel(spec.label, form);
        label->setToolTip(spec.help);
        if (spec.type == FieldSpec::YesNo) {
            QComboBox* box = new QComboBox(form);
            box->setObjectName(objectName);
            box->addItem(tr("(not set)"), QString());
            box->addItem(tr("yes"), QStringLiteral("true"));
            box->addItem(tr("no"), QStringLiteral("false"));
            box->setCurrentIndex(
                value.compare(QStringLiteral("true"), Qt::CaseInsensitive) == 0 ? 1
                : value.compare(QStringLiteral("false"), Qt::CaseInsensitive) == 0 ? 2
                : 0);
            box->setToolTip(spec.help);
            rows->addRow(label, box);
            connect(box, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
                    [this, box, entry, section, spec](int) {
                if (setFieldText(entry, section, spec, box->currentData().toString()))
                    emit changed();
            });
        } else if (spec.type == FieldSpec::Choice) {
            QComboBox* box = new QComboBox(form);
            box->setObjectName(objectName);
            box->setEditable(true);
            box->addItems(suggestions(section, spec));
            box->setCurrentText(value);
            box->setToolTip(spec.help);
            rows->addRow(label, box);
            connect(box, &QComboBox::currentTextChanged, this,
                    [this, entry, section, spec](const QString& text) {
                if (setFieldText(entry, section, spec, text)) emit changed();
            });
        } else {
            QLineEdit* edit = new QLineEdit(value, form);
            edit->setObjectName(objectName);
            edit->setCursorPosition(0);
            edit->setToolTip(spec.help);
            if (spec.type == FieldSpec::Number)
                edit->setValidator(new QIntValidator(-100000, 100000000, edit));
            rows->addRow(label, edit);
            connect(edit, &QLineEdit::textEdited, this,
                    [this, entry, section, spec](const QString& text) {
                if (setFieldText(entry, section, spec, text)) emit changed();
            });
        }
    }
}

QWidget* EntryPage::buildForm(const SectionSpec& section, const YamlNodePtr& entry) {
    QWidget* form = new QWidget();
    QVBoxLayout* layout = new QVBoxLayout(form);
    const bool whole = section.entryKind == SectionSpec::WholeList;
    QLabel* title = new QLabel(whole ? section.label : entry->key, form);
    title->setObjectName(QStringLiteral("entryTitle"));
    title->setStyleSheet(QStringLiteral("font-size: 15pt; font-weight: bold;"));
    title->setTextInteractionFlags(Qt::TextSelectableByMouse);
    layout->addWidget(title);
    if (!section.help.isEmpty()) layout->addWidget(hintLabel(section.help, form));

    const bool numbers = section.entryKind == SectionSpec::CommaNumbers;
    const bool listLike = entry->kind == YamlNode::FlowList
        || entry->kind == YamlNode::BlockList
        || (entry->kind == YamlNode::Scalar
            && (numbers || section.entryKind == SectionSpec::BlockItems
                || section.entryKind == SectionSpec::FlowItems));
    if (entry->kind == YamlNode::Map) {
        addFieldRows(form, section, entry);
    } else if (entry->kind == YamlNode::Opaque) {
        layout->addWidget(keptAsWritten(entry, form));
    } else if (listLike) {
        if (!section.itemLabel.isEmpty()) {
            QLabel* label = new QLabel(section.itemLabel, form);
            label->setStyleSheet(QStringLiteral("font-weight: bold;"));
            layout->addWidget(label);
        }
        LinesEditor::Mode mode = LinesEditor::ShortNames;
        if (numbers) mode = LinesEditor::RoomNumbers;
        else if (entry->kind == YamlNode::BlockList && entry->quoteItems
                 && section.entryKind != SectionSpec::BlockItems)
            mode = LinesEditor::GameLines;
        LinesEditor* editor = new LinesEditor(mode, form);
        editor->setObjectName(QStringLiteral("entryItems"));
        editor->setValues(numbers ? commaNumbers(entry) : entry->listValues());
        layout->addWidget(editor);
        connect(editor, &LinesEditor::edited, this, [this, editor, entry, numbers]() {
            const bool did = numbers ? setCommaNumbers(entry, editor->values())
                                     : setEntryItems(entry, editor->values());
            if (did) emit changed();
        });
    } else {
        if (!section.itemLabel.isEmpty())
            layout->addWidget(new QLabel(section.itemLabel, form));
        QLineEdit* edit = new QLineEdit(entry->scalar, form);
        edit->setObjectName(QStringLiteral("entryText"));
        layout->addWidget(edit);
        connect(edit, &QLineEdit::textEdited, this, [this, entry](const QString& text) {
            if (setScalar(entry, text.trimmed(), false)) emit changed();
        });
    }
    layout->addStretch(1);
    return form;
}

void EntryPage::newEntry() {
    const SectionSpec* section = currentSection();
    if (!section) return;
    bool ok = false;
    const QString name = QInputDialog::getText(
        this, tr("New %1").arg(section->noun),
        tr("Name of the new %1:").arg(section->noun), QLineEdit::Normal,
        QString(), &ok).trimmed();
    if (!ok || name.isEmpty()) return;
    QString why;
    if (!addEntry(&document_->doc, *section, name, &why)) {
        QMessageBox::warning(this, tr("Not added"),
                             tr("\"%1\" was not added: %2.").arg(name, why));
        return;
    }
    filter_->clear();
    fillList();
    selectEntry(name);
    emit changed();
}

void EntryPage::renameEntry() {
    const SectionSpec* section = currentSection();
    const QString current = currentEntry();
    if (!section || current.isEmpty()) return;
    bool ok = false;
    const QString name = QInputDialog::getText(
        this, tr("Rename %1").arg(section->noun),
        tr("New name for \"%1\":").arg(current), QLineEdit::Normal, current,
        &ok).trimmed();
    if (!ok || name.isEmpty() || name == current) return;
    QString why;
    if (!validKey(name, &why)) {
        QMessageBox::warning(this, tr("Not renamed"), why + QLatin1Char('.'));
        return;
    }
    if (section->lowerCaseNames && name != name.toLower()) {
        QMessageBox::warning(this, tr("Not renamed"),
                             tr("The name must be in small letters."));
        return;
    }
    QList<YamlNodePtr>* entries = sectionEntries(&document_->doc, *section);
    if (!entries) return;
    for (const YamlNodePtr& node : *entries) {
        if (node->key != current
            && node->key.compare(name, Qt::CaseInsensitive) == 0) {
            QMessageBox::warning(this, tr("Not renamed"),
                tr("There is already a %1 named \"%2\".").arg(section->noun, node->key));
            return;
        }
    }
    const YamlNodePtr entry = findEntry(&document_->doc, *section, current);
    if (!entry || !renameNode(entry, name)) return;
    fillList();
    selectEntry(name);
    emit changed();
}

void EntryPage::deleteEntry() {
    const SectionSpec* section = currentSection();
    const QString current = currentEntry();
    if (!section || current.isEmpty()) return;
    if (QMessageBox::question(this, tr("Delete %1").arg(section->noun),
            tr("Delete \"%1\"? It is only removed from the file when you save.")
                .arg(current)) != QMessageBox::Yes)
        return;
    if (!removeEntry(&document_->doc, *section, current)) return;
    fillList();
    emit changed();
}

// --------------------------------------------------------------- EditorWindow

EditorWindow::EditorWindow(const QString& dataDirectory,
                           const QString& backupDirectory, QWidget* parent,
                           const QString& applicationDirectory)
    : QMainWindow(parent), dataDirectory_(dataDirectory),
      backupDirectory_(backupDirectory) {
    setWindowTitle(tr("GrayDR Data Editor"));
    specs_ = allFileSpecs();
    tabs_ = new QTabWidget(this);
    tabs_->setObjectName(QStringLiteral("dataTabs"));
    // Bold through the font, so the tabs are sized for the bold text.
    QFont tabFont = tabs_->tabBar()->font();
    tabFont.setBold(true);
    tabs_->tabBar()->setFont(tabFont);
    setCentralWidget(tabs_);

    setStyleSheet(editorStyleSheet());
    // Nothing is written to a file until Save is pressed. The button is
    // always there and turns yellow while something is waiting (Brachius
    // 2026-10-05: a small greyed toolbar word read as "no save button").
    QToolBar* bar = addToolBar(tr("File"));
    bar->setMovable(false);
    saveButton_ = new QPushButton(bar);
    saveButton_->setObjectName(QStringLiteral("saveButton"));
    saveButton_->setMinimumSize(210, 40);
    saveButton_->setToolTip(tr("Check and save every changed file (Ctrl+S)."));
    bar->addWidget(saveButton_);
    unsaved_ = new QLabel(bar);
    unsaved_->setObjectName(QStringLiteral("unsavedNote"));
    bar->addWidget(unsaved_);
    QWidget* gap = new QWidget(bar);
    gap->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    bar->addWidget(gap);
    QPushButton* reload = new QPushButton(tr("Reload from disk"), bar);
    reload->setToolTip(tr("Read the files again, dropping changes not saved (F5)."));
    bar->addWidget(reload);
    saveAction_ = new QAction(this);
    saveAction_->setShortcut(QKeySequence::Save);
    addAction(saveAction_);
    QAction* reloadAction = new QAction(this);
    reloadAction->setShortcut(QKeySequence(Qt::Key_F5));
    addAction(reloadAction);
    connect(saveButton_, &QPushButton::clicked, this, [this]() { saveAll(); });
    connect(saveAction_, &QAction::triggered, this, [this]() { saveAll(); });
    connect(reload, &QPushButton::clicked, this, [this]() { reloadAll(); });
    connect(reloadAction, &QAction::triggered, this, [this]() { reloadAll(); });
    qApp->installEventFilter(this);

    status_ = new QLabel(this);
    statusBar()->addWidget(status_, 1);

    const QDir directory(dataDirectory);
    for (const FileSpec& spec : specs_) {
        EditorDocument* document = new EditorDocument();
        document->load(directory.filePath(spec.fileName));
        documents_ << document;
        EntryPage* page = new EntryPage(spec, document, tabs_);
        pages_ << page;
        tabs_->addTab(page, spec.title);
        connect(page, &EntryPage::changed, this, [this]() { updateState(); });
    }
    // The Map tab (Brachius 2026-10-10): the map files are JSON and the page
    // reads the package's travel map, so it is its own kind of page.
    mapPage_ = new MapPage(locateMapPaths(applicationDirectory, dataDirectory),
                           backupDirectory_, tabs_);
    tabs_->addTab(mapPage_, tr("Map"));
    connect(mapPage_, &MapPage::changed, this, [this]() { updateState(); });
    connect(mapPage_, &MapPage::saveRequested, this, [this]() { saveAll(); });
    resize(1200, 780);
    updateState();
}

EditorWindow::~EditorWindow() { qDeleteAll(documents_); }

// index == pageCount() is the Map tab.
void EditorWindow::showPage(int index) { tabs_->setCurrentIndex(index); }

bool EditorWindow::anyModified() const {
    for (const EditorDocument* document : documents_) {
        if (document->modified()) return true;
    }
    return mapPage_ && mapPage_->modified();
}

bool EditorWindow::eventFilter(QObject* watched, QEvent* event) {
    if (event->type() != QEvent::Wheel)
        return QMainWindow::eventFilter(watched, event);
    QWidget* widget = qobject_cast<QWidget*>(watched);
    // An opened dropdown and the dialogs are their own windows: untouched.
    if (!widget || widget->window() != this) return false;
    QScrollArea* pageScroll = nullptr;
    for (QWidget* at = widget; at; at = at->parentWidget()) {
        if (at->objectName() == QLatin1String("entryList")) return false;
        if (QScrollArea* scroll = qobject_cast<QScrollArea*>(at)) {
            pageScroll = scroll;
            break;
        }
    }
    if (pageScroll) {
        QScrollBar* bar = pageScroll->verticalScrollBar();
        const int notch = static_cast<QWheelEvent*>(event)->angleDelta().y();
        bar->setValue(bar->value() - notch * 3 * bar->singleStep() / 120);
    }
    return true;  // never handed to the control under the pointer
}

void EditorWindow::updateState() {
    bool any = false;
    QStringList waiting;
    for (int i = 0; i < documents_.size(); ++i) {
        const bool modified = documents_.at(i)->modified();
        any = any || modified;
        if (modified) waiting << specs_.at(i).title;
        tabs_->setTabText(i, specs_.at(i).title
                             + (modified ? QStringLiteral(" *") : QString()));
    }
    if (mapPage_) {
        const bool modified = mapPage_->modified();
        any = any || modified;
        if (modified) waiting << tr("Map");
        tabs_->setTabText(documents_.size(),
                          tr("Map") + (modified ? QStringLiteral(" *") : QString()));
    }
    saveAction_->setEnabled(any);
    saveButton_->setEnabled(any);
    saveButton_->setText(any ? tr("SAVE CHANGES") : tr("Save (nothing changed)"));
    saveButton_->setStyleSheet(any
        ? QStringLiteral("QPushButton { background: #ffe600; color: #000000;"
                         " border: 2px solid #ffffff; font-size: 12pt; font-weight: bold; }"
                         "QPushButton:hover { background: #fff36b; }")
        : QStringLiteral("QPushButton { background: #1c1c1c; color: #9a9a9a;"
                         " border: 1px solid #555555; font-size: 12pt; font-weight: bold; }"));
    unsaved_->setText(any
        ? tr("  NOT SAVED YET: %1. Nothing is written until you press Save.")
              .arg(waiting.join(QStringLiteral(", ")))
        : tr("  Changes are written to the files only when you press Save."));
    unsaved_->setStyleSheet(any
        ? QStringLiteral("color: #ffe600; font-weight: bold; font-size: 11pt;")
        : QStringLiteral("color: #c8c8c8;"));
    if (any) {
        status_->setText(tr("Changes not saved yet (tabs marked *). Save with Ctrl+S."));
    } else if (status_->text().isEmpty()
               || status_->text().startsWith(tr("Changes not saved"))) {
        status_->setText(tr("Editing %1. Scripts read these files the next time they start.")
                         .arg(QDir::toNativeSeparators(dataDirectory_)));
    }
}

bool EditorWindow::saveAll() {
    lastMessages_.clear();
    QStringList blocking, warnings;
    for (int i = 0; i < documents_.size(); ++i) {
        if (!documents_.at(i)->modified()) continue;
        for (const Problem& problem : validate(specs_.at(i), *documents_.at(i)))
            (problem.blocking ? blocking : warnings) << problem.text;
    }
    if (!blocking.isEmpty()) {
        lastMessages_ = blocking;
        if (!quiet_)
            QMessageBox::warning(this, tr("Not saved"),
                tr("Nothing was saved. These need fixing first:\n%1")
                    .arg(bulletList(blocking)));
        return false;
    }
    if (!warnings.isEmpty()) {
        lastMessages_ = warnings;
        if (!quiet_ && QMessageBox::question(this, tr("Save anyway?"),
                tr("These will work but may not be what you want:\n%1\n\nSave anyway?")
                    .arg(bulletList(warnings))) != QMessageBox::Yes)
            return false;
    }

    bool allOk = true;
    QStringList saved;
    for (int i = 0; i < documents_.size(); ++i) {
        EditorDocument* document = documents_.at(i);
        if (!document->modified()) continue;
        SaveOptions options;
        options.backupDirectory = backupDirectory_;
        options.allowWithoutBackup = backupDirectory_.isEmpty();
        SaveOutcome outcome = saveDocument(document, options);
        if (!outcome.ok && outcome.backupFailed && !quiet_
            && QMessageBox::question(this, tr("No backup"),
                   tr("%1\n\nSave %2 without a backup copy?")
                       .arg(outcome.error, specs_.at(i).fileName))
                   == QMessageBox::Yes) {
            options.allowWithoutBackup = true;
            outcome = saveDocument(document, options);
        }
        if (!outcome.ok) {
            allOk = false;
            const QString message = tr("%1 was not saved: %2")
                .arg(specs_.at(i).fileName, outcome.error);
            lastMessages_ << message;
            if (!quiet_) QMessageBox::critical(this, tr("Not saved"), message);
            continue;
        }
        saved << specs_.at(i).title;
        pages_.at(i)->reload();
    }
    if (mapPage_ && mapPage_->modified()) {
        SaveOptions options;
        options.backupDirectory = backupDirectory_;
        options.allowWithoutBackup = backupDirectory_.isEmpty();
        SaveOutcome outcome = mapPage_->save(options);
        if (!outcome.ok && outcome.backupFailed && !quiet_
            && QMessageBox::question(this, tr("No backup"),
                   tr("%1\n\nSave the map files without a backup copy?").arg(outcome.error))
                   == QMessageBox::Yes) {
            options.allowWithoutBackup = true;
            outcome = mapPage_->save(options);
        }
        if (!outcome.ok) {
            allOk = false;
            const QString message = tr("The map files were not saved: %1").arg(outcome.error);
            lastMessages_ << message;
            if (!quiet_) QMessageBox::critical(this, tr("Not saved"), message);
        } else {
            saved << tr("Map");
        }
    }
    if (!saved.isEmpty() && backupDirectory_.isEmpty())
        status_->setText(tr("Saved %1. Scripts pick it up the next time they start.")
                         .arg(saved.join(QStringLiteral(", "))));
    else if (!saved.isEmpty())
        status_->setText(tr("Saved %1. Scripts pick it up the next time they start. "
                            "Backups are in %2.")
                         .arg(saved.join(QStringLiteral(", ")),
                              QDir::toNativeSeparators(backupDirectory_)));
    updateState();
    return allOk;
}

void EditorWindow::reloadAll() {
    if (anyModified() && !quiet_
        && QMessageBox::question(this, tr("Reload"),
               tr("Drop the changes that are not saved and read the files again?"))
               != QMessageBox::Yes)
        return;
    for (int i = 0; i < documents_.size(); ++i) {
        documents_.at(i)->load(documents_.at(i)->path);
        pages_.at(i)->reload();
    }
    if (mapPage_) mapPage_->reload();
    status_->clear();
    updateState();
}

void EditorWindow::closeEvent(QCloseEvent* event) {
    if (!anyModified() || quiet_) {
        event->accept();
        return;
    }
    const QMessageBox::StandardButton answer = QMessageBox::question(
        this, tr("Unsaved changes"),
        tr("Some changes are not saved. Save them before closing?"),
        QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel);
    if (answer == QMessageBox::Cancel) {
        event->ignore();
    } else if (answer == QMessageBox::Save) {
        if (saveAll()) event->accept();
        else event->ignore();
    } else {
        event->accept();
    }
}

} // namespace DataEditor
