#ifndef GRAYDR_ENGINE_TYPEDINPUTROUTER_H
#define GRAYDR_ENGINE_TYPEDINPUTROUTER_H

#include <QMap>
#include <QString>
#include <QStringList>

namespace GrayEngine {

// Routing decision for one line the user typed (accepted design,
// 2026-08-13). Deterministic check order: (1) exact bare-word alias,
// (2) promoted bare command, (3) script prefix, (4) send to the game
// untouched. Input claims (chooser answers) are consulted before all of
// that by the owning session, not here: the router is a pure decision
// function over the three configured layers so it stays trivially
// testable and reloadable per keystroke.
enum class TypedInputAction {
    SendToGame,
    RunScript,
    ScriptNotFound
};

struct TypedInputDecision {
    TypedInputAction action = TypedInputAction::SendToGame;
    QString gameText;       // SendToGame: exact text to submit
    QString scriptName;     // RunScript / ScriptNotFound
    QStringList scriptArguments;  // RunScript: whitespace-split remainder
};

class TypedInputRouter {
public:
    static int maximumPrefixUtf8Bytes() { return 8; }
    static int maximumAliasExpansions() { return 4; }

    void setScriptPrefix(const QString& prefix);   // empty disables prefixing
    void setPromotedCommands(const QStringList& names);
    void setAliases(const QMap<QString, QString>& aliases);

    QString scriptPrefix() const { return prefix_; }
    bool isPromoted(const QString& name) const { return promoted_.contains(name); }

    // Lich-compatible tokenization: double-quoted sections keep their
    // spaces as a single argument (script.rb @vars semantics).
    static QStringList splitScriptArguments(const QString& text);

    TypedInputDecision route(const QString& typed) const;

private:
    TypedInputDecision decide(const QString& line, int depth) const;

    QString prefix_ = QStringLiteral(".");
    QStringList promoted_;
    QMap<QString, QString> aliases_;
};

} // namespace GrayEngine

#endif // GRAYDR_ENGINE_TYPEDINPUTROUTER_H
