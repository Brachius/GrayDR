#include <QtTest/QtTest>

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QProcess>
#include <QTextStream>

#include "nativematcher.h"
#include "qtruntimesafety.h"

namespace {

struct AdversarialProbe {
    QString pattern;
    QString input;
};

bool adversarialProbe(const QString& name, AdversarialProbe* probe) {
    if (name == QStringLiteral("nested-plus")) {
        probe->pattern = QStringLiteral("^(a+)+$");
        probe->input = QString(256, QLatin1Char('a')) + QLatin1Char('!');
        return true;
    }
    if (name == QStringLiteral("ambiguous-alternation")) {
        probe->pattern = QStringLiteral("^(a|aa)+$");
        probe->input = QString(256, QLatin1Char('a')) + QLatin1Char('!');
        return true;
    }
    if (name == QStringLiteral("nested-optional")) {
        probe->pattern = QStringLiteral("^(a?){64}a{64}$");
        probe->input = QString(64, QLatin1Char('a'));
        return true;
    }
    if (name == QStringLiteral("maximum-input-baseline")) {
        probe->pattern = QStringLiteral("^a+$");
        probe->input = QString(
            GrayEngine::NativeMatcher::MaximumInputLength, QLatin1Char('a'));
        return true;
    }
    return false;
}

int runAdversarialProbe(const QString& name) {
    AdversarialProbe probe;
    if (!adversarialProbe(name, &probe)) return 2;

    GrayEngine::NativeMatcher matcher;
    QElapsedTimer timer;
    timer.start();
    const GrayEngine::NativeMatchResult result = matcher.match(
        probe.pattern, probe.input);

    QTextStream output(stdout, QIODevice::WriteOnly);
    output << "regex-probe|case=" << name
           << "|elapsed_ms=" << timer.elapsed()
           << "|valid=" << (result.valid ? 1 : 0)
           << "|matched=" << (result.matched ? 1 : 0)
           << "|failure=" << GrayEngine::nativeMatchFailureName(result.failure)
           << "|error=" << result.error << '\n';
    output.flush();
    if (name == QStringLiteral("maximum-input-baseline")) {
        return result.valid && result.matched ? 0 : 3;
    }
    const bool limited = result.failure == GrayEngine::NativeMatchFailure::MatchLimit ||
                         result.failure == GrayEngine::NativeMatchFailure::DepthLimit ||
                         result.failure == GrayEngine::NativeMatchFailure::HeapLimit;
    return !result.valid && limited ? 0 : 3;
}

} // namespace

class EngineNativeMatcherSafetyTest : public QObject {
    Q_OBJECT

private slots:
    void rejectsInputsOutsideExistingBounds() {
        GrayEngine::NativeMatcher matcher;
        const QString oversizedPattern(
            GrayEngine::NativeMatcher::MaximumPatternLength + 1, QLatin1Char('a'));
        const GrayEngine::NativeMatchResult patternResult =
            matcher.match(oversizedPattern, QStringLiteral("a"));
        QVERIFY(!patternResult.valid);
        QVERIFY(patternResult.error.contains(QStringLiteral("pattern length")));

        const QString oversizedInput(
            GrayEngine::NativeMatcher::MaximumInputLength + 1, QLatin1Char('a'));
        const GrayEngine::NativeMatchResult inputResult =
            matcher.match(QStringLiteral("a"), oversizedInput);
        QVERIFY(!inputResult.valid);
        QVERIFY(inputResult.error.contains(QStringLiteral("input exceeds")));
    }

    void boundsCompiledPatternCache() {
        GrayEngine::NativeMatcher matcher;
        constexpr int expectedMaximumEntries =
            GrayEngine::NativeMatcher::MaximumCacheEntries;
        for (int index = 0; index <= expectedMaximumEntries; ++index) {
            const QString pattern = QStringLiteral("^fixture_%1$").arg(index);
            const GrayEngine::NativeMatchResult result = matcher.match(
                pattern, QStringLiteral("not-a-fixture"));
            QVERIFY2(result.valid, qPrintable(result.error));
        }
        QCOMPARE(matcher.cacheSize(), expectedMaximumEntries);
    }

    void preservesOptionsCapturesAndUnicodeSemantics() {
        GrayEngine::NativeMatcher matcher;
        GrayEngine::NativeRegexOptions options;
        options.caseInsensitive = true;
        options.dotAll = true;
        const GrayEngine::NativeMatchResult captures = matcher.match(
            QStringLiteral("^start.(?<word>[a-z]+)(?<missing>Z)?$"),
            QStringLiteral("START\nvalue"),
            options);
        QVERIFY2(captures.valid, qPrintable(captures.error));
        QVERIFY(captures.matched);
        QCOMPARE(captures.start, 0);
        QCOMPARE(captures.length, 11);
        QCOMPARE(captures.captures.size(), 3);
        QCOMPARE(captures.namedCaptures.value(QStringLiteral("word")),
                 QStringLiteral("value"));
        QVERIFY(!captures.namedCaptures.contains(QStringLiteral("missing")));
        QVERIFY(!captures.captureMatched.at(2));

        const GrayEngine::NativeMatchResult property = matcher.match(
            QStringLiteral("^\\p{L}+$"), QString::fromUtf8("Drágon"));
        QVERIFY2(property.valid, qPrintable(property.error));
        QVERIFY(property.matched);

        const GrayEngine::NativeMatchResult defaultWordClass = matcher.match(
            QStringLiteral("^\\w+$"), QString::fromUtf8("é"));
        QVERIFY(defaultWordClass.valid);
        QVERIFY(!defaultWordClass.matched);
    }

    void containsAdversarialProbesInChildProcesses() {
        const QStringList cases = {
            QStringLiteral("nested-plus"),
            QStringLiteral("ambiguous-alternation"),
            QStringLiteral("nested-optional"),
            QStringLiteral("maximum-input-baseline")
        };
        for (const QString& name : cases) {
            QProcess process;
            process.setProcessChannelMode(QProcess::MergedChannels);
            QElapsedTimer outerTimer;
            outerTimer.start();
            process.start(QCoreApplication::applicationFilePath(),
                          {QStringLiteral("--regex-probe"), name});
            QVERIFY2(process.waitForStarted(1000),
                     qPrintable(QStringLiteral("probe %1 did not start: %2")
                                    .arg(name, process.errorString())));

            const bool finished = process.waitForFinished(2000);
            if (!finished) {
                process.kill();
                QVERIFY2(process.waitForFinished(1000),
                         qPrintable(QStringLiteral("probe %1 could not be killed")
                                        .arg(name)));
            }
            const QString childOutput = QString::fromUtf8(process.readAll()).trimmed();
            qInfo().noquote()
                << QStringLiteral(
                       "adversarial-regex|case=%1|outer_elapsed_ms=%2|timed_out=%3|%4")
                       .arg(name)
                       .arg(outerTimer.elapsed())
                       .arg(finished ? 0 : 1)
                       .arg(childOutput);
            QVERIFY2(finished,
                     qPrintable(QStringLiteral("probe %1 exceeded the hard boundary")
                                    .arg(name)));
            QCOMPARE(process.exitStatus(), QProcess::NormalExit);
            QCOMPARE(process.exitCode(), 0);
            QVERIFY2(childOutput.startsWith(
                         QStringLiteral("regex-probe|case=%1|").arg(name)),
                     qPrintable(childOutput));
            if (name == QStringLiteral("maximum-input-baseline")) {
                QVERIFY2(childOutput.contains(QStringLiteral("|failure=none|")),
                         qPrintable(childOutput));
            } else {
                const bool limited =
                    childOutput.contains(QStringLiteral("|failure=match_limit|")) ||
                    childOutput.contains(QStringLiteral("|failure=depth_limit|")) ||
                    childOutput.contains(QStringLiteral("|failure=heap_limit|"));
                QVERIFY2(limited, qPrintable(childOutput));
            }
        }
    }
};

int main(int argc, char** argv) {
    GrayEngine::configureQtRuntimeSafety();
    QCoreApplication application(argc, argv);
    const QStringList arguments = application.arguments();
    const int probeIndex = arguments.indexOf(QStringLiteral("--regex-probe"));
    if (probeIndex >= 0) {
        if (probeIndex + 1 >= arguments.size()) return 2;
        return runAdversarialProbe(arguments.at(probeIndex + 1));
    }

    EngineNativeMatcherSafetyTest test;
    return QTest::qExec(&test, argc, argv);
}

#include "tst_engine_native_matcher_safety.moc"
