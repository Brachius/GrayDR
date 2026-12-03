#include "../engine/userconfigurationservice.h"
#include "../engine/userconfigurationschema.h"
#include "../gui/clientsettings.h"
#include "../gui/configurationstudio.h"
#include "../gui/reorderlistwidget.h"
#include "../gui/configurationstudiomanager.h"
#include "../gui/mastertrainstudiopage.h"
#include "../gui/studiolayoutstore.h"

#include <QAbstractItemView>
#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QFile>
#include <QGridLayout>
#include <QGroupBox>
#include <QToolButton>
#include <QHash>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QSplitter>
#include <QStackedWidget>
#include <QStandardItemModel>
#include <QTemporaryDir>
#include <QTreeWidget>
#include <QtTest>

#include <functional>

using namespace GrayEngine;

namespace {

void writeFile(const QString& path, const QByteArray& bytes) {
    QFile file(path);
    QVERIFY2(file.open(QIODevice::WriteOnly | QIODevice::Truncate),
             qPrintable(file.errorString()));
    QCOMPARE(file.write(bytes), qint64(bytes.size()));
}

QByteArray readFile(const QString& path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) return {};
    return file.readAll();
}

QList<ConfigurationFieldSchema> schema() {
    ConfigurationFieldSchema title;
    title.id = QStringLiteral("character.title");
    title.sectionId = QStringLiteral("character");
    title.sectionLabel = QStringLiteral("Character");
    title.sectionOrder = 10;
    title.label = QStringLiteral("Configuration title");
    title.helpText = QStringLiteral("A character-specific title.");
    title.type = ConfigurationFieldType::Text;
    title.scope = ConfigurationFieldScope::CharacterOnly;
    title.defaultValue = QStringLiteral("Standard");

    ConfigurationFieldSchema logging;
    logging.id = QStringLiteral("logging.normal_enabled");
    logging.sectionId = QStringLiteral("logging");
    logging.sectionLabel = QStringLiteral("Logging");
    logging.sectionOrder = 20;
    logging.label = QStringLiteral("Normal log");
    logging.helpText = QStringLiteral("Record visible frontend text.");
    logging.type = ConfigurationFieldType::Boolean;
    logging.scope = ConfigurationFieldScope::GlobalAndCharacter;
    logging.defaultValue = true;

    ConfigurationFieldSchema prefix;
    prefix.id = QStringLiteral("commands.script_prefix");
    prefix.sectionId = QStringLiteral("commands");
    prefix.sectionLabel = QStringLiteral("Commands");
    prefix.sectionOrder = 30;
    prefix.label = QStringLiteral("Script prefix");
    prefix.helpText = QStringLiteral("Global command prefix.");
    prefix.type = ConfigurationFieldType::Text;
    prefix.scope = ConfigurationFieldScope::GlobalOnly;
    prefix.defaultValue = QStringLiteral(".");
    return {title, logging, prefix};
}

QByteArray yaml(const QByteArray& title,
                const QByteArray& globalLogging = "false",
                const QByteArray& characterLogging = QByteArray()) {
    QByteArray result(
        "schema_version: 1\n"
        "global:\n"
        "  logging:\n"
        "    normal_enabled: ");
    result += globalLogging;
    result += "\ncharacters:\n  Luxur:\n    character:\n      title: ";
    result += title;
    result += '\n';
    if (!characterLogging.isEmpty()) {
        result += "    logging:\n      normal_enabled: ";
        result += characterLogging;
        result += '\n';
    }
    return result;
}

template<typename T>
T* required(QObject* parent, const char* name) {
    T* child = parent->findChild<T*>(QString::fromLatin1(name));
    if (!child) qFatal("Missing child %s", name);
    return child;
}

void setArgumentChecked(QComboBox *combo, const QString &argument,
                        bool checked = true) {
    QStandardItemModel *model = qobject_cast<QStandardItemModel*>(combo->model());
    if (!model) qFatal("Arguments dropdown does not use a checkable model");
    for (int row = 0; row < model->rowCount(); ++row) {
        QStandardItem *item = model->item(row);
        if (item && item->text() == argument) {
            item->setCheckState(checked ? Qt::Checked : Qt::Unchecked);
            QApplication::processEvents();
            return;
        }
    }
    qFatal("Missing argument choice %s", qPrintable(argument));
}

void clickArgumentChoice(QComboBox *combo, const QString &argument) {
    QStandardItemModel *model = qobject_cast<QStandardItemModel*>(combo->model());
    if (!model) qFatal("Arguments dropdown does not use a checkable model");
    for (int row = 0; row < model->rowCount(); ++row) {
        QStandardItem *item = model->item(row);
        if (!item || item->text() != argument) continue;
        combo->showPopup();
        QApplication::processEvents();
        const QModelIndex index = model->index(row, 0);
        QTest::mouseClick(combo->view()->viewport(), Qt::LeftButton,
                          Qt::NoModifier,
                          combo->view()->visualRect(index).center());
        QApplication::processEvents();
        combo->hidePopup();
        return;
    }
    qFatal("Missing argument choice %s", qPrintable(argument));
}

} // namespace

class EngineUserConfigurationStudioTest : public QObject {
    Q_OBJECT

private slots:
    // Pages are built on first show in the app (studio speed 2026-09-27);
    // these tests reach every page by object name, so build them all.
    void initTestCase() { ConfigurationStudio::setEagerPageBuild(true); }
    void lazyPagesFollowTheirSectionAfterAScopeSwitch();
    void lazyPagesFollowTheirSectionOnARealProfile();
    void savesGlobalBaselineAndCharacterOverride();
    void blankCharacterValueUsesGlobalAndSurvivesRestart();
    void overwriteYamlReloadsEntireKnownGoodDocument();
    void malformedYamlKeepsKnownGoodEditors();
    void managerOwnsOneUnifiedStudio();
    void primaryFrontendHasOneConfigurationStudioEntryPoint();
    void packagedSchemaKeepsOnlyCommandsGlobal();
    void confirmedFieldsUseTheirRequestedCategoriesAndHelp();
    void combatPageFiltersGuildFieldsAndExplainsEveryShownSetting();
    void buffObjectsKeepSpellNamesAndReadableHierarchy();
    void craftingPageGroupsBeltsSharedAndDisciplineSettings();
    void masterTrainEditorRendersCompactActivityCards();
    void handoffSettingsHaveTheirOwnCategory();
    void masterTrainEditorBuildsNestedPlanWithDropdowns();
    void huntCardEditsBoxCollectionPolicy();
    void huntCardConfiguresTarantulaAndCompactResults();
    void masterTrainEditorPreservesUnknownActivityOptions();
    void hiddenFieldsSkipRenderingAndComeBackThroughLayoutStore();
    void hiddenFieldsStayOffAPageOpenedByAClick();
    void organizeListRowsFollowTheHeldMouseButton();
    void hideButtonHidesLiveAndCustomOrderRearrangesCustomizedBox();
    void movedFieldRendersOnItsTargetPage();
    void characterLayerOverridesSharedLayout();
    void huntScopeEditsSaveUnderTheNamedHunt();
    void searchReachesNestedRowsAndWorkflowPages();
    void uncheckedBoxesParkTheirValuesInsteadOfDroppingThem();
};

void EngineUserConfigurationStudioTest::huntScopeEditsSaveUnderTheNamedHunt() {
    // Named hunts (2026-09-08): pick a hunt in the title row and every
    // character page edits that hunt's layer; the character's effective
    // value is shown as what the hunt inherits.
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    const QString path = temporary.filePath(QStringLiteral("engine.yaml"));
    writeFile(path, QByteArray(
        "schema_version: 1\n"
        "global:\n"
        "  logging:\n"
        "    normal_enabled: false\n"
        "characters:\n"
        "  Luxur:\n"
        "    character:\n"
        "      title: Scout\n"
        "    hunts:\n"
        "      first-aid: {}\n"));
    UserConfigurationService service(path, schema());
    const ConfigurationReloadResult loaded = service.reload();
    QVERIFY2(loaded.loaded, qPrintable(loaded.error));
    ConfigurationStudio studio(&service, QStringLiteral("Luxur"));
    QVERIFY(studio.load());

    QComboBox* hunts = required<QComboBox>(&studio, "configurationHunt");
    QCOMPARE(hunts->count(), 2);
    QCOMPARE(hunts->itemData(1).toString(), QStringLiteral("first-aid"));
    QVERIFY(studio.huntId().isEmpty());
    hunts->setCurrentIndex(1);
    QApplication::processEvents();
    QCOMPARE(studio.huntId(), QStringLiteral("first-aid"));
    QListWidget* sections = required<QListWidget>(&studio, "configurationSections");
    bool huntGroup = false;
    for (int row = 0; row < sections->count(); ++row) {
        if (sections->item(row)->text().contains(QStringLiteral("first-aid")))
            huntGroup = true;
    }
    QVERIFY(huntGroup);

    QComboBox* huntLogging = required<QComboBox>(
        &studio, "configField.logging.normal_enabled");
    QCOMPARE(huntLogging->currentIndex(), 0);
    QCOMPARE(required<QLabel>(&studio,
        "configDefault.character.logging.normal_enabled")->text(),
        QStringLiteral("No"));
    huntLogging->setCurrentIndex(1);
    required<QPushButton>(&studio, "configurationSave")->click();
    QVERIFY(!studio.isDirty());

    const QString huntScope = ConfigurationService::huntScopeId(
        QStringLiteral("Luxur"), QStringLiteral("first-aid"));
    ConfigurationLookupResult inHunt = service.lookup(
        huntScope, QStringLiteral("logging.normal_enabled"));
    QVERIFY(inHunt.ok());
    QVERIFY(inHunt.value.toBool());
    QVERIFY(inHunt.hasLocalOverride);
    ConfigurationLookupResult character = service.lookup(
        QStringLiteral("character:Luxur"), QStringLiteral("logging.normal_enabled"));
    QVERIFY(character.ok());
    QVERIFY(!character.value.toBool());
    QVERIFY(!character.hasLocalOverride);
    const QString text = QString::fromUtf8(readFile(path));
    QVERIFY2(text.contains(QStringLiteral("first-aid:")), qPrintable(text));

    // Back to the character: the page shows the character's own values.
    studio.selectHunt(QString());
    QVERIFY(studio.huntId().isEmpty());
    QCOMPARE(required<QComboBox>(&studio, "configField.logging.normal_enabled")
                 ->currentIndex(), 0);
}

// Lazy pages (studio speed 2026-09-27) in the app: a page is built the
// first time its row is clicked. Brachius 2026-09-27: after switching hunt or
// character while the window was open, clicking Combat showed the
// Commands page (or an empty page). Every row must show its own page
// after a switch, exactly as on a fresh open.
void EngineUserConfigurationStudioTest::lazyPagesFollowTheirSectionAfterAScopeSwitch() {
    ConfigurationStudio::setEagerPageBuild(false);
    struct RestoreEager {
        ~RestoreEager() { ConfigurationStudio::setEagerPageBuild(true); }
    } restoreEager;

    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    const QString path = temporary.filePath(QStringLiteral("engine.yaml"));
    writeFile(path, QByteArray(
        "schema_version: 1\n"
        "global:\n"
        "  logging:\n"
        "    normal_enabled: false\n"
        "characters:\n"
        "  Brachius:\n"
        "    character:\n"
        "      title: Trader\n"
        "  Luxur:\n"
        "    character:\n"
        "      title: Scout\n"
        "    hunts:\n"
        "      first-aid: {}\n"));
    UserConfigurationService service(path, schema());
    QVERIFY2(service.reload().loaded, "reload");
    ConfigurationStudio studio(&service, QStringLiteral("Luxur"));
    QVERIFY(studio.load());
    studio.show();
    QApplication::processEvents();

    QListWidget* sections = required<QListWidget>(&studio, "configurationSections");
    QStackedWidget* pages = required<QStackedWidget>(&studio, "configurationPages");
    auto showSection = [&](const QString& key) -> QWidget* {
        for (int row = 0; row < sections->count(); ++row) {
            if (sections->item(row)->data(Qt::UserRole + 2).toString() == key) {
                sections->setCurrentRow(row);
                QApplication::processEvents();
                return pages->currentWidget();
            }
        }
        return nullptr;
    };
    auto pageHolds = [](QWidget* page, const QString& key) {
        return page && page->findChild<QGroupBox*>(
                   QStringLiteral("configurationFields.") + key) != nullptr;
    };

    // Fresh open: every row shows its own page.
    QVERIFY(pageHolds(showSection(QStringLiteral("character:logging")),
                      QStringLiteral("character:logging")));
    QVERIFY(pageHolds(showSection(QStringLiteral("global:commands")),
                      QStringLiteral("global:commands")));

    // Hunt switch while the window is open.
    QComboBox* hunts = required<QComboBox>(&studio, "configurationHunt");
    hunts->setCurrentIndex(1);
    QApplication::processEvents();
    QCOMPARE(studio.huntId(), QStringLiteral("first-aid"));
    QVERIFY2(pageHolds(showSection(QStringLiteral("character:logging")),
                       QStringLiteral("character:logging")),
             "logging page after the hunt switch");
    QVERIFY2(pageHolds(showSection(QStringLiteral("character:character")),
                       QStringLiteral("character:character")),
             "character page after the hunt switch");

    // Character switch while the window is open.
    QComboBox* characters = required<QComboBox>(&studio, "configurationCharacter");
    characters->setCurrentText(QStringLiteral("Brachius"));
    QApplication::processEvents();
    QCOMPARE(studio.characterId(), QStringLiteral("Brachius"));
    QVERIFY2(pageHolds(showSection(QStringLiteral("character:logging")),
                       QStringLiteral("character:logging")),
             "logging page after the character switch");
    QVERIFY2(pageHolds(showSection(QStringLiteral("global:commands")),
                       QStringLiteral("global:commands")),
             "commands page after the character switch");
    QVERIFY2(pageHolds(showSection(QStringLiteral("character:character")),
                       QStringLiteral("character:character")),
             "character page after the character switch");
}

// Same check over a real profile (the packaged manifests, a copy of a live
// engine.yaml and its studio-layout.json): GRAYDR_REPRO_PROFILE names a
// folder holding a `default` profile; GRAYDR_REPRO_CHARACTER and
// GRAYDR_REPRO_HUNT pick the scope. Skipped when the variable is unset.
void EngineUserConfigurationStudioTest::lazyPagesFollowTheirSectionOnARealProfile() {
    const QString root = qEnvironmentVariable("GRAYDR_REPRO_PROFILE");
    if (root.isEmpty()) QSKIP("GRAYDR_REPRO_PROFILE is not set");
    ConfigurationStudio::setEagerPageBuild(false);
    struct RestoreEager {
        ~RestoreEager() { ConfigurationStudio::setEagerPageBuild(true); }
    } restoreEager;
    ClientSettings::configureProfilesRoot(root);
    ClientSettings::configureInstance(QStringLiteral("default"));
    const QString scripts = QFINDTESTDATA("../deploy/common/scripts");
    QString error;
    const auto fields = userConfigurationSchema(
        QDir(scripts).filePath(QStringLiteral("configuration-studio.yaml")),
        scripts, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    const QString path = QDir(root).filePath(QStringLiteral("default/engine.yaml"));
    ConfigurationStudioManager manager(path, fields);
    QVERIFY2(manager.startupResult().loaded, qPrintable(manager.startupResult().error));
    manager.setMasterTrainPageBuilder(
        [](UserConfigurationService* service, const QString& characterId)
            -> ConfigurationStudioPage* {
            return new MasterTrainStudioPage(service, characterId, nullptr);
        });
    // A stand-in Gear page: the real one needs the engine session, but
    // the Studio only needs a page under the "character:gear" key so the
    // merged-page path (Gear editor above the generic gear settings) runs.
    struct StandInPage final : public QWidget, public ConfigurationStudioPage {
        QWidget* widget() override { return this; }
        bool isDirty() const override { return false; }
        bool saveChanges(QString*) override { return true; }
        void reloadFromConfiguration() override {}
        void setChangeHandler(std::function<void()>) override {}
    };
    manager.setGearPageBuilder(
        [](UserConfigurationService*, const QString&, EngineSession*)
            -> ConfigurationStudioPage* {
            StandInPage* page = new StandInPage;
            page->setObjectName(QStringLiteral("standInGearPage"));
            return page;
        });
    const QString character = qEnvironmentVariable("GRAYDR_REPRO_CHARACTER", "Croflux");
    ConfigurationStudio* studio = manager.open(character);
    QVERIFY(studio);
    QApplication::processEvents();

    QListWidget* sections = required<QListWidget>(studio, "configurationSections");
    QStackedWidget* pages = required<QStackedWidget>(studio, "configurationPages");
    auto audit = [&](const QString& stage) {
        int wrong = 0;
        for (int row = 0; row < sections->count(); ++row) {
            QListWidgetItem* item = sections->item(row);
            if (!item->data(Qt::UserRole).isValid()) continue;
            const QString key = item->data(Qt::UserRole + 2).toString();
            if (item->data(Qt::UserRole + 5).isValid()) continue; // purpose-built page
            sections->setCurrentRow(row);
            QApplication::processEvents();
            QWidget* page = pages->currentWidget();
            const bool ok = page && page->findChild<QGroupBox*>(
                QStringLiteral("configurationFields.") + key) != nullptr;
            if (!ok) {
                ++wrong;
                qWarning().noquote() << stage << "row" << row << key
                    << "slot" << item->data(Qt::UserRole).toInt()
                    << "of" << pages->count()
                    << "current" << pages->currentIndex()
                    << "page" << (page ? page->objectName() : QStringLiteral("(none)"))
                    << "children" << (page ? page->children().size() : -1);
            }
        }
        qWarning().noquote() << stage << "rows wrong:" << wrong;
        return wrong;
    };
    QCOMPARE(audit(QStringLiteral("fresh")), 0);

    const QString hunt = qEnvironmentVariable("GRAYDR_REPRO_HUNT");
    if (!hunt.isEmpty()) {
        studio->selectHunt(hunt);
        QApplication::processEvents();
        QCOMPARE(studio->huntId(), hunt);
        QCOMPARE(audit(QStringLiteral("hunt ") + hunt), 0);
        studio->selectHunt(QString());
        QApplication::processEvents();
        QCOMPARE(audit(QStringLiteral("back to main")), 0);
    }
    const QString other = qEnvironmentVariable("GRAYDR_REPRO_OTHER", "Ratti");
    required<QComboBox>(studio, "configurationCharacter")->setCurrentText(other);
    QApplication::processEvents();
    QCOMPARE(studio->characterId(), other);
    QCOMPARE(audit(QStringLiteral("character ") + other), 0);
    required<QComboBox>(studio, "configurationCharacter")->setCurrentText(character);
    QApplication::processEvents();
    QCOMPARE(audit(QStringLiteral("back to ") + character), 0);
}

void EngineUserConfigurationStudioTest::savesGlobalBaselineAndCharacterOverride() {
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    const QString path = temporary.filePath(QStringLiteral("engine.yaml"));
    writeFile(path, yaml("Scout"));
    UserConfigurationService service(path, schema());
    const ConfigurationReloadResult loaded = service.reload();
    QVERIFY2(loaded.loaded, qPrintable(loaded.error));
    ConfigurationStudio studio(&service, QStringLiteral("Luxur"));
    QVERIFY(studio.load());
    QVERIFY(studio.findChild<QLineEdit*>(
        QStringLiteral("configurationSearch")));
    QVERIFY(studio.styleSheet().contains(
        QStringLiteral("QCheckBox::indicator")));

    QVERIFY(!studio.findChild<QComboBox*>(
        QStringLiteral("globalField.logging.normal_enabled")));
    QComboBox* characterLogging = required<QComboBox>(
        &studio, "configField.logging.normal_enabled");
    QCOMPARE(characterLogging->currentIndex(), 0);
    QCOMPARE(required<QLabel>(&studio,
        "configDefault.character.logging.normal_enabled")->text(),
        QStringLiteral("No"));

    characterLogging->setCurrentIndex(1);
    required<QPushButton>(&studio, "configurationSave")->click();
    QVERIFY(!studio.isDirty());
    ConfigurationLookupResult effective = service.lookup(
        QStringLiteral("character:Luxur"),
        QStringLiteral("logging.normal_enabled"));
    QVERIFY(effective.ok());
    QVERIFY(effective.value.toBool());
    QVERIFY(effective.hasLocalOverride);

}

void EngineUserConfigurationStudioTest::blankCharacterValueUsesGlobalAndSurvivesRestart() {
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    const QString path = temporary.filePath(QStringLiteral("engine.yaml"));
    writeFile(path, yaml("Scout", "false", "true"));
    UserConfigurationService service(path, schema());
    QVERIFY(service.reload().loaded);
    ConfigurationStudio studio(&service, QStringLiteral("Luxur"));
    QVERIFY(studio.load());

    required<QComboBox>(&studio, "configField.logging.normal_enabled")
        ->setCurrentIndex(0);
    required<QPushButton>(&studio, "configurationSave")->click();
    QVERIFY(!studio.isDirty());

    UserConfigurationService restarted(path, schema());
    QVERIFY(restarted.reload().loaded);
    ConfigurationLookupResult result = restarted.lookup(
        QStringLiteral("character:Luxur"),
        QStringLiteral("logging.normal_enabled"));
    QVERIFY(result.ok());
    QVERIFY(!result.value.toBool());
    QVERIFY(!result.hasLocalOverride);
    QVERIFY(!readFile(path).contains("normal_enabled: true"));
}

void EngineUserConfigurationStudioTest::overwriteYamlReloadsEntireKnownGoodDocument() {
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    const QString path = temporary.filePath(QStringLiteral("engine.yaml"));
    writeFile(path, yaml("Scout"));
    UserConfigurationService service(path, schema());
    QVERIFY(service.reload().loaded);
    QString confirmedPath;
    ConfigurationStudio studio(
        &service, QStringLiteral("Luxur"), nullptr,
        [&confirmedPath](const QString& candidate) {
            confirmedPath = candidate;
            return true;
        });
    QVERIFY(studio.load());

    writeFile(path, yaml("Hand-edited", "true"));
    required<QPushButton>(&studio, "configurationReload")->click();
    QCOMPARE(confirmedPath, path);
    QCOMPARE(required<QLineEdit>(
        &studio, "configField.character.title")->text(),
        QStringLiteral("Hand-edited"));
    QCOMPARE(required<QComboBox>(
        &studio, "configField.logging.normal_enabled")->currentIndex(), 0);
    QCOMPARE(required<QLabel>(&studio,
        "configDefault.character.logging.normal_enabled")->text(),
        QStringLiteral("Yes"));
}

void EngineUserConfigurationStudioTest::malformedYamlKeepsKnownGoodEditors() {
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    const QString path = temporary.filePath(QStringLiteral("engine.yaml"));
    writeFile(path, yaml("Scout"));
    UserConfigurationService service(path, schema());
    QVERIFY(service.reload().loaded);
    ConfigurationStudio studio(
        &service, QStringLiteral("Luxur"), nullptr,
        [](const QString&) { return true; });
    QVERIFY(studio.load());
    // Captured after load(): loading re-reads engine.yaml (multi-window
    // freshness), which legitimately publishes a revision. The malformed
    // reload below must not publish another one.
    const quint64 revision = service.revision();

    writeFile(path, QByteArray("schema_version: 1\n characters: broken\n"));
    required<QPushButton>(&studio, "configurationReload")->click();
    QVERIFY(required<QLabel>(&studio, "configurationValidation")->text()
        .contains(QStringLiteral("engine.yaml")));
    QCOMPARE(required<QLineEdit>(
        &studio, "configField.character.title")->text(),
        QStringLiteral("Scout"));
    QCOMPARE(service.revision(), revision);
}

void EngineUserConfigurationStudioTest::managerOwnsOneUnifiedStudio() {
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    const QString path = temporary.filePath(QStringLiteral("engine.yaml"));
    writeFile(path, yaml("Scout"));
    ConfigurationStudioManager manager(path, schema());
    QVERIFY(manager.startupResult().loaded);

    ConfigurationStudio* first = manager.open(QStringLiteral("Luxur"));
    QVERIFY(first);
    QCOMPARE(manager.openCharacter(QStringLiteral("Luxur")), first);
    QVERIFY(!first->findChild<QWidget*>(
        QStringLiteral("globalField.logging.normal_enabled")));
    QVERIFY(first->findChild<QWidget*>(
        QStringLiteral("configField.logging.normal_enabled")));
    QCOMPARE(first->windowTitle(), QStringLiteral("Configuration Studio"));

    // Brachius 2026-09-28: a hidden window comes back from the CURRENT file.
    // The service re-reads a changed file while the window is hidden (a
    // script start does that); reopening must rebuild the pages, not show
    // the old copy with "Reload before saving".
    first->hide();
    writeFile(path, yaml("Changed"));
    QVERIFY(manager.service()->reloadIfFileChanged()
            || manager.service()->reload().loaded);
    QVERIFY(first->isStale());
    QCOMPARE(manager.open(QStringLiteral("Luxur")), first);
    QVERIFY(!first->isStale());
    QCOMPARE(required<QLineEdit>(first, "configField.character.title")->text(),
             QStringLiteral("Changed"));
}

void EngineUserConfigurationStudioTest::primaryFrontendHasOneConfigurationStudioEntryPoint() {
    QFile mainWindowUi(QFINDTESTDATA("../gui/mainwindow.ui"));
    QVERIFY(mainWindowUi.open(QIODevice::ReadOnly));
    const QByteArray ui = mainWindowUi.readAll();
    QVERIFY(ui.contains("<string>Configuration Studio</string>"));
    QVERIFY(!ui.contains("Character Configuration"));

    QFile menuHandler(QFINDTESTDATA("../gui/menuhandler.cpp"));
    QVERIFY(menuHandler.open(QIODevice::ReadOnly));
    const QByteArray menu = menuHandler.readAll();
    QVERIFY(menu.contains("openConfigurationStudio()"));
    QVERIFY(!menu.contains("openGlobal()"));
}

void EngineUserConfigurationStudioTest::packagedSchemaKeepsOnlyCommandsGlobal() {
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    QFile seed(QFINDTESTDATA("../deploy/common/engine.yaml"));
    QVERIFY(seed.open(QIODevice::ReadOnly));
    const QString path = temporary.filePath(QStringLiteral("engine.yaml"));
    writeFile(path, seed.readAll());

    UserConfigurationService service(path, builtInUserConfigurationSchema());
    QVERIFY(service.reload().loaded);
    ConfigurationStudio studio(&service, QStringLiteral("Luxur"));
    QVERIFY(studio.load());
    QVERIFY(studio.findChild<QComboBox*>(
        QStringLiteral("globalField.logging.normal_enabled")) == nullptr);
    QVERIFY(studio.findChild<QComboBox*>(
        QStringLiteral("configField.logging.normal_enabled")));
    QVERIFY(studio.findChild<QWidget*>(
        QStringLiteral("globalField.character.home_town")) == nullptr);
    QVERIFY(studio.findChild<QComboBox*>(
        QStringLiteral("configField.character.home_town")));
    QLineEdit* typeahead = studio.findChild<QLineEdit*>(
        QStringLiteral("configField.traveler.typeahead"));
    QVERIFY(typeahead);
    QVERIFY(typeahead->validator() == nullptr);
    QVERIFY(studio.findChild<QComboBox*>(
        QStringLiteral("configField.traveler.citizenship")));
    // Connection group on the Character page (auto reconnect, 2026-09-12):
    // character-only, so no global editor exists for any of the three.
    QVERIFY(studio.findChild<QComboBox*>(
        QStringLiteral("configField.connection.auto_reconnect")));
    QLineEdit* grace = studio.findChild<QLineEdit*>(
        QStringLiteral("configField.connection.reconnect_grace_seconds"));
    QVERIFY(grace);
    QVERIFY(grace->validator() != nullptr);
    QVERIFY(studio.findChild<QLineEdit*>(
        QStringLiteral("configField.connection.reconnect_max_attempts")));
    QVERIFY(studio.findChild<QWidget*>(
        QStringLiteral("globalField.connection.auto_reconnect")) == nullptr);
    QVERIFY(studio.findChild<QWidget*>(
        QStringLiteral("configField.traveler.facts")) == nullptr);
    QVERIFY(studio.findChild<QLineEdit*>(
        QStringLiteral("globalField.commands.script_prefix")));
}

void EngineUserConfigurationStudioTest::confirmedFieldsUseTheirRequestedCategoriesAndHelp() {
    const QString metadata = QFINDTESTDATA(
        "../deploy/common/scripts/configuration-studio.yaml");
    QVERIFY(!metadata.isEmpty());
    const QString scripts = QFileInfo(metadata).dir().path();
    QString error;
    const QList<ConfigurationFieldSchema> fields = userConfigurationSchema(
        metadata, scripts, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    auto find = [&fields](const QString& id) -> const ConfigurationFieldSchema* {
        for (const auto& field : fields)
            if (field.id == id) return &field;
        return nullptr;
    };
    const QHash<QString, QString> requestedSections = {
        {QStringLiteral("autoloot_fill_gem_pouch_delay"), QStringLiteral("gem-pouches")},
        {QStringLiteral("full_pouch_container"), QStringLiteral("gem-pouches")},
        {QStringLiteral("gem_pouch_adjective"), QStringLiteral("gem-pouches")},
        {QStringLiteral("gem_pouch_noun"), QStringLiteral("gem-pouches")},
        {QStringLiteral("spare_gem_pouch_container"), QStringLiteral("gem-pouches")},
        {QStringLiteral("tie_gem_pouches"), QStringLiteral("gem-pouches")},
        {QStringLiteral("activities.pick_box_sources"), QStringLiteral("locksmithing")},
        {QStringLiteral("skinning"), QStringLiteral("skinning")},
        {QStringLiteral("magic.buff_configuration"), QStringLiteral("buffs")},
        {QStringLiteral("activities.buffing_room"), QStringLiteral("buffs")},
        {QStringLiteral("magic.cambrinth"), QStringLiteral("magic")},
        {QStringLiteral("magic.cambrinth_cap"), QStringLiteral("magic")},
        {QStringLiteral("magic.cambrinth_invoke_exact_amount"), QStringLiteral("magic")},
        {QStringLiteral("box_hunt_minimum"), QStringLiteral("combat")},
        {QStringLiteral("box_loot_limit"), QStringLiteral("combat")},
        {QStringLiteral("osrel_amount"), QStringLiteral("buffs")},
        {QStringLiteral("osrel_mana_threshold"), QStringLiteral("buffs")},
        {QStringLiteral("osrel_no_harness"), QStringLiteral("buffs")},
        {QStringLiteral("osrel_favor_god"), QStringLiteral("buffs")},
        {QStringLiteral("character.trash_container"), QStringLiteral("character")},
        {QStringLiteral("room_aliases"), QStringLiteral("character")},
        {QStringLiteral("handoff_pouch_threshold"), QStringLiteral("handoff")},
        {QStringLiteral("handoff_participants"), QStringLiteral("handoff")},
        {QStringLiteral("almanac_noun"), QStringLiteral("scholarship")},
        {QStringLiteral("almanac_priority_skills"), QStringLiteral("scholarship")},
        {QStringLiteral("almanac_skills"), QStringLiteral("scholarship")},
    };
    for (auto it = requestedSections.constBegin();
         it != requestedSections.constEnd(); ++it) {
        const ConfigurationFieldSchema* field = find(it.key());
        QVERIFY2(field, qPrintable(it.key()));
        QCOMPARE(field->sectionId, it.value());
        QVERIFY2(!field->helpText.trimmed().isEmpty(), qPrintable(it.key()));
    }
    QVERIFY(find(QStringLiteral("pick")) == nullptr);
    QVERIFY(find(QStringLiteral("picking_box_source")) == nullptr);
    int pickSourceFields = 0;
    for (const auto& field : fields)
        if (field.id == QStringLiteral("activities.pick_box_sources"))
            ++pickSourceFields;
    QCOMPARE(pickSourceFields, 1);
    const ConfigurationFieldSchema* weapon = find(QStringLiteral("weapon_training"));
    const ConfigurationFieldSchema* safeRoom = find(QStringLiteral("safe_room"));
    const ConfigurationFieldSchema* namedRooms = find(QStringLiteral("room_aliases"));
    QVERIFY(weapon);
    QCOMPARE(weapon->sectionId, QStringLiteral("combat"));
    QCOMPARE(weapon->fieldOrder, 0);
    QVERIFY(safeRoom && namedRooms);
    QCOMPARE(namedRooms->fieldOrder, safeRoom->fieldOrder + 1);
    QVERIFY(!find(QStringLiteral("hometown")));
    QVERIFY(!find(QStringLiteral("magic.known_spells")));
    QVERIFY(!find(QStringLiteral("character.known_spells")));
    QVERIFY(!find(QStringLiteral("waggle_sets")));
    QVERIFY(!find(QStringLiteral("buff_spells")));
    QVERIFY(!find(QStringLiteral("buff_nonspells")));
    QVERIFY(!find(QStringLiteral("combat_buff_waggle")));
    QVERIFY(!find(QStringLiteral("prehunt_buffing_room")));
    QVERIFY(!find(QStringLiteral("activities.safe_room")));
    QVERIFY(!find(QStringLiteral("cambrinth")));
    QVERIFY(!find(QStringLiteral("cambrinth_cap")));
    QVERIFY(!find(QStringLiteral("worn_trashcan")));
    QVERIFY(!find(QStringLiteral("worn_trashcan_verb")));
    QVERIFY(!find(QStringLiteral("activities.tendme_worn_trashcan")));
    QVERIFY(!find(QStringLiteral("activities.outdoorsmanship_worn_trashcan")));
    // Tools and belts live on the Gear page only (Brachius 2026-10-04): no
    // Crafting-page tool list or belt is a field any more, and the four
    // Cleric ritual items are on the Theurgy page under the ids the hunt
    // reads, once each.
    for (const auto& field : fields) {
        QVERIFY2(!(field.id.startsWith(QStringLiteral("crafting."))
                   && (field.id.endsWith(QStringLiteral("_belt"))
                       || field.id.endsWith(QStringLiteral("_tools")))),
                 qPrintable(field.id));
    }
    QVERIFY(!find(QStringLiteral("activities.carving_belt")));
    QVERIFY(!find(QStringLiteral("activities.engineering_belt")));
    for (const QString &id : {QStringLiteral("prayer_mat"),
                              QStringLiteral("prayer_mat_container"),
                              QStringLiteral("flint_lighter"),
                              QStringLiteral("theurgy_supply_container")}) {
        const ConfigurationFieldSchema* ritual = find(id);
        QVERIFY2(ritual, qPrintable(id));
        QCOMPARE(ritual->sectionId, QStringLiteral("theurgy"));
        QVERIFY2(!find(QStringLiteral("activities.") + id), qPrintable(id));
    }
    QVERIFY(!find(QStringLiteral("activities.favor_god")));
    QVERIFY(!find(QStringLiteral("activities.water_holder")));
    QVERIFY(!find(QStringLiteral("activities.ignored_npcs")));
    QVERIFY(find(QStringLiteral("favor_god")));
    QVERIFY(find(QStringLiteral("water_holder")));
    QVERIFY(find(QStringLiteral("ignored_npcs")));
    QVERIFY(!find(QStringLiteral("activities.sort_auto_head")));
    QVERIFY(!find(QStringLiteral("workorders.override_store")));
    QVERIFY(!find(QStringLiteral("activities.burgle_lockpick_container")));
    QVERIFY(find(QStringLiteral("activities.pick_lockpick_container")));
    for (const auto &field : fields)
        QVERIFY2(field.sectionId != QStringLiteral("hunt"),
                 qPrintable(field.id));
    QVERIFY(!find(QStringLiteral("magic.osrel_amount")));
    QVERIFY(!find(QStringLiteral("magic.osrel_harness")));
    QVERIFY(!find(QStringLiteral("magic.osrel_favor_god")));
    const ConfigurationFieldSchema* osrel = find(QStringLiteral("osrel_amount"));
    QVERIFY(osrel);
    QCOMPARE(osrel->applicableGuilds, QStringList({QStringLiteral("Cleric")}));
    const ConfigurationFieldSchema* osrelFavorGod = find(
        QStringLiteral("osrel_favor_god"));
    QVERIFY(osrelFavorGod);
    QCOMPARE(osrelFavorGod->applicableGuilds,
             QStringList({QStringLiteral("Cleric")}));
    const ConfigurationFieldSchema* training = find(QStringLiteral("magic.training"));
    QVERIFY(training);
    const QJsonObject trainingProperties = training->valueSchema.value(
        QStringLiteral("properties")).toObject();
    QVERIFY(!trainingProperties.contains(QStringLiteral("tarantula_noun")));
    QVERIFY(!trainingProperties.contains(QStringLiteral("trash_container")));
    QCOMPARE(trainingProperties.value(QStringLiteral("room")).toObject()
                 .value(QStringLiteral("type")).toString(),
             QStringLiteral("string"));
    const QJsonObject spells = trainingProperties.value(
        QStringLiteral("spells")).toObject();
    QCOMPARE(spells.value(QStringLiteral("fixed_keys")).toArray().size(), 4);
    const ConfigurationFieldSchema* materials = find(
        QStringLiteral("workorders.materials"));
    QVERIFY(materials);
    const QJsonObject materialProperties = materials->valueSchema.value(
        QStringLiteral("properties")).toObject();
    const QJsonObject metal = materialProperties.value(
        QStringLiteral("metal_type")).toObject();
    QCOMPARE(metal.value(QStringLiteral("type")).toString(),
             QStringLiteral("enum"));
    const QJsonArray metalChoices = metal.value(
        QStringLiteral("choices")).toArray();
    QVERIFY(metalChoices.size() >= 2);
    QCOMPARE(metalChoices.first().toObject().value(
                 QStringLiteral("value")).toString(),
             QStringLiteral("bronze"));
    QVERIFY(metalChoices.at(1).toObject().value(
        QStringLiteral("label")).toString().contains(
            QStringLiteral("50 volumes")));
    const ConfigurationFieldSchema* egg = find(QStringLiteral("egg"));
    const ConfigurationFieldSchema* cries = find(QStringLiteral("battle_cries"));
    const ConfigurationFieldSchema* summoned = find(QStringLiteral("summoned_weapons"));
    const ConfigurationFieldSchema* lastRites = find(QStringLiteral("last_rites"));
    const ConfigurationFieldSchema* roarHelm = find(QStringLiteral("roar_helm_noun"));
    QVERIFY(egg && cries && summoned && lastRites && roarHelm);
    QVERIFY(egg->applicableGuilds.isEmpty());
    QCOMPARE(cries->applicableGuilds,
             QStringList({QStringLiteral("Barbarian"), QStringLiteral("Bard")}));
    QVERIFY(summoned->applicableGuilds.isEmpty());
    QCOMPARE(lastRites->applicableGuilds,
             QStringList({QStringLiteral("Cleric")}));
    QCOMPARE(roarHelm->applicableGuilds,
             QStringList({QStringLiteral("Barbarian")}));
}

void EngineUserConfigurationStudioTest::combatPageFiltersGuildFieldsAndExplainsEveryShownSetting() {
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    const QString metadata = QFINDTESTDATA(
        "../deploy/common/scripts/configuration-studio.yaml");
    QVERIFY(!metadata.isEmpty());
    const QString scripts = QFileInfo(metadata).dir().path();
    QString schemaError;
    const QList<ConfigurationFieldSchema> fields = userConfigurationSchema(
        metadata, scripts, &schemaError);
    QVERIFY2(schemaError.isEmpty(), qPrintable(schemaError));
    const QString path = temporary.filePath(QStringLiteral("engine.yaml"));
    writeFile(path, QByteArray(
        "schema_version: 1\n"
        "global:\n"
        "  aura_frequency: 60\n"
        "  warhorn: warhorn\n"
        "  battle_cry_cooldown: 90\n"
        "  paladin_use_badge: true\n"
        "  egg: egg\n"
        "characters:\n"
        "  Jang:\n"
        "    character: {guild: Trader}\n"
        "  Dehaka:\n"
        "    character: {guild: Barbarian}\n"
        "  Tirax:\n"
        "    character: {guild: Cleric}\n"));
    UserConfigurationService service(path, fields);
    const ConfigurationReloadResult loaded = service.reload();
    QVERIFY2(loaded.loaded, qPrintable(loaded.error));

    ConfigurationStudio trader(&service, QStringLiteral("Jang"));
    trader.setGuildResolver([](const QString&) {
        return QStringLiteral("Trader");
    });
    QVERIFY(trader.load());
    QWidget* aura = trader.findChild<QWidget*>(
        QStringLiteral("configField.aura_frequency"));
    QWidget* egg = trader.findChild<QWidget*>(
        QStringLiteral("configField.egg"));
    QVERIFY(aura);
    QVERIFY(egg);
    QVERIFY(!aura->toolTip().isEmpty());
    QVERIFY(!egg->toolTip().isEmpty());
    QVERIFY(!trader.findChild<QWidget*>(QStringLiteral("configField.warhorn")));
    QVERIFY(!trader.findChild<QWidget*>(
        QStringLiteral("configField.battle_cry_cooldown")));
    QVERIFY(!trader.findChild<QWidget*>(
        QStringLiteral("configField.paladin_use_badge")));
    QVERIFY(!trader.findChild<QWidget*>(
        QStringLiteral("configField.magic.known_spells")));
    QVERIFY(!trader.findChild<QWidget*>(
        QStringLiteral("configField.character.known_spells")));
    QVERIFY(trader.findChild<QWidget*>(
        QStringLiteral("configField.activities.trading_train")));
    QVERIFY(!trader.findChild<QWidget*>(
        QStringLiteral("configField.activities.barb_magic")));
    QVERIFY(!trader.findChild<QWidget*>(
        QStringLiteral("configField.activities.theurgy_hometown")));
    for (QWidget* editor : trader.findChildren<QWidget*>()) {
        if (!editor->objectName().startsWith(QStringLiteral("configField.")))
            continue;
        QVERIFY2(!editor->toolTip().trimmed().isEmpty(),
                 qPrintable(editor->objectName()));
    }

    ConfigurationStudio barbarian(&service, QStringLiteral("Dehaka"));
    barbarian.setGuildResolver([](const QString&) {
        return QStringLiteral("Barbarian");
    });
    QVERIFY(barbarian.load());
    QWidget* warhorn = barbarian.findChild<QWidget*>(
        QStringLiteral("configField.warhorn"));
    QWidget* cries = barbarian.findChild<QWidget*>(
        QStringLiteral("configField.battle_cry_cooldown"));
    QVERIFY(warhorn);
    QVERIFY(cries);
    QVERIFY(!warhorn->toolTip().isEmpty());
    QVERIFY(!cries->toolTip().isEmpty());
    QVERIFY(!barbarian.findChild<QWidget*>(
        QStringLiteral("configField.aura_frequency")));
    QVERIFY(barbarian.findChild<QWidget*>(
        QStringLiteral("configField.activities.barb_magic")));
    QVERIFY(!barbarian.findChild<QWidget*>(
        QStringLiteral("configField.activities.trading_train")));

    ConfigurationStudio cleric(&service, QStringLiteral("Tirax"));
    cleric.setGuildResolver([](const QString&) {
        return QStringLiteral("Cleric");
    });
    QVERIFY(cleric.load());
    QVERIFY(cleric.findChild<QWidget*>(
        QStringLiteral("configField.activities.theurgy_hometown")));
    QVERIFY(!cleric.findChild<QWidget*>(
        QStringLiteral("configField.activities.barb_magic")));
    QVERIFY(!cleric.findChild<QWidget*>(
        QStringLiteral("configField.activities.trading_train")));
}

void EngineUserConfigurationStudioTest::buffObjectsKeepSpellNamesAndReadableHierarchy() {
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    const QString path = temporary.filePath(QStringLiteral("engine.yaml"));
    writeFile(path, QByteArray(
        "schema_version: 1\n"
        "characters:\n"
        "  Brachius:\n"
        "    magic:\n"
        "      buff_configuration:\n"
        "        sets:\n"
        "          default:\n"
        "            - name: Claws of the Cougar\n"
        "              mana: 20\n"
        "              cambrinth: [20, 20, 20, 20]\n"));
    const QString metadata = QFINDTESTDATA(
        "../deploy/common/scripts/configuration-studio.yaml");
    QVERIFY(!metadata.isEmpty());
    QString schemaError;
    const QList<ConfigurationFieldSchema> fields = userConfigurationSchema(
        metadata, QFileInfo(metadata).dir().path(), &schemaError);
    QVERIFY2(schemaError.isEmpty(), qPrintable(schemaError));
    UserConfigurationService service(path, fields);
    QVERIFY(service.reload().loaded);
    ConfigurationStudio studio(&service, QStringLiteral("Brachius"));
    QVERIFY(studio.load());
    studio.resize(1280, 780);
    studio.show();

    QVERIFY(studio.findChild<QWidget*>(
        QStringLiteral("configurationStructuredGroup.magic")) == nullptr);

    QListWidget* navigation = required<QListWidget>(
        &studio, "configurationSections");
    for (int row = 0; row < navigation->count(); ++row) {
        if (navigation->item(row)->text() == QStringLiteral("Buffs")) {
            navigation->setCurrentRow(row);
            break;
        }
    }
    QCoreApplication::processEvents();

    QGroupBox* group = required<QGroupBox>(
        &studio, "configurationStructuredGroup.magic.buff_configuration");
    QCOMPARE(group->title(), QStringLiteral("Buff configuration"));
    QTreeWidget* tree = required<QTreeWidget>(group, "schemaValueTree");
    QVERIFY(tree->minimumHeight() >= 480);
    QVERIFY(tree->topLevelItemCount() == 1);
    bool foundSpell = false;
    for (QLineEdit* editor : group->findChildren<QLineEdit*>())
        if (editor->text() == QStringLiteral("Claws of the Cougar"))
            foundSpell = true;
    QVERIFY(foundSpell);

    std::function<QTreeWidgetItem*(QTreeWidgetItem*)> findCambrinth =
        [&](QTreeWidgetItem *item) -> QTreeWidgetItem* {
        if (item->text(0).contains(QStringLiteral("Cambrinth"),
                                  Qt::CaseInsensitive))
            return item;
        if (QCheckBox *check = qobject_cast<QCheckBox*>(
                tree->itemWidget(item, 0))) {
            if (check->text().contains(QStringLiteral("Cambrinth"),
                                       Qt::CaseInsensitive))
                return item;
        }
        for (int index = 0; index < item->childCount(); ++index)
            if (QTreeWidgetItem *found = findCambrinth(item->child(index)))
                return found;
        return nullptr;
    };
    QTreeWidgetItem *cambrinth = findCambrinth(tree->topLevelItem(0));
    QVERIFY(cambrinth);
    QCOMPARE(cambrinth->childCount(), 4);
    for (QTreeWidgetItem *parent = cambrinth->parent(); parent;
         parent = parent->parent())
        parent->setExpanded(true);
    cambrinth->setExpanded(true);
    QApplication::processEvents();
    QVERIFY(cambrinth->isExpanded());
    cambrinth->setExpanded(false);
    QApplication::processEvents();
    QVERIFY(cambrinth->isExpanded());
    for (int index = 0; index + 1 < cambrinth->childCount(); ++index) {
        const QRect above = tree->visualItemRect(cambrinth->child(index));
        const QRect below = tree->visualItemRect(cambrinth->child(index + 1));
        QVERIFY(above.isValid());
        QVERIFY(below.isValid());
        QVERIFY(above.bottom() < below.top());
    }

    const QString screenshot = QDir(QCoreApplication::applicationDirPath())
        .filePath(QStringLiteral("configuration-studio-buffs-hierarchy.png"));
    QVERIFY2(studio.grab().save(screenshot), qPrintable(screenshot));
}

void EngineUserConfigurationStudioTest::craftingPageGroupsBeltsSharedAndDisciplineSettings() {
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    const QString path = temporary.filePath(QStringLiteral("engine.yaml"));
    writeFile(path, QByteArray(
        "schema_version: 1\ncharacters:\n  Brachius: {}\n"));
    const QString metadata = QFINDTESTDATA(
        "../deploy/common/scripts/configuration-studio.yaml");
    QVERIFY(!metadata.isEmpty());
    QString schemaError;
    const QList<ConfigurationFieldSchema> fields = userConfigurationSchema(
        metadata, QFileInfo(metadata).dir().path(), &schemaError);
    QVERIFY2(schemaError.isEmpty(), qPrintable(schemaError));
    UserConfigurationService service(path, fields);
    QVERIFY(service.reload().loaded);
    ConfigurationStudio studio(&service, QStringLiteral("Brachius"));
    QVERIFY(studio.load());
    studio.resize(1280, 900);
    studio.show();

    QListWidget *navigation = required<QListWidget>(
        &studio, "configurationSections");
    for (int row = 0; row < navigation->count(); ++row) {
        if (navigation->item(row)->text() == QStringLiteral("Crafting")) {
            navigation->setCurrentRow(row);
            break;
        }
    }
    QApplication::processEvents();

    const QStringList headings = {
        QStringLiteral("shared-crafting-settings"),
        QStringLiteral("outfitting-settings"),
        QStringLiteral("forging-settings"),
        QStringLiteral("engineering-settings"),
        QStringLiteral("workorder-settings")
    };
    int priorY = -1;
    for (const QString &headingName : headings) {
        QLabel *heading = required<QLabel>(&studio,
            qPrintable(QStringLiteral("configurationGroupHeading.")
                + headingName));
        QVERIFY(heading->font().bold());
        const int y = heading->mapTo(&studio, QPoint()).y();
        QVERIFY2(y > priorY, qPrintable(headingName));
        priorY = y;
    }
}


void EngineUserConfigurationStudioTest::masterTrainEditorRendersCompactActivityCards() {
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    const QString path = temporary.filePath(QStringLiteral("engine.yaml"));
    writeFile(path, QByteArray(
        "schema_version: 1\n"
        "characters:\n"
        "  Luxur:\n"
        "    master_train:\n"
        "      plan:\n"
        "        - activity: athletics\n"
        "          args: max cliffs\n"
        "          room: '2014100'\n"
        "          before:\n"
        "            - activity: sell-loot\n"
        "              args: vault\n"
        "            - burgle\n"
        "            - pouch-appraisal\n"
        "            - trader-perc\n"
        "            - repair-dropoff\n"
        "            - activity: pick\n"
        "              args: all\n"
        "          after:\n"
        "            - repair-pickup\n"
        "            - activity: performance\n"
        "              args: '34'\n"
        "            - activity: sell-loot\n"
        "              args: vault\n"
        "            - activity: buffs\n"
        "              args: default force\n"
        "            - pouch-appraisal\n"));
    UserConfigurationService service(path, schema());
    QVERIFY(service.reload().loaded);
    MasterTrainStudioPage page(&service, QStringLiteral("Luxur"));
    page.resize(1200, 800);
    page.show();
    QApplication::processEvents();

    QVERIFY(required<QWidget>(&page, "masterTrainCard.0"));
    QCOMPARE(required<QLabel>(&page, "masterTrainCardTitle.0")->text(),
             QStringLiteral("athletics"));
    QComboBox *mainActivity = required<QComboBox>(
        &page, "masterTrainMainActivity.0");
    QCOMPARE(mainActivity->currentData().toString(), QStringLiteral("athletics"));
    QVERIFY(mainActivity->toolTip().contains(QStringLiteral("Athletics")));
    QComboBox *mainArguments = required<QComboBox>(
        &page, "masterTrainMainArguments.0");
    QVERIFY(!mainArguments->toolTip().isEmpty());
    QCOMPARE(mainArguments->lineEdit()->text(), QStringLiteral("max, cliffs"));
    mainArguments->showPopup();
    mainArguments->hidePopup();
    QApplication::processEvents();
    QCOMPARE(mainArguments->lineEdit()->text(), QStringLiteral("max, cliffs"));
    QComboBox* room = required<QComboBox>(&page, "masterTrainRoom.0");
    QCOMPARE(room->currentText(), QStringLiteral("2014100"));
    QVERIFY(!room->toolTip().isEmpty());
    QVERIFY(!required<QPushButton>(
        &page, "masterTrainMainOptions.0")->toolTip().isEmpty());
    QCOMPARE(required<QComboBox>(
        &page, "masterTrainBeforeActivity.0.0")->currentData().toString(),
        QStringLiteral("sell-loot"));
    QCOMPARE(required<QComboBox>(
        &page, "masterTrainBeforeArguments.0.0")->lineEdit()->text(),
        QStringLiteral("vault"));
    QCOMPARE(required<QComboBox>(
        &page, "masterTrainBeforeActivity.0.5")->currentData().toString(),
        QStringLiteral("pick"));
    QVERIFY(!required<QComboBox>(
        &page, "masterTrainBeforeArguments.0.1")->isVisibleTo(&page));
    QCOMPARE(required<QComboBox>(
        &page, "masterTrainAfterActivity.0.4")->currentData().toString(),
        QStringLiteral("pouch-appraisal"));
    QCOMPARE(required<QComboBox>(
        &page, "masterTrainAfterArguments.0.3")->lineEdit()->text(),
        QStringLiteral("default, force"));
    QScrollArea *beforeScroll = required<QScrollArea>(
        &page, "masterTrainBeforeScroll.0");
    QVERIFY(beforeScroll->verticalScrollBarPolicy() == Qt::ScrollBarAsNeeded);
    QVERIFY(!page.findChild<QWidget*>(QStringLiteral("masterTrainCatalog")));
    QVERIFY(!page.findChild<QWidget*>(QStringLiteral("masterTrainPlan")));
    for (QAbstractButton* control : page.findChildren<QAbstractButton*>()) {
        if (!control->isVisibleTo(&page)) continue;
        QVERIFY2(!control->toolTip().trimmed().isEmpty(),
                 qPrintable(control->objectName().isEmpty()
                    ? control->text() : control->objectName()));
    }
    for (QComboBox* control : page.findChildren<QComboBox*>()) {
        if (!control->isVisibleTo(&page)) continue;
        QVERIFY2(!control->toolTip().trimmed().isEmpty(),
                 qPrintable(control->objectName()));
    }

    page.resize(1400, 900);
    page.show();
    QApplication::processEvents();
    QVERIFY(beforeScroll->verticalScrollBar()->maximum() > 0);
    page.hide();

    ConfigurationStudio studio(&service, QStringLiteral("Luxur"));
    studio.setMasterTrainPageFactory(
        [&service](const QString &characterId) -> ConfigurationStudioPage* {
            return new MasterTrainStudioPage(&service, characterId);
        });
    QVERIFY(studio.load());
    QListWidget *sections = required<QListWidget>(
        &studio, "configurationSections");
    for (int row = 0; row < sections->count(); ++row) {
        if (sections->item(row)->text() == QStringLiteral("Master Train")) {
            sections->setCurrentRow(row);
            break;
        }
    }
    studio.resize(1600, 950);
    studio.show();
    QApplication::processEvents();
    const QString screenshot = QDir::current().filePath(
        QStringLiteral("master-train-studio-compact-cards.png"));
    QVERIFY2(studio.grab().save(screenshot), qPrintable(screenshot));
}

void EngineUserConfigurationStudioTest::handoffSettingsHaveTheirOwnCategory() {
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    const QString path = temporary.filePath(QStringLiteral("engine.yaml"));
    writeFile(path, QByteArray(
        "schema_version: 1\n"
        "characters:\n"
        "  Luxur:\n"
        "    handoff_pouch_threshold: 2\n"
        "    master_train:\n"
        "      plan:\n"
        "        - athletics\n"));

    QList<ConfigurationFieldSchema> fields = schema();
    ConfigurationFieldSchema handoff;
    handoff.id = QStringLiteral("handoff_pouch_threshold");
    handoff.sectionId = QStringLiteral("handoff");
    handoff.sectionLabel = QStringLiteral("Handoff");
    handoff.sectionOrder = 45;
    handoff.label = QStringLiteral("Full pouches before handoff");
    handoff.helpText = QStringLiteral("Request a handoff after this many pouches.");
    handoff.type = ConfigurationFieldType::Integer;
    handoff.scope = ConfigurationFieldScope::CharacterOnly;
    handoff.hasDefault = false;
    fields.append(handoff);

    UserConfigurationService service(path, fields);
    const ConfigurationReloadResult loaded = service.reload();
    QVERIFY2(loaded.loaded, qPrintable(loaded.error));
    ConfigurationStudio studio(&service, QStringLiteral("Luxur"));
    studio.setMasterTrainPageFactory(
        [&service](const QString &characterId) -> ConfigurationStudioPage* {
            return new MasterTrainStudioPage(&service, characterId);
        });
    QVERIFY(studio.load());

    QListWidget *sections = required<QListWidget>(
        &studio, "configurationSections");
    int masterTrainRows = 0;
    int handoffRows = 0;
    for (int row = 0; row < sections->count(); ++row) {
        if (sections->item(row)->text() == QStringLiteral("Master Train")) {
            ++masterTrainRows;
        }
        if (sections->item(row)->text() == QStringLiteral("Handoff"))
            ++handoffRows;
    }
    QCOMPARE(masterTrainRows, 1);
    QCOMPARE(handoffRows, 1);
    QVERIFY(!studio.findChild<QWidget*>(
        QStringLiteral("configurationMerged.character:master-train")));
    QVERIFY(studio.findChild<QLineEdit*>(
        QStringLiteral("configField.handoff_pouch_threshold")));
}

void EngineUserConfigurationStudioTest::masterTrainEditorBuildsNestedPlanWithDropdowns() {
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    const QString path = temporary.filePath(QStringLiteral("engine.yaml"));
    writeFile(path, QByteArray(
        "schema_version: 1\ncharacters:\n  Luxur:\n    master_train:\n"
        "      plan: []\n"));
    UserConfigurationService service(path, schema());
    QVERIFY(service.reload().loaded);
    MasterTrainStudioPage page(&service, QStringLiteral("Luxur"));
    page.resize(1200, 800);
    page.show();
    QApplication::processEvents();
    QPushButton *addActivity = required<QPushButton>(
        &page, "masterTrainAddActivity");
    addActivity->click();
    QApplication::processEvents();
    QVERIFY(page.isDirty());
    QComboBox *mainActivity = required<QComboBox>(
        &page, "masterTrainMainActivity.0");
    mainActivity->setCurrentIndex(
        mainActivity->findData(QStringLiteral("performance")));
    QApplication::processEvents();
    QComboBox *mainArguments = required<QComboBox>(
        &page, "masterTrainMainArguments.0");
    clickArgumentChoice(mainArguments, QStringLiteral("34"));
    clickArgumentChoice(mainArguments, QStringLiteral("noclean"));
    QCOMPARE(mainArguments->lineEdit()->text(), QStringLiteral("34, noclean"));

    required<QPushButton>(&page, "masterTrainAddBefore.0")->click();
    QApplication::processEvents();
    QComboBox *beforeActivity = required<QComboBox>(
        &page, "masterTrainBeforeActivity.0.0");
    beforeActivity->setCurrentIndex(
        beforeActivity->findData(QStringLiteral("sell-loot")));
    QApplication::processEvents();
    QComboBox *beforeArguments = required<QComboBox>(
        &page, "masterTrainBeforeArguments.0.0");
    setArgumentChecked(beforeArguments, QStringLiteral("vault"));

    const QStringList afterActivities = {
        QStringLiteral("repair-pickup"), QStringLiteral("performance"),
        QStringLiteral("sell-loot"), QStringLiteral("buffs"),
        QStringLiteral("pouch-appraisal")};
    for (int index = 0; index < afterActivities.size(); ++index) {
        required<QPushButton>(&page, "masterTrainAddAfter.0")->click();
        QApplication::processEvents();
        QComboBox *afterActivity = required<QComboBox>(
            &page, qPrintable(QStringLiteral("masterTrainAfterActivity.0.%1")
                .arg(index)));
        afterActivity->setCurrentIndex(
            afterActivity->findData(afterActivities.at(index)));
        QApplication::processEvents();
    }

    QString error;
    QVERIFY2(page.saveChanges(&error), qPrintable(error));
    const auto saved = service.masterTrainConfiguration(QStringLiteral("Luxur"));
    QVERIFY2(saved.ok, qPrintable(saved.error));
    QCOMPARE(saved.configuration.plan.size(), 1);
    QCOMPARE(saved.configuration.plan.first().arguments,
             QStringLiteral("34 noclean"));
    QCOMPARE(saved.configuration.plan.first().before.size(), 1);
    QCOMPARE(saved.configuration.plan.first().before.first().activity,
             QStringLiteral("sell-loot"));
    QCOMPARE(saved.configuration.plan.first().before.first().arguments,
             QStringLiteral("vault"));
    QCOMPARE(saved.configuration.plan.first().after.size(), 5);
    QCOMPARE(saved.configuration.plan.first().after.at(3).activity,
             QStringLiteral("buffs"));
}

void EngineUserConfigurationStudioTest::huntCardEditsBoxCollectionPolicy() {
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    const QString path = temporary.filePath(QStringLiteral("engine.yaml"));
    writeFile(path, QByteArray(
        "schema_version: 1\ncharacters:\n  Luxur:\n    master_train:\n"
        "      plan:\n        - activity: hunt\n          stop_on_boxes: true\n"));
    UserConfigurationService service(path, schema());
    QVERIFY(service.reload().loaded);
    MasterTrainStudioPage page(&service, QStringLiteral("Luxur"));
    QCheckBox* boxes = required<QCheckBox>(
        &page, "masterTrainHuntBoxes.0");
    QVERIFY(boxes->isChecked());
    QVERIFY(boxes->toolTip().contains(
        QStringLiteral("does not control ordinary box looting")));
    boxes->setChecked(false);
    boxes->setChecked(true);

    QString error;
    QVERIFY2(page.saveChanges(&error), qPrintable(error));
    const auto saved = service.masterTrainConfiguration(QStringLiteral("Luxur"));
    QVERIFY2(saved.ok, qPrintable(saved.error));
    QVERIFY(saved.configuration.plan.first().extra.value(
        QStringLiteral("boxes")).toBool());
    QVERIFY(!saved.configuration.plan.first().extra.contains(
        QStringLiteral("stop_on_boxes")));
}

void EngineUserConfigurationStudioTest::huntCardConfiguresTarantulaAndCompactResults() {
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    const QString path = temporary.filePath(QStringLiteral("engine.yaml"));
    writeFile(path, QByteArray(
        "schema_version: 1\ncharacters:\n  Luxur:\n    master_train:\n"
        "      plan:\n        - activity: hunt\n          tarantula: true\n"
        "          tarantula_stop:\n            threshold: 30\n"
        "            skills: [Bow]\n          hunt_results:\n"
        "            duration:\n              actions:\n"
        "                - {activity: tendme, room: safe_room}\n"
        "              hunt_again: true\n"
        "            already_trained: {hunt_again: false}\n"));
    UserConfigurationService service(path, schema());
    QVERIFY(service.reload().loaded);
    MasterTrainStudioPage page(&service, QStringLiteral("Luxur"));

    QCheckBox *tarantula = required<QCheckBox>(
        &page, "masterTrainHuntTarantula.0");
    QVERIFY(tarantula->isChecked());
    QVERIFY(tarantula->toolTip().contains(QStringLiteral("every Hunt")));
    QPushButton *cutoff = required<QPushButton>(
        &page, "masterTrainHuntTarantulaStop.0");
    QVERIFY(cutoff->isEnabled());
    QVERIFY(cutoff->toolTip().contains(QStringLiteral("Hunt continues")));

    QVERIFY(page.findChild<QLabel*>(
        QStringLiteral("masterTrainHuntResultLabel.0.duration")));
    QVERIFY(!page.findChild<QLabel*>(
        QStringLiteral("masterTrainHuntResultLabel.0.already_trained")));
    QComboBox *addResult = required<QComboBox>(
        &page, "masterTrainAddHuntResult.0");
    QCOMPARE(addResult->findData(QStringLiteral("already_trained")), -1);
    QCOMPARE(addResult->findData(QStringLiteral("tarantula_complete")), -1);
    QCOMPARE(addResult->findData(QStringLiteral("bleeding")) > 0, true);
    // Twelve supported configurable reasons (low_vitality joined 2026-09-22),
    // one already configured, plus the placeholder: the page does not
    // pre-render the entire reason list.
    QCOMPARE(addResult->count(), 12);
    addResult->setCurrentIndex(
        addResult->findData(QStringLiteral("bleeding")));
    QApplication::processEvents();
    QVERIFY(page.findChild<QLabel*>(
        QStringLiteral("masterTrainHuntResultLabel.0.bleeding")));

    tarantula = required<QCheckBox>(&page, "masterTrainHuntTarantula.0");
    tarantula->setChecked(false);
    tarantula->setChecked(true);
    QString error;
    QVERIFY2(page.saveChanges(&error), qPrintable(error));
    const auto saved = service.masterTrainConfiguration(QStringLiteral("Luxur"));
    QVERIFY2(saved.ok, qPrintable(saved.error));
    const QJsonObject extra = saved.configuration.plan.first().extra;
    QVERIFY(extra.value(QStringLiteral("tarantula")).toBool());
    QCOMPARE(extra.value(QStringLiteral("tarantula_stop")).toObject()
                 .value(QStringLiteral("threshold")).toInt(), 30);
    const QJsonObject results = extra.value(
        QStringLiteral("hunt_results")).toObject();
    QVERIFY(results.contains(QStringLiteral("duration")));
    QVERIFY(results.contains(QStringLiteral("bleeding")));
    QVERIFY(!results.contains(QStringLiteral("already_trained")));
}

void EngineUserConfigurationStudioTest::masterTrainEditorPreservesUnknownActivityOptions() {
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    const QString path = temporary.filePath(QStringLiteral("engine.yaml"));
    writeFile(path, QByteArray(
        "schema_version: 1\ncharacters:\n  Luxur:\n    master_train:\n"
        "      continue_on_error: true\n"
        "      plan:\n"
        "        - activity: new-activity\n"
        "          enabled: true\n"
        "          thresholds: {low: 4, high: 17}\n"
        "          before:\n"
        "            - activity: buffs\n"
        "              retry_count: 3\n"));
    UserConfigurationService service(path, schema());
    QVERIFY(service.reload().loaded);
    MasterTrainStudioPage page(&service, QStringLiteral("Luxur"));
    QComboBox *room = required<QComboBox>(&page, "masterTrainRoom.0");
    room->setCurrentText(QStringLiteral("safe_room"));
    QApplication::processEvents();

    QString error;
    QVERIFY2(page.saveChanges(&error), qPrintable(error));
    const auto saved = service.masterTrainConfiguration(QStringLiteral("Luxur"));
    QVERIFY2(saved.ok, qPrintable(saved.error));
    QCOMPARE(saved.configuration.extra.value(
                     QStringLiteral("continue_on_error")).toBool(), true);
    QCOMPARE(saved.configuration.plan.first().room,
             QStringLiteral("safe_room"));
    QCOMPARE(saved.configuration.plan.first().extra.value(
                     QStringLiteral("enabled")).toBool(), true);
    QCOMPARE(saved.configuration.plan.first().extra.value(
                     QStringLiteral("thresholds")).toObject().value(
                     QStringLiteral("high")).toInt(), 17);
    QCOMPARE(saved.configuration.plan.first().before.first().extra.value(
                     QStringLiteral("retry_count")).toInt(), 3);
}

void EngineUserConfigurationStudioTest::
        hiddenFieldsSkipRenderingAndComeBackThroughLayoutStore() {
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    ClientSettings::configureProfilesRoot(temporary.path());
    const QString path = temporary.filePath(QStringLiteral("engine.yaml"));
    writeFile(path, yaml("Scout"));
    UserConfigurationService service(path, schema());
    QVERIFY(service.reload().loaded);

    StudioLayoutStore::setLayout(QStringLiteral("character:logging"),
        {QStringLiteral("logging.normal_enabled")}, {});
    ConfigurationStudio studio(&service, QStringLiteral("Luxur"));
    QVERIFY(studio.load());

    // The hidden field is built but stays off the page; neighbors intact.
    QListWidget* navigation = required<QListWidget>(
        &studio, "configurationSections");
    for (int row = 0; row < navigation->count(); ++row)
        if (navigation->item(row)->data(Qt::UserRole + 2).toString()
                == QStringLiteral("character:logging"))
            navigation->setCurrentRow(row);
    QCoreApplication::processEvents();
    QComboBox* hiddenEditor = required<QComboBox>(
        &studio, "configField.logging.normal_enabled");
    QVERIFY(!hiddenEditor->isVisibleTo(&studio));
    QVERIFY(studio.findChild<QLineEdit*>(
        QStringLiteral("configField.character.title")));
    QPushButton* organize = studio.findChild<QPushButton*>(
        QStringLiteral("configurationOrganize.character:logging"));
    QVERIFY(organize);
    QVERIFY(organize->text().contains(QStringLiteral("1")));

    // User 2026-09-15: "search should also find hidden fields". A match
    // reveals the row with a Show button in place of Hide; Show brings
    // it back for this character and it stays once the search clears.
    QLineEdit* search = required<QLineEdit>(&studio, "configurationSearch");
    // Brachius 2026-10-04: the search can be told to look at shown fields
    // only, hidden fields only, or both. Shown only is the default
    // (Brachius 2026-10-06); "all fields" is picked here to find the hidden one.
    QComboBox* scope = required<QComboBox>(&studio, "configurationSearchScope");
    QCOMPARE(scope->count(), 3);
    QCOMPARE(scope->currentData().toInt(), 1);
    scope->setCurrentIndex(0);
    search->setText(QStringLiteral("normal log"));
    QCoreApplication::processEvents();
    QVERIFY(hiddenEditor->isVisibleTo(&studio));
    QToolButton* show = required<QToolButton>(
        &studio, "configurationShow.character.logging.normal_enabled");
    QVERIFY(show->isVisibleTo(&studio));

    auto loggingRow = [navigation]() -> QListWidgetItem* {
        for (int row = 0; row < navigation->count(); ++row)
            if (navigation->item(row)->data(Qt::UserRole + 2).toString()
                    == QStringLiteral("character:logging"))
                return navigation->item(row);
        return nullptr;
    };
    QLineEdit* shownEditor = required<QLineEdit>(
        &studio, "configField.character.title");
    // Shown only: the hidden match is not a result, so its page drops out.
    scope->setCurrentIndex(1);
    QCoreApplication::processEvents();
    QVERIFY(!hiddenEditor->isVisibleTo(&studio));
    QVERIFY(loggingRow()->isHidden());
    // Hidden only: the hidden match is back; a shown field never is.
    scope->setCurrentIndex(2);
    QCoreApplication::processEvents();
    QVERIFY(!loggingRow()->isHidden());
    QVERIFY(hiddenEditor->isVisibleTo(&studio));
    search->setText(QStringLiteral("title"));
    QCoreApplication::processEvents();
    QVERIFY(shownEditor->isHidden());
    QVERIFY(loggingRow()->isHidden());
    // Hidden only with nothing typed lists every hidden field, and only
    // the pages that have one.
    search->clear();
    QCoreApplication::processEvents();
    QVERIFY(!loggingRow()->isHidden());
    navigation->setCurrentItem(loggingRow());
    QCoreApplication::processEvents();
    QVERIFY(hiddenEditor->isVisibleTo(&studio));
    QVERIFY(shownEditor->isHidden());
    int listedPages = 0;
    for (int row = 0; row < navigation->count(); ++row)
        if (navigation->item(row)->data(Qt::UserRole).isValid()
                && !navigation->item(row)->isHidden())
            ++listedPages;
    QCOMPARE(listedPages, 1);
    // Back to all fields: the normal page, hidden field off it again.
    scope->setCurrentIndex(0);
    QCoreApplication::processEvents();
    QVERIFY(!hiddenEditor->isVisibleTo(&studio));
    QVERIFY(!shownEditor->isHidden());
    search->setText(QStringLiteral("normal log"));
    QCoreApplication::processEvents();
    QVERIFY(hiddenEditor->isVisibleTo(&studio));
    QVERIFY(!required<QToolButton>(
        &studio, "configurationHide.character.logging.normal_enabled")
            ->isVisibleTo(&studio));
    show->click();
    QVERIFY(StudioLayoutStore::shownFields(QStringLiteral("character:logging"),
        QStringLiteral("Luxur")).contains(
            QStringLiteral("logging.normal_enabled")));
    search->clear();
    QCoreApplication::processEvents();
    QVERIFY(hiddenEditor->isVisibleTo(&studio));
    QVERIFY(!show->isVisibleTo(&studio));

    // Clearing the stored layout brings the field back on reload.
    StudioLayoutStore::setLayout(QStringLiteral("character:logging"), {}, {});
    QVERIFY(studio.load());
    QVERIFY(studio.findChild<QComboBox*>(
        QStringLiteral("configField.logging.normal_enabled")));
    ClientSettings::configureProfilesRoot(QString());
}

void EngineUserConfigurationStudioTest::
        hideButtonHidesLiveAndCustomOrderRearrangesCustomizedBox() {
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    ClientSettings::configureProfilesRoot(temporary.path());
    const QString path = temporary.filePath(QStringLiteral("engine.yaml"));
    writeFile(path, QByteArray(
        "schema_version: 1\n"
        "characters:\n"
        "  Luxur:\n"
        "    combat:\n"
        "      alpha: one\n"
        "      beta: two\n"));
    QList<ConfigurationFieldSchema> fields;
    for (const char* name : {"alpha", "beta"}) {
        ConfigurationFieldSchema field;
        field.id = QStringLiteral("combat.") + QLatin1String(name);
        field.sectionId = QStringLiteral("combat");
        field.sectionLabel = QStringLiteral("Combat");
        field.sectionOrder = 10;
        field.fieldOrder = fields.size() * 10;
        field.label = QLatin1String(name);
        field.type = ConfigurationFieldType::Text;
        field.scope = ConfigurationFieldScope::CharacterOnly;
        field.hasDefault = false;
        fields.append(field);
    }
    UserConfigurationService service(path, fields);
    QVERIFY(service.reload().loaded);

    auto gridRow = [](QWidget* widget) {
        QGridLayout* grid = qobject_cast<QGridLayout*>(
            widget->parentWidget()->layout());
        if (!grid) return -1;
        int row = -1, column = 0, rowSpan = 0, columnSpan = 0;
        grid->getItemPosition(grid->indexOf(widget),
                              &row, &column, &rowSpan, &columnSpan);
        return row;
    };

    {
        ConfigurationStudio studio(&service, QStringLiteral("Luxur"));
        QVERIFY(studio.load());
        QLineEdit* alpha = required<QLineEdit>(&studio,
            "configField.combat.alpha");
        QLineEdit* beta = required<QLineEdit>(&studio,
            "configField.combat.beta");
        QVERIFY(gridRow(alpha) >= 0);
        QVERIFY(gridRow(alpha) < gridRow(beta));

        // The per-field hide menu hides the row live and persists it.
        QToolButton* hide = required<QToolButton>(&studio,
            "configurationHide.character.combat.alpha");
        QVERIFY(hide->menu());
        QCOMPARE(hide->menu()->actions().size(), 2);
        hide->menu()->actions().first()->trigger();  // all characters
        QVERIFY(!alpha->isVisibleTo(&studio));
        QVERIFY(beta->isVisibleTo(&studio));
        QVERIFY(StudioLayoutStore::hiddenFields(QStringLiteral(
            "character:combat")).contains(QStringLiteral("combat.alpha")));
    }

    // A stored custom order rearranges the customized box on build.
    StudioLayoutStore::setLayout(QStringLiteral("character:combat"), {},
        {QStringLiteral("combat.beta"), QStringLiteral("combat.alpha")});
    ConfigurationStudio studio(&service, QStringLiteral("Luxur"));
    QVERIFY(studio.load());
    QLineEdit* alpha = required<QLineEdit>(&studio,
        "configField.combat.alpha");
    QLineEdit* beta = required<QLineEdit>(&studio,
        "configField.combat.beta");
    QVERIFY(gridRow(beta) >= 0);
    QVERIFY(gridRow(beta) < gridRow(alpha));
    ClientSettings::configureProfilesRoot(QString());
}

void EngineUserConfigurationStudioTest::movedFieldRendersOnItsTargetPage() {
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    ClientSettings::configureProfilesRoot(temporary.path());
    const QString path = temporary.filePath(QStringLiteral("engine.yaml"));
    writeFile(path, yaml("Scout"));
    UserConfigurationService service(path, schema());
    QVERIFY(service.reload().loaded);

    // Show the Character-page title field on the Logging page instead.
    StudioLayoutStore::moveField(QStringLiteral("character.title"),
        QStringLiteral("logging"), QStringLiteral("character:character"),
        QStringLiteral("character:logging"));
    ConfigurationStudio studio(&service, QStringLiteral("Luxur"));
    QVERIFY(studio.load());
    QLineEdit* title = required<QLineEdit>(&studio,
        "configField.character.title");
    QCOMPARE(title->parentWidget()->objectName(),
             QStringLiteral("configurationFields.character:logging"));

    // Moving back restores the native page.
    StudioLayoutStore::moveField(QStringLiteral("character.title"),
        QString(), QStringLiteral("character:logging"),
        QStringLiteral("character:character"));
    QVERIFY(studio.load());
    title = required<QLineEdit>(&studio, "configField.character.title");
    QCOMPARE(title->parentWidget()->objectName(),
             QStringLiteral("configurationFields.character:character"));
    ClientSettings::configureProfilesRoot(QString());
}

void EngineUserConfigurationStudioTest::characterLayerOverridesSharedLayout() {
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    ClientSettings::configureProfilesRoot(temporary.path());
    const QString path = temporary.filePath(QStringLiteral("engine.yaml"));
    writeFile(path, yaml("Scout"));
    UserConfigurationService service(path, schema());
    QVERIFY(service.reload().loaded);

    // Hidden for everyone, but Luxur's own "shown" marker wins for Luxur.
    StudioLayoutStore::setHidden(QStringLiteral("character:logging"),
        QStringLiteral("logging.normal_enabled"), true);
    StudioLayoutStore::setShown(QStringLiteral("character:logging"),
        QStringLiteral("logging.normal_enabled"), true,
        QStringLiteral("Luxur"));
    {
        ConfigurationStudio studio(&service, QStringLiteral("Luxur"));
        QVERIFY(studio.load());
        QVERIFY(studio.findChild<QComboBox*>(
            QStringLiteral("configField.logging.normal_enabled")));
    }
    {
        ConfigurationStudio other(&service, QStringLiteral("Brachius"));
        QVERIFY(other.load());
        // Hidden rows are built (so search can reveal them) but off the page.
        QVERIFY(required<QComboBox>(
            &other, "configField.logging.normal_enabled")->isHidden());
    }

    // A character-only hide leaves every other character untouched.
    StudioLayoutStore::setLayout(QStringLiteral("character:logging"), {}, {});
    StudioLayoutStore::setLayout(QStringLiteral("character:logging"), {}, {},
                                 QStringLiteral("Luxur"));
    StudioLayoutStore::setHidden(QStringLiteral("character:character"),
        QStringLiteral("character.title"), true, QStringLiteral("Luxur"));
    {
        ConfigurationStudio studio(&service, QStringLiteral("Luxur"));
        QVERIFY(studio.load());
        QVERIFY(required<QLineEdit>(
            &studio, "configField.character.title")->isHidden());
    }
    {
        ConfigurationStudio other(&service, QStringLiteral("Brachius"));
        QVERIFY(other.load());
        QVERIFY(!required<QLineEdit>(
            &other, "configField.character.title")->isHidden());
    }
    ClientSettings::configureProfilesRoot(QString());
}

// Brachius 2026-10-04: "I literally just hid it and it's still there". The
// real Studio builds a page the first time its row is clicked; with an
// empty search box that page came up with its hidden fields showing. The
// other tests build every page up front, so this one builds on demand.
void EngineUserConfigurationStudioTest::hiddenFieldsStayOffAPageOpenedByAClick() {
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    ClientSettings::configureProfilesRoot(temporary.path());
    const QString path = temporary.filePath(QStringLiteral("engine.yaml"));
    writeFile(path, yaml("Scout"));
    UserConfigurationService service(path, schema());
    QVERIFY(service.reload().loaded);
    StudioLayoutStore::setLayout(QStringLiteral("character:logging"),
        {QStringLiteral("logging.normal_enabled")}, {});

    ConfigurationStudio::setEagerPageBuild(false);
    struct RestoreEager {
        ~RestoreEager() { ConfigurationStudio::setEagerPageBuild(true); }
    } restoreEager;
    ConfigurationStudio studio(&service, QStringLiteral("Luxur"));
    QVERIFY(studio.load());
    studio.show();
    QCoreApplication::processEvents();
    // Not built yet: the Logging page has never been shown.
    QVERIFY(!studio.findChild<QComboBox*>(
        QStringLiteral("configField.logging.normal_enabled")));

    QListWidget* navigation = required<QListWidget>(
        &studio, "configurationSections");
    for (int row = 0; row < navigation->count(); ++row)
        if (navigation->item(row)->data(Qt::UserRole + 2).toString()
                == QStringLiteral("character:logging"))
            navigation->setCurrentRow(row);
    QCoreApplication::processEvents();
    // Built by the click, nothing typed in the search box: hidden stays off.
    QComboBox* hiddenEditor = required<QComboBox>(
        &studio, "configField.logging.normal_enabled");
    QVERIFY(!hiddenEditor->isVisibleTo(&studio));
    StudioLayoutStore::setLayout(QStringLiteral("character:logging"), {}, {});
    ClientSettings::configureProfilesRoot(QString());
}

// Brachius 2026-10-04: dragging a row in Organize fields flickered and did
// nothing (a Windows drag was started and cancelled at once). The list now
// moves the held row itself as the pointer crosses its neighbours.
void EngineUserConfigurationStudioTest::organizeListRowsFollowTheHeldMouseButton() {
    ReorderListWidget list;
    for (const QString& name : {QStringLiteral("one"), QStringLiteral("two"),
                                QStringLiteral("three"), QStringLiteral("four")})
        list.addItem(name);
    list.resize(240, 240);
    list.show();
    QCoreApplication::processEvents();
    auto center = [&list](int row) {
        return list.visualItemRect(list.item(row)).center();
    };
    auto order = [&list]() {
        QStringList names;
        for (int row = 0; row < list.count(); ++row)
            names << list.item(row)->text();
        return names.join(QLatin1Char(','));
    };
    // A move with the left button held (QTest::mouseMove carries no button).
    auto heldMove = [&list](const QPoint& at) {
        QMouseEvent move(QEvent::MouseMove, at, Qt::NoButton,
                         Qt::LeftButton, Qt::NoModifier);
        QCoreApplication::sendEvent(list.viewport(), &move);
    };
    // Hold "one" and move down over "two" and "three".
    QTest::mousePress(list.viewport(), Qt::LeftButton, Qt::NoModifier, center(0));
    heldMove(center(1));
    QCOMPARE(order(), QStringLiteral("two,one,three,four"));
    heldMove(center(2));
    QCOMPARE(order(), QStringLiteral("two,three,one,four"));
    QTest::mouseRelease(list.viewport(), Qt::LeftButton, Qt::NoModifier, center(2));
    QCOMPARE(list.currentRow(), 2);
    // Moving the mouse with no button held moves nothing.
    QTest::mouseMove(list.viewport(), center(0));
    QCOMPARE(order(), QStringLiteral("two,three,one,four"));
    // And back up again.
    QTest::mousePress(list.viewport(), Qt::LeftButton, Qt::NoModifier, center(3));
    heldMove(center(0));
    QTest::mouseRelease(list.viewport(), Qt::LeftButton, Qt::NoModifier, center(0));
    QCOMPARE(order(), QStringLiteral("four,two,three,one"));
}

// User 2026-09-14: "literally everything needs to be searchable. Zone, stop,
// duration." The per-hunt Stop on / Duration columns live inside the Hunting
// info tree and the Master Train page has its own labels; the search box must
// reach both, not only each row's own label and help sentence.
void EngineUserConfigurationStudioTest::searchReachesNestedRowsAndWorkflowPages() {
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    const QString metadata = QFINDTESTDATA(
        "../deploy/common/scripts/configuration-studio.yaml");
    QVERIFY(!metadata.isEmpty());
    QString schemaError;
    const QList<ConfigurationFieldSchema> fields = userConfigurationSchema(
        metadata, QFileInfo(metadata).dir().path(), &schemaError);
    QVERIFY2(schemaError.isEmpty(), qPrintable(schemaError));
    const QString path = temporary.filePath(QStringLiteral("engine.yaml"));
    writeFile(path, QByteArray(
        "schema_version: 1\n"
        "characters:\n"
        "  Brachius: {}\n"));
    UserConfigurationService service(path, fields);
    QVERIFY(service.reload().loaded);
    ConfigurationStudio studio(&service, QStringLiteral("Brachius"));
    studio.setMasterTrainPageFactory(
        [&service](const QString &characterId) -> ConfigurationStudioPage* {
            return new MasterTrainStudioPage(&service, characterId);
        });
    QVERIFY(studio.load());

    QListWidget* navigation = required<QListWidget>(
        &studio, "configurationSections");
    auto sectionItem = [navigation](const QString& key) -> QListWidgetItem* {
        for (int row = 0; row < navigation->count(); ++row)
            if (navigation->item(row)->data(Qt::UserRole + 2).toString() == key)
                return navigation->item(row);
        return nullptr;
    };
    QListWidgetItem* combat = sectionItem(QStringLiteral("character:combat"));
    QVERIFY(combat);
    QListWidgetItem* masterTrain = sectionItem(
        QStringLiteral("character:master-train"));
    QVERIFY(masterTrain);
    QGroupBox* huntingInfo = required<QGroupBox>(
        &studio, "configurationStructuredGroup.hunting_info");
    QLineEdit* search = required<QLineEdit>(&studio, "configurationSearch");

    // "Stop on" is a column of each hunt entry; the Hunting info help
    // never says "stop", so only the nested labels can match it.
    search->setText(QStringLiteral("stop on"));
    QCoreApplication::processEvents();
    QVERIFY(!combat->isHidden());
    QVERIFY(!huntingInfo->isHidden());

    search->setText(QStringLiteral("duration"));
    QCoreApplication::processEvents();
    QVERIFY(!huntingInfo->isHidden());

    search->setText(QStringLiteral("mindlock"));
    QCoreApplication::processEvents();
    QVERIFY(!huntingInfo->isHidden());

    search->setText(QStringLiteral("xyzzy-no-such-setting"));
    QCoreApplication::processEvents();
    QVERIFY(huntingInfo->isHidden());
    QVERIFY(combat->isHidden());
    QVERIFY(masterTrain->isHidden());

    // Master Train is a purpose-built page: the labels it shows count too.
    search->setText(QStringLiteral("loop entire training routine"));
    QCoreApplication::processEvents();
    QVERIFY(!masterTrain->isHidden());

    search->clear();
    QCoreApplication::processEvents();
    QVERIFY(!huntingInfo->isHidden());
    QVERIFY(!combat->isHidden());
    QVERIFY(!masterTrain->isHidden());
}

// Brachius 2026-09-29: unchecking a box must be the "#" of a YAML file, not a
// delete. The nested "Stop on" list of a hunt entry and the whole Hunting
// info field are parked under "<name>_disabled" when unchecked, shown again
// unchecked with everything still typed in, and put back to work when the
// box is checked again. The scripts never see a parked value.
void EngineUserConfigurationStudioTest::uncheckedBoxesParkTheirValuesInsteadOfDroppingThem() {
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    const QString metadata = QFINDTESTDATA(
        "../deploy/common/scripts/configuration-studio.yaml");
    QVERIFY(!metadata.isEmpty());
    QString schemaError;
    const QList<ConfigurationFieldSchema> fields = userConfigurationSchema(
        metadata, QFileInfo(metadata).dir().path(), &schemaError);
    QVERIFY2(schemaError.isEmpty(), qPrintable(schemaError));
    const QString path = temporary.filePath(QStringLiteral("engine.yaml"));
    writeFile(path, QByteArray(
        "schema_version: 1\n"
        "characters:\n"
        "  Brachius:\n"
        "    hunting_info:\n"
        "      - zone: granite_gargoyles\n"
        "        duration: 60\n"
        "        stop_on:\n"
        "          - Shield Usage\n"
        "          - Parry Ability\n"));

    auto stopOnBox = [](ConfigurationStudio* studio) -> QCheckBox* {
        QGroupBox* group = required<QGroupBox>(
            studio, "configurationStructuredGroup.hunting_info");
        QTreeWidget* tree = required<QTreeWidget>(group, "schemaValueTree");
        QTreeWidgetItem* entry = tree->topLevelItem(0)->child(0);
        if (!entry) return nullptr;
        for (int index = 0; index < entry->childCount(); ++index) {
            QCheckBox* box = qobject_cast<QCheckBox*>(
                tree->itemWidget(entry->child(index), 0));
            if (box && box->text().startsWith(QStringLiteral("Stop on")))
                return box;
        }
        return nullptr;
    };
    auto stopOnRows = [](ConfigurationStudio* studio) {
        QGroupBox* group = required<QGroupBox>(
            studio, "configurationStructuredGroup.hunting_info");
        QTreeWidget* tree = required<QTreeWidget>(group, "schemaValueTree");
        QTreeWidgetItem* entry = tree->topLevelItem(0)->child(0);
        for (int index = 0; entry && index < entry->childCount(); ++index) {
            QCheckBox* box = qobject_cast<QCheckBox*>(
                tree->itemWidget(entry->child(index), 0));
            if (box && box->text().startsWith(QStringLiteral("Stop on")))
                return entry->child(index)->childCount();
        }
        return -1;
    };

    // 1. The nested list: uncheck, save. The file keeps the skills under
    //    stop_on_disabled and the scripts' stop_on is gone.
    {
        UserConfigurationService service(path, fields);
        QVERIFY(service.reload().loaded);
        ConfigurationStudio studio(&service, QStringLiteral("Brachius"));
        QVERIFY(studio.load());
        QCheckBox* box = stopOnBox(&studio);
        QVERIFY(box);
        QVERIFY(box->isChecked());
        QCOMPARE(stopOnRows(&studio), 2);
        box->setChecked(false);
        QCoreApplication::processEvents();
        QVERIFY(studio.isDirty());
        required<QPushButton>(&studio, "configurationSave")->click();
        QVERIFY2(!studio.isDirty(), qPrintable(required<QLabel>(&studio, "configurationValidation")->text()));
        const QByteArray saved = readFile(path);
        QVERIFY2(saved.contains("stop_on_disabled:"), saved.constData());
        QVERIFY2(saved.contains("Parry Ability"), saved.constData());
        QVERIFY2(!saved.contains("\n        stop_on:"), saved.constData());
        const ConfigurationLookupResult info = service.lookup(
            QStringLiteral("character:Brachius"), QStringLiteral("hunting_info"));
        QVERIFY(info.ok());
        const QVariantMap entry = info.value.toList().value(0).toMap();
        QVERIFY(!entry.contains(QStringLiteral("stop_on")));
        QVERIFY(entry.contains(QStringLiteral("stop_on_disabled")));
    }
    // 2. Reopened: the box is unchecked with both skills still there.
    //    Checking it again and saving restores stop_on and drops the park.
    {
        UserConfigurationService service(path, fields);
        QVERIFY(service.reload().loaded);
        ConfigurationStudio studio(&service, QStringLiteral("Brachius"));
        QVERIFY(studio.load());
        QCheckBox* box = stopOnBox(&studio);
        QVERIFY(box);
        QVERIFY(!box->isChecked());
        QCOMPARE(stopOnRows(&studio), 2);
        box->setChecked(true);
        QCoreApplication::processEvents();
        required<QPushButton>(&studio, "configurationSave")->click();
        QVERIFY2(!studio.isDirty(), qPrintable(required<QLabel>(&studio, "configurationValidation")->text()));
        const QByteArray saved = readFile(path);
        QVERIFY2(!saved.contains("stop_on_disabled"), saved.constData());
        const ConfigurationLookupResult info = service.lookup(
            QStringLiteral("character:Brachius"), QStringLiteral("hunting_info"));
        QCOMPARE(info.value.toList().value(0).toMap()
                     .value(QStringLiteral("stop_on")).toStringList(),
                 (QStringList{QStringLiteral("Shield Usage"),
                              QStringLiteral("Parry Ability")}));
    }
    // 3. The whole field: "Set a custom value" unchecked parks Hunting info
    //    itself; the field reads as absent; it comes back unchecked and
    //    filled in, and checking it restores the setting.
    {
        UserConfigurationService service(path, fields);
        QVERIFY(service.reload().loaded);
        ConfigurationStudio studio(&service, QStringLiteral("Brachius"));
        QVERIFY(studio.load());
        QGroupBox* group = required<QGroupBox>(
            &studio, "configurationStructuredGroup.hunting_info");
        QCheckBox* override = required<QCheckBox>(group, "schemaValueOverride");
        QVERIFY(override->isChecked());
        override->setChecked(false);
        QCoreApplication::processEvents();
        required<QPushButton>(&studio, "configurationSave")->click();
        QVERIFY2(!studio.isDirty(), qPrintable(required<QLabel>(&studio, "configurationValidation")->text()));
        const QByteArray saved = readFile(path);
        QVERIFY2(saved.contains("hunting_info_disabled:"), saved.constData());
        QVERIFY2(saved.contains("granite_gargoyles"), saved.constData());
        QVERIFY2(!saved.contains("\n    hunting_info:"), saved.constData());
        const ConfigurationLookupResult info = service.lookup(
            QStringLiteral("character:Brachius"), QStringLiteral("hunting_info"));
        QVERIFY(!info.hasLocalOverride);
        // No stray "Hunting info disabled" field appears anywhere.
        QString error;
        const ConfigurationScopeSnapshot snapshot = service.snapshot(
            QStringLiteral("character:Brachius"), &error);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        for (const ConfigurationFieldSchema& field : snapshot.fields)
            QVERIFY2(!field.id.endsWith(QStringLiteral("_disabled")),
                     qPrintable(field.id));
        QVERIFY(snapshot.values.value(QStringLiteral("hunting_info")).hasParkedValue);
    }
    {
        UserConfigurationService service(path, fields);
        QVERIFY(service.reload().loaded);
        ConfigurationStudio studio(&service, QStringLiteral("Brachius"));
        QVERIFY(studio.load());
        QGroupBox* group = required<QGroupBox>(
            &studio, "configurationStructuredGroup.hunting_info");
        QCheckBox* override = required<QCheckBox>(group, "schemaValueOverride");
        QVERIFY(!override->isChecked());
        QCOMPARE(stopOnRows(&studio), 2);
        override->setChecked(true);
        QCoreApplication::processEvents();
        required<QPushButton>(&studio, "configurationSave")->click();
        QVERIFY2(!studio.isDirty(), qPrintable(required<QLabel>(&studio, "configurationValidation")->text()));
        const QByteArray saved = readFile(path);
        QVERIFY2(!saved.contains("_disabled"), saved.constData());
        const ConfigurationLookupResult info = service.lookup(
            QStringLiteral("character:Brachius"), QStringLiteral("hunting_info"));
        QVERIFY(info.hasLocalOverride);
        QCOMPARE(info.value.toList().value(0).toMap()
                     .value(QStringLiteral("zone")).toString(),
                 QStringLiteral("granite_gargoyles"));
    }
}

QTEST_MAIN(EngineUserConfigurationStudioTest)

#include "tst_engine_user_configuration_studio.moc"
