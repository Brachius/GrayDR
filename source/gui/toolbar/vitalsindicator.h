#ifndef VITALSINDICATOR_H
#define VITALSINDICATOR_H

#include <QObject>
#include <QtGui>
#include <QProgressBar>
#include <QHBoxLayout>
#include <QColor>

#define T_VITALS_W 120
#define T_VITALS_H 30

class OrnateVitalBar : public QProgressBar {
public:
    explicit OrnateVitalBar(const QColor& fillColor, QWidget* parent = 0);

protected:
    void paintEvent(QPaintEvent* event);

private:
    QColor fillColor;
};

class VitalsIndicator : public QObject {
    Q_OBJECT
public:
    VitalsIndicator(QObject *parent = 0);
    ~VitalsIndicator();

    QWidget* create();
    void setScale(float scale);

    QWidget* vitalsWidget;
    QProgressBar* healthBar;
    QProgressBar* concentrationBar;
    QProgressBar* fatigueBar;
    QProgressBar* spiritBar;
    QProgressBar* manaBar;

    QFrame* healthIndicator;
    QFrame* manaIndicator;
    QFrame* concentrationIndicator;
    QFrame* fatigueIndicator;
    QFrame* spiritIndicator;

private:
    QProgressBar* vitalsProgress(const char*, const QColor&, qint8);
    QFrame* vitalsFrame(QProgressBar*);

signals:

public slots:

};

#endif // VITALSINDICATOR_H
