#include <QtTest/QtTest>

#include <QJsonArray>
#include <QJsonObject>

#include <functional>

#include "commandrouter.h"
#include "domainstate.h"
#include "enginesession.h"
#include "luaengine.h"
#include "luaprojectionschema.h"
#include "responsejournal.h"
#include "sessionstate.h"

class EngineDomainStateTest : public QObject {
    Q_OBJECT

private slots:
    void derivesOnlyCapturedVitalAndStatusScalars() {
        GrayEngine::SessionState state;
        state.setVital(QStringLiteral("health"), QStringLiteral("81"));
        state.setStatus(QStringLiteral("IconSTUNNED"), QStringLiteral("y"));
        state.setStatus(QStringLiteral("IconHIDDEN"), QStringLiteral("n"));

        const GrayEngine::VitalRecord health = state.vitalRecord(
            QStringLiteral("health"));
        QVERIFY(health.numericValueKnown);
        QCOMPARE(health.numericValue, 81.0);
        const GrayEngine::StatusRecord stunned = state.statusRecord(
            QStringLiteral("IconSTUNNED"));
        QVERIFY(stunned.activeKnown);
        QVERIFY(stunned.active);
        const GrayEngine::StatusRecord hidden = state.statusRecord(
            QStringLiteral("IconHIDDEN"));
        QVERIFY(hidden.activeKnown);
        QVERIFY(!hidden.active);

        GrayEngine::CommandRouter router;
        GrayEngine::LuaEngine lua(&router, &state);
        QString error;
        QVERIFY2(lua.run(
            "local s=dr.state(); "
            "assert(s.vitals[1].id=='health' and s.vitals[1].numeric_value==81); "
            "assert(s.statuses[1].id=='IconHIDDEN' and s.statuses[1].active==false); "
            "assert(s.statuses[2].id=='IconSTUNNED' and s.statuses[2].active==true)",
            &error), qPrintable(error));

        state.setVital(QStringLiteral("health"), QStringLiteral("strong"));
        state.setStatus(QStringLiteral("IconSTUNNED"), QStringLiteral("maybe"));
        QVERIFY(!state.vitalRecord(QStringLiteral("health")).numericValueKnown);
        QVERIFY(!state.statusRecord(QStringLiteral("IconSTUNNED")).activeKnown);
    }

    void separatesCapturedCollectionContextFromTypedItems() {
        GrayEngine::SessionState state;
        const QStringList inventory = {
            QStringLiteral("Your worn items are:"),
            QStringLiteral("  a midnight-black cloak"),
            QStringLiteral("  a steel sword")
        };
        state.setInventory(inventory);
        QCOMPARE(state.inventory(), inventory);

        const GrayEngine::ItemCollectionRecord typedInventory =
            state.inventoryRecord();
        QCOMPARE(typedInventory.items.size(), 2);
        QCOMPARE(typedInventory.items.at(0).displayName,
                 QStringLiteral("a midnight-black cloak"));
        QVERIFY(typedInventory.items.at(0).wornKnown);
        QVERIFY(typedInventory.items.at(0).worn);
        QVERIFY(!typedInventory.items.at(0).heldKnown);
        QVERIFY(!typedInventory.items.at(0).quantityKnown);

        const QStringList container = {
            QStringLiteral("In the pack:"), QStringLiteral("a red gem pouch")
        };
        state.setContainer(container);
        QCOMPARE(state.container(), container);
        const GrayEngine::ItemCollectionRecord typedContainer =
            state.containerRecord();
        QCOMPARE(typedContainer.items.size(), 1);
        QCOMPARE(typedContainer.items.first().displayName,
                 QStringLiteral("a red gem pouch"));
        QVERIFY(!typedContainer.items.first().parentObservedIdKnown);
        QVERIFY(!typedContainer.items.first().wornKnown);

        const QJsonArray projectedItems = GrayEngine::DomainStateProjection::toJson(state)
            .value(QStringLiteral("inventory")).toObject()
            .value(QStringLiteral("items")).toArray();
        QCOMPARE(projectedItems.size(), 2);
        QVERIFY(projectedItems.first().toObject().value(
            QStringLiteral("worn")).toBool());
        QVERIFY(projectedItems.first().toObject().value(
            QStringLiteral("held")).isNull());

        GrayEngine::CommandRouter router;
        GrayEngine::LuaEngine lua(&router, &state);
        QString error;
        QVERIFY2(lua.run(
            "local typed=dr.state().inventory; "
            "assert(#typed.items==2 and typed.items[1].worn==true); "
            "assert(typed.items[1].held==nil and typed.items[1].quantity==nil)",
            &error), qPrintable(error));
    }

    void retainsInventoryIdsRetrievalChainsAndNesting() {
        GrayEngine::SessionState state;
        state.setInventory({
            QStringLiteral("<span class=\"link\" cmd=\"remove #100\">a canvas pack</span>"),
            QStringLiteral("   <span class=\"link\" cmd=\"get #200 in #100\">a steel sword</span>"),
            QStringLiteral("      <span class=\"link\" cmd=\"get #300 in #200 in #100\">a tiny gem (closed)</span>")
        });
        const GrayEngine::ItemCollectionRecord typed = state.inventoryRecord();
        QCOMPARE(typed.items.size(), 3);
        QCOMPARE(typed.items.at(0).observedId, QStringLiteral("100"));
        QVERIFY(typed.items.at(0).wornKnown);
        QVERIFY(typed.items.at(0).worn);
        QCOMPARE(typed.items.at(1).parentObservedId, QStringLiteral("100"));
        QCOMPARE(typed.items.at(1).depth, 1);
        QCOMPARE(typed.items.at(2).observedId, QStringLiteral("300"));
        QCOMPARE(typed.items.at(2).parentObservedId, QStringLiteral("200"));
        QCOMPARE(typed.items.at(2).depth, 2);
        QVERIFY(typed.items.at(2).closed);
        QCOMPARE(typed.items.at(2).quantity, 1);
        QCOMPARE(typed.items.at(2).retrievalCommand,
                 QStringLiteral("get #300 in #200 in #100"));
    }

    // The declarative Lua schema and the projection serializer must agree
    // exactly: every emitted key path is declared and every declared path
    // is emitted. Drift in either direction is a failure, which is what
    // makes the strict reader and dr.schema() trustworthy.
    void schemaMatchesEmittedProjectionExactly() {
        GrayEngine::SessionState state;
        state.setPromptVisible(true);
        state.setRoundtime(1200);
        state.setCombatText(QStringLiteral("You swing."));
        state.setRoomTitle(QStringLiteral("[The Crossing]"));
        state.setRoomNumber(QStringLiteral("10028"));
        state.setRoomDescription(QStringLiteral("A square."));
        state.setRoomObjects(QStringLiteral("a bench"));
        state.setRoomPlayers(QStringLiteral("a traveler"));
        state.setRoomExits(QStringLiteral("north"));
        state.setRoomExitDirections(QStringList() << QStringLiteral("north"));
        state.setRoomExtra(QStringLiteral("extra"));
        GrayEngine::RoomEntityRecord player;
        player.displayName = QStringLiteral("Alaint");
        player.sitting = true;
        player.flags << QStringLiteral("sitting");
        GrayEngine::RoomEntityRecord npc;
        npc.displayName = QStringLiteral("goblin");
        npc.flags << QStringLiteral("hostile");
        GrayEngine::RoomEntityRecord object;
        object.displayName = QStringLiteral("waste bucket");
        object.flags << QStringLiteral("fixture");
        state.setRoomRosters({player}, {npc}, {object});
        state.setRoomTags(QStringList() << QStringLiteral("meta:trashcan:bucket"));
        state.setInventory(QStringList() << QStringLiteral("Your worn items are:")
                                         << QStringLiteral("  a steel sword"));
        state.setContainer(QStringList() << QStringLiteral("In the pack:")
                                         << QStringLiteral("a red gem pouch"));
        state.setVital(QStringLiteral("health"), QStringLiteral("100"));
        state.setStatus(QStringLiteral("IconSTANDING"), QStringLiteral("y"));
        GrayEngine::SkillRecord skill;
        skill.name = QStringLiteral("Athletics");
        skill.rank = 10;
        skill.percent = 50;
        skill.mindstate = 3;
        state.upsertSkill(skill, 1, QStringLiteral("test"));

        const QJsonObject snapshot =
            GrayEngine::DomainStateProjection::toJson(state);

        QStringList emitted;
        std::function<void(const QJsonValue&, const QString&)> collect =
            [&](const QJsonValue& value, const QString& prefix) {
            if (value.isObject()) {
                const QJsonObject object = value.toObject();
                for (auto it = object.constBegin(); it != object.constEnd(); ++it) {
                    const QString path = prefix.isEmpty()
                        ? it.key() : prefix + QStringLiteral(".") + it.key();
                    QString shown = path;
                    if (it.value().isArray())
                        shown += QStringLiteral("[]");
                    emitted.append(shown);
                    collect(it.value(), shown);
                }
            } else if (value.isArray()) {
                const QJsonArray array = value.toArray();
                QVERIFY2(!array.isEmpty(),
                         qPrintable(QStringLiteral(
                             "array '%1' is empty; populate it so element "
                             "fields are verified").arg(prefix)));
                collect(array.first(), prefix);
            }
        };
        collect(snapshot, QString());
        emitted.sort();

        QStringList declared = GrayEngine::LuaProjectionSchema::declaredPaths();
        for (QString& path : declared) {
            path.remove(QStringLiteral("?"));
            path.remove(QStringLiteral("{}"));
        }
        declared.sort();

        QCOMPARE(emitted, declared);
    }

    void eachSectionAloneMatchesTheWholeProjection() {
        // dr.field builds one section alone (Brachius 2026-10-14); it must be
        // byte-for-byte the same section the whole projection carries.
        GrayEngine::SessionState state;
        state.setRoomTitle(QStringLiteral("[The Crossing]"));
        state.setRoomNumber(QStringLiteral("1"));
        state.setRoomExitDirections(QStringList() << QStringLiteral("north"));
        GrayEngine::SkillRecord skill;
        skill.name = QStringLiteral("Evasion");
        skill.rank = 100;
        QVERIFY(state.upsertSkill(skill, 1, QStringLiteral("test")));

        const QJsonObject whole = GrayEngine::DomainStateProjection::toJson(state);
        QVERIFY(!whole.isEmpty());
        for (auto it = whole.constBegin(); it != whole.constEnd(); ++it) {
            QJsonValue alone;
            QVERIFY2(GrayEngine::DomainStateProjection::sectionJson(
                         state, it.key(), &alone), qPrintable(it.key()));
            QCOMPARE(alone, it.value());
        }
        QJsonValue unknown;
        QVERIFY(!GrayEngine::DomainStateProjection::sectionJson(
            state, QStringLiteral("no_such_section"), &unknown));
    }

    void projectsWhetherASkillIsCapped() {
        GrayEngine::SessionState state;
        GrayEngine::SkillRecord skill;
        skill.name = QStringLiteral("Locksmithing");
        skill.rank = GrayEngine::CappedSkillRank;
        skill.mindstate = 0;
        QVERIFY(state.upsertSkill(skill, 1, QStringLiteral("test")));

        const QJsonObject projected = GrayEngine::DomainStateProjection::toJson(state)
            .value(QStringLiteral("skills")).toObject()
            .value(QStringLiteral("skills")).toArray().first().toObject();
        QVERIFY(projected.value(QStringLiteral("capped")).toBool());
        QCOMPARE(projected.value(QStringLiteral("mindstate")).toInt(), 34);
        QCOMPARE(projected.value(QStringLiteral("mindstate_name")).toString(),
                 QStringLiteral("mind lock"));
    }

    void projectsVersionedRecordsWithoutGuessingUnknownFields() {
        GrayEngine::SessionState state;
        state.setRoomTitle(QStringLiteral("[The Crossing]"));
        state.setRoomNumber(QStringLiteral("1"));
        state.setRoomDescription(QStringLiteral("A busy square."));
        state.setRoomExitDirections(QStringList() << QStringLiteral("north"));
        state.markRoomObserved(41, QStringLiteral("captured-fixture"), true);
        state.setInventory(QStringList() << QStringLiteral("a steel sword"));
        state.markInventoryObserved(42, QStringLiteral("captured-fixture"), true);
        state.setContainer(QStringList() << QStringLiteral("In the pack:")
                                         << QStringLiteral("a red gem pouch"));
        state.markContainerObserved(43, QStringLiteral("captured-fixture"), true);
        state.setVital(QStringLiteral("health"), QStringLiteral("81"));
        state.markVitalObserved(QStringLiteral("health"), 44,
                                QStringLiteral("captured-fixture"));
        state.setStatus(QStringLiteral("IconSTUNNED"), QStringLiteral("y"));
        state.markStatusObserved(QStringLiteral("IconSTUNNED"), 45,
                                 QStringLiteral("captured-fixture"));

        const QJsonObject snapshot = GrayEngine::DomainStateProjection::toJson(state);
        QCOMPARE(snapshot.value(QStringLiteral("schema_version")).toInt(), 1);
        QCOMPARE(snapshot.value(QStringLiteral("sequence")).toDouble(), 45.0);

        const QJsonObject room = snapshot.value(QStringLiteral("room")).toObject();
        QCOMPARE(room.value(QStringLiteral("source_sequence")).toDouble(), 41.0);
        QCOMPARE(room.value(QStringLiteral("provenance")).toString(),
                 QStringLiteral("captured-fixture"));
        QVERIFY(room.value(QStringLiteral("complete")).toBool());
        QCOMPARE(room.value(QStringLiteral("title")).toString(),
                 QStringLiteral("[The Crossing]"));

        const QJsonObject inventory =
            snapshot.value(QStringLiteral("inventory")).toObject();
        QCOMPARE(inventory.value(QStringLiteral("source_sequence")).toDouble(), 42.0);
        QVERIFY(inventory.value(QStringLiteral("complete")).toBool());
        const QJsonObject item = inventory.value(QStringLiteral("items")).toArray()
                                     .first().toObject();
        QCOMPARE(item.value(QStringLiteral("display_name")).toString(),
                 QStringLiteral("a steel sword"));
        QVERIFY(!item.value(QStringLiteral("complete")).toBool());
        QVERIFY(item.value(QStringLiteral("observed_id")).isNull());
        QVERIFY(item.value(QStringLiteral("noun")).isNull());
        QVERIFY(item.value(QStringLiteral("quantity")).isNull());
        QVERIFY(item.value(QStringLiteral("parent_observed_id")).isNull());
        QVERIFY(item.value(QStringLiteral("worn")).isNull());
        QVERIFY(item.value(QStringLiteral("held")).isNull());

        const QJsonObject vital = snapshot.value(QStringLiteral("vitals")).toArray()
                                      .first().toObject();
        QCOMPARE(vital.value(QStringLiteral("id")).toString(), QStringLiteral("health"));
        QCOMPARE(vital.value(QStringLiteral("value")).toString(), QStringLiteral("81"));
        QCOMPARE(vital.value(QStringLiteral("source_sequence")).toDouble(), 44.0);
        QCOMPARE(state.inventory(), QStringList() << QStringLiteral("a steel sword"));
        QCOMPARE(state.vital(QStringLiteral("health")), QStringLiteral("81"));
    }

    void sequencesTypedObservationsInTheDomainJournal() {
        GrayEngine::EngineSession session;
        const qint64 initial = session.responseJournal()->sequence();

        session.state()->setVital(QStringLiteral("health"), QStringLiteral("90"));
        session.notifyVital(QStringLiteral("health"), QStringLiteral("90"));
        const qint64 vitalSequence = session.state()->vitalRecord(
            QStringLiteral("health")).metadata.sourceSequence;

        session.state()->setStatus(QStringLiteral("IconSTUNNED"), QStringLiteral("n"));
        session.notifyStatus(QStringLiteral("IconSTUNNED"), QStringLiteral("n"));
        const qint64 statusSequence = session.state()->statusRecord(
            QStringLiteral("IconSTUNNED")).metadata.sourceSequence;

        session.state()->setInventory(QStringList() << QStringLiteral("a pack"));
        session.notifyInventory();
        const qint64 inventorySequence =
            session.state()->inventoryRecord().metadata.sourceSequence;

        session.state()->setRoomTitle(QStringLiteral("[A Room]"));
        session.notifyRoom();
        const qint64 roomSequence = session.state()->roomRecord().metadata.sourceSequence;

        QVERIFY(initial < vitalSequence);
        QVERIFY(vitalSequence < statusSequence);
        QVERIFY(statusSequence < inventorySequence);
        QVERIFY(inventorySequence < roomSequence);

        const QList<GrayEngine::ResponseEvent> events =
            session.responseJournal()->eventsAfter(initial);
        QCOMPARE(events.size(), 4);
        QCOMPARE(events.at(0).kind, GrayEngine::ResponseEventKind::Vital);
        QCOMPARE(events.at(1).kind, GrayEngine::ResponseEventKind::Status);
        QCOMPARE(events.at(2).kind, GrayEngine::ResponseEventKind::Inventory);
        QCOMPARE(events.at(3).kind, GrayEngine::ResponseEventKind::Room);
    }

    void luaStateConsumesTheSharedProjection() {
        GrayEngine::CommandRouter router;
        GrayEngine::SessionState state;
        state.setRoomTitle(QStringLiteral("[Shared Room]"));
        state.setRoomNumber(QStringLiteral("99"));
        state.markRoomObserved(71, QStringLiteral("synthetic"), true);
        state.setInventory(QStringList() << QStringLiteral("a bronze key"));
        state.markInventoryObserved(72, QStringLiteral("synthetic"), true);
        GrayEngine::LuaEngine lua(&router, &state);

        QString error;
        QVERIFY2(lua.run(
            "local s=dr.state(); "
            "assert(s.schema_version==1 and s.sequence==72); "
            "assert(s.room.title=='[Shared Room]' and s.room.number=='99'); "
            "assert(s.room.source_sequence==71 and s.room.provenance=='synthetic'); "
            "assert(s.inventory.complete and #s.inventory.items==1); "
            "local i=s.inventory.items[1]; "
            "assert(i.display_name=='a bronze key' and i.observed_id==nil); "
            "assert(i.quantity==nil and i.worn==nil and i.held==nil)", &error),
            qPrintable(error));

        const QJsonObject projected = GrayEngine::DomainStateProjection::toJson(state);
        QCOMPARE(projected.value(QStringLiteral("sequence")).toDouble(), 72.0);
        QCOMPARE(projected.value(QStringLiteral("inventory")).toObject()
                     .value(QStringLiteral("items")).toArray().first().toObject()
                     .value(QStringLiteral("display_name")).toString(),
                 QStringLiteral("a bronze key"));
    }
};

QTEST_MAIN(EngineDomainStateTest)
#include "tst_engine_domain_state.moc"
