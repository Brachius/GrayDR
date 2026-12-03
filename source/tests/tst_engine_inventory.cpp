#include <QtTest/QtTest>

#include <QFile>
#include <QSignalSpy>

#include "gamedatacontainer.h"
#include "parsersignalbridge.h"
#include "xml/xmlparserthread.h"

class EngineInventoryTest : public QObject {
    Q_OBJECT

private slots:
    void preservesInventoryAndContainerSnapshotsFromRecordedOutput() {
        const QString fixturePath = QFINDTESTDATA("fixtures/inventory-container.xml");
        QVERIFY2(!fixturePath.isEmpty(), "inventory fixture was not found");

        QFile fixture(fixturePath);
        QVERIFY(fixture.open(QIODevice::ReadOnly | QIODevice::Text));

        GameDataContainer* data = GameDataContainer::Create(this);
        XmlParserThread parser(this, data);
        GrayEngine::ParserSignalBridge bridge(&parser, data, this);
        QSignalSpy inventorySpy(&bridge, &GrayEngine::ParserSignalBridge::inventoryChanged);
        QSignalSpy containerSpy(&bridge, &GrayEngine::ParserSignalBridge::containerChanged);

        QByteArray payload = fixture.readAll();
        payload.replace("\n", "\r\n");
        parser.onProcess(payload);

        QVERIFY(inventorySpy.count() > 0);
        QVERIFY(containerSpy.count() > 0);
        QVERIFY(bridge.state().inventory().join("\n").contains("a midnight-black cloak"));
        QVERIFY(bridge.state().inventory().join("\n").contains("a steel sword"));
        QVERIFY(bridge.state().inventory().join("\n").contains("Your worn items are:"));
        QCOMPARE(bridge.state().container(), QStringList() << "In the pack:" << "a red gem pouch");
        const GrayEngine::ItemCollectionRecord typed = bridge.state().inventoryRecord();
        QCOMPARE(typed.metadata.schemaVersion, 1);
        QCOMPARE(typed.metadata.provenance, QStringLiteral("parser"));
        QVERIFY(typed.metadata.complete);
        QCOMPARE(typed.items.size(), 2);
        QCOMPARE(typed.items.first().displayName,
                 QStringLiteral("a midnight-black cloak"));
        QVERIFY(!typed.items.first().metadata.complete);
        QVERIFY(!typed.items.first().observedIdKnown);
        QVERIFY(!typed.items.first().quantityKnown);
        QVERIFY(typed.items.first().wornKnown);
        QVERIFY(typed.items.first().worn);
        QVERIFY(!typed.items.first().heldKnown);

        const GrayEngine::ItemCollectionRecord container =
            bridge.state().containerRecord();
        QCOMPARE(container.items.size(), 1);
        QCOMPARE(container.items.first().displayName,
                 QStringLiteral("a red gem pouch"));
        QVERIFY(!container.items.first().parentObservedIdKnown);
    }
};

QTEST_MAIN(EngineInventoryTest)
#include "tst_engine_inventory.moc"
