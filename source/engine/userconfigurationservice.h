#ifndef GRAYENGINE_USERCONFIGURATIONSERVICE_H
#define GRAYENGINE_USERCONFIGURATIONSERVICE_H

#include "configurationservice.h"
#include "gearconfiguration.h"
#include "mastertrainconfiguration.h"
#include "userconfigurationstore.h"

#include <QDateTime>
#include <QHash>
#include <QList>
#include <QMutex>

namespace GrayEngine {

// Typed, frontend-neutral view of the one durable engine.yaml document.
// Scope snapshots are constructed on demand and are never retained per
// character. Schemas are supplied independently of the GUI.
class UserConfigurationService final : public ConfigurationService {
public:
    UserConfigurationService(
            const QString &path,
            QList<ConfigurationFieldSchema> fields,
            const UserYamlLimits &limits = UserYamlLimits());

    ConfigurationReloadResult reload() override;
    bool reloadIfFileChanged() override;
    ConfigurationLookupResult lookup(
            const QString &scopeId, const QString &fieldId) override;
    ConfigurationScopeSnapshot snapshot(
            const QString &scopeId, QString *error) override;
    QList<ConfigurationValidationIssue> validate(
            const QString &scopeId, quint64 baseRevision,
            const QList<ConfigurationEdit> &edits) override;
    ConfigurationCommitResult commit(
            const QString &scopeId, quint64 baseRevision,
            const QList<ConfigurationEdit> &edits) override;

    bool hasActiveDocument() const {
        QMutexLocker locker(&configMutex_);
        return store_.document().valid();
    }
    quint64 revision() const {
        QMutexLocker locker(&configMutex_);
        return store_.revision();
    }
    QString documentPath() const override {
        QMutexLocker locker(&configMutex_);
        return store_.path();
    }
    QStringList characterIds() const override;
    int retainedScopeCount() const { return 0; }
    QJsonObject previewDocument(
            const QString &scopeId, const QList<ConfigurationEdit> &edits,
            const QJsonObject *base = nullptr) override;
    // The schema this service was built with (a throwaway service over a
    // preview document must use the same one).
    QList<ConfigurationFieldSchema> fields() const {
        QMutexLocker locker(&configMutex_);
        return fields_;
    }

    // Named hunts: characters.<id>.hunts.<hunt> (see configurationservice.h).
    QStringList huntIds(const QString &characterId) const override;
    bool createHunt(const QString &characterId, const QString &huntId,
                    QString *error) override;
    bool renameHunt(const QString &characterId, const QString &huntId,
                    const QString &newHuntId, QString *error) override;
    bool removeHunt(const QString &characterId, const QString &huntId,
                    QString *error) override;

    // Structured per-character gear (characters.<id>.gear). Lives beside
    // the scalar field schema because gear is a list-of-mappings with
    // its own editor, not a form field.
    GearConfigurationParseResult gearConfiguration(const QString &characterId);
    bool commitGearConfiguration(const QString &characterId,
                                 const GearConfiguration &configuration,
                                 QString *error);

    // Structured ordered activity plan. It deliberately lives outside the
    // scalar schema: the GUI owns a table editor and Lua receives one typed
    // snapshot when master-train starts.
    MasterTrainConfigurationParseResult masterTrainConfiguration(
            const QString &characterId);
    bool commitMasterTrainConfiguration(
            const QString &characterId,
            const MasterTrainConfiguration &configuration,
            QString *error);

private:
    struct Scope {
        bool valid = false;
        bool global = false;
        QString character;
        // Non-empty for "character:<id>/hunt:<hunt>": the innermost layer.
        QString hunt;
        QString id;
        QString label;
    };

    Scope parseScope(const QString &scopeId) const;
    bool huntExists(const QJsonObject &document, const Scope &scope) const;
    // The document with one scope's field edits applied (commit and
    // previewDocument share it so the two can never drift).
    QJsonObject applyEdits(QJsonObject candidate, const Scope &scope,
                           const QList<ConfigurationEdit> &edits) const;
    bool saveHuntEdit(const QString &characterId, const QString &huntId,
                      const QString &newHuntId, bool remove, QString *error);
    UserYamlDiagnostic validateDocument(const QJsonObject &document) const;
    ConfigurationValidationIssue validateFieldValue(
            const ConfigurationFieldSchema &field,
            const QVariant &value) const;
    QString diagnosticText(const UserYamlDiagnostic &diagnostic) const;
    bool migrateLegacyScopes(QString *error);
    void registerDocumentFields(const QJsonObject &document);

    UserConfigurationStore store_;
    // Last on-disk identity seen for the document, so an unchanged file
    // costs one stat and no parse. Captured on every successful load.
    QDateTime lastFileModified_;
    qint64 lastFileSize_ = -1;
    QList<ConfigurationFieldSchema> fields_;
    QHash<QString, ConfigurationFieldSchema> fieldsById_;
    QString schemaError_;
    QString lastError_;
    // Monitor lock: engine threads read values (script starts, settings
    // refresh) while the in-process Studio validates/commits on the GUI
    // thread. Recursive because commit() re-enters validate().
    mutable QMutex configMutex_{QMutex::Recursive};
};

} // namespace GrayEngine

#endif
