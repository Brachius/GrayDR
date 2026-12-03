#include "typedinputrouter.h"

#include <QRegularExpression>

namespace GrayEngine {

namespace {

// Script names are bare words: letters, digits, hyphen, underscore.
// (Digit-bearing names such as go2 are deliberately legal; DR's prose
// style never produces digit-bearing game verbs.)
bool isScriptNameWord(const QString& word)
{
    if (word.isEmpty())
        return false;
    for (const QChar character : word) {
        if (!character.isLetterOrNumber() && character != QLatin1Char('-')
            && character != QLatin1Char('_'))
            return false;
    }
    return true;
}

QString firstWord(const QString& line, QString* remainder)
{
    const QString trimmed = line.trimmed();
    const int space = trimmed.indexOf(QLatin1Char(' '));
    if (space < 0) {
        *remainder = QString();
        return trimmed;
    }
    *remainder = trimmed.mid(space + 1).trimmed();
    return trimmed.left(space);
}

} // namespace

// Lich-compatible script-argument tokenization (script.rb @vars):
//   args.scan(/[^\s"]*(?<!\\)"(?:\\"|[^"])+(?<!\\)"[^\s]*|(?:\\"|[^"\s])+/)
//       .collect { |s| s.gsub(/(?<!\\)"/, '').gsub('\\"', '"') }
// A double-quoted section keeps its spaces as one argument; unescaped
// quotes are stripped; \" unescapes to a literal quote.
QStringList TypedInputRouter::splitScriptArguments(const QString& text)
{
    static const QRegularExpression token(QStringLiteral(
        "[^\\s\"]*(?<!\\\\)\"(?:\\\\\"|[^\"])+(?<!\\\\)\"[^\\s]*"
        "|(?:\\\\\"|[^\"\\s])+"));
    static const QRegularExpression unescapedQuote(
        QStringLiteral("(?<!\\\\)\""));
    QStringList arguments;
    auto matches = token.globalMatch(text);
    while (matches.hasNext()) {
        QString argument = matches.next().captured(0);
        argument.remove(unescapedQuote);
        argument.replace(QStringLiteral("\\\""), QStringLiteral("\""));
        arguments.append(argument);
    }
    return arguments;
}

void TypedInputRouter::setScriptPrefix(const QString& prefix)
{
    const QString trimmed = prefix.trimmed();
    prefix_ = trimmed.toUtf8().size() <= maximumPrefixUtf8Bytes()
        ? trimmed : QString();
}

void TypedInputRouter::setPromotedCommands(const QStringList& names)
{
    promoted_.clear();
    for (const QString& name : names) {
        const QString trimmed = name.trimmed();
        if (isScriptNameWord(trimmed) && !promoted_.contains(trimmed))
            promoted_.append(trimmed);
    }
}

void TypedInputRouter::setAliases(const QMap<QString, QString>& aliases)
{
    aliases_.clear();
    for (auto it = aliases.constBegin(); it != aliases.constEnd(); ++it) {
        const QString name = it.key().trimmed();
        const QString expansion = it.value().trimmed();
        if (isScriptNameWord(name) && !expansion.isEmpty())
            aliases_.insert(name, expansion);
    }
}

TypedInputDecision TypedInputRouter::route(const QString& typed) const
{
    return decide(typed, 0);
}

TypedInputDecision TypedInputRouter::decide(const QString& line, int depth) const
{
    TypedInputDecision decision;
    const QString trimmed = line.trimmed();
    decision.gameText = trimmed;
    if (trimmed.isEmpty())
        return decision;

    QString remainder;
    const QString word = firstWord(trimmed, &remainder);

    // (1) Exact bare-word alias: the whole typed line is the alias name.
    // Expansion re-enters routing so an alias may name a script, a
    // promoted command, or plain game text; the depth bound makes alias
    // cycles terminate at the game instead of recursing.
    if (remainder.isEmpty() && depth < maximumAliasExpansions()) {
        const auto alias = aliases_.constFind(word);
        if (alias != aliases_.constEnd())
            return decide(alias.value(), depth + 1);
    }

    // (2) Promoted bare command.
    if (promoted_.contains(word)) {
        decision.action = TypedInputAction::RunScript;
        decision.scriptName = word;
        if (!remainder.isEmpty())
            decision.scriptArguments = splitScriptArguments(remainder);
        return decision;
    }

    // (3) Script prefix.
    if (!prefix_.isEmpty() && trimmed.startsWith(prefix_)) {
        const QString withoutPrefix = trimmed.mid(prefix_.size());
        QString scriptRemainder;
        const QString scriptWord = firstWord(withoutPrefix, &scriptRemainder);
        decision.scriptName = scriptWord;
        if (isScriptNameWord(scriptWord)) {
            decision.action = TypedInputAction::RunScript;
            if (!scriptRemainder.isEmpty())
                decision.scriptArguments =
                    splitScriptArguments(scriptRemainder);
        } else {
            decision.action = TypedInputAction::ScriptNotFound;
        }
        return decision;
    }

    // (4) The game gets the line untouched.
    return decision;
}

} // namespace GrayEngine
