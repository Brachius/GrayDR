#include "eventsequence.h"

namespace GrayEngine {

qint64 EventSequence::next() {
    return ++current_;
}

qint64 EventSequence::current() const {
    return current_;
}

} // namespace GrayEngine
