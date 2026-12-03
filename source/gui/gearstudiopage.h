#ifndef GEARSTUDIOPAGE_H
#define GEARSTUDIOPAGE_H

#include "../engine/gearconfiguration.h"
#include "../engine/geardetector.h"
#include "configurationstudiopage.h"

#include <QWidget>
#include <QMap>

#include <functional>
#include <utility>

class QLabel;
class QPushButton;
class QTableWidget;
class QVBoxLayout;

namespace GrayEngine {
class UserConfigurationService;
class EngineSession;
class GearDetector;
}

// The Gear section of the Configuration Studio (character scope):
// a real table of owned gear plus belts, saved to
// characters.<id>.gear in engine.yaml, with one-click Autodetect that
// sweeps the live session's INVENTORY output.
class GearStudioPage : public QWidget, public ConfigurationStudioPage {
    Q_OBJECT

public:
    GearStudioPage(GrayEngine::UserConfigurationService* service,
                   const QString& characterId,
                   GrayEngine::EngineSession* session,
                   std::function<GrayEngine::GearDetector::HandState()>
                       handStateProvider,
                   std::function<void(const QString&)> gameAnnounce = {},
                   QWidget* parent = nullptr);

    QWidget* widget() override { return this; }
    bool isDirty() const override;
    bool saveChanges(QString* error) override;
    void reloadFromConfiguration() override;
    void setChangeHandler(std::function<void()> handler) override {
        changeHandler_ = std::move(handler);
    }
    bool applyPendingTo(QJsonObject* characterRoot, QString* error) override;
    void reload() { reloadFromConfiguration(); }

private slots:
    void autodetect();

private:
    void populate(const GrayEngine::GearConfiguration& configuration);
    GrayEngine::GearConfiguration collect() const;
    void addItemRow(const GrayEngine::GearConfigurationItem& item);
    QTableWidget* addCategoryGroup(const QString& category);
    void addBeltGroup();
    void addBeltRow(const GrayEngine::GearConfigurationBelt& belt);
    void clearCategoryGroups();

    GrayEngine::UserConfigurationService* service_ = nullptr;
    QString characterId_;
    GrayEngine::EngineSession* session_ = nullptr;
    std::function<GrayEngine::GearDetector::HandState()> handStateProvider_;
    std::function<void(const QString&)> gameAnnounce_;
    GrayEngine::GearDetector* detector_ = nullptr;
    QVBoxLayout* groupsLayout_ = nullptr;
    QMap<QString, QTableWidget*> itemTables_;
    QStringList categoryOrder_;
    QTableWidget* beltTable_ = nullptr;
    QLabel* status_ = nullptr;
    QPushButton* autodetect_ = nullptr;
    GrayEngine::GearConfiguration loaded_;
    std::function<void()> changeHandler_;
    bool loading_ = false;
};

#endif // GEARSTUDIOPAGE_H
