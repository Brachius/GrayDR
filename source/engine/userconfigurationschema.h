#ifndef GRAYENGINE_USERCONFIGURATIONSCHEMA_H
#define GRAYENGINE_USERCONFIGURATIONSCHEMA_H

#include "configurationservice.h"

#include <QList>
#include <QString>

namespace GrayEngine {

// Built-in user-setting metadata. Adding an ordinary supported setting here
// makes it available to Configuration Studio without GUI source changes.
QList<ConfigurationFieldSchema> builtInUserConfigurationSchema();

// Optional package metadata extends the friendly Studio form without making
// it an execution allow-list. Missing metadata simply returns the built-ins.
QList<ConfigurationFieldSchema> userConfigurationSchema(
        const QString &metadataPath, QString *error = nullptr);

// Loads the legacy package metadata plus every *.manifest.yaml below the
// scripts directory. A script owns its manifest; no central C++ registration
// or central schema edit is required.
QList<ConfigurationFieldSchema> userConfigurationSchema(
        const QString &metadataPath, const QString &scriptsDirectory,
        QString *error);

} // namespace GrayEngine

#endif
