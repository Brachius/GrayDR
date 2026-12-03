#include <QtTest/QtTest>
#include <QSignalSpy>

#include "characterruntime.h"
#include "commandrouter.h"
#include "headlessconnection.h"
#include "parsersignalbridge.h"
#include "runtimeadapter.h"
#include "runtimecoordinator.h"

class EngineAdapterTest : public QObject {
    Q_OBJECT

private slots:
    void exposesCharacterScopedEventsAndCommands() {
        GrayEngine::RuntimeCoordinator coordinator;
        GrayEngine::RuntimeAdapter adapter(&coordinator);
        QSignalSpy addedSpy(&adapter, &GrayEngine::RuntimeAdapter::characterAdded);
        QSignalSpy rawSpy(&adapter, &GrayEngine::RuntimeAdapter::rawText);
        QSignalSpy vitalSpy(&adapter, &GrayEngine::RuntimeAdapter::vitalChanged);
        QSignalSpy roomSpy(&adapter, &GrayEngine::RuntimeAdapter::roomChanged);
        QSignalSpy inventorySpy(&adapter, &GrayEngine::RuntimeAdapter::inventoryChanged);
        QSignalSpy containerSpy(&adapter, &GrayEngine::RuntimeAdapter::containerChanged);
        QSignalSpy commandSpy(&adapter, &GrayEngine::RuntimeAdapter::commandSent);

        GrayEngine::CharacterRuntime* runtime = adapter.addCharacter("character-1");
        QVERIFY(runtime != nullptr);
        QCOMPARE(addedSpy.count(), 1);
        QCOMPARE(adapter.state("character-1"), runtime->state());
        QVERIFY(adapter.state("missing") == nullptr);

        QVERIFY(QMetaObject::invokeMethod(runtime->connection()->parserBridge(), "onText",
                                          Qt::DirectConnection,
                                          Q_ARG(QByteArray, QByteArray("room text")),
                                          Q_ARG(bool, false)));
        QVERIFY(QMetaObject::invokeMethod(runtime->connection()->parserBridge(), "onVitals",
                                          Qt::DirectConnection,
                                          Q_ARG(QString, QString("health")),
                                          Q_ARG(QString, QString("100"))));
        QVERIFY(QMetaObject::invokeMethod(runtime->connection()->parserBridge(), "onRoomTitle",
                                          Qt::DirectConnection,
                                          Q_ARG(QString, QString("The Landing"))));
        QVERIFY(QMetaObject::invokeMethod(runtime->connection()->parserBridge(), "onInventory",
                                          Qt::DirectConnection,
                                          Q_ARG(QStringList, QStringList() << "a pack")));
        QVERIFY(QMetaObject::invokeMethod(runtime->connection()->parserBridge(), "onContainer",
                                          Qt::DirectConnection,
                                          Q_ARG(QStringList, QStringList() << "a gem pouch")));

        QCOMPARE(rawSpy.count(), 1);
        QCOMPARE(rawSpy.at(0).at(0).toString(), QString("character-1"));
        QCOMPARE(rawSpy.at(0).at(1).toByteArray(), QByteArray("room text"));
        QCOMPARE(vitalSpy.count(), 1);
        QCOMPARE(vitalSpy.at(0).at(0).toString(), QString("character-1"));
        QCOMPARE(vitalSpy.at(0).at(1).toString(), QString("health"));
        QCOMPARE(vitalSpy.at(0).at(2).toString(), QString("100"));
        QCOMPARE(roomSpy.count(), 1);
        QCOMPARE(roomSpy.at(0).at(0).toString(), QString("character-1"));
        QCOMPARE(roomSpy.at(0).at(1).toString(), QString("The Landing"));
        QCOMPARE(inventorySpy.count(), 1);
        QCOMPARE(inventorySpy.at(0).at(0).toString(), QString("character-1"));
        QCOMPARE(inventorySpy.at(0).at(1).toStringList(), QStringList() << "a pack");
        QCOMPARE(containerSpy.count(), 1);
        QCOMPARE(containerSpy.at(0).at(0).toString(), QString("character-1"));
        QCOMPARE(containerSpy.at(0).at(1).toStringList(), QStringList() << "a gem pouch");

        QVERIFY(adapter.submitCommand("character-1", "look"));
        QVERIFY(!adapter.submitCommand("missing", "look"));
        QVERIFY(runtime->router()->hasPending());
        QCOMPARE(runtime->router()->takeNext().text, QString("look"));
        QVERIFY(commandSpy.isEmpty());
    }

    void keepsFiveCharacterRuntimesIsolated() {
        GrayEngine::RuntimeCoordinator coordinator;
        GrayEngine::RuntimeAdapter adapter(&coordinator);
        QSignalSpy rawSpy(&adapter, &GrayEngine::RuntimeAdapter::rawText);

        QList<GrayEngine::CharacterRuntime*> runtimes;
        QStringList ids;
        for (int index = 1; index <= 5; ++index) {
            const QString id = QString("character-%1").arg(index);
            ids.append(id);
            GrayEngine::CharacterRuntime* runtime = adapter.addCharacter(id);
            QVERIFY(runtime != nullptr);
            runtimes.append(runtime);
        }
        QCOMPARE(coordinator.count(), 5);

        for (int index = 0; index < ids.size(); ++index) {
            QVERIFY(QMetaObject::invokeMethod(runtimes.at(index)->connection()->parserBridge(),
                                              "onText", Qt::DirectConnection,
                                              Q_ARG(QByteArray,
                                                    ("output-" + ids.at(index)).toUtf8()),
                                              Q_ARG(bool, false)));
        }

        QCOMPARE(rawSpy.count(), 5);
        for (int index = 0; index < rawSpy.count(); ++index) {
            const QList<QVariant> event = rawSpy.at(index);
            const QString id = event.at(0).toString();
            QVERIFY(ids.contains(id));
            QCOMPARE(event.at(1).toByteArray(), ("output-" + id).toUtf8());
            QVERIFY(!event.at(2).toBool());
        }

        for (int index = 0; index < ids.size(); ++index) {
            const QString id = ids.at(index);
            QVERIFY(adapter.submitCommand(id, "look " + id));
            QVERIFY(runtimes.at(index)->router()->hasPending());
            QCOMPARE(runtimes.at(index)->router()->takeNext().text, "look " + id);
        }
    }
};

QTEST_MAIN(EngineAdapterTest)
#include "tst_engine_adapter.moc"
