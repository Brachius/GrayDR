#include "characterruntime.h"

#include "headlessconnection.h"
#include "commanddispatcher.h"
#include "commandrouter.h"
#include "configurationservice.h"
#include "enginesession.h"
#include "luaengine.h"
#include "sessionstate.h"
#include "travelsession.h"
#include "userconfigurationservice.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>

#include <utility>

namespace GrayEngine {

CharacterRuntime::CharacterRuntime(QString id, QObject* parent)
    : CharacterRuntime(std::move(id), WorkflowSessionIdentity(), parent) {}

CharacterRuntime::CharacterRuntime(QString id,
                                   WorkflowSessionIdentity workflowSession,
                                   QObject* parent)
    : CharacterRuntime(std::move(id), std::move(workflowSession), nullptr,
                       nullptr, parent) {}

CharacterRuntime::CharacterRuntime(QString id,
                                   WorkflowSessionIdentity workflowSession,
                                   GameDataService* gameDataService,
                                   QObject* parent)
    : CharacterRuntime(std::move(id), std::move(workflowSession),
                       gameDataService, nullptr, parent) {}

CharacterRuntime::CharacterRuntime(QString id,
                                   WorkflowSessionIdentity workflowSession,
                                   GameDataService* gameDataService,
                                   ConfigurationService* configurationService,
                                   QObject* parent)
    : QObject(parent), id_(std::move(id)),
      workflowSession_(std::move(workflowSession)),
      gameDataService_(gameDataService),
      configurationService_(configurationService) {
    connection_ = new HeadlessConnection(this);
    connection_->engineSession()->setAutomaticStartupScripts(
        {QStringLiteral("afk"), QStringLiteral("profit-tracker-service")});
    connection_->lua()->setGameDataService(gameDataService_);
    connection_->lua()->setConfigurationService(
            configurationService_, QStringLiteral("character:%1").arg(id_));
    // Shared helper libraries ship in the package beside the binaries.
    connection_->lua()->setLibraryDirectory(
            QDir(QCoreApplication::applicationDirPath())
                .filePath(QStringLiteral("scripts/lib")));
    // Gear reads and persistent script vars hang off the same
    // engine.yaml document the configuration studio edits.
    if (auto* userConfiguration =
            dynamic_cast<UserConfigurationService*>(configurationService_)) {
        UserConfigurationService* service = userConfiguration;
        const QString characterId = id_;
        connection_->lua()->setGearProvider([service, characterId]() {
            return service->gearConfiguration(characterId);
        });
        connection_->lua()->setMasterTrainProvider(
            [service, characterId]() {
                return service->masterTrainConfiguration(characterId);
            });
        connection_->lua()->setScriptVarsDirectory(
                QFileInfo(service->documentPath()).dir().path(), id_);
        connection_->lua()->setProfitLedgerDirectory(
                QFileInfo(service->documentPath()).dir().path());
    }
    // Typed-input routing reads its three settings through the same
    // per-character configuration scope on every Manual submission, so
    // Configuration Studio edits apply on the next keystroke.
    ConfigurationService* configuration = configurationService_;
    const QString scope = QStringLiteral("character:%1").arg(id_);
    if (configuration != nullptr) {
        connection_->engineSession()->setInputRoutingConfigReader(
            [configuration, scope](const QString& fieldId) {
                const ConfigurationLookupResult result =
                    configuration->lookup(scope, fieldId);
                return result.ok() ? result.value.toString() : QString();
            });
        // Traveler facts re-read per trip. Common facts have dedicated
        // character settings; traveler.facts remains the extension point for
        // uncommon pack-defined conditions. Discovered ranks win below.
        HeadlessConnection* connection = connection_;
        connection_->setTravelerFactsProvider(
            [configuration, scope, connection]() {
            QHash<QString, QString> facts;
            const ConfigurationLookupResult result = configuration->lookup(
                scope, QStringLiteral("traveler.facts"));
            if (result.ok()) {
                const QStringList pairs =
                    result.value.toString().split(QLatin1Char(';'),
                                                  QString::SkipEmptyParts);
                for (const QString& pair : pairs) {
                    const int equals = pair.indexOf(QLatin1Char('='));
                    if (equals <= 0)
                        continue;
                    const QString key = pair.left(equals).trimmed();
                    const QString value = pair.mid(equals + 1).trimmed();
                    if (!key.isEmpty() && !value.isEmpty())
                        facts.insert(key, value);
                }
            }
            const auto addSetting = [configuration, &facts, &scope](
                    const QString &field, const QString &fact) {
                const ConfigurationLookupResult value =
                    configuration->lookup(scope, field);
                const QString text = value.ok()
                    ? value.value.toString().trimmed() : QString();
                if (!text.isEmpty()) facts.insert(fact, text);
            };
            addSetting(QStringLiteral("traveler.citizenship"),
                       QStringLiteral("citizenship"));
            addSetting(QStringLiteral("traveler.typeahead"),
                       QStringLiteral("typeahead"));
            addSetting(QStringLiteral("character.subscription_tier"),
                       QStringLiteral("account"));
            return TravelSession::travelerFactsFromState(
                *connection->state(), std::move(facts));
        });
    }
}

QString CharacterRuntime::id() const {
    return id_;
}

WorkflowSessionIdentity CharacterRuntime::workflowSessionIdentity() const {
    return workflowSession_;
}

GameDataService* CharacterRuntime::gameDataService() const {
    return gameDataService_;
}

ConfigurationService* CharacterRuntime::configurationService() const {
    return configurationService_;
}

SessionState* CharacterRuntime::state() {
    return connection_->state();
}

EngineSession* CharacterRuntime::session() {
    return connection_->engineSession();
}

CommandRouter* CharacterRuntime::router() {
    return connection_->router();
}

LuaEngine* CharacterRuntime::lua() {
    return connection_->lua();
}

CommandDispatcher* CharacterRuntime::dispatcher() {
    return connection_->dispatcher();
}

HeadlessConnection* CharacterRuntime::connection() {
    return connection_;
}

} // namespace GrayEngine
