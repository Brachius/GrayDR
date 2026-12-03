#include <QtTest>

#include <QJsonArray>
#include <QJsonObject>

#include "useryamladapter.h"

using namespace GrayEngine;

class EngineUserYamlTest : public QObject {
    Q_OBJECT

private slots:
    void parsesStandardYaml12Values();
    void resolvesBoundedAnchorsAndMergeKeys();
    void rejectsDuplicateAndComplexKeys();
    void rejectsMalformedYamlWithoutThrowing();
    void rejectsUnresolvedAndExpandingAliases();
    void enforcesStructuralAndByteLimits();
    void rejectsMultipleDocumentsAndNonMappingRoots();
    void rejectsUnsafeNumericAndTaggedValues();
    void emitsDeterministicCanonicalYaml();
    void enforcesEmitLimitsBeforePublication();
    void reportsBoundedParserStatistics();
};

void EngineUserYamlTest::parsesStandardYaml12Values() {
    const QByteArray source =
            "schema_version: 1\n"
            "enabled: true\n"
            "disabled: false\n"
            "nothing: null\n"
            "tilde_null: ~\n"
            "ratio: 1.5\n"
            "yes_is_text: yes\n"
            "quoted_true: 'true'\n"
            "unicode: \"Matza \\u2605\"\n"
            "paths: [one, two]\n"
            "nested:\n"
            "  hometown: Crossing\n";

    const UserYamlParseResult result =
            UserYamlAdapter::parse(source, QStringLiteral("engine.yaml"));

    QVERIFY2(result.ok, qPrintable(result.diagnostic.message));
    QCOMPARE(result.document.value(QStringLiteral("schema_version")).toDouble(), 1.0);
    QCOMPARE(result.document.value(QStringLiteral("enabled")).toBool(), true);
    QCOMPARE(result.document.value(QStringLiteral("disabled")).toBool(), false);
    QVERIFY(result.document.value(QStringLiteral("nothing")).isNull());
    QVERIFY(result.document.value(QStringLiteral("tilde_null")).isNull());
    QCOMPARE(result.document.value(QStringLiteral("ratio")).toDouble(), 1.5);
    QCOMPARE(result.document.value(QStringLiteral("yes_is_text")).toString(),
             QStringLiteral("yes"));
    QCOMPARE(result.document.value(QStringLiteral("quoted_true")).toString(),
             QStringLiteral("true"));
    QCOMPARE(result.document.value(QStringLiteral("unicode")).toString(),
             QString::fromUtf8("Matza \xE2\x98\x85"));
    QCOMPARE(result.document.value(QStringLiteral("paths")).toArray().size(), 2);
    QCOMPARE(result.document.value(QStringLiteral("nested")).toObject()
             .value(QStringLiteral("hometown")).toString(),
             QStringLiteral("Crossing"));
}

void EngineUserYamlTest::resolvesBoundedAnchorsAndMergeKeys() {
    const QByteArray source =
            "defaults: &defaults\n"
            "  hometown: Crossing\n"
            "  enabled: true\n"
            "characters:\n"
            "  Luxur:\n"
            "    <<: *defaults\n"
            "    enabled: false\n";

    const UserYamlParseResult result =
            UserYamlAdapter::parse(source, QStringLiteral("engine.yaml"));

    QVERIFY2(result.ok, qPrintable(result.diagnostic.message));
    const QJsonObject luxur = result.document.value(QStringLiteral("characters"))
            .toObject().value(QStringLiteral("Luxur")).toObject();
    QCOMPARE(luxur.value(QStringLiteral("hometown")).toString(),
             QStringLiteral("Crossing"));
    QCOMPARE(luxur.value(QStringLiteral("enabled")).toBool(), false);
    QCOMPARE(result.stats.anchorCount, quint64(1));
    QCOMPARE(result.stats.aliasCount, quint64(1));
}

void EngineUserYamlTest::rejectsDuplicateAndComplexKeys() {
    UserYamlParseResult result = UserYamlAdapter::parse(
            QByteArray("characters:\n  Luxur: one\n  Luxur: two\n"),
            QStringLiteral("duplicate.yaml"));
    QVERIFY(!result.ok);
    QCOMPARE(result.diagnostic.code, QStringLiteral("duplicate_key"));
    QCOMPARE(result.diagnostic.sourceName, QStringLiteral("duplicate.yaml"));
    QVERIFY(result.diagnostic.line >= 2);
    QVERIFY(result.diagnostic.column >= 1);

    result = UserYamlAdapter::parse(
            QByteArray("? [Luxur, setup]\n: value\n"),
            QStringLiteral("complex-key.yaml"));
    QVERIFY(!result.ok);
    QCOMPARE(result.diagnostic.code, QStringLiteral("non_scalar_key"));
}

void EngineUserYamlTest::rejectsMalformedYamlWithoutThrowing() {
    bool threw = false;
    UserYamlParseResult result;
    try {
        result = UserYamlAdapter::parse(
                QByteArray("characters:\n  Luxur:\n    hometown: Crossing\n   broken: true\n"),
                QStringLiteral("hand-edited.yaml"));
    } catch (...) {
        threw = true;
    }

    QVERIFY(!threw);
    QVERIFY(!result.ok);
    QCOMPARE(result.diagnostic.code, QStringLiteral("syntax_error"));
    QCOMPARE(result.diagnostic.sourceName, QStringLiteral("hand-edited.yaml"));
    QVERIFY(result.diagnostic.line > 0);
    QVERIFY(result.diagnostic.column > 0);
    QVERIFY(!result.diagnostic.message.contains(QStringLiteral("hometown: Crossing")));
}

void EngineUserYamlTest::rejectsUnresolvedAndExpandingAliases() {
    UserYamlParseResult result = UserYamlAdapter::parse(
            QByteArray("character: *missing\n"),
            QStringLiteral("unresolved.yaml"));
    QVERIFY(!result.ok);
    QCOMPARE(result.diagnostic.code, QStringLiteral("unresolved_alias"));

    UserYamlLimits limits;
    limits.maximumResolvedNodes = 24;
    result = UserYamlAdapter::parse(
            QByteArray(
                "base: &base [one, two, three, four]\n"
                "expanded: [*base, *base, *base, *base, *base, *base]\n"),
            QStringLiteral("expansion.yaml"), limits);
    QVERIFY(!result.ok);
    QCOMPARE(result.diagnostic.code, QStringLiteral("alias_expansion_limit"));
}

void EngineUserYamlTest::enforcesStructuralAndByteLimits() {
    UserYamlLimits limits;
    limits.maximumSourceBytes = 8;
    UserYamlParseResult result = UserYamlAdapter::parse(
            QByteArray("long_key: value\n"), QStringLiteral("large.yaml"), limits);
    QVERIFY(!result.ok);
    QCOMPARE(result.diagnostic.code, QStringLiteral("source_too_large"));

    limits = UserYamlLimits();
    limits.maximumDepth = 2;
    result = UserYamlAdapter::parse(
            QByteArray("one:\n  two:\n    three: value\n"),
            QStringLiteral("deep.yaml"), limits);
    QVERIFY(!result.ok);
    QCOMPARE(result.diagnostic.code, QStringLiteral("maximum_depth"));

    limits = UserYamlLimits();
    limits.maximumNodes = 3;
    result = UserYamlAdapter::parse(
            QByteArray("one: 1\ntwo: 2\nthree: 3\n"),
            QStringLiteral("nodes.yaml"), limits);
    QVERIFY(!result.ok);
    QCOMPARE(result.diagnostic.code, QStringLiteral("maximum_nodes"));

    limits = UserYamlLimits();
    limits.maximumKeyBytes = 4;
    result = UserYamlAdapter::parse(
            QByteArray("longer: value\n"), QStringLiteral("key.yaml"), limits);
    QVERIFY(!result.ok);
    QCOMPARE(result.diagnostic.code, QStringLiteral("key_too_large"));

    limits = UserYamlLimits();
    limits.maximumScalarBytes = 4;
    result = UserYamlAdapter::parse(
            QByteArray("key: longer\n"), QStringLiteral("scalar.yaml"), limits);
    QVERIFY(!result.ok);
    QCOMPARE(result.diagnostic.code, QStringLiteral("scalar_too_large"));

    limits = UserYamlLimits();
    limits.maximumParserBytes = 128;
    result = UserYamlAdapter::parse(
            QByteArray("characters:\n  Luxur:\n    hometown: Crossing\n"),
            QStringLiteral("allocation.yaml"), limits);
    QVERIFY(!result.ok);
    QCOMPARE(result.diagnostic.code, QStringLiteral("allocation_limit"));
}

void EngineUserYamlTest::rejectsMultipleDocumentsAndNonMappingRoots() {
    UserYamlParseResult result = UserYamlAdapter::parse(
            QByteArray("one: 1\n---\ntwo: 2\n"), QStringLiteral("multi.yaml"));
    QVERIFY(!result.ok);
    QCOMPARE(result.diagnostic.code, QStringLiteral("multiple_documents"));

    result = UserYamlAdapter::parse(
            QByteArray("- one\n- two\n"), QStringLiteral("sequence.yaml"));
    QVERIFY(!result.ok);
    QCOMPARE(result.diagnostic.code, QStringLiteral("root_not_mapping"));

    result = UserYamlAdapter::parse(QByteArray(), QStringLiteral("empty.yaml"));
    QVERIFY(!result.ok);
    QCOMPARE(result.diagnostic.code, QStringLiteral("empty_document"));
}

void EngineUserYamlTest::rejectsUnsafeNumericAndTaggedValues() {
    UserYamlParseResult result = UserYamlAdapter::parse(
            QByteArray("unsafe_integer: 9007199254740993\n"),
            QStringLiteral("integer.yaml"));
    QVERIFY(!result.ok);
    QCOMPARE(result.diagnostic.code, QStringLiteral("integer_out_of_range"));

    result = UserYamlAdapter::parse(
            QByteArray("not_finite: .inf\n"), QStringLiteral("float.yaml"));
    QVERIFY(!result.ok);
    QCOMPARE(result.diagnostic.code, QStringLiteral("non_finite_number"));

    result = UserYamlAdapter::parse(
            QByteArray("object: !ruby/object:OpenStruct {}\n"),
            QStringLiteral("tag.yaml"));
    QVERIFY(!result.ok);
    QCOMPARE(result.diagnostic.code, QStringLiteral("unsupported_tag"));

    result = UserYamlAdapter::parse(
            QByteArray("safe_text: '9007199254740993'\n"),
            QStringLiteral("quoted.yaml"));
    QVERIFY2(result.ok, qPrintable(result.diagnostic.message));
    QCOMPARE(result.document.value(QStringLiteral("safe_text")).toString(),
             QStringLiteral("9007199254740993"));
}

void EngineUserYamlTest::emitsDeterministicCanonicalYaml() {
    QJsonObject luxur;
    luxur.insert(QStringLiteral("hometown"), QStringLiteral("Crossing"));
    luxur.insert(QStringLiteral("enabled"), true);
    QJsonObject characters;
    characters.insert(QStringLiteral("Luxur"), luxur);

    QJsonObject first;
    first.insert(QStringLiteral("schema_version"), 1);
    first.insert(QStringLiteral("characters"), characters);
    QJsonObject second;
    second.insert(QStringLiteral("characters"), characters);
    second.insert(QStringLiteral("schema_version"), 1);

    const UserYamlEmitResult emittedFirst = UserYamlAdapter::emitYaml(first);
    const UserYamlEmitResult emittedSecond = UserYamlAdapter::emitYaml(second);
    QVERIFY2(emittedFirst.ok, qPrintable(emittedFirst.diagnostic.message));
    QVERIFY2(emittedSecond.ok, qPrintable(emittedSecond.diagnostic.message));
    QCOMPARE(emittedFirst.yaml, emittedSecond.yaml);
    QVERIFY(emittedFirst.yaml.endsWith('\n'));
    QVERIFY(!emittedFirst.yaml.contains("!!"));

    const UserYamlParseResult roundTrip = UserYamlAdapter::parse(
            emittedFirst.yaml, QStringLiteral("round-trip.yaml"));
    QVERIFY2(roundTrip.ok, qPrintable(roundTrip.diagnostic.message));
    QCOMPARE(roundTrip.document, first);
}

void EngineUserYamlTest::enforcesEmitLimitsBeforePublication() {
    QJsonObject document;
    document.insert(QStringLiteral("setting"), QString(64, QLatin1Char('x')));

    UserYamlLimits limits;
    limits.maximumSourceBytes = 16;
    UserYamlEmitResult emitted = UserYamlAdapter::emitYaml(document, limits);
    QVERIFY(!emitted.ok);
    QCOMPARE(emitted.diagnostic.code, QStringLiteral("output_too_large"));

    limits = UserYamlLimits();
    limits.maximumScalarBytes = 8;
    emitted = UserYamlAdapter::emitYaml(document, limits);
    QVERIFY(!emitted.ok);
    QCOMPARE(emitted.diagnostic.code, QStringLiteral("scalar_too_large"));

    limits = UserYamlLimits();
    limits.maximumKeyBytes = 4;
    emitted = UserYamlAdapter::emitYaml(document, limits);
    QVERIFY(!emitted.ok);
    QCOMPARE(emitted.diagnostic.code, QStringLiteral("key_too_large"));

    QJsonObject nested;
    nested.insert(QStringLiteral("leaf"), true);
    QJsonObject middle;
    middle.insert(QStringLiteral("nested"), nested);
    QJsonObject root;
    root.insert(QStringLiteral("middle"), middle);

    limits = UserYamlLimits();
    limits.maximumDepth = 2;
    emitted = UserYamlAdapter::emitYaml(root, limits);
    QVERIFY(!emitted.ok);
    QCOMPARE(emitted.diagnostic.code, QStringLiteral("maximum_depth"));

    limits = UserYamlLimits();
    limits.maximumNodes = 2;
    emitted = UserYamlAdapter::emitYaml(root, limits);
    QVERIFY(!emitted.ok);
    QCOMPARE(emitted.diagnostic.code, QStringLiteral("maximum_nodes"));
}

void EngineUserYamlTest::reportsBoundedParserStatistics() {
    const UserYamlParseResult result = UserYamlAdapter::parse(
            QByteArray("schema_version: 1\ncharacters: {Luxur: {enabled: true}}\n"),
            QStringLiteral("stats.yaml"));
    QVERIFY2(result.ok, qPrintable(result.diagnostic.message));
    QCOMPARE(result.stats.sourceBytes, quint64(55));
    QVERIFY(result.stats.nodeCount >= 5);
    QVERIFY(result.stats.maximumDepth >= 3);
    QVERIFY(result.stats.parserPeakBytes > 0);
    QVERIFY(result.stats.parserPeakBytes <= UserYamlLimits().maximumParserBytes);
}

QTEST_APPLESS_MAIN(EngineUserYamlTest)

#include "tst_engine_user_yaml.moc"
