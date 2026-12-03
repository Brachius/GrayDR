#include "../engine/configurationservice.h"
#include "../gui/configurationstudio.h"
#include "../gui/schemavalueeditor.h"

#include <QComboBox>
#include <QCheckBox>
#include <QCloseEvent>
#include <QCoreApplication>
#include <QDir>
#include <QDoubleValidator>
#include <QGroupBox>
#include <QHelpEvent>
#include <QJsonArray>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPixmap>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QStackedWidget>
#include <QToolTip>
#include <QTreeWidget>
#include <QWheelEvent>
#include <QtTest>

using namespace GrayEngine;

namespace {

ConfigurationFieldSchema field(
        const QString& id, const QString& section, const QString& label,
        ConfigurationFieldType type, ConfigurationFieldScope scope,
        const QVariant& defaultValue, int order) {
    ConfigurationFieldSchema result;
    result.id = id;
    result.sectionId = section;
    result.sectionLabel = label;
    result.sectionOrder = order;
    result.fieldOrder = order;
    result.label = id.section(QLatin1Char('.'), -1);
    result.helpText = QStringLiteral("Description for %1").arg(id);
    result.type = type;
    result.scope = scope;
    result.defaultValue = defaultValue;
    if (type == ConfigurationFieldType::Integer
            || type == ConfigurationFieldType::Number) {
        result.minimum = 0;
        result.maximum = 100;
    }
    return result;
}

class FakeConfigurationService final : public ConfigurationService {
public:
    FakeConfigurationService() {
        fields_ = {
            field(QStringLiteral("commands.script_prefix"),
                  QStringLiteral("commands"), QStringLiteral("Commands"),
                  ConfigurationFieldType::Text,
                  ConfigurationFieldScope::GlobalOnly,
                  QStringLiteral("."), 10),
            field(QStringLiteral("logging.normal_enabled"),
                  QStringLiteral("logging"), QStringLiteral("Logging"),
                  ConfigurationFieldType::Boolean,
                  ConfigurationFieldScope::GlobalAndCharacter, true, 20),
            field(QStringLiteral("combat.retreat_health"),
                  QStringLiteral("combat"), QStringLiteral("Combat"),
                  ConfigurationFieldType::Integer,
                  ConfigurationFieldScope::GlobalAndCharacter, 35, 30),
            field(QStringLiteral("combat.loop_tick"),
                  QStringLiteral("combat"), QStringLiteral("Combat"),
                  ConfigurationFieldType::Number,
                  ConfigurationFieldScope::GlobalAndCharacter, 0.1, 31),
            field(QStringLiteral("character.home_town"),
                  QStringLiteral("character"), QStringLiteral("Character"),
                  ConfigurationFieldType::Text,
                  ConfigurationFieldScope::CharacterOnly,
                  QVariant(), 40)
        };
        fields_[3].valueSchema = QJsonObject{
            {QStringLiteral("type"), QStringLiteral("number")},
            {QStringLiteral("minimum"), 0.0}
        };
        fields_.last().hasDefault = false;
        fields_.last().required = true;
        ConfigurationFieldSchema training = field(
            QStringLiteral("activities.trading_train"),
            QStringLiteral("trading-training"),
            QStringLiteral("Trading Training"),
            ConfigurationFieldType::Structured,
            ConfigurationFieldScope::CharacterOnly,
            QVariantMap(), 50);
        training.label = QStringLiteral("Trader pouch and task training");
        training.valueSchema = QJsonObject{
            {QStringLiteral("type"), QStringLiteral("object")},
            {QStringLiteral("properties"), QJsonObject{
                {QStringLiteral("cambrinth_invoke_exact_amount"),
                 QJsonObject{{QStringLiteral("type"), QStringLiteral("boolean")},
                             {QStringLiteral("label"),
                              QStringLiteral("Invoke exact cambrinth amount")}}},
                {QStringLiteral("profit_pouch_containers"),
                 QJsonObject{{QStringLiteral("type"), QStringLiteral("array")},
                             {QStringLiteral("label"),
                              QStringLiteral("Profit-pouch containers")},
                             {QStringLiteral("items"),
                              QJsonObject{{QStringLiteral("type"),
                                           QStringLiteral("string")}}}}}}}};
        fields_.append(training);
        for (int index = 0; index < 18; ++index) {
            ConfigurationFieldSchema extra = field(
                QStringLiteral("logging.tooltip_probe_%1").arg(index),
                QStringLiteral("logging"), QStringLiteral("Logging"),
                ConfigurationFieldType::Boolean,
                ConfigurationFieldScope::GlobalAndCharacter, false,
                100 + index);
            fields_.append(extra);
        }
        global_.insert(QStringLiteral("logging.normal_enabled"), false);
        global_.insert(QStringLiteral("combat.retreat_health"), 42);
        global_.insert(QStringLiteral("combat.loop_tick"), 0.5);
        character_.insert(QStringLiteral("character.home_town"),
                          QStringLiteral("Shard"));
        character_.insert(QStringLiteral("activities.trading_train"),
                          QVariantMap{
                              {QStringLiteral("cambrinth_invoke_exact_amount"), true},
                              {QStringLiteral("profit_pouch_containers"),
                               QStringList{QStringLiteral("rucksack")}}});
    }

    ConfigurationReloadResult reload() override {
        ++reloadCount;
        ConfigurationReloadResult result;
        result.loaded = true;
        result.revision = ++revision_;
        return result;
    }

    ConfigurationScopeSnapshot snapshot(
            const QString& scopeId, QString* error) override {
        if (error) error->clear();
        ConfigurationScopeSnapshot result;
        result.scopeId = scopeId;
        result.scopeLabel = scopeId;
        result.revision = revision_;
        const bool globalScope = scopeId == QStringLiteral("global");
        for (const ConfigurationFieldSchema& schema : fields_) {
            if (globalScope
                    && schema.scope == ConfigurationFieldScope::CharacterOnly)
                continue;
            if (!globalScope
                    && schema.scope == ConfigurationFieldScope::GlobalOnly)
                continue;
            result.fields.append(schema);
            EffectiveConfigurationValue value;
            const bool hasGlobal = global_.contains(schema.id);
            const bool hasCharacter = character_.contains(schema.id);
            const bool hasLocal = globalScope ? hasGlobal : hasCharacter;
            value.hasLocalOverride = hasLocal;
            if (hasLocal)
                value.localValue = globalScope ? global_.value(schema.id)
                                               : character_.value(schema.id);
            value.hasGlobalValue = !globalScope && hasGlobal;
            if (value.hasGlobalValue) {
                value.globalValue = global_.value(schema.id);
                value.inheritedValue = value.globalValue;
                value.inheritedSourceLabel = QStringLiteral("Global");
            } else if (!hasLocal && schema.hasDefault) {
                value.inheritedValue = schema.defaultValue;
                value.inheritedSourceLabel = QStringLiteral("Default");
            }
            if (hasLocal) value.effectiveValue = value.localValue;
            else if (!globalScope && hasGlobal)
                value.effectiveValue = global_.value(schema.id);
            else if (schema.hasDefault) value.effectiveValue = schema.defaultValue;
            result.values.insert(schema.id, value);
        }
        return result;
    }

    QList<ConfigurationValidationIssue> validate(
            const QString&, quint64,
            const QList<ConfigurationEdit>& edits) override {
        QList<ConfigurationValidationIssue> issues;
        for (const ConfigurationEdit& edit : edits) {
            if (edit.fieldId == QStringLiteral("combat.retreat_health")
                    && !edit.removeOverride && edit.value.toInt() > 90) {
                issues.append({edit.fieldId, QStringLiteral("range"),
                    QStringLiteral("Retreat health must not exceed 90.")});
            }
        }
        return issues;
    }

    ConfigurationCommitResult commit(
            const QString& scopeId, quint64 baseRevision,
            const QList<ConfigurationEdit>& edits) override {
        if (baseRevision != revision_)
            return {false, true, revision_, {}, QStringLiteral("conflict")};
        QHash<QString, QVariant>& target = scopeId == QStringLiteral("global")
            ? global_ : character_;
        for (const ConfigurationEdit& edit : edits) {
            if (edit.removeOverride) target.remove(edit.fieldId);
            else target.insert(edit.fieldId, edit.value);
        }
        committedScopes.append(scopeId);
        committedEdits.append(edits);
        return {true, false, ++revision_, {}, QString()};
    }

    QStringList characterIds() const override {
        return {QStringLiteral("Brachius"), QStringLiteral("Luxur")};
    }

    QString documentPath() const override {
        return QStringLiteral("C:/settings/engine.yaml");
    }

    // Flat keys are enough for the Save check test: it asserts the pending
    // value reaches the validator, not the yaml nesting.
    QJsonObject previewDocument(
            const QString& scopeId, const QList<ConfigurationEdit>& edits,
            const QJsonObject* base = nullptr) override {
        QJsonObject document = base ? *base : QJsonObject();
        const bool globalScope = scopeId == QStringLiteral("global");
        QJsonObject characters =
            document.value(QStringLiteral("characters")).toObject();
        QJsonObject scopeRoot = globalScope
            ? document.value(QStringLiteral("global")).toObject()
            : characters.value(scopeId.mid(QStringLiteral("character:").size()))
                  .toObject();
        if (scopeRoot.isEmpty()) {
            const QHash<QString, QVariant>& stored = globalScope ? global_ : character_;
            for (auto it = stored.constBegin(); it != stored.constEnd(); ++it)
                scopeRoot.insert(it.key(), QJsonValue::fromVariant(it.value()));
        }
        for (const ConfigurationEdit& edit : edits) {
            if (edit.removeOverride) scopeRoot.remove(edit.fieldId);
            else scopeRoot.insert(edit.fieldId, QJsonValue::fromVariant(edit.value));
        }
        if (globalScope) {
            document.insert(QStringLiteral("global"), scopeRoot);
        } else {
            characters.insert(scopeId.mid(QStringLiteral("character:").size()),
                              scopeRoot);
            document.insert(QStringLiteral("characters"), characters);
        }
        return document;
    }

    QVariant global(const QString& id) const { return global_.value(id); }
    QVariant character(const QString& id) const { return character_.value(id); }
    bool hasCharacter(const QString& id) const { return character_.contains(id); }

    int reloadCount = 0;
    QStringList committedScopes;
    QList<QList<ConfigurationEdit>> committedEdits;

private:
    quint64 revision_ = 7;
    QList<ConfigurationFieldSchema> fields_;
    QHash<QString, QVariant> global_;
    QHash<QString, QVariant> character_;
};

template<typename T>
T* required(QObject* parent, const char* name) {
    T* child = parent->findChild<T*>(QString::fromLatin1(name));
    if (!child) qFatal("Missing child %s", name);
    return child;
}

QStringList navigationText(QListWidget* navigation) {
    QStringList result;
    for (int row = 0; row < navigation->count(); ++row)
        result.append(navigation->item(row)->text());
    return result;
}

} // namespace

class EngineConfigurationStudioTest : public QObject {
    Q_OBJECT

private slots:
    // Pages are built on first show in the app (studio speed 2026-09-27);
    // these tests reach every page by object name, so build them all.
    void initTestCase() { ConfigurationStudio::setEagerPageBuild(true); }
    void showsGlobalAndCharacterOverridesWithDefaults();
    void characterOverrideWinsAndBlankRestoresGlobal();
    void decimalFieldsUseCompactScalarEditorAndRoundTrip();
    void overwriteFromYamlNamesTheWholeDocument();
    void characterSelectorAndCloseProtectUnsavedChanges();
    void saveCheckOffersSaveAnywayCancelAndDiscard();
    void lazyPageIsShownByPointerAndRebuiltWhenEmpty();
    void editsRebaseOntoANewerRevisionInsteadOfBlocking();
    void highContrastStylesEveryControlClass();
    void recursiveManifestEditorRoundTripsNestedAndUnknownValues();
    void fixedMapKeysAndAdvancedOptionsStayCompact();
    void structuredFieldsUseFullWidthLabeledGroups();
    void tooltipsDisplayAndClosedCombosScrollPage();
    void listRowsMoveByValueAndUnorderedListsHideArrows();
};

namespace {
QPushButton *rowButton(QTreeWidget *tree, QTreeWidgetItem *row, const QString &text) {
    QWidget *actions = tree->itemWidget(row, 2);
    if (!actions) return nullptr;
    for (QPushButton *button : actions->findChildren<QPushButton*>())
        if (button->text() == text) return button;
    return nullptr;
}
}

// GrayDR crashed on the "Stop on" skills list's down arrow (Brachius 2026-09-22):
// the row was re-parented, QTreeWidget released its editors, and the next
// value() read dereferenced the missing line edit. A move now moves the value
// and rebuilds the rows; a list marked unordered shows no arrows at all.
void EngineConfigurationStudioTest::listRowsMoveByValueAndUnorderedListsHideArrows() {
    QJsonObject itemSchema;
    itemSchema.insert(QStringLiteral("type"), QStringLiteral("string"));
    itemSchema.insert(QStringLiteral("label"), QStringLiteral("Skill"));
    QJsonObject schema;
    schema.insert(QStringLiteral("type"), QStringLiteral("array"));
    schema.insert(QStringLiteral("items"), itemSchema);

    SchemaValueEditor editor;
    editor.setSchema(schema);
    editor.setValue(QVariantList{QStringLiteral("Evasion"),
                                 QStringLiteral("Parry Ability"),
                                 QStringLiteral("Shield Usage")});
    editor.setOverrideControl(false, true);
    QTreeWidget *tree = required<QTreeWidget>(&editor, "schemaValueTree");
    QTreeWidgetItem *root = tree->topLevelItem(0);
    QCOMPARE(root->childCount(), 3);

    QPushButton *down = rowButton(tree, root->child(0), QStringLiteral("\u2193"));
    QVERIFY(down);
    QVERIFY(down->isVisibleTo(&editor));
    down->click();
    QCoreApplication::processEvents();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);

    // The value is what the user sees, and every row still has its editor.
    QCOMPARE(QJsonValue::fromVariant(editor.value()).toArray(),
             QJsonArray({QStringLiteral("Parry Ability"), QStringLiteral("Evasion"),
                         QStringLiteral("Shield Usage")}));
    for (int index = 0; index < root->childCount(); ++index) {
        QVERIFY(qobject_cast<QLineEdit*>(tree->itemWidget(root->child(index), 1)));
        QVERIFY(rowButton(tree, root->child(index), QStringLiteral("\u2193")));
    }
    // The last row cannot move further down; nothing changes and nothing dies.
    rowButton(tree, root->child(2), QStringLiteral("\u2193"))->click();
    QCoreApplication::processEvents();
    QCOMPARE(QJsonValue::fromVariant(editor.value()).toArray().size(), 3);

    // Editing a rebuilt row still lands in the value.
    qobject_cast<QLineEdit*>(tree->itemWidget(root->child(0), 1))
        ->setText(QStringLiteral("Brigandine"));
    QCOMPARE(QJsonValue::fromVariant(editor.value()).toArray().at(0).toString(),
             QStringLiteral("Brigandine"));

    // An unordered list shows no arrows.
    schema.insert(QStringLiteral("unordered"), true);
    SchemaValueEditor unordered;
    unordered.setSchema(schema);
    unordered.setValue(QVariantList{QStringLiteral("Evasion"),
                                    QStringLiteral("Shield Usage")});
    unordered.setOverrideControl(false, true);
    QTreeWidget *unorderedTree = required<QTreeWidget>(&unordered, "schemaValueTree");
    QTreeWidgetItem *unorderedRoot = unorderedTree->topLevelItem(0);
    QPushButton *hidden = rowButton(unorderedTree, unorderedRoot->child(0),
                                    QStringLiteral("\u2193"));
    QVERIFY(hidden);
    QVERIFY(!hidden->isVisibleTo(&unordered));
    QVERIFY(rowButton(unorderedTree, unorderedRoot->child(0), tr("Remove")));
}

void EngineConfigurationStudioTest::fixedMapKeysAndAdvancedOptionsStayCompact() {
    QJsonObject symbiosisSchema;
    symbiosisSchema.insert(QStringLiteral("type"), QStringLiteral("boolean"));
    symbiosisSchema.insert(QStringLiteral("label"),
                           QStringLiteral("Use Symbiosis"));
    QJsonObject castSchema;
    castSchema.insert(QStringLiteral("type"), QStringLiteral("string"));
    castSchema.insert(QStringLiteral("label"), QStringLiteral("Cast command"));
    castSchema.insert(QStringLiteral("advanced"), true);
    QJsonObject spellProperties;
    spellProperties.insert(QStringLiteral("symbiosis"), symbiosisSchema);
    spellProperties.insert(QStringLiteral("cast"), castSchema);
    QJsonObject spellSchema;
    spellSchema.insert(QStringLiteral("type"), QStringLiteral("object"));
    spellSchema.insert(QStringLiteral("properties"), spellProperties);

    QJsonArray fixedKeys;
    for (const QString &name : {QStringLiteral("Utility"),
                                QStringLiteral("Warding"),
                                QStringLiteral("Sorcery")}) {
        QJsonObject key;
        key.insert(QStringLiteral("value"), name);
        key.insert(QStringLiteral("label"), name);
        fixedKeys.append(key);
    }
    QJsonObject schema;
    schema.insert(QStringLiteral("type"), QStringLiteral("map"));
    schema.insert(QStringLiteral("fixed_keys"), fixedKeys);
    schema.insert(QStringLiteral("values"), spellSchema);

    SchemaValueEditor editor;
    editor.setSchema(schema);
    editor.setValue(QVariantMap());
    editor.setOverrideControl(false, true);
    QTreeWidget *tree = required<QTreeWidget>(&editor, "schemaValueTree");
    QTreeWidgetItem *root = tree->topLevelItem(0);
    QCOMPARE(root->childCount(), 3);
    QVERIFY(tree->itemWidget(root, 2) == nullptr);

    QTreeWidgetItem *utility = root->child(0);
    QCheckBox *utilityEnabled = qobject_cast<QCheckBox*>(
        tree->itemWidget(utility, 0));
    QVERIFY(utilityEnabled);
    QCOMPARE(utilityEnabled->text(), QStringLiteral("Utility"));
    utilityEnabled->setChecked(true);
    QCOMPARE(utility->childCount(), 2);

    QTreeWidgetItem *symbiosis = utility->child(0);
    QCheckBox *symbiosisValue = qobject_cast<QCheckBox*>(
        tree->itemWidget(symbiosis, 0));
    QVERIFY(symbiosisValue);
    QCOMPARE(symbiosisValue->text(), QStringLiteral("Use Symbiosis: Unset"));
    QVERIFY(tree->itemWidget(symbiosis, 1) == nullptr);
    symbiosisValue->setChecked(true);
    QCOMPARE(symbiosisValue->text(), QStringLiteral("Use Symbiosis: Yes"));
    symbiosisValue->setChecked(false);
    QCOMPARE(symbiosisValue->text(), QStringLiteral("Use Symbiosis: No"));
    symbiosisValue->setChecked(true);

    QTreeWidgetItem *advanced = utility->child(1);
    QVERIFY(advanced->text(0).startsWith(
        QStringLiteral("Utility advanced options")));
    QVERIFY(!advanced->isExpanded());
    QCOMPARE(advanced->childCount(), 1);
    QTreeWidgetItem *cast = advanced->child(0);
    QCheckBox *includeCast = qobject_cast<QCheckBox*>(tree->itemWidget(cast, 0));
    QVERIFY(includeCast);
    includeCast->setChecked(true);
    QLineEdit *castValue = qobject_cast<QLineEdit*>(tree->itemWidget(cast, 1));
    QVERIFY(castValue);
    castValue->setText(QStringLiteral("cast yew"));

    const QJsonObject value = QJsonValue::fromVariant(editor.value()).toObject();
    const QJsonObject utilityValue = value.value(QStringLiteral("Utility")).toObject();
    QVERIFY(utilityValue.value(QStringLiteral("symbiosis")).toBool());
    QCOMPARE(utilityValue.value(QStringLiteral("cast")).toString(),
             QStringLiteral("cast yew"));
    QVERIFY(!value.contains(QStringLiteral("Warding")));
}

void EngineConfigurationStudioTest::tooltipsDisplayAndClosedCombosScrollPage() {
    FakeConfigurationService service;
    ConfigurationStudio studio(&service, QStringLiteral("Luxur"));
    QVERIFY(studio.load());
    studio.resize(760, 320);
    studio.show();

    QListWidget* navigation = required<QListWidget>(
        &studio, "configurationSections");
    for (int row = 0; row < navigation->count(); ++row) {
        if (navigation->item(row)->text() == QStringLiteral("Logging")) {
            navigation->setCurrentRow(row);
            break;
        }
    }
    QApplication::processEvents();

    QComboBox* combo = required<QComboBox>(
        &studio, "configField.logging.normal_enabled");
    const int originalIndex = combo->currentIndex();
    const QPoint local = combo->rect().center();
    QHelpEvent helpEvent(QEvent::ToolTip, local, combo->mapToGlobal(local));
    QVERIFY(QApplication::sendEvent(combo, &helpEvent));
    QCOMPARE(QToolTip::text(), combo->toolTip());

    QScrollArea* scroll = required<QStackedWidget>(
        &studio, "configurationPages")->currentWidget()
        ->findChild<QScrollArea*>();
    QVERIFY(scroll);
    QVERIFY(scroll->verticalScrollBar()->maximum() > 0);
    scroll->verticalScrollBar()->setValue(0);
    combo->setFocus();
    QWheelEvent wheelEvent(
        QPointF(local), QPointF(combo->mapToGlobal(local)), QPoint(),
        QPoint(0, -120), -120, Qt::Vertical, Qt::NoButton,
        Qt::NoModifier);
    QVERIFY(QApplication::sendEvent(combo, &wheelEvent));
    QCOMPARE(combo->currentIndex(), originalIndex);
    QVERIFY(scroll->verticalScrollBar()->value() > 0);
    QToolTip::hideText();
}

void EngineConfigurationStudioTest::recursiveManifestEditorRoundTripsNestedAndUnknownValues() {
    QJsonObject nounSchema;
    nounSchema.insert(QStringLiteral("type"), QStringLiteral("string"));
    nounSchema.insert(QStringLiteral("required"), true);
    QJsonObject handsSchema;
    handsSchema.insert(QStringLiteral("type"), QStringLiteral("integer"));
    QJsonObject itemProperties;
    itemProperties.insert(QStringLiteral("noun"), nounSchema);
    itemProperties.insert(QStringLiteral("hands"), handsSchema);
    QJsonObject itemSchema;
    itemSchema.insert(QStringLiteral("type"), QStringLiteral("object"));
    itemSchema.insert(QStringLiteral("properties"), itemProperties);

    QJsonObject listSchema;
    listSchema.insert(QStringLiteral("type"), QStringLiteral("array"));
    listSchema.insert(QStringLiteral("items"), itemSchema);
    QJsonObject mapSchema;
    mapSchema.insert(QStringLiteral("type"), QStringLiteral("map"));
    mapSchema.insert(QStringLiteral("values"), listSchema);
    QJsonObject enabledSchema;
    enabledSchema.insert(QStringLiteral("type"), QStringLiteral("boolean"));
    QJsonObject properties;
    properties.insert(QStringLiteral("enabled"), enabledSchema);
    properties.insert(QStringLiteral("gear_sets"), mapSchema);
    QJsonObject schema;
    schema.insert(QStringLiteral("type"), QStringLiteral("object"));
    schema.insert(QStringLiteral("properties"), properties);

    QJsonObject sword;
    sword.insert(QStringLiteral("noun"), QStringLiteral("broadsword"));
    sword.insert(QStringLiteral("hands"), 1);
    QJsonObject gearSets;
    gearSets.insert(QStringLiteral("sword"), QJsonArray{sword});
    QJsonObject source;
    source.insert(QStringLiteral("enabled"), true);
    source.insert(QStringLiteral("future_option"),
                  QStringLiteral("preserve-me"));
    source.insert(QStringLiteral("gear_sets"), gearSets);

    SchemaValueEditor editor;
    editor.setSchema(schema);
    editor.setValue(source.toVariantMap());
    editor.setOverrideControl(true, false);
    QVERIFY(!editor.value().isValid());
    required<QCheckBox>(&editor, "schemaValueOverride")->setChecked(true);
    QCOMPARE(QJsonValue::fromVariant(editor.value()).toObject(), source);
    QTreeWidget *tree = required<QTreeWidget>(&editor, "schemaValueTree");
    QVERIFY(tree->topLevelItemCount() == 1);
    QVERIFY(tree->topLevelItem(0)->childCount() == 2);
}

void EngineConfigurationStudioTest::structuredFieldsUseFullWidthLabeledGroups() {
    FakeConfigurationService service;
    ConfigurationStudio studio(&service, QStringLiteral("Luxur"));
    QVERIFY(studio.load());
    studio.resize(1280, 780);
    studio.show();

    QListWidget* navigation = required<QListWidget>(
        &studio, "configurationSections");
    for (int row = 0; row < navigation->count(); ++row) {
        if (navigation->item(row)->text() == QStringLiteral("Trading Training")) {
            navigation->setCurrentRow(row);
            break;
        }
    }
    QCoreApplication::processEvents();

    QGroupBox* group = required<QGroupBox>(
        &studio,
        "configurationStructuredGroup.activities.trading_train");
    QCOMPARE(group->title(), QStringLiteral("Trader pouch and task training"));
    QVERIFY(group->width() >= 700);
    QTreeWidget* tree = required<QTreeWidget>(
        group, "schemaValueTree");
    QVERIFY(tree->columnWidth(0) >= 200);
    QVERIFY(tree->topLevelItem(0)->sizeHint(0).height() >= 30);
    QTreeWidgetItem* optional = tree->topLevelItem(0)->child(0);
    QVERIFY(optional);
    QCOMPARE(optional->text(0), QString());
    QCheckBox* optionalLabel = qobject_cast<QCheckBox*>(
        tree->itemWidget(optional, 0));
    QVERIFY(optionalLabel);
    QVERIFY(!optionalLabel->text().isEmpty());
    const QString screenshot = QDir(QCoreApplication::applicationDirPath())
        .filePath(QStringLiteral("configuration-studio-structured-layout.png"));
    QVERIFY2(studio.grab().save(screenshot), qPrintable(screenshot));
}

void EngineConfigurationStudioTest::showsGlobalAndCharacterOverridesWithDefaults() {
    FakeConfigurationService service;
    ConfigurationStudio studio(&service, QStringLiteral("Luxur"));
    QVERIFY(studio.load());

    const QStringList navigation = navigationText(
        required<QListWidget>(&studio, "configurationSections"));
    QVERIFY(navigation.contains(QStringLiteral("GLOBAL SETTINGS")));
    QVERIFY(navigation.contains(QStringLiteral("CHARACTER SETTINGS")));
    QCOMPARE(navigation.count(QStringLiteral("Logging")), 1);

    QVERIFY(!studio.findChild<QComboBox*>(
        QStringLiteral("globalField.logging.normal_enabled")));
    QComboBox* characterLogging = required<QComboBox>(
        &studio, "configField.logging.normal_enabled");
    QCOMPARE(characterLogging->currentIndex(), 0);
    QCOMPARE(required<QLabel>(
        &studio, "configDefault.character.logging.normal_enabled")->text(),
        QStringLiteral("No"));

    QVERIFY(studio.findChild<QWidget*>(
        QStringLiteral("globalField.character.home_town")) == nullptr);
    QVERIFY(studio.findChild<QWidget*>(
        QStringLiteral("configField.commands.script_prefix")) == nullptr);
    QCOMPARE(required<QLineEdit>(
        &studio, "configField.character.home_town")->text(),
        QStringLiteral("Shard"));
    QVERIFY(studio.findChild<QWidget*>(QStringLiteral("configInherit")) == nullptr);
}

void EngineConfigurationStudioTest::characterOverrideWinsAndBlankRestoresGlobal() {
    FakeConfigurationService service;
    ConfigurationStudio studio(&service, QStringLiteral("Luxur"));
    QVERIFY(studio.load());

    QLineEdit* health = required<QLineEdit>(
        &studio, "configField.combat.retreat_health");
    QVERIFY(health->text().isEmpty());
    QCOMPARE(required<QLabel>(
        &studio, "configDefault.character.combat.retreat_health")->text(),
        QStringLiteral("42"));

    health->setText(QStringLiteral("55"));
    required<QPushButton>(&studio, "configurationSave")->click();
    QCOMPARE(service.character(QStringLiteral("combat.retreat_health")).toInt(), 55);
    QVERIFY(service.committedScopes.contains(QStringLiteral("character:Luxur")));

    health = required<QLineEdit>(&studio, "configField.combat.retreat_health");
    health->clear();
    required<QPushButton>(&studio, "configurationSave")->click();
    QVERIFY(!service.hasCharacter(QStringLiteral("combat.retreat_health")));
    QCOMPARE(service.global(QStringLiteral("combat.retreat_health")).toInt(), 42);
}

void EngineConfigurationStudioTest::decimalFieldsUseCompactScalarEditorAndRoundTrip() {
    FakeConfigurationService service;
    ConfigurationStudio studio(&service, QStringLiteral("Luxur"));
    QVERIFY(studio.load());

    QLineEdit* decimal = required<QLineEdit>(
        &studio, "configField.combat.loop_tick");
    QVERIFY(qobject_cast<const QDoubleValidator*>(decimal->validator()));
    QVERIFY(studio.findChild<QGroupBox*>(
        QStringLiteral("configurationStructuredGroup.combat.loop_tick"))
        == nullptr);
    QCOMPARE(required<QLabel>(
        &studio, "configDefault.character.combat.loop_tick")->text(),
        QStringLiteral("0.5"));

    QString valid = QStringLiteral("20.5");
    int position = valid.size();
    QCOMPARE(decimal->validator()->validate(valid, position),
             QValidator::Acceptable);
    decimal->setText(valid);
    required<QPushButton>(&studio, "configurationSave")->click();
    QCOMPARE(service.character(QStringLiteral("combat.loop_tick")).type(),
             QVariant::Double);
    QCOMPARE(service.character(QStringLiteral("combat.loop_tick")).toDouble(),
             20.5);

    decimal = required<QLineEdit>(&studio, "configField.combat.loop_tick");
    QCOMPARE(decimal->text(), QStringLiteral("20.5"));
}

void EngineConfigurationStudioTest::overwriteFromYamlNamesTheWholeDocument() {
    FakeConfigurationService service;
    QString confirmedPath;
    ConfigurationStudio studio(
        &service, QStringLiteral("Luxur"), nullptr,
        [&confirmedPath](const QString& path) {
            confirmedPath = path;
            return true;
        });
    QVERIFY(studio.load());
    QPushButton* button = required<QPushButton>(&studio, "configurationReload");
    QCOMPARE(button->text(), QStringLiteral("Overwrite settings from YAML"));
    QVERIFY(button->toolTip().contains(QStringLiteral("every Global and Character")));
    // load() itself re-reads engine.yaml (multi-window freshness), so
    // assert the confirmed overwrite added reloads rather than a fixed count.
    const int reloadsBefore = service.reloadCount;
    button->click();
    QCOMPARE(confirmedPath, QStringLiteral("C:/settings/engine.yaml"));
    QVERIFY(service.reloadCount > reloadsBefore);
}

void EngineConfigurationStudioTest::characterSelectorAndCloseProtectUnsavedChanges() {
    FakeConfigurationService service;
    ConfigurationStudio::UnsavedDecision decision =
        ConfigurationStudio::UnsavedDecision::Cancel;
    ConfigurationStudio studio(
        &service, QStringLiteral("Luxur"), nullptr,
        ConfigurationStudio::YamlConfirmation(),
        [&decision]() { return decision; });
    QVERIFY(studio.load());
    QComboBox* characters = required<QComboBox>(
        &studio, "configurationCharacter");
    QCOMPARE(characters->count(), 2);
    required<QLineEdit>(&studio, "configField.combat.retreat_health")
        ->setText(QStringLiteral("55"));
    QVERIFY(studio.isDirty());

    characters->setCurrentText(QStringLiteral("Brachius"));
    QCOMPARE(studio.characterId(), QStringLiteral("Luxur"));
    QCOMPARE(characters->currentText(), QStringLiteral("Luxur"));

    decision = ConfigurationStudio::UnsavedDecision::Discard;
    characters->setCurrentText(QStringLiteral("Brachius"));
    QCOMPARE(studio.characterId(), QStringLiteral("Brachius"));

    // Close + Discard throws the edits away. The window is only hidden
    // and reused, so kept edits came back on reopen and every close
    // asked again (Brachius 2026-10-04).
    const QString saved = required<QLineEdit>(
        &studio, "configField.combat.retreat_health")->text();
    required<QLineEdit>(&studio, "configField.combat.retreat_health")
        ->setText(QStringLiteral("66"));
    QVERIFY(studio.isDirty());
    QCloseEvent closing;
    QCoreApplication::sendEvent(&studio, &closing);
    QVERIFY(closing.isAccepted());
    QVERIFY(!studio.isDirty());
    QCOMPARE(required<QLineEdit>(
        &studio, "configField.combat.retreat_health")->text(), saved);
}

// Save check (2026-09-28): the Save button runs the owner's validator over
// the PENDING document before anything is written. Problems bring a
// three-way prompt: Cancel keeps editing, Save anyway writes, Discard
// throws the edits away. A clean run saves without a prompt.
void EngineConfigurationStudioTest::saveCheckOffersSaveAnywayCancelAndDiscard() {
    FakeConfigurationService service;
    ConfigurationStudio studio(&service, QStringLiteral("Luxur"));
    QJsonObject seen;
    QString seenCharacter;
    QStringList prompted;
    int prompts = 0;
    ConfigurationStudio::SaveCheckDecision decision =
        ConfigurationStudio::SaveCheckDecision::Cancel;
    studio.setSaveValidator(
        [&seen, &seenCharacter](const QJsonObject& document,
                                const QString& characterId) {
            seen = document;
            seenCharacter = characterId;
            const int health = document.value(QStringLiteral("characters"))
                .toObject().value(QStringLiteral("Luxur")).toObject()
                .value(QStringLiteral("combat.retreat_health")).toInt();
            if (health == 55)
                return QStringList{QStringLiteral(
                    "Combat > Retreat health: \"55\" looks wrong")};
            // A warning alone never opens the dialog.
            if (health == 60)
                return QStringList{QStringLiteral(
                    "warning: Combat > Retreat health: \"60\" is worth a look")};
            return QStringList();
        });
    studio.setSaveCheckPrompt([&prompted, &prompts, &decision](
                                  const QStringList& problems) {
        prompted = problems;
        ++prompts;
        return decision;
    });
    QVERIFY(studio.load());

    // Cancel: nothing written, edits kept.
    QLineEdit* health = required<QLineEdit>(
        &studio, "configField.combat.retreat_health");
    health->setText(QStringLiteral("55"));
    required<QPushButton>(&studio, "configurationSave")->click();
    QCOMPARE(prompts, 1);
    QCOMPARE(prompted.size(), 1);
    QCOMPARE(seenCharacter, QStringLiteral("Luxur"));
    QCOMPARE(seen.value(QStringLiteral("characters")).toObject()
                 .value(QStringLiteral("Luxur")).toObject()
                 .value(QStringLiteral("combat.retreat_health")).toInt(), 55);
    QVERIFY(service.committedScopes.isEmpty());
    QVERIFY(studio.isDirty());

    // Save anyway: written.
    decision = ConfigurationStudio::SaveCheckDecision::SaveAnyway;
    required<QPushButton>(&studio, "configurationSave")->click();
    QCOMPARE(prompts, 2);
    QCOMPARE(service.character(QStringLiteral("combat.retreat_health")).toInt(), 55);
    QVERIFY(!studio.isDirty());

    // A warning alone saves with no prompt, and stays readable in the
    // message line.
    health = required<QLineEdit>(&studio, "configField.combat.retreat_health");
    health->setText(QStringLiteral("60"));
    required<QPushButton>(&studio, "configurationSave")->click();
    QCOMPARE(prompts, 2);
    QCOMPARE(service.character(QStringLiteral("combat.retreat_health")).toInt(), 60);
    QCOMPARE(required<QLabel>(&studio, "configurationValidation")->text(),
             QStringLiteral("Saved with 1 warning:\n"
                            "Combat > Retreat health: \"60\" is worth a look"));

    // A clean value saves with no prompt at all.
    health = required<QLineEdit>(&studio, "configField.combat.retreat_health");
    health->setText(QStringLiteral("70"));
    required<QPushButton>(&studio, "configurationSave")->click();
    QCOMPARE(prompts, 2);
    QCOMPARE(service.character(QStringLiteral("combat.retreat_health")).toInt(), 70);

    // Discard: the edit is thrown away and the saved value comes back.
    decision = ConfigurationStudio::SaveCheckDecision::Discard;
    health = required<QLineEdit>(&studio, "configField.combat.retreat_health");
    health->setText(QStringLiteral("55"));
    required<QPushButton>(&studio, "configurationSave")->click();
    QCOMPARE(prompts, 3);
    QVERIFY(!studio.isDirty());
    health = required<QLineEdit>(&studio, "configField.combat.retreat_health");
    QCOMPARE(health->text(), QStringLiteral("70"));
    QCOMPARE(service.character(QStringLiteral("combat.retreat_health")).toInt(), 70);
}

// Lazy pages (2026-09-27): a row shows its page by pointer, not by slot
// number, and a page shown empty is rebuilt. Brachius saw the Combat row show
// the Commands page, and an empty page, after switching scope in the app.
void EngineConfigurationStudioTest::lazyPageIsShownByPointerAndRebuiltWhenEmpty() {
    ConfigurationStudio::setEagerPageBuild(false);
    struct RestoreEager {
        ~RestoreEager() { ConfigurationStudio::setEagerPageBuild(true); }
    } restoreEager;
    FakeConfigurationService service;
    ConfigurationStudio studio(&service, QStringLiteral("Luxur"));
    QVERIFY(studio.load());
    QListWidget* sections = required<QListWidget>(&studio, "configurationSections");
    QStackedWidget* pages = required<QStackedWidget>(&studio, "configurationPages");
    auto rowFor = [&](const QString& key) -> int {
        for (int row = 0; row < sections->count(); ++row)
            if (sections->item(row)->data(Qt::UserRole + 2).toString() == key)
                return row;
        return -1;
    };
    const int combat = rowFor(QStringLiteral("character:combat"));
    const int commands = rowFor(QStringLiteral("global:commands"));
    QVERIFY(combat >= 0 && commands >= 0);
    QWidget* combatPage = sections->item(combat)->data(Qt::UserRole + 6).value<QWidget*>();
    QVERIFY(combatPage);
    QVERIFY(combatPage->layout() == nullptr);   // not built yet

    // Brachius 2026-09-28: a click on the row that is ALREADY current shows its
    // page even when the stack was left on another page.
    sections->setCurrentRow(combat);
    sections->setCurrentRow(commands);
    QVERIFY(pages->currentWidget() != combatPage);
    pages->setCurrentWidget(combatPage);          // stack and highlight disagree
    emit sections->itemClicked(sections->item(commands));
    QVERIFY(pages->currentWidget() != combatPage);
    sections->setCurrentRow(combat);
    pages->setCurrentWidget(pages->widget(0));    // disagree again
    emit sections->itemClicked(sections->item(combat));
    QCOMPARE(pages->currentWidget(), combatPage);

    // Knock the page out of the stack (what a slot shift amounts to): the
    // row still shows its own page, built on that click.
    pages->removeWidget(combatPage);
    sections->setCurrentRow(commands);
    sections->setCurrentRow(combat);
    QCOMPARE(pages->currentWidget(), combatPage);
    QVERIFY(combatPage->findChild<QGroupBox*>(
        QStringLiteral("configurationFields.character:combat")));

    // The commands page is its own widget, never the combat one.
    sections->setCurrentRow(commands);
    QVERIFY(pages->currentWidget() != combatPage);
    QWidget* commandsPage = pages->currentWidget();
    QVERIFY(commandsPage->findChild<QGroupBox*>(
        QStringLiteral("configurationFields.global:commands")));

    // Brachius 2026-09-28: the Combat row's page held the Commands fields. If
    // a row's page holds another section's fields, the row gets a fresh
    // page built from its own section.
    sections->item(combat)->setData(Qt::UserRole + 6,
                                    QVariant::fromValue<QWidget*>(commandsPage));
    sections->setCurrentRow(combat);
    QWidget* healed = pages->currentWidget();
    QVERIFY(healed != commandsPage);
    QVERIFY(healed->findChild<QGroupBox*>(
        QStringLiteral("configurationFields.character:combat")));
    QVERIFY(commandsPage->findChild<QGroupBox*>(
        QStringLiteral("configurationFields.global:commands")));
    sections->setCurrentRow(commands);
    QCOMPARE(pages->currentWidget(), commandsPage);
}

// Brachius 2026-09-28: with ten windows sharing engine.yaml, the service's
// revision moves on under an open Studio (another window saves, a script
// here re-reads). The typed edits must still save; "Configuration
// changed; Reload before saving." threw them away.
void EngineConfigurationStudioTest::editsRebaseOntoANewerRevisionInsteadOfBlocking() {
    FakeConfigurationService service;
    ConfigurationStudio studio(&service, QStringLiteral("Luxur"));
    QVERIFY(studio.load());
    QVERIFY(!studio.isStale());
    QLineEdit* health = required<QLineEdit>(
        &studio, "configField.combat.retreat_health");
    health->setText(QStringLiteral("55"));
    // The service moves on (a script's re-read after another window saved).
    service.reload();
    QVERIFY(studio.isStale());
    health->setText(QStringLiteral("56"));
    QCOMPARE(required<QLabel>(&studio, "configurationValidation")->text(), QString());
    QVERIFY(required<QPushButton>(&studio, "configurationSave")->isEnabled());
    required<QPushButton>(&studio, "configurationSave")->click();
    QCOMPARE(service.character(QStringLiteral("combat.retreat_health")).toInt(), 56);
    QVERIFY(!studio.isDirty());
    QVERIFY(!studio.isStale());
}

void EngineConfigurationStudioTest::highContrastStylesEveryControlClass() {
    FakeConfigurationService service;
    ConfigurationStudio studio(&service, QStringLiteral("Luxur"));
    QVERIFY(studio.load());
    studio.resize(1100, 700);
    studio.show();
    QTest::qWait(50);
    QCoreApplication::processEvents();

    QLabel* heading = required<QLabel>(&studio, "configurationHeading");
    QPushButton* disabledSave = required<QPushButton>(
        &studio, "configurationSave");
    QLineEdit* text = required<QLineEdit>(
        &studio, "configField.character.home_town");
    QComboBox* combo = required<QComboBox>(
        &studio, "configField.logging.normal_enabled");
    QListWidget* navigation = required<QListWidget>(
        &studio, "configurationSections");

    QCOMPARE(heading->palette().color(QPalette::WindowText),
             QColor(QStringLiteral("#FFFFFF")));
    QCOMPARE(text->palette().color(QPalette::Base),
             QColor(QStringLiteral("#080E16")));
    QCOMPARE(text->palette().color(QPalette::Text),
             QColor(QStringLiteral("#F7FBFF")));
    QCOMPARE(combo->palette().color(QPalette::Base),
             QColor(QStringLiteral("#080E16")));
    QCOMPARE(navigation->palette().color(QPalette::Base),
             QColor(QStringLiteral("#080E16")));
    QCOMPARE(disabledSave->palette().color(
                 QPalette::Disabled, QPalette::ButtonText),
             QColor(QStringLiteral("#AAB5C2")));

    const QString screenshot = QDir(QCoreApplication::applicationDirPath())
        .filePath(QStringLiteral("configuration-studio-high-contrast.png"));
    QVERIFY2(studio.grab().save(screenshot), qPrintable(screenshot));
}

QTEST_MAIN(EngineConfigurationStudioTest)

#include "tst_engine_configuration_studio.moc"
