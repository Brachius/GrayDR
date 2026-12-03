#include <QtTest/QtTest>

#include <QString>

#include <pcre2.h>

namespace {

pcre2_code* compilePattern(const QString& pattern) {
    int errorCode = 0;
    PCRE2_SIZE errorOffset = 0;
    return pcre2_compile(
        reinterpret_cast<PCRE2_SPTR>(pattern.utf16()),
        static_cast<PCRE2_SIZE>(pattern.size()),
        PCRE2_UTF | PCRE2_UCP,
        &errorCode,
        &errorOffset,
        nullptr);
}

int matchWithLimit(const QString& pattern, const QString& input,
                   uint32_t matchLimit, uint32_t depthLimit) {
    pcre2_code* code = compilePattern(pattern);
    if (!code) return PCRE2_ERROR_BADOPTION;

    pcre2_match_context* context = pcre2_match_context_create(nullptr);
    pcre2_match_data* data = pcre2_match_data_create_from_pattern(code, nullptr);
    if (!context || !data) {
        pcre2_match_data_free(data);
        pcre2_match_context_free(context);
        pcre2_code_free(code);
        return PCRE2_ERROR_NOMEMORY;
    }

    pcre2_set_match_limit(context, matchLimit);
    pcre2_set_depth_limit(context, depthLimit);
    const int result = pcre2_match(
        code,
        reinterpret_cast<PCRE2_SPTR>(input.utf16()),
        static_cast<PCRE2_SIZE>(input.size()),
        0,
        0,
        data,
        context);

    pcre2_match_data_free(data);
    pcre2_match_context_free(context);
    pcre2_code_free(code);
    return result;
}

} // namespace

class EnginePcre2LimitsTest : public QObject {
    Q_OBJECT

private slots:
    void matchesUtf16Unicode() {
        const int result = matchWithLimit(
            QStringLiteral("^(?<word>\\p{L}+)$"),
            QString::fromUtf8("Drágon"),
            100000,
            1000);
        QVERIFY(result >= 2);
    }

    void stopsPathologicalBacktracking() {
        const int result = matchWithLimit(
            QStringLiteral("^(a+)+$"),
            QString(256, QLatin1Char('a')) + QLatin1Char('!'),
            1000,
            1000);
        QCOMPARE(result, PCRE2_ERROR_MATCHLIMIT);
    }

    void patternCannotRaiseCallerLimit() {
        const int result = matchWithLimit(
            QStringLiteral("(*LIMIT_MATCH=10000000)^(a+)+$"),
            QString(256, QLatin1Char('a')) + QLatin1Char('!'),
            1000,
            1000);
        QCOMPARE(result, PCRE2_ERROR_MATCHLIMIT);
    }
};

QTEST_MAIN(EnginePcre2LimitsTest)

#include "tst_engine_pcre2_limits.moc"
