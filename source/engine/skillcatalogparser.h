#ifndef GRAYDR_ENGINE_SKILLCATALOGPARSER_H
#define GRAYDR_ENGINE_SKILLCATALOGPARSER_H

#include <QList>
#include <QString>

#include "domainstate.h"

namespace GrayEngine {

constexpr int MaximumSkillCatalogLineUtf8Bytes = 32768;

class SkillCatalogParser final {
public:
    static bool isCatalogCommand(const QString& command);
    static QList<SkillRecord> parseLine(QString line);
};

} // namespace GrayEngine

#endif // GRAYDR_ENGINE_SKILLCATALOGPARSER_H
