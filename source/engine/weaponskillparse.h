#ifndef GRAYENGINE_WEAPONSKILLPARSE_H
#define GRAYENGINE_WEAPONSKILLPARSE_H

#include <QString>
#include <QStringList>

namespace GrayEngine {

// Extracts canonical weapon_training skill keys from an appraisal's
// "trains the X [and Y] skill(s)." line. The canonical keys are the
// fixed Lich-convention list the user runs on every character
// (2026-08-29); the game's appraisals still speak in retired skill
// names ("large edged") and mix singulars and plurals — the captured
// appraisals in the 2026-08-29 chat are the spec. Unrecognized skill
// text yields nothing rather than a guess.
QStringList canonicalWeaponSkills(const QString &trainsLine);

} // namespace GrayEngine

#endif
