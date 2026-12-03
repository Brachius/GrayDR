#include "gearconfiguration.h"

#include <QJsonArray>
#include <QJsonValue>
#include <QRegularExpression>
#include <QSet>

#include <algorithm>

namespace GrayEngine {

namespace {

const int kMaximumItems = 512;
const int kMaximumBelts = 32;
const int kMaximumFieldBytes = 256;

bool validField(const QJsonObject &object, const char *key, QString *out,
                QString *error, bool required = false) {
    const QJsonValue value = object.value(QLatin1String(key));
    if (value.isUndefined() || value.isNull()) {
        if (required) {
            *error = QStringLiteral("missing required field '%1'")
                         .arg(QLatin1String(key));
            return false;
        }
        out->clear();
        return true;
    }
    if (!value.isString()) {
        *error = QStringLiteral("field '%1' must be text")
                     .arg(QLatin1String(key));
        return false;
    }
    const QString text = value.toString();
    if (text.toUtf8().size() > kMaximumFieldBytes) {
        *error = QStringLiteral("field '%1' is too long")
                     .arg(QLatin1String(key));
        return false;
    }
    *out = text;
    return true;
}

} // namespace

bool GearConfigurationItem::operator==(const GearConfigurationItem &other) const {
    return description == other.description && adjective == other.adjective &&
           noun == other.noun && category == other.category &&
           belt == other.belt && repairOverride == other.repairOverride &&
           storageContainer == other.storageContainer &&
           normallyWorn == other.normallyWorn &&
           hindersLockpicking == other.hindersLockpicking &&
           swappable == other.swappable;
}

bool GearConfigurationBelt::operator==(const GearConfigurationBelt &other) const {
    return name == other.name && description == other.description &&
           adjective == other.adjective && noun == other.noun;
}

bool GearConfiguration::operator==(const GearConfiguration &other) const {
    return items == other.items && belts == other.belts &&
           adjustableTongs == other.adjustableTongs;
}

GearConfigurationParseResult parseGearConfiguration(const QJsonObject &object) {
    GearConfigurationParseResult result;

    const QJsonValue itemsValue = object.value(QStringLiteral("items"));
    if (!itemsValue.isUndefined() && !itemsValue.isArray()) {
        result.error = QStringLiteral("gear 'items' must be a list");
        return result;
    }
    const QJsonArray items = itemsValue.toArray();
    if (items.size() > kMaximumItems) {
        result.error = QStringLiteral("gear list is too large");
        return result;
    }
    for (const QJsonValue &entry : items) {
        if (!entry.isObject()) {
            result.error = QStringLiteral("every gear item must be a mapping");
            return result;
        }
        const QJsonObject itemObject = entry.toObject();
        GearConfigurationItem item;
        QString error;
        if (!validField(itemObject, "description", &item.description, &error) ||
            !validField(itemObject, "adjective", &item.adjective, &error) ||
            !validField(itemObject, "noun", &item.noun, &error, true) ||
            !validField(itemObject, "category", &item.category, &error) ||
            !validField(itemObject, "belt", &item.belt, &error) ||
            !validField(itemObject, "repair", &item.repairOverride, &error) ||
            !validField(itemObject, "container", &item.storageContainer, &error)) {
            result.error = error;
            return result;
        }
        const auto booleanField = [&itemObject, &result](
                const char *key, bool *target) {
            const QJsonValue value = itemObject.value(QLatin1String(key));
            if (value.isUndefined() || value.isNull()) return true;
            if (!value.isBool()) {
                result.error = QStringLiteral(
                    "gear field '%1' must be true or false")
                                   .arg(QLatin1String(key));
                return false;
            }
            *target = value.toBool();
            return true;
        };
        if (!booleanField("worn", &item.normallyWorn) ||
            !booleanField("hinders_lockpicking", &item.hindersLockpicking) ||
            !booleanField("swappable", &item.swappable)) return result;
        if (!item.repairOverride.isEmpty() &&
            item.repairOverride != QStringLiteral("always") &&
            item.repairOverride != QStringLiteral("never")) {
            result.error = QStringLiteral(
                "gear 'repair' must be empty, 'always', or 'never'");
            return result;
        }
        result.configuration.items.append(item);
    }

    const QJsonValue beltsValue = object.value(QStringLiteral("belts"));
    if (!beltsValue.isUndefined() && !beltsValue.isArray()) {
        result.error = QStringLiteral("gear 'belts' must be a list");
        return result;
    }
    const QJsonArray belts = beltsValue.toArray();
    if (belts.size() > kMaximumBelts) {
        result.error = QStringLiteral("belt list is too large");
        return result;
    }
    for (const QJsonValue &entry : belts) {
        if (!entry.isObject()) {
            result.error = QStringLiteral("every belt must be a mapping");
            return result;
        }
        const QJsonObject beltObject = entry.toObject();
        GearConfigurationBelt belt;
        QString error;
        if (!validField(beltObject, "name", &belt.name, &error, true) ||
            !validField(beltObject, "description", &belt.description, &error) ||
            !validField(beltObject, "adjective", &belt.adjective, &error) ||
            !validField(beltObject, "noun", &belt.noun, &error)) {
            result.error = error;
            return result;
        }
        result.configuration.belts.append(belt);
    }

    // Tongs that transform into a shovel: repair logic must treat the
    // two forms as one physical item (repair-dropoff.lic).
    const QJsonValue tongs = object.value(QStringLiteral("adjustable_tongs"));
    if (!tongs.isUndefined() && !tongs.isBool()) {
        result.error =
            QStringLiteral("gear 'adjustable_tongs' must be true or false");
        return result;
    }
    result.configuration.adjustableTongs = tongs.toBool(false);

    result.ok = true;
    return result;
}

namespace {

// Words that begin the descriptive tail of an item phrase; the parser
// identity is the head phrase before them. The sets are ported from
// inventory-spreadsheet.lic's VAULT_DESCRIPTOR_BOUNDARY, plus words
// observed in our own live captures (padded/sporting/enriched/...).
//
// A participle marker only starts a tail when what FOLLOWS reads as a
// phrase — a preposition, article, or quote ("shield carved WITH
// draconic images", "treatise entitled \"...\""). Directly before
// another adjective or noun it is attributive and stays in the head
// ("spiraling carved icesteel parry stick" — live-caught 2026-08-23:
// the unconditional cut left noun "spiraling" and made the parry
// stick unverifiable). Bare prepositions always cut.
const QSet<QString> &tailPrepositions() {
    static const QSet<QString> words = {
        QStringLiteral("of"), QStringLiteral("with"),
        QStringLiteral("for"), QStringLiteral("atop")};
    return words;
}

const QSet<QString> &tailParticiples() {
    static const QSet<QString> markers = {
        QStringLiteral("bestrewn"),
        QStringLiteral("joined"),     QStringLiteral("covered"),
        QStringLiteral("secured"),    QStringLiteral("wrapped"),
        QStringLiteral("bound"),      QStringLiteral("tied"),
        QStringLiteral("set"),        QStringLiteral("inlaid"),
        QStringLiteral("carved"),     QStringLiteral("embroidered"),
        QStringLiteral("topped"),     QStringLiteral("marked"),
        QStringLiteral("reinforced"), QStringLiteral("suspended"),
        QStringLiteral("entitled"),   QStringLiteral("crafted"),
        QStringLiteral("sealed"),     QStringLiteral("painted"),
        QStringLiteral("filled"),     QStringLiteral("dangling"),
        QStringLiteral("engraved"),   QStringLiteral("studded"),
        QStringLiteral("banded"),     QStringLiteral("exposed"),
        QStringLiteral("lined"),      QStringLiteral("outlined"),
        QStringLiteral("punched"),    QStringLiteral("fastened"),
        QStringLiteral("adorned"),    QStringLiteral("bearing"),
        QStringLiteral("depicting"),  QStringLiteral("displaying"),
        QStringLiteral("featuring"),  QStringLiteral("trimmed"),
        QStringLiteral("decorated"),  QStringLiteral("affixed"),
        QStringLiteral("attached"),   QStringLiteral("clasped"),
        QStringLiteral("branded"),    QStringLiteral("padded"),
        QStringLiteral("sporting"),   QStringLiteral("enriched"),
        QStringLiteral("flecked"),
        QStringLiteral("capped"),     QStringLiteral("shaped"),
        QStringLiteral("edged"),      QStringLiteral("dusted"),
        // "nightstick wrought in the form of a vertebral column"
        // (live-caught 2026-08-31: the unknown tail defeated the head
        // split and the identity was derived from tail words).
        QStringLiteral("wrought")};
    return markers;
}

// Adverbs that prefix a tail participle ("plentifully bestrewn ...").
const QSet<QString> &tailAdverbs() {
    static const QSet<QString> words = {
        QStringLiteral("intricately"), QStringLiteral("plentifully")};
    return words;
}

// Words that mark a participle as genuinely starting a phrase.
const QSet<QString> &tailLinkWords() {
    static const QSet<QString> words = {
        QStringLiteral("of"),      QStringLiteral("with"),
        QStringLiteral("for"),     QStringLiteral("in"),
        QStringLiteral("on"),      QStringLiteral("by"),
        QStringLiteral("from"),    QStringLiteral("into"),
        QStringLiteral("onto"),    QStringLiteral("upon"),
        QStringLiteral("to"),      QStringLiteral("like"),
        QStringLiteral("at"),      QStringLiteral("over"),
        QStringLiteral("under"),   QStringLiteral("around"),
        QStringLiteral("across"),  QStringLiteral("against"),
        QStringLiteral("along"),   QStringLiteral("beneath"),
        QStringLiteral("between"), QStringLiteral("behind"),
        QStringLiteral("atop"),    QStringLiteral("amid"),
        QStringLiteral("a"),       QStringLiteral("an"),
        QStringLiteral("the"),     QStringLiteral("some"),
        QStringLiteral("several"), QStringLiteral("its"),
        QStringLiteral("his"),     QStringLiteral("her"),
        QStringLiteral("their"),   QStringLiteral("my"),
        QStringLiteral("your")};
    return words;
}

// The identity head of an item phrase: every word before the
// descriptive tail. The strict pass cuts at any marker (Lich's
// boundary); the loose pass keeps a participle that is directly
// followed by another adjective or noun. Neither pass is right for
// every name ("clockwork scissors sporting jeweled gears" needs
// strict; "spiraling carved icesteel parry stick" needs loose), so
// the chooser prefers strict and falls back to loose only when
// strict amputates the name down to a single word — verification
// against the game settles whatever parsing cannot.
enum class HeadSplit { Strict, Loose };

QStringList identityHeadWords(const QStringList &words, HeadSplit split) {
    QStringList head;
    for (int index = 0; index < words.size(); ++index) {
        const QString word = words.at(index).toLower();
        const QString next = index + 1 < words.size()
            ? words.at(index + 1).toLower() : QString();
        if (tailPrepositions().contains(word)) break;
        if (tailParticiples().contains(word)) {
            const bool nextLinks = next.isEmpty()
                || tailLinkWords().contains(next)
                || next.startsWith(QLatin1Char('"'));
            if (split == HeadSplit::Strict || nextLinks) break;
        } else if (tailAdverbs().contains(word)
                   && tailParticiples().contains(next)) {
            break;
        }
        head.append(words.at(index));
    }
    return head;
}

QStringList identityHeadWords(const QStringList &words) {
    const QStringList strict = identityHeadWords(words, HeadSplit::Strict);
    if (strict.size() > 1) return strict;
    const QStringList loose = identityHeadWords(words, HeadSplit::Loose);
    if (loose.size() > strict.size()) return loose;
    if (!strict.isEmpty()) return strict;
    return words;
}

// Words that must never be offered as adjectives (ported from
// VAULT_REFERENCE_STOP_WORDS).
const QStringList &referenceStopWords() {
    static const QStringList words = {
        QStringLiteral("a"),    QStringLiteral("an"),
        QStringLiteral("and"),  QStringLiteral("as"),
        QStringLiteral("at"),   QStringLiteral("by"),
        QStringLiteral("for"),  QStringLiteral("from"),
        QStringLiteral("in"),   QStringLiteral("into"),
        QStringLiteral("its"),  QStringLiteral("my"),
        QStringLiteral("of"),   QStringLiteral("on"),
        QStringLiteral("or"),   QStringLiteral("some"),
        QStringLiteral("the"),  QStringLiteral("to"),
        QStringLiteral("with"), QStringLiteral("your")};
    return words;
}

QString stripArticle(const QString &text) {
    static const QRegularExpression article(
        QStringLiteral("^(?:a|an|some|the)\\s+"),
        QRegularExpression::CaseInsensitiveOption);
    QString result = text.trimmed();
    result.remove(article);
    return result;
}

// "a pair of clockwork scissors" identifies as scissors, not "pair".
QString stripGroupingPhrase(const QString &text) {
    static const QRegularExpression grouping(
        QStringLiteral("^(?:pair|set|series)\\s+of\\s+"),
        QRegularExpression::CaseInsensitiveOption);
    QString result = text;
    result.remove(grouping);
    return result;
}

} // namespace

QStringList splitInventoryEntries(const QString &block) {
    // Listings arrive either as indented lines or as one run-on string
    // with double-space separators; both split on the same boundaries.
    QString text = block;
    static const QRegularExpression tags(QStringLiteral("<[^>]*>"));
    text.remove(tags);
    text.replace(QStringLiteral("&apos;"), QStringLiteral("'"));
    text.replace(QStringLiteral("&amp;"), QStringLiteral("&"));

    // Two header shapes: "All of your worn armor and shields:" and
    // "You rummage about your person, looking for ...". Cut whichever
    // header terminator appears first; a colon later in the body (e.g.
    // "Roundtime:") must not be mistaken for the header.
    const int colon = text.indexOf(QLatin1Char(':'));
    const int ellipsis = text.indexOf(QStringLiteral("..."));
    int headerEnd = -1;
    int headerLength = 0;
    if (colon >= 0 && (ellipsis < 0 || colon < ellipsis) && colon < 200) {
        headerEnd = colon;
        headerLength = 1;
    } else if (ellipsis >= 0 && ellipsis < 200) {
        headerEnd = ellipsis;
        headerLength = 3;
    }
    if (headerEnd >= 0) text = text.mid(headerEnd + headerLength);
    const int footer = text.indexOf(QStringLiteral("[Use"));
    if (footer >= 0) text = text.left(footer);

    static const QRegularExpression boundary(
        QStringLiteral("\\n|\\s{2,}"));
    QStringList raw = text.split(boundary, QString::SkipEmptyParts);
    QStringList entries;
    for (QString candidate : raw) {
        candidate = candidate.trimmed();
        if (candidate.isEmpty()) continue;
        if (candidate.startsWith(QStringLiteral("Roundtime"))) continue;
        entries.append(candidate);
    }
    return entries;
}

GearConfigurationItem parseInventoryEntry(const QString &entry,
                                          const QString &category) {
    GearConfigurationItem item;
    item.category = category;

    QString description = entry;
    // Recursive listings phrase location: "<desc> is/are being worn." /
    // "<desc> is/are in <container>." / "<desc> are on a tailor's belt ...".
    static const QRegularExpression location(
        QStringLiteral("\\s+(?:is|are)\\s+(being worn|in |on )(.*)$"));
    const QRegularExpressionMatch match = location.match(description);
    if (match.hasMatch()) {
        const QString kind = match.captured(1);
        const QString where = match.captured(2).trimmed();
        if (kind == QStringLiteral("being worn")) {
            item.containerDescription = QStringLiteral("worn");
        } else {
            item.containerDescription = where;
            if (where.contains(QStringLiteral("belt"))) {
                item.belt = beltNameFromDescription(where);
            }
        }
        description = description.left(match.capturedStart()).trimmed();
    }
    if (description.endsWith(QLatin1Char('.'))) description.chop(1);

    item.description = stripArticle(description);

    // Identity: head phrase before the descriptive tail; noun = last
    // head word that is not a stop word (the game ignores articles in
    // references, so a stop word must never be recorded as the noun),
    // adjective = the nearest non-stop-word before it when present.
    QStringList words =
        stripGroupingPhrase(item.description)
            .split(QLatin1Char(' '), QString::SkipEmptyParts);
    QStringList head = identityHeadWords(words);
    int nounIndex = -1;
    for (int i = head.size() - 1; i >= 0; --i) {
        if (!referenceStopWords().contains(head.at(i).toLower())) {
            item.noun = head.at(i).toLower();
            nounIndex = i;
            break;
        }
    }
    for (int i = nounIndex - 1; i >= 0; --i) {
        if (!referenceStopWords().contains(head.at(i).toLower())) {
            item.adjective = head.at(i).toLower();
            break;
        }
    }
    return item;
}

// Two-tier tool authority (user-settled 2026-08-31). `inv tools full`
// listed = tool, period — that sweep has only ever shown FALSE
// NEGATIVES (dropped real tools; live 2026-08-16), never false
// positives, so a listing is proof. An item the tool sweep missed is a
// tool only when `inv crafting full` lists it AND its noun passes the
// allowlist — the user torture-tested the crafting sweep at the time
// (and filed a DR bug report on the tools one) and it never dropped a
// tool; the allowlist only separates tools from the MATERIALS that
// sweep also lists (ingots, stains, cloth). In neither sweep = never a
// tool regardless of noun: the bare-noun promotion that misfiled the
// skinning knife is retired.
bool untaggedItemIsTool(bool inToolsSweep, bool inCraftingSweep,
                        const QString &noun,
                        const QStringList &craftingToolNouns) {
    if (inToolsSweep) return true;
    if (!inCraftingSweep) return false;
    return !noun.isEmpty() &&
           craftingToolNouns.contains(noun, Qt::CaseInsensitive);
}

// Identity is DETERMINED, never guessed (user law 2026-08-31): the noun
// is the last non-stop-word of the head phrase, fixed here once — every
// candidate carries the SAME noun, and the walk only learns the
// adjective. There are no tail-word long shots and no alternate nouns;
// exhausting the pre-noun words means the item has no adjective, and an
// identity the game refuses outright is recorded blank and reported
// loudly (never approximated). Stop words are additionally banned from
// the noun position because the game's reference parser silently
// IGNORES articles (live-proven 2026-08-31: "get flail the" acts on the
// flail) — a stop-word noun can fake a verified identity.
QList<GearIdentityCandidate> gearIdentityCandidates(const QString &description) {
    QList<GearIdentityCandidate> candidates;

    const QString cleaned =
        stripGroupingPhrase(stripArticle(description));
    QStringList allWords =
        cleaned.split(QLatin1Char(' '), QString::SkipEmptyParts);
    for (QString &word : allWords) {
        word = word.toLower();
        while (word.endsWith(QLatin1Char('.')) ||
               word.endsWith(QLatin1Char(','))) {
            word.chop(1);
        }
    }
    if (allWords.isEmpty()) return candidates;

    // Head phrase = words before the descriptive tail.
    const QStringList head = identityHeadWords(allWords);

    // Determine the noun: the last head word that is not a stop word.
    QString noun;
    int nounIndex = -1;
    for (int i = head.size() - 1; i >= 0; --i) {
        if (!referenceStopWords().contains(head.at(i))) {
            noun = head.at(i);
            nounIndex = i;
            break;
        }
    }
    if (noun.isEmpty()) return candidates;

    // Adjective priority EXACTLY as inventory-spreadsheet.lic line
    // 1623 (its selftest pins this): possessive-'s FIRST ("shaper's
    // toolbelt"), hyphenated second ("pocket-sized kaleidoscope"),
    // plain last; nearest-to-noun first within each class.
    QStringList adjectives;
    for (int i = nounIndex - 1; i >= 0; --i) {
        adjectives.append(head.at(i));
    }
    std::stable_sort(adjectives.begin(), adjectives.end(),
                     [](const QString &a, const QString &b) {
        auto priority = [](const QString &word) {
            if (word.endsWith(QStringLiteral("'s"))) return 0;
            if (word.contains(QLatin1Char('-'))) return 1;
            return 2;
        };
        return priority(a) < priority(b);
    });

    for (const QString &adjective : adjectives) {
        if (referenceStopWords().contains(adjective)) continue;
        candidates.append({adjective, noun});
    }
    candidates.append({QString(), noun});

    return candidates;
}

QList<InventoryLinkEntry> extractInventoryLinks(const QString &rawBlock) {
    // <d cmd='get #12345'>a glaes war sword</d> — ported from
    // inventory-spreadsheet.lic extract_d. Worn items link with
    // "remove #ID" instead of "get #ID": worn state from the game
    // itself, not from prose.
    QList<InventoryLinkEntry> entries;
    // Two shapes: the raw stream's <d cmd='get #id'>name</d>, and the
    // GUI-transformed <span class="link" cmd="get #id">name</span>
    // (the GUI parser preserves cmd on the span for exactly this).
    static const QRegularExpression link(
        QStringLiteral("<(?:d|span)\\b[^>]*\\bcmd\\s*=\\s*(['\"])"
                       "(?<cmd>.*?)\\1[^>]*>"
                       "(?<body>.*?)</(?:d|span)>"),
        QRegularExpression::DotMatchesEverythingOption);

    QRegularExpressionMatchIterator it = link.globalMatch(rawBlock);
    while (it.hasNext()) {
        const QRegularExpressionMatch match = it.next();
        const QString command = match.captured(QStringLiteral("cmd"));
        static const QRegularExpression idPattern(QStringLiteral("#(\\d+)"));
        const QRegularExpressionMatch id = idPattern.match(command);
        if (!id.hasMatch()) continue;

        InventoryLinkEntry entry;
        entry.existId = id.captured(1);
        entry.worn = command.trimmed().startsWith(QStringLiteral("remove"),
                                                  Qt::CaseInsensitive);
        QString name = match.captured(QStringLiteral("body"));
        static const QRegularExpression tags(QStringLiteral("<[^>]*>"));
        name.remove(tags);
        name.replace(QStringLiteral("&apos;"), QStringLiteral("'"));
        name.replace(QStringLiteral("&amp;"), QStringLiteral("&"));
        name = name.simplified();
        static const QRegularExpression closedSuffix(
            QStringLiteral("\\s+\\(closed\\)$"),
            QRegularExpression::CaseInsensitiveOption);
        entry.closed = name.contains(closedSuffix);
        name.remove(closedSuffix);
        entry.name = name;
        if (!entry.name.isEmpty()) entries.append(entry);
    }
    return entries;
}

QString normalizeGameName(const QString &text) {
    QString result = text.toLower();
    static const QRegularExpression closedSuffix(
        QStringLiteral("\\s+\\(closed\\)$"));
    result.remove(closedSuffix);
    static const QRegularExpression nonWord(QStringLiteral("[^a-z0-9']+"));
    result.replace(nonWord, QStringLiteral(" "));
    return result.trimmed();
}

namespace {

QString canonicalGameName(const QString &text) {
    QString result = normalizeGameName(text);
    static const QRegularExpression article(
        QStringLiteral("^(?:a|an|some|the)\\s+"));
    result.remove(article);
    return result;
}

} // namespace

bool heldNameMatchesExpected(const QString &heldName,
                             const QString &expectedName,
                             const QString &reference,
                             const QString &retrievalResponse) {
    const QString held = canonicalGameName(heldName);
    const QString expected = canonicalGameName(expectedName);
    if (held.isEmpty() || expected.isEmpty()) return false;

    // Retrieval response names the expected item, word-bounded.
    if (!retrievalResponse.isEmpty()) {
        static const QRegularExpression success(QStringLiteral(
            "^You (?:get|remove|take|pluck|retrieve|pull|draw|extract|lift"
            "|pick up)\\b"),
            QRegularExpression::CaseInsensitiveOption);
        const QString response =
            normalizeGameName(retrievalResponse);
        if (success.match(retrievalResponse.trimmed()).hasMatch() &&
            (QStringLiteral(" ") + response + QStringLiteral(" "))
                .contains(QStringLiteral(" ") + expected +
                          QStringLiteral(" "))) {
            return true;
        }
    }

    if (!reference.isEmpty() &&
        held == canonicalGameName(reference)) {
        return true;
    }
    if (held == expected) return true;
    if (held.split(QLatin1Char(' ')).size() < 2) return false;

    // Every word of the multi-word held name inside the expected name.
    return (QStringLiteral(" ") + expected + QStringLiteral(" "))
        .contains(QStringLiteral(" ") + held + QStringLiteral(" "));
}

QList<InventoryMasterEntry> parseInventoryMaster(const QString &rawBlock) {
    // parse_master: depth from indentation (leading spaces / 3 when the
    // line starts with "-"); a stack of entries supplies each item's
    // parent. Link cmd "remove #id" marks worn.
    QList<InventoryMasterEntry> entries;
    QList<InventoryMasterEntry> stack;

    const QStringList lines = rawBlock.split(QLatin1Char('\n'));
    for (const QString &line : lines) {
        const QList<InventoryLinkEntry> links = extractInventoryLinks(line);
        if (links.isEmpty()) continue;
        const InventoryLinkEntry &link = links.first();
        if (link.name.startsWith(QStringLiteral("inventory help"),
                                 Qt::CaseInsensitive)) {
            continue;
        }

        int spaces = 0;
        while (spaces < line.size() && line.at(spaces) == QLatin1Char(' ')) {
            ++spaces;
        }
        static const QRegularExpression dashLead(QStringLiteral("^\\s*-"));
        const int depth =
            dashLead.match(line).hasMatch() ? qMax(spaces / 3, 1) : 0;

        InventoryMasterEntry entry;
        entry.existId = link.existId;
        entry.name = link.name;
        entry.worn = link.worn;
        entry.closed = link.closed;
        entry.depth = depth;
        if (depth > 0 && depth - 1 < stack.size()) {
            entry.parentId = stack.at(depth - 1).existId;
            entry.parentName = stack.at(depth - 1).name;
            for (int i = 0; i < depth && i < stack.size(); ++i) {
                entry.containerPath.append(stack.at(i).name);
            }
        }

        while (stack.size() > depth) stack.removeLast();
        if (stack.size() == depth) {
            stack.append(entry);
        } else {
            stack.append(entry);
        }
        entries.append(entry);
    }
    return entries;
}

QString beltNameFromDescription(const QString &description) {
    // "a tailor's belt of mocha brown bourde." -> "tailor's belt"
    QString text = stripArticle(description);
    if (text.endsWith(QLatin1Char('.'))) text.chop(1);
    const int belt = text.indexOf(QStringLiteral("belt"));
    if (belt >= 0) {
        return text.left(belt + 4).trimmed();
    }
    return text.trimmed();
}

QJsonObject gearConfigurationToJson(const GearConfiguration &configuration) {
    QJsonObject object;

    QJsonArray items;
    for (const GearConfigurationItem &item : configuration.items) {
        QJsonObject itemObject;
        if (!item.description.isEmpty())
            itemObject.insert(QStringLiteral("description"), item.description);
        if (!item.adjective.isEmpty())
            itemObject.insert(QStringLiteral("adjective"), item.adjective);
        itemObject.insert(QStringLiteral("noun"), item.noun);
        if (!item.category.isEmpty())
            itemObject.insert(QStringLiteral("category"), item.category);
        if (!item.belt.isEmpty())
            itemObject.insert(QStringLiteral("belt"), item.belt);
        if (!item.repairOverride.isEmpty())
            itemObject.insert(QStringLiteral("repair"), item.repairOverride);
        if (!item.storageContainer.isEmpty())
            itemObject.insert(QStringLiteral("container"), item.storageContainer);
        if (item.normallyWorn)
            itemObject.insert(QStringLiteral("worn"), true);
        if (item.hindersLockpicking)
            itemObject.insert(QStringLiteral("hinders_lockpicking"), true);
        if (item.swappable)
            itemObject.insert(QStringLiteral("swappable"), true);
        items.append(itemObject);
    }
    if (!items.isEmpty()) object.insert(QStringLiteral("items"), items);

    QJsonArray belts;
    for (const GearConfigurationBelt &belt : configuration.belts) {
        QJsonObject beltObject;
        beltObject.insert(QStringLiteral("name"), belt.name);
        if (!belt.description.isEmpty())
            beltObject.insert(QStringLiteral("description"), belt.description);
        if (!belt.adjective.isEmpty())
            beltObject.insert(QStringLiteral("adjective"), belt.adjective);
        if (!belt.noun.isEmpty())
            beltObject.insert(QStringLiteral("noun"), belt.noun);
        belts.append(beltObject);
    }
    if (!belts.isEmpty()) object.insert(QStringLiteral("belts"), belts);

    if (configuration.adjustableTongs)
        object.insert(QStringLiteral("adjustable_tongs"), true);

    return object;
}

} // namespace GrayEngine
