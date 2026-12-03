#include "vitalsindicator.h"

#include <QPainter>
#include <QPainterPath>
#include <QPaintEvent>

#include "defaultvalues.h"
#include "../ornateframecache.h"

namespace {
void drawOrnateFrame(QPainter* painter, const QRect& rect) {
    const QPixmap frame(QStringLiteral(":/window/images/graydr_ornate_frame.png"));
    if(frame.isNull() || rect.width() < 10 || rect.height() < 10) return;

    const int sourceSlice = qMin(138, qMin(frame.width(), frame.height()) / 3);
    const int slice = qMin(7, qMin(rect.width(), rect.height()) / 2);
    const int sourceMiddleWidth = frame.width() - (sourceSlice * 2);
    const int sourceMiddleHeight = frame.height() - (sourceSlice * 2);
    const int middleWidth = rect.width() - (slice * 2);
    const int middleHeight = rect.height() - (slice * 2);

    painter->drawPixmap(QRect(rect.left(), rect.top(), slice, slice), frame,
                        QRect(0, 0, sourceSlice, sourceSlice));
    painter->drawPixmap(QRect(rect.right() - slice + 1, rect.top(), slice, slice), frame,
                        QRect(frame.width() - sourceSlice, 0, sourceSlice, sourceSlice));
    painter->drawPixmap(QRect(rect.left(), rect.bottom() - slice + 1, slice, slice), frame,
                        QRect(0, frame.height() - sourceSlice, sourceSlice, sourceSlice));
    painter->drawPixmap(QRect(rect.right() - slice + 1, rect.bottom() - slice + 1,
                              slice, slice), frame,
                        QRect(frame.width() - sourceSlice, frame.height() - sourceSlice,
                              sourceSlice, sourceSlice));
    painter->drawPixmap(QRect(rect.left() + slice, rect.top(), middleWidth, slice), frame,
                        QRect(sourceSlice, 0, sourceMiddleWidth, sourceSlice));
    painter->drawPixmap(QRect(rect.left() + slice, rect.bottom() - slice + 1,
                              middleWidth, slice), frame,
                        QRect(sourceSlice, frame.height() - sourceSlice,
                              sourceMiddleWidth, sourceSlice));
    painter->drawPixmap(QRect(rect.left(), rect.top() + slice, slice, middleHeight), frame,
                        QRect(0, sourceSlice, sourceSlice, sourceMiddleHeight));
    painter->drawPixmap(QRect(rect.right() - slice + 1, rect.top() + slice,
                              slice, middleHeight), frame,
                        QRect(frame.width() - sourceSlice, sourceSlice,
                              sourceSlice, sourceMiddleHeight));
}
}

OrnateVitalBar::OrnateVitalBar(const QColor& color, QWidget* parent)
    : QProgressBar(parent), fillColor(color) {
    setOrientation(Qt::Horizontal);
    setTextVisible(false);
    setRange(0, 100);
}

void OrnateVitalBar::paintEvent(QPaintEvent* event) {
    Q_UNUSED(event)

    QPainter painter(this);
    const QRect outer = rect().adjusted(1, 1, -2, -2);
    QPainterPath panel;
    panel.moveTo(outer.left() + 5, outer.top());
    panel.lineTo(outer.right() - 5, outer.top());
    panel.lineTo(outer.right(), outer.top() + 5);
    panel.lineTo(outer.right(), outer.bottom() - 5);
    panel.lineTo(outer.right() - 5, outer.bottom());
    panel.lineTo(outer.left() + 5, outer.bottom());
    panel.lineTo(outer.left(), outer.bottom() - 5);
    panel.lineTo(outer.left(), outer.top() + 5);
    panel.closeSubpath();

    QColor panelTint = fillColor.toHsl();
    panelTint.setHsl(panelTint.hslHue(),
                     qRound(panelTint.hslSaturation() * 0.28), 18);
    QLinearGradient shell(outer.topLeft(), outer.bottomLeft());
    shell.setColorAt(0.0, QColor(30, 39, 44));
    shell.setColorAt(0.18, panelTint.lighter(125));
    shell.setColorAt(0.58, QColor(5, 9, 12));
    shell.setColorAt(1.0, QColor(1, 3, 5));
    painter.setPen(QPen(QColor(2, 6, 8), 1.0));
    painter.setBrush(shell);
    painter.drawPath(panel);

    const QRect well = outer.adjusted(5, 4, -5, -4);
    painter.setPen(QColor(38, 62, 74));
    painter.setBrush(QColor(2, 5, 7));
    painter.drawRect(well);

    const qreal ratio = qBound(0.0, (value() - minimum()) /
        qreal(qMax(1, maximum() - minimum())), 1.0);
    if(ratio > 0.0) {
        QRect fillRect = well.adjusted(1, 1, -1, -1);
        fillRect.setWidth(qMax(1, qRound(fillRect.width() * ratio)));
        QColor muted = fillColor.toHsl();
        muted.setHsl(muted.hslHue(),
                     qRound(muted.hslSaturation() * 0.45),
                     qMin(88, qRound(muted.lightness() * 0.48)));
        QLinearGradient fill(fillRect.topLeft(), fillRect.bottomLeft());
        fill.setColorAt(0.0, muted.lighter(130));
        fill.setColorAt(0.35, muted);
        fill.setColorAt(1.0, muted.darker(155));
        painter.fillRect(fillRect, fill);
        painter.setPen(QColor(235, 244, 247, 24));
        painter.drawLine(fillRect.left(), fillRect.top(),
                         fillRect.right(), fillRect.top());
    }

    painter.setBrush(Qt::NoBrush);
    painter.setPen(QColor(54, 82, 96));
    painter.drawPath(panel.translated(0, 1));
    painter.setPen(QColor(1, 4, 6));
    painter.drawLine(outer.left() + 6, outer.bottom(),
                     outer.right() - 6, outer.bottom());

    painter.save();
    painter.setOpacity(0.48);
    drawCachedOrnateChrome(&painter, outer, QStringLiteral("vitals"),
                           [](QPainter* p, const QRect& r) {
        drawOrnateFrame(p, r);
    });
    painter.restore();

    QString title = objectName();
    if(!title.isEmpty()) title[0] = title.at(0).toUpper();
    QFont labelFont(QStringLiteral("Segoe UI"), 9);
    labelFont.setWeight(QFont::DemiBold);
    painter.setFont(labelFont);
    painter.setPen(QColor(202, 207, 210));
    painter.drawText(outer, Qt::AlignCenter,
                     QStringLiteral("%1 %2%").arg(title).arg(value()));
}

VitalsIndicator::VitalsIndicator(QObject *parent) : QObject(parent) {
}

QProgressBar* VitalsIndicator::vitalsProgress(const char* obName, const QColor& color, qint8 value) {
    QProgressBar* bar = new OrnateVitalBar(color);
    bar->setObjectName(obName);
    bar->setStyleSheet("QToolTip {"
                       "color: #F8F8F8;"
                       "font: 11pt \"" TOOLBAR_FONT "\";"
                       "background-color: #111a20;"
                       "border: 1px solid #557485;"
                       "padding: 2px; "
                       "}");
    bar->setValue(value);
    bar->setToolTip(QString(obName) + " " + QString::number(value) + "%");

    return bar;
}

QFrame* VitalsIndicator::vitalsFrame(QProgressBar* bar) {
    QFrame* bgFrame = new QFrame();
    bgFrame->setMinimumWidth(T_VITALS_W);
    bgFrame->setFixedHeight(T_VITALS_H);
    bgFrame->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    bgFrame->setStyleSheet("QFrame { background: transparent; border: 0; }");
    QHBoxLayout* bgFLay = new QHBoxLayout(bgFrame);
    bgFLay->setContentsMargins(0, 0, 0, 0);
    bgFLay->addWidget(bar);

    return bgFrame;
}

void VitalsIndicator::setScale(float scale) {
    healthIndicator->setMinimumWidth(T_VITALS_W * scale);
    healthIndicator->setFixedHeight(T_VITALS_H * scale);

    manaIndicator->setMinimumWidth(T_VITALS_W * scale);
    manaIndicator->setFixedHeight(T_VITALS_H * scale);

    concentrationIndicator->setMinimumWidth(T_VITALS_W * scale);
    concentrationIndicator->setFixedHeight(T_VITALS_H * scale);

    fatigueIndicator->setMinimumWidth(T_VITALS_W * scale);
    fatigueIndicator->setFixedHeight(T_VITALS_H * scale);

    spiritIndicator->setMinimumWidth(T_VITALS_W * scale);
    spiritIndicator->setFixedHeight(T_VITALS_H * scale);
}

QWidget* VitalsIndicator::create() {
    vitalsWidget = new QWidget;
    vitalsWidget->setObjectName("graydrVitalsCluster");
    vitalsWidget->setStyleSheet(QStringLiteral(
        "QWidget#graydrVitalsCluster {"
        "  background: transparent;"
        "  border: 0;"
        "}"
    ));
    vitalsWidget->setFixedHeight(T_VITALS_H + 4);
    vitalsWidget->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    QHBoxLayout* hLayout = new QHBoxLayout(vitalsWidget);
    hLayout->setContentsMargins(2, 2, 2, 2);
    hLayout->setSpacing(6);

    healthBar = vitalsProgress("health", QColor(180, 61, 67), 100);
    healthIndicator = vitalsFrame(healthBar);
    hLayout->addWidget(healthIndicator);

    manaBar = vitalsProgress("mana", QColor(102, 155, 213), 100);
    manaIndicator = vitalsFrame(manaBar);
    hLayout->addWidget(manaIndicator);

    spiritBar = vitalsProgress("spirit", QColor(190, 207, 222), 100);
    spiritIndicator = vitalsFrame(spiritBar);
    hLayout->addWidget(spiritIndicator);

    fatigueBar = vitalsProgress("fatigue", QColor(213, 166, 91), 100);
    fatigueIndicator = vitalsFrame(fatigueBar);
    hLayout->addWidget(fatigueIndicator);

    concentrationBar = vitalsProgress("concentration", QColor(160, 126, 190), 100);
    concentrationIndicator = vitalsFrame(concentrationBar);
    hLayout->addWidget(concentrationIndicator);

    vitalsWidget->setLayout(hLayout);

    return vitalsWidget;
}

VitalsIndicator::~VitalsIndicator() {
    delete healthBar;
    delete manaBar;
    delete concentrationBar;
    delete fatigueBar;
    delete spiritBar;
    delete vitalsWidget;
}
