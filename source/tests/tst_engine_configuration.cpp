#include <QtTest/QtTest>

#include <QJsonArray>
#include <QJsonObject>
#include <QSharedPointer>

#include <limits>

#include "configurationoverlay.h"
#include "configurationprovider.h"

namespace {

GrayEngine::ConfigurationDocument document(
        const QJsonObject& root, const QString& provenance, quint64 revision) {
    GrayEngine::ConfigurationDocument result;
    result.root = QSharedPointer<const QJsonObject>(new QJsonObject(root));
    result.provenance = provenance;
    result.revision = revision;
    return result;
}

class FakeConfigurationProvider : public GrayEngine::ConfigurationProvider {
public:
    FakeConfigurationProvider() {
        QJsonObject profile;
        profile.insert(QStringLiteral("hometown"), QStringLiteral("Crossing"));
        profile_ = document(profile, QStringLiteral("fake-profile"), 7);

        QJsonObject data;
        data.insert(QStringLiteral("kind"), QStringLiteral("town"));
        data_ = document(data, QStringLiteral("fake-data"), 11);
    }

    GrayEngine::ConfigurationDocument profile(
            const QString& characterId, const QStringList& suffixes,
            QString* error = nullptr) override {
        Q_UNUSED(error)
        ++profileCalls;
        lastCharacterId = characterId;
        lastSuffixes = suffixes;
        return profile_;
    }

    GrayEngine::ConfigurationDocument data(
            const QString& type, QString* error = nullptr) override {
        Q_UNUSED(error)
        ++dataCalls;
        lastDataType = type;
        return data_;
    }

    int profileCalls = 0;
    int dataCalls = 0;
    QString lastCharacterId;
    QStringList lastSuffixes;
    QString lastDataType;

private:
    GrayEngine::ConfigurationDocument profile_;
    GrayEngine::ConfigurationDocument data_;
};

} // namespace

class EngineConfigurationTest : public QObject {
    Q_OBJECT

private slots:
    void retainedShellIsSmallAndHasNoPerReadInfrastructure() {
        qInfo().noquote()
            << QStringLiteral("configuration-cost|document_bytes=%1|overlay_bytes=%2")
                   .arg(sizeof(GrayEngine::ConfigurationDocument))
                   .arg(sizeof(GrayEngine::ConfigurationOverlay));
        QVERIFY(sizeof(GrayEngine::ConfigurationDocument) <= 32);
        QVERIFY(sizeof(GrayEngine::ConfigurationOverlay) <= 64);
    }

    void providerBoundaryReturnsSharedCanonicalDocuments() {
        FakeConfigurationProvider provider;
        QString error;
        const GrayEngine::ConfigurationDocument first = provider.profile(
            QStringLiteral("Luxur"), {QStringLiteral("setup")}, &error);
        const GrayEngine::ConfigurationDocument second = provider.profile(
            QStringLiteral("Luxur"), {QStringLiteral("setup")}, &error);
        const GrayEngine::ConfigurationDocument data = provider.data(
            QStringLiteral("town"), &error);

        QVERIFY(first.valid());
        QCOMPARE(first.root.data(), second.root.data());
        QCOMPARE(first.provenance, QStringLiteral("fake-profile"));
        QCOMPARE(first.revision, quint64(7));
        QCOMPARE(data.provenance, QStringLiteral("fake-data"));
        QCOMPARE(data.revision, quint64(11));
        QCOMPARE(provider.profileCalls, 2);
        QCOMPARE(provider.dataCalls, 1);
        QCOMPARE(provider.lastCharacterId, QStringLiteral("Luxur"));
        QCOMPARE(provider.lastSuffixes, QStringList() << QStringLiteral("setup"));
        QCOMPARE(provider.lastDataType, QStringLiteral("town"));
    }

    void readsDoNotCreateRetainedOverlayState() {
        QJsonObject root;
        root.insert(QStringLiteral("hometown"), QStringLiteral("Crossing"));
        const GrayEngine::ConfigurationDocument canonical = document(
            root, QStringLiteral("fixture"), 1);
        GrayEngine::ConfigurationOverlay overlay(canonical);

        for (int index = 0; index < 100000; ++index) {
            QCOMPARE(overlay.value(QStringLiteral("hometown")).toString(),
                     QStringLiteral("Crossing"));
        }
        QCOMPARE(overlay.overrideCount(), 0);
        QCOMPARE(overlay.overlayBytes(), 0);
        QCOMPARE(overlay.baseDocument().root.data(), canonical.root.data());
    }

    void writesRemainSparseAndDoNotMutateCanonicalData() {
        QJsonObject root;
        root.insert(QStringLiteral("hometown"), QStringLiteral("Crossing"));
        root.insert(QStringLiteral("safe_room"), 1);
        const GrayEngine::ConfigurationDocument canonical = document(
            root, QStringLiteral("fixture"), 1);
        GrayEngine::ConfigurationOverlay overlay(canonical);

        const GrayEngine::ConfigurationWriteResult result = overlay.setValue(
            QStringLiteral("hometown"), QStringLiteral("Riverhaven"));
        QVERIFY(result.accepted());
        QCOMPARE(overlay.overrideCount(), 1);
        QVERIFY(overlay.overlayBytes() > 0);
        QCOMPARE(overlay.value(QStringLiteral("hometown")).toString(),
                 QStringLiteral("Riverhaven"));
        QCOMPARE(canonical.root->value(QStringLiteral("hometown")).toString(),
                 QStringLiteral("Crossing"));
        QCOMPARE(overlay.value(QStringLiteral("safe_room")).toInt(), 1);
    }

    void nullOverrideAndRemovalAreDistinct() {
        QJsonObject root;
        root.insert(QStringLiteral("optional"), QStringLiteral("base"));
        GrayEngine::ConfigurationOverlay overlay(document(
            root, QStringLiteral("fixture"), 1));

        QVERIFY(overlay.setValue(QStringLiteral("optional"),
                                 QJsonValue(QJsonValue::Null)).accepted());
        QVERIFY(overlay.contains(QStringLiteral("optional")));
        QVERIFY(overlay.value(QStringLiteral("optional")).isNull());
        QVERIFY(overlay.hasOverride(QStringLiteral("optional")));

        QVERIFY(overlay.clearOverride(QStringLiteral("optional")));
        QVERIFY(!overlay.hasOverride(QStringLiteral("optional")));
        QCOMPARE(overlay.value(QStringLiteral("optional")).toString(),
                 QStringLiteral("base"));
        QCOMPARE(overlay.overrideCount(), 0);
        QCOMPARE(overlay.overlayBytes(), 0);
    }

    void snapshotMergesOnlyOnExplicitRequest() {
        QJsonObject root;
        root.insert(QStringLiteral("one"), 1);
        root.insert(QStringLiteral("two"), 2);
        GrayEngine::ConfigurationOverlay overlay(document(
            root, QStringLiteral("fixture"), 1));
        QVERIFY(overlay.setValue(QStringLiteral("two"), 22).accepted());
        QVERIFY(overlay.setValue(QStringLiteral("three"), 3).accepted());

        const QJsonObject snapshot = overlay.snapshot();
        QCOMPARE(snapshot.value(QStringLiteral("one")).toInt(), 1);
        QCOMPARE(snapshot.value(QStringLiteral("two")).toInt(), 22);
        QCOMPARE(snapshot.value(QStringLiteral("three")).toInt(), 3);
        QCOMPARE(root.value(QStringLiteral("two")).toInt(), 2);
    }

    void characterOverlaysRemainIndependentOnOneCanonicalDocument() {
        QJsonObject root;
        root.insert(QStringLiteral("mode"), QStringLiteral("base"));
        const GrayEngine::ConfigurationDocument canonical = document(
            root, QStringLiteral("shared"), 1);
        GrayEngine::ConfigurationOverlay luxur(canonical);
        GrayEngine::ConfigurationOverlay croflux(canonical);

        QVERIFY(luxur.setValue(QStringLiteral("mode"),
                               QStringLiteral("training")).accepted());
        QVERIFY(croflux.setValue(QStringLiteral("mode"),
                                 QStringLiteral("hunting")).accepted());
        QCOMPARE(luxur.value(QStringLiteral("mode")).toString(),
                 QStringLiteral("training"));
        QCOMPARE(croflux.value(QStringLiteral("mode")).toString(),
                 QStringLiteral("hunting"));
        QCOMPARE(canonical.root->value(QStringLiteral("mode")).toString(),
                 QStringLiteral("base"));
        QCOMPARE(luxur.overrideCount(), 1);
        QCOMPARE(croflux.overrideCount(), 1);
    }

    void sixtyFourCharactersShareOneCanonicalTreeWithSparseState() {
        QJsonObject root;
        root.insert(QStringLiteral("shared"), QStringLiteral("canonical"));
        const GrayEngine::ConfigurationDocument canonical = document(
            root, QStringLiteral("shared-64"), 1);

        QList<GrayEngine::ConfigurationOverlay> overlays;
        for (int index = 0; index < 64; ++index) {
            overlays.append(GrayEngine::ConfigurationOverlay(canonical));
            QVERIFY(overlays.last().setValue(
                QStringLiteral("character_index"), index).accepted());
        }

        QCOMPARE(overlays.size(), 64);
        for (int index = 0; index < overlays.size(); ++index) {
            QCOMPARE(overlays.at(index).baseDocument().root.data(),
                     canonical.root.data());
            QCOMPARE(overlays.at(index).value(
                         QStringLiteral("character_index")).toInt(), index);
            QCOMPARE(overlays.at(index).value(
                         QStringLiteral("shared")).toString(),
                     QStringLiteral("canonical"));
            QCOMPARE(overlays.at(index).overrideCount(), 1);
        }
        QCOMPARE(canonical.root->size(), 1);
    }

    void rejectsInvalidKeysAndUndefinedValuesAtomically() {
        GrayEngine::ConfigurationOverlay overlay;
        QVERIFY(overlay.setValue(QStringLiteral("accepted"), 1).accepted());
        const int count = overlay.overrideCount();
        const int bytes = overlay.overlayBytes();

        GrayEngine::ConfigurationWriteResult result = overlay.setValue(
            QString(), 2);
        QCOMPARE(result.reason, GrayEngine::ConfigurationWriteReason::InvalidKey);
        result = overlay.setValue(
            QString(GrayEngine::ConfigurationOverlay::MaximumKeyUtf8Bytes + 1,
                    QLatin1Char('x')), 2);
        QCOMPARE(result.reason, GrayEngine::ConfigurationWriteReason::KeyTooLarge);
        result = overlay.setValue(
            QStringLiteral("undefined"), QJsonValue(QJsonValue::Undefined));
        QCOMPARE(result.reason, GrayEngine::ConfigurationWriteReason::InvalidValue);
        result = overlay.setValue(
            QStringLiteral("infinite"),
            QJsonValue(std::numeric_limits<double>::infinity()));
        QCOMPARE(result.reason, GrayEngine::ConfigurationWriteReason::InvalidValue);
        QJsonArray nestedInfinite;
        nestedInfinite.append(std::numeric_limits<double>::infinity());
        result = overlay.setValue(QStringLiteral("nested-infinite"),
                                  nestedInfinite);
        QCOMPARE(result.reason, GrayEngine::ConfigurationWriteReason::InvalidValue);
        QCOMPARE(overlay.overrideCount(), count);
        QCOMPARE(overlay.overlayBytes(), bytes);
        QCOMPARE(overlay.value(QStringLiteral("accepted")).toInt(), 1);
    }

    void rejectsDepthNodeAndValueBytePressureAtomically() {
        GrayEngine::ConfigurationOverlay overlay;
        QVERIFY(overlay.setValue(QStringLiteral("accepted"), 1).accepted());
        const int count = overlay.overrideCount();
        const int bytes = overlay.overlayBytes();

        QJsonValue deep = 1;
        for (int depth = 0;
             depth < GrayEngine::ConfigurationOverlay::MaximumValueDepth + 1;
             ++depth) {
            QJsonArray array;
            array.append(deep);
            deep = array;
        }
        QCOMPARE(overlay.setValue(QStringLiteral("deep"), deep).reason,
                 GrayEngine::ConfigurationWriteReason::ValueTooDeep);

        QJsonArray nodes;
        for (int index = 0;
             index < GrayEngine::ConfigurationOverlay::MaximumValueNodes + 1;
             ++index) {
            nodes.append(index);
        }
        QCOMPARE(overlay.setValue(QStringLiteral("nodes"), nodes).reason,
                 GrayEngine::ConfigurationWriteReason::ValueTooManyNodes);

        const QString large(
            GrayEngine::ConfigurationOverlay::MaximumValueSerializedBytes + 1,
            QLatin1Char('x'));
        QCOMPARE(overlay.setValue(QStringLiteral("large"), large).reason,
                 GrayEngine::ConfigurationWriteReason::ValueTooLarge);
        QCOMPARE(overlay.overrideCount(), count);
        QCOMPARE(overlay.overlayBytes(), bytes);
    }

    void rejectsEntryAndAggregateBytePressureWithoutPartialWrites() {
        GrayEngine::ConfigurationOverlay entries;
        for (int index = 0;
             index < GrayEngine::ConfigurationOverlay::MaximumOverlayEntries;
             ++index) {
            QVERIFY(entries.setValue(
                QStringLiteral("key-%1").arg(index), index).accepted());
        }
        QCOMPARE(entries.overrideCount(),
                 GrayEngine::ConfigurationOverlay::MaximumOverlayEntries);
        QCOMPARE(entries.setValue(QStringLiteral("overflow"), 1).reason,
                 GrayEngine::ConfigurationWriteReason::TooManyEntries);
        QCOMPARE(entries.overrideCount(),
                 GrayEngine::ConfigurationOverlay::MaximumOverlayEntries);

        GrayEngine::ConfigurationOverlay bytes;
        const QString chunk(240 * 1024, QLatin1Char('x'));
        for (int index = 0; index < 4; ++index) {
            QVERIFY(bytes.setValue(
                QStringLiteral("blob-%1").arg(index), chunk).accepted());
        }
        const int retainedCount = bytes.overrideCount();
        const int retainedBytes = bytes.overlayBytes();
        QCOMPARE(bytes.setValue(QStringLiteral("blob-overflow"), chunk).reason,
                 GrayEngine::ConfigurationWriteReason::OverlayTooLarge);
        QCOMPARE(bytes.overrideCount(), retainedCount);
        QCOMPARE(bytes.overlayBytes(), retainedBytes);
    }
};

QTEST_MAIN(EngineConfigurationTest)
#include "tst_engine_configuration.moc"
