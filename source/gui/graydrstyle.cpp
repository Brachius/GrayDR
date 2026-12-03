#include "graydrstyle.h"

#include <QFontMetrics>
#include <QLinearGradient>
#include <QPainter>
#include <QPixmap>
#include <QRadialGradient>
#include <QStyleOption>
#include <QStyleOptionDockWidget>

#include "ornateframecache.h"
#include <QStyleOptionTab>

namespace {
void drawOrnateTitleBand(QPainter* painter, const QRect& rect) {
    const QPixmap texture(QStringLiteral(":/window/images/graydr_dark_texture.png"));
    if(!texture.isNull()) {
        painter->drawTiledPixmap(rect, texture);
    } else {
        painter->fillRect(rect, QColor("#071016"));
    }

    QLinearGradient shade(rect.topLeft(), rect.bottomLeft());
    shade.setColorAt(0.0, QColor(38, 72, 91, 90));
    shade.setColorAt(0.48, QColor(8, 21, 29, 85));
    shade.setColorAt(1.0, QColor(0, 3, 5, 165));
    painter->fillRect(rect, shade);

    const QPixmap frame(QStringLiteral(":/window/images/graydr_ornate_frame.png"));
    if(frame.isNull() || rect.width() < 8) {
        return;
    }

    const int sourceBand = qMin(138, frame.height());
    const int sourceCap = qMin(152, frame.width() / 3);
    const int destinationCap = qMin(48, rect.width() / 3);
    const int centerWidth = qMax(0, rect.width() - (destinationCap * 2));

    painter->drawPixmap(QRect(rect.left(), rect.top(), destinationCap, rect.height()), frame,
                        QRect(0, 0, sourceCap, sourceBand));
    if(centerWidth > 0) {
        painter->drawPixmap(QRect(rect.left() + destinationCap, rect.top(),
                                  centerWidth, rect.height()), frame,
                            QRect(sourceCap, 0, frame.width() - (sourceCap * 2), sourceBand));
    }
    painter->drawPixmap(QRect(rect.right() - destinationCap + 1, rect.top(),
                              destinationCap, rect.height()), frame,
                        QRect(frame.width() - sourceCap, 0, sourceCap, sourceBand));
}
}

GrayDrStyle::GrayDrStyle(QStyle* baseStyle) : QProxyStyle(baseStyle) {
}

void GrayDrStyle::drawPrimitive(PrimitiveElement element, const QStyleOption* option,
                                QPainter* painter, const QWidget* widget) const {
    if(element == PE_PanelLineEdit && widget) {
        const QVariant background = widget->property("graydrCommandBackground");
        if(background.isValid()) {
            painter->fillRect(option->rect, qvariant_cast<QBrush>(background));
            return;
        }
    }

    QProxyStyle::drawPrimitive(element, option, painter, widget);
}

void GrayDrStyle::drawControl(ControlElement element, const QStyleOption* option,
                              QPainter* painter, const QWidget* widget) const {
    if(element == CE_DockWidgetTitle) {
        const QStyleOptionDockWidget* dockOption =
            qstyleoption_cast<const QStyleOptionDockWidget*>(option);
        if(!dockOption) {
            QProxyStyle::drawControl(element, option, painter, widget);
            return;
        }

        painter->save();
        painter->setRenderHint(QPainter::Antialiasing, true);

        const QRect outer = option->rect.adjusted(0, 0, -1, -1);
        painter->setPen(QColor("#020609"));
        painter->setBrush(Qt::NoBrush);
        painter->drawRect(outer);
        drawCachedOrnateChrome(painter, outer.adjusted(1, 1, -1, -1),
                               QStringLiteral("docktitle"),
                               [](QPainter* p, const QRect& r) {
            drawOrnateTitleBand(p, r);
        });

        painter->setPen(QColor("#65b7e5"));
        painter->drawLine(outer.left() + 1, outer.top() + 1,
                          outer.right() - 1, outer.top() + 1);
        painter->setPen(QColor("#17384a"));
        painter->drawLine(outer.left() + 1, outer.bottom() - 1,
                          outer.right() - 1, outer.bottom() - 1);

        const int centerY = outer.center().y();
        QRadialGradient gem(QPointF(7.5, centerY - 0.5), 5.0);
        gem.setColorAt(0.0, QColor("#aee9ff"));
        gem.setColorAt(0.35, QColor("#3e92c1"));
        gem.setColorAt(0.72, QColor("#123c55"));
        gem.setColorAt(1.0, QColor("#02070b"));
        painter->setPen(QColor("#6ab7df"));
        painter->setBrush(gem);
        painter->drawEllipse(QPointF(8.0, centerY), 4.5, 4.5);

        QRect textArea = subElementRect(SE_DockWidgetTitleBarText,
                                        dockOption, widget);
        textArea.setLeft(qMax(textArea.left(), outer.left() + 16));
        textArea.adjust(3, 1, -2, -1);

        QFont titleFont = painter->font();
        titleFont.setFamily(QStringLiteral("Segoe UI"));
        titleFont.setPointSizeF(qMax(7.0, titleFont.pointSizeF() - 1.0));
        titleFont.setBold(true);
        painter->setFont(titleFont);
        QFontMetrics metrics(titleFont);
        const QString title = metrics.elidedText(dockOption->title,
                                                  Qt::ElideRight,
                                                  textArea.width() - 12);
        const int capsuleWidth = qMin(textArea.width(), metrics.horizontalAdvance(title) + 18);
        QRect capsule(textArea.left(), textArea.top(), capsuleWidth, textArea.height());

        QLinearGradient capsuleGradient(capsule.topLeft(), capsule.bottomLeft());
        capsuleGradient.setColorAt(0.0, QColor("#183b50"));
        capsuleGradient.setColorAt(0.48, QColor("#0b2638"));
        capsuleGradient.setColorAt(1.0, QColor("#06131c"));
        painter->setPen(QColor("#2f759a"));
        painter->setBrush(capsuleGradient);
        painter->drawRoundedRect(capsule, 5.0, 5.0);

        painter->setPen(QColor("#d9f3ff"));
        painter->drawText(capsule.adjusted(9, 0, -5, 0),
                          Qt::AlignVCenter | Qt::AlignLeft | Qt::TextSingleLine,
                          title);
        painter->restore();
        return;
    }

    if(element == CE_TabBarTabShape) {
        const QStyleOptionTab* tabOption = qstyleoption_cast<const QStyleOptionTab*>(option);
        if(!tabOption) {
            QProxyStyle::drawControl(element, option, painter, widget);
            return;
        }

        painter->save();
        const bool selected = option->state & State_Selected;
        const QRect tabRect = option->rect.adjusted(0, 0, -1, -1);
        QLinearGradient tabGradient(tabRect.topLeft(), tabRect.bottomLeft());
        if(selected) {
            tabGradient.setColorAt(0.0, QColor("#244e66"));
            tabGradient.setColorAt(0.48, QColor("#15364a"));
            tabGradient.setColorAt(1.0, QColor("#07141d"));
        } else {
            tabGradient.setColorAt(0.0, QColor("#17242c"));
            tabGradient.setColorAt(1.0, QColor("#080d11"));
        }

        painter->setPen(selected ? QColor("#3e8db8") : QColor("#223b4a"));
        painter->setBrush(tabGradient);
        painter->drawRect(tabRect);
        painter->setPen(selected ? QColor("#68c6f4") : QColor("#294c60"));
        painter->drawLine(tabRect.left() + 1, tabRect.top() + 1,
                          tabRect.right() - 1, tabRect.top() + 1);
        if(selected) {
            painter->setPen(QColor("#1e6f99"));
            painter->drawLine(tabRect.left() + 2, tabRect.bottom() - 1,
                              tabRect.right() - 2, tabRect.bottom() - 1);
        }
        painter->restore();
        return;
    }

    if(element == CE_TabBarTabLabel) {
        const QStyleOptionTab* tabOption = qstyleoption_cast<const QStyleOptionTab*>(option);
        if(!tabOption) {
            QProxyStyle::drawControl(element, option, painter, widget);
            return;
        }

        painter->save();
        QFont tabFont = painter->font();
        tabFont.setPointSizeF(qMax(7.0, tabFont.pointSizeF() - 1.0));
        tabFont.setBold(option->state & State_Selected);
        painter->setFont(tabFont);
        painter->setPen((option->state & State_Selected)
                        ? QColor("#effaff") : QColor("#aab8c0"));
        painter->drawText(option->rect.adjusted(6, 0, -6, 0),
                          Qt::AlignCenter | Qt::TextSingleLine,
                          tabOption->text);
        painter->restore();
        return;
    }

    QProxyStyle::drawControl(element, option, painter, widget);
}

int GrayDrStyle::pixelMetric(PixelMetric metric, const QStyleOption* option,
                             const QWidget* widget) const {
    switch(metric) {
    case PM_DockWidgetTitleMargin:
        return 2;
    case PM_DockWidgetTitleBarButtonMargin:
        return 1;
    case PM_DockWidgetSeparatorExtent:
    case PM_SplitterWidth:
        return 10;
    case PM_TabBarTabVSpace:
        return 5;
    case PM_TabBarTabHSpace:
        return 14;
    default:
        return QProxyStyle::pixelMetric(metric, option, widget);
    }
}
