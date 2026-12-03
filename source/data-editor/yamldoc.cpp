#include "yamldoc.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QRegularExpression>

namespace DataEditor {

namespace {

QString lineText(const QByteArray& raw) {
    QByteArray bytes = raw;
    if (bytes.endsWith('\r')) bytes.chop(1);
    QString text = QString::fromUtf8(bytes);
    if (text.startsWith(QChar(0xFEFF))) text.remove(0, 1);
    return text;
}

int indentOf(const QString& text) {
    int count = 0;
    while (count < text.size() && text.at(count) == QLatin1Char(' ')) ++count;
    return count;
}

bool isBlank(const QString& text) { return text.trimmed().isEmpty(); }

bool isComment(const QString& text) {
    return text.trimmed().startsWith(QLatin1Char('#'));
}

bool isItemStart(const QString& text, int indent) {
    return text.size() > indent && text.at(indent) == QLatin1Char('-')
        && (text.size() == indent + 1
            || text.at(indent + 1) == QLatin1Char(' '));
}

bool parseDoubleQuoted(const QString& text, int start, QString* value,
                       int* end) {
    QString out;
    for (int i = start + 1; i < text.size(); ++i) {
        const QChar c = text.at(i);
        if (c == QLatin1Char('\\')) {
            if (i + 1 >= text.size()) return false;
            const QChar next = text.at(++i);
            if (next == QLatin1Char('n')) out += QLatin1Char('\n');
            else if (next == QLatin1Char('t')) out += QLatin1Char('\t');
            else if (next == QLatin1Char('\\') || next == QLatin1Char('"')
                     || next == QLatin1Char('/'))
                out += next;
            else
                return false;  // an escape this model does not rewrite
        } else if (c == QLatin1Char('"')) {
            *value = out;
            *end = i + 1;
            return true;
        } else {
            out += c;
        }
    }
    return false;
}

bool parseSingleQuoted(const QString& text, int start, QString* value,
                       int* end) {
    QString out;
    for (int i = start + 1; i < text.size(); ++i) {
        const QChar c = text.at(i);
        if (c == QLatin1Char('\'')) {
            if (i + 1 < text.size() && text.at(i + 1) == QLatin1Char('\'')) {
                out += c;
                ++i;
                continue;
            }
            *value = out;
            *end = i + 1;
            return true;
        }
        out += c;
    }
    return false;
}

// What follows a closed value: nothing, or a comment.
bool splitComment(const QString& rest, QString* comment) {
    const QString trimmed = rest.trimmed();
    if (trimmed.isEmpty()) {
        comment->clear();
        return true;
    }
    if (!trimmed.startsWith(QLatin1Char('#'))) return false;
    *comment = trimmed;
    return true;
}

// `text` is a value with no leading spaces and at least one character.
bool parseScalarText(const QString& text, QString* value, bool* quoted,
                     QString* comment) {
    const QChar first = text.at(0);
    int end = 0;
    if (first == QLatin1Char('"')) {
        if (!parseDoubleQuoted(text, 0, value, &end)) return false;
        *quoted = true;
        return splitComment(text.mid(end), comment);
    }
    if (first == QLatin1Char('\'')) {
        if (!parseSingleQuoted(text, 0, value, &end)) return false;
        *quoted = true;
        return splitComment(text.mid(end), comment);
    }
    if (QStringLiteral("[{&*!|>%@`").contains(first)) return false;
    *quoted = false;
    int cut = -1;
    for (int i = 1; i < text.size(); ++i) {
        if (text.at(i) == QLatin1Char('#') && text.at(i - 1).isSpace()) {
            cut = i;
            break;
        }
    }
    if (cut < 0) {
        *value = text.trimmed();
        comment->clear();
    } else {
        *value = text.left(cut).trimmed();
        *comment = text.mid(cut).trimmed();
    }
    return true;
}

bool parseFlow(const QString& text, QStringList* out, QString* comment) {
    int i = 1;
    const int size = text.size();
    auto skipSpaces = [&]() {
        while (i < size && text.at(i).isSpace()) ++i;
    };
    skipSpaces();
    if (i < size && text.at(i) == QLatin1Char(']')) {
        return splitComment(text.mid(i + 1), comment);
    }
    while (true) {
        skipSpaces();
        if (i >= size) return false;
        QString item;
        const QChar c = text.at(i);
        int end = 0;
        if (c == QLatin1Char('"')) {
            if (!parseDoubleQuoted(text, i, &item, &end)) return false;
            i = end;
        } else if (c == QLatin1Char('\'')) {
            if (!parseSingleQuoted(text, i, &item, &end)) return false;
            i = end;
        } else {
            int j = i;
            while (j < size && text.at(j) != QLatin1Char(',')
                   && text.at(j) != QLatin1Char(']')) {
                if (QStringLiteral("[{}").contains(text.at(j))) return false;
                ++j;
            }
            item = text.mid(i, j - i).trimmed();
            if (item.isEmpty()) return false;
            i = j;
        }
        out->append(item);
        skipSpaces();
        if (i >= size) return false;
        if (text.at(i) == QLatin1Char(',')) {
            ++i;
            continue;
        }
        if (text.at(i) == QLatin1Char(']')) {
            ++i;
            break;
        }
        return false;
    }
    return splitComment(text.mid(i), comment);
}

bool plainSafe(const QString& value) {
    if (value.isEmpty() || value != value.trimmed()) return false;
    const QChar first = value.at(0);
    if (QStringLiteral("?:,[]{}#&*!|>'\"%@`").contains(first)) return false;
    if (first == QLatin1Char('-')
        && (value.size() == 1 || !value.at(1).isDigit()))
        return false;
    if (value.contains(QStringLiteral(": ")) || value.endsWith(QLatin1Char(':')))
        return false;
    for (int i = 0; i < value.size(); ++i) {
        const QChar c = value.at(i);
        if (c == QLatin1Char('\n') || c == QLatin1Char('\t')
            || c == QLatin1Char('\r'))
            return false;
        if (c == QLatin1Char('#') && i > 0 && value.at(i - 1).isSpace())
            return false;
    }
    return true;
}

QString doubleQuote(const QString& value) {
    QString out = QStringLiteral("\"");
    for (const QChar c : value) {
        if (c == QLatin1Char('\\')) out += QStringLiteral("\\\\");
        else if (c == QLatin1Char('"')) out += QStringLiteral("\\\"");
        else if (c == QLatin1Char('\n')) out += QStringLiteral("\\n");
        else if (c == QLatin1Char('\t')) out += QStringLiteral("\\t");
        else if (c == QLatin1Char('\r')) continue;
        else out += c;
    }
    out += QLatin1Char('"');
    return out;
}

QString formatScalar(const QString& value, bool quoted) {
    if (quoted || !plainSafe(value)) return doubleQuote(value);
    return value;
}

QString formatFlowItem(const QString& value) {
    if (!plainSafe(value)) return doubleQuote(value);
    for (const QChar c : value) {
        if (QStringLiteral(",[]{}").contains(c)) return doubleQuote(value);
    }
    return value;
}

QString commentSuffix(const QString& comment) {
    return comment.isEmpty() ? QString() : QStringLiteral("   ") + comment;
}

QByteArray newLine(const QString& text, bool crlf) {
    QByteArray bytes = text.toUtf8();
    if (crlf) bytes += '\r';
    return bytes;
}

struct Parser {
    const QList<QByteArray>& lines;
    int pos;
    QList<QByteArray> pending;
    QString error;

    explicit Parser(const QList<QByteArray>& source)
        : lines(source), pos(0) {}

    QString text(int index) const { return lineText(lines.at(index)); }

    bool fail(int index, const QString& why) {
        error = QStringLiteral("line %1: %2").arg(index + 1).arg(why);
        return false;
    }

    void takeTrivia() {
        while (pos < lines.size()) {
            const QString current = text(pos);
            if (!isBlank(current) && !isComment(current)) break;
            pending.append(lines.at(pos));
            ++pos;
        }
    }

    int peekContent(int from) const {
        for (int i = from; i < lines.size(); ++i) {
            const QString current = text(i);
            if (!isBlank(current) && !isComment(current)) return i;
        }
        return -1;
    }

    // Everything under an Opaque header: deeper lines, and (for a list
    // this model does not rewrite) "- item" lines at the header's indent.
    void takeOpaqueBody(const YamlNodePtr& node, bool sameIndentItems) {
        int last = pos;
        int i = pos;
        while (i < lines.size()) {
            const QString current = text(i);
            if (isBlank(current)) {
                ++i;
                continue;
            }
            const int n = indentOf(current);
            if (n > node->indent
                || (sameIndentItems && n == node->indent
                    && isItemStart(current, n))) {
                ++i;
                last = i;
                continue;
            }
            break;
        }
        for (int k = pos; k < last; ++k) node->body.append(lines.at(k));
        pos = last;
    }

    void parseItems(const YamlNodePtr& node, int itemIndent) {
        static const QRegularExpression mapItem(
            QStringLiteral("^[A-Za-z_][A-Za-z0-9_' ]*:(\\s|$)"));
        const int startPos = pos;
        bool irregular = false;
        bool anyQuoted = false;
        while (true) {
            takeTrivia();
            if (pos >= lines.size()) break;
            const QString current = text(pos);
            const int n = indentOf(current);
            if (n != itemIndent || !isItemStart(current, n)) {
                if (n > node->indent) irregular = true;
                break;
            }
            const QString value = current.mid(n + 1).trimmed();
            YamlItem item;
            bool quoted = false;
            if (value.isEmpty() || value.at(0) == QLatin1Char('[')
                || value.at(0) == QLatin1Char('{')
                || !parseScalarText(value, &item.value, &quoted, &item.comment)
                || (!quoted && mapItem.match(value).hasMatch())) {
                irregular = true;
                break;
            }
            if (quoted) anyQuoted = true;
            item.leading = pending;
            pending.clear();
            item.raw = lines.at(pos);
            ++pos;
            node->items.append(item);
        }
        if (irregular) {
            pos = startPos;
            pending.clear();
            node->items.clear();
            node->kind = YamlNode::Opaque;
            node->opaqueRest.clear();
            takeOpaqueBody(node, true);
            return;
        }
        node->quoteItems = node->items.isEmpty() ? true : anyQuoted;
    }

    bool parseNodes(int indent, QList<YamlNodePtr>* out) {
        while (true) {
            takeTrivia();
            if (pos >= lines.size()) return true;
            const QString current = text(pos);
            const int n = indentOf(current);
            if (n < current.size() && current.at(n) == QLatin1Char('\t'))
                return fail(pos, QStringLiteral("a tab is used for indentation"));
            if (n < indent) return true;
            if (n > indent)
                return fail(pos, QStringLiteral("unexpected indentation"));
            const QString rest = current.mid(indent);
            if (isItemStart(current, indent))
                return fail(pos, QStringLiteral(
                    "a \"- item\" line where a \"name:\" line was expected"));
            const int colon = rest.indexOf(QLatin1Char(':'));
            if (colon <= 0
                || (colon + 1 < rest.size()
                    && !rest.at(colon + 1).isSpace()))
                return fail(pos, QStringLiteral("not a \"name: value\" line"));
            YamlNodePtr node(new YamlNode);
            node->indent = indent;
            node->line = pos + 1;
            node->key = rest.left(colon);
            if (node->key != node->key.trimmed())
                return fail(pos, QStringLiteral("spaces around the name"));
            node->leading = pending;
            pending.clear();
            node->header = lines.at(pos);
            const QString afterColon = rest.mid(colon + 1);
            const QString value = afterColon.trimmed();
            ++pos;

            if (value.isEmpty()) {
                const int next = peekContent(pos);
                const QString nextText = next >= 0 ? text(next) : QString();
                const int nextIndent = next >= 0 ? indentOf(nextText) : -1;
                if (next >= 0 && nextIndent >= indent
                    && isItemStart(nextText, nextIndent)) {
                    node->kind = YamlNode::BlockList;
                    parseItems(node, nextIndent);
                } else if (next >= 0 && nextIndent > indent) {
                    node->kind = YamlNode::Map;
                    if (!parseNodes(nextIndent, &node->children)) return false;
                } else {
                    node->kind = YamlNode::Scalar;
                }
                out->append(node);
                continue;
            }

            bool understood = false;
            if (value.at(0) == QLatin1Char('[')) {
                QStringList items;
                QString comment;
                if (parseFlow(value, &items, &comment)) {
                    node->kind = YamlNode::FlowList;
                    node->flow = items;
                    node->comment = comment;
                    understood = true;
                }
            } else {
                QString scalar;
                QString comment;
                bool quoted = false;
                if (parseScalarText(value, &scalar, &quoted, &comment)) {
                    node->kind = YamlNode::Scalar;
                    node->scalar = scalar;
                    node->quoted = quoted;
                    node->comment = comment;
                    understood = true;
                }
            }
            // A value that runs on over deeper lines (folded text, a long
            // plain value) is kept exactly as written.
            const int next = peekContent(pos);
            const bool runsOn = next >= 0 && indentOf(text(next)) > indent;
            if (!understood || runsOn) {
                node->kind = YamlNode::Opaque;
                node->scalar.clear();
                node->flow.clear();
                node->comment.clear();
                node->quoted = false;
                node->opaqueRest = afterColon;
                takeOpaqueBody(node, false);
            }
            out->append(node);
        }
    }
};

void renderLines(const YamlNodePtr& node, bool crlf, bool withLeading,
                 QList<QByteArray>* out) {
    if (withLeading) out->append(node->leading);
    const QString pad(node->indent, QLatin1Char(' '));
    switch (node->kind) {
    case YamlNode::Scalar:
        if (!node->header.isEmpty()) {
            out->append(node->header);
        } else {
            QString text = pad + node->key + QLatin1Char(':');
            if (!node->scalar.isEmpty() || node->quoted)
                text += QLatin1Char(' ')
                        + formatScalar(node->scalar, node->quoted);
            out->append(newLine(text + commentSuffix(node->comment), crlf));
        }
        break;
    case YamlNode::FlowList:
        if (!node->header.isEmpty()) {
            out->append(node->header);
        } else {
            QStringList parts;
            for (const QString& value : node->flow)
                parts << formatFlowItem(value);
            out->append(newLine(pad + node->key + QStringLiteral(": [")
                                + parts.join(QStringLiteral(", "))
                                + QLatin1Char(']')
                                + commentSuffix(node->comment), crlf));
        }
        break;
    case YamlNode::BlockList: {
        if (!node->header.isEmpty())
            out->append(node->header);
        else
            out->append(newLine(pad + node->key + QLatin1Char(':'), crlf));
        int itemIndent = node->indent + 2;
        for (const YamlItem& item : node->items) {
            if (!item.raw.isEmpty()) {
                itemIndent = indentOf(lineText(item.raw));
                break;
            }
        }
        const QString itemPad(itemIndent, QLatin1Char(' '));
        for (const YamlItem& item : node->items) {
            out->append(item.leading);
            if (!item.raw.isEmpty()) {
                out->append(item.raw);
            } else {
                out->append(newLine(
                    itemPad + QStringLiteral("- ")
                    + formatScalar(item.value, node->quoteItems)
                    + commentSuffix(item.comment), crlf));
            }
        }
        break;
    }
    case YamlNode::Map:
        if (!node->header.isEmpty())
            out->append(node->header);
        else
            out->append(newLine(pad + node->key + QLatin1Char(':'), crlf));
        for (const YamlNodePtr& child : node->children)
            renderLines(child, crlf, true, out);
        out->append(node->trailing);
        break;
    case YamlNode::Opaque:
        if (!node->header.isEmpty())
            out->append(node->header);
        else
            out->append(newLine(pad + node->key + QLatin1Char(':')
                                + node->opaqueRest, crlf));
        out->append(node->body);
        break;
    }
}

QByteArray joinLines(const QList<QByteArray>& lines) {
    QByteArray bytes;
    for (int i = 0; i < lines.size(); ++i) {
        if (i > 0) bytes += '\n';
        bytes += lines.at(i);
    }
    return bytes;
}

} // namespace

YamlNodePtr YamlNode::child(const QString& name) const {
    for (const YamlNodePtr& node : children) {
        if (node->key == name) return node;
    }
    return YamlNodePtr();
}

int YamlNode::childIndex(const QString& name) const {
    for (int i = 0; i < children.size(); ++i) {
        if (children.at(i)->key == name) return i;
    }
    return -1;
}

QStringList YamlNode::listValues() const {
    QStringList values;
    if (kind == FlowList) {
        values = flow;
    } else if (kind == BlockList) {
        for (const YamlItem& item : items) values << item.value;
    } else if (kind == Scalar && !scalar.isEmpty()) {
        values << scalar;
    }
    return values;
}

bool YamlDocument::parse(const QByteArray& bytes, QString* error) {
    top.clear();
    tail.clear();
    crlf = bytes.contains("\r\n");
    const QList<QByteArray> lines = bytes.split('\n');
    Parser parser(lines);
    if (!parser.parseNodes(0, &top)) {
        if (error) *error = parser.error;
        top.clear();
        return false;
    }
    tail = parser.pending;
    return true;
}

QByteArray YamlDocument::render() const {
    QList<QByteArray> lines;
    for (const YamlNodePtr& node : top) renderLines(node, crlf, true, &lines);
    lines.append(tail);
    return joinLines(lines);
}

YamlNodePtr YamlDocument::topNode(const QString& key) const {
    for (const YamlNodePtr& node : top) {
        if (node->key == key) return node;
    }
    return YamlNodePtr();
}

QByteArray YamlDocument::renderNode(const YamlNodePtr& node, bool crlf,
                                    bool withLeading) {
    QList<QByteArray> lines;
    renderLines(node, crlf, withLeading, &lines);
    return joinLines(lines);
}

QJsonValue YamlDocument::nodeToJson(const YamlNodePtr& node) {
    switch (node->kind) {
    case YamlNode::Scalar:
        return node->scalar;
    case YamlNode::FlowList:
    case YamlNode::BlockList:
        return QJsonArray::fromStringList(node->listValues());
    case YamlNode::Map: {
        QJsonObject object;
        for (const YamlNodePtr& child : node->children)
            object.insert(child->key, nodeToJson(child));
        return object;
    }
    case YamlNode::Opaque:
        break;
    }
    return QStringLiteral("<kept as written>");
}

QJsonValue YamlDocument::toJson() const {
    QJsonObject object;
    for (const YamlNodePtr& node : top) object.insert(node->key, nodeToJson(node));
    return object;
}

YamlNodePtr makeNode(YamlNode::Kind kind, const QString& key, int indent) {
    YamlNodePtr node(new YamlNode);
    node->kind = kind;
    node->key = key;
    node->indent = indent;
    return node;
}

bool setScalar(const YamlNodePtr& node, const QString& value, bool quote) {
    if (node->kind == YamlNode::Scalar && node->scalar == value) return false;
    const bool wasQuoted = node->kind == YamlNode::Scalar && node->quoted;
    node->kind = YamlNode::Scalar;
    node->scalar = value;
    node->quoted = wasQuoted || quote;
    node->flow.clear();
    node->items.clear();
    node->children.clear();
    node->body.clear();
    node->header.clear();
    return true;
}

bool setList(const YamlNodePtr& node, const QStringList& values,
             bool preferBlock, bool quoteNew) {
    const bool isList = node->kind == YamlNode::FlowList
        || node->kind == YamlNode::BlockList;
    if (isList && node->listValues() == values) return false;
    if (node->kind == YamlNode::FlowList
        && !(node->flow.isEmpty() && preferBlock)) {
        node->flow = values;
        node->header.clear();
        return true;
    }
    if (node->kind == YamlNode::BlockList) {
        QList<YamlItem> old = node->items;
        QList<YamlItem> next;
        for (const QString& value : values) {
            int found = -1;
            for (int k = 0; k < old.size(); ++k) {
                if (old.at(k).value == value) {
                    found = k;
                    break;
                }
            }
            if (found >= 0) {
                next.append(old.takeAt(found));
            } else {
                YamlItem item;
                item.value = value;
                next.append(item);
            }
        }
        node->items = next;
        return true;
    }
    node->scalar.clear();
    node->quoted = false;
    node->comment.clear();
    node->flow.clear();
    node->items.clear();
    node->children.clear();
    node->body.clear();
    node->header.clear();
    if (preferBlock) {
        node->kind = YamlNode::BlockList;
        node->quoteItems = quoteNew;
        for (const QString& value : values) {
            YamlItem item;
            item.value = value;
            node->items.append(item);
        }
    } else {
        node->kind = YamlNode::FlowList;
        node->flow = values;
    }
    return true;
}

bool renameNode(const YamlNodePtr& node, const QString& key) {
    if (node->key == key) return false;
    node->key = key;
    node->header.clear();
    return true;
}

void removeNodeAt(QList<YamlNodePtr>* siblings, int index,
                  QList<QByteArray>* overflow) {
    const YamlNodePtr node = siblings->takeAt(index);
    bool hasComment = false;
    for (const QByteArray& raw : node->leading) {
        if (isComment(lineText(raw))) hasComment = true;
    }
    if (!hasComment) return;
    if (index < siblings->size()) {
        const YamlNodePtr next = siblings->at(index);
        next->leading = node->leading + next->leading;
    } else if (overflow) {
        *overflow = node->leading + *overflow;
    }
}

bool validKey(const QString& key, QString* why) {
    auto refuse = [why](const QString& text) {
        if (why) *why = text;
        return false;
    };
    if (key.isEmpty()) return refuse(QStringLiteral("the name is empty"));
    if (key != key.trimmed())
        return refuse(QStringLiteral("the name starts or ends with a space"));
    if (key.contains(QLatin1Char(':')))
        return refuse(QStringLiteral("the name may not contain a colon"));
    if (QStringLiteral("#[]{}-\"'&*!|>%@`?,").contains(key.at(0)))
        return refuse(QStringLiteral("the name may not start with %1")
                      .arg(key.at(0)));
    for (int i = 0; i < key.size(); ++i) {
        const QChar c = key.at(i);
        if (c == QLatin1Char('\t') || c == QLatin1Char('\n')
            || c == QLatin1Char('\r'))
            return refuse(QStringLiteral("the name contains a tab or line break"));
        if (c == QLatin1Char('#') && i > 0 && key.at(i - 1).isSpace())
            return refuse(QStringLiteral(
                "the name may not contain \" #\" (it starts a comment)"));
    }
    return true;
}

QString normalizeSpaces(const QString& text) {
    QString out;
    bool space = false;
    for (const QChar c : text) {
        if (c == QLatin1Char(' ') || c == QLatin1Char('\t')
            || c == QChar(0x00A0)) {
            space = true;
            continue;
        }
        if (c == QLatin1Char('\r') || c == QLatin1Char('\n')) continue;
        if (space && !out.isEmpty()) out += QLatin1Char(' ');
        space = false;
        out += c;
    }
    return out;
}

} // namespace DataEditor
