#ifndef LUACONFIGURATIONVALIDATOR_H
#define LUACONFIGURATIONVALIDATOR_H

#include "configurationstudio.h"
#include "../engine/configurationservice.h"

#include <QList>
#include <QString>

namespace GrayEngine { class TravelGraph; }

// The Configuration Studio's Save check, backed by the Lua configuration
// checks (scripts/lib/95-validation.lua, the same code `.validate` runs):
// the pending document is written to a temporary engine.yaml, a throwaway
// Lua engine reads it through the normal settings door (same schema, same
// libraries, the shared map), and every finding comes back as one line.
// File-based only: no session, nothing sent to the game. Built here, not
// in the Studio, because the lean studio test harness does not link Lua.
ConfigurationStudio::SaveValidator makeLuaConfigurationValidator(
        QList<GrayEngine::ConfigurationFieldSchema> fields,
        QString libraryDirectory, const GrayEngine::TravelGraph* graph);

#endif // LUACONFIGURATIONVALIDATOR_H
