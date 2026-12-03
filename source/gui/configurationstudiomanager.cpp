#include "configurationstudiomanager.h"

#include "clientsettings.h"
#include "configurationstudio.h"
#include "configurationstudiopage.h"
#include "observedguildstore.h"
#include "../engine/userconfigurationschema.h"
#include "../engine/userconfigurationservice.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QDebug>

#include <utility>

namespace {
QString sharedEngineYamlPath() {
    const QString shared = QDir(ClientSettings::settingsDirectory())
            .filePath(QStringLiteral("engine.yaml"));
    const QString packaged = QDir(QCoreApplication::applicationDirPath())
            .filePath(QStringLiteral("engine.yaml"));
    if (!QFileInfo::exists(shared) && QFileInfo::exists(packaged))
        QFile::copy(packaged, shared);
    return shared;
}

QList<GrayEngine::ConfigurationFieldSchema> packagedConfigurationSchema() {
    const QDir application(QCoreApplication::applicationDirPath());
    const QString path = application
            .filePath(QStringLiteral("scripts/configuration-studio.yaml"));
    const QString scripts = application.filePath(QStringLiteral("scripts"));
    QString error;
    const auto fields = GrayEngine::userConfigurationSchema(path, scripts,
                                                             &error);
    if (!error.isEmpty())
        qWarning() << "Ignoring invalid Configuration Studio metadata:" << error;
    return fields;
}
}

ConfigurationStudioManager::ConfigurationStudioManager(QObject *parent)
    : ConfigurationStudioManager(
          sharedEngineYamlPath(),
          packagedConfigurationSchema(), parent) {}

ConfigurationStudioManager::ConfigurationStudioManager(
        QString path,
        QList<GrayEngine::ConfigurationFieldSchema> fields,
        QObject *parent)
    : QObject(parent),
      service_(new GrayEngine::UserConfigurationService(
          std::move(path), std::move(fields))) {
    startupResult_ = service_->reload();
}

ConfigurationStudioManager::~ConfigurationStudioManager() {
    if (studio_) delete studio_;
    delete service_;
}

ConfigurationStudio *ConfigurationStudioManager::open(
        const QString &characterId) {
    const QString id = characterId.trimmed();
    if (id.isEmpty()) return nullptr;
    if (!studio_) {
        studio_ = new ConfigurationStudio(service_, id);
        // The section auto-fill buttons (Gear Sets, Crafting) copy from
        // the last saved gear configuration.
        auto *gearService = service_;
        studio_->setGearProvider([gearService](const QString &selected) {
            return gearService->gearConfiguration(selected);
        });
        // The detector needs the full engine session, which the lean
        // studio test harnesses must not link: the app (mainwindow)
        // supplies the appraiser; standalone launches leave it unset
        // and the button explains itself.
        if (weaponAppraiser_) studio_->setWeaponAppraiser(weaponAppraiser_);
        if (saveValidator_) studio_->setSaveValidator(saveValidator_);
        studio_->setGuildResolver([this](const QString &selected) {
            // Live detection first; otherwise the persisted last
            // detection, so other characters' guild-gated fields stay
            // honest even without their session (2026-08-23).
            if (selected.compare(observedGuildCharacter_,
                                 Qt::CaseInsensitive) == 0
                    && !observedGuild_.isEmpty()) {
                return observedGuild_;
            }
            return ObservedGuildStore::guild(selected);
        });
        if (gearPageBuilder_) {
            GearPageBuilder builder = gearPageBuilder_;
            auto *service = service_;
            auto *session = engineSession_;
            studio_->setGearPageFactory(
                [builder, service, session](const QString &selected) {
                    return builder(service, selected, session);
                });
        }
        if (masterTrainPageBuilder_) {
            MasterTrainPageBuilder builder = masterTrainPageBuilder_;
            auto *service = service_;
            studio_->setMasterTrainPageFactory(
                [builder, service](const QString &selected) {
                    return builder(service, selected);
                });
        }
        // Kept alive across closes (studio speed, 2026-09-27): closing
        // hides the window; the next open reuses it and only re-reads
        // engine.yaml when the file changed on disk.
        studio_->setWindowTitle(tr("Configuration Studio"));
        studio_->resize(1120, 760);
        connect(studio_, &QObject::destroyed, this, [this]() {
            studio_ = nullptr;
        });
        connect(studio_, &ConfigurationStudio::configurationChanged,
                this, &ConfigurationStudioManager::configurationChanged);
        studio_->load();
        studio_->show();
        studio_->raise();
        studio_->activateWindow();
        return studio_;
    }
    // A hidden window comes back from the CURRENT file: re-read it if it
    // changed on disk, and rebuild the pages if the service already holds
    // a newer revision than the pages were built from (a script's re-read
    // while the window sat open; Brachius 2026-09-28: "close it, reload it,
    // still says Reload before saving").
    if (!studio_->isVisible()) {
        service_->reloadIfFileChanged();
        if (studio_->isStale()) studio_->load();
    }
    studio_->showForCharacter(id);
    return studio_;
}
