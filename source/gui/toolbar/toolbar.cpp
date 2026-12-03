#include "toolbar.h"

#include "mainwindow.h"
#include "commandline.h"
#include "roundtimedisplay.h"
#include "toolbar/vitalsindicator.h"
#include "gamedatacontainer.h"

#include <QResizeEvent>

namespace {
class CenteredTimerBand : public QWidget {
public:
    CenteredTimerBand(QWidget* anchorWindow, QWidget* roundTime,
                      QWidget* vitals, QWidget* castTime)
        : QWidget(anchorWindow), anchorWindow(anchorWindow),
          roundTime(roundTime), vitals(vitals), castTime(castTime) {
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        setFixedHeight(42);

        roundTime->setParent(this);
        vitals->setParent(this);
        castTime->setParent(this);

        const QSize vitalSize = vitals->sizeHint().expandedTo(
            vitals->minimumSizeHint());
        vitals->setFixedSize(vitalSize);
        setMinimumWidth(roundTime->width() + vitalSize.width() +
                        castTime->width() + (spacing * 2));
    }

protected:
    void resizeEvent(QResizeEvent* event) override {
        QWidget::resizeEvent(event);

        const int vitalWidth = vitals->width();
        const int groupWidth = roundTime->width() + vitalWidth +
                               castTime->width() + (spacing * 2);
        const int halfGroup = groupWidth / 2;
        const int appCenter = mapFrom(anchorWindow,
            QPoint(anchorWindow->width() / 2, 0)).x();
        const int centerX = qBound(halfGroup, appCenter,
                                   width() - halfGroup);
        const int y = (height() - roundTime->height()) / 2;
        const int vitalLeft = centerX - (vitalWidth / 2);

        vitals->move(vitalLeft, (height() - vitals->height()) / 2);
        roundTime->move(vitalLeft - spacing - roundTime->width(), y);
        castTime->move(vitalLeft + vitalWidth + spacing, y);
    }

private:
    static const int spacing = 8;
    QWidget* anchorWindow;
    QWidget* roundTime;
    QWidget* vitals;
    QWidget* castTime;
};
}

Toolbar::Toolbar(QObject *parent) : QObject(parent) {
    mainWindow = (MainWindow*)parent;
    // Per-window session data (see roomwindow.cpp) — not the singleton.
    gameDataContainer = mainWindow->getGameDataContainer();
    vitalsIndicator = new VitalsIndicator(this);
}

MainWindow* Toolbar::getMainWindow() {
    return mainWindow;
}

void Toolbar::loadToolbar() {
    mainWindow->setToolbarAllowedAreas(Qt::BottomToolBarArea);
    mainWindow->moveMainToolbarToBottom();

    QWidget* vitalsWidget = vitalsIndicator->create();
    vitalsWidget->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    mainWindow->addToolbarWidget(vitalsWidget);
}

void Toolbar::updateVitals(QString name, QString value) {
    int intValue = value.toInt();
    if(name == "health") {
        gameDataContainer->setHealth(intValue);
        vitalsIndicator->healthBar->setValue(intValue);
        vitalsIndicator->healthBar->setToolTip("Health: " + value + "%");
        vitalsIndicator->healthBar->repaint();
    } else if(name == "concentration") {
        gameDataContainer->setConcentration(intValue);
        vitalsIndicator->concentrationBar->setValue(intValue);
        vitalsIndicator->concentrationBar->setToolTip("Concentration: " + value + "%");
        vitalsIndicator->concentrationBar->repaint();
    } else if(name == "stamina") {
        gameDataContainer->setFatigue(intValue);
        vitalsIndicator->fatigueBar->setValue(intValue);
        vitalsIndicator->fatigueBar->setToolTip("Fatigue: " + value + "%");
        vitalsIndicator->fatigueBar->repaint();
    } else if(name == "spirit") {
        gameDataContainer->setSpirit(intValue);
        vitalsIndicator->spiritBar->setValue(intValue);
        vitalsIndicator->spiritBar->setToolTip("Spirit: " + value + "%");
        vitalsIndicator->spiritBar->repaint();
    } else if(name == "mana") {
        gameDataContainer->setMana(intValue);
        vitalsIndicator->manaBar->setValue(intValue);
        vitalsIndicator->manaBar->setToolTip("Mana: " + value + "%");
        vitalsIndicator->manaBar->repaint();
    }
}

Toolbar::~Toolbar() {
    delete vitalsIndicator;
}
