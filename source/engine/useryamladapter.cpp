#include "useryamladapter.h"

#include <QJsonArray>
#include <QLocale>
#include <QSet>
#include <QStringList>
#include <QVector>

#include <ryml.hpp>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <limits>

namespace GrayEngine {

UserYamlLimits::UserYamlLimits()
    : maximumSourceBytes(1024 * 1024),
      maximumDepth(64),
      maximumNodes(65536),
      maximumResolvedNodes(65536),
      maximumKeyBytes(4096),
      maximumScalarBytes(1024 * 1024),
      maximumParserBytes(16 * 1024 * 1024) {}

UserYamlDiagnostic::UserYamlDiagnostic()
    : line(0), column(0) {}

UserYamlParseStatistics::UserYamlParseStatistics()
    : sourceBytes(0),
      nodeCount(0),
      maximumDepth(0),
      parserPeakBytes(0),
      anchorCount(0),
      aliasCount(0) {}

UserYamlParseResult::UserYamlParseResult()
    : ok(false) {}

UserYamlEmitResult::UserYamlEmitResult()
    : ok(false) {}

namespace {

class AdapterFailure {
public:
    AdapterFailure(const QString &failureCode,
                   const QString &failureMessage,
                   int failureLine = 0,
                   int failureColumn = 0)
        : code(failureCode),
          message(failureMessage),
          line(failureLine),
          column(failureColumn) {}

    QString code;
    QString message;
    int line;
    int column;
};

struct AllocationState {
    AllocationState(quint64 maximum, const QString &source)
        : maximumBytes(maximum),
          currentBytes(0),
          peakBytes(0),
          sourceName(source),
          parser(nullptr) {}

    quint64 maximumBytes;
    quint64 currentBytes;
    quint64 peakBytes;
    QString sourceName;
    const ryml::Parser *parser;
};

QString fromSubstring(ryml::csubstr value) {
    return QString::fromUtf8(value.str, static_cast<int>(value.len));
}

QByteArray bytesFromSubstring(ryml::csubstr value) {
    return QByteArray(value.str, static_cast<int>(value.len));
}

QString cleanLibraryMessage(ryml::csubstr value) {
    QString message = fromSubstring(value).trimmed();
    const int newline = message.indexOf(QLatin1Char('\n'));
    if (newline >= 0)
        message.truncate(newline);
    if (message.size() > 240)
        message = message.left(237) + QStringLiteral("...");
    return message.isEmpty() ? QStringLiteral("Invalid YAML") : message;
}

int diagnosticCoordinate(size_t coordinate) {
    if (coordinate == ryml::npos)
        return 0;
    const size_t oneBased = coordinate + 1;
    return oneBased > static_cast<size_t>(std::numeric_limits<int>::max())
            ? std::numeric_limits<int>::max()
            : static_cast<int>(oneBased);
}

void *yamlAllocate(size_t length, void *, void *userData) {
    AllocationState *state = static_cast<AllocationState *>(userData);
    if (length > state->maximumBytes ||
            state->currentBytes > state->maximumBytes - length) {
        throw AdapterFailure(
                QStringLiteral("allocation_limit"),
                QStringLiteral("YAML parser memory limit exceeded"));
    }

    void *memory = std::malloc(length);
    if (!memory)
        throw AdapterFailure(QStringLiteral("allocation_failed"),
                             QStringLiteral("YAML parser allocation failed"));
    state->currentBytes += static_cast<quint64>(length);
    state->peakBytes = std::max(state->peakBytes, state->currentBytes);
    return memory;
}

void yamlFree(void *memory, size_t length, void *userData) {
    AllocationState *state = static_cast<AllocationState *>(userData);
    const quint64 released = static_cast<quint64>(length);
    state->currentBytes = released <= state->currentBytes
            ? state->currentBytes - released : 0;
    std::free(memory);
}

[[noreturn]] void yamlBasicError(ryml::csubstr message,
                                 const ryml::ErrorDataBasic &error,
                                 void *) {
    throw AdapterFailure(
            QStringLiteral("syntax_error"), cleanLibraryMessage(message),
            diagnosticCoordinate(error.location.line),
            diagnosticCoordinate(error.location.col));
}

[[noreturn]] void yamlParseError(ryml::csubstr message,
                                 const ryml::ErrorDataParse &error,
                                 void *) {
    const QString cleaned = cleanLibraryMessage(message);
    const QString code = cleaned.contains(
            QStringLiteral("containers as keys"), Qt::CaseInsensitive)
            ? QStringLiteral("non_scalar_key")
            : QStringLiteral("syntax_error");
    throw AdapterFailure(
            code, cleaned,
            diagnosticCoordinate(error.ymlloc.line),
            diagnosticCoordinate(error.ymlloc.col));
}

[[noreturn]] void yamlVisitError(ryml::csubstr message,
                                 const ryml::ErrorDataVisit &error,
                                 void *userData) {
    AllocationState *state = static_cast<AllocationState *>(userData);
    int line = 0;
    int column = 0;
    if (state->parser && error.tree && error.node != ryml::NONE) {
        const ryml::Location location = error.tree->location(
                *state->parser, error.node);
        line = diagnosticCoordinate(location.line);
        column = diagnosticCoordinate(location.col);
    }
    throw AdapterFailure(
            QStringLiteral("alias_resolution_error"),
            cleanLibraryMessage(message), line, column);
}

ryml::Callbacks callbacksFor(AllocationState *state) {
    ryml::Callbacks callbacks;
    return callbacks.set_user_data(state)
            .set_allocate(&yamlAllocate)
            .set_free(&yamlFree)
            .set_error_basic(&yamlBasicError)
            .set_error_parse(&yamlParseError)
            .set_error_visit(&yamlVisitError);
}

ryml::Location nodeLocation(const ryml::Tree &tree,
                            const ryml::Parser &parser,
                            ryml::id_type node) {
    return tree.location(parser, node);
}

[[noreturn]] void failAtNode(const QString &code,
                             const QString &message,
                             const ryml::Tree &tree,
                             const ryml::Parser &parser,
                             ryml::id_type node) {
    const ryml::Location location = nodeLocation(tree, parser, node);
    throw AdapterFailure(code, message,
                         diagnosticCoordinate(location.line),
                         diagnosticCoordinate(location.col));
}

quint64 addBounded(quint64 left, quint64 right, quint64 maximum) {
    if (left > maximum || right > maximum || left > maximum - right)
        return maximum + 1;
    return left + right;
}

quint64 expandedNodeSize(
        const ryml::Tree &tree,
        ryml::id_type node,
        const QHash<QByteArray, ryml::id_type> &anchors,
        QHash<ryml::id_type, quint64> *memo,
        QSet<ryml::id_type> *visiting,
        quint64 maximum,
        quint64 maximumDepth) {
    if (memo->contains(node))
        return memo->value(node);
    if (visiting->contains(node))
        throw AdapterFailure(QStringLiteral("cyclic_alias"),
                             QStringLiteral("YAML aliases form a cycle"));
    if (static_cast<quint64>(visiting->size()) >= maximumDepth)
        throw AdapterFailure(QStringLiteral("alias_expansion_limit"),
                             QStringLiteral("YAML alias expansion depth limit exceeded"));

    visiting->insert(node);
    quint64 total = 1;
    if (tree.is_val_ref(node)) {
        const QByteArray name = bytesFromSubstring(tree.val_ref(node));
        if (!anchors.contains(name))
            throw AdapterFailure(QStringLiteral("unresolved_alias"),
                                 QStringLiteral("YAML alias has no matching anchor"));
        total = expandedNodeSize(tree, anchors.value(name), anchors,
                                 memo, visiting, maximum, maximumDepth);
    } else if (tree.is_key_ref(node)) {
        const QByteArray name = bytesFromSubstring(tree.key_ref(node));
        if (!anchors.contains(name))
            throw AdapterFailure(QStringLiteral("unresolved_alias"),
                                 QStringLiteral("YAML alias has no matching anchor"));
        total = addBounded(
                total,
                expandedNodeSize(tree, anchors.value(name), anchors,
                                 memo, visiting, maximum, maximumDepth),
                maximum);
    }

    if (!tree.is_val_ref(node)) {
        for (ryml::id_type child = tree.first_child(node);
             child != ryml::NONE;
             child = tree.next_sibling(child)) {
            total = addBounded(
                    total,
                    expandedNodeSize(tree, child, anchors, memo,
                                     visiting, maximum, maximumDepth),
                    maximum);
            if (total > maximum)
                break;
        }
    }
    visiting->remove(node);
    memo->insert(node, total);
    return total;
}

void collectAndValidateUnresolvedTree(
        const ryml::Tree &tree,
        const ryml::Parser &parser,
        const UserYamlLimits &limits,
        UserYamlParseStatistics *stats,
        ryml::id_type root) {
    if (static_cast<quint64>(tree.size()) > limits.maximumNodes) {
        throw AdapterFailure(QStringLiteral("maximum_nodes"),
                             QStringLiteral("YAML node limit exceeded"));
    }

    QHash<QByteArray, ryml::id_type> anchors;
    for (ryml::id_type node = 0; node < tree.size(); ++node) {
        if (tree.has_key(node)) {
            const ryml::csubstr key = tree.key(node);
            if (static_cast<quint64>(key.len) > limits.maximumKeyBytes)
                failAtNode(QStringLiteral("key_too_large"),
                           QStringLiteral("YAML key is too large"),
                           tree, parser, node);
            if (key.empty() && tree.num_children(node) > 0)
                failAtNode(QStringLiteral("non_scalar_key"),
                           QStringLiteral("YAML mapping keys must be scalars"),
                           tree, parser, node);
        }
        if (tree.has_val(node) &&
                static_cast<quint64>(tree.val(node).len) > limits.maximumScalarBytes) {
            failAtNode(QStringLiteral("scalar_too_large"),
                       QStringLiteral("YAML scalar is too large"),
                       tree, parser, node);
        }

        if (tree.has_key_anchor(node) || tree.has_val_anchor(node)) {
            const QByteArray name = tree.has_val_anchor(node)
                    ? bytesFromSubstring(tree.val_anchor(node))
                    : bytesFromSubstring(tree.key_anchor(node));
            if (anchors.contains(name))
                failAtNode(QStringLiteral("duplicate_anchor"),
                           QStringLiteral("YAML anchor names must be unique"),
                           tree, parser, node);
            anchors.insert(name, node);
            ++stats->anchorCount;
        }
        if (tree.is_ref(node))
            ++stats->aliasCount;
    }

    QHash<ryml::id_type, quint64> memo;
    QSet<ryml::id_type> visiting;
    const quint64 resolvedNodes = expandedNodeSize(
            tree, root, anchors, &memo, &visiting,
            limits.maximumResolvedNodes, limits.maximumDepth);
    if (resolvedNodes > limits.maximumResolvedNodes) {
        throw AdapterFailure(QStringLiteral("alias_expansion_limit"),
                             QStringLiteral("YAML alias expansion limit exceeded"));
    }
}

void validateMapKeys(const ryml::Tree &tree,
                     const ryml::Parser &parser,
                     ryml::id_type node) {
    QVector<ryml::id_type> pending;
    pending.append(node);
    while (!pending.isEmpty()) {
        const ryml::id_type current = pending.takeLast();
        if (tree.is_map(current)) {
            QHash<QByteArray, ryml::id_type> seen;
            for (ryml::id_type child = tree.first_child(current);
                 child != ryml::NONE;
                 child = tree.next_sibling(child)) {
                if (!tree.has_key(child))
                    failAtNode(QStringLiteral("non_scalar_key"),
                               QStringLiteral("YAML mapping keys must be scalars"),
                               tree, parser, child);
                const QByteArray key = bytesFromSubstring(tree.key(child));
                if (seen.contains(key))
                    failAtNode(QStringLiteral("duplicate_key"),
                               QStringLiteral("Duplicate YAML mapping key"),
                               tree, parser, child);
                seen.insert(key, child);
            }
        }
        for (ryml::id_type child = tree.first_child(current);
             child != ryml::NONE;
             child = tree.next_sibling(child)) {
            pending.append(child);
        }
    }
}

quint64 measureDepth(const ryml::Tree &tree,
                     ryml::id_type root,
                     quint64 maximum) {
    struct PendingNode {
        ryml::id_type node;
        quint64 depth;
    };
    QVector<PendingNode> pending;
    pending.append(PendingNode{root, 1});
    quint64 deepest = 0;
    while (!pending.isEmpty()) {
        const PendingNode current = pending.takeLast();
        deepest = std::max(deepest, current.depth);
        if (current.depth > maximum)
            return current.depth;
        for (ryml::id_type child = tree.first_child(current.node);
             child != ryml::NONE;
             child = tree.next_sibling(child)) {
            pending.append(PendingNode{child, current.depth + 1});
        }
    }
    return deepest;
}

bool tagEquals(ryml::csubstr tag, const char *shortName, const char *longName) {
    return tag == ryml::to_csubstr(shortName) ||
            tag == ryml::to_csubstr(longName);
}

void validateKeyTag(const ryml::Tree &tree,
                    const ryml::Parser &parser,
                    ryml::id_type node) {
    if (!tree.has_key_tag(node))
        return;
    const ryml::csubstr tag = tree.key_tag(node);
    if (!tagEquals(tag, "!!str", "tag:yaml.org,2002:str"))
        failAtNode(QStringLiteral("unsupported_tag"),
                   QStringLiteral("Unsupported YAML key tag"),
                   tree, parser, node);
}

QString scalarText(const ryml::Tree &tree, ryml::id_type node) {
    return fromSubstring(tree.val(node));
}

bool parseExactInteger(const QString &text, double *value, bool *outOfRange) {
    *outOfRange = false;
    if (text.isEmpty())
        return false;
    int index = 0;
    bool negative = false;
    if (text.at(index) == QLatin1Char('+') || text.at(index) == QLatin1Char('-')) {
        negative = text.at(index) == QLatin1Char('-');
        ++index;
    }
    int base = 10;
    if (text.mid(index, 2).compare(QStringLiteral("0x"), Qt::CaseInsensitive) == 0) {
        base = 16;
        index += 2;
    } else if (text.mid(index, 2).compare(QStringLiteral("0o"), Qt::CaseInsensitive) == 0) {
        base = 8;
        index += 2;
    }
    if (index >= text.size())
        return false;

    const quint64 maximumExact = Q_UINT64_C(9007199254740991);
    quint64 magnitude = 0;
    for (; index < text.size(); ++index) {
        const QChar character = text.at(index);
        int digit = -1;
        if (character >= QLatin1Char('0') && character <= QLatin1Char('9'))
            digit = character.unicode() - QLatin1Char('0').unicode();
        else if (character >= QLatin1Char('a') && character <= QLatin1Char('f'))
            digit = 10 + character.unicode() - QLatin1Char('a').unicode();
        else if (character >= QLatin1Char('A') && character <= QLatin1Char('F'))
            digit = 10 + character.unicode() - QLatin1Char('A').unicode();
        if (digit < 0 || digit >= base)
            return false;
        if (magnitude > (maximumExact - static_cast<quint64>(digit)) /
                static_cast<quint64>(base)) {
            *outOfRange = true;
            return true;
        }
        magnitude = magnitude * static_cast<quint64>(base) +
                static_cast<quint64>(digit);
    }
    *value = negative ? -static_cast<double>(magnitude)
                      : static_cast<double>(magnitude);
    return true;
}

bool looksLikeFloat(const QString &text) {
    if (text.isEmpty())
        return false;
    bool hasDigit = false;
    bool hasFloatMarker = false;
    for (int index = 0; index < text.size(); ++index) {
        const QChar character = text.at(index);
        if (character.isDigit()) {
            hasDigit = true;
        } else if (character == QLatin1Char('.') ||
                   character == QLatin1Char('e') ||
                   character == QLatin1Char('E')) {
            hasFloatMarker = true;
        } else if ((character == QLatin1Char('+') || character == QLatin1Char('-')) &&
                   (index == 0 || text.at(index - 1) == QLatin1Char('e') ||
                    text.at(index - 1) == QLatin1Char('E'))) {
            continue;
        } else {
            return false;
        }
    }
    return hasDigit && hasFloatMarker;
}

QJsonValue convertScalar(const ryml::Tree &tree,
                         const ryml::Parser &parser,
                         ryml::id_type node) {
    validateKeyTag(tree, parser, node);
    const QString text = scalarText(tree, node);
    const bool quoted = tree.is_val_quoted(node);

    QString explicitType;
    if (tree.has_val_tag(node)) {
        const ryml::csubstr tag = tree.val_tag(node);
        if (tagEquals(tag, "!!str", "tag:yaml.org,2002:str"))
            explicitType = QStringLiteral("str");
        else if (tagEquals(tag, "!!null", "tag:yaml.org,2002:null"))
            explicitType = QStringLiteral("null");
        else if (tagEquals(tag, "!!bool", "tag:yaml.org,2002:bool"))
            explicitType = QStringLiteral("bool");
        else if (tagEquals(tag, "!!int", "tag:yaml.org,2002:int"))
            explicitType = QStringLiteral("int");
        else if (tagEquals(tag, "!!float", "tag:yaml.org,2002:float"))
            explicitType = QStringLiteral("float");
        else
            failAtNode(QStringLiteral("unsupported_tag"),
                       QStringLiteral("Unsupported YAML value tag"),
                       tree, parser, node);
    }

    if (explicitType == QStringLiteral("str") ||
            (quoted && explicitType.isEmpty()))
        return QJsonValue(text);

    const QString lower = text.toLower();
    if (explicitType == QStringLiteral("null") ||
            (explicitType.isEmpty() &&
             (text.isEmpty() || lower == QStringLiteral("null") ||
              text == QStringLiteral("~"))))
        return QJsonValue(QJsonValue::Null);

    if (lower == QStringLiteral(".inf") || lower == QStringLiteral("+.inf") ||
            lower == QStringLiteral("-.inf") || lower == QStringLiteral(".nan")) {
        failAtNode(QStringLiteral("non_finite_number"),
                   QStringLiteral("Non-finite numbers are not supported"),
                   tree, parser, node);
    }

    if (explicitType == QStringLiteral("bool") || explicitType.isEmpty()) {
        if (lower == QStringLiteral("true"))
            return QJsonValue(true);
        if (lower == QStringLiteral("false"))
            return QJsonValue(false);
        if (explicitType == QStringLiteral("bool"))
            failAtNode(QStringLiteral("invalid_scalar"),
                       QStringLiteral("Invalid YAML boolean"),
                       tree, parser, node);
    }

    double number = 0.0;
    bool outOfRange = false;
    if (explicitType == QStringLiteral("int") || explicitType.isEmpty()) {
        const bool integer = parseExactInteger(text, &number, &outOfRange);
        if (integer && outOfRange)
            failAtNode(QStringLiteral("integer_out_of_range"),
                       QStringLiteral("Integer exceeds the exact JSON range"),
                       tree, parser, node);
        if (integer)
            return QJsonValue(number);
        if (explicitType == QStringLiteral("int"))
            failAtNode(QStringLiteral("invalid_scalar"),
                       QStringLiteral("Invalid YAML integer"),
                       tree, parser, node);
    }

    if (explicitType == QStringLiteral("float") ||
            (explicitType.isEmpty() && looksLikeFloat(text))) {
        bool valid = false;
        number = QLocale::c().toDouble(text, &valid);
        if (!valid)
            failAtNode(QStringLiteral("invalid_scalar"),
                       QStringLiteral("Invalid YAML number"),
                       tree, parser, node);
        if (!std::isfinite(number))
            failAtNode(QStringLiteral("non_finite_number"),
                       QStringLiteral("Non-finite numbers are not supported"),
                       tree, parser, node);
        return QJsonValue(number);
    }

    return QJsonValue(text);
}

QJsonValue convertNode(const ryml::Tree &tree,
                       const ryml::Parser &parser,
                       ryml::id_type node) {
    validateKeyTag(tree, parser, node);
    if (tree.has_val_tag(node) && (tree.is_map(node) || tree.is_seq(node))) {
        const ryml::csubstr tag = tree.val_tag(node);
        const bool valid = tree.is_map(node)
                ? tagEquals(tag, "!!map", "tag:yaml.org,2002:map")
                : tagEquals(tag, "!!seq", "tag:yaml.org,2002:seq");
        if (!valid)
            failAtNode(QStringLiteral("unsupported_tag"),
                       QStringLiteral("Unsupported YAML container tag"),
                       tree, parser, node);
    }

    if (tree.is_map(node)) {
        QJsonObject object;
        for (ryml::id_type child = tree.first_child(node);
             child != ryml::NONE;
             child = tree.next_sibling(child)) {
            object.insert(fromSubstring(tree.key(child)),
                          convertNode(tree, parser, child));
        }
        return object;
    }
    if (tree.is_seq(node)) {
        QJsonArray array;
        for (ryml::id_type child = tree.first_child(node);
             child != ryml::NONE;
             child = tree.next_sibling(child)) {
            array.append(convertNode(tree, parser, child));
        }
        return array;
    }
    if (!tree.has_val(node))
        return QJsonValue(QJsonValue::Null);
    return convertScalar(tree, parser, node);
}

bool isPlainSafe(const QString &text, bool key) {
    if (text.isEmpty())
        return false;
    const QString lower = text.toLower();
    if (!key && (lower == QStringLiteral("null") ||
                 lower == QStringLiteral("true") ||
                 lower == QStringLiteral("false") ||
                 lower == QStringLiteral(".inf") ||
                 lower == QStringLiteral(".nan") ||
                 text == QStringLiteral("~")))
        return false;
    const QString indicators = QStringLiteral("-?:,[]{}#&*!|>'\"%@`");
    if (indicators.contains(text.at(0)))
        return false;
    for (int index = 0; index < text.size(); ++index) {
        const QChar character = text.at(index);
        if (character.unicode() < 0x20 || character == QLatin1Char('\n') ||
                character == QLatin1Char('\r') || character == QLatin1Char('\t'))
            return false;
        if (character == QLatin1Char('#') &&
                (index == 0 || text.at(index - 1).isSpace()))
            return false;
        if (character == QLatin1Char(':') &&
                (index + 1 == text.size() || text.at(index + 1).isSpace()))
            return false;
    }
    double ignored = 0.0;
    bool outOfRange = false;
    if (!key && (parseExactInteger(text, &ignored, &outOfRange) ||
                 looksLikeFloat(text)))
        return false;
    return true;
}

QByteArray quoteYaml(const QString &text) {
    QByteArray output("\"");
    const QByteArray utf8 = text.toUtf8();
    for (int index = 0; index < utf8.size(); ++index) {
        const unsigned char character = static_cast<unsigned char>(utf8.at(index));
        switch (character) {
        case '\\': output += "\\\\"; break;
        case '\"': output += "\\\""; break;
        case '\n': output += "\\n"; break;
        case '\r': output += "\\r"; break;
        case '\t': output += "\\t"; break;
        default:
            if (character < 0x20) {
                const char hex[] = "0123456789ABCDEF";
                output += "\\x";
                output += hex[(character >> 4) & 0x0f];
                output += hex[character & 0x0f];
            } else {
                output += static_cast<char>(character);
            }
        }
    }
    output += '\"';
    return output;
}

struct EmitContext {
    explicit EmitContext(const UserYamlLimits &configuredLimits)
        : limits(configuredLimits), nodeCount(0) {}

    const UserYamlLimits &limits;
    QByteArray output;
    quint64 nodeCount;
};

void appendOutput(EmitContext *context, const QByteArray &bytes) {
    const quint64 current = static_cast<quint64>(context->output.size());
    const quint64 addition = static_cast<quint64>(bytes.size());
    if (current > context->limits.maximumSourceBytes ||
            addition > context->limits.maximumSourceBytes - current) {
        throw AdapterFailure(QStringLiteral("output_too_large"),
                             QStringLiteral("Serialized YAML exceeds the configured size limit"));
    }
    context->output += bytes;
}

void appendIndentation(EmitContext *context, int depth) {
    const quint64 bytes = static_cast<quint64>(depth) * 2;
    if (bytes > context->limits.maximumSourceBytes ||
            bytes > static_cast<quint64>(std::numeric_limits<int>::max())) {
        throw AdapterFailure(QStringLiteral("output_too_large"),
                             QStringLiteral("Serialized YAML exceeds the configured size limit"));
    }
    appendOutput(context, QByteArray(static_cast<int>(bytes), ' '));
}

void noteEmittedNode(EmitContext *context, quint64 depth) {
    if (depth > context->limits.maximumDepth) {
        throw AdapterFailure(QStringLiteral("maximum_depth"),
                             QStringLiteral("YAML nesting depth limit exceeded"));
    }
    if (context->nodeCount >= context->limits.maximumNodes) {
        throw AdapterFailure(QStringLiteral("maximum_nodes"),
                             QStringLiteral("YAML node limit exceeded"));
    }
    ++context->nodeCount;
}

QByteArray emitScalar(const QJsonValue &value,
                      const UserYamlLimits &limits) {
    if (value.isNull())
        return QByteArray("null");
    if (value.isBool())
        return value.toBool() ? QByteArray("true") : QByteArray("false");
    if (value.isDouble()) {
        const double number = value.toDouble();
        if (!std::isfinite(number))
            throw AdapterFailure(QStringLiteral("non_finite_number"),
                                 QStringLiteral("Cannot save a non-finite number"));
        return QByteArray::number(number, 'g', 17);
    }
    if (value.isString()) {
        const QString text = value.toString();
        if (static_cast<quint64>(text.toUtf8().size()) > limits.maximumScalarBytes) {
            throw AdapterFailure(QStringLiteral("scalar_too_large"),
                                 QStringLiteral("YAML scalar is too large"));
        }
        return isPlainSafe(text, false) ? text.toUtf8() : quoteYaml(text);
    }
    throw AdapterFailure(QStringLiteral("unsupported_value"),
                         QStringLiteral("Cannot save an unsupported JSON value"));
}

void emitObject(const QJsonObject &object, int indentationDepth,
                quint64 nodeDepth, EmitContext *context);
void emitArray(const QJsonArray &array, int indentationDepth,
               quint64 nodeDepth, EmitContext *context);

void emitNestedValue(const QJsonValue &value, int indentationDepth,
                     quint64 nodeDepth, EmitContext *context) {
    noteEmittedNode(context, nodeDepth);
    if (value.isObject()) {
        const QJsonObject object = value.toObject();
        if (object.isEmpty())
            appendOutput(context, QByteArray("{}\n"));
        else {
            appendOutput(context, QByteArray("\n"));
            emitObject(object, indentationDepth, nodeDepth, context);
        }
    } else if (value.isArray()) {
        const QJsonArray array = value.toArray();
        if (array.isEmpty())
            appendOutput(context, QByteArray("[]\n"));
        else {
            appendOutput(context, QByteArray("\n"));
            emitArray(array, indentationDepth, nodeDepth, context);
        }
    } else {
        appendOutput(context, emitScalar(value, context->limits));
        appendOutput(context, QByteArray("\n"));
    }
}

void emitObject(const QJsonObject &object, int indentationDepth,
                quint64 nodeDepth, EmitContext *context) {
    QStringList keys = object.keys();
    std::sort(keys.begin(), keys.end());
    for (const QString &key : keys) {
        const QByteArray keyBytes = key.toUtf8();
        if (static_cast<quint64>(keyBytes.size()) >
                context->limits.maximumKeyBytes) {
            throw AdapterFailure(QStringLiteral("key_too_large"),
                                 QStringLiteral("YAML key is too large"));
        }
        appendIndentation(context, indentationDepth);
        appendOutput(context, isPlainSafe(key, true) ? keyBytes : quoteYaml(key));
        appendOutput(context, QByteArray(": "));
        emitNestedValue(object.value(key), indentationDepth + 1,
                        nodeDepth + 1, context);
    }
}

void emitArray(const QJsonArray &array, int indentationDepth,
               quint64 nodeDepth, EmitContext *context) {
    for (const QJsonValue &value : array) {
        appendIndentation(context, indentationDepth);
        appendOutput(context, QByteArray("- "));
        emitNestedValue(value, indentationDepth + 1,
                        nodeDepth + 1, context);
    }
}

UserYamlDiagnostic diagnosticFrom(const AdapterFailure &failure,
                                  const QString &sourceName) {
    UserYamlDiagnostic diagnostic;
    diagnostic.code = failure.code;
    diagnostic.message = failure.message;
    diagnostic.sourceName = sourceName;
    diagnostic.line = failure.line;
    diagnostic.column = failure.column;
    return diagnostic;
}

} // namespace

UserYamlParseResult UserYamlAdapter::parse(
        const QByteArray &source,
        const QString &sourceName,
        const UserYamlLimits &limits) {
    UserYamlParseResult result;
    result.stats.sourceBytes = static_cast<quint64>(source.size());
    if (result.stats.sourceBytes > limits.maximumSourceBytes) {
        result.diagnostic = diagnosticFrom(
                AdapterFailure(QStringLiteral("source_too_large"),
                               QStringLiteral("YAML source is too large")),
                sourceName);
        return result;
    }
    if (source.trimmed().isEmpty()) {
        result.diagnostic = diagnosticFrom(
                AdapterFailure(QStringLiteral("empty_document"),
                               QStringLiteral("YAML document is empty")),
                sourceName);
        return result;
    }

    AllocationState allocation(limits.maximumParserBytes, sourceName);
    try {
        const ryml::Callbacks callbacks = callbacksFor(&allocation);
        ryml::EventHandlerTree eventHandler(callbacks);
        ryml::Parser parser(
                &eventHandler, ryml::ParserOptions().locations(true));
        allocation.parser = &parser;
        ryml::Tree tree(callbacks);
        QByteArray mutableSource = source;
        const QByteArray sourceNameUtf8 = sourceName.toUtf8();
        ryml::parse_in_place(
                &parser,
                ryml::csubstr(sourceNameUtf8.constData(),
                             static_cast<size_t>(sourceNameUtf8.size())),
                ryml::substr(mutableSource.data(),
                             static_cast<size_t>(mutableSource.size())),
                &tree);

        ryml::id_type root = tree.root_id();
        if (tree.is_stream(root)) {
            const ryml::id_type documents = tree.num_children(root);
            if (documents == 0)
                throw AdapterFailure(QStringLiteral("empty_document"),
                                     QStringLiteral("YAML document is empty"));
            if (documents != 1)
                throw AdapterFailure(QStringLiteral("multiple_documents"),
                                     QStringLiteral("Exactly one YAML document is required"));
            root = tree.first_child(root);
        }
        if (!tree.is_map(root))
            failAtNode(QStringLiteral("root_not_mapping"),
                       QStringLiteral("YAML root must be a mapping"),
                       tree, parser, root);

        if (static_cast<quint64>(tree.size()) > limits.maximumNodes)
            throw AdapterFailure(QStringLiteral("maximum_nodes"),
                                 QStringLiteral("YAML node limit exceeded"));
        quint64 maximumDepth = measureDepth(tree, root, limits.maximumDepth);
        if (maximumDepth > limits.maximumDepth)
            throw AdapterFailure(QStringLiteral("maximum_depth"),
                                 QStringLiteral("YAML nesting depth limit exceeded"));

        validateMapKeys(tree, parser, root);
        collectAndValidateUnresolvedTree(tree, parser, limits,
                                         &result.stats, root);
        tree.resolve();
        if (static_cast<quint64>(tree.size()) > limits.maximumResolvedNodes)
            throw AdapterFailure(QStringLiteral("alias_expansion_limit"),
                                 QStringLiteral("YAML alias expansion limit exceeded"));
        validateMapKeys(tree, parser, root);

        maximumDepth = measureDepth(tree, root, limits.maximumDepth);
        if (maximumDepth > limits.maximumDepth)
            throw AdapterFailure(QStringLiteral("maximum_depth"),
                                 QStringLiteral("YAML nesting depth limit exceeded"));

        result.stats.nodeCount = static_cast<quint64>(tree.size());
        result.stats.maximumDepth = maximumDepth;
        result.document = convertNode(tree, parser, root).toObject();
        result.stats.parserPeakBytes = allocation.peakBytes;
        result.ok = true;
        return result;
    } catch (const AdapterFailure &failure) {
        result.stats.parserPeakBytes = allocation.peakBytes;
        result.diagnostic = diagnosticFrom(failure, sourceName);
        return result;
    } catch (const std::exception &) {
        result.stats.parserPeakBytes = allocation.peakBytes;
        result.diagnostic = diagnosticFrom(
                AdapterFailure(QStringLiteral("parser_failure"),
                               QStringLiteral("YAML parser failed safely")),
                sourceName);
        return result;
    } catch (...) {
        result.stats.parserPeakBytes = allocation.peakBytes;
        result.diagnostic = diagnosticFrom(
                AdapterFailure(QStringLiteral("parser_failure"),
                               QStringLiteral("YAML parser failed safely")),
                sourceName);
        return result;
    }
}

UserYamlEmitResult UserYamlAdapter::emitYaml(
        const QJsonObject &document,
        const UserYamlLimits &limits) {
    UserYamlEmitResult result;
    try {
        EmitContext context(limits);
        noteEmittedNode(&context, 1);
        if (document.isEmpty())
            appendOutput(&context, QByteArray("{}\n"));
        else
            emitObject(document, 0, 1, &context);
        result.yaml = context.output;
        result.ok = true;
    } catch (const AdapterFailure &failure) {
        result.diagnostic = diagnosticFrom(failure, QString());
    } catch (...) {
        result.diagnostic = diagnosticFrom(
                AdapterFailure(QStringLiteral("emit_failure"),
                               QStringLiteral("YAML serialization failed safely")),
                QString());
    }
    return result;
}

} // namespace GrayEngine
