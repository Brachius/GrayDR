#include <QtTest>

#include "gearconfiguration.h"
#include "weaponskillparse.h"

using namespace GrayEngine;

// Fixtures are verbatim live captures (Brachius, 2026-08-15).
namespace {

const char *kWornArmor =
    "All of your worn armor and shields:  an indurium cap exposed beneath "
    "layers of void-black gravecloth  an icesteel mask outlined in eerily "
    "glowing blackened moonsilver  a darkly mottled titanese aventail  "
    "a firestained agonite backplate covered in an intricate asini "
    "reticulation  a battle-worn shield carved with draconic images  "
    "some richly oiled sandskin gloves padded in marblesilk"
    "[Use INVENTORY HELP for more options.]";

const char *kToolsFull =
    "You rummage about your person, looking for durable crafting tools and "
    "equipment...  <span class=\"link\">A curved wood shaper with an osage "
    "grip</span> is in a worn grey hitman's backpack with fraying straps.  "
    "<span class=\"link\">Some thin sewing needles crafted from animite</span> "
    "are on a tailor's belt of mocha brown bourde.  <span class=\"link\">A "
    "darkstone-alloy slender awl with a tempered finish</span> is in a "
    "tailor's belt of mocha brown bourde."
    "[Use INVENTORY HELP for more options.]Roundtime: 6 sec.";

const char *kWeaponsWorn =
    "You rummage about your person, looking for weapons...  "
    "<span class=\"link\">Some steel elbow spikes</span> are being worn.  "
    "<span class=\"link\">A glaes war sword</span> is in a duchess satin "
    "thigh pouch secured with a glass Misiumos charm."
    "[Use INVENTORY HELP for more options.]Roundtime: 3 sec.";

} // namespace

class EngineGearTest : public QObject {
    Q_OBJECT

private slots:
    void jsonRoundTripPreservesConfiguration();
    void parseRejectsBadRepairOverride();
    void parseRejectsNonMappingItem();
    void splitsWornArmorListing();
    void splitsRecursiveListingAndSkipsRoundtime();
    void parsesWornEntryIdentity();
    void parsesBeltTieFromOnPhrase();
    void parsesInBeltAsBeltToo();
    void parsesContainerEntryWithoutBelt();
    void capturesNestedStorageContainer();
    void wornEntryMarksWornContainer();
    void pairOfIdentifiesTheRealNoun();
    void candidatesRankNearestAdjectiveFirst();
    void candidatesHandlePairOfPhrase();
    void candidatesFollowSpreadsheetPriority();
    void parsesMasterListNesting();
    void heldNameValidationMatchesSpreadsheet();
    void extractsInventoryLinkIdentity();
    void candidatesExcludeStopWords();
    void nightstickIdentityIsDeterminedNotGuessed();
    void candidatesNeverOfferAlternateNouns();
    void stopWordsNeverAppearInAnyCandidatePosition();
    void twoTierToolAuthorityDropsTheSkinningKnife();
    void beltNameStripsDescriptiveTail();
    void attributiveParticipleStaysInTheHead();
    void participleTailsStillCutWhenPhrased();
    void appraisalSkillLinesCanonicalize();
};

void EngineGearTest::jsonRoundTripPreservesConfiguration() {
    GearConfiguration configuration;
    GearConfigurationItem item;
    item.description = QStringLiteral("firestained agonite breastplate");
    item.adjective = QStringLiteral("agonite");
    item.noun = QStringLiteral("breastplate");
    item.category = QStringLiteral("armor");
    item.normallyWorn = true;
    item.hindersLockpicking = true;
    item.storageContainer = QStringLiteral("armor bag");
    configuration.items.append(item);
    GearConfigurationItem tool;
    tool.description = QStringLiteral("thin sewing needles");
    tool.noun = QStringLiteral("needles");
    tool.category = QStringLiteral("tool");
    tool.belt = QStringLiteral("tailor's belt");
    tool.repairOverride = QStringLiteral("never");
    tool.swappable = true;
    configuration.items.append(tool);
    GearConfigurationBelt belt;
    belt.name = QStringLiteral("tailor's belt");
    belt.description = QStringLiteral("tailor's belt of mocha brown bourde");
    // The belt's own typed words (Brachius 2026-10-04) survive a save and
    // name it in commands; without them the name itself is typed.
    QCOMPARE(belt.reference(), QStringLiteral("tailor's belt"));
    belt.adjective = QStringLiteral("carp");
    belt.noun = QStringLiteral("belt");
    QCOMPARE(belt.reference(), QStringLiteral("carp belt"));
    configuration.belts.append(belt);

    const QJsonObject json = gearConfigurationToJson(configuration);
    const GearConfigurationParseResult parsed = parseGearConfiguration(json);
    QVERIFY2(parsed.ok, qPrintable(parsed.error));
    QVERIFY(parsed.configuration == configuration);
}

void EngineGearTest::parseRejectsBadRepairOverride() {
    QJsonObject item;
    item.insert(QStringLiteral("noun"), QStringLiteral("awl"));
    item.insert(QStringLiteral("repair"), QStringLiteral("sometimes"));
    QJsonArray items;
    items.append(item);
    QJsonObject gear;
    gear.insert(QStringLiteral("items"), items);

    const GearConfigurationParseResult parsed = parseGearConfiguration(gear);
    QVERIFY(!parsed.ok);
    QVERIFY(parsed.error.contains(QStringLiteral("repair")));
}

void EngineGearTest::parseRejectsNonMappingItem() {
    QJsonArray items;
    items.append(QStringLiteral("just text"));
    QJsonObject gear;
    gear.insert(QStringLiteral("items"), items);

    const GearConfigurationParseResult parsed = parseGearConfiguration(gear);
    QVERIFY(!parsed.ok);
}

void EngineGearTest::splitsWornArmorListing() {
    const QStringList entries =
        splitInventoryEntries(QString::fromUtf8(kWornArmor));
    QCOMPARE(entries.size(), 6);
    QCOMPARE(entries.first(),
             QStringLiteral(
                 "an indurium cap exposed beneath layers of void-black "
                 "gravecloth"));
    QVERIFY(entries.last().contains(QStringLiteral("sandskin gloves")));
}

void EngineGearTest::splitsRecursiveListingAndSkipsRoundtime() {
    const QStringList entries =
        splitInventoryEntries(QString::fromUtf8(kToolsFull));
    if (entries.size() != 3) QWARN(qPrintable(entries.join(QStringLiteral(" || "))));
    QCOMPARE(entries.size(), 3);
    for (const QString &entry : entries) {
        QVERIFY(!entry.contains(QStringLiteral("Roundtime")));
        QVERIFY(!entry.contains(QStringLiteral("<span")));
    }
}

void EngineGearTest::parsesWornEntryIdentity() {
    const GearConfigurationItem item = parseInventoryEntry(
        QStringLiteral("a firestained agonite backplate covered in an "
                       "intricate asini reticulation"),
        QStringLiteral("armor"));
    QCOMPARE(item.noun, QStringLiteral("backplate"));
    QCOMPARE(item.adjective, QStringLiteral("agonite"));
    QCOMPARE(item.category, QStringLiteral("armor"));
    QVERIFY(item.belt.isEmpty());
    QCOMPARE(item.description,
             QStringLiteral("firestained agonite backplate covered in an "
                            "intricate asini reticulation"));
}

void EngineGearTest::parsesBeltTieFromOnPhrase() {
    const GearConfigurationItem item = parseInventoryEntry(
        QStringLiteral("Some thin sewing needles crafted from animite are on "
                       "a tailor's belt of mocha brown bourde."),
        QStringLiteral("tool"));
    QCOMPARE(item.noun, QStringLiteral("needles"));
    QCOMPARE(item.belt, QStringLiteral("tailor's belt"));
}

void EngineGearTest::parsesInBeltAsBeltToo() {
    const GearConfigurationItem item = parseInventoryEntry(
        QStringLiteral("A darkstone-alloy slender awl with a tempered finish "
                       "is in a tailor's belt of mocha brown bourde."),
        QStringLiteral("tool"));
    QCOMPARE(item.noun, QStringLiteral("awl"));
    QCOMPARE(item.belt, QStringLiteral("tailor's belt"));
}

void EngineGearTest::parsesContainerEntryWithoutBelt() {
    const GearConfigurationItem item = parseInventoryEntry(
        QStringLiteral("A glaes war sword is in a duchess satin thigh pouch "
                       "secured with a glass Misiumos charm."),
        QStringLiteral("weapon"));
    QCOMPARE(item.noun, QStringLiteral("sword"));
    QCOMPARE(item.adjective, QStringLiteral("war"));
    QVERIFY(item.belt.isEmpty());
    QVERIFY(item.containerDescription.contains(
        QStringLiteral("duchess satin thigh pouch")));
}

void EngineGearTest::capturesNestedStorageContainer() {
    // Nested container phrasing carries the vault: "in a quiver, which
    // is in an effervescent eddy ..." — the exclusion check needs the
    // whole phrase.
    const GearConfigurationItem item = parseInventoryEntry(
        QStringLiteral("Some naphtha-soaked arrows are in a sunken leather "
                       "quiver branded in storm clouds raining fiery arrows, "
                       "which is in an effervescent eddy of honey-hued light "
                       "captured by a sungold frame."),
        QStringLiteral("weapon"));
    QVERIFY(item.containerDescription.contains(QStringLiteral("eddy")));
    QCOMPARE(item.noun, QStringLiteral("arrows"));
}

void EngineGearTest::wornEntryMarksWornContainer() {
    const GearConfigurationItem item = parseInventoryEntry(
        QStringLiteral("Some steel elbow spikes are being worn."),
        QStringLiteral("brawling"));
    QCOMPARE(item.containerDescription, QStringLiteral("worn"));
}

void EngineGearTest::pairOfIdentifiesTheRealNoun() {
    const GearConfigurationItem item = parseInventoryEntry(
        QStringLiteral("A pair of clockwork scissors sporting jeweled gears "
                       "are on a tailor's belt of mocha brown bourde."),
        QStringLiteral("tool"));
    QCOMPARE(item.noun, QStringLiteral("scissors"));
    QCOMPARE(item.adjective, QStringLiteral("clockwork"));
    QCOMPARE(item.belt, QStringLiteral("tailor's belt"));
}

void EngineGearTest::candidatesRankNearestAdjectiveFirst() {
    const QList<GearIdentityCandidate> candidates =
        gearIdentityCandidates(QStringLiteral(
            "firestained agonite backplate covered in an intricate asini "
            "reticulation"));
    QVERIFY(!candidates.isEmpty());
    QCOMPARE(candidates.first().noun, QStringLiteral("backplate"));
    QCOMPARE(candidates.first().adjective, QStringLiteral("agonite"));
    // Noun-only is offered before tail-word long shots.
    bool nounOnlySeen = false;
    for (const GearIdentityCandidate& candidate : candidates) {
        if (candidate.adjective.isEmpty() &&
            candidate.noun == QStringLiteral("backplate")) {
            nounOnlySeen = true;
            break;
        }
        if (candidate.noun != QStringLiteral("backplate")) break;
    }
    QVERIFY(nounOnlySeen);
}

void EngineGearTest::candidatesHandlePairOfPhrase() {
    const QList<GearIdentityCandidate> candidates =
        gearIdentityCandidates(QStringLiteral(
            "pair of clockwork scissors sporting jeweled gears"));
    QVERIFY(!candidates.isEmpty());
    QCOMPARE(candidates.first().noun, QStringLiteral("scissors"));
    QCOMPARE(candidates.first().adjective, QStringLiteral("clockwork"));
}

void EngineGearTest::candidatesFollowSpreadsheetPriority() {
    // Contract pinned by inventory-spreadsheet.lic's own selftest:
    // possessive adjectives FIRST, hyphenated second, plain last.
    const QList<GearIdentityCandidate> toolbelt = gearIdentityCandidates(
        QStringLiteral("wood shaper's toolbelt of onyx-hide joined with a "
                       "large zingana buckle"));
    QVERIFY(!toolbelt.isEmpty());
    QCOMPARE(toolbelt.first().adjective, QStringLiteral("shaper's"));
    QCOMPARE(toolbelt.first().noun, QStringLiteral("toolbelt"));

    const QList<GearIdentityCandidate> kaleidoscope = gearIdentityCandidates(
        QStringLiteral("pocket-sized white gold kaleidoscope engraved with "
                       "fleece orchid blooms"));
    QVERIFY(!kaleidoscope.isEmpty());
    QCOMPARE(kaleidoscope.first().adjective,
             QStringLiteral("pocket-sized"));
    QCOMPARE(kaleidoscope.first().noun, QStringLiteral("kaleidoscope"));
}

void EngineGearTest::parsesMasterListNesting() {
    // Sample from inventory-spreadsheet.lic selftest.
    const QString sample = QStringLiteral(
        "<d cmd='remove #100'>a leather backpack</d>\n"
        "   -<d cmd='get #101 in #100'>a red gem pouch (closed)</d>\n"
        "      -<d cmd='get #102 in #101'>a tiny ruby</d>\n");
    const QList<InventoryMasterEntry> records =
        parseInventoryMaster(sample);
    QCOMPARE(records.size(), 3);
    QVERIFY(records.at(0).worn);
    QCOMPARE(records.at(1).parentId, QStringLiteral("100"));
    QVERIFY(records.at(1).closed);
    QCOMPARE(records.at(2).containerPath,
             QStringList() << QStringLiteral("a leather backpack")
                           << QStringLiteral("a red gem pouch"));
}

void EngineGearTest::heldNameValidationMatchesSpreadsheet() {
    // Contract cases from the .lic selftest.
    QVERIFY(heldNameMatchesExpected(
        QStringLiteral("shaper's toolbelt"),
        QStringLiteral(
            "a wood shaper's toolbelt of onyx-hide joined with a large "
            "zingana buckle"),
        QString(), QString()));
    QVERIFY(heldNameMatchesExpected(
        QStringLiteral("pocket-sized kaleidoscope"),
        QStringLiteral("a pocket-sized white gold kaleidoscope engraved "
                       "with fleece orchid blooms"),
        QStringLiteral("pocket-sized kaleidoscope"), QString()));
    QVERIFY(heldNameMatchesExpected(
        QStringLiteral("salt-encrusted deed"),
        QStringLiteral("a deed for some salt-encrusted leather"),
        QStringLiteral("deed"),
        QStringLiteral("You get a deed for some salt-encrusted leather "
                       "from inside a secure vault.")));
    QVERIFY(!heldNameMatchesExpected(
        QStringLiteral("salt-encrusted deed"),
        QStringLiteral("a deed for some salt-encrusted leather"),
        QStringLiteral("deed"),
        QStringLiteral("You get a deed for some salt-encrusted cloth "
                       "from inside a secure vault.")));
}

void EngineGearTest::extractsInventoryLinkIdentity() {
    // <d cmd> link format per inventory-spreadsheet.lic extract_d:
    // worn items carry "remove #ID", containers mark "(closed)".
    const QString raw = QStringLiteral(
        "<d cmd='get #440116326'>a glaes war sword</d> is in a thigh "
        "pouch.\n"
        "<d cmd='remove #48046073'>an indurium cap</d>\n"
        "<d cmd='get #512345678'>a worn grey hitman&apos;s backpack "
        "(closed)</d>");
    const QList<InventoryLinkEntry> links = extractInventoryLinks(raw);
    QCOMPARE(links.size(), 3);

    // GUI-transformed shape: <span class="link" cmd="...">.
    const QString spanRaw = QStringLiteral(
        "<span class=\"link\" cmd=\"remove #48046073\">an indurium cap"
        "</span><span class=\"link\" cmd=\"get #99 in #98\">a tight bundle "
        "(closed)</span>");
    const QList<InventoryLinkEntry> spanLinks =
        extractInventoryLinks(spanRaw);
    QCOMPARE(spanLinks.size(), 2);
    QVERIFY(spanLinks.at(0).worn);
    QCOMPARE(spanLinks.at(1).existId, QStringLiteral("99"));
    QVERIFY(spanLinks.at(1).closed);
    QCOMPARE(links.at(0).existId, QStringLiteral("440116326"));
    QVERIFY(!links.at(0).worn);
    QCOMPARE(links.at(1).existId, QStringLiteral("48046073"));
    QVERIFY(links.at(1).worn);
    QCOMPARE(links.at(1).name, QStringLiteral("an indurium cap"));
    QVERIFY(links.at(2).closed);
    QCOMPARE(links.at(2).name,
             QStringLiteral("a worn grey hitman's backpack"));
}

void EngineGearTest::candidatesExcludeStopWords() {
    const QList<GearIdentityCandidate> candidates =
        gearIdentityCandidates(
            QStringLiteral("sling with spidersilk whipcords of doom"));
    for (const GearIdentityCandidate& candidate : candidates) {
        QVERIFY(candidate.adjective != QStringLiteral("with"));
        QVERIFY(candidate.adjective != QStringLiteral("of"));
    }
}

void EngineGearTest::nightstickIdentityIsDeterminedNotGuessed() {
    // Live incident 2026-08-30/31: the guess machinery saved
    // adjective "nightstick", noun "the" for this item — and the game
    // VERIFIED it, because its reference parser silently ignores
    // articles ("get flail the" acts on the flail; live-tested). The
    // identity must be determined: one noun, locked, walked adjectives.
    const QList<GearIdentityCandidate> candidates = gearIdentityCandidates(
        QStringLiteral("a lacquered white ironwood nightstick wrought in "
                       "the form of a vertebral column"));
    QVERIFY(!candidates.isEmpty());
    for (const GearIdentityCandidate &candidate : candidates) {
        QCOMPARE(candidate.noun, QStringLiteral("nightstick"));
        QVERIFY(candidate.adjective != QStringLiteral("the"));
        QVERIFY(candidate.adjective != QStringLiteral("wrought"));
    }
    QCOMPARE(candidates.first().adjective, QStringLiteral("ironwood"));
    QCOMPARE(candidates.last().adjective, QString());
}

void EngineGearTest::candidatesNeverOfferAlternateNouns() {
    // User law 2026-08-31: no guesses. The noun is determined once;
    // every candidate carries it; the walk only learns the adjective.
    const QList<GearIdentityCandidate> candidates = gearIdentityCandidates(
        QStringLiteral("firestained agonite backplate covered in an "
                       "intricate asini reticulation"));
    QVERIFY(!candidates.isEmpty());
    for (const GearIdentityCandidate &candidate : candidates) {
        QCOMPARE(candidate.noun, QStringLiteral("backplate"));
    }
    // Pre-noun words plus the bare noun — nothing else is ever offered.
    QCOMPARE(candidates.size(), 3);
    QCOMPARE(candidates.last().adjective, QString());
}

void EngineGearTest::stopWordsNeverAppearInAnyCandidatePosition() {
    const QStringList descriptions = {
        QStringLiteral("a lacquered white ironwood nightstick wrought in "
                       "the form of a vertebral column"),
        QStringLiteral("sling with spidersilk whipcords of doom"),
        QStringLiteral("a deed for some salt-encrusted leather"),
        QStringLiteral("wood shaper's toolbelt of onyx-hide joined with "
                       "a large zingana buckle"),
    };
    const QStringList banned = {
        QStringLiteral("a"),   QStringLiteral("an"),
        QStringLiteral("the"), QStringLiteral("some"),
        QStringLiteral("of"),  QStringLiteral("with"),
        QStringLiteral("for"), QStringLiteral("in"),
        QStringLiteral("my"),
    };
    for (const QString &description : descriptions) {
        const QList<GearIdentityCandidate> candidates =
            gearIdentityCandidates(description);
        for (const GearIdentityCandidate &candidate : candidates) {
            QVERIFY2(!banned.contains(candidate.noun),
                     qPrintable(description + QStringLiteral(" -> noun ")
                                + candidate.noun));
            QVERIFY2(!banned.contains(candidate.adjective),
                     qPrintable(description + QStringLiteral(" -> adj ")
                                + candidate.adjective));
        }
    }
}

void EngineGearTest::twoTierToolAuthorityDropsTheSkinningKnife() {
    const QStringList allowlist = {QStringLiteral("knife"),
                                   QStringLiteral("hammer")};
    // Listed by `inv tools full` = tool, period.
    QVERIFY(untaggedItemIsTool(true, false, QStringLiteral("mallet"),
                               allowlist));
    // Missed by tools but listed by `inv crafting full` with an
    // allowlisted noun = tool (Braxa's mallet case, by name filter).
    QVERIFY(untaggedItemIsTool(false, true, QStringLiteral("knife"),
                               allowlist));
    // Crafting sweep also lists materials; the allowlist rejects them.
    QVERIFY(!untaggedItemIsTool(false, true, QStringLiteral("ingot"),
                                allowlist));
    // THE SKINNING KNIFE (live misfile): allowlisted noun but in
    // neither sweep = never a tool. The bare-noun promotion is retired.
    QVERIFY(!untaggedItemIsTool(false, false, QStringLiteral("knife"),
                                allowlist));
}

void EngineGearTest::beltNameStripsDescriptiveTail() {
    QCOMPARE(beltNameFromDescription(
                 QStringLiteral("a tailor's belt of mocha brown bourde.")),
             QStringLiteral("tailor's belt"));
}

void EngineGearTest::attributiveParticipleStaysInTheHead() {
    // Live-caught 2026-08-23: "carved" cut unconditionally left noun
    // "spiraling" and made the parry stick unverifiable. A participle
    // directly before another adjective/noun is attributive.
    const GearConfigurationItem item = parseInventoryEntry(
        QStringLiteral("A spiraling carved icesteel parry stick shaped "
                       "like an icicle is being worn."),
        QStringLiteral("brawling"));
    QCOMPARE(item.noun, QStringLiteral("stick"));
    QCOMPARE(item.adjective, QStringLiteral("parry"));

    const QList<GearIdentityCandidate> candidates = gearIdentityCandidates(
        QStringLiteral("a spiraling carved icesteel parry stick shaped "
                       "like an icicle"));
    QVERIFY(!candidates.isEmpty());
    QCOMPARE(candidates.first().noun, QStringLiteral("stick"));
    bool parryStick = false;
    for (const GearIdentityCandidate &candidate : candidates) {
        if (candidate.adjective == QStringLiteral("parry")
            && candidate.noun == QStringLiteral("stick")) {
            parryStick = true;
            break;
        }
    }
    QVERIFY(parryStick);
}

void EngineGearTest::participleTailsStillCutWhenPhrased() {
    // Participle + preposition/article is a real descriptive tail.
    QCOMPARE(parseInventoryEntry(
                 QStringLiteral("A battle-worn shield carved with "
                                "draconic images is being worn."),
                 QStringLiteral("shield")).noun,
             QStringLiteral("shield"));
    QCOMPARE(parseInventoryEntry(
                 QStringLiteral("A metal drawknife edged in glaes is on "
                                "a tailor's belt of mocha brown bourde."),
                 QStringLiteral("tool")).noun,
             QStringLiteral("drawknife"));
    // Strict cut still wins when it leaves a usable head — the
    // scissors' tail has no preposition ("sporting jeweled gears").
    QCOMPARE(parseInventoryEntry(
                 QStringLiteral("A pair of clockwork scissors sporting "
                                "jeweled gears is in a thigh bag."),
                 QStringLiteral("tool")).noun,
             QStringLiteral("scissors"));
}

// Weapon-training appraisal parsing, pinned to the live captures from
// 2026-08-29 (Matza). The game's "trains the ..." line uses retired
// skill names and mixed singular/plural; every alias must land on the
// canonical Lich-convention weapon_training key.
void EngineGearTest::appraisalSkillLinesCanonicalize() {
    auto skills = [](const char* line) {
        return canonicalWeaponSkills(QString::fromUtf8(line));
    };
    // Retired name: the game still says "large edged" for heavy edged.
    QCOMPARE(skills("A steel bastard sword trains the large edged skill."),
             QStringList{QStringLiteral("Large Edged")});
    QCOMPARE(skills("A steel bastard sword trains the two-handed edged "
                    "skill."),
             QStringList{QStringLiteral("Twohanded Edged")});
    QCOMPARE(skills("A cherry Nisha shortbow trains the bow skill."),
             QStringList{QStringLiteral("Bow")});
    QCOMPARE(skills("A bright blue sling clasped with an engraved "
                    "cambrinth disc trains the sling skill."),
             QStringList{QStringLiteral("Slings")});
    QCOMPARE(skills("A steel stiletto trains the small edged skill."),
             QStringList{QStringLiteral("Small Edged")});
    QCOMPARE(skills("A steel footman's flail trains the two-handed blunt "
                    "skill."),
             QStringList{QStringLiteral("Twohanded Blunt")});
    QCOMPARE(skills("A lacquered white ironwood nightstick wrought in the "
                    "form of a vertebral column trains the stave skill."),
             QStringList{QStringLiteral("Staves")});
    QCOMPARE(skills("A simply carved maple stonebow with a bright blue "
                    "leather sling trains the crossbow skill."),
             QStringList{QStringLiteral("Crossbow")});
    // Dual-skill weapons name both in one line; no swap involved.
    QCOMPARE(skills("A steel throwing hammer with a tempered head trains "
                    "the heavy thrown and heavy blunt skills."),
             (QStringList{QStringLiteral("Heavy Thrown"),
                          QStringLiteral("Large Blunt")}));
    QCOMPARE(skills("A steel throwing club trains the light thrown and "
                    "small blunt skills."),
             (QStringList{QStringLiteral("Light Thrown"),
                          QStringLiteral("Small Blunt")}));
    QCOMPARE(skills("A steel light spear trains the heavy thrown and "
                    "polearm skills."),
             (QStringList{QStringLiteral("Heavy Thrown"),
                          QStringLiteral("Polearms")}));
    // Unrecognized skill text yields nothing rather than a guess.
    QCOMPARE(skills("A chrome gizmo trains the moon magic skill."),
             QStringList());
    QCOMPARE(skills("You see nothing unusual."), QStringList());
}

QTEST_GUILESS_MAIN(EngineGearTest)
#include "tst_engine_gear.moc"
