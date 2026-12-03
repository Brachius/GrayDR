#include "geardetector.h"

#include "enginesession.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QRegularExpression>
#include <QTextStream>
#include <QTimer>

#include <algorithm>

namespace GrayEngine {

namespace {

// Instrument, don't theorize: every detection decision lands in a
// one-line-per-event log (truncated at each run start) so a failed run
// is diagnosed from evidence, not source reading.
QString detectorLogPath() {
    return QDir::tempPath() + QStringLiteral("/graydr-gear-detect.log");
}

void detectorLog(const QString &line) {
    QFile file(detectorLogPath());
    if (!file.open(QIODevice::Append | QIODevice::Text)) return;
    QTextStream out(&file);
    out.setCodec("UTF-8");
    out << QDateTime::currentDateTime().toString(QStringLiteral("HH:mm:ss.zzz"))
        << QLatin1Char(' ') << line << QLatin1Char('\n');
}

QString escapedHead(const QString &text, int limit) {
    QString head = text.left(limit);
    head.replace(QLatin1Char('\r'), QStringLiteral("\\r"));
    head.replace(QLatin1Char('\n'), QStringLiteral("\\n"));
    return head;
}

// Sweeps announce roundtime as "Roundtime: N sec." — sometimes only on
// the meter; every recursive sweep gets an unconditional pause too.
int roundtimeSecondsIn(const QString &block) {
    static const QRegularExpression roundtime(
        QStringLiteral("Roundtime:\\s*(\\d+)\\s*sec"));
    const QRegularExpressionMatch match = roundtime.match(block);
    return match.hasMatch() ? match.captured(1).toInt() : 0;
}

const char *kGearTags[] = {"shields", "armor", "brawling", "weapon",
                           "tools"};

QString canonicalDisplayName(const QString &name) {
    static const QRegularExpression article(
        QStringLiteral("^(?:a|an|some|the)\\s+"),
        QRegularExpression::CaseInsensitiveOption);
    QString result = name.trimmed();
    result.remove(article);
    return result;
}

QString categoryForTags(const QSet<QString> &tags) {
    // Priority mirrors our repair semantics: tools beat weapons (the
    // carving knife), brawling beats weapons, shields beat armor.
    if (tags.contains(QStringLiteral("tools")))
        return QStringLiteral("tool");
    if (tags.contains(QStringLiteral("brawling")))
        return QStringLiteral("brawling");
    if (tags.contains(QStringLiteral("shields")))
        return QStringLiteral("shield");
    if (tags.contains(QStringLiteral("armor")))
        return QStringLiteral("armor");
    if (tags.contains(QStringLiteral("weapon")))
        return QStringLiteral("weapon");
    return QString();
}

} // namespace

GearDetector::GearDetector(EngineSession *session, QObject *parent)
    : QObject(parent), session_(session) {
    // finished() carries the configuration across threads (queued).
    qRegisterMetaType<GrayEngine::GearConfiguration>(
        "GrayEngine::GearConfiguration");
    connect(session_, &EngineSession::responseTransactionFinished, this,
            &GearDetector::onTransactionFinished);
}

void GearDetector::startAsync() {
    QString error;
    if (!start(&error)) emit failed(error);
}

bool GearDetector::start(QString *error) {
    if (running_) {
        if (error) *error = QStringLiteral("detection is already running");
        return false;
    }
    // ensure_hands_empty! — verification retrieves items; a full hand
    // turns every GET into a false failure.
    if (handState_) {
        const HandState hands = handState_();
        if (!hands.rightId.isEmpty() || !hands.leftId.isEmpty()) {
            if (error) {
                *error = QStringLiteral(
                    "Empty both hands before Autodetect; identity "
                    "verification retrieves items.");
            }
            return false;
        }
    }

    draft_ = GearConfiguration();
    draftEntries_.clear();
    master_.clear();
    masterById_.clear();
    tagIds_.clear();
    notes_.clear();
    openedContainerIds_.clear();
    verifiedReferences_.clear();

    QFile::remove(detectorLogPath());
    detectorLog(QStringLiteral("=== detection start (verify=%1) ===")
                    .arg(verifyEnabled_ ? QStringLiteral("on")
                                        : QStringLiteral("off")));

    const QString listTail = QStringLiteral("[\\s\\S]*?\\[Use");
    steps_.clear();
    // The master list first (parse_master input), then categories that
    // only ever contribute tags by id.
    // The leading literal anchor is load-bearing: without it the
    // buffer-scope match is retried from every position of a listing
    // hundreds of lines long on every arriving chunk (JIT is off) and
    // the UI freezes for the whole timeout (live finding 2026-08-15).
    // Footer literal is "[Use" ONLY: in the raw stream "INVENTORY HELP"
    // is a <d> link, so "[Use INVENTORY HELP" never appears as plain
    // text (live finding 2026-08-15).
    steps_.append({QStringLiteral("inv list full"),
                   QStringLiteral("taking stock of your possessions") +
                       QStringLiteral("[\\s\\S]*?\\[Use"),
                   QStringLiteral("master"), 60000, 7000});
    // Every category is a FULL rummage, exactly like the .lic's
    // `inv <category> full` sweeps: the bare worn summaries (`inv
    // shields`, `inv armor`) print plain text with NO item links, so id
    // joins get nothing from them (live finding 2026-08-15).
    steps_.append({QStringLiteral("inv shields full"),
                   QStringLiteral("looking for shields") + listTail,
                   QStringLiteral("shields"), 30000, 7000});
    steps_.append({QStringLiteral("inv armor full"),
                   QStringLiteral("looking for armor and shields") + listTail,
                   QStringLiteral("armor"), 30000, 7000});
    steps_.append({QStringLiteral("inv brawling full"),
                   QStringLiteral("looking for brawling weapons") + listTail,
                   QStringLiteral("brawling"), 30000, 7000});
    steps_.append({QStringLiteral("inv ammo full"),
                   QStringLiteral("looking for") + listTail,
                   QStringLiteral("ammo"), 30000, 7000});
    steps_.append({QStringLiteral("inv weapons full"),
                   QStringLiteral("looking for weapons") + listTail,
                   QStringLiteral("weapon"), 30000, 7000});
    steps_.append({QStringLiteral("inv tools full"),
                   QStringLiteral("looking for durable crafting tools") +
                       listTail,
                   QStringLiteral("tools"), 30000, 7000});
    // Second-tier tool authority (user-settled 2026-08-31): the tools
    // sweep drops real tools (live 2026-08-16); this sweep never did in
    // the user's own torture testing. Its ids gate the fallback in
    // buildDraftFromMaster — it contributes no category tag itself
    // (it lists materials too).
    steps_.append({QStringLiteral("inv crafting full"),
                   QStringLiteral("looking for") + listTail,
                   QStringLiteral("crafting"), 30000, 7000});

    stepIndex_ = -1;
    running_ = true;
    verifying_ = false;
    submitNextStep();
    return running_;
}

void GearDetector::submitNextStep() {
    ++stepIndex_;
    if (stepIndex_ >= steps_.size()) {
        buildDraftFromMaster();
        if (!verifyEnabled_) {
            detectorLog(QStringLiteral("verification disabled; finishing"));
            finishVerification();
            return;
        }
        beginVerification();
        return;
    }

    const Step &step = steps_.at(stepIndex_);
    detectorLog(QStringLiteral("submit[%1/%2]: %3")
                    .arg(stepIndex_ + 1)
                    .arg(steps_.size())
                    .arg(step.command));
    emit progress(QStringLiteral("Scanning: %1 (%2/%3)...")
                      .arg(step.command)
                      .arg(stepIndex_ + 1)
                      .arg(steps_.size()));

    QList<ResponsePattern> patterns;
    ResponsePattern pattern;
    pattern.pattern = step.pattern;
    patterns.append(pattern);

    ResponseTransactionOptions options;
    options.scope = ResponseMatchScope::Buffer;
    options.timeoutMs = step.timeoutMs;
    options.maximumBufferCharacters = 262144;

    QString error;
    transactionId_ = session_->submitCommandResponse(
        step.command, patterns, options, &error, CommandSource::Script);
    if (transactionId_ <= 0) {
        running_ = false;
        emit failed(QStringLiteral("%1: %2").arg(step.command, error));
    }
}

void GearDetector::onTransactionFinished(qint64 transactionId) {
    if (!running_ || transactionId != transactionId_) return;

    ResponseTransactionResult result;
    if (!session_->takeResponseTransactionResult(transactionId, &result)) {
        return;
    }

    if (verifying_) {
        if (awaitingStow_) {
            handleReturnResult(result);
        } else {
            handleGetResult(result);
        }
        return;
    }
    handleStep(result);
}

void GearDetector::handleStep(const ResponseTransactionResult &result) {
    const Step &step = steps_.at(stepIndex_);

    detectorLog(QStringLiteral("result %1: reason=%2 pattern=%3 matched=%4 "
                               "chars seq=%5..%6")
                    .arg(step.command)
                    .arg(static_cast<int>(result.reason))
                    .arg(result.patternIndex)
                    .arg(result.matchedText.size())
                    .arg(result.startSequence)
                    .arg(result.endSequence));


    if (result.reason != ResponseReason::Match) {
        // The master list is the whole foundation — every later stage
        // joins against its ids. Continuing without it silently
        // guarantees an empty result, so fail loudly instead.
        if (step.tag == QStringLiteral("master")) {
            running_ = false;
            emit failed(QStringLiteral(
                "inv list full never matched (reason %1). Last text seen: %2")
                .arg(static_cast<int>(result.reason))
                .arg(result.diagnosticLines.join(QStringLiteral(" | "))
                         .right(300)));
            return;
        }
        notes_.append(QStringLiteral("%1: no listing (%2)")
                          .arg(step.command)
                          .arg(static_cast<int>(result.reason)));
        submitNextStep();
        return;
    }

    // The transaction's matched text is SCRIPT text: XML-stripped and
    // newline-collapsed (live finding 2026-08-15). The raw stream — the
    // <d cmd="get|remove #id"> links and the indentation the master
    // parse depends on — comes from the journal's rendered text over
    // the same sequence window.
    const QString rawBlock = session_->responseJournal()->renderedTextBetween(
        result.startSequence, result.endSequence);
    detectorLog(QStringLiteral("raw %1: %2 chars, newlines=%3, head=%4")
                    .arg(step.command)
                    .arg(rawBlock.size())
                    .arg(rawBlock.count(QLatin1Char('\n')))
                    .arg(escapedHead(rawBlock, 400)));

    if (step.tag == QStringLiteral("master")) {
        master_ = parseInventoryMaster(rawBlock);
        for (const InventoryMasterEntry &entry : master_) {
            masterById_.insert(entry.existId, entry);
            detectorLog(QStringLiteral(
                            "master entry id=%1 depth=%2 worn=%3 closed=%4 "
                            "parent=%5 name=%6")
                            .arg(entry.existId)
                            .arg(entry.depth)
                            .arg(entry.worn)
                            .arg(entry.closed)
                            .arg(entry.parentName,
                                 escapedHead(entry.name, 60)));
        }
        detectorLog(QStringLiteral("master parsed: %1 entries")
                        .arg(master_.size()));
        if (master_.isEmpty()) {
            running_ = false;
            emit failed(QStringLiteral(
                "inv list full returned no <d> item links; cannot build "
                "the master list. Raw head: %1")
                .arg(rawBlock.left(300)));
            return;
        }
    } else {
        QSet<QString> ids;
        const QList<InventoryLinkEntry> links =
            extractInventoryLinks(rawBlock);
        for (const InventoryLinkEntry &link : links) {
            ids.insert(link.existId);
        }
        tagIds_.insert(step.tag, ids);
        QStringList idList = ids.values();
        std::sort(idList.begin(), idList.end());
        detectorLog(QStringLiteral("tag %1: %2 ids [%3]")
                        .arg(step.tag)
                        .arg(ids.size())
                        .arg(idList.mid(0, 30).join(QLatin1Char(','))));
    }

    const int announcedMs =
        (roundtimeSecondsIn(result.matchedText) + 1) * 1000;
    const int delayMs =
        qMax(step.postDelayMs, announcedMs > 1000 ? announcedMs : 0);
    if (delayMs > 0) {
        QTimer::singleShot(delayMs, this, [this]() { submitNextStep(); });
    } else {
        submitNextStep();
    }
}

void GearDetector::buildDraftFromMaster() {
    for (const InventoryMasterEntry &entry : master_) {
        QSet<QString> tags;
        for (const char *tag : kGearTags) {
            const QString key = QLatin1String(tag);
            if (tagIds_.value(key).contains(entry.existId)) tags.insert(key);
        }
        if (tags.isEmpty()) {
            // Two-tier tool authority (user-settled 2026-08-31): the
            // tools sweep lies by omission (server-side cache, live
            // 2026-08-16), so an item it missed is a tool only when
            // `inv crafting full` lists it AND its noun passes the
            // allowlist (which merely separates tools from that
            // sweep's materials). In neither sweep = never a tool —
            // the bare-noun promotion that misfiled the skinning
            // knife is retired.
            const QList<GearIdentityCandidate> derived =
                gearIdentityCandidates(entry.name);
            const QString noun =
                derived.isEmpty() ? QString() : derived.first().noun;
            const bool inCrafting =
                tagIds_.value(QStringLiteral("crafting"))
                    .contains(entry.existId);
            if (untaggedItemIsTool(false, inCrafting, noun,
                                   craftingToolNouns_)) {
                tags.insert(QStringLiteral("tools"));
                detectorLog(QStringLiteral(
                                "draft tool-by-crafting-sweep id=%1 "
                                "noun=%2 name=%3")
                                .arg(entry.existId, noun,
                                     escapedHead(entry.name, 60)));
            } else {
                detectorLog(
                    QStringLiteral("draft drop(%1) id=%2 name=%3")
                        .arg(inCrafting
                                 ? QStringLiteral("crafting material")
                                 : QStringLiteral("no tags"),
                             entry.existId,
                             escapedHead(entry.name, 60)));
                continue;
            }
        }

        // Ammo is consumable, never gear.
        if (tagIds_.value(QStringLiteral("ammo")).contains(entry.existId)) {
            detectorLog(QStringLiteral("draft drop(ammo id) id=%1 name=%2")
                            .arg(entry.existId,
                                 escapedHead(entry.name, 60)));
            continue;
        }
        // Vault-storage contents (the eddy) are not working gear.
        bool inStorage = false;
        for (const QString &ancestor : entry.containerPath) {
            for (const QString &storageNoun : storageContainerNouns_) {
                if (ancestor.contains(storageNoun, Qt::CaseInsensitive)) {
                    inStorage = true;
                    break;
                }
            }
            if (inStorage) break;
        }
        if (inStorage) {
            detectorLog(QStringLiteral("draft drop(storage) id=%1 name=%2")
                            .arg(entry.existId,
                                 escapedHead(entry.name, 60)));
            continue;
        }
        // Backstop: ammo nouns from gear-rules.
        GearConfigurationItem item;
        item.description = canonicalDisplayName(entry.name);
        const QList<GearIdentityCandidate> guess =
            gearIdentityCandidates(entry.name);
        if (!guess.isEmpty()) {
            item.adjective = guess.first().adjective;
            item.noun = guess.first().noun;
        }
        if (ammoNouns_.contains(item.noun)) {
            detectorLog(QStringLiteral("draft drop(ammo noun) id=%1 name=%2")
                            .arg(entry.existId,
                                 escapedHead(entry.name, 60)));
            continue;
        }
        item.category = categoryForTags(tags);
        item.existId = entry.existId;
        detectorLog(QStringLiteral(
                        "draft keep id=%1 category=%2 tags=[%3] name=%4")
                        .arg(entry.existId, item.category,
                             QStringList(tags.values())
                                 .join(QLatin1Char(',')),
                             escapedHead(entry.name, 60)));
        item.containerDescription =
            entry.worn ? QStringLiteral("worn") : entry.parentName;
        if (!entry.parentName.isEmpty() &&
            entry.parentName.contains(QStringLiteral("belt"),
                                      Qt::CaseInsensitive)) {
            item.belt = beltNameFromDescription(entry.parentName);
        }
        draft_.items.append(item);
        draftEntries_.append(entry);

        if (!item.belt.isEmpty()) {
            bool known = false;
            for (const GearConfigurationBelt &belt : draft_.belts) {
                if (belt.name == item.belt) {
                    known = true;
                    break;
                }
            }
            if (!known) {
                GearConfigurationBelt belt;
                belt.name = item.belt;
                belt.description = canonicalDisplayName(entry.parentName);
                draft_.belts.append(belt);
            }
        }
    }
}

void GearDetector::beginVerification() {
    detectorLog(QStringLiteral("verification begins: %1 items, %2 belts")
                    .arg(draft_.items.size())
                    .arg(draft_.belts.size()));
    verifying_ = true;
    awaitingStow_ = false;
    verifyIndex_ = -1;
    candidateIndex_ = 0;
    currentCandidates_.clear();
    submitNextVerification();
}

QString GearDetector::currentReference() const {
    const GearIdentityCandidate candidate =
        currentCandidates_.at(candidateIndex_);
    return candidate.adjective.isEmpty()
               ? candidate.noun
               : candidate.adjective + QLatin1Char(' ') + candidate.noun;
}

bool GearDetector::openClosedAncestors(const InventoryMasterEntry &entry) {
    // with_ancestor_containers_open: open each closed ancestor by id;
    // everything opened is re-closed when detection finishes. This is
    // load-bearing: a GET into a closed container answers "What were
    // you referring to?" — it never mentions the closed lid (live
    // finding) — so closed state comes ONLY from the master listing.
    bool opened = false;
    QString parentId = entry.parentId;
    while (!parentId.isEmpty() && masterById_.contains(parentId)) {
        const InventoryMasterEntry parent = masterById_.value(parentId);
        if (parent.closed && !openedContainerIds_.contains(parent.existId)) {
            openedContainerIds_.insert(parent.existId);
            opened = true;
            session_->submitCommand(
                QStringLiteral("open #%1").arg(parent.existId),
                CommandSource::Script);
        }
        parentId = parent.parentId;
    }
    return opened;
}

void GearDetector::submitNextVerification() {
    while (true) {
        if (candidateIndex_ >= currentCandidates_.size() ||
            currentCandidates_.isEmpty()) {
            if (verifyIndex_ >= 0 && !currentCandidates_.isEmpty() &&
                candidateIndex_ >= currentCandidates_.size()) {
                // Every candidate failed. A guess the game just refused
                // must never be saved (user directive 2026-08-23): the
                // noun is what commands require, so an unprovable
                // identity is recorded BLANK and reported loudly.
                GearConfigurationItem &item = draft_.items[verifyIndex_];
                item.adjective.clear();
                item.noun.clear();
                notes_.append(
                    QStringLiteral("IDENTITY NOT DETERMINED: %1 — no "
                                   "phrase the game accepts was found; "
                                   "fill in Adjective/Noun manually or "
                                   "re-run Autodetect")
                        .arg(item.description));
            }
            ++verifyIndex_;
            if (verifyIndex_ >= draft_.items.size()) {
                finishVerification();
                return;
            }
            const GearConfigurationItem &next = draft_.items.at(verifyIndex_);
            // Worn gear verifies too (repair pickup retrieves it from the
            // sack BY PHRASE): REMOVE-by-phrase proves the reference, and
            // WEAR-by-id restores it. Belt tools verify via the untie
            // refusal but stay put either way.
            currentWorn_ =
                next.containerDescription == QStringLiteral("worn");
            currentCandidates_ =
                gearIdentityCandidates(draftEntries_.at(verifyIndex_).name);
            // Proven reference for an identical name goes first.
            const QString nameKey =
                normalizeGameName(draftEntries_.at(verifyIndex_).name);
            if (verifiedReferences_.contains(nameKey)) {
                currentCandidates_.prepend(verifiedReferences_.value(nameKey));
            }
            candidateIndex_ = 0;
            emit progress(QStringLiteral("Verifying identities (%1/%2)...")
                              .arg(verifyIndex_ + 1)
                              .arg(draft_.items.size()));
            if (currentCandidates_.isEmpty()) continue;
            if (openClosedAncestors(draftEntries_.at(verifyIndex_))) {
                // Let the opens land before the first GET; the guard
                // set prevents re-opening on re-entry.
                QTimer::singleShot(900, this,
                                   [this]() { submitNextVerification(); });
                return;
            }
        }
        break;
    }

    // Pattern indices are shared by both verbs: 0 success, 1 tied,
    // 2 rejected, 3 already-worn (GET only), 4 closed (GET only),
    // 5 roundtime rebuff. "(?!)" never matches, keeping indices stable.
    QList<ResponsePattern> patterns;
    ResponsePattern got;
    got.pattern = currentWorn_
        ? QStringLiteral(
              // Lich REMOVE_ITEM_SUCCESS_PATTERNS (common-items.rb).
              "^(?:Dropping your shoulder|The .* slide|Without any effort"
              "|You detach|You loosen|You pull|You sling|You slip"
              "|You struggle|You take|You untie|You slam the heels"
              "|You work your way"
              "|You .*(?:slide|remove))|you tug|as you remove"
              "|slide themselves off of your|you manage to loosen"
              "|you unlace")
        : QStringLiteral(
              "You (?:get|remove|take|pluck|retrieve|pull|draw|extract"
              "|lift|pick up).*");
    patterns.append(got);
    ResponsePattern tied;
    // Captures the named item (proof the phrase resolved to THIS item,
    // not a same-noun sibling) and the belt (backfills an unrecorded tie).
    tied.pattern = QStringLiteral(
        "You should untie (?:the |a |an |some )?(.+?) from "
        "(?:the |a |an |some )?(.+?) first");
    patterns.append(tied);
    ResponsePattern rejected;
    rejected.pattern = currentWorn_
        ? QStringLiteral(
              // Lich REMOVE_ITEM_FAILURE_PATTERNS.
              "You aren't wearing|Remove what|I could not"
              "|What were you|need a free hand|need both hands free"
              "|don't seem to be able to move|already holding")
        : QStringLiteral(
              "What were you referring|I could not find|can't seem to"
              "|already holding");
    patterns.append(rejected);
    ResponsePattern worn;
    worn.pattern = currentWorn_
        ? QStringLiteral("(?!)")
        : QStringLiteral("already wearing|You'll have to take"
                         "|You are wearing");
    patterns.append(worn);
    ResponsePattern closed;
    closed.pattern = currentWorn_
        ? QStringLiteral("(?!)")
        : QStringLiteral("While .* closed|But that's closed"
                         "|That is closed");
    patterns.append(closed);
    // Resolves to SOMETHING already carried — but not provably THIS
    // item (a bare noun can land on a different worn item sharing it),
    // so it skips the candidate immediately instead of stalling the
    // 10s timeout (live-caught 2026-08-23, "get my knife").
    ResponsePattern carried;
    carried.pattern =
        QStringLiteral("But that is already in your inventory");
    patterns.append(carried);

    ResponseTransactionOptions options;
    options.scope = ResponseMatchScope::Line;
    options.timeoutMs = 10000;

    const QString command =
        (currentWorn_ ? QStringLiteral("remove my %1")
                      : QStringLiteral("get my %1"))
            .arg(currentReference());
    detectorLog(QStringLiteral("verify[%1] %2")
                    .arg(verifyIndex_)
                    .arg(command));
    QString error;
    transactionId_ = session_->submitCommandResponse(
        command, patterns, options, &error, CommandSource::Script);
    if (transactionId_ <= 0) {
        running_ = false;
        verifying_ = false;
        emit failed(QStringLiteral("%1: %2").arg(command, error));
    }
}

void GearDetector::handleGetResult(const ResponseTransactionResult &result) {
    GearConfigurationItem &item = draft_.items[verifyIndex_];

    detectorLog(QStringLiteral("verify[%1] result: reason=%2 pattern=%3 %4")
                    .arg(verifyIndex_)
                    .arg(static_cast<int>(result.reason))
                    .arg(result.patternIndex)
                    .arg(escapedHead(result.matchedText, 100)));

    // acquire_item's verdict is the HAND, not the message: patterns are
    // only the fast path, and an unrecognized success line (live:
    // "You work your way out of ...") must not become a false failure.
    // On a timeout, poll the hand before giving up on the candidate.
    if (result.reason == ResponseReason::Timeout && handState_) {
        pollHandForItem(3, result.matchedText);
        return;
    }

    if (result.reason == ResponseReason::Match) {
        const GearIdentityCandidate candidate =
            currentCandidates_.at(candidateIndex_);
        if (result.patternIndex == 0) {
            pollHandForItem(12, result.matchedText);
            return;
        }
        if (result.patternIndex == 1) {
            // "You should untie the X from the Y first" is proof the
            // phrase resolved to a belt-tied item, whether or not the
            // draft knew about the tie — the message itself names the
            // belt, so backfill an unrecorded one (live-caught
            // 2026-08-23: the belt-empty precondition threw away the
            // carving knife's only valid reference). The named item
            // must belong to THIS entry, or a shared noun resolved to
            // a same-noun sibling and the candidate is skipped.
            const QString namedItem = result.captures.size() > 1
                ? result.captures.at(1) : QString();
            const QString entryName = normalizeGameName(
                draftEntries_.at(verifyIndex_).name);
            bool namesThisItem = !namedItem.isEmpty();
            const QStringList namedWords = normalizeGameName(namedItem)
                .split(QLatin1Char(' '), QString::SkipEmptyParts);
            for (const QString &word : namedWords) {
                if (!entryName.contains(word)) {
                    namesThisItem = false;
                    break;
                }
            }
            if (!namesThisItem) {
                ++candidateIndex_;
                QTimer::singleShot(300, this,
                                   [this]() { submitNextVerification(); });
                return;
            }
            item.adjective = candidate.adjective;
            item.noun = candidate.noun;
            if (item.belt.isEmpty() && result.captures.size() > 2) {
                const QString beltDescription = result.captures.at(2);
                item.belt = beltNameFromDescription(beltDescription);
                if (!item.belt.isEmpty()) {
                    bool known = false;
                    for (const GearConfigurationBelt &belt : draft_.belts) {
                        if (belt.name == item.belt) { known = true; break; }
                    }
                    if (!known) {
                        GearConfigurationBelt belt;
                        belt.name = item.belt;
                        belt.description =
                            canonicalDisplayName(beltDescription);
                        draft_.belts.append(belt);
                    }
                }
            }
            verifiedReferences_.insert(
                normalizeGameName(draftEntries_.at(verifyIndex_).name),
                candidate);
            candidateIndex_ = currentCandidates_.size() + 1;
            currentCandidates_.clear();
            QTimer::singleShot(300, this,
                               [this]() { submitNextVerification(); });
            return;
        }
        if (result.patternIndex == 3) {
            item.adjective = candidate.adjective;
            item.noun = candidate.noun;
            candidateIndex_ = currentCandidates_.size() + 1;
            currentCandidates_.clear();
            QTimer::singleShot(300, this,
                               [this]() { submitNextVerification(); });
            return;
        }
        if (result.patternIndex == 4) {
            // Closed container we did not know about: open by parent id
            // when known, retry the same candidate.
            const InventoryMasterEntry entry = draftEntries_.at(verifyIndex_);
            if (!entry.parentId.isEmpty() &&
                !openedContainerIds_.contains(entry.parentId)) {
                openedContainerIds_.insert(entry.parentId);
                session_->submitCommand(
                    QStringLiteral("open #%1").arg(entry.parentId),
                    CommandSource::Script);
            }
            QTimer::singleShot(900, this,
                               [this]() { submitNextVerification(); });
            return;
        }
    }

    ++candidateIndex_;
    QTimer::singleShot(300, this, [this]() { submitNextVerification(); });
}

void GearDetector::pollHandForItem(int attemptsLeft,
                                   const QString &responseLine) {
    if (!handState_) {
        ++candidateIndex_;
        QTimer::singleShot(300, this, [this]() { submitNextVerification(); });
        return;
    }

    const HandState hands = handState_();
    QString heldText;
    QString heldId;
    if (!hands.rightId.isEmpty()) {
        heldText = hands.rightText;
        heldId = hands.rightId;
    } else if (!hands.leftId.isEmpty()) {
        heldText = hands.leftText;
        heldId = hands.leftId;
    }

    if (heldId.isEmpty()) {
        if (attemptsLeft > 0) {
            const QString line = responseLine;
            QTimer::singleShot(250, this, [this, attemptsLeft, line]() {
                pollHandForItem(attemptsLeft - 1, line);
            });
            return;
        }
        ++candidateIndex_;
        QTimer::singleShot(300, this, [this]() { submitNextVerification(); });
        return;
    }

    GearConfigurationItem &item = draft_.items[verifyIndex_];
    const InventoryMasterEntry entry = draftEntries_.at(verifyIndex_);
    const GearIdentityCandidate candidate =
        currentCandidates_.at(candidateIndex_);

    // Exact id match (master ids are same-session) OR the .lic's
    // held-name validation.
    const bool match =
        heldId == item.existId ||
        heldNameMatchesExpected(heldText, entry.name, currentReference(),
                                responseLine);

    if (match) {
        item.adjective = candidate.adjective;
        item.noun = candidate.noun;
        verifiedReferences_.insert(normalizeGameName(entry.name), candidate);
        candidateIndex_ = currentCandidates_.size() + 1;
        currentCandidates_.clear();
    } else {
        notes_.append(
            QStringLiteral("'%1' fetched '%2' instead of '%3'")
                .arg(currentReference(), heldText, entry.name));
        ++candidateIndex_;
    }

    returnHeldItem(heldId);
}

void GearDetector::returnHeldItem(const QString &existId) {
    // Worn items go back on with WEAR-by-id (a wrong grab came off the
    // body, so it must be re-worn, never stowed). Everything else obeys
    // the iron rule: loose gear returns with STOW — store routing
    // decides the destination, never a prose container reference.
    pendingReturnId_ = existId;
    QList<ResponsePattern> patterns;
    ResponsePattern stored;
    stored.pattern = currentWorn_
        ? QStringLiteral(
              // Lich WEAR_ITEM_SUCCESS_PATTERNS + the .lic's extended
              // sling line.
              "^You (?:put|pull|sling|attach|strap|slide|spin|slip|place"
              "|hang|tug|struggle|squeeze|manage|gently place"
              "|work your way)"
              "|^Fluidly, you sling")
        : QStringLiteral("You (?:put|tuck|place|stow|slide|slip|drop)");
    patterns.append(stored);
    ResponsePattern refused;
    refused.pattern = currentWorn_
        ? QStringLiteral(
              // Lich WEAR_ITEM_FAILURE_PATTERNS.
              "You can't wear|unload|close the fan"
              "|don't seem to be able to move|Wear what|I could not"
              "|What were you")
        : QStringLiteral(
              "What were you referring|free hand|can't|won't fit"
              "|no (?:more )?room");
    patterns.append(refused);

    ResponseTransactionOptions options;
    options.scope = ResponseMatchScope::Line;
    options.timeoutMs = 8000;

    const QString command =
        (currentWorn_ ? QStringLiteral("wear #%1")
                      : QStringLiteral("stow #%1"))
            .arg(existId);
    awaitingStow_ = true;
    QString error;
    transactionId_ = session_->submitCommandResponse(
        command, patterns, options, &error, CommandSource::Script);
    if (transactionId_ <= 0) {
        awaitingStow_ = false;
        notes_.append(QStringLiteral("%1 failed: %2").arg(command, error));
        QTimer::singleShot(500, this, [this]() { submitNextVerification(); });
    }
}

void GearDetector::handleReturnResult(const ResponseTransactionResult &result) {
    awaitingStow_ = false;
    if (result.reason != ResponseReason::Match || result.patternIndex != 0) {
        // restore_item's verdict is the HAND: if the item left the
        // hands, the return worked no matter what the game printed
        // (live: "You work your way into ..." matched no pattern).
        bool confirmedByHand = false;
        if (handState_) {
            const HandState hands = handState_();
            confirmedByHand = hands.rightId != pendingReturnId_ &&
                              hands.leftId != pendingReturnId_;
        }
        if (!confirmedByHand) {
            notes_.append(
                QStringLiteral("return of #%1 did not confirm (%2)")
                    .arg(pendingReturnId_)
                    .arg(static_cast<int>(result.reason)));
        }
    }
    QTimer::singleShot(300, this, [this]() { submitNextVerification(); });
}

void GearDetector::finishVerification() {
    for (const QString &containerId : openedContainerIds_) {
        session_->submitCommand(QStringLiteral("close #%1").arg(containerId),
                               CommandSource::Script);
    }
    openedContainerIds_.clear();
    running_ = false;
    verifying_ = false;
    detectorLog(QStringLiteral("finished: %1 items, %2 belts, notes: %3")
                    .arg(draft_.items.size())
                    .arg(draft_.belts.size())
                    .arg(notes_.join(QStringLiteral(" | "))));
    emit finished(draft_, notes_);
}

} // namespace GrayEngine
