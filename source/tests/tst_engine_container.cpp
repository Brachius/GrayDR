#include <QtTest/QtTest>

#include "gamedatacontainer.h"

class EngineContainerTest : public QObject {
    Q_OBJECT

private slots:
    void createsIndependentStateContainers() {
        QObject parent;
        GameDataContainer* first = GameDataContainer::Create(&parent);
        GameDataContainer* second = GameDataContainer::Create(&parent);

        first->setRoomName("First room");
        second->setRoomName("Second room");
        first->setHealth(100);
        second->setHealth(80);

        QCOMPARE(first->getRoomName(), QString("First room"));
        QCOMPARE(second->getRoomName(), QString("Second room"));
        QCOMPARE(first->getHealth(), 100);
        QCOMPARE(second->getHealth(), 80);
    }

    void factoryCreatesParentedInstances() {
        QObject parent;
        GameDataContainer* first = GameDataContainer::Create(&parent);
        GameDataContainer* second = GameDataContainer::Create(&parent);

        QVERIFY(first != second);
        QCOMPARE(first->parent(), &parent);
        QCOMPARE(second->parent(), &parent);
    }
};

QTEST_MAIN(EngineContainerTest)
#include "tst_engine_container.moc"
