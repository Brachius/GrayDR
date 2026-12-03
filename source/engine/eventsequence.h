#ifndef GRAYDR_ENGINE_EVENTSEQUENCE_H
#define GRAYDR_ENGINE_EVENTSEQUENCE_H

#include <QtGlobal>

namespace GrayEngine {

class EventSequence {
public:
    qint64 next();
    qint64 current() const;

private:
    qint64 current_ = 0;
};

} // namespace GrayEngine

#endif // GRAYDR_ENGINE_EVENTSEQUENCE_H
