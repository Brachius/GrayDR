#include "weaponskillparse.h"

#include <QRegularExpression>

namespace GrayEngine {

namespace {

// Appraisal skill text -> the canonical weapon_training key. The left
// side is whatever the game's "trains the ..." line says, retired
// names and plural drift included.
struct SkillAlias {
    const char *appraisal;
    const char *canonical;
};
const SkillAlias kSkillAliases[] = {
    {"large edged", "Large Edged"},
    {"heavy edged", "Large Edged"},
    {"two-handed edged", "Twohanded Edged"},
    {"twohanded edged", "Twohanded Edged"},
    {"large blunt", "Large Blunt"},
    {"heavy blunt", "Large Blunt"},
    {"two-handed blunt", "Twohanded Blunt"},
    {"twohanded blunt", "Twohanded Blunt"},
    {"small edged", "Small Edged"},
    {"light edged", "Small Edged"},
    {"small blunt", "Small Blunt"},
    {"light blunt", "Small Blunt"},
    {"heavy thrown", "Heavy Thrown"},
    {"light thrown", "Light Thrown"},
    {"crossbow", "Crossbow"},
    {"crossbows", "Crossbow"},
    {"bow", "Bow"},
    {"bows", "Bow"},
    {"sling", "Slings"},
    {"slings", "Slings"},
    {"stave", "Staves"},
    {"staves", "Staves"},
    {"staff", "Staves"},
    {"polearm", "Polearms"},
    {"polearms", "Polearms"},
    {"pike", "Polearms"},
    {"brawling", "Brawling"},
};

QString canonicalSkill(const QString &raw) {
    const QString text = raw.trimmed().toLower();
    for (const SkillAlias &alias : kSkillAliases) {
        if (text == QLatin1String(alias.appraisal))
            return QLatin1String(alias.canonical);
    }
    return {};
}

} // namespace

QStringList canonicalWeaponSkills(const QString &trainsLine) {
    // "... trains the heavy thrown and heavy blunt skills."
    // "... trains the large edged skill."
    static const QRegularExpression trains(
        QStringLiteral("trains the (.+?) skills?\\."),
        QRegularExpression::CaseInsensitiveOption);
    const QRegularExpressionMatch match = trains.match(trainsLine);
    if (!match.hasMatch()) return {};
    QStringList skills;
    const QStringList parts =
        match.captured(1).split(QStringLiteral(" and "));
    for (const QString &part : parts) {
        const QString canonical = canonicalSkill(part);
        if (!canonical.isEmpty() && !skills.contains(canonical))
            skills.append(canonical);
    }
    return skills;
}

} // namespace GrayEngine
