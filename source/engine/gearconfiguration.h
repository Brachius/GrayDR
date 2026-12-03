#ifndef GRAYENGINE_GEARCONFIGURATION_H
#define GRAYENGINE_GEARCONFIGURATION_H

#include <QJsonObject>
#include <QList>
#include <QMetaType>
#include <QString>
#include <QStringList>

namespace GrayEngine {

// One owned piece of gear. Configuration is identity and ownership
// ONLY: worn state comes from the live inventory stream, damageability
// from the shared gear rules, and repair eligibility from the activity
// plan. Overrides exist for oddballs, never as routine bookkeeping.
struct GearConfigurationItem {
    // Full description as the game prints it (evidence, and the display
    // name). Example: "a firestained agonite breastplate".
    QString description;
    // Parser identity. The noun is required; the adjective only when
    // needed for disambiguation and only if the game accepts it.
    QString adjective;
    QString noun;
    // Category from the game's own inventory taxonomy at detect time:
    // "weapon", "brawling", "armor", "shield", "tool", "other".
    QString category;
    // Belt this tool lives tied to (belt name), empty when none.
    QString belt;
    // Tri-state repair override: empty = derive from rules and the
    // activity plan; "always" / "never" force it.
    QString repairOverride;
    // Shared equipment behavior formerly stored in a second combat_gear
    // list. These live on the one owned-item record even when the compact
    // Gear table does not display them as routine columns.
    QString storageContainer;
    bool normallyWorn = false;
    bool hindersLockpicking = false;
    bool swappable = false;
    // TRANSIENT: where the item was seen at detect time ("worn" or the
    // container description). Used for storage-vault exclusion; never
    // persisted and not part of equality.
    QString containerDescription;
    // TRANSIENT: the XML exist id from the listing's <d cmd="get #ID">
    // link (inventory-spreadsheet method). Exact verification target;
    // never persisted (ids change every login).
    QString existId;

    bool operator==(const GearConfigurationItem &other) const;
};

// A tool belt: its own row on the Gear page. `name` is what the tool
// rows' Belt column says (the detector's text); adjective + noun are the
// words game commands use for the belt ("carp belt"), like every other
// gear row (Brachius 2026-10-04). Both empty = the name itself is typed.
struct GearConfigurationBelt {
    QString name;        // e.g. "tailor's belt"
    QString description; // full description as the game prints it
    QString adjective;
    QString noun;

    // The words a command names this belt by.
    QString reference() const {
        const QString typed = (adjective + QLatin1Char(' ') + noun).trimmed();
        return noun.trimmed().isEmpty() ? name : typed;
    }

    bool operator==(const GearConfigurationBelt &other) const;
};

struct GearConfiguration {
    QList<GearConfigurationItem> items;
    QList<GearConfigurationBelt> belts;
    // Tongs that transform into a shovel (crafting): repair must treat
    // both forms as one physical item.
    bool adjustableTongs = false;

    bool isEmpty() const {
        return items.isEmpty() && belts.isEmpty() && !adjustableTongs;
    }
    bool operator==(const GearConfiguration &other) const;
};

struct GearConfigurationParseResult {
    bool ok = false;
    QString error;
    GearConfiguration configuration;
};

// JSON (engine.yaml) projection: characters.<id>.gear holds
// { items: [...], belts: [...] }. These helpers are pure so both the
// service and tests can use them.
GearConfigurationParseResult parseGearConfiguration(const QJsonObject &object);
QJsonObject gearConfigurationToJson(const GearConfiguration &configuration);

// Pure parsers for the game's INVENTORY listings, used by the gear
// detector and exercised offline against captured game text.
QStringList splitInventoryEntries(const QString &block);
GearConfigurationItem parseInventoryEntry(const QString &entry,
                                          const QString &category);
QString beltNameFromDescription(const QString &description);

// One parser-identity candidate to live-test. Empty adjective = try the
// noun alone.
struct GearIdentityCandidate {
    QString adjective;
    QString noun;
};

// Determined identity for a full description (user law 2026-08-31: no
// guesses). The noun is fixed once — the last non-stop-word of the head
// phrase — and every candidate carries it; the list only walks the
// pre-noun adjectives (spreadsheet priority), ending with the bare
// noun. Exhausting the list means the item has no provable identity and
// is recorded blank, loudly. The parse is still never trusted: every
// candidate must be verified against the game before it is recorded.
// Stop words never appear in either position (the game silently ignores
// articles in references, so they can fake a verified identity).
QList<GearIdentityCandidate> gearIdentityCandidates(const QString &description);

// Two-tier tool authority for items the category sweeps left untagged.
// See the implementation note; pinned by the engine-gear tests.
bool untaggedItemIsTool(bool inToolsSweep, bool inCraftingSweep,
                        const QString &noun,
                        const QStringList &craftingToolNouns);

// One entry parsed from the inv listing's <d cmd="get #ID"> link tags —
// the game's own item identity (inventory-spreadsheet extract_d).
struct InventoryLinkEntry {
    QString existId;
    QString name;   // "(closed)" suffix stripped
    bool worn = false;   // link command was "remove #ID"
    bool closed = false; // name carried "(closed)"
};

// Extracts every <d cmd=...> link entry from a raw listing block.
// Empty when the block carries no link tags (fall back to text parsing).
QList<InventoryLinkEntry> extractInventoryLinks(const QString &rawBlock);

// One row of the `inv list full` master listing: the item, its worn
// state (link cmd "remove #id"), and its parent container by id via
// the listing's indentation (inventory-spreadsheet parse_master).
struct InventoryMasterEntry {
    QString existId;
    QString name;
    bool worn = false;
    bool closed = false;
    int depth = 0;
    QString parentId;
    QString parentName;
    QStringList containerPath;
};

QList<InventoryMasterEntry> parseInventoryMaster(const QString &rawBlock);

// normalize() from inventory-spreadsheet.lic: lowercase, strip a
// trailing "(closed)", every non-[a-z0-9'] run becomes one space.
QString normalizeGameName(const QString &text);

// expected_item? from inventory-spreadsheet.lic (~line 1670): does the
// held item match the expected full name? Accepts a match when the
// retrieval response names the expected item, when names are equal,
// or when every word of a multi-word held name appears in the
// expected name.
bool heldNameMatchesExpected(const QString &heldName,
                             const QString &expectedName,
                             const QString &reference,
                             const QString &retrievalResponse);

} // namespace GrayEngine

// The detector now lives on its session's thread; its finished()
// payload crosses back to GUI/server threads via queued connections.
Q_DECLARE_METATYPE(GrayEngine::GearConfiguration)

#endif
