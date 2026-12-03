#include "commanddispatcher.h"

#include "commandrouter.h"

#include <QTimer>

namespace GrayEngine {

CommandDispatcher::CommandDispatcher(CommandRouter* router, QObject* parent)
    : QObject(parent), router_(router) {
    if (router_ != nullptr) {
        connect(router_, &CommandRouter::dispatchAvailable,
                this, &CommandDispatcher::dispatchReady);
    }
}

bool CommandDispatcher::dispatchOne() {
    if (ingressBatchDepth_ > 0 || router_ == nullptr || !router_->canDispatch()) {
        return false;
    }

    const QueuedCommand command = router_->takeReady();
    emit commandDispatched(command.id, command.text,
                           static_cast<int>(command.source), command.owner);
    emit commandReady(command.text, static_cast<int>(command.source));
    return true;
}

void CommandDispatcher::dispatchReady() {
    // EngineSession evaluates response transactions synchronously from the
    // commandDispatched signal, and that evaluation asks us to dispatch again.
    // Never recurse here: nested dispatch used to send the queue in FIFO order
    // but publish/write it while the stack unwound in LIFO order.
    if (dispatchInProgress_) {
        dispatchRequested_ = true;
        return;
    }
    dispatchInProgress_ = true;
    dispatchRequested_ = false;

    // Preserve the historical one-command wakeup unless the command explicitly
    // belongs to a bounded pipeline. A travel pipeline may drain successive
    // pipeline members, but it must not pull an unrelated immediate command
    // across the same response boundary.
    bool first = true;
    while (router_ != nullptr && router_->hasPending()) {
        const QList<QueuedCommand> pending = router_->pendingCommands();
        if (pending.isEmpty()
                || (!first && !pending.first().allowPipelinedDispatch)) {
            break;
        }
        if (!dispatchOne())
            break;
        first = false;
    }

    dispatchInProgress_ = false;
    if (dispatchRequested_ && ingressBatchDepth_ == 0
            && router_ != nullptr && router_->hasPending()) {
        dispatchRequested_ = false;
        QTimer::singleShot(0, this, &CommandDispatcher::dispatchReady);
    }
}

void CommandDispatcher::onCommandQueued(QString, int) {
    dispatchReady();
}

void CommandDispatcher::beginIngressBatch() {
    ++ingressBatchDepth_;
}

void CommandDispatcher::endIngressBatch() {
    if (ingressBatchDepth_ <= 0)
        return;
    --ingressBatchDepth_;
    if (ingressBatchDepth_ == 0)
        dispatchReady();
}

bool CommandDispatcher::ingressBatchActive() const {
    return ingressBatchDepth_ > 0;
}

} // namespace GrayEngine
