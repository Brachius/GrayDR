#ifndef GRAYDRSTYLE_H
#define GRAYDRSTYLE_H

#include <QProxyStyle>

class GrayDrStyle : public QProxyStyle {
public:
    explicit GrayDrStyle(QStyle* baseStyle = nullptr);

    void drawControl(ControlElement element, const QStyleOption* option,
                     QPainter* painter, const QWidget* widget = nullptr) const override;
    void drawPrimitive(PrimitiveElement element, const QStyleOption* option,
                       QPainter* painter, const QWidget* widget = nullptr) const override;
    int pixelMetric(PixelMetric metric, const QStyleOption* option = nullptr,
                    const QWidget* widget = nullptr) const override;
};

#endif // GRAYDRSTYLE_H
