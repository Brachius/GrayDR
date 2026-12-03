#include "configurationservice.h"

namespace GrayEngine {

ConfigurationLookupResult ConfigurationLookupResult::failure(
        ConfigurationReadError error, QString diagnostic) {
    ConfigurationLookupResult result;
    result.error = error;
    result.diagnostic = std::move(diagnostic);
    return result;
}

ConfigurationLookupResult ConfigurationService::lookup(
        const QString &scopeId, const QString &fieldId) {
    QString error;
    const ConfigurationScopeSnapshot scope = snapshot(scopeId, &error);
    if (!error.isEmpty()) {
        return ConfigurationLookupResult::failure(
                error.startsWith(QStringLiteral("Unknown configuration scope:"))
                    ? ConfigurationReadError::UnknownScope
                    : ConfigurationReadError::Unavailable,
                error);
    }
    if (!scope.values.contains(fieldId)) {
        return ConfigurationLookupResult::failure(
                ConfigurationReadError::UnknownField);
    }
    const EffectiveConfigurationValue effective = scope.values.value(fieldId);
    ConfigurationLookupResult result;
    result.value = effective.effectiveValue;
    result.revision = scope.revision;
    result.hasLocalOverride = effective.hasLocalOverride;
    result.sourceLabel = effective.sourceLabel;
    return result;
}

} // namespace GrayEngine
