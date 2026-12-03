#include "skillcatalogparser.h"

#include "skillstateparser.h"

#include <QRegularExpression>
#include <QStringList>

#include <algorithm>
#include <utility>

namespace {

QString plainText(QString value) {
    static const QRegularExpression tags(QStringLiteral("<[^>]*>"));
    value.remove(tags);
    value.replace(QStringLiteral("&nbsp;"), QStringLiteral(" "),
                  Qt::CaseInsensitive);
    value.replace(QStringLiteral("&amp;"), QStringLiteral("&"),
                  Qt::CaseInsensitive);
    value.replace(QStringLiteral("&lt;"), QStringLiteral("<"),
                  Qt::CaseInsensitive);
    value.replace(QStringLiteral("&gt;"), QStringLiteral(">"),
                  Qt::CaseInsensitive);
    value.replace(QStringLiteral("&quot;"), QStringLiteral("\""),
                  Qt::CaseInsensitive);
    value.replace(QStringLiteral("&#39;"), QStringLiteral("'"),
                  Qt::CaseInsensitive);
    return value;
}

const QRegularExpression& catalogValueExpression() {
    static const QRegularExpression expression([]() {
        QStringList mindstates;
        for (int index = 0;; ++index) {
            const QString name = GrayEngine::SkillStateParser::mindstateName(index);
            if (name.isEmpty()) break;
            mindstates.append(QRegularExpression::escape(name));
        }
        std::sort(mindstates.begin(), mindstates.end(),
                  [](const QString& left, const QString& right) {
            return left.size() > right.size();
        });
        return QStringLiteral(
            "([^:\\r\\n]{1,128}):\\s*(\\d{1,6})\\s+(\\d{1,3})\\s*%\\s+"
            "(%1)(?:\\s+\\(\\s*\\d{1,2}\\s*/\\s*34\\s*\\))?")
            .arg(mindstates.join(QLatin1Char('|')));
    }(), QRegularExpression::CaseInsensitiveOption);
    return expression;
}

} // namespace

namespace GrayEngine {

bool SkillCatalogParser::isCatalogCommand(const QString& command) {
    return command.simplified().compare(QStringLiteral("exp all 0"),
                                        Qt::CaseInsensitive) == 0;
}

QList<SkillRecord> SkillCatalogParser::parseLine(QString line) {
    QList<SkillRecord> records;
    if (line.toUtf8().size() > MaximumSkillCatalogLineUtf8Bytes)
        return records;
    line = plainText(std::move(line));

    QRegularExpressionMatchIterator matches =
        catalogValueExpression().globalMatch(line);
    while (matches.hasNext() && records.size() < MaximumSkillRecords) {
        const QRegularExpressionMatch match = matches.next();
        const QString name = match.captured(1).trimmed();
        const QString value = match.captured(2) + QLatin1Char(' ')
            + match.captured(3) + QStringLiteral("% ") + match.captured(4);
        const SkillParseResult parsed = SkillStateParser::parse(name, value, false);
        if (parsed.valid)
            records.append(parsed.record);
    }
    return records;
}

} // namespace GrayEngine
