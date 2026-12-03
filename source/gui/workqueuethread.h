#ifndef WORKQUEUETHREAD_H
#define WORKQUEUETHREAD_H

#include <QThread>
#include "concurrentqueue.h"

template <typename T>
class WorkQueueThread : public QThread {
public:
    WorkQueueThread(QObject *parent = nullptr) : QThread(parent) {}
    
    ~WorkQueueThread() {
        stop();
        if(!this->wait(1000)) {
            qWarning("Thread deadlock detected, terminating thread.");
            this->terminate();
            this->wait();
        }        
    }

    void stop() {
        this->requestInterruption();
        dataQueue.stop();
    }
    
    void addData(const T& data) {
        dataQueue.push(data);
    }

protected:
    virtual void run() {
        while (!this->isInterruptionRequested()) {
            T localData;
            if (dataQueue.waitAndPop(localData)) {
                QList<T> batch;
                batch.append(localData);
                dataQueue.drainTo(batch);
                onProcessBatch(batch);
            } else {
                break;
            }
        }
    }

    virtual void onProcess(const T& data) = 0;

    // Bursts arrive as one batch; the default preserves the historical
    // one-at-a-time behavior. Override to coalesce a burst's output.
    virtual void onProcessBatch(const QList<T>& batch) {
        for (const T& data : batch) onProcess(data);
    }
private:
    ConcurrentQueue<T> dataQueue;


};

#endif // WORKQUEUETHREAD_H
