#ifndef CONCURRENT_QUEUE_H
#define CONCURRENT_QUEUE_H

#include <QQueue>
#include <QMutex>
#include <QMutexLocker>
#include <QWaitCondition>

template <typename T>
class ConcurrentQueue {
public:
    ConcurrentQueue() = default;
    ~ConcurrentQueue() = default;

    bool empty() const {
        QMutexLocker lock(&mutex);
        return queue.isEmpty();
    }

    void push(T const& data) {
        mutex.lock();
        const auto wasEmpty = queue.isEmpty();
        queue.enqueue(data);
        mutex.unlock();
        // signal if the data was added to the empty queue
        if (wasEmpty) {
            queueCondition.wakeOne();
        }
    }

    bool waitAndPop(T& data) {
        QMutexLocker lock(&mutex);
        while(queue.isEmpty()) {
            queueCondition.wait(&mutex);
            if (shouldStop) return false;
        }
        data = queue.dequeue();
        return true;
    }

    // Non-blocking: drain whatever is queued right now (possibly nothing).
    // Lets a worker process bursts as one batch instead of one wake-up,
    // one cross-thread delivery, and one relayout per item.
    void drainTo(QList<T>& out) {
        QMutexLocker lock(&mutex);
        while(!queue.isEmpty()) {
            out.append(queue.dequeue());
        }
    }

    void stop() {
        mutex.lock();
        shouldStop = true;
        mutex.unlock();
        queueCondition.wakeOne();
    }
    
private:
    mutable QMutex mutex;
    QWaitCondition queueCondition;
    QQueue<T> queue;
    bool shouldStop = false;
};

#endif // CONCURRENT_QUEUE_H
