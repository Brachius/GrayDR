#include "skillstateparser.h"

#include <QRegularExpression>
#include <QStringList>

namespace {

const QStringList& mindstates() {
    static const QStringList values = {
        QStringLiteral("clear"), QStringLiteral("dabbling"),
        QStringLiteral("perusing"), QStringLiteral("learning"),
        QStringLiteral("thoughtful"), QStringLiteral("thinking"),
        QStringLiteral("considering"), QStringLiteral("pondering"),
        QStringLiteral("ruminating"), QStringLiteral("concentrating"),
        QStringLiteral("attentive"), QStringLiteral("deliberative"),
        QStringLiteral("interested"), QStringLiteral("examining"),
        QStringLiteral("understanding"), QStringLiteral("absorbing"),
        QStringLiteral("intrigued"), QStringLiteral("scrutinizing"),
        QStringLiteral("analyzing"), QStringLiteral("studious"),
        QStringLiteral("focused"), QStringLiteral("very focused"),
        QStringLiteral("engaged"), QStringLiteral("very engaged"),
        QStringLiteral("cogitating"), QStringLiteral("fascinated"),
        QStringLiteral("captivated"), QStringLiteral("engrossed"),
        QStringLiteral("riveted"), QStringLiteral("very riveted"),
        QStringLiteral("rapt"), QStringLiteral("very rapt"),
        QStringLiteral("enthralled"), QStringLiteral("nearly locked"),
        QStringLiteral("mind lock")
    };
    return values;
}

bool validName(const QString& name) {
    const QByteArray encoded = name.toUtf8();
    if (encoded.isEmpty() || encoded.size() > GrayEngine::MaximumSkillNameUtf8Bytes)
        return false;
    if (name.trimmed() != name || name.contains(QChar::Null))
        return false;
    for (const QChar character : name) {
        if (character.category() == QChar::Other_Control)
            return false;
    }
    return true;
}

GrayEngine::SkillParseResult failure(const QString& error) {
    GrayEngine::SkillParseResult result;
    result.error = error;
    return result;
}

} // namespace

namespace GrayEngine {

SkillParseResult SkillStateParser::parse(const QString& name,
                                         const QString& value, bool brief) {
    const QByteArray encodedName = name.toUtf8();
    if (encodedName.isEmpty())
        return failure(QStringLiteral("invalid_name"));
    if (encodedName.size() > MaximumSkillNameUtf8Bytes)
        return failure(QStringLiteral("name_too_long"));
    if (!validName(name))
        return failure(QStringLiteral("invalid_name"));

    const QByteArray encodedValue = value.toUtf8();
    if (encodedValue.size() > MaximumSkillValueUtf8Bytes)
        return failure(QStringLiteral("value_too_long"));
    if (value.contains(QChar::Null))
        return failure(QStringLiteral("invalid_format"));

    static const QRegularExpression fullExpression(QStringLiteral(
        "^\\s*(?:[^:\\r\\n]{1,128}:\\s*)?(\\d{1,6})\\s+(\\d{1,3})\\s*%\\s+(.+?)\\s*$"));
    static const QRegularExpression briefExpression(QStringLiteral(
        "^\\s*(?:[^:\\r\\n]{1,128}:\\s*)?(\\d{1,6})\\s+(\\d{1,3})\\s*%\\s+\\[(\\d{1,2})\\s*/\\s*34\\]\\s*$"));
    const QRegularExpressionMatch match =
        (brief ? briefExpression : fullExpression).match(value);
    if (!match.hasMatch())
        return failure(QStringLiteral("invalid_format"));

    bool rankOk = false;
    bool percentOk = false;
    const int rank = match.captured(1).toInt(&rankOk);
    const int percent = match.captured(2).toInt(&percentOk);
    if (!rankOk || rank < 0 || rank > MaximumSkillRank)
        return failure(QStringLiteral("invalid_rank"));
    if (!percentOk || percent < 0 || percent > 100)
        return failure(QStringLiteral("invalid_percent"));

    int mindstate = -1;
    if (brief) {
        bool mindstateOk = false;
        mindstate = match.captured(3).toInt(&mindstateOk);
        if (!mindstateOk || mindstate < 0 || mindstate >= mindstates().size())
            return failure(QStringLiteral("invalid_mindstate"));
    } else {
        mindstate = mindstates().indexOf(match.captured(3).trimmed().toCaseFolded());
        if (mindstate < 0)
            return failure(QStringLiteral("invalid_mindstate"));
    }

    SkillParseResult result;
    result.valid = true;
    result.record.name = name;
    result.record.rank = rank;
    result.record.percent = percent;
    // DragonRealms no longer supplies meaningful learning state for a
    // capped skill. Treat it as permanently mind locked so consumers can
    // compare every skill without special-casing an absent/clear value.
    result.record.mindstate = normalizedSkillMindstate(rank, mindstate);
    return result;
}

QString SkillStateParser::mindstateName(int mindstate) {
    return mindstate >= 0 && mindstate < mindstates().size()
        ? mindstates().at(mindstate) : QString();
}

bool SkillStateParser::isValidRecord(const SkillRecord& record) {
    return validName(record.name)
        && record.rank >= 0 && record.rank <= MaximumSkillRank
        && record.percent >= 0 && record.percent <= 100
        && record.mindstate >= 0 && record.mindstate < mindstates().size();
}

} // namespace GrayEngine
