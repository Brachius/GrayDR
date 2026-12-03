#ifndef CONFIGURATIONSTUDIO_H
#define CONFIGURATIONSTUDIO_H

#include "../engine/configurationservice.h"
#include "../engine/gearconfiguration.h"
#include "configurationstudiopage.h"

#include <QHash>
#include <QMap>
#include <QPair>
#include <QPointer>
#include <QWidget>

#include <functional>
#include <utility>

class QCloseEvent;
class QComboBox;
class QEvent;
class QLabel;
class QLineEdit;
class QListWidget;
class QListWidgetItem;
class QPushButton;
class QStackedWidget;
class QToolButton;

class ConfigurationStudio : public QWidget {
    Q_OBJECT

public:
    enum class UnsavedDecision { Save, Discard, Cancel };
    using YamlConfirmation = std::function<bool(const QString& path)>;
    using UnsavedPrompt = std::function<UnsavedDecision()>;
    // Save check (2026-09-28): before writing, the pending document (field
    // edits + the Gear and Master Train pages' unsaved state) goes through
    // the owner's validator (the Lua configuration checks in the app; a
    // fake in tests). Problems are shown with three buttons; a clean run
    // saves as before.
    enum class SaveCheckDecision { SaveAnyway, Cancel, Discard };
    using SaveValidator = std::function<QStringList(
        const QJsonObject& document, const QString& characterId)>;
    using SaveCheckPrompt = std::function<SaveCheckDecision(
        const QStringList& problems)>;
    using PageFactory = std::function<ConfigurationStudioPage*(
        const QString& characterId)>;
    using GuildResolver = std::function<QString(const QString& characterId)>;
    // Saved-gear access for the section auto-fill buttons (Gear Sets,
    // Crafting). The buttons copy from the last SAVED gear; they never
    // reach into the live Gear page.
    using GearProvider = std::function<GrayEngine::GearConfigurationParseResult(
        const QString& characterId)>;
    // Weapon-training appraisal, run by the owner (it holds the live
    // session): weapons are (name, swappable) pairs; the result maps
    // canonical skill -> weapon name. The studio stays free of the
    // engine session so the lean studio test harness still links.
    using WeaponList = QList<QPair<QString, bool>>;
    using WeaponAppraiserFinished =
        std::function<void(QMap<QString, QString>, QStringList)>;
    using WeaponAppraiserFailed = std::function<void(QString)>;
    using WeaponAppraiser = std::function<bool(
        WeaponList weapons, WeaponAppraiserFinished finished,
        WeaponAppraiserFailed failed, QString* error)>;

    explicit ConfigurationStudio(
        GrayEngine::ConfigurationService* service, QString characterId,
        QWidget* parent = nullptr,
        YamlConfirmation yamlConfirmation = YamlConfirmation(),
        UnsavedPrompt unsavedPrompt = UnsavedPrompt());

    bool load();
    bool isDirty() const;
    QString characterId() const { return characterId_; }
    // Named hunt scope (2026-09-08): empty = the character's own settings
    // (the main hunt); a name = that hunt's layer. Every character page
    // then edits characters.<id>.hunts.<hunt> with the character's
    // effective values shown as the inherited defaults.
    QString huntId() const { return huntId_; }
    void selectHunt(const QString& huntId) { changeHunt(huntId); }
    void setGearPageFactory(PageFactory factory);
    void setMasterTrainPageFactory(PageFactory factory);
    void setGuildResolver(GuildResolver resolver) {
        guildResolver_ = std::move(resolver);
    }
    void setGearProvider(GearProvider provider) {
        gearProvider_ = std::move(provider);
    }
    void setWeaponAppraiser(WeaponAppraiser appraiser) {
        weaponAppraiser_ = std::move(appraiser);
    }
    void setSaveValidator(SaveValidator validator) {
        saveValidator_ = std::move(validator);
    }
    void setSaveCheckPrompt(SaveCheckPrompt prompt) {
        saveCheckPrompt_ = std::move(prompt);
    }
    // Standalone launches (no live session): show a required guild
    // dropdown and lock configuration until the guild is known.
    void setGuildSelectionMode(bool enabled);
    // Studio speed (2026-09-27): a settings page is built the first time
    // it is shown, not on every load (26 pages cost 3.9 s of a 4.7 s
    // open; Qt lays each finished page out twice). Tests that reach into
    // every page by object name turn eager building on once.
    static void setEagerPageBuild(bool eager);
    // The kept-alive window (the manager no longer destroys it on close)
    // is shown again for a character: same character = keep what is on
    // screen, another = switch to it.
    void showForCharacter(const QString& characterId);
    // True when the service holds a newer revision than the one this
    // window's pages were built from (a script in this window re-read
    // engine.yaml after another window saved it). The manager reloads a
    // hidden, stale window before showing it again (Brachius 2026-09-28).
    bool isStale() const;

signals:
    void configurationChanged();

protected:
    void closeEvent(QCloseEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    struct Binding {
        QString key;
        QString scopeId;
        GrayEngine::ConfigurationFieldSchema field;
        GrayEngine::EffectiveConfigurationValue original;
        QWidget* editor = nullptr;
    };

    QWidget* createEditor(const Binding& binding, QWidget* parent);
    QVariant editorValue(const Binding& binding) const;
    QString displayValue(const GrayEngine::ConfigurationFieldSchema& field,
                         const QVariant& value, bool configured = true) const;
    void clearSections();
    void buildSections();
    void buildScalarPages(
        const QString& groupLabel,
        const GrayEngine::ConfigurationScopeSnapshot& snapshot,
        bool globalScope);
    void fieldEdited();
    void rebuildEdits();
    void rebaseOnCurrentRevision();
    void applyValidation(
        const QList<GrayEngine::ConfigurationValidationIssue>& issues);
    void overwriteFromYaml();
    bool saveEdits();
    // The Save button's path: schema validation, then the Save check
    // (validator + prompt), then saveEdits. The other saveEdits callers
    // (scope switches, close) stay unchecked on purpose.
    bool saveWithCheck();
    QJsonObject pendingDocument(QString* error) const;
    void discardEdits();
    bool saveScope(const QString& scopeId,
                   const QList<GrayEngine::ConfigurationEdit>& edits);
    void refreshCharacters();
    void changeCharacter(const QString& characterId);
    QString currentCharacterScopeId() const;
    void refreshHunts();
    void changeHunt(const QString& huntId);
    bool resolveUnsavedChanges(const QString& question);
    void addHunt();
    void renameHunt();
    void removeHunt();
    void updateActionState();
    void applyHighContrastPalette();
    void filterSections(const QString& query);
    void applyGuildGate();
    void guildChosen(const QString& guild);
    QString selectedSectionKey() const;
    void restoreSectionSelection(const QString& key);
    void updateScopeIndicator();
    void autoFillStandardGearSet();
    void autoFillWeaponTraining();
    void finishWeaponTraining(const QMap<QString, QString>& training,
                              const QStringList& notes);
    QVariant currentFieldValue(const QString& fieldId) const;
    bool applyStructuredFieldValue(const QString& fieldId,
                                   const QVariant& value, QString* whyNot);

    GrayEngine::ConfigurationService* service_ = nullptr;
    PageFactory gearPageFactory_;
    PageFactory masterTrainPageFactory_;
    GuildResolver guildResolver_;
    GearProvider gearProvider_;
    WeaponAppraiser weaponAppraiser_;
    QString characterId_;
    QString huntId_;
    GrayEngine::ConfigurationScopeSnapshot globalSnapshot_;
    GrayEngine::ConfigurationScopeSnapshot characterSnapshot_;
    QHash<QString, Binding> bindings_;
    QList<GrayEngine::ConfigurationEdit> globalEdits_;
    QList<GrayEngine::ConfigurationEdit> characterEdits_;
    QList<ConfigurationStudioPage*> structuredPages_;
    // Field-level search (user 2026-08-23): while a query is typed, the
    // current page shows ONLY matching fields, so a hit is visible
    // immediately instead of buried in a 200-field scroll.
    struct FieldSearchEntry {
        QList<QPointer<QWidget>> widgets;   // this field's row widgets
        QString searchText;                 // id + label + help, lowercase
        QWidget* ownerBox = nullptr;        // customized/defaults group box
        QString sectionKey;                 // "character:crafting" etc.
        QString fieldId;
        bool userHidden = false;            // hidden by layout (store or live)
        QPointer<QWidget> hideButton;       // shown while the field is visible
        QPointer<QWidget> showButton;       // shown while the field is hidden
    };
    QList<FieldSearchEntry> fieldSearch_;
    QList<QPointer<QWidget>> fieldBoxes_;       // customized/defaults boxes
    QList<QPointer<QWidget>> searchHeadings_;   // presentation headings, hidden while filtering
    // Organize fields (user 2026-08-23): every top-level field can be
    // hidden, and customized fields reordered, per section. Stored in
    // the profile's studio-layout.json — presentation only, never yaml.
    struct OrganizeField {
        QString id;
        QString label;
        bool customized = false;
        bool required = false;              // required fields cannot hide
    };
    QHash<QString, QList<OrganizeField>> organizeFields_; // in page order
    QHash<QString, QPointer<QPushButton>> organizeButtons_;
    // A settings page whose rows are not built yet: everything the build
    // needs, decided at load time, plus the empty page widget that already
    // sits in the stack so navigation and search work before the build.
    struct PendingSection {
        QString sectionId;
        QString sectionKey;
        QList<GrayEngine::ConfigurationFieldSchema> sectionFields;
        QList<GrayEngine::ConfigurationFieldSchema> visibleFields;
        QSet<QString> hiddenIds;
        bool hasCustomOrder = false;
        bool globalScope = false;
        QWidget* page = nullptr;
        bool built = false;
    };
    // Kept for the whole load (not removed once built): a page that is
    // shown empty is rebuilt from it, and a row switches to its page by
    // pointer, so a slot mix-up in the stack can never show another
    // section's page (Brachius 2026-09-27: Combat row, Commands page).
    QHash<QString, PendingSection> pendingSections_;
    QHash<QString, QString> pendingFieldSection_;   // binding key -> section key
    void showSectionPage(QListWidgetItem* item);
    static bool eagerPageBuild_;
    void ensureSectionBuilt(const QString& sectionKey);
    void buildSectionContent(const PendingSection& pending);
    // Every section of a scope, in navigation order, as move targets:
    // (sectionId, label). Fields may be shown on any page of their scope.
    QList<QPair<QString, QString>> globalSections_;
    QList<QPair<QString, QString>> characterSections_;
    void hideFieldLive(const QString& sectionKey, const QString& fieldId,
                       bool allCharacters);
    void showFieldLive(const QString& sectionKey, const QString& fieldId);
    QToolButton* makeShowButton(const QString& sectionKey,
                                const GrayEngine::ConfigurationFieldSchema& field,
                                bool globalScope, QWidget* parent);
    void openOrganizeDialog(const QString& sectionKey);
    void updateOrganizeButtons();
    QComboBox* characterSelector_ = nullptr;
    QLabel* scopeLabel_ = nullptr;
    QLabel* huntLabel_ = nullptr;
    QComboBox* huntSelector_ = nullptr;
    QPushButton* addHunt_ = nullptr;
    QPushButton* renameHunt_ = nullptr;
    QPushButton* removeHunt_ = nullptr;
    bool guildSelectionMode_ = false;
    QComboBox* guildSelector_ = nullptr;
    QLabel* guildSelectorLabel_ = nullptr;
    QLabel* guildPrompt_ = nullptr;
    QLineEdit* search_ = nullptr;
    // Which fields a search looks at (Brachius 2026-10-04).
    enum SearchScope { SearchAllFields = 0, SearchShownOnly, SearchHiddenOnly };
    QComboBox* searchScope_ = nullptr;
    static bool fieldPassesSearch(const QString& needle, int scope,
                                  bool userHidden, const QString& searchText);
    void applyFieldVisibility();
    QListWidget* sections_ = nullptr;
    QStackedWidget* pages_ = nullptr;
    QLabel* validation_ = nullptr;
    QPushButton* overwriteYaml_ = nullptr;
    QPushButton* save_ = nullptr;
    bool loading_ = false;
    YamlConfirmation yamlConfirmation_;
    UnsavedPrompt unsavedPrompt_;
    SaveValidator saveValidator_;
    SaveCheckPrompt saveCheckPrompt_;
    // Timing (studio speed, 2026-09-27): milliseconds spent building the
    // scalar pages and the two purpose-built pages during the last load,
    // written as one line to studio-timing.log beside engine.yaml.
    qint64 timingScalarMs_ = 0;
    qint64 timingGearMs_ = 0;
    qint64 timingMasterTrainMs_ = 0;
    void appendTiming(const QString& line) const;
};

#endif // CONFIGURATIONSTUDIO_H
