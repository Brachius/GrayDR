// Text-preserving model of the hand-edited data files under <project>/data
// (Data Editor, Brachius 2026-10-05). The scripts read those files with their
// own small readers (lib/39-yaml.lua, the hunting-zone line parser), and
// the files carry long comment headers that are the only documentation of
// their fields. So this is NOT a parse-and-dump YAML library: every node
// keeps the original bytes of its lines, and a node that was not changed is
// written back exactly as it was read. Only the lines of a changed field
// are rewritten.
#ifndef DATAEDITOR_YAMLDOC_H
#define DATAEDITOR_YAMLDOC_H

#include <QByteArray>
#include <QJsonValue>
#include <QList>
#include <QSharedPointer>
#include <QString>
#include <QStringList>

namespace DataEditor {

// One "- value" line of a block list.
struct YamlItem {
    QList<QByteArray> leading;  // comment / blank lines in front of it
    QByteArray raw;             // original line; empty = write it fresh
    QString value;
    QString comment;            // trailing "# ..." kept when rewritten
};

struct YamlNode;
typedef QSharedPointer<YamlNode> YamlNodePtr;

struct YamlNode {
    enum Kind {
        Scalar,     // key: value          (value may be empty)
        FlowList,   // key: [a, b, c]
        BlockList,  // key: + "- item" lines
        Map,        // key: + deeper "name:" lines
        Opaque      // anything else (folded text, flow maps): kept as is
    };

    Kind kind = Scalar;
    int indent = 0;
    int line = 0;                // 1-based source line; 0 = made here
    QString key;
    QList<QByteArray> leading;   // comment / blank lines in front of it
    QByteArray header;           // original "key: ..." line; empty = rewrite

    QString scalar;              // Scalar
    bool quoted = false;         // Scalar: written in double quotes
    QString comment;             // trailing "# ..." of the header line
    QStringList flow;            // FlowList
    QList<YamlItem> items;       // BlockList
    bool quoteItems = true;      // BlockList: new items in double quotes
    QList<YamlNodePtr> children; // Map
    QList<QByteArray> trailing;  // Map: comments kept after a deleted child
    QString opaqueRest;          // Opaque: text after "key:" on the header
    QList<QByteArray> body;      // Opaque: the lines under the header

    YamlNodePtr child(const QString& name) const;
    int childIndex(const QString& name) const;
    // The values of a FlowList or BlockList; a non-empty Scalar is one value.
    QStringList listValues() const;
    bool changed() const { return header.isEmpty(); }
};

class YamlDocument {
public:
    // False with a "line N: why" message when the text is outside the
    // subset this model keeps safely; nothing may then be edited.
    bool parse(const QByteArray& bytes, QString* error);
    QByteArray render() const;

    QList<YamlNodePtr> top;
    QList<QByteArray> tail;      // lines after the last node
    bool crlf = false;

    YamlNodePtr topNode(const QString& key) const;
    // Meaning only (no comments, no spacing): maps, lists and strings.
    QJsonValue toJson() const;

    // The lines of one node; withLeading adds the comments in front of it.
    static QByteArray renderNode(const YamlNodePtr& node, bool crlf,
                                 bool withLeading);
    static QJsonValue nodeToJson(const YamlNodePtr& node);
};

YamlNodePtr makeNode(YamlNode::Kind kind, const QString& key, int indent);

// Each returns true when it changed the node.
bool setScalar(const YamlNodePtr& node, const QString& value, bool quote);
bool setList(const YamlNodePtr& node, const QStringList& values,
             bool preferBlock, bool quoteNew);
bool renameNode(const YamlNodePtr& node, const QString& key);

// Removes siblings[index]. Comment lines in front of it are kept: they
// move to the next sibling, or to *overflow when it was the last one.
void removeNodeAt(QList<YamlNodePtr>* siblings, int index,
                  QList<QByteArray>* overflow);

// A name the scripts' reader accepts as a key ("name:" line).
bool validKey(const QString& key, QString* why);

// Runs of spaces and tabs become one space; ends trimmed (the registries
// match game lines whitespace-flexibly and store them single-spaced).
QString normalizeSpaces(const QString& text);

} // namespace DataEditor

#endif // DATAEDITOR_YAMLDOC_H
