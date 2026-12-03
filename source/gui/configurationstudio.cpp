#include "configurationstudio.h"

#include "gearrules.h"
#include "observedguildstore.h"
#include "reorderlistwidget.h"
#include "schemavalueeditor.h"
#include "studiolayoutstore.h"

#include <QAbstractButton>
#include <QAbstractItemModel>
#include <QAbstractItemView>
#include <QApplication>
#include <QCloseEvent>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QDoubleValidator>
#include <QEvent>
#include <QFileDialog>
#include <QFont>
#include <QGridLayout>
#include <QHelpEvent>
#include <QGroupBox>
#include <QInputDialog>
#include <QHBoxLayout>
#include <QIntValidator>
#include <QJsonArray>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QLocale>
#include <QMenu>
#include <QMessageBox>
#include <QPalette>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRadioButton>
#include <QScrollArea>
#include <QSet>
#include <QSplitter>
#include <QStackedWidget>
#include <QToolButton>
#include <QToolTip>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <QDateTime>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QTextStream>

#include <algorithm>
#include <limits>
#include <utility>

namespace {
// Search text for a setting: its id, label, help, every dropdown option,
// and EVERY label, key, help line, and option inside its nested value
// schema (user 2026-09-14: "literally everything needs to be searchable"
// after "stop" failed to find the per-hunt "Stop on" lists inside Hunting
// info while "zone" found them only because the parent help text happened
// to say "zone(s)").
void appendSchemaSearchText(const QJsonObject &schema, QStringList &terms,
                            int depth = 0) {
    if (schema.isEmpty() || depth > 12) return;
    for (const char *key : {"label", "help", "presentation_group"}) {
        const QString text = schema.value(QLatin1String(key)).toString();
        if (!text.isEmpty()) terms << text;
    }
    for (const QJsonValue &choice
            : schema.value(QStringLiteral("choices")).toArray()) {
        if (choice.isObject()) {
            const QJsonObject object = choice.toObject();
            terms << object.value(QStringLiteral("label")).toString()
                  << object.value(QStringLiteral("value")).toVariant().toString();
        } else {
            terms << choice.toVariant().toString();
        }
    }
    const QJsonObject properties =
        schema.value(QStringLiteral("properties")).toObject();
    for (auto it = properties.begin(); it != properties.end(); ++it) {
        terms << it.key();
        appendSchemaSearchText(it.value().toObject(), terms, depth + 1);
    }
    for (const char *key : {"items", "values", "additional_properties"})
        appendSchemaSearchText(schema.value(QLatin1String(key)).toObject(),
                               terms, depth + 1);
}

QString fieldSearchText(const GrayEngine::ConfigurationFieldSchema &field) {
    QStringList terms;
    terms << field.id << field.label << field.helpText;
    for (const GrayEngine::ConfigurationChoice &choice : field.choices)
        terms << choice.value << choice.label;
    appendSchemaSearchText(field.valueSchema, terms);
    terms.removeAll(QString());
    return terms.join(QLatin1Char(' ')).toLower();
}

// Search text for a purpose-built page (Gear, Master Train): every label,
// button, box title, check box, dropdown option, table header, and tooltip
// it shows, so the section list matches on anything a person can read there.
QString widgetSearchText(QWidget *root) {
    if (!root) return QString();
    QStringList terms;
    auto addText = [&terms](const QString &text) {
        const QString trimmed = text.trimmed();
        if (!trimmed.isEmpty()) terms << trimmed;
    };
    QList<QWidget*> widgets = root->findChildren<QWidget*>();
    widgets.prepend(root);
    for (QWidget *widget : widgets) {
        addText(widget->toolTip());
        addText(widget->whatsThis());
        if (auto *label = qobject_cast<QLabel*>(widget)) addText(label->text());
        else if (auto *box = qobject_cast<QGroupBox*>(widget)) addText(box->title());
        else if (auto *button = qobject_cast<QAbstractButton*>(widget)) addText(button->text());
        else if (auto *combo = qobject_cast<QComboBox*>(widget)) {
            for (int index = 0; index < combo->count(); ++index)
                addText(combo->itemText(index));
        } else if (auto *line = qobject_cast<QLineEdit*>(widget)) {
            addText(line->placeholderText());
        } else if (auto *view = qobject_cast<QAbstractItemView*>(widget)) {
            if (QAbstractItemModel *model = view->model()) {
                for (int column = 0; column < model->columnCount(); ++column)
                    addText(model->headerData(column, Qt::Horizontal).toString());
                for (int row = 0; row < model->rowCount(); ++row)
                    addText(model->headerData(row, Qt::Vertical).toString());
            }
        }
    }
    return terms.join(QLatin1Char(' ')).toLower();
}

QPair<int, QString> craftingPresentationGroup(
        const GrayEngine::ConfigurationFieldSchema &field) {
    if (field.sectionId != QStringLiteral("crafting")) return {0, QString()};
    const QString id = field.id.toLower();
    if (id.contains(QStringLiteral("belt")))
        return {10, QObject::tr("Crafting Belts")};
    if (id.startsWith(QStringLiteral("workorders.")))
        return {70, QObject::tr("Workorder Settings")};
    if (id.contains(QStringLiteral("forge"))
            || id.contains(QStringLiteral("forging"))
            || id.contains(QStringLiteral("smith")))
        return {40, QObject::tr("Forging Settings")};
    if (id.contains(QStringLiteral("sew"))
            || id.contains(QStringLiteral("outfitting"))
            || id.contains(QStringLiteral("tailor")))
        return {30, QObject::tr("Outfitting Settings")};
    if (id.contains(QStringLiteral("shape"))
            || id.contains(QStringLiteral("carv")))
        return {50, QObject::tr("Shaping Settings")};
    if (id.contains(QStringLiteral("engineering")))
        return {60, QObject::tr("Engineering Settings")};
    if (id.startsWith(QStringLiteral("crafting.")))
        return {20, QObject::tr("Shared Crafting Settings")};
    return {80, QObject::tr("Other Crafting Settings")};
}
}

ConfigurationStudio::ConfigurationStudio(
        GrayEngine::ConfigurationService* service, QString characterId,
        QWidget* parent, YamlConfirmation yamlConfirmation,
        UnsavedPrompt unsavedPrompt)
    : QWidget(parent), service_(service),
      characterId_(std::move(characterId)),
      yamlConfirmation_(std::move(yamlConfirmation)),
      unsavedPrompt_(std::move(unsavedPrompt)) {
    setObjectName(QStringLiteral("configurationStudio"));
    applyHighContrastPalette();

    QVBoxLayout* root = new QVBoxLayout(this);
    root->setContentsMargins(14, 14, 14, 14);
    root->setSpacing(10);

    QHBoxLayout* titleRow = new QHBoxLayout;
    QLabel* heading = new QLabel(tr("Configuration Studio"), this);
    heading->setObjectName(QStringLiteral("configurationHeading"));
    QFont headingFont = heading->font();
    headingFont.setBold(true);
    headingFont.setPointSize(headingFont.pointSize() + 2);
    heading->setFont(headingFont);
    titleRow->addWidget(heading);
    titleRow->addStretch(1);
    scopeLabel_ = new QLabel(tr("Character:"), this);
    scopeLabel_->setObjectName(QStringLiteral("configurationScopeLabel"));
    titleRow->addWidget(scopeLabel_);
    characterSelector_ = new QComboBox(this);
    characterSelector_->setObjectName(QStringLiteral("configurationCharacter"));
    characterSelector_->setMinimumWidth(160);
    characterSelector_->setToolTip(tr(
        "Choose which character's settings are being viewed and edited."));
    titleRow->addWidget(characterSelector_);
    // Named hunts (2026-09-08): pick the character's own settings or one
    // of its hunts; every character page then edits that hunt's layer.
    huntLabel_ = new QLabel(tr("Hunt:"), this);
    huntLabel_->setObjectName(QStringLiteral("configurationHuntLabel"));
    titleRow->addWidget(huntLabel_);
    huntSelector_ = new QComboBox(this);
    huntSelector_->setObjectName(QStringLiteral("configurationHunt"));
    huntSelector_->setMinimumWidth(160);
    huntSelector_->setToolTip(tr(
        "Main hunt = this character's own settings. Choose a named hunt to "
        "give it different values for any setting; anything you do not "
        "change comes from the character. master-train runs a named hunt "
        "with the step 'hunt <name>'."));
    titleRow->addWidget(huntSelector_);
    addHunt_ = new QPushButton(tr("Add hunt..."), this);
    addHunt_->setObjectName(QStringLiteral("configurationHuntAdd"));
    addHunt_->setToolTip(tr(
        "Create a named hunt for this character. It starts as a copy of "
        "the main hunt's combat settings as they are now, and is on its own "
        "from then on: changing the main hunt does not change it."));
    titleRow->addWidget(addHunt_);
    renameHunt_ = new QPushButton(tr("Rename..."), this);
    renameHunt_->setObjectName(QStringLiteral("configurationHuntRename"));
    renameHunt_->setToolTip(tr(
        "Rename the selected hunt. Update any master-train step that names it."));
    titleRow->addWidget(renameHunt_);
    removeHunt_ = new QPushButton(tr("Remove"), this);
    removeHunt_->setObjectName(QStringLiteral("configurationHuntRemove"));
    removeHunt_->setToolTip(tr(
        "Delete the selected hunt and every value set for it."));
    titleRow->addWidget(removeHunt_);
    guildSelectorLabel_ = new QLabel(tr("Guild:"), this);
    guildSelectorLabel_->setObjectName(
        QStringLiteral("configurationGuildLabel"));
    guildSelectorLabel_->setVisible(false);
    titleRow->addWidget(guildSelectorLabel_);
    guildSelector_ = new QComboBox(this);
    guildSelector_->setObjectName(QStringLiteral("configurationGuild"));
    guildSelector_->setMinimumWidth(130);
    guildSelector_->setToolTip(tr(
        "This character's guild. Detected automatically during play; set "
        "it here when no session has detected it yet. Guild-specific "
        "settings cannot be configured until the guild is known."));
    guildSelector_->addItem(tr("Select guild..."));
    guildSelector_->addItems(ObservedGuildStore::knownGuilds());
    guildSelector_->setVisible(false);
    connect(guildSelector_, &QComboBox::currentTextChanged,
            this, &ConfigurationStudio::guildChosen);
    titleRow->addWidget(guildSelector_);
    root->addLayout(titleRow);

    QHBoxLayout* body = new QHBoxLayout;
    QVBoxLayout* navigation = new QVBoxLayout;
    search_ = new QLineEdit(this);
    search_->setObjectName(QStringLiteral("configurationSearch"));
    search_->setPlaceholderText(tr("Search settings..."));
    search_->setClearButtonEnabled(true);
    search_->setToolTip(tr(
        "Filter sections by setting name, description, or dotted setting id."));
    // Brachius 2026-10-04: a search looks at every field, only the fields on
    // the pages, or only the hidden ones. "Hidden only" with an empty
    // search box lists everything that is hidden.
    searchScope_ = new QComboBox(this);
    searchScope_->setObjectName(QStringLiteral("configurationSearchScope"));
    searchScope_->addItem(tr("Search: all fields"), SearchAllFields);
    searchScope_->addItem(tr("Search: shown only"), SearchShownOnly);
    searchScope_->addItem(tr("Search: hidden only"), SearchHiddenOnly);
    // Shown only by default (Brachius 2026-10-06): a search should not drag
    // hidden fields back onto the pages unless asked.
    searchScope_->setCurrentIndex(searchScope_->findData(SearchShownOnly));
    searchScope_->setToolTip(tr(
        "Which fields a search looks at. Hidden only, with nothing typed, lists every hidden field."));
    sections_ = new QListWidget(this);
    sections_->setObjectName(QStringLiteral("configurationSections"));
    sections_->setMinimumWidth(190);
    sections_->setToolTip(tr(
        "Choose a settings category. Guild-specific categories and fields are shown only for applicable characters."));
    pages_ = new QStackedWidget(this);
    pages_->setObjectName(QStringLiteral("configurationPages"));
    navigation->addWidget(search_);
    navigation->addWidget(searchScope_);
    navigation->addWidget(sections_, 1);
    body->addLayout(navigation);
    body->addWidget(pages_, 1);
    guildPrompt_ = new QLabel(this);
    guildPrompt_->setObjectName(QStringLiteral("configurationGuildPrompt"));
    guildPrompt_->setWordWrap(true);
    guildPrompt_->setAlignment(Qt::AlignCenter);
    guildPrompt_->setVisible(false);
    body->addWidget(guildPrompt_, 1);
    root->addLayout(body, 1);

    validation_ = new QLabel(this);
    validation_->setObjectName(QStringLiteral("configurationValidation"));
    validation_->setWordWrap(true);
    root->addWidget(validation_);

    QHBoxLayout* actions = new QHBoxLayout;
    overwriteYaml_ = new QPushButton(tr("Overwrite settings from YAML"), this);
    overwriteYaml_->setObjectName(QStringLiteral("configurationReload"));
    overwriteYaml_->setToolTip(tr(
        "Re-read the entire engine.yaml file. This affects every Global and "
        "Character section, not only the visible page or field."));
    save_ = new QPushButton(tr("Save Changes"), this);
    save_->setObjectName(QStringLiteral("configurationSave"));
    save_->setToolTip(tr(
        "Validate and save every pending Configuration Studio change to engine.yaml."));
    actions->addWidget(overwriteYaml_);
    actions->addWidget(new QLabel(
        tr("Applies to all sections and all characters."), this));
    actions->addStretch(1);
    actions->addWidget(save_);
    root->addLayout(actions);

    connect(sections_, &QListWidget::currentRowChanged, this,
            [this](int row) { showSectionPage(sections_->item(row)); });
    // Brachius 2026-09-28: after a rebuild while the window is open, the
    // highlighted row and the shown page can disagree, and a click on the
    // already-highlighted row fires no currentRowChanged. Every click
    // shows the row's page, whether or not the highlight moved.
    connect(sections_, &QListWidget::itemClicked, this,
            [this](QListWidgetItem* item) { showSectionPage(item); });
    connect(search_, &QLineEdit::textChanged,
            this, &ConfigurationStudio::filterSections);
    connect(searchScope_, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, [this](int) { filterSections(search_->text()); });
    connect(characterSelector_, &QComboBox::currentTextChanged, this,
            [this](const QString& id) {
        if (!loading_ && !id.isEmpty() && id != characterId_)
            changeCharacter(id);
    });
    connect(huntSelector_, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, [this](int index) {
        if (loading_ || index < 0) return;
        const QString hunt = huntSelector_->itemData(index).toString();
        if (hunt != huntId_) changeHunt(hunt);
    });
    connect(addHunt_, &QPushButton::clicked, this, &ConfigurationStudio::addHunt);
    connect(renameHunt_, &QPushButton::clicked,
            this, &ConfigurationStudio::renameHunt);
    connect(removeHunt_, &QPushButton::clicked,
            this, &ConfigurationStudio::removeHunt);
    connect(overwriteYaml_, &QPushButton::clicked,
            this, &ConfigurationStudio::overwriteFromYaml);
    connect(save_, &QPushButton::clicked, this,
            [this]() { saveWithCheck(); });
    save_->setEnabled(false);
    qApp->installEventFilter(this);
}

void ConfigurationStudio::applyHighContrastPalette() {
    QPalette palette;
    palette.setColor(QPalette::Window, QColor(QStringLiteral("#101722")));
    palette.setColor(QPalette::WindowText, QColor(QStringLiteral("#F1F5FA")));
    palette.setColor(QPalette::Base, QColor(QStringLiteral("#0B111A")));
    palette.setColor(QPalette::AlternateBase, QColor(QStringLiteral("#182536")));
    palette.setColor(QPalette::Text, QColor(QStringLiteral("#F1F5FA")));
    palette.setColor(QPalette::Button, QColor(QStringLiteral("#1B2A3C")));
    palette.setColor(QPalette::ButtonText, QColor(QStringLiteral("#F1F5FA")));
    palette.setColor(QPalette::BrightText, Qt::white);
    palette.setColor(QPalette::Light, QColor(QStringLiteral("#607C99")));
    palette.setColor(QPalette::Midlight, QColor(QStringLiteral("#405A73")));
    palette.setColor(QPalette::Mid, QColor(QStringLiteral("#2B3E52")));
    palette.setColor(QPalette::Dark, QColor(QStringLiteral("#07101A")));
    palette.setColor(QPalette::Shadow, QColor(QStringLiteral("#02060A")));
    palette.setColor(QPalette::Highlight, QColor(QStringLiteral("#2E6EA6")));
    palette.setColor(QPalette::HighlightedText, Qt::white);
    palette.setColor(QPalette::Link, QColor(QStringLiteral("#75C7FF")));
    palette.setColor(QPalette::LinkVisited, QColor(QStringLiteral("#C7A7FF")));
    palette.setColor(QPalette::ToolTipBase, QColor(QStringLiteral("#182536")));
    palette.setColor(QPalette::ToolTipText, Qt::white);
    palette.setColor(QPalette::Disabled, QPalette::WindowText,
                     QColor(QStringLiteral("#AAB5C2")));
    palette.setColor(QPalette::Disabled, QPalette::Text,
                     QColor(QStringLiteral("#AAB5C2")));
    palette.setColor(QPalette::Disabled, QPalette::ButtonText,
                     QColor(QStringLiteral("#AAB5C2")));
    setPalette(palette);
    setAutoFillBackground(true);
    setStyleSheet(QStringLiteral(
        "QWidget#configurationStudio,"
        "QWidget#configurationStudio QWidget {"
        "  background-color: #101722;"
        "  color: #F1F5FA;"
        "}"
        "QWidget#configurationStudio QLabel {"
        "  background-color: transparent;"
        "  color: #F1F5FA;"
        "}"
        "QWidget#configurationStudio QLabel#configurationHeading {"
        "  color: #FFFFFF;"
        "}"
        "QWidget#configurationStudio QLabel#configurationValidation {"
        "  color: #FFD27A;"
        "}"
        "QWidget#configurationStudio QGroupBox {"
        "  background-color: #131E2C;"
        "  color: #FFFFFF;"
        "  border: 1px solid #607C99;"
        "  border-radius: 3px;"
        "  margin-top: 10px;"
        "  padding-top: 9px;"
        "}"
        "QWidget#configurationStudio QGroupBox::title {"
        "  subcontrol-origin: margin;"
        "  left: 8px;"
        "  padding: 0 4px;"
        "  color: #FFFFFF;"
        "  background-color: #131E2C;"
        "}"
        "QWidget#configurationStudio QLineEdit,"
        "QWidget#configurationStudio QComboBox,"
        "QWidget#configurationStudio QListWidget,"
        "QWidget#configurationStudio QTableWidget,"
        "QWidget#configurationStudio QAbstractItemView {"
        "  background-color: #080E16;"
        "  alternate-background-color: #142235;"
        "  color: #F7FBFF;"
        "  selection-background-color: #2E6EA6;"
        "  selection-color: #FFFFFF;"
        "  border: 1px solid #7891AA;"
        "  padding: 3px;"
        "}"
        "QWidget#configurationStudio QLineEdit:disabled,"
        "QWidget#configurationStudio QComboBox:disabled,"
        "QWidget#configurationStudio QAbstractItemView:disabled {"
        "  background-color: #151F2B;"
        "  color: #AAB5C2;"
        "  border-color: #4C5D70;"
        "}"
        "QWidget#configurationStudio QComboBox::drop-down {"
        "  background-color: #22364B;"
        "  border-left: 1px solid #7891AA;"
        "  width: 22px;"
        "}"
        "QWidget#configurationStudio QCheckBox {"
        "  spacing: 7px;"
        "  background-color: transparent;"
        "  color: #F7FBFF;"
        "}"
        "QWidget#configurationStudio QCheckBox::indicator {"
        "  width: 15px;"
        "  height: 15px;"
        "  border: 2px solid #A9C4DD;"
        "  border-radius: 3px;"
        "  background-color: #080E16;"
        "}"
        "QWidget#configurationStudio QCheckBox::indicator:hover {"
        "  border-color: #FFFFFF;"
        "}"
        "QWidget#configurationStudio QCheckBox::indicator:checked {"
        "  background-color: #65C7FF;"
        "  border-color: #DDF5FF;"
        "}"
        "QWidget#configurationStudio QCheckBox::indicator:disabled {"
        "  background-color: #263544;"
        "  border-color: #617386;"
        "}"
        "QWidget#configurationStudio QListWidget::item {"
        "  color: #F1F5FA;"
        "  padding: 3px 5px;"
        "}"
        "QWidget#configurationStudio QListWidget::item:selected {"
        "  background-color: #2E6EA6;"
        "  color: #FFFFFF;"
        "}"
        "QWidget#configurationStudio QListWidget::item:disabled {"
        "  background-color: #1A293B;"
        "  color: #D8E4EF;"
        "  font-weight: 700;"
        "}"
        "QWidget#configurationStudio QHeaderView::section {"
        "  background-color: #1D3045;"
        "  color: #FFFFFF;"
        "  border: 0;"
        "  border-right: 1px solid #607C99;"
        "  border-bottom: 1px solid #607C99;"
        "  padding: 4px;"
        "}"
        "QWidget#configurationStudio QTableCornerButton::section {"
        "  background-color: #1D3045;"
        "  border: 1px solid #607C99;"
        "}"
        "QWidget#configurationStudio QPushButton {"
        "  background-color: #284865;"
        "  color: #FFFFFF;"
        "  border: 1px solid #8BA7C2;"
        "  border-radius: 3px;"
        "  padding: 5px 10px;"
        "  min-height: 18px;"
        "}"
        "QWidget#configurationStudio QPushButton:hover {"
        "  background-color: #35678D;"
        "  border-color: #B7D9F5;"
        "}"
        "QWidget#configurationStudio QPushButton:pressed {"
        "  background-color: #19334A;"
        "}"
        "QWidget#configurationStudio QPushButton:disabled {"
        "  background-color: #172330;"
        "  color: #AAB5C2;"
        "  border-color: #526579;"
        "}"
        "QWidget#configurationStudio QPushButton:focus,"
        "QWidget#configurationStudio QLineEdit:focus,"
        "QWidget#configurationStudio QComboBox:focus,"
        "QWidget#configurationStudio QListWidget:focus,"
        "QWidget#configurationStudio QTableWidget:focus {"
        "  border: 2px solid #70C5FF;"
        "}"
        "QWidget#configurationStudio QScrollArea {"
        "  background-color: #101722;"
        "  border: 0;"
        "}"
        "QWidget#configurationStudio QToolTip {"
        "  background-color: #182536;"
        "  color: #FFFFFF;"
        "  border: 1px solid #8BA7C2;"
        "  padding: 4px;"
        "}"));
}

void ConfigurationStudio::setGearPageFactory(PageFactory factory) {
    gearPageFactory_ = std::move(factory);
}

void ConfigurationStudio::setMasterTrainPageFactory(PageFactory factory) {
    masterTrainPageFactory_ = std::move(factory);
}

// Studio speed (2026-09-27): every open, save and character switch is
// timed stage by stage before anything is changed ("measure first").
// One line per load/save in studio-timing.log beside engine.yaml.
void ConfigurationStudio::appendTiming(const QString& line) const {
    if (!service_) return;
    const QString path = QFileInfo(service_->documentPath()).dir()
        .filePath(QStringLiteral("studio-timing.log"));
    QFile file(path);
    if (!file.open(QIODevice::Append | QIODevice::Text)) return;
    QTextStream out(&file);
    out << QDateTime::currentDateTime().toString(Qt::ISODate) << ' '
        << line << '\n';
}

bool ConfigurationStudio::load() {
    if (!service_) {
        validation_->setText(tr("Configuration service is unavailable."));
        return false;
    }
    QElapsedTimer total;
    total.start();
    QElapsedTimer stage;
    stage.start();
    // engine.yaml is shared by every character's GrayDR window. Re-read it
    // whenever the Studio loads a scope so this window starts from the
    // on-disk settings instead of the copy read at startup. A failed
    // re-read keeps the retained document and surfaces the error below.
    const auto reloaded = service_->reload();
    const qint64 reloadMs = stage.restart();
    const QString reloadError = reloaded.loaded ? QString() : reloaded.error;
    QString error;
    globalSnapshot_ = service_->snapshot(QStringLiteral("global"), &error);
    if (!error.isEmpty()) {
        validation_->setText(error);
        return false;
    }
    characterSnapshot_ = service_->snapshot(currentCharacterScopeId(), &error);
    if (!error.isEmpty() && !huntId_.isEmpty()) {
        // The hunt vanished (removed elsewhere, or the file was replaced):
        // fall back to the character rather than a dead page.
        huntId_.clear();
        error.clear();
        characterSnapshot_ = service_->snapshot(currentCharacterScopeId(),
                                                &error);
    }
    if (!error.isEmpty()) {
        validation_->setText(error);
        return false;
    }

    const qint64 snapshotMs = stage.restart();
    loading_ = true;
    clearSections();
    const qint64 clearMs = stage.restart();
    refreshCharacters();
    refreshHunts();
    const qint64 listsMs = stage.restart();
    buildSections();
    const qint64 buildMs = stage.restart();
    loading_ = false;
    globalEdits_.clear();
    characterEdits_.clear();
    validation_->setText(reloadError);
    updateActionState();
    filterSections(search_ ? search_->text() : QString());
    // The page always follows the current row after a rebuild (see the
    // itemClicked connection).
    showSectionPage(sections_->currentItem());
    updateOrganizeButtons();
    applyGuildGate();
    const qint64 finishMs = stage.restart();
    appendTiming(QStringLiteral(
        "load|character=%1|reload=%2ms|snapshot=%3ms|clear=%4ms|lists=%5ms|"
        "build=%6ms (scalar=%7ms gear=%8ms master-train=%9ms)|finish=%10ms|"
        "total=%11ms")
        .arg(characterId_).arg(reloadMs).arg(snapshotMs).arg(clearMs)
        .arg(listsMs).arg(buildMs).arg(timingScalarMs_).arg(timingGearMs_)
        .arg(timingMasterTrainMs_).arg(finishMs).arg(total.elapsed()));
    return true;
}

// Standalone-mode guild gating (user requirements 2026-08-23): a guild
// MUST be known before anything can be configured. Live detection fills
// it in normal sessions; standalone falls back to the persisted last
// detection, and when neither exists the user must pick the guild from
// the dropdown before the pages unlock. The choice is remembered as an
// observed guild — it is still never a configuration setting.
void ConfigurationStudio::setGuildSelectionMode(bool enabled) {
    guildSelectionMode_ = enabled;
    if (guildSelector_) guildSelector_->setVisible(enabled);
    if (guildSelectorLabel_) guildSelectorLabel_->setVisible(enabled);
    applyGuildGate();
}

void ConfigurationStudio::applyGuildGate() {
    if (guildPrompt_) guildPrompt_->setVisible(false);
    if (pages_) pages_->setVisible(true);
    if (!guildSelectionMode_) return;
    const QString guild = guildResolver_
        ? guildResolver_(characterId_).trimmed() : QString();
    if (guildSelector_) {
        loading_ = true;
        const int index = guildSelector_->findText(guild, Qt::MatchFixedString);
        guildSelector_->setCurrentIndex(index >= 0 ? index : 0);
        loading_ = false;
    }
    if (!guild.isEmpty()) return;
    // Guild unknown: character-scope pages are replaced by the prompt.
    // Navigation, search, the character selector, and every Global
    // section stay fully usable — the gate must never trap the user on
    // one character or one section (live-caught 2026-08-23).
    const QListWidgetItem* item =
        sections_ ? sections_->currentItem() : nullptr;
    const bool characterScope = item && item->data(Qt::UserRole).isValid()
        && !item->data(Qt::UserRole + 3).toBool();
    if (!characterScope) return;
    if (pages_) pages_->setVisible(false);
    if (guildPrompt_) {
        guildPrompt_->setVisible(true);
        guildPrompt_->setText(tr(
            "%1's guild has not been detected yet. Select the guild in "
            "the dropdown above to configure this character — "
            "guild-specific settings cannot be shown correctly without "
            "it. Global sections remain available.").arg(characterId_));
    }
}

void ConfigurationStudio::guildChosen(const QString& guild) {
    if (loading_ || !guildSelectionMode_) return;
    const QString value = guild.trimmed();
    if (value.isEmpty() || value == tr("Select guild...")) {
        applyGuildGate();
        return;
    }
    ObservedGuildStore::remember(characterId_, value);
    load();
}

bool ConfigurationStudio::eventFilter(QObject* watched, QEvent* event) {
    QWidget* widget = qobject_cast<QWidget*>(watched);
    if (widget && event && event->type() == QEvent::ToolTip
            && isAncestorOf(widget) && !widget->toolTip().trimmed().isEmpty()) {
        QHelpEvent* help = static_cast<QHelpEvent*>(event);
        QToolTip::showText(help->globalPos(), widget->toolTip(), widget);
        event->accept();
        return true;
    }

    QComboBox* combo = qobject_cast<QComboBox*>(watched);
    if (combo && event && event->type() == QEvent::Wheel
            && isAncestorOf(combo)
            && (!combo->view() || !combo->view()->isVisible())) {
        // A closed dropdown is never a wheel target. Forward the wheel to
        // the outer page scroll area even when the combo still has keyboard
        // focus from an earlier click. Only an explicitly opened popup may
        // consume the wheel and change its selection.
        QScrollArea* pageScroll = nullptr;
        for (QWidget* parent = combo->parentWidget(); parent;
             parent = parent->parentWidget()) {
            if (QScrollArea* scroll = qobject_cast<QScrollArea*>(parent))
                pageScroll = scroll;
        }
        if (!pageScroll && pages_ && pages_->currentWidget()) {
            const auto candidates = pages_->currentWidget()
                    ->findChildren<QScrollArea*>();
            for (QScrollArea* candidate : candidates) {
                if (candidate->isVisibleTo(this)
                        && (!pageScroll
                            || candidate->height() > pageScroll->height()))
                    pageScroll = candidate;
            }
        }
        if (pageScroll)
            QApplication::sendEvent(pageScroll->viewport(), event);
        else
            event->ignore();
        return true;
    }
    return QWidget::eventFilter(watched, event);
}

void ConfigurationStudio::refreshCharacters() {
    QStringList ids = service_->characterIds();
    if (!characterId_.isEmpty() && !ids.contains(characterId_, Qt::CaseInsensitive))
        ids.append(characterId_);
    ids.sort(Qt::CaseInsensitive);
    characterSelector_->clear();
    characterSelector_->addItems(ids);
    const int selected = characterSelector_->findText(
        characterId_, Qt::MatchFixedString);
    if (selected >= 0) characterSelector_->setCurrentIndex(selected);
}

QString ConfigurationStudio::currentCharacterScopeId() const {
    if (huntId_.isEmpty())
        return QStringLiteral("character:%1").arg(characterId_);
    return GrayEngine::ConfigurationService::huntScopeId(characterId_, huntId_);
}

void ConfigurationStudio::refreshHunts() {
    if (!huntSelector_) return;
    const bool wasLoading = loading_;
    loading_ = true;
    huntSelector_->clear();
    huntSelector_->addItem(tr("Main hunt (character settings)"), QString());
    const QStringList hunts = service_->huntIds(characterId_);
    for (const QString& hunt : hunts) huntSelector_->addItem(hunt, hunt);
    if (!huntId_.isEmpty() && !hunts.contains(huntId_))
        huntSelector_->addItem(huntId_, huntId_);
    const int selected = huntSelector_->findData(huntId_);
    huntSelector_->setCurrentIndex(selected >= 0 ? selected : 0);
    loading_ = wasLoading;
    if (renameHunt_) renameHunt_->setEnabled(!huntId_.isEmpty());
    if (removeHunt_) removeHunt_->setEnabled(!huntId_.isEmpty());
}

// Shared unsaved-changes gate for scope switches (character, hunt) and
// hunt list edits. True = go ahead (saved or discarded); false = stay.
bool ConfigurationStudio::resolveUnsavedChanges(const QString& question) {
    if (!isDirty()) return true;
    UnsavedDecision decision = UnsavedDecision::Cancel;
    if (unsavedPrompt_) decision = unsavedPrompt_();
    else {
        QMessageBox box(QMessageBox::Question, tr("Unsaved changes"), question,
            QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel,
            this);
        const int answer = box.exec();
        decision = answer == QMessageBox::Save ? UnsavedDecision::Save
                 : answer == QMessageBox::Discard ? UnsavedDecision::Discard
                                                  : UnsavedDecision::Cancel;
    }
    if (decision == UnsavedDecision::Cancel) return false;
    if (decision == UnsavedDecision::Save && !saveEdits()) return false;
    return true;
}

void ConfigurationStudio::changeHunt(const QString& huntId) {
    if (huntId == huntId_) return;
    if (!resolveUnsavedChanges(tr("Save changes before switching hunts?"))) {
        loading_ = true;
        const int current = huntSelector_ ? huntSelector_->findData(huntId_) : -1;
        if (huntSelector_ && current >= 0) huntSelector_->setCurrentIndex(current);
        loading_ = false;
        return;
    }
    huntId_ = huntId;
    load();
}

void ConfigurationStudio::addHunt() {
    if (!resolveUnsavedChanges(tr("Save changes before adding a hunt?"))) return;
    bool accepted = false;
    const QString name = QInputDialog::getText(
        this, tr("Add hunt"),
        tr("Name for the new hunt (letters, digits, '-' and '_'). This is "
           "the name a master-train step uses: hunt <name>."),
        QLineEdit::Normal, QString(), &accepted).trimmed();
    if (!accepted || name.isEmpty()) return;
    QString why;
    if (!GrayEngine::validHuntId(name, &why)) {
        validation_->setText(why);
        return;
    }
    QString error;
    if (!service_->createHunt(characterId_, name, &error)) {
        validation_->setText(error.isEmpty()
            ? tr("The hunt could not be created.") : error);
        return;
    }
    huntId_ = name;
    if (load()) emit configurationChanged();
}

void ConfigurationStudio::renameHunt() {
    if (huntId_.isEmpty()) return;
    if (!resolveUnsavedChanges(tr("Save changes before renaming the hunt?")))
        return;
    bool accepted = false;
    const QString name = QInputDialog::getText(
        this, tr("Rename hunt"),
        tr("New name for hunt '%1'. Master-train steps that say "
           "'hunt %1' must be changed to the new name.").arg(huntId_),
        QLineEdit::Normal, huntId_, &accepted).trimmed();
    if (!accepted || name.isEmpty() || name == huntId_) return;
    QString why;
    if (!GrayEngine::validHuntId(name, &why)) {
        validation_->setText(why);
        return;
    }
    QString error;
    if (!service_->renameHunt(characterId_, huntId_, name, &error)) {
        validation_->setText(error.isEmpty()
            ? tr("The hunt could not be renamed.") : error);
        return;
    }
    huntId_ = name;
    if (load()) emit configurationChanged();
}

void ConfigurationStudio::removeHunt() {
    if (huntId_.isEmpty()) return;
    if (!resolveUnsavedChanges(tr("Save changes before removing the hunt?")))
        return;
    const auto answer = QMessageBox::question(
        this, tr("Remove hunt"),
        tr("Delete hunt '%1' and every value set for it? Master-train steps "
           "that say 'hunt %1' will fail until they are changed.").arg(huntId_),
        QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
    if (answer != QMessageBox::Yes) return;
    QString error;
    if (!service_->removeHunt(characterId_, huntId_, &error)) {
        validation_->setText(error.isEmpty()
            ? tr("The hunt could not be removed.") : error);
        return;
    }
    huntId_.clear();
    if (load()) emit configurationChanged();
}

bool ConfigurationStudio::isDirty() const {
    if (!globalEdits_.isEmpty() || !characterEdits_.isEmpty()) return true;
    for (ConfigurationStudioPage* page : structuredPages_) {
        if (page && page->isDirty()) return true;
    }
    return false;
}

QWidget* ConfigurationStudio::createEditor(
        const Binding& binding, QWidget* parent) {
    const auto& field = binding.field;
    const QVariant local = binding.original.hasLocalOverride
            ? binding.original.localValue : QVariant();
    QWidget* editor = nullptr;
    if (field.type == GrayEngine::ConfigurationFieldType::Structured) {
        SchemaValueEditor *structured = new SchemaValueEditor(parent);
        QJsonObject schema = field.valueSchema;
        if (schema.value(QStringLiteral("help")).toString().trimmed().isEmpty())
            schema.insert(QStringLiteral("help"), field.helpText);
        structured->setSchema(schema);
        // A parked value (box unchecked, value kept) shows as typed, so
        // checking the box again puts it straight back to work.
        structured->setValue(binding.original.hasLocalOverride
                ? binding.original.localValue
                : (binding.original.hasParkedValue
                   ? binding.original.parkedValue
                   : binding.original.effectiveValue));
        structured->setOverrideControl(true,
                                       binding.original.hasLocalOverride);
        connect(structured, &SchemaValueEditor::edited,
                this, &ConfigurationStudio::fieldEdited);
        editor = structured;
    } else if (field.type == GrayEngine::ConfigurationFieldType::Boolean) {
        QComboBox* combo = new QComboBox(parent);
        combo->addItem(QString(), QVariant());
        combo->addItem(tr("Yes"), true);
        combo->addItem(tr("No"), false);
        if (local.isValid()) combo->setCurrentIndex(local.toBool() ? 1 : 2);
        connect(combo, QOverload<int>::of(&QComboBox::currentIndexChanged),
                this, [this](int) { fieldEdited(); });
        editor = combo;
    } else if (field.type == GrayEngine::ConfigurationFieldType::Integer) {
        QLineEdit* line = new QLineEdit(parent);
        line->setValidator(new QIntValidator(
            static_cast<int>(field.minimum), static_cast<int>(field.maximum), line));
        if (local.isValid()) line->setText(local.toString());
        connect(line, &QLineEdit::textChanged,
                this, [this](const QString&) { fieldEdited(); });
        editor = line;
    } else if (field.type == GrayEngine::ConfigurationFieldType::Number) {
        QLineEdit* line = new QLineEdit(parent);
        const QJsonValue minimum = field.valueSchema.value(
            QStringLiteral("minimum"));
        const QJsonValue maximum = field.valueSchema.value(
            QStringLiteral("maximum"));
        const bool schemaBacked = !field.valueSchema.isEmpty();
        const double lower = minimum.isDouble()
            ? minimum.toDouble()
            : (schemaBacked ? std::numeric_limits<double>::lowest()
                            : static_cast<double>(field.minimum));
        const double upper = maximum.isDouble()
            ? maximum.toDouble()
            : (schemaBacked ? std::numeric_limits<double>::max()
                            : static_cast<double>(field.maximum));
        QDoubleValidator* validator = new QDoubleValidator(
            lower, upper, 15, line);
        validator->setNotation(QDoubleValidator::StandardNotation);
        validator->setLocale(QLocale::c());
        line->setValidator(validator);
        if (local.isValid()) line->setText(local.toString());
        connect(line, &QLineEdit::textChanged,
                this, [this](const QString&) { fieldEdited(); });
        editor = line;
    } else if (field.type == GrayEngine::ConfigurationFieldType::Choice) {
        QComboBox* combo = new QComboBox(parent);
        combo->addItem(QString(), QVariant());
        for (const auto& choice : field.choices)
            combo->addItem(choice.label, choice.value);
        if (local.isValid()) {
            const int selected = combo->findData(local);
            if (selected >= 0) combo->setCurrentIndex(selected);
        }
        connect(combo, QOverload<int>::of(&QComboBox::currentIndexChanged),
                this, [this](int) { fieldEdited(); });
        editor = combo;
    } else if (field.id == QStringLiteral("logging.directory")) {
        QWidget* pathEditor = new QWidget(parent);
        QHBoxLayout* pathLayout = new QHBoxLayout(pathEditor);
        pathLayout->setContentsMargins(0, 0, 0, 0);
        QLineEdit* line = new QLineEdit(local.toString(), pathEditor);
        line->setObjectName(QStringLiteral("loggingDirectoryText"));
        QPushButton* browse = new QPushButton(tr("Browse..."), pathEditor);
        browse->setObjectName(QStringLiteral("loggingDirectoryBrowse"));
        pathLayout->addWidget(line, 1);
        pathLayout->addWidget(browse);
        connect(line, &QLineEdit::textChanged,
                this, [this](const QString&) { fieldEdited(); });
        connect(browse, &QPushButton::clicked, this, [this, line]() {
            const QString selected = QFileDialog::getExistingDirectory(
                this, tr("Choose log directory"), line->text());
            if (!selected.isEmpty())
                line->setText(QDir::toNativeSeparators(selected));
        });
        editor = pathEditor;
    } else {
        QLineEdit* line = new QLineEdit(local.toString(), parent);
        connect(line, &QLineEdit::textChanged,
                this, [this](const QString&) { fieldEdited(); });
        editor = line;
    }
    const QString prefix = binding.scopeId == QStringLiteral("global")
            ? QStringLiteral("globalField.") : QStringLiteral("configField.");
    editor->setObjectName(prefix + field.id);
    editor->setToolTip(field.helpText);
    return editor;
}

QVariant ConfigurationStudio::editorValue(const Binding& binding) const {
    QWidget* editor = binding.editor;
    if (!editor) return {};
    if (SchemaValueEditor* structured =
            qobject_cast<SchemaValueEditor*>(editor))
        return structured->value();
    if (binding.field.id == QStringLiteral("logging.directory")) {
        QLineEdit* line = editor->findChild<QLineEdit*>(
            QStringLiteral("loggingDirectoryText"));
        const QString text = line ? line->text().trimmed() : QString();
        return text.isEmpty() ? QVariant() : QVariant(text);
    }
    if (QComboBox* combo = qobject_cast<QComboBox*>(editor))
        return combo->currentIndex() <= 0 ? QVariant() : combo->currentData();
    if (QLineEdit* line = qobject_cast<QLineEdit*>(editor)) {
        const QString text = line->text().trimmed();
        if (text.isEmpty()) return {};
        if (binding.field.type == GrayEngine::ConfigurationFieldType::Integer)
            return text.toInt();
        if (binding.field.type == GrayEngine::ConfigurationFieldType::Number) {
            bool ok = false;
            const double number = QLocale::c().toDouble(text, &ok);
            return ok ? QVariant(number) : QVariant();
        }
        return text;
    }
    return {};
}

QString ConfigurationStudio::displayValue(
        const GrayEngine::ConfigurationFieldSchema& field,
        const QVariant& value, bool configured) const {
    if (!configured || !value.isValid())
        return field.required ? tr("Required — not set") : tr("Not set");
    if (field.type == GrayEngine::ConfigurationFieldType::Boolean)
        return value.toBool() ? tr("Yes") : tr("No");
    if (field.type == GrayEngine::ConfigurationFieldType::Choice) {
        for (const auto& choice : field.choices)
            if (choice.value == value.toString()) return choice.label;
    }
    if (field.type == GrayEngine::ConfigurationFieldType::Structured) {
        const QJsonValue json = QJsonValue::fromVariant(value);
        if (json.isArray()) {
            const QJsonArray array = json.toArray();
            QStringList preview;
            for (int index = 0; index < array.size() && index < 3; ++index) {
                if (array.at(index).isString())
                    preview.append(array.at(index).toString());
            }
            return preview.isEmpty()
                ? tr("%1 entries").arg(array.size())
                : tr("%1 entries: %2%3").arg(array.size())
                      .arg(preview.join(QStringLiteral(", ")),
                           array.size() > preview.size()
                               ? QStringLiteral(", …") : QString());
        }
        if (json.isObject()) {
            const QJsonObject object = json.toObject();
            QStringList keys = object.keys();
            keys.sort(Qt::CaseInsensitive);
            const QStringList preview = keys.mid(0, 4);
            return tr("%1 settings: %2%3").arg(object.size())
                .arg(preview.join(QStringLiteral(", ")),
                     keys.size() > preview.size()
                         ? QStringLiteral(", …") : QString());
        }
    }
    const QString text = value.toString();
    return text.isEmpty() ? tr("(empty)") : text;
}

void ConfigurationStudio::clearSections() {
    sections_->clear();
    while (pages_->count() > 0) {
        QWidget* page = pages_->widget(0);
        pages_->removeWidget(page);
        delete page;
    }
    bindings_.clear();
    pendingSections_.clear();
    pendingFieldSection_.clear();
    structuredPages_.clear();
    fieldSearch_.clear();
    fieldBoxes_.clear();
    searchHeadings_.clear();
    organizeFields_.clear();
    organizeButtons_.clear();
}

void ConfigurationStudio::buildSections() {
    QElapsedTimer stage;
    stage.start();
    timingGearMs_ = 0;
    timingMasterTrainMs_ = 0;
    buildScalarPages(tr("GLOBAL SETTINGS"), globalSnapshot_, true);
    buildScalarPages(huntId_.isEmpty()
                         ? tr("CHARACTER SETTINGS")
                         : tr("HUNT SETTINGS: %1").arg(huntId_),
                     characterSnapshot_, false);
    timingScalarMs_ = stage.restart();

    auto addStructured = [this, &stage](const QString& label, const QString& key,
                                int order, PageFactory factory) {
        if (!factory) return;
        // Gear and Master Train are character-level editors (their own
        // yaml branches, not settings layers); a hunt has no copy of them.
        if (!huntId_.isEmpty()) return;
        stage.restart();
        ConfigurationStudioPage* structured = factory(characterId_);
        if (key == QStringLiteral("character:gear")) timingGearMs_ = stage.elapsed();
        else timingMasterTrainMs_ = stage.elapsed();
        if (!structured || !structured->widget()) return;
        structured->setChangeHandler([this]() { updateActionState(); });

        // A purpose-built workflow page and script-owned fields may share one
        // section id. Keep one navigation entry and put the workflow editor
        // first, with its related generic settings below it.
        QListWidgetItem* existingItem = nullptr;
        for (int row = 0; row < sections_->count(); ++row) {
            QListWidgetItem* candidate = sections_->item(row);
            if (candidate->data(Qt::UserRole + 2).toString() == key) {
                existingItem = candidate;
                break;
            }
        }
        if (existingItem) {
            const int pageIndex = existingItem->data(Qt::UserRole).toInt();
            QWidget* genericPage = pages_->widget(pageIndex);
            pages_->removeWidget(genericPage);
            QSplitter* merged = new QSplitter(Qt::Vertical, pages_);
            merged->setObjectName(QStringLiteral("configurationMerged.") + key);
            merged->setChildrenCollapsible(false);
            merged->addWidget(structured->widget());
            merged->addWidget(genericPage);
            structured->widget()->show();
            genericPage->show();
            merged->setStretchFactor(0, 3);
            merged->setStretchFactor(1, 1);
            pages_->insertWidget(pageIndex, merged);
            existingItem->setData(Qt::UserRole + 6,
                                  QVariant::fromValue<QWidget*>(merged));
            existingItem->setText(label);
            existingItem->setData(Qt::UserRole + 1,
                existingItem->data(Qt::UserRole + 1).toString()
                    + QLatin1Char(' ') + label.toLower());
            // The page's own labels are harvested live at search time
            // (its cards follow the saved plan, so they change after load).
            existingItem->setData(Qt::UserRole + 5,
                QVariant::fromValue<QWidget*>(structured->widget()));
            existingItem->setData(Qt::UserRole + 4,
                qMin(order, existingItem->data(Qt::UserRole + 4).toInt()));
            structuredPages_.append(structured);
            return;
        }

        const int pageIndex = pages_->count();
        pages_->addWidget(structured->widget());
        QListWidgetItem* item = new QListWidgetItem(label, sections_);
        item->setData(Qt::UserRole, pageIndex);
        item->setData(Qt::UserRole + 1, label.toLower());
        item->setData(Qt::UserRole + 2, key);
        item->setData(Qt::UserRole + 3, false);
        item->setData(Qt::UserRole + 5,
                      QVariant::fromValue<QWidget*>(structured->widget()));
        item->setData(Qt::UserRole + 6,
                      QVariant::fromValue<QWidget*>(structured->widget()));
        item->setData(Qt::UserRole + 4, order);
        structuredPages_.append(structured);
    };
    addStructured(tr("Gear"), QStringLiteral("character:gear"), 50,
                  gearPageFactory_);
    addStructured(tr("Master Train"), QStringLiteral("character:master-train"),
                  40, masterTrainPageFactory_);

    QList<QListWidgetItem*> characterPages;
    QListWidgetItem* characterGroup = nullptr;
    for (int row = 0; row < sections_->count(); ++row) {
        QListWidgetItem* item = sections_->item(row);
        if (item->data(Qt::UserRole + 2).toString()
                == QStringLiteral("group:character")) {
            characterGroup = item;
        } else if (item->data(Qt::UserRole).isValid()
                   && !item->data(Qt::UserRole + 3).toBool()) {
            characterPages.append(item);
        }
    }
    std::sort(characterPages.begin(), characterPages.end(),
              [](QListWidgetItem* left, QListWidgetItem* right) {
        const int leftOrder = left->data(Qt::UserRole + 4).toInt();
        const int rightOrder = right->data(Qt::UserRole + 4).toInt();
        return leftOrder == rightOrder
            ? left->text().compare(right->text(), Qt::CaseInsensitive) < 0
            : leftOrder < rightOrder;
    });
    if (characterGroup) {
        for (QListWidgetItem* item : characterPages) {
            const int oldRow = sections_->row(item);
            if (oldRow >= 0) sections_->takeItem(oldRow);
        }
        int insertAt = sections_->row(characterGroup) + 1;
        for (QListWidgetItem* item : characterPages)
            sections_->insertItem(insertAt++, item);
    }

    for (int row = 0; row < sections_->count(); ++row) {
        if (sections_->item(row)->data(Qt::UserRole).isValid()) {
            sections_->setCurrentRow(row);
            break;
        }
    }
}

void ConfigurationStudio::buildScalarPages(
        const QString& groupLabel,
        const GrayEngine::ConfigurationScopeSnapshot& snapshot,
        bool globalScope) {
    QListWidgetItem* group = new QListWidgetItem(groupLabel, sections_);
    group->setFlags(Qt::NoItemFlags);
    QFont groupFont = group->font();
    groupFont.setBold(true);
    group->setFont(groupFont);
    group->setData(Qt::UserRole + 2,
                   globalScope ? QStringLiteral("group:global")
                               : QStringLiteral("group:character"));

    QList<GrayEngine::ConfigurationFieldSchema> fields;
    QString selectedGuild;
    if (!globalScope && guildResolver_)
        selectedGuild = guildResolver_(characterId_).trimmed();
    for (const auto& field : snapshot.fields) {
        // Commands are the only user-facing global settings. Character
        // fields may still inherit the global/default layer without creating
        // a duplicate Global navigation tree.
        if (globalScope
                && field.scope != GrayEngine::ConfigurationFieldScope::GlobalOnly)
            continue;
        if (!globalScope && !field.applicableGuilds.isEmpty()
                && (selectedGuild.isEmpty()
                    || !field.applicableGuilds.contains(
                        selectedGuild, Qt::CaseInsensitive)))
            continue;
        fields.append(field);
    }

    // Presentation moves (user 2026-08-23): the user may show any field on
    // any page of its scope; the setting id and yaml location never change.
    // The catalog is captured before moves so a page emptied by moves stays
    // a valid move target, and unknown targets are ignored rather than
    // inventing a page we cannot label.
    QHash<QString, QPair<int, QString>> sectionCatalog;
    for (const auto& field : fields)
        if (!sectionCatalog.contains(field.sectionId))
            sectionCatalog.insert(field.sectionId,
                                  {field.sectionOrder, field.sectionLabel});
    QHash<QString, QString> overrides = StudioLayoutStore::sectionOverrides();
    {
        // This character's own moves win over the shared layout's.
        const QHash<QString, QString> characterOverrides =
            StudioLayoutStore::sectionOverrides(characterId_);
        for (auto iterator = characterOverrides.constBegin();
             iterator != characterOverrides.constEnd(); ++iterator)
            overrides.insert(iterator.key(), iterator.value());
    }
    for (auto& field : fields) {
        const QString target = overrides.value(field.id);
        if (target.isEmpty() || target == field.sectionId) continue;
        if (!sectionCatalog.contains(target)) continue;
        field.sectionId = target;
        field.sectionOrder = sectionCatalog.value(target).first;
        field.sectionLabel = sectionCatalog.value(target).second;
    }
    {
        QList<QPair<int, QString>> ordered;
        for (auto iterator = sectionCatalog.constBegin();
             iterator != sectionCatalog.constEnd(); ++iterator)
            ordered.append({iterator.value().first, iterator.key()});
        std::sort(ordered.begin(), ordered.end());
        QList<QPair<QString, QString>>& scopeSections =
            globalScope ? globalSections_ : characterSections_;
        scopeSections.clear();
        for (const auto& entry : ordered)
            scopeSections.append(
                {entry.second, sectionCatalog.value(entry.second).second});
    }

    std::sort(fields.begin(), fields.end(), [](
        const GrayEngine::ConfigurationFieldSchema& left,
        const GrayEngine::ConfigurationFieldSchema& right) {
        if (left.sectionOrder != right.sectionOrder)
            return left.sectionOrder < right.sectionOrder;
        if (left.sectionId != right.sectionId)
            return left.sectionId < right.sectionId;
        if (left.sectionId == QStringLiteral("crafting")) {
            const int leftGroup = craftingPresentationGroup(left).first;
            const int rightGroup = craftingPresentationGroup(right).first;
            if (leftGroup != rightGroup) return leftGroup < rightGroup;
        }
        return left.fieldOrder < right.fieldOrder;
    });

    QStringList sectionIds;
    for (const auto& field : fields)
        if (!sectionIds.contains(field.sectionId)) sectionIds.append(field.sectionId);

    for (const QString& sectionId : sectionIds) {
        QList<GrayEngine::ConfigurationFieldSchema> sectionFields;
        for (const auto& field : fields)
            if (field.sectionId == sectionId) sectionFields.append(field);
        if (sectionFields.isEmpty()) continue;

        const QString sectionKey =
            (globalScope ? QStringLiteral("global:")
                         : QStringLiteral("character:")) + sectionId;

        // User layout (2026-08-23, revised 2026-09-15): hidden fields are
        // built like every other row but stay off the page until a search
        // matches them (user: "search should also find hidden fields"),
        // where they carry a Show button; Organize fields still lists them.
        // A saved custom order arranges the customized box. Listed fields sort by their saved position;
        // unlisted ones keep their schema order after them.
        QSet<QString> hiddenIds;
        for (const QString& id : StudioLayoutStore::hiddenFields(sectionKey))
            hiddenIds.insert(id);
        for (const QString& id :
             StudioLayoutStore::hiddenFields(sectionKey, characterId_))
            hiddenIds.insert(id);
        for (const QString& id :
             StudioLayoutStore::shownFields(sectionKey, characterId_))
            hiddenIds.remove(id);
        const QStringList characterOrder =
            StudioLayoutStore::fieldOrder(sectionKey, characterId_);
        const QStringList customOrder = characterOrder.isEmpty()
            ? StudioLayoutStore::fieldOrder(sectionKey) : characterOrder;
        const bool hasCustomOrder = !customOrder.isEmpty();
        if (hasCustomOrder) {
            QHash<QString, int> position;
            for (int index = 0; index < customOrder.size(); ++index)
                position.insert(customOrder.at(index), index);
            std::stable_sort(sectionFields.begin(), sectionFields.end(),
                [&position](const GrayEngine::ConfigurationFieldSchema& left,
                            const GrayEngine::ConfigurationFieldSchema& right) {
                return position.value(left.id, std::numeric_limits<int>::max())
                     < position.value(right.id, std::numeric_limits<int>::max());
            });
        }

        QList<OrganizeField> organize;
        QList<GrayEngine::ConfigurationFieldSchema> visibleFields;
        for (const auto& field : sectionFields) {
            // A hidden required field would silently skip required-value
            // validation; required fields therefore never hide.
            if (field.required) hiddenIds.remove(field.id);
            OrganizeField info;
            info.id = field.id;
            info.label = field.label;
            info.customized =
                snapshot.values.value(field.id).hasLocalOverride;
            info.required = field.required;
            organize.append(info);
            if (!hiddenIds.contains(field.id)) visibleFields.append(field);
        }
        organizeFields_.insert(sectionKey, organize);

        // The page itself goes into the stack now (navigation, search
        // text and the section list need it); its rows are built the
        // first time it is shown (ensureSectionBuilt).
        QWidget* page = new QWidget(pages_);
        const int pageIndex = pages_->count();
        pages_->addWidget(page);
        QListWidgetItem* item = new QListWidgetItem(
            sectionFields.first().sectionLabel, sections_);
        item->setData(Qt::UserRole, pageIndex);
        // Hidden fields count too: a search reveals them on the page.
        QStringList searchTerms;
        for (const auto& field : sectionFields)
            searchTerms << fieldSearchText(field);
        item->setData(Qt::UserRole + 1, searchTerms.join(QLatin1Char(' ')));
        item->setData(Qt::UserRole + 2, sectionKey);
        item->setData(Qt::UserRole + 3, globalScope);
        item->setData(Qt::UserRole + 4, sectionFields.first().sectionOrder);
        item->setData(Qt::UserRole + 6, QVariant::fromValue<QWidget*>(page));

        PendingSection pending;
        pending.sectionId = sectionId;
        pending.sectionKey = sectionKey;
        pending.sectionFields = sectionFields;
        pending.visibleFields = visibleFields;
        pending.hiddenIds = hiddenIds;
        pending.hasCustomOrder = hasCustomOrder;
        pending.globalScope = globalScope;
        pending.page = page;
        pendingSections_.insert(sectionKey, pending);
        const QString bindingPrefix = globalScope
            ? QStringLiteral("global:") : QStringLiteral("character:");
        for (const auto& field : sectionFields)
            pendingFieldSection_.insert(bindingPrefix + field.id, sectionKey);
        if (eagerPageBuild_) ensureSectionBuilt(sectionKey);
    }
}

bool ConfigurationStudio::eagerPageBuild_ = false;

void ConfigurationStudio::setEagerPageBuild(bool eager) {
    eagerPageBuild_ = eager;
}

void ConfigurationStudio::ensureSectionBuilt(const QString& sectionKey) {
    if (!pendingSections_.contains(sectionKey)) return;
    PendingSection& pending = pendingSections_[sectionKey];
    if (!pending.page) return;
    // Built = the page has its layout. A page that lost its content (or
    // never got it) is rebuilt whatever the bookkeeping says.
    if (pending.built && pending.page->layout() != nullptr) return;
    if (pending.built) {
        appendTiming(QStringLiteral("page-rebuilt|character=%1|section=%2")
                     .arg(characterId_, sectionKey));
    }
    pending.built = true;
    const PendingSection copy = pending;
    const bool wasLoading = loading_;
    loading_ = true;
    buildSectionContent(copy);
    loading_ = wasLoading;
    // A new page shows what every page shows: its unhidden fields, or the
    // matches of whatever is typed in the search box. Skipping this when
    // the box was empty left hidden fields ON every page opened by a
    // click (Brachius 2026-10-04: "I literally just hid it and it's still
    // there"); the tests built every page up front and never saw it.
    applyFieldVisibility();
    updateOrganizeButtons();
}

// The row's page: built on first show, then shown by POINTER. If the stack
// lost it (a slot shift), it is put back; the anomaly goes to
// studio-timing.log so the cause can be read later.
void ConfigurationStudio::showSectionPage(QListWidgetItem* item) {
    if (!item) return;
    const QString key = item->data(Qt::UserRole + 2).toString();
    ensureSectionBuilt(key);
    const QVariant slot = item->data(Qt::UserRole);
    if (!slot.isValid()) return;
    QWidget* page = item->data(Qt::UserRole + 6).value<QWidget*>();
    // A scalar page must hold ITS OWN fields box. Brachius 2026-09-28 (in-game,
    // package 052958): the Combat row's page showed the Commands fields
    // with nothing in the log. Whatever put them there, the row gets a
    // fresh page built from its own section, and the log says what the
    // old page held.
    if (page && pendingSections_.contains(key)
            && !item->data(Qt::UserRole + 5).isValid()) {
        const QString wanted = QStringLiteral("configurationFields.") + key;
        if (page->findChild<QGroupBox*>(wanted) == nullptr) {
            QStringList found;
            for (QGroupBox* box : page->findChildren<QGroupBox*>()) {
                if (box->objectName().startsWith(QStringLiteral("configurationFields.")))
                    found << box->objectName();
            }
            appendTiming(QStringLiteral(
                "page-wrong-content|character=%1|section=%2|held=%3|layout=%4")
                .arg(characterId_, key,
                     found.isEmpty() ? QStringLiteral("(nothing)") : found.join(QLatin1Char(',')),
                     page->layout() ? QStringLiteral("yes") : QStringLiteral("no")));
            QWidget* fresh = new QWidget(pages_);
            const int at = pages_->indexOf(page);
            if (at >= 0) pages_->insertWidget(at, fresh);
            else pages_->addWidget(fresh);
            PendingSection& pending = pendingSections_[key];
            pending.page = fresh;
            pending.built = false;
            item->setData(Qt::UserRole + 6, QVariant::fromValue<QWidget*>(fresh));
            page = fresh;
            ensureSectionBuilt(key);
        }
    }
    if (page) {
        const int at = pages_->indexOf(page);
        if (at < 0) {
            appendTiming(QStringLiteral(
                "page-missing|character=%1|section=%2|slot=%3|stack=%4")
                .arg(characterId_, key).arg(slot.toInt()).arg(pages_->count()));
            pages_->addWidget(page);
        } else if (at != slot.toInt()) {
            appendTiming(QStringLiteral(
                "page-slot-moved|character=%1|section=%2|slot=%3|found=%4|stack=%5")
                .arg(characterId_, key).arg(slot.toInt()).arg(at)
                .arg(pages_->count()));
        }
        pages_->setCurrentWidget(page);
    } else {
        pages_->setCurrentIndex(slot.toInt());
    }
    updateScopeIndicator();
    applyGuildGate();
}

void ConfigurationStudio::buildSectionContent(const PendingSection& pending) {
    const QString& sectionId = pending.sectionId;
    const QString& sectionKey = pending.sectionKey;
    const QList<GrayEngine::ConfigurationFieldSchema>& sectionFields =
        pending.sectionFields;
    const QList<GrayEngine::ConfigurationFieldSchema>& visibleFields =
        pending.visibleFields;
    const QSet<QString>& hiddenIds = pending.hiddenIds;
    const bool hasCustomOrder = pending.hasCustomOrder;
    const bool globalScope = pending.globalScope;
    const GrayEngine::ConfigurationScopeSnapshot& snapshot =
        globalScope ? globalSnapshot_ : characterSnapshot_;
    QWidget* page = pending.page;
    Q_UNUSED(sectionId);
    {
        QVBoxLayout* pageLayout = new QVBoxLayout(page);
        QPushButton* organizeButton = new QPushButton(page);
        organizeButton->setObjectName(
            QStringLiteral("configurationOrganize.") + sectionKey);
        organizeButton->setToolTip(tr(
            "Hide fields you don't use, bring hidden fields back, and "
            "reorder your customized fields on this page."));
        connect(organizeButton, &QPushButton::clicked, this,
                [this, sectionKey]() { openOrganizeDialog(sectionKey); });
        organizeButtons_.insert(sectionKey, organizeButton);
        QHBoxLayout* organizeRow = new QHBoxLayout;
        if (sectionKey == QStringLiteral("character:gear-sets")) {
            QPushButton* autofill = new QPushButton(
                tr("Auto-fill standard gear set"), page);
            autofill->setObjectName(
                QStringLiteral("configurationGearSetAutofill"));
            autofill->setToolTip(tr(
                "Fill the 'standard' gear set from the saved Gear page: "
                "every armor, shield, and brawling item, copied as "
                "adjective plus noun. Replaces the set's current contents. "
                "Review the result, then click Save Changes."));
            connect(autofill, &QPushButton::clicked, this,
                    &ConfigurationStudio::autoFillStandardGearSet);
            organizeRow->addWidget(autofill);
        } else if (sectionKey == QStringLiteral("character:combat")) {
            QPushButton* weaponFill = new QPushButton(
                tr("Auto-fill weapon training from gear"), page);
            weaponFill->setObjectName(
                QStringLiteral("configurationWeaponTrainingAutofill"));
            weaponFill->setToolTip(tr(
                "Appraises each weapon on the saved Gear page in the "
                "live game session to learn which skill it trains, then "
                "fills the Weapon training map (skill: adjective noun). "
                "Swap-flagged weapons are appraised in both grips. "
                "Replaces the map's current contents. Review the result, "
                "then click Save Changes."));
            connect(weaponFill, &QPushButton::clicked, this,
                    &ConfigurationStudio::autoFillWeaponTraining);
            organizeRow->addWidget(weaponFill);
        }
        organizeRow->addStretch(1);
        organizeRow->addWidget(organizeButton);
        pageLayout->addLayout(organizeRow);
        QScrollArea* scroll = new QScrollArea(page);
        scroll->setWidgetResizable(true);
        QWidget* content = new QWidget(scroll);
        QVBoxLayout* contentLayout = new QVBoxLayout(content);
        // One flat, fully user-orderable list per page (user 2026-08-23):
        // the old customized/defaults split boxed fields into an order the
        // user could not control. Bold setting names now mark the values
        // the user has set.
        const bool huntScope = !globalScope && !huntId_.isEmpty();
        QGroupBox* box = new QGroupBox(
            globalScope ? tr("Global values")
                        : (huntScope ? tr("Values for hunt '%1'").arg(huntId_)
                                     : tr("Character values")),
            content);
        box->setObjectName(QStringLiteral("configurationFields.")
                           + sectionKey);
        QGridLayout* grid = new QGridLayout(box);
        int scalarCount = 0;
        for (const auto& field : sectionFields)
            if (field.type != GrayEngine::ConfigurationFieldType::Structured)
                ++scalarCount;
        if (scalarCount > 0) {
            int column = 0;
            grid->addWidget(new QLabel(tr("Setting"), this), 0, column++);
            grid->addWidget(new QLabel(globalScope ? tr("Global value")
                                       : (huntScope ? tr("Hunt value")
                                                    : tr("Character value")),
                                       this),
                            0, column++);
            grid->addWidget(new QLabel(huntScope ? tr("Character value")
                                                 : tr("Default"), this),
                            0, column++);
            grid->addWidget(new QLabel(tr("Description"), this), 0, column);
            grid->setColumnStretch(1, 2);
            grid->setColumnStretch(column, 1);
        }
        int nextRow = scalarCount > 0 ? 1 : 0;
        const int totalColumns = 5;
        QString lastGroup;

        for (const auto& field : sectionFields) {
            const bool hiddenNow = hiddenIds.contains(field.id);
            const auto value = snapshot.values.value(field.id);
            const QString scopeId = globalScope
                ? QStringLiteral("global") : currentCharacterScopeId();
            Binding binding;
            binding.key = (globalScope ? QStringLiteral("global:")
                                       : QStringLiteral("character:")) + field.id;
            binding.scopeId = scopeId;
            binding.field = field;
            binding.original = value;
            bindings_.insert(binding.key, binding);
            Binding& stored = bindings_[binding.key];

            QGroupBox* owner = box;
            const QString presentationGroup = craftingPresentationGroup(field).second;
            // A user-managed order interleaves the presentation groups, so
            // their headings would repeat and mislead; drop them entirely
            // once the user has taken manual control of the section.
            if (!hasCustomOrder && !presentationGroup.isEmpty()
                    && presentationGroup != lastGroup) {
                QLabel *heading = new QLabel(presentationGroup, owner);
                QFont font = heading->font();
                font.setBold(true);
                font.setPointSize(font.pointSize() + 1);
                heading->setFont(font);
                heading->setObjectName(QStringLiteral("configurationGroupHeading.")
                    + presentationGroup.toLower().replace(QLatin1Char(' '),
                                                          QLatin1Char('-')));
                grid->addWidget(heading, nextRow++, 0, 1, totalColumns);
                lastGroup = presentationGroup;
                searchHeadings_.append(heading);
            }
            const int row = nextRow++;

            // Structured values need their own full-width, labeled region.
            // Squeezing a recursive tree into the ordinary one-cell value
            // column made long labels collide with controls and hid the
            // names that gave values their meaning.
            if (field.type == GrayEngine::ConfigurationFieldType::Structured) {
                QGroupBox* structuredGroup = new QGroupBox(field.label, owner);
                structuredGroup->setObjectName(
                    QStringLiteral("configurationStructuredGroup.") + field.id);
                structuredGroup->setToolTip(field.helpText);
                QVBoxLayout* structuredLayout = new QVBoxLayout(structuredGroup);
                QToolButton* structuredHide = nullptr;
                QToolButton* structuredShow = nullptr;
                if (!field.required || value.hasLocalOverride) {
                    QHBoxLayout* structuredTools = new QHBoxLayout;
                    if (value.hasLocalOverride) {
                        QLabel* marker = new QLabel(tr("Customized"),
                                                    structuredGroup);
                        QFont markerFont = marker->font();
                        markerFont.setBold(true);
                        marker->setFont(markerFont);
                        marker->setToolTip(tr(
                            "You have set a custom value for this setting."));
                        structuredTools->addWidget(marker);
                    }
                    structuredTools->addStretch(1);
                    if (!field.required) {
                        QToolButton* hideButton =
                            new QToolButton(structuredGroup);
                        hideButton->setObjectName(
                            QStringLiteral("configurationHide.")
                            + (globalScope ? QStringLiteral("global.")
                                           : QStringLiteral("character."))
                            + field.id);
                        hideButton->setText(tr("Hide"));
                        hideButton->setAutoRaise(true);
                        hideButton->setToolTip(tr(
                            "Hide %1 on this page — for every character or "
                            "only this one. Bring it back with the Organize "
                            "fields button at the top.").arg(field.label));
                        QMenu* hideMenu = new QMenu(hideButton);
                        hideMenu->addAction(tr("Hide for all characters"),
                                this, [this, sectionKey,
                                       fieldId = field.id]() {
                            hideFieldLive(sectionKey, fieldId, true);
                        });
                        hideMenu->addAction(
                                tr("Hide for %1 only").arg(characterId_),
                                this, [this, sectionKey,
                                       fieldId = field.id]() {
                            hideFieldLive(sectionKey, fieldId, false);
                        });
                        hideButton->setMenu(hideMenu);
                        hideButton->setPopupMode(QToolButton::InstantPopup);
                        structuredTools->addWidget(hideButton);
                        structuredHide = hideButton;
                        structuredShow = makeShowButton(sectionKey, field,
                                                        globalScope,
                                                        structuredGroup);
                        structuredTools->addWidget(structuredShow);
                    }
                    structuredLayout->addLayout(structuredTools);
                }
                if (!field.helpText.isEmpty()) {
                    QLabel* help = new QLabel(field.helpText, structuredGroup);
                    help->setWordWrap(true);
                    help->setToolTip(field.helpText);
                    structuredLayout->addWidget(help);
                }
                QStringList sourceDetails;
                if (value.inheritedValue.isValid()) {
                    sourceDetails.append(tr("Default: %1")
                        .arg(displayValue(field, value.inheritedValue)));
                } else if (field.hasDefault) {
                    sourceDetails.append(tr("Default: %1")
                        .arg(displayValue(field, field.defaultValue)));
                }
                if (!sourceDetails.isEmpty()) {
                    QLabel* source = new QLabel(
                        sourceDetails.join(QStringLiteral("    ")),
                        structuredGroup);
                    source->setObjectName(
                        QStringLiteral("configurationStructuredSource.")
                        + field.id);
                    source->setWordWrap(true);
                    source->setToolTip(field.helpText);
                    structuredLayout->addWidget(source);
                }
                stored.editor = createEditor(stored, structuredGroup);
                structuredLayout->addWidget(stored.editor);
                grid->addWidget(structuredGroup, row, 0, 1, totalColumns);
                FieldSearchEntry structuredEntry;
                structuredEntry.widgets.append(structuredGroup);
                structuredEntry.searchText = fieldSearchText(field);
                structuredEntry.userHidden = hiddenNow;
                structuredEntry.hideButton = structuredHide;
                structuredEntry.showButton = structuredShow;
                structuredEntry.ownerBox = owner;
                structuredEntry.sectionKey = sectionKey;
                structuredEntry.fieldId = field.id;
                fieldSearch_.append(structuredEntry);
                continue;
            }

            int column = 0;
            QLabel* settingLabel = new QLabel(field.label, content);
            settingLabel->setWordWrap(true);
            settingLabel->setToolTip(field.helpText);
            if (value.hasLocalOverride) {
                QFont customizedFont = settingLabel->font();
                customizedFont.setBold(true);
                settingLabel->setFont(customizedFont);
                settingLabel->setToolTip(tr(
                    "You have set a custom value for this setting.\n\n%1")
                    .arg(field.helpText));
            }
            grid->addWidget(settingLabel, row, column++);
            stored.editor = createEditor(stored, content);
            grid->addWidget(stored.editor, row, column++);
            // Never claim "not set" while Lua actually receives a value:
            // without a schema default, show the effective value and its
            // source (saved belt/tool objects looked unset, 2026-08-18).
            QString defaultText;
            if (value.inheritedValue.isValid()) {
                defaultText = displayValue(field, value.inheritedValue);
            } else if (field.hasDefault) {
                defaultText = displayValue(field, field.defaultValue);
            } else {
                defaultText = field.required ? tr("Required — not set")
                                             : tr("Not set");
            }
            QLabel* defaultValue = new QLabel(defaultText, content);
            defaultValue->setObjectName(
                QStringLiteral("configDefault.")
                + (globalScope ? QStringLiteral("global.")
                               : QStringLiteral("character.")) + field.id);
            defaultValue->setToolTip(field.helpText);
            grid->addWidget(defaultValue, row, column++);
            QLabel* help = new QLabel(field.helpText, content);
            help->setWordWrap(true);
            help->setToolTip(field.helpText);
            grid->addWidget(help, row, column++);
            FieldSearchEntry entry;
            entry.widgets = { QPointer<QWidget>(settingLabel),
                              QPointer<QWidget>(stored.editor),
                              QPointer<QWidget>(defaultValue),
                              QPointer<QWidget>(help) };
            if (!field.required) {
                QToolButton* hideButton = new QToolButton(content);
                hideButton->setObjectName(
                    QStringLiteral("configurationHide.")
                    + (globalScope ? QStringLiteral("global.")
                                   : QStringLiteral("character."))
                    + field.id);
                hideButton->setText(QStringLiteral("✕"));
                hideButton->setAutoRaise(true);
                hideButton->setToolTip(tr(
                    "Hide %1 on this page — for every character or only "
                    "this one. Bring it back with the Organize fields "
                    "button at the top.").arg(field.label));
                QMenu* hideMenu = new QMenu(hideButton);
                hideMenu->addAction(tr("Hide for all characters"),
                        this, [this, sectionKey, fieldId = field.id]() {
                    hideFieldLive(sectionKey, fieldId, true);
                });
                hideMenu->addAction(
                        tr("Hide for %1 only").arg(characterId_),
                        this, [this, sectionKey, fieldId = field.id]() {
                    hideFieldLive(sectionKey, fieldId, false);
                });
                hideButton->setMenu(hideMenu);
                hideButton->setPopupMode(QToolButton::InstantPopup);
                grid->addWidget(hideButton, row, column);
                entry.hideButton = hideButton;
                QToolButton* showButton = makeShowButton(sectionKey, field,
                                                         globalScope, content);
                grid->addWidget(showButton, row, column);
                entry.showButton = showButton;
            }
            entry.userHidden = hiddenNow;
            entry.searchText = fieldSearchText(field);
            entry.ownerBox = owner;
            entry.sectionKey = sectionKey;
            entry.fieldId = field.id;
            fieldSearch_.append(entry);
        }
        box->setVisible(!visibleFields.isEmpty());
        fieldBoxes_.append(QPointer<QWidget>(box));
        contentLayout->addWidget(box);
        contentLayout->addStretch(1);
        scroll->setWidget(content);
        pageLayout->addWidget(scroll);
    }
}

void ConfigurationStudio::showForCharacter(const QString& characterId) {
    const QString id = characterId.trimmed();
    if (!id.isEmpty() && id.compare(characterId_, Qt::CaseInsensitive) != 0) {
        if (characterSelector_) {
            loading_ = true;
            characterSelector_->setCurrentText(id);
            loading_ = false;
        }
        changeCharacter(id);
    }
    show();
    raise();
    activateWindow();
}

void ConfigurationStudio::fieldEdited() {
    if (loading_) return;
    rebuildEdits();
}

void ConfigurationStudio::filterSections(const QString& query) {
    if (!sections_) return;
    const QString needle = query.trimmed().toLower();
    const int scope = searchScope_
        ? searchScope_->currentData().toInt() : int(SearchAllFields);
    const bool hiddenOnly = scope == SearchHiddenOnly;
    const bool shownOnly = scope == SearchShownOnly;
    // One rule for a field: does it pass the search as scoped? With nothing
    // typed, "all" and "shown only" are the normal page (hidden fields
    // off); "hidden only" is every hidden field.
    const auto fieldPasses = [&needle, scope](
            bool userHidden, const QString& searchText) {
        return fieldPassesSearch(needle, scope, userHidden, searchText);
    };
    // A scoped search keeps a page in the list only when one of ITS fields
    // passes. Built pages know each field's live hidden state; a page not
    // opened yet answers from its field list and stored layout.
    const bool scoped = hiddenOnly || (shownOnly && !needle.isEmpty());
    const auto sectionHasPassingField = [this, &fieldPasses](
            const QString& key) {
        bool built = false;
        for (const FieldSearchEntry& entry : fieldSearch_) {
            if (entry.sectionKey != key) continue;
            built = true;
            if (fieldPasses(entry.userHidden, entry.searchText)) return true;
        }
        if (built) return false;
        const auto pending = pendingSections_.constFind(key);
        if (pending == pendingSections_.constEnd()) return false;
        for (const auto& field : pending->sectionFields) {
            if (fieldPasses(pending->hiddenIds.contains(field.id),
                            fieldSearchText(field))) return true;
        }
        return false;
    };
    for (int row = 0; row < sections_->count(); ++row) {
        QListWidgetItem* item = sections_->item(row);
        if (!item->data(Qt::UserRole).isValid()) continue;
        bool match = scoped
            ? sectionHasPassingField(item->data(Qt::UserRole + 2).toString())
            : (needle.isEmpty()
               || item->data(Qt::UserRole + 1).toString().contains(needle));
        // A purpose-built page (Gear, Master Train) matches on anything it
        // shows right now: labels, buttons, boxes, options, tooltips. It
        // has no hidden fields, so "hidden only" never lists it.
        if (!match && !hiddenOnly && !needle.isEmpty()) {
            if (QWidget* page = item->data(Qt::UserRole + 5).value<QWidget*>())
                match = widgetSearchText(page).contains(needle);
        }
        item->setHidden(!match);
    }
    for (int row = 0; row < sections_->count(); ++row) {
        QListWidgetItem* group = sections_->item(row);
        if (group->data(Qt::UserRole).isValid()) continue;
        bool anyVisible = false;
        for (int child = row + 1; child < sections_->count(); ++child) {
            QListWidgetItem* candidate = sections_->item(child);
            if (!candidate->data(Qt::UserRole).isValid()) break;
            if (!candidate->isHidden()) { anyVisible = true; break; }
        }
        group->setHidden(!anyVisible);
    }
    QListWidgetItem* current = sections_->currentItem();
    if (!current || current->isHidden()) {
        for (int row = 0; row < sections_->count(); ++row) {
            QListWidgetItem* item = sections_->item(row);
            if (!item->isHidden() && item->data(Qt::UserRole).isValid()) {
                sections_->setCurrentRow(row);
                break;
            }
        }
    }
    // A search that lands on the already-current row still shows its page.
    if (!loading_) showSectionPage(sections_->currentItem());
    applyFieldVisibility();
}

// With nothing typed: hidden fields off, everything else on. With a search
// typed: only the scoped matches. "Hidden only" with nothing typed: every
// hidden field.
bool ConfigurationStudio::fieldPassesSearch(const QString& needle, int scope,
                                            bool userHidden,
                                            const QString& searchText) {
    const bool hiddenOnly = scope == SearchHiddenOnly;
    if (hiddenOnly && !userHidden) return false;
    if (scope == SearchShownOnly && userHidden) return false;
    if (needle.isEmpty()) return hiddenOnly || !userHidden;
    return searchText.contains(needle);
}

// Which field rows are on the pages right now. A page is built hidden
// fields and all; this is what takes the hidden ones off it, so it runs
// for every newly built page as well as for every search.
void ConfigurationStudio::applyFieldVisibility() {
    const QString needle = search_
        ? search_->text().trimmed().toLower() : QString();
    const int scope = searchScope_
        ? searchScope_->currentData().toInt() : int(SearchAllFields);
    const bool hiddenOnly = scope == SearchHiddenOnly;
    const auto fieldPasses = [&needle, scope](
            bool userHidden, const QString& searchText) {
        return fieldPassesSearch(needle, scope, userHidden, searchText);
    };
    // Field-level filter (user 2026-08-23): the visible page shows ONLY
    // fields matching the query, so a search result is on screen at once
    // instead of buried in a long scroll. An empty query restores the
    // normal full page.
    QHash<QWidget*, bool> boxHasMatch;
    for (const FieldSearchEntry& entry : fieldSearch_) {
        // A hidden field stays off the page until a search names it;
        // then it shows with a Show button in place of Hide.
        const bool match = fieldPasses(entry.userHidden, entry.searchText);
        for (const QPointer<QWidget>& widget : entry.widgets)
            if (widget) widget->setVisible(match);
        if (entry.hideButton)
            entry.hideButton->setVisible(match && !entry.userHidden);
        if (entry.showButton)
            entry.showButton->setVisible(match && entry.userHidden);
        if (entry.ownerBox != nullptr && match)
            boxHasMatch.insert(entry.ownerBox, true);
    }
    for (const QPointer<QWidget>& box : fieldBoxes_)
        if (box) box->setVisible(boxHasMatch.value(box, false));
    // Presentation headings mislead when their fields are filtered out;
    // hide them all while any query is active.
    for (const QPointer<QWidget>& heading : searchHeadings_)
        if (heading) heading->setVisible(needle.isEmpty() && !hiddenOnly);
}

void ConfigurationStudio::hideFieldLive(const QString& sectionKey,
                                        const QString& fieldId,
                                        bool allCharacters) {
    if (allCharacters) {
        StudioLayoutStore::setHidden(sectionKey, fieldId, true);
        // Hiding for everyone must also beat this character's own
        // "shown" marker, or the hide would not stick here.
        StudioLayoutStore::setShown(sectionKey, fieldId, false, characterId_);
    } else {
        StudioLayoutStore::setHidden(sectionKey, fieldId, true, characterId_);
    }
    for (FieldSearchEntry& entry : fieldSearch_)
        if (entry.sectionKey == sectionKey && entry.fieldId == fieldId)
            entry.userHidden = true;
    filterSections(search_ ? search_->text() : QString());
    updateOrganizeButtons();
}

// Bring a hidden field back for this character: the character "shown"
// marker beats both hide layers, so one call covers a field hidden for
// everyone or for this character only.
void ConfigurationStudio::showFieldLive(const QString& sectionKey,
                                        const QString& fieldId) {
    StudioLayoutStore::setHidden(sectionKey, fieldId, false, characterId_);
    StudioLayoutStore::setShown(sectionKey, fieldId, true, characterId_);
    for (FieldSearchEntry& entry : fieldSearch_)
        if (entry.sectionKey == sectionKey && entry.fieldId == fieldId)
            entry.userHidden = false;
    filterSections(search_ ? search_->text() : QString());
    updateOrganizeButtons();
}

QToolButton* ConfigurationStudio::makeShowButton(
        const QString& sectionKey,
        const GrayEngine::ConfigurationFieldSchema& field,
        bool globalScope, QWidget* parent) {
    QToolButton* showButton = new QToolButton(parent);
    showButton->setObjectName(
        QStringLiteral("configurationShow.")
        + (globalScope ? QStringLiteral("global.")
                       : QStringLiteral("character."))
        + field.id);
    showButton->setText(tr("Hidden \u2014 Show"));
    showButton->setAutoRaise(true);
    showButton->setToolTip(tr(
        "%1 is hidden on this page and only appears while a search "
        "matches it. Show brings it back for %2.")
        .arg(field.label, characterId_));
    connect(showButton, &QToolButton::clicked, this,
            [this, sectionKey, fieldId = field.id]() {
        showFieldLive(sectionKey, fieldId);
    });
    showButton->hide();
    return showButton;
}

void ConfigurationStudio::updateOrganizeButtons() {
    for (auto iterator = organizeButtons_.constBegin();
         iterator != organizeButtons_.constEnd(); ++iterator) {
        QPushButton* button = iterator.value();
        if (!button) continue;
        // Count only hidden ids the section still has: a stale id from a
        // removed setting must not advertise a phantom hidden field. The
        // count reflects what this character actually sees.
        QSet<QString> hidden;
        for (const QString& id :
             StudioLayoutStore::hiddenFields(iterator.key()))
            hidden.insert(id);
        for (const QString& id : StudioLayoutStore::hiddenFields(
                 iterator.key(), characterId_))
            hidden.insert(id);
        for (const QString& id : StudioLayoutStore::shownFields(
                 iterator.key(), characterId_))
            hidden.remove(id);
        int count = 0;
        for (const OrganizeField& field : organizeFields_.value(iterator.key()))
            if (hidden.contains(field.id)) ++count;
        button->setText(count > 0
            ? tr("Organize fields… (%1 hidden)").arg(count)
            : tr("Organize fields…"));
    }
}

void ConfigurationStudio::openOrganizeDialog(const QString& sectionKey) {
    const QList<OrganizeField> fields = organizeFields_.value(sectionKey);
    if (fields.isEmpty()) return;
    QSet<QString> sharedHidden;
    for (const QString& id : StudioLayoutStore::hiddenFields(sectionKey))
        sharedHidden.insert(id);
    QSet<QString> characterHidden;
    for (const QString& id :
         StudioLayoutStore::hiddenFields(sectionKey, characterId_))
        characterHidden.insert(id);
    QSet<QString> characterShown;
    for (const QString& id :
         StudioLayoutStore::shownFields(sectionKey, characterId_))
        characterShown.insert(id);
    auto effectivelyHidden = [&](const QString& id) {
        return (sharedHidden.contains(id) || characterHidden.contains(id))
            && !characterShown.contains(id);
    };
    const bool globalScope = sectionKey.startsWith(QStringLiteral("global:"));
    const QString scopePrefix = globalScope ? QStringLiteral("global:")
                                            : QStringLiteral("character:");
    const QString currentSectionId = sectionKey.mid(scopePrefix.size());
    const QList<QPair<QString, QString>>& scopeSections =
        globalScope ? globalSections_ : characterSections_;
    QHash<QString, QString> labels;
    for (const OrganizeField& field : fields) labels.insert(field.id, field.label);

    QDialog dialog(this);
    dialog.setObjectName(QStringLiteral("configurationOrganizeDialog"));
    dialog.setWindowTitle(tr("Organize fields"));
    dialog.setMinimumWidth(460);
    QVBoxLayout* layout = new QVBoxLayout(&dialog);

    QLabel* intro = new QLabel(tr(
        "Drag rows (or use the arrows) to set this page's order. Uncheck "
        "a row to hide it. Select rows and pick a page under \"Move to\" "
        "to show them on another page. Bold rows are values you have "
        "set."), &dialog);
    intro->setWordWrap(true);
    layout->addWidget(intro);

    // The layer being edited: the shared all-characters layout, or this
    // character's own overrides on top of it.
    QHBoxLayout* scopeRow = new QHBoxLayout;
    scopeRow->addWidget(new QLabel(tr("Apply to:"), &dialog));
    QRadioButton* scopeAll = new QRadioButton(tr("All characters"), &dialog);
    scopeAll->setObjectName(QStringLiteral("organizeScopeAll"));
    scopeAll->setChecked(true);
    QRadioButton* scopeCharacter =
        new QRadioButton(tr("Just %1").arg(characterId_), &dialog);
    scopeCharacter->setObjectName(QStringLiteral("organizeScopeCharacter"));
    scopeCharacter->setToolTip(tr(
        "Changes apply only to %1 and override the all-characters "
        "layout for them.").arg(characterId_));
    scopeRow->addWidget(scopeAll);
    scopeRow->addWidget(scopeCharacter);
    scopeRow->addStretch(1);
    layout->addLayout(scopeRow);

    // Rows follow the held mouse button; no Windows drag-and-drop.
    QListWidget* list = new ReorderListWidget(&dialog);
    list->setObjectName(QStringLiteral("organizeFieldList"));
    list->setSelectionMode(QAbstractItemView::ExtendedSelection);
    for (const OrganizeField& field : fields) {
        QListWidgetItem* item = new QListWidgetItem(field.label, list);
        item->setData(Qt::UserRole, field.id);
        item->setToolTip(field.id);
        if (field.customized) {
            QFont font = item->font();
            font.setBold(true);
            item->setFont(font);
        }
        // Rows must never accept drops ONTO themselves: with the default
        // ItemIsDropEnabled a drag released over a row is treated as
        // drop-into and rejected, which made reordering by drag snap
        // back (live-caught 2026-08-23). Drops belong between rows only.
        Qt::ItemFlags flags = item->flags() & ~Qt::ItemIsDropEnabled;
        if (field.required) {
            item->setText(field.label + QStringLiteral(" — ")
                          + tr("required, cannot be hidden"));
            item->setFlags(flags);
        } else {
            item->setFlags(flags | Qt::ItemIsUserCheckable);
            item->setCheckState(sharedHidden.contains(field.id)
                                ? Qt::Unchecked : Qt::Checked);
        }
    }
    // The check column always shows the layer being edited: the shared
    // layout's hides, or what this character actually sees. Switching
    // layers reloads it, so unapplied checkbox edits belong to one layer.
    auto loadCheckStates = [&, list](bool allCharacters) {
        for (int row = 0; row < list->count(); ++row) {
            QListWidgetItem* item = list->item(row);
            if (!(item->flags() & Qt::ItemIsUserCheckable)) continue;
            const QString id = item->data(Qt::UserRole).toString();
            const bool hiddenNow = allCharacters
                ? sharedHidden.contains(id) : effectivelyHidden(id);
            item->setCheckState(hiddenNow ? Qt::Unchecked : Qt::Checked);
        }
    };
    connect(scopeAll, &QRadioButton::toggled, &dialog,
            [loadCheckStates](bool checked) {
        loadCheckStates(checked);
    });

    QHBoxLayout* listRow = new QHBoxLayout;
    listRow->addWidget(list, 1);
    QVBoxLayout* moveColumn = new QVBoxLayout;
    QToolButton* moveUp = new QToolButton(&dialog);
    moveUp->setObjectName(QStringLiteral("organizeMoveUp"));
    moveUp->setArrowType(Qt::UpArrow);
    moveUp->setToolTip(tr("Move the selected field up"));
    QToolButton* moveDown = new QToolButton(&dialog);
    moveDown->setObjectName(QStringLiteral("organizeMoveDown"));
    moveDown->setArrowType(Qt::DownArrow);
    moveDown->setToolTip(tr("Move the selected field down"));
    moveColumn->addStretch(1);
    moveColumn->addWidget(moveUp);
    moveColumn->addWidget(moveDown);
    moveColumn->addStretch(1);
    listRow->addLayout(moveColumn);
    layout->addLayout(listRow, 1);
    auto shiftSelected = [list](int delta) {
        const int row = list->currentRow();
        const int target = row + delta;
        if (row < 0 || target < 0 || target >= list->count()) return;
        QListWidgetItem* item = list->takeItem(row);
        list->insertItem(target, item);
        list->setCurrentRow(target);
    };
    connect(moveUp, &QToolButton::clicked,
            &dialog, [shiftSelected]() { shiftSelected(-1); });
    connect(moveDown, &QToolButton::clicked,
            &dialog, [shiftSelected]() { shiftSelected(1); });

    QHash<QString, QString> pendingMoves;
    QHBoxLayout* moveRow = new QHBoxLayout;
    moveRow->addWidget(new QLabel(tr("Move to:"), &dialog));
    QComboBox* moveTarget = new QComboBox(&dialog);
    moveTarget->setObjectName(QStringLiteral("organizeMoveTarget"));
    for (const auto& section : scopeSections)
        if (section.first != currentSectionId)
            moveTarget->addItem(section.second, section.first);
    QPushButton* moveButton = new QPushButton(tr("Move selected"), &dialog);
    moveButton->setObjectName(QStringLiteral("organizeMoveButton"));
    moveButton->setToolTip(tr(
        "Show the selected fields on the chosen page instead of this "
        "one. Only where they appear changes — the settings themselves "
        "are untouched."));
    moveRow->addWidget(moveTarget, 1);
    moveRow->addWidget(moveButton);
    layout->addLayout(moveRow);
    if (moveTarget->count() == 0) {
        moveTarget->setEnabled(false);
        moveButton->setEnabled(false);
    }
    connect(moveButton, &QPushButton::clicked, &dialog,
            [list, moveTarget, &pendingMoves, &labels]() {
        const QString targetId = moveTarget->currentData().toString();
        const QString targetLabel = moveTarget->currentText();
        if (targetId.isEmpty()) return;
        const QList<QListWidgetItem*> selected = list->selectedItems();
        for (QListWidgetItem* item : selected) {
            const QString id = item->data(Qt::UserRole).toString();
            pendingMoves.insert(id, targetId);
            item->setText(labels.value(id) + QStringLiteral(" → ")
                          + targetLabel);
            item->setFlags(Qt::NoItemFlags);
        }
    });

    QDialogButtonBox* buttons = new QDialogButtonBox(
        QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(buttons);

    if (dialog.exec() != QDialog::Accepted) return;

    const bool allCharacters = scopeAll->isChecked();
    const QString layerCharacter =
        allCharacters ? QString() : characterId_;
    QStringList layerHidden;
    QStringList layerShown;
    QStringList newOrder;
    QStringList newlyHiddenHere;      // fields this character loses now
    bool anyVisualUnhide = false;
    for (int row = 0; row < list->count(); ++row) {
        QListWidgetItem* item = list->item(row);
        const QString id = item->data(Qt::UserRole).toString();
        if (pendingMoves.contains(id)) continue;
        newOrder.append(id);
        if (!(item->flags() & Qt::ItemIsUserCheckable)) continue;
        const bool unchecked = item->checkState() == Qt::Unchecked;
        if (allCharacters) {
            if (unchecked) layerHidden.append(id);
        } else {
            if (unchecked && !sharedHidden.contains(id))
                layerHidden.append(id);
            if (!unchecked && sharedHidden.contains(id))
                layerShown.append(id);
        }
        // Visual deltas compare what this character sees before/after:
        // an all-characters hide beaten by this character's own "shown"
        // marker changes nothing on screen here.
        const bool wasHiddenHere = effectivelyHidden(id);
        const bool hiddenHereNow = allCharacters
            ? (unchecked ? !characterShown.contains(id)
                         : characterHidden.contains(id))
            : unchecked;
        if (hiddenHereNow && !wasHiddenHere) newlyHiddenHere.append(id);
        if (!hiddenHereNow && wasHiddenHere) anyVisualUnhide = true;
    }

    QStringList builtOrder;
    QSet<QString> listedIds;
    for (const OrganizeField& field : fields) {
        if (pendingMoves.contains(field.id)) continue;
        builtOrder.append(field.id);
        listedIds.insert(field.id);
    }
    const bool orderChanged = newOrder != builtOrder;
    const bool anyMoves = !pendingMoves.isEmpty();
    auto restrict = [&listedIds](const QSet<QString>& ids) {
        QSet<QString> result;
        for (const QString& id : ids)
            if (listedIds.contains(id)) result.insert(id);
        return result;
    };
    QSet<QString> newHiddenSet;
    for (const QString& id : layerHidden) newHiddenSet.insert(id);
    QSet<QString> newShownSet;
    for (const QString& id : layerShown) newShownSet.insert(id);
    const bool layerChanged = allCharacters
        ? newHiddenSet != restrict(sharedHidden)
        : (newHiddenSet != restrict(characterHidden)
           || newShownSet != restrict(characterShown));
    if (!orderChanged && !anyMoves && !layerChanged) return;

    // Only an explicit reorder starts pinning the order; keeping it
    // unstored leaves future new fields in their natural positions.
    const QStringList storeOrder =
        (orderChanged
         || !StudioLayoutStore::fieldOrder(sectionKey, layerCharacter)
                 .isEmpty())
            ? newOrder : QStringList();
    auto applyLayout = [&]() {
        for (auto iterator = pendingMoves.constBegin();
             iterator != pendingMoves.constEnd(); ++iterator)
            StudioLayoutStore::moveField(iterator.key(), iterator.value(),
                                         sectionKey,
                                         scopePrefix + iterator.value(),
                                         layerCharacter);
        StudioLayoutStore::setLayout(sectionKey, layerHidden, storeOrder,
                                     layerCharacter, layerShown);
    };

    // Extra hides apply in place; a reorder, an unhide, or a move needs
    // the page rebuilt, which goes through the standard unsaved-changes
    // prompt so organizing can never silently cost the user pending edits.
    if (!orderChanged && !anyVisualUnhide && !anyMoves) {
        applyLayout();
        for (FieldSearchEntry& entry : fieldSearch_)
            if (entry.sectionKey == sectionKey
                    && newlyHiddenHere.contains(entry.fieldId))
                entry.userHidden = true;
        filterSections(search_ ? search_->text() : QString());
        updateOrganizeButtons();
        return;
    }

    if (isDirty()) {
        UnsavedDecision decision = UnsavedDecision::Cancel;
        if (unsavedPrompt_) decision = unsavedPrompt_();
        else {
            QMessageBox box(QMessageBox::Question, tr("Unsaved changes"),
                tr("Applying the new field layout redraws this page. Save "
                   "changes first?"),
                QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel,
                this);
            const int answer = box.exec();
            decision = answer == QMessageBox::Save ? UnsavedDecision::Save
                     : answer == QMessageBox::Discard ? UnsavedDecision::Discard
                                                      : UnsavedDecision::Cancel;
        }
        if (decision == UnsavedDecision::Cancel) return;
        applyLayout();
        if (decision == UnsavedDecision::Save) {
            saveEdits();    // reloads and restores the section on success
            return;
        }
    } else {
        applyLayout();
    }
    const QString returnTo = selectedSectionKey();
    load();
    restoreSectionSelection(returnTo);
}


QString ConfigurationStudio::selectedSectionKey() const {
    const QListWidgetItem* item = sections_ ? sections_->currentItem() : nullptr;
    return item ? item->data(Qt::UserRole + 2).toString() : QString();
}

void ConfigurationStudio::restoreSectionSelection(const QString& key) {
    if (key.isEmpty() || !sections_) return;
    for (int row = 0; row < sections_->count(); ++row) {
        if (sections_->item(row)->data(Qt::UserRole + 2).toString() == key) {
            sections_->setCurrentRow(row);
            return;
        }
    }
}

void ConfigurationStudio::updateScopeIndicator() {
    const QListWidgetItem* item = sections_ ? sections_->currentItem() : nullptr;
    const bool global = item && item->data(Qt::UserRole + 3).toBool();
    if (scopeLabel_)
        scopeLabel_->setText(global ? tr("Scope: Global") : tr("Character:"));
    // Standalone (guild-selection) mode: the character selector is the
    // ONLY way to move between characters, so it must never disappear —
    // hiding it on Global sections locked the standalone Studio to the
    // opening character (live-caught 2026-08-23).
    if (characterSelector_)
        characterSelector_->setVisible(!global || guildSelectionMode_);
    const bool showHunt = !global || guildSelectionMode_;
    for (QWidget* widget : QList<QWidget*>{huntLabel_, huntSelector_, addHunt_,
                                           renameHunt_, removeHunt_}) {
        if (widget) widget->setVisible(showHunt);
    }
}

namespace {

// The user's copy contract (2026-08-29): entries are the item's
// adjective and noun exactly as Gear records them — no verification,
// no reformatting. Wrong in Gear stays wrong here; Gear is the master.
QString gearEntryName(const GrayEngine::GearConfigurationItem& item) {
    const QString adjective = item.adjective.trimmed();
    const QString noun = item.noun.trimmed();
    if (noun.isEmpty()) return {};
    return adjective.isEmpty() ? noun
                               : adjective + QLatin1Char(' ') + noun;
}

} // namespace

QVariant ConfigurationStudio::currentFieldValue(const QString& fieldId) const {
    const QString key = QStringLiteral("character:") + fieldId;
    const auto it = bindings_.constFind(key);
    if (it != bindings_.constEnd()) {
        const QVariant edited = editorValue(it.value());
        if (edited.isValid()) return edited;
        return it.value().original.hasLocalOverride
            ? it.value().original.localValue
            : it.value().original.effectiveValue;
    }
    const auto value = characterSnapshot_.values.value(fieldId);
    return value.hasLocalOverride ? value.localValue : value.effectiveValue;
}

bool ConfigurationStudio::applyStructuredFieldValue(
        const QString& fieldId, const QVariant& value, QString* whyNot) {
    const QString key = QStringLiteral("character:") + fieldId;
    ensureSectionBuilt(pendingFieldSection_.value(key));
    if (!bindings_.contains(key)) {
        if (whyNot) {
            *whyNot = tr("its field is hidden on this page — restore it "
                         "with Organize fields first");
        }
        return false;
    }
    Binding& binding = bindings_[key];
    SchemaValueEditor* editor =
        qobject_cast<SchemaValueEditor*>(binding.editor);
    if (!editor) {
        if (whyNot) {
            *whyNot = tr("its field is hidden on this page — restore it "
                         "with Organize fields first");
        }
        return false;
    }
    editor->setOverrideControl(true, true);
    editor->setValue(value);
    fieldEdited();
    return true;
}

void ConfigurationStudio::autoFillStandardGearSet() {
    if (!gearProvider_) return;
    const GrayEngine::GearConfigurationParseResult gear =
        gearProvider_(characterId_);
    if (!gear.ok) {
        QMessageBox::warning(this, tr("Auto-fill standard gear set"),
            tr("Could not load the saved Gear configuration: %1")
                .arg(gear.error));
        return;
    }
    QVariantList entries;
    QSet<QString> seen;
    for (const GrayEngine::GearConfigurationItem& item :
         gear.configuration.items) {
        const QString category = item.category.trimmed().toLower();
        if (category != QStringLiteral("armor")
                && category != QStringLiteral("shield")
                && category != QStringLiteral("brawling"))
            continue;
        const QString name = gearEntryName(item);
        if (name.isEmpty()) continue;
        const QString key = name.toLower();
        if (seen.contains(key)) continue;
        seen.insert(key);
        entries.append(name);
    }
    QVariant current = currentFieldValue(QStringLiteral("gear_sets"));
    QVariantMap sets = current.toMap();
    sets.insert(QStringLiteral("standard"), entries);
    QString whyNot;
    if (!applyStructuredFieldValue(QStringLiteral("gear_sets"),
                                   sets, &whyNot)) {
        QMessageBox::warning(this, tr("Auto-fill standard gear set"),
            tr("Could not fill the standard gear set: %1.").arg(whyNot));
        return;
    }
    QMessageBox::information(this, tr("Auto-fill standard gear set"),
        tr("The standard gear set now lists %1 items copied from Gear "
           "(armor, shields, brawling). Review it, then click "
           "Save Changes.").arg(entries.size()));
}

void ConfigurationStudio::autoFillWeaponTraining() {
    if (!gearProvider_) return;
    if (!weaponAppraiser_) {
        QMessageBox::information(this, tr("Auto-fill weapon training"),
            tr("This needs a live game session: it appraises each weapon "
               "in game to learn which skill it trains. Open the Studio "
               "from a logged-in character and try again."));
        return;
    }
    const GrayEngine::GearConfigurationParseResult gear =
        gearProvider_(characterId_);
    if (!gear.ok) {
        QMessageBox::warning(this, tr("Auto-fill weapon training"),
            tr("Could not load the saved Gear configuration: %1")
                .arg(gear.error));
        return;
    }
    WeaponList weapons;
    QSet<QString> seen;
    for (const GrayEngine::GearConfigurationItem& item :
         gear.configuration.items) {
        if (item.category.trimmed().toLower() != QStringLiteral("weapon"))
            continue;
        const QString name = gearEntryName(item);
        if (name.isEmpty() || seen.contains(name.toLower())) continue;
        seen.insert(name.toLower());
        weapons.append(qMakePair(name, item.swappable));
    }
    if (weapons.isEmpty()) {
        QMessageBox::information(this, tr("Auto-fill weapon training"),
            tr("The saved Gear page lists no weapons."));
        return;
    }
    QPointer<ConfigurationStudio> guard(this);
    QString error;
    const bool started = weaponAppraiser_(
        weapons,
        [guard](QMap<QString, QString> training, QStringList notes) {
            if (guard) guard->finishWeaponTraining(training, notes);
        },
        [guard](QString message) {
            if (guard) {
                QMessageBox::warning(guard,
                    tr("Auto-fill weapon training"), message);
            }
        },
        &error);
    if (!started) {
        QMessageBox::warning(this, tr("Auto-fill weapon training"),
            error.isEmpty() ? tr("The appraisal could not start.") : error);
    }
}

void ConfigurationStudio::finishWeaponTraining(
        const QMap<QString, QString>& training, const QStringList& notes) {
    QVariantMap map;
    for (auto it = training.constBegin(); it != training.constEnd(); ++it)
        map.insert(it.key(), it.value());
    QString whyNot;
    if (!applyStructuredFieldValue(QStringLiteral("weapon_training"),
                                   map, &whyNot)) {
        QMessageBox::warning(this, tr("Auto-fill weapon training"),
            tr("Could not fill Weapon training: %1.").arg(whyNot));
        return;
    }
    QStringList lines;
    for (auto it = training.constBegin(); it != training.constEnd(); ++it)
        lines.append(QStringLiteral("%1: %2").arg(it.key(), it.value()));
    if (!notes.isEmpty()) {
        lines.append(QString());
        lines.append(notes);
    }
    QMessageBox::information(this, tr("Auto-fill weapon training"),
        lines.join(QLatin1Char('\n')) + QStringLiteral("\n\n")
            + tr("Review the map, then click Save Changes."));
}

void ConfigurationStudio::rebuildEdits() {
    globalEdits_.clear();
    characterEdits_.clear();
    QList<GrayEngine::ConfigurationValidationIssue> allIssues;
    for (auto iterator = bindings_.constBegin(); iterator != bindings_.constEnd();
         ++iterator) {
        const Binding& binding = iterator.value();
        const QVariant current = editorValue(binding);
        QList<GrayEngine::ConfigurationEdit>& edits =
            binding.scopeId == QStringLiteral("global")
                ? globalEdits_ : characterEdits_;
        const QString parkedId =
            GrayEngine::parkedConfigurationId(binding.field.id);
        SchemaValueEditor* structured =
            qobject_cast<SchemaValueEditor*>(binding.editor);
        if (!current.isValid()) {
            if (binding.original.hasLocalOverride)
                edits.append({binding.field.id, QVariant(), true});
            // "Set a custom value" unchecked: a value the scope had, or
            // one typed in now, is parked beside the setting instead of
            // being thrown away (Brachius 2026-09-29).
            if (structured) {
                const QVariant raw = structured->rawValue();
                // Only a value the scope had, or one the user worked on
                // here; an untouched default is never parked.
                const bool worthKeeping = raw.isValid()
                    && (binding.original.hasLocalOverride
                        || binding.original.hasParkedValue
                        || (structured->touched()
                            && raw != binding.original.effectiveValue));
                if (worthKeeping
                        && (!binding.original.hasParkedValue
                            || raw != binding.original.parkedValue)) {
                    edits.append({parkedId, raw, false});
                }
            }
            if (binding.field.required
                    && binding.scopeId != QStringLiteral("global")) {
                allIssues.append({binding.field.id, QStringLiteral("required"),
                    tr("%1 is required for this character.")
                        .arg(binding.field.label)});
            }
        } else {
            if (!binding.original.hasLocalOverride
                    || current != binding.original.localValue) {
                edits.append({binding.field.id, current, false});
            }
            if (binding.original.hasParkedValue)
                edits.append({parkedId, QVariant(), true});
        }
    }
    // Ten windows share engine.yaml: another window saves it, then a
    // script starting in THIS window re-reads it, and the Studio's copy is
    // behind the service's. The edits are per-field diffs, so they ride
    // onto the current revision; "Reload before saving" used to block the
    // save and the only way out threw the typing away (Brachius 2026-09-28).
    rebaseOnCurrentRevision();
    if (!globalEdits_.isEmpty()) {
        allIssues.append(service_->validate(
            QStringLiteral("global"), globalSnapshot_.revision, globalEdits_));
    }
    if (!characterEdits_.isEmpty()) {
        allIssues.append(service_->validate(
            currentCharacterScopeId(),
            characterSnapshot_.revision, characterEdits_));
    }
    applyValidation(allIssues);
    updateActionState();
}

void ConfigurationStudio::rebaseOnCurrentRevision() {
    if (!service_) return;
    QString error;
    const auto global = service_->snapshot(QStringLiteral("global"), &error);
    if (!error.isEmpty()) return;
    const auto character = service_->snapshot(currentCharacterScopeId(), &error);
    if (!error.isEmpty()) return;
    if (global.revision == globalSnapshot_.revision
            && character.revision == characterSnapshot_.revision)
        return;
    appendTiming(QStringLiteral(
        "rebase|character=%1|global %2 -> %3|character %4 -> %5")
        .arg(characterId_).arg(globalSnapshot_.revision).arg(global.revision)
        .arg(characterSnapshot_.revision).arg(character.revision));
    // Only the revision moves: the bindings keep the values the pages were
    // built from, so "touched" still means touched by the user, and the
    // fields left alone keep what the other window wrote. The reload after
    // Save refreshes every page.
    globalSnapshot_.revision = global.revision;
    characterSnapshot_.revision = character.revision;
}

bool ConfigurationStudio::isStale() const {
    if (!service_) return false;
    QString error;
    const auto global = service_->snapshot(QStringLiteral("global"), &error);
    if (!error.isEmpty()) return true;
    const auto character = service_->snapshot(currentCharacterScopeId(), &error);
    if (!error.isEmpty()) return true;
    return global.revision != globalSnapshot_.revision
        || character.revision != characterSnapshot_.revision;
}

void ConfigurationStudio::applyValidation(
        const QList<GrayEngine::ConfigurationValidationIssue>& issues) {
    QStringList messages;
    for (const auto& issue : issues)
        if (!issue.message.isEmpty() && !messages.contains(issue.message))
            messages.append(issue.message);
    validation_->setText(messages.join(QLatin1Char('\n')));
}

void ConfigurationStudio::updateActionState() {
    save_->setEnabled(isDirty() && validation_->text().isEmpty());
}

void ConfigurationStudio::overwriteFromYaml() {
    bool confirmed = false;
    if (yamlConfirmation_) {
        confirmed = yamlConfirmation_(service_->documentPath());
    } else {
        confirmed = QMessageBox::warning(
            this, tr("Overwrite settings from YAML"),
            tr("This replaces every Global and Character setting shown in "
               "Configuration Studio with the contents of:\n\n%1\n\n"
               "This applies to all sections, all fields, and all characters. "
               "Unsaved Studio changes will be discarded. Continue?")
                .arg(QDir::toNativeSeparators(service_->documentPath())),
            QMessageBox::Yes | QMessageBox::No,
            QMessageBox::No) == QMessageBox::Yes;
    }
    if (!confirmed) return;
    const auto result = service_->reload();
    if (!result.loaded) {
        validation_->setText(result.error.isEmpty()
            ? tr("Settings could not be overwritten from YAML.")
            : result.error);
        return;
    }
    if (load()) emit configurationChanged();
}

bool ConfigurationStudio::saveScope(
        const QString& scopeId,
        const QList<GrayEngine::ConfigurationEdit>& edits) {
    if (edits.isEmpty()) return true;
    QString error;
    const auto fresh = service_->snapshot(scopeId, &error);
    if (!error.isEmpty()) {
        validation_->setText(error);
        return false;
    }
    const auto result = service_->commit(scopeId, fresh.revision, edits);
    if (!result.committed) {
        if (!result.issues.isEmpty()) applyValidation(result.issues);
        else validation_->setText(result.error.isEmpty()
                                  ? tr("Configuration could not be saved.")
                                  : result.error);
        return false;
    }
    return true;
}

bool ConfigurationStudio::saveEdits() {
    const QString returnTo = selectedSectionKey();
    QElapsedTimer total;
    total.start();
    QElapsedTimer stage;
    stage.start();
    rebuildEdits();
    const qint64 validateMs = stage.restart();
    if (!validation_->text().isEmpty()) return false;
    const auto global = globalEdits_;
    const auto character = characterEdits_;
    if (!saveScope(QStringLiteral("global"), global)) return false;
    if (!saveScope(currentCharacterScopeId(), character))
        return false;
    const qint64 commitMs = stage.restart();
    for (ConfigurationStudioPage* page : structuredPages_) {
        QString error;
        if (page && !page->saveChanges(&error)) {
            validation_->setText(error.isEmpty()
                ? tr("A structured configuration page could not be saved.")
                : error);
            updateActionState();
            return false;
        }
    }
    const qint64 structuredMs = stage.restart();
    appendTiming(QStringLiteral(
        "save|character=%1|validate=%2ms|commit=%3ms|structured-pages=%4ms|"
        "then reload (next load line)|so-far=%5ms")
        .arg(characterId_).arg(validateMs).arg(commitMs).arg(structuredMs)
        .arg(total.elapsed()));
    if (!load()) return false;
    restoreSectionSelection(returnTo);
    emit configurationChanged();
    return true;
}

QJsonObject ConfigurationStudio::pendingDocument(QString* error) const {
    if (error) error->clear();
    QJsonObject document = service_->previewDocument(
        QStringLiteral("global"), globalEdits_);
    document = service_->previewDocument(
        currentCharacterScopeId(), characterEdits_, &document);
    if (structuredPages_.isEmpty()) return document;
    QJsonObject characters =
        document.value(QStringLiteral("characters")).toObject();
    QJsonObject characterRoot = characters.value(characterId_).toObject();
    for (ConfigurationStudioPage* page : structuredPages_) {
        QString pageError;
        if (page && !page->applyPendingTo(&characterRoot, &pageError)) {
            if (error) *error = pageError;
            return QJsonObject();
        }
    }
    characters.insert(characterId_, characterRoot);
    document.insert(QStringLiteral("characters"), characters);
    return document;
}

void ConfigurationStudio::discardEdits() {
    const QString returnTo = selectedSectionKey();
    load();
    restoreSectionSelection(returnTo);
}

bool ConfigurationStudio::saveWithCheck() {
    rebuildEdits();
    if (!validation_->text().isEmpty()) return false;
    if (!saveValidator_) return saveEdits();
    QElapsedTimer timer;
    timer.start();
    QString error;
    const QJsonObject document = pendingDocument(&error);
    if (!error.isEmpty()) {
        validation_->setText(error);
        updateActionState();
        return false;
    }
    // A line starting with "warning: " is advice (a tool that never gets
    // repaired, a dance weapon): shown under the problems when the dialog
    // opens, never a reason to open it (Brachius 2026-09-27).
    const QStringList findings = saveValidator_(document, characterId_);
    const QString warningPrefix = QStringLiteral("warning: ");
    QStringList problems;
    QStringList warnings;
    for (const QString& line : findings) {
        if (line.startsWith(warningPrefix)) warnings.append(line.mid(warningPrefix.size()));
        else problems.append(line);
    }
    appendTiming(QStringLiteral("save-check|character=%1|problems=%2|warnings=%3|%4ms")
                 .arg(characterId_).arg(problems.size()).arg(warnings.size())
                 .arg(timer.elapsed()));
    if (problems.isEmpty()) {
        // Warnings alone never block: the save goes through and the
        // warnings stay readable in the message line (Brachius 2026-09-27).
        const bool saved = saveEdits();
        if (saved && !warnings.isEmpty()) {
            validation_->setText(
                (warnings.size() == 1
                     ? tr("Saved with 1 warning:")
                     : tr("Saved with %1 warnings:").arg(warnings.size()))
                + QLatin1Char('\n') + warnings.join(QLatin1Char('\n')));
        }
        return saved;
    }

    SaveCheckDecision decision = SaveCheckDecision::Cancel;
    if (saveCheckPrompt_) decision = saveCheckPrompt_(findings);
    else {
        QDialog dialog(this);
        dialog.setObjectName(QStringLiteral("configurationSaveCheck"));
        dialog.setWindowTitle(tr("Configuration check"));
        dialog.resize(900, 520);
        QVBoxLayout* layout = new QVBoxLayout(&dialog);
        QLabel* heading = new QLabel(
            problems.size() == 1
                ? tr("1 setting looks wrong. Save anyway?")
                : tr("%1 settings look wrong. Save anyway?").arg(problems.size()),
            &dialog);
        QFont bold = heading->font();
        bold.setBold(true);
        heading->setFont(bold);
        layout->addWidget(heading);
        QPlainTextEdit* list = new QPlainTextEdit(&dialog);
        list->setObjectName(QStringLiteral("configurationSaveCheckList"));
        list->setReadOnly(true);
        list->setLineWrapMode(QPlainTextEdit::WidgetWidth);
        QString text = problems.join(QLatin1Char('\n'));
        if (!warnings.isEmpty()) {
            text += QStringLiteral("\n\n") + tr("Also worth a look:")
                + QLatin1Char('\n') + warnings.join(QLatin1Char('\n'));
        }
        list->setPlainText(text);
        layout->addWidget(list, 1);
        QDialogButtonBox* buttons = new QDialogButtonBox(&dialog);
        QPushButton* saveAnyway = buttons->addButton(
            tr("Save anyway"), QDialogButtonBox::AcceptRole);
        QPushButton* cancel = buttons->addButton(
            tr("Cancel"), QDialogButtonBox::RejectRole);
        QPushButton* discard = buttons->addButton(
            tr("Discard changes"), QDialogButtonBox::DestructiveRole);
        cancel->setDefault(true);
        connect(saveAnyway, &QPushButton::clicked, &dialog,
                [&decision, &dialog]() {
            decision = SaveCheckDecision::SaveAnyway;
            dialog.accept();
        });
        connect(cancel, &QPushButton::clicked, &dialog, &QDialog::reject);
        connect(discard, &QPushButton::clicked, &dialog,
                [&decision, &dialog]() {
            decision = SaveCheckDecision::Discard;
            dialog.accept();
        });
        layout->addWidget(buttons);
        dialog.exec();
    }
    if (decision == SaveCheckDecision::SaveAnyway) return saveEdits();
    if (decision == SaveCheckDecision::Discard) discardEdits();
    return false;
}

void ConfigurationStudio::changeCharacter(const QString& characterId) {
    if (!resolveUnsavedChanges(tr("Save changes before switching characters?"))) {
        loading_ = true;
        characterSelector_->setCurrentText(characterId_);
        loading_ = false;
        return;
    }
    characterId_ = characterId;
    // Hunt names belong to one character; a new character opens on its
    // own settings.
    huntId_.clear();
    load();
}

void ConfigurationStudio::closeEvent(QCloseEvent* event) {
    if (!isDirty()) {
        event->accept();
        return;
    }
    UnsavedDecision decision = UnsavedDecision::Cancel;
    if (unsavedPrompt_) decision = unsavedPrompt_();
    else {
        QMessageBox box(QMessageBox::Question, tr("Unsaved changes"),
            tr("Configuration Studio has unsaved changes."),
            QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel,
            this);
        const int answer = box.exec();
        decision = answer == QMessageBox::Save ? UnsavedDecision::Save
                 : answer == QMessageBox::Discard ? UnsavedDecision::Discard
                                                  : UnsavedDecision::Cancel;
    }
    if (decision == UnsavedDecision::Discard) {
        // Closing only hides this window and the next open reuses it, so
        // the edits must really go: left in place they came back on
        // reopen and every close asked again (Brachius 2026-10-04).
        discardEdits();
        event->accept();
    }
    else if (decision == UnsavedDecision::Save && saveEdits()) event->accept();
    else event->ignore();
}
