#ifndef GRAYENGINE_SPELLPACKFORMAT_H
#define GRAYENGINE_SPELLPACKFORMAT_H

namespace GrayEngine {
namespace SpellPackFormat {

// 3 (2026-08-18): recipes table added — crafting recipes moved out of a
// per-script Lua data file into the shared pack (startup time + RAM).
static const int SchemaVersion = 3;
static const int ApplicationId = 0x47524450; // "GRDP"

} // namespace SpellPackFormat
} // namespace GrayEngine

#endif // GRAYENGINE_SPELLPACKFORMAT_H
