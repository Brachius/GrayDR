#ifndef GRAYDR_ENGINE_COMMANDDISPATCHER_H
#define GRAYDR_ENGINE_COMMANDDISPATCHER_H

#include <QObject>
#include <QString>

namespace GrayEngine {

class CommandRouter;

class CommandDispatcher : public QObject {
    Q_OBJECT

public:
    explicit CommandDispatcher(CommandRouter* router, QObject* parent = nullptr);

    bool dispatchOne();
    void beginIngressBatch();
    void endIngressBatch();
    bool ingressBatchActive() const;

public slots:
    void dispatchReady();
    void onCommandQueued(QString text, int source);

signals:
    void commandReady(QString text, int source);
    void commandDispatched(qint64 commandId, QString text, int source, QString owner);

private:
    CommandRouter* router_ = nullptr;
    int ingressBatchDepth_ = 0;
    bool dispatchInProgress_ = false;
    bool dispatchRequested_ = false;
};

} // namespace GrayEngine

#endif // GRAYDR_ENGINE_COMMANDDISPATCHER_H
