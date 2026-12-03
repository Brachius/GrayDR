#ifndef MASTERTRAINSTUDIOPAGE_H
#define MASTERTRAINSTUDIOPAGE_H

#include "../engine/mastertrainconfiguration.h"
#include "configurationstudiopage.h"

#include <QSet>
#include <QWidget>

#include <functional>
#include <utility>

class QCheckBox;
class QLabel;
class QScrollArea;
class QVBoxLayout;

namespace GrayEngine { class UserConfigurationService; }

class MasterTrainStudioPage : public QWidget, public ConfigurationStudioPage {
    Q_OBJECT

public:
    MasterTrainStudioPage(GrayEngine::UserConfigurationService *service,
                          const QString &characterId,
                          QWidget *parent = nullptr);

    QWidget *widget() override { return this; }
    bool isDirty() const override;
    bool saveChanges(QString *error) override;
    void reloadFromConfiguration() override;
    void setChangeHandler(std::function<void()> handler) override {
        changeHandler_ = std::move(handler);
    }
    bool applyPendingTo(QJsonObject *characterRoot, QString *error) override;
    void reload() { reloadFromConfiguration(); }

private:
    const GrayEngine::MasterTrainActivityDefinition *definitionFor(
            const QString &activity) const;
    void rebuildCards(int focusCard = -1, bool scrollToCard = false);
    void addTrainingActivity();
    void addHook(int planIndex, bool before);
    void removeHook(int planIndex, bool before, int hookIndex);
    void moveActivity(int planIndex, int offset);
    void removeActivity(int planIndex);
    void markChanged();
    GrayEngine::MasterTrainConfiguration collect(QString *error) const;

    GrayEngine::UserConfigurationService *service_ = nullptr;
    QString characterId_;
    QCheckBox *loop_ = nullptr;
    QCheckBox *resume_ = nullptr;
    QScrollArea *cardsScroll_ = nullptr;
    QWidget *cardsHost_ = nullptr;
    QVBoxLayout *cardsLayout_ = nullptr;
    QLabel *status_ = nullptr;
    QList<GrayEngine::MasterTrainActivity> planModel_;
    GrayEngine::MasterTrainConfiguration loaded_;
    QList<GrayEngine::MasterTrainActivityDefinition> catalogDefinitions_;
    QSet<int> collapsedCards_;
    std::function<void()> changeHandler_;
    bool loading_ = false;
};

#endif // MASTERTRAINSTUDIOPAGE_H
