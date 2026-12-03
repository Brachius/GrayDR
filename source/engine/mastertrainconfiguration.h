#ifndef GRAYENGINE_MASTERTRAINCONFIGURATION_H
#define GRAYENGINE_MASTERTRAINCONFIGURATION_H

#include <QJsonObject>
#include <QList>
#include <QString>
#include <QStringList>

#include <utility>

namespace GrayEngine {

struct MasterTrainInvocation {
    QString activity;
    QString arguments;
    QJsonObject extra;

    bool operator==(const MasterTrainInvocation &other) const {
        return activity == other.activity && arguments == other.arguments
                && extra == other.extra;
    }
};

struct MasterTrainActivityDefinition {
    MasterTrainActivityDefinition() = default;
    MasterTrainActivityDefinition(
            QString activityValue, QString labelValue,
            QString descriptionValue, QString argumentHelpValue,
            QString argumentExampleValue, QStringList argumentChoicesValue,
            QString customArgumentPromptValue,
            QString customArgumentPrefixValue,
            QJsonObject optionsSchemaValue = QJsonObject())
        : activity(std::move(activityValue)), label(std::move(labelValue)),
          description(std::move(descriptionValue)),
          argumentHelp(std::move(argumentHelpValue)),
          argumentExample(std::move(argumentExampleValue)),
          argumentChoices(std::move(argumentChoicesValue)),
          customArgumentPrompt(std::move(customArgumentPromptValue)),
          customArgumentPrefix(std::move(customArgumentPrefixValue)),
          optionsSchema(std::move(optionsSchemaValue)) {}

    QString activity;
    QString label;
    QString description;
    QString argumentHelp;
    QString argumentExample;
    QStringList argumentChoices;
    QString customArgumentPrompt;
    QString customArgumentPrefix;
    // Script-owned recursive schema for per-invocation options. The Studio
    // renders this generically; adding an option never adds C++ UI code.
    QJsonObject optionsSchema;
};

QList<MasterTrainActivityDefinition> masterTrainActivityCatalog(
        const QString &activitiesDirectory = QString(),
        const QString &metadataPath = QString(), QString *error = nullptr);

struct MasterTrainActivity {
    QString activity;
    QString arguments;
    QString room;
    QList<MasterTrainInvocation> before;
    QList<MasterTrainInvocation> after;
    QJsonObject extra;

    bool operator==(const MasterTrainActivity &other) const;
};

struct MasterTrainConfiguration {
    bool loop = false;
    bool resume = true;
    QList<MasterTrainActivity> plan;
    QJsonObject extra;

    bool isEmpty() const {
        return !loop && resume && plan.isEmpty() && extra.isEmpty();
    }
    bool operator==(const MasterTrainConfiguration &other) const;
};

struct MasterTrainConfigurationParseResult {
    bool ok = false;
    QString error;
    MasterTrainConfiguration configuration;
};

// characters.<id>.master_train. Simple rows serialize as just an activity
// name; a row becomes a mapping only when it needs options.
MasterTrainConfigurationParseResult parseMasterTrainConfiguration(
        const QJsonObject &object);
QJsonObject masterTrainConfigurationToJson(
        const MasterTrainConfiguration &configuration);

bool isCanonicalActivityName(const QString &name);

} // namespace GrayEngine

#endif // GRAYENGINE_MASTERTRAINCONFIGURATION_H
