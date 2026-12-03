#include "luaconfigurationvalidator.h"

#include "../engine/commandrouter.h"
#include "../engine/luaengine.h"
#include "../engine/sessionstate.h"
#include "../engine/userconfigurationservice.h"
#include "../engine/useryamladapter.h"

#include <QFile>
#include <QObject>
#include <QStringList>
#include <QTemporaryDir>

#include <utility>

ConfigurationStudio::SaveValidator makeLuaConfigurationValidator(
        QList<GrayEngine::ConfigurationFieldSchema> fields,
        QString libraryDirectory, const GrayEngine::TravelGraph* graph) {
    return [fields, libraryDirectory, graph](
               const QJsonObject& document,
               const QString& characterId) -> QStringList {
        const GrayEngine::UserYamlEmitResult emitted =
            GrayEngine::UserYamlAdapter::emitYaml(document);
        // A check that cannot run is a WARNING, never a problem: it says
        // nothing about the settings and must not block a save (Brachius
        // 2026-09-28, standalone Studio launched from the build tree with
        // no game data).
        const QString cannot = QStringLiteral("warning: ");
        if (!emitted.ok) {
            return {cannot + QObject::tr("The configuration could not be checked: "
                                "it does not turn back into YAML (%1).")
                        .arg(emitted.diagnostic.message)};
        }
        QTemporaryDir temporary;
        if (!temporary.isValid()) {
            return {cannot + QObject::tr("The configuration could not be checked: "
                                "no temporary folder.")};
        }
        const QString path = temporary.filePath(QStringLiteral("engine.yaml"));
        {
            QFile file(path);
            if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)
                    || file.write(emitted.yaml) != emitted.yaml.size()) {
                return {cannot + QObject::tr("The configuration could not be checked: "
                                    "the preview file could not be written.")};
            }
        }
        GrayEngine::UserConfigurationService service(path, fields);
        const GrayEngine::ConfigurationReloadResult loaded = service.reload();
        if (!loaded.loaded) {
            return {cannot + QObject::tr("The configuration could not be checked: %1")
                        .arg(loaded.error)};
        }

        GrayEngine::CommandRouter router;
        GrayEngine::SessionState state;
        GrayEngine::LuaEngine engine(&router, &state);
        engine.setLibraryDirectory(libraryDirectory);
        engine.setConfigurationService(
            &service, QStringLiteral("character:") + characterId);
        GrayEngine::UserConfigurationService* servicePointer = &service;
        engine.setGearProvider([servicePointer, characterId]() {
            return servicePointer->gearConfiguration(characterId);
        });
        engine.setMasterTrainProvider([servicePointer, characterId]() {
            return servicePointer->masterTrainConfiguration(characterId);
        });
        if (graph) engine.setTravelGraph(graph);

        // Libraries print their own notices through dr.log (the spell
        // registry names the file it read); only the findings are kept.
        QStringList lines;
        const QString marker = QStringLiteral("CONFIG|");
        QObject::connect(&engine, &GrayEngine::LuaEngine::scriptOutput,
                         [&lines, marker](const QString& text) {
            if (text.startsWith(marker)) lines.append(text.mid(marker.size()));
        });
        QString error;
        const bool ran = engine.run(QStringLiteral(
            "local findings = dr.validation.run()\n"
            "for _, finding in ipairs(findings) do\n"
            "  dr.log('CONFIG|' .. dr.validation.format(finding))\n"
            "end\n"), &error);
        if (!ran) {
            lines.prepend(cannot + QObject::tr("The configuration check itself failed: %1")
                              .arg(error));
        }
        return lines;
    };
}
