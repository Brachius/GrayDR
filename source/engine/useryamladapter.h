#ifndef GRAYENGINE_USERYAMLADAPTER_H
#define GRAYENGINE_USERYAMLADAPTER_H

#include <QByteArray>
#include <QJsonObject>
#include <QString>
#include <QtGlobal>

namespace GrayEngine {

struct UserYamlLimits {
    quint64 maximumSourceBytes;
    quint64 maximumDepth;
    quint64 maximumNodes;
    quint64 maximumResolvedNodes;
    quint64 maximumKeyBytes;
    quint64 maximumScalarBytes;
    quint64 maximumParserBytes;

    UserYamlLimits();
};

struct UserYamlDiagnostic {
    QString code;
    QString message;
    QString sourceName;
    int line;
    int column;

    UserYamlDiagnostic();
};

struct UserYamlParseStatistics {
    quint64 sourceBytes;
    quint64 nodeCount;
    quint64 maximumDepth;
    quint64 parserPeakBytes;
    quint64 anchorCount;
    quint64 aliasCount;

    UserYamlParseStatistics();
};

struct UserYamlParseResult {
    bool ok;
    QJsonObject document;
    UserYamlDiagnostic diagnostic;
    UserYamlParseStatistics stats;

    UserYamlParseResult();
};

struct UserYamlEmitResult {
    bool ok;
    QByteArray yaml;
    UserYamlDiagnostic diagnostic;

    UserYamlEmitResult();
};

class UserYamlAdapter {
public:
    static UserYamlParseResult parse(
            const QByteArray &source,
            const QString &sourceName,
            const UserYamlLimits &limits = UserYamlLimits());

    static UserYamlEmitResult emitYaml(
            const QJsonObject &document,
            const UserYamlLimits &limits = UserYamlLimits());
};

} // namespace GrayEngine

#endif
