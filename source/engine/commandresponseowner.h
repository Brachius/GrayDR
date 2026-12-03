#ifndef GRAYDR_ENGINE_COMMANDRESPONSEOWNER_H
#define GRAYDR_ENGINE_COMMANDRESPONSEOWNER_H

#include "commandrouter.h"
#include "responsejournal.h"

#include <QList>
#include <QString>

namespace GrayEngine {

// Frontend-neutral ownership boundary for dispatch-bound command responses.
// Script runtimes can submit and consume transactions without seeing the
// concrete EngineSession, parser, socket, or GUI objects.
class CommandResponseOwner {
public:
    virtual ~CommandResponseOwner() = default;

    virtual qint64 submitCommandResponse(
        QString text, QList<ResponsePattern> patterns,
        ResponseTransactionOptions options, QString* error = nullptr,
        CommandSource source = CommandSource::Manual) = 0;
    virtual qint64 submitCommandResponseIntent(
        CommandIntent intent, QList<ResponsePattern> patterns,
        ResponseTransactionOptions options, QString* error = nullptr) = 0;
    virtual bool takeResponseTransactionResult(
        qint64 transactionId, ResponseTransactionResult* result) = 0;
    virtual bool cancelResponseTransaction(qint64 transactionId) = 0;
    // True once the transaction's command has gone out to the game (or the
    // transaction is no longer pending). Cancelling a transaction that is
    // still queued deletes its command unsent.
    virtual bool responseTransactionDispatched(qint64 transactionId) {
        Q_UNUSED(transactionId);
        return true;
    }
};

} // namespace GrayEngine

#endif // GRAYDR_ENGINE_COMMANDRESPONSEOWNER_H
