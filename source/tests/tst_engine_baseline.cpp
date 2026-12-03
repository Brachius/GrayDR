#include <QtTest/QtTest>

#include "gamedatacontainer.h"
#include "xml/xmlparserthread.h"

class EngineBaselineCollector : public QObject {
    Q_OBJECT

public:
    explicit EngineBaselineCollector(XmlParserThread* parser) : QObject(parser) {
        connect(parser, SIGNAL(writeText(QByteArray, bool)), this,
                SLOT(onText(QByteArray, bool)));
        connect(parser, SIGNAL(updateVitals(QString, QString)), this,
                SLOT(onVitals(QString, QString)));
        connect(parser, SIGNAL(serverTimeObserved(qint64)), this,
                SLOT(onServerTime(qint64)));
        connect(parser, SIGNAL(roundtimeEndpointChanged(qint64)), this,
                SLOT(onRoundtimeEndpoint(qint64)));
        connect(parser, SIGNAL(castTimeEndpointChanged(qint64)), this,
                SLOT(onCastTimeEndpoint(qint64)));
    }

    QByteArray text;
    bool prompt = false;
    QString vitalId;
    QString vitalValue;
    qint64 serverTime = 0;
    qint64 roundtimeEndpoint = 0;
    qint64 castTimeEndpoint = 0;
    QStringList eventOrder;

public slots:
    void onText(QByteArray value, bool isPrompt) {
        eventOrder.append(QStringLiteral("text"));
        text = value;
        prompt = isPrompt;
    }

    void onVitals(QString id, QString value) {
        vitalId = id;
        vitalValue = value;
    }

    void onServerTime(qint64 value) {
        eventOrder.append(QStringLiteral("server-time"));
        serverTime = value;
    }

    void onRoundtimeEndpoint(qint64 value) {
        eventOrder.append(QStringLiteral("roundtime-endpoint"));
        roundtimeEndpoint = value;
    }

    void onCastTimeEndpoint(qint64 value) {
        eventOrder.append(QStringLiteral("cast-endpoint"));
        castTimeEndpoint = value;
    }
};

class EngineBaselineTest : public QObject {
    Q_OBJECT

private slots:
    void parsesPromptAndVitals() {
        XmlParserThread parser(this, GameDataContainer::Instance());
        EngineBaselineCollector collector(&parser);

        const QString fixture =
            "<dialogData id='minivitals'><progressBar id='health' value='93'/></dialogData>"
            "<prompt time='1665949176'>s&gt;</prompt>";

        parser.onProcess(fixture.toLocal8Bit());

        QCOMPARE(collector.vitalId, QString("health"));
        QCOMPARE(collector.vitalValue, QString("93"));
        QVERIFY(collector.prompt);
        QVERIFY(collector.text.contains("s>"));
    }

    // Live packet 2026-09-12 (prepare PG): the castTime tag precedes the
    // answer line, so the engine countdown must be published before the
    // text a script matches on — not held back to the prompt.
    void publishesTheCastEndpointBeforeTheAnswerLine() {
        XmlParserThread parser(this, GameDataContainer::Instance());
        EngineBaselineCollector collector(&parser);

        const QString fixture =
            "<spell exist='spell'>Piercing Gaze</spell>"
            "<castTime value='1789272589'/>\r\n"
            "You raise your palms skyward, chanting the equation of the "
            "Piercing Gaze spell.\r\n"
            "<prompt time=\"1789272570\">&gt;</prompt>\r\n";

        parser.onProcess(fixture.toLocal8Bit());

        QCOMPARE(collector.castTimeEndpoint, qint64(1789272589));
        const int endpointAt =
            collector.eventOrder.indexOf(QStringLiteral("cast-endpoint"));
        const int textAt = collector.eventOrder.indexOf(QStringLiteral("text"));
        QVERIFY(endpointAt >= 0);
        QVERIFY(textAt >= 0);
        QVERIFY(endpointAt < textAt);
    }

    void preservesMalformedCommandRepair() {
        const QString input =
            "<d cmd='urchin guide Leth Deriel, Sana'ati Dyaus Drui'tas'>"
            "Leth Deriel, Sana'ati Dyaus Drui'tas</d>";
        const QString expected =
            "<d cmd='urchin guide Leth Deriel, Sana&apos;ati Dyaus Drui&apos;tas'>"
            "Leth Deriel, Sana'ati Dyaus Drui'tas</d>";

        QCOMPARE(XmlParserThread::fixCmdUnescapedTags(input), expected);
    }

    void publishesRoundtimeEndpointBeforeAnswerText() {
        XmlParserThread parser(this, GameDataContainer::Instance());
        EngineBaselineCollector collector(&parser);

        const QByteArray fixture =
            "<roundTime value='1700000003'/>Roundtime: 3 sec."
            "<prompt time='1700000000'>&gt;</prompt>";
        parser.onProcess(fixture);

        QCOMPARE(collector.roundtimeEndpoint, qint64(1700000003));
        QCOMPARE(collector.serverTime, qint64(1700000000));
        QVERIFY(collector.eventOrder.indexOf(QStringLiteral("roundtime-endpoint"))
                < collector.eventOrder.indexOf(QStringLiteral("text")));
    }
};

QTEST_MAIN(EngineBaselineTest)
#include "tst_engine_baseline.moc"
