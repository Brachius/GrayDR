#ifndef GRAYENGINE_CONFIGURATIONSERVICE_H
#define GRAYENGINE_CONFIGURATIONSERVICE_H

#include <QHash>
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QStringList>
#include <QVariant>

#include <utility>

namespace GrayEngine {

enum class ConfigurationFieldType {
    Boolean,
    Integer,
    Number,
    Text,
    Choice,
    // Recursive JSON/YAML value described by valueSchema. This is the stable
    // extension point for script-owned objects, arrays, and maps. Top-level
    // decimals use Number so Studio can render a compact scalar editor;
    // decimals nested inside a recursive value remain in valueSchema.
    Structured
};

// Scope is explicit: some settings are global-only, some identify one
// character, and most can have a global value plus a character override.
enum class ConfigurationFieldScope {
    GlobalOnly,
    CharacterOnly,
    GlobalAndCharacter
};

enum class ConfigurationReadError {
    None,
    UnknownScope,
    UnknownField,
    Unavailable,
    InvalidValue
};

struct ConfigurationLookupResult {
    static ConfigurationLookupResult failure(
            ConfigurationReadError error, QString diagnostic = QString());

    ConfigurationReadError error = ConfigurationReadError::None;
    QString diagnostic;
    QVariant value;
    quint64 revision = 0;
    bool hasLocalOverride = false;
    QString sourceLabel;

    bool ok() const { return error == ConfigurationReadError::None; }
};

struct ConfigurationChoice {
    ConfigurationChoice() = default;
    ConfigurationChoice(QString choiceValue, QString choiceLabel)
        : value(std::move(choiceValue)), label(std::move(choiceLabel)) {}

    QString value;
    QString label;
};

struct ConfigurationFieldSchema {
    QString id;
    QString sectionId;
    QString sectionLabel;
    int sectionOrder = 0;
    int fieldOrder = 0;
    QString label;
    QString helpText;
    ConfigurationFieldType type = ConfigurationFieldType::Text;
    ConfigurationFieldScope scope = ConfigurationFieldScope::GlobalAndCharacter;
    QVariant defaultValue;
    bool hasDefault = true;
    bool required = false;
    qint64 minimum = 0;
    qint64 maximum = 0;
    int maximumUtf8Bytes = 1024;
    QList<ConfigurationChoice> choices;
    QJsonObject valueSchema;
    // Empty means the setting applies to every guild. Presentation filters
    // use explicit manifest/catalog metadata only; they never guess from a
    // field name.
    QStringList applicableGuilds;
    // The manifest (script id) the field came from; empty for built-ins.
    QString manifestId;
    // Configuration check tags (2026-09-28): what a text value names
    // ("skill", "spell", "room", "activity", "hunt_zone", "gear_item", ...)
    // and, for a map, what its keys name. Read by the Lua checks through
    // dr.settings.fields(); nested tags live inside valueSchema.
    QString refers;
    QString keysRefer;
};

struct EffectiveConfigurationValue {
    EffectiveConfigurationValue() = default;
    EffectiveConfigurationValue(QVariant effective, QVariant local,
                                bool hasOverride, QString source,
                                QVariant inherited = QVariant(),
                                QString inheritedSource = QString())
        : effectiveValue(std::move(effective)), localValue(std::move(local)),
          hasLocalOverride(hasOverride), sourceLabel(std::move(source)),
          inheritedValue(std::move(inherited)),
          inheritedSourceLabel(std::move(inheritedSource)) {
        if (!inheritedValue.isValid()) {
            inheritedValue = effectiveValue;
        }
        if (inheritedSourceLabel.isEmpty()) {
            inheritedSourceLabel = sourceLabel;
        }
    }

    QVariant effectiveValue;
    QVariant localValue;
    bool hasLocalOverride = false;
    QString sourceLabel;
    QVariant inheritedValue;
    QString inheritedSourceLabel;
    QVariant globalValue;
    bool hasGlobalValue = false;
    // A parked value (2026-09-29): the scope's own value saved under
    // "<id>_disabled" while its "Set a custom value" box is unchecked. The
    // scripts never read it; the Studio shows it, unchecked, so nothing is
    // retyped when the box is checked again.
    QVariant parkedValue;
    bool hasParkedValue = false;
};

// The key a parked value is saved under, beside its setting.
inline QString parkedConfigurationId(const QString& fieldId) {
    return fieldId + QStringLiteral("_disabled");
}
inline bool isParkedConfigurationId(const QString& fieldId) {
    return fieldId.endsWith(QStringLiteral("_disabled"));
}
inline QString parkedConfigurationBase(const QString& fieldId) {
    return isParkedConfigurationId(fieldId)
        ? fieldId.left(fieldId.size() - QStringLiteral("_disabled").size())
        : QString();
}

struct ConfigurationScopeSnapshot {
    QString scopeId;
    QString scopeLabel;
    quint64 revision = 0;
    QList<ConfigurationFieldSchema> fields;
    QHash<QString, EffectiveConfigurationValue> values;
};

struct ConfigurationEdit {
    ConfigurationEdit() = default;
    ConfigurationEdit(QString id, QVariant newValue, bool remove)
        : fieldId(std::move(id)), value(std::move(newValue)),
          removeOverride(remove) {}

    QString fieldId;
    QVariant value;
    bool removeOverride = false;
};

struct ConfigurationValidationIssue {
    ConfigurationValidationIssue() = default;
    ConfigurationValidationIssue(QString id, QString issueCode, QString text)
        : fieldId(std::move(id)), code(std::move(issueCode)),
          message(std::move(text)) {}

    QString fieldId;
    QString code;
    QString message;
};

struct ConfigurationCommitResult {
    ConfigurationCommitResult() = default;
    ConfigurationCommitResult(bool committedValue, bool conflictValue,
                              quint64 revisionValue,
                              QList<ConfigurationValidationIssue> issueValues,
                              QString errorValue)
        : committed(committedValue), conflict(conflictValue),
          revision(revisionValue), issues(std::move(issueValues)),
          error(std::move(errorValue)) {}

    bool committed = false;
    bool conflict = false;
    quint64 revision = 0;
    QList<ConfigurationValidationIssue> issues;
    QString error;
};

struct ConfigurationReloadResult {
    bool loaded = false;
    quint64 revision = 0;
    QString error;
    int line = 0;
    int column = 0;
};

class ConfigurationService {
public:
    virtual ~ConfigurationService() = default;

    virtual ConfigurationReloadResult reload() = 0;
    // Re-read the backing document ONLY if it changed on disk since the
    // last load, and return whether a reload happened. Called at script
    // start so a Configuration Studio running in another process (the
    // "Launch Configuration Studio.cmd" launcher) is picked up without
    // relaunching the frontend. This is Lich's rule: a setting change
    // takes effect the next time a script starts, never mid-run.
    // Implementations without a backing file have nothing to do.
    virtual bool reloadIfFileChanged() { return false; }
    virtual ConfigurationLookupResult lookup(const QString& scopeId,
                                              const QString& fieldId);
    virtual ConfigurationScopeSnapshot snapshot(const QString& scopeId,
                                                QString* error) = 0;
    virtual QList<ConfigurationValidationIssue> validate(
            const QString& scopeId, quint64 baseRevision,
            const QList<ConfigurationEdit>& edits) = 0;
    virtual ConfigurationCommitResult commit(
            const QString& scopeId, quint64 baseRevision,
            const QList<ConfigurationEdit>& edits) = 0;
    virtual QStringList characterIds() const { return {}; }
    virtual QString documentPath() const { return {}; }
    // The whole document as it would be after these edits are committed,
    // without writing anything (the Studio's Save check runs the Lua
    // configuration checks over it). `base` = a document from an earlier
    // preview to layer another scope's edits on; null = the stored one.
    // Empty when the service has no document.
    virtual QJsonObject previewDocument(
            const QString& scopeId, const QList<ConfigurationEdit>& edits,
            const QJsonObject* base = nullptr) {
        Q_UNUSED(scopeId);
        Q_UNUSED(edits);
        Q_UNUSED(base);
        return QJsonObject();
    }

    // Named hunts (2026-09-08). A hunt is a settings layer stored under
    // characters.<id>.hunts.<hunt> with the same shape as the character's
    // own settings; any field may carry a per-hunt value. Scope id form:
    // "character:<id>/hunt:<hunt>" resolves hunt -> character -> global ->
    // default. master-train activates the layer for a `hunt <name>` step.
    static QString huntScopeId(const QString& characterId, const QString& huntId) {
        return QStringLiteral("character:%1/hunt:%2").arg(characterId, huntId);
    }
    virtual QStringList huntIds(const QString& characterId) const {
        Q_UNUSED(characterId);
        return {};
    }
    virtual bool createHunt(const QString& characterId, const QString& huntId,
                            QString* error) {
        Q_UNUSED(characterId); Q_UNUSED(huntId);
        if (error) *error = QStringLiteral("named hunts are not supported here");
        return false;
    }
    virtual bool renameHunt(const QString& characterId, const QString& huntId,
                            const QString& newHuntId, QString* error) {
        Q_UNUSED(characterId); Q_UNUSED(huntId); Q_UNUSED(newHuntId);
        if (error) *error = QStringLiteral("named hunts are not supported here");
        return false;
    }
    virtual bool removeHunt(const QString& characterId, const QString& huntId,
                            QString* error) {
        Q_UNUSED(characterId); Q_UNUSED(huntId);
        if (error) *error = QStringLiteral("named hunts are not supported here");
        return false;
    }
};

// A hunt name is one YAML key and one master-train argument token: letters,
// digits, '-' and '_' only, at most 64 bytes. No '.', ':' or '/' because
// those are the path, scope, and hunt separators.
inline bool validHuntId(const QString& huntId, QString* why = nullptr) {
    if (huntId.isEmpty()) {
        if (why) *why = QStringLiteral("hunt name is empty");
        return false;
    }
    if (huntId.toUtf8().size() > 64) {
        if (why) *why = QStringLiteral("hunt name is longer than 64 bytes");
        return false;
    }
    for (const QChar character : huntId) {
        if (character.isLetterOrNumber() || character == QLatin1Char('-')
                || character == QLatin1Char('_'))
            continue;
        if (why) {
            *why = QStringLiteral(
                "hunt name '%1' may use only letters, digits, '-' and '_'")
                .arg(huntId);
        }
        return false;
    }
    return true;
}

} // namespace GrayEngine

#endif // GRAYENGINE_CONFIGURATIONSERVICE_H
