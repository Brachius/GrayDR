#ifndef GRAYDR_ENGINE_QTRUNTIMESAFETY_H
#define GRAYDR_ENGINE_QTRUNTIMESAFETY_H

#include <QByteArray>
#include <QtGlobal>

namespace GrayEngine {

inline void configureQtRuntimeSafety() {
    // Qt 5.12.12's release regex JIT intermittently corrupts concurrent parser
    // workers under burst load. Script matching uses the native PCRE2 service,
    // so disabling Qt's separate JIT is a parser-safety policy, not a loss of
    // the engine's native regex acceleration.
    qputenv("QT_ENABLE_REGEXP_JIT", QByteArrayLiteral("0"));
}

} // namespace GrayEngine

#endif // GRAYDR_ENGINE_QTRUNTIMESAFETY_H
