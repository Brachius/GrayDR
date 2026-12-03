#ifndef GRAYDR_ENGINE_SKILLSTATEPARSER_H
#define GRAYDR_ENGINE_SKILLSTATEPARSER_H

#include <QString>

#include "domainstate.h"

namespace GrayEngine {

struct SkillParseResult {
    bool valid = false;
    SkillRecord record;
    QString error;
};

class SkillStateParser final {
public:
    static SkillParseResult parse(const QString& name, const QString& value,
                                  bool brief);
    static QString mindstateName(int mindstate);
    static bool isValidRecord(const SkillRecord& record);
};

} // namespace GrayEngine

#endif // GRAYDR_ENGINE_SKILLSTATEPARSER_H
