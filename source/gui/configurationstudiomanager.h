#ifndef CONFIGURATIONSTUDIOMANAGER_H
#define CONFIGURATIONSTUDIOMANAGER_H

#include "../engine/configurationservice.h"
#include "configurationstudio.h"

#include <QObject>
#include <QPointer>

#include <functional>
#include <utility>

class ConfigurationStudioPage;

namespace GrayEngine {
class UserConfigurationService;
class EngineSession;
}

class ConfigurationStudioManager : public QObject {
    Q_OBJECT

public:
    explicit ConfigurationStudioManager(QObject *parent = nullptr);
    ConfigurationStudioManager(
            QString path,
            QList<GrayEngine::ConfigurationFieldSchema> fields,
            QObject *parent = nullptr);
    ~ConfigurationStudioManager() override;

    ConfigurationStudio *open(const QString &characterId);
    ConfigurationStudio *openCharacter(const QString &characterId) {
        return open(characterId);
    }

    GrayEngine::UserConfigurationService *service() const { return service_; }
    void setEngineSession(GrayEngine::EngineSession *session) {
        engineSession_ = session;
    }
    void setWeaponAppraiser(ConfigurationStudio::WeaponAppraiser appraiser) {
        weaponAppraiser_ = std::move(appraiser);
    }
    // The Save check's validator (the Lua configuration checks); the app
    // supplies it because the lean studio test harness does not link Lua.
    void setSaveValidator(ConfigurationStudio::SaveValidator validator) {
        saveValidator_ = std::move(validator);
        if (studio_) studio_->setSaveValidator(saveValidator_);
    }
    void setObservedGuild(QString character, QString guild) {
        observedGuildCharacter_ = std::move(character);
        observedGuild_ = std::move(guild);
    }
    using GearPageBuilder = std::function<ConfigurationStudioPage *(
        GrayEngine::UserConfigurationService *, const QString &,
        GrayEngine::EngineSession *)>;
    void setGearPageBuilder(GearPageBuilder builder) {
        gearPageBuilder_ = std::move(builder);
    }
    using MasterTrainPageBuilder = std::function<ConfigurationStudioPage *(
        GrayEngine::UserConfigurationService *, const QString &)>;
    void setMasterTrainPageBuilder(MasterTrainPageBuilder builder) {
        masterTrainPageBuilder_ = std::move(builder);
    }
    GrayEngine::ConfigurationReloadResult startupResult() const {
        return startupResult_;
    }

signals:
    void configurationChanged();

private:
    GrayEngine::UserConfigurationService *service_ = nullptr;
    GrayEngine::EngineSession *engineSession_ = nullptr;
    ConfigurationStudio::WeaponAppraiser weaponAppraiser_;
    ConfigurationStudio::SaveValidator saveValidator_;
    QString observedGuildCharacter_;
    QString observedGuild_;
    GearPageBuilder gearPageBuilder_;
    MasterTrainPageBuilder masterTrainPageBuilder_;
    GrayEngine::ConfigurationReloadResult startupResult_;
    QPointer<ConfigurationStudio> studio_;
};

#endif
