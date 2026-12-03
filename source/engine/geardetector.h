#ifndef GRAYENGINE_GEARDETECTOR_H
#define GRAYENGINE_GEARDETECTOR_H

#include "gearconfiguration.h"
#include "responsejournal.h"

#include <QHash>
#include <QObject>
#include <QSet>
#include <QStringList>

#include <atomic>
#include <functional>
#include <utility>

namespace GrayEngine {

class EngineSession;

// One-click gear discovery, a faithful port of the proven
// custom/inventory-spreadsheet.lic method:
//   1. `inv list full` is the MASTER: every item's exist id, worn
//      state (link cmd "remove #id"), and parent container by
//      indentation depth (parse_master).
//   2. Category sweeps (`inv <cat> full`) contribute TAGS only, joined
//      to the master strictly by id intersection (scan_categories).
//      Ammo ids are excluded outright; vault-storage contents (the
//      eddy) are excluded by container path.
//   3. Parser identities (one adjective + one noun, ALWAYS — never
//      prose) are discovered vault-style: candidates ranked
//      possessive/hyphen/plain, proven by GET, verified against the
//      item actually in hand, returned with STOW (store routing puts
//      loose gear where it belongs). Worn items are never probed;
//      belt-tied tools verify via the "You should untie" refusal.
class GearDetector : public QObject {
    Q_OBJECT

public:
    explicit GearDetector(EngineSession *session, QObject *parent = nullptr);

    bool start(QString *error);
    // Cross-thread entry point: the detector lives on its session's
    // thread (its session calls are direct only there); callers on
    // other threads queue this and listen for failed() instead of the
    // synchronous error. isRunning() is the one cross-thread read.
    Q_INVOKABLE void startAsync();
    bool isRunning() const { return running_.load(); }

    void setExclusions(QStringList storageContainerNouns,
                       QStringList ammoNouns) {
        storageContainerNouns_ = std::move(storageContainerNouns);
        ammoNouns_ = std::move(ammoNouns);
    }

    // Second-tier tool authority (user-settled 2026-08-31): an item the
    // unreliable `inv tools full` sweep missed is a tool only when
    // `inv crafting full` lists it AND its noun is on this list — the
    // list separates tools from the materials that sweep also shows.
    void setCraftingToolNouns(QStringList nouns) {
        craftingToolNouns_ = std::move(nouns);
    }

    struct HandState {
        QString rightText;
        QString rightId;
        QString leftText;
        QString leftId;
    };
    void setHandStateProvider(std::function<HandState()> provider) {
        handState_ = std::move(provider);
    }

    // Diagnostics can stop after the draft build: master + sweeps + the
    // id joins run for real, but no GET/stow probing touches the game.
    void setVerificationEnabled(bool enabled) { verifyEnabled_ = enabled; }

signals:
    void finished(GrayEngine::GearConfiguration configuration,
                  QStringList notes);
    void failed(QString error);
    void progress(QString message);

private slots:
    void onTransactionFinished(qint64 transactionId);

private:
    struct Step {
        QString command;
        QString pattern;
        QString tag; // "master" or the category tag
        int timeoutMs;
        int postDelayMs;
    };

    void submitNextStep();
    void handleStep(const ResponseTransactionResult &result);
    void buildDraftFromMaster();
    void beginVerification();
    void submitNextVerification();
    void handleGetResult(const ResponseTransactionResult &result);
    void pollHandForItem(int attemptsLeft, const QString &responseLine);
    void returnHeldItem(const QString &existId);
    void handleReturnResult(const ResponseTransactionResult &result);
    bool openClosedAncestors(const InventoryMasterEntry &entry);
    void finishVerification();
    QString currentReference() const;

    EngineSession *session_ = nullptr;
    std::atomic<bool> running_{false};
    bool verifying_ = false;
    bool verifyEnabled_ = true;
    int stepIndex_ = -1;
    int verifyIndex_ = -1;
    int candidateIndex_ = 0;
    QList<GearIdentityCandidate> currentCandidates_;
    qint64 transactionId_ = 0;
    bool awaitingStow_ = false;
    // Worn items verify with REMOVE-by-phrase and restore with WEAR-by-id
    // (inventory-spreadsheet acquire_item/restore_item); everything else
    // uses GET and STOW.
    bool currentWorn_ = false;
    QString pendingReturnId_;
    QList<Step> steps_;
    QList<InventoryMasterEntry> master_;
    QHash<QString, QSet<QString>> tagIds_; // tag -> exist ids
    GearConfiguration draft_;
    QList<InventoryMasterEntry> draftEntries_; // parallel to draft_.items
    QStringList notes_;
    QStringList storageContainerNouns_;
    QStringList ammoNouns_;
    QStringList craftingToolNouns_;
    std::function<HandState()> handState_;
    QSet<QString> openedContainerIds_;
    QHash<QString, InventoryMasterEntry> masterById_;
    // Verified reference cache (successful_vault_references):
    // normalized item name -> proven candidate, tried first for
    // same-name duplicates.
    QHash<QString, GearIdentityCandidate> verifiedReferences_;
};

} // namespace GrayEngine

#endif
