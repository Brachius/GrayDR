#include "graytitlebar.h"

#include "ornateframecache.h"

#include <QApplication>
#include <QEvent>
#include <QFont>
#include <QFontMetrics>
#include <QHBoxLayout>
#include <QLabel>
#include <QLinearGradient>
#include <QMainWindow>
#include <QMenu>
#include <QMenuBar>
#include <QPainter>
#include <QPaintEvent>
#include <QPixmap>
#include <QResizeEvent>
#include <QToolButton>

namespace {
class GrayOptionsButton : public QToolButton {
public:
    explicit GrayOptionsButton(QWidget* parent = nullptr) : QToolButton(parent) {
        setObjectName(QStringLiteral("grayOptionsButton"));
        setFixedSize(108, 26);
        setText(QObject::tr("Options"));
        setFocusPolicy(Qt::NoFocus);
        setCursor(Qt::PointingHandCursor);
        setPopupMode(QToolButton::InstantPopup);
    }

protected:
    void paintEvent(QPaintEvent* event) override {
        Q_UNUSED(event)
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing, true);

        const int right = width() - 1;
        const int bottom = height() - 1;
        const QPolygonF outer(QVector<QPointF>()
            << QPointF(7, 0) << QPointF(right - 7, 0)
            << QPointF(right, 7) << QPointF(right, bottom - 7)
            << QPointF(right - 7, bottom) << QPointF(7, bottom)
            << QPointF(0, bottom - 7) << QPointF(0, 7));

        QLinearGradient fill(0, 0, 0, height());
        if(isDown()) {
            fill.setColorAt(0.0, QColor("#193747"));
            fill.setColorAt(0.5, QColor("#102a37"));
            fill.setColorAt(1.0, QColor("#071219"));
        } else if(underMouse()) {
            fill.setColorAt(0.0, QColor("#24536a"));
            fill.setColorAt(0.48, QColor("#173d50"));
            fill.setColorAt(1.0, QColor("#091820"));
        } else {
            fill.setColorAt(0.0, QColor("#183849"));
            fill.setColorAt(0.48, QColor("#102b38"));
            fill.setColorAt(1.0, QColor("#071218"));
        }
        painter.setPen(QPen(QColor("#02070a"), 2));
        painter.setBrush(fill);
        painter.drawPolygon(outer);

        const QPolygonF inner(QVector<QPointF>()
            << QPointF(8, 3) << QPointF(right - 8, 3)
            << QPointF(right - 3, 8) << QPointF(right - 3, bottom - 8)
            << QPointF(right - 8, bottom - 3) << QPointF(8, bottom - 3)
            << QPointF(3, bottom - 8) << QPointF(3, 8));
        QLinearGradient rim(0, 0, width(), 0);
        rim.setColorAt(0.0, QColor("#21485b"));
        rim.setColorAt(0.44, QColor("#326e87"));
        rim.setColorAt(0.56, QColor("#3d8ca8"));
        rim.setColorAt(1.0, QColor("#183b4d"));
        painter.setPen(QPen(QBrush(rim), 1));
        painter.setBrush(Qt::NoBrush);
        painter.drawPolygon(inner);

        QFont buttonFont(QStringLiteral("Segoe UI"), 8);
        buttonFont.setBold(true);
        painter.setFont(buttonFont);
        painter.setPen(QColor("#d7e9f1"));
        painter.drawText(rect().adjusted(1, 0, -10, 0), Qt::AlignCenter,
                         QObject::tr("Options"));
        painter.setPen(QColor("#86b4c8"));
        painter.drawText(QRect(width() - 18, 0, 12, height()),
                         Qt::AlignCenter, QString::fromUtf8("\xE2\x96\xBE"));
    }
};
}

GrayTitleBar::GrayTitleBar(QMainWindow* window, QMenuBar* menuBar)
    : QWidget(window), window(window) {
    setObjectName("grayTitleBar");
    setFixedHeight(36);
    setStyleSheet(QStringLiteral(
        "QWidget#grayTitleBar {"
        "  background: transparent;"
        "  border: 0;"
        "}"
        "QLabel#grayWindowTitle {"
        "  background: qlineargradient(x1: 0, y1: 0, x2: 0, y2: 1,"
        "                              stop: 0 #173746, stop: 0.48 #0c222d,"
        "                              stop: 1 #050d12);"
        "  color: #dcecf4;"
        "  border: 1px solid #376f88;"
        "  border-bottom-color: #173b4d;"
        "  border-radius: 8px;"
        "  font-family: 'Segoe UI';"
        "  font-size: 9pt;"
        "  font-weight: 600;"
        "}"
        "QToolButton[windowControl=\"true\"] {"
        "  background: transparent;"
        "  color: #76b5d1;"
        "  border: 0;"
        "  min-width: 30px;"
        "  max-width: 30px;"
        "  min-height: 24px;"
        "  max-height: 24px;"
        "  font-family: 'Segoe UI Symbol';"
        "  font-size: 11pt;"
        "}"
        "QToolButton[windowControl=\"true\"]:hover {"
        "  background: rgba(34, 84, 108, 92);"
        "  color: #ffffff;"
        "}"
        "QToolButton[windowControl=\"true\"]:pressed {"
        "  background: rgba(13, 48, 65, 130);"
        "  color: #9dd7ef;"
        "}"
    ));

    QHBoxLayout* layout = new QHBoxLayout(this);
    layout->setContentsMargins(10, 0, 6, 0);
    layout->setSpacing(4);

    QLabel* iconLabel = new QLabel(this);
    iconLabel->setFixedSize(16, 16);
    iconLabel->setPixmap(window->windowIcon().pixmap(14, 14));
    layout->addWidget(iconLabel);

    titleLabel = new QLabel(displayTitle(window->windowTitle()), this);
    titleLabel->setObjectName("grayWindowTitle");
    titleLabel->setAlignment(Qt::AlignCenter);
    titleLabel->setAttribute(Qt::WA_TransparentForMouseEvents);

    layout->addStretch(1);

    GrayOptionsButton* optionsButton = new GrayOptionsButton(this);
    QMenu* optionsMenu = new QMenu(optionsButton);
    const QList<QAction*> menus = menuBar->actions();
    for(QAction* menuAction : menus) {
        optionsMenu->addAction(menuAction);
    }
    optionsButton->setMenu(optionsMenu);
    layout->addWidget(optionsButton);
    layout->addSpacing(44);

    QToolButton* minimizeButton = createButton(QString::fromUtf8("\xE2\x80\x94"),
                                               tr("Minimize"));
    maximizeButton = createButton(QString::fromUtf8("\xE2\x96\xA1"),
                                  tr("Maximize"));
    QToolButton* exitButton = createButton(QString::fromUtf8("\xE2\x8F\xBB"),
                                           tr("Exit GrayDR completely"));
    exitButton->setObjectName("grayExitButton");
    QToolButton* closeButton = createButton(QString::fromUtf8("\xC3\x97"),
                                            tr("Hide to tray"));
    closeButton->setObjectName("grayCloseButton");
    layout->addWidget(minimizeButton);
    layout->addWidget(maximizeButton);
    layout->addWidget(exitButton);
    layout->addWidget(closeButton);

    connect(minimizeButton, &QToolButton::clicked, window, &QWidget::showMinimized);
    connect(maximizeButton, &QToolButton::clicked, [this]() {
        if(this->window->isMaximized()) {
            QMetaObject::invokeMethod(this->window, "restoreWindow");
        } else {
            this->window->showMaximized();
        }
    });
    connect(exitButton, SIGNAL(clicked()), window, SLOT(exitApplication()));
    connect(closeButton, &QToolButton::clicked, window, &QWidget::close);
    window->installEventFilter(this);
    updateWindowState();
    positionTitle();
}

void GrayTitleBar::paintEvent(QPaintEvent* event) {
    Q_UNUSED(event)

    QPainter painter(this);
    const QPixmap texture(QStringLiteral(":/window/images/graydr_dark_texture.png"));
    if(!texture.isNull()) {
        painter.drawTiledPixmap(rect(), texture);
    } else {
        painter.fillRect(rect(), QColor("#080c0f"));
    }

    QLinearGradient shade(rect().topLeft(), rect().bottomLeft());
    shade.setColorAt(0.0, QColor(10, 18, 23, 78));
    shade.setColorAt(0.62, QColor(3, 7, 10, 70));
    shade.setColorAt(1.0, QColor(0, 0, 0, 150));
    painter.fillRect(rect(), shade);

    drawCachedOrnateChrome(&painter, QRect(0, 0, width(), height()),
                           QStringLiteral("titlebar"),
                           [](QPainter* p, const QRect& r) {
        const QPixmap frame(QStringLiteral(":/window/images/graydr_ornate_frame.png"));
        if(frame.isNull() || r.width() <= 20) return;
        const int sourceBand = qMin(138, frame.height());
        // Preserve the corner dragons without stretching the source image's
        // pale top rail and center flourish across the character title.
        const int sourceCap = qMin(180, frame.width() / 2);
        const int destinationCap = qMin(118, r.width() / 3);

        p->drawPixmap(QRect(0, 0, destinationCap, r.height()), frame,
                      QRect(0, 0, sourceCap, sourceBand));
        p->drawPixmap(QRect(r.width() - destinationCap, 0, destinationCap, r.height()), frame,
                      QRect(frame.width() - sourceCap, 0, sourceCap, sourceBand));
    });

    painter.setPen(QColor("#416f84"));
    painter.drawLine(0, height() - 2, width(), height() - 2);
    painter.setPen(QColor("#020507"));
    painter.drawLine(0, height() - 1, width(), height() - 1);

    QLinearGradient outerRim(0, 0, width(), 0);
    outerRim.setColorAt(0.0, QColor("#1a4052"));
    outerRim.setColorAt(0.42, QColor("#326f89"));
    outerRim.setColorAt(0.5, QColor("#4b91ad"));
    outerRim.setColorAt(0.58, QColor("#326f89"));
    outerRim.setColorAt(1.0, QColor("#183b4c"));
    painter.setPen(QPen(QBrush(outerRim), 2));
    painter.setBrush(Qt::NoBrush);
    painter.drawRect(QRect(1, 1, width() - 3, height() - 3));
    painter.setPen(QPen(QColor("#102f3e"), 1));
    painter.drawRect(QRect(3, 3, width() - 7, height() - 7));
}

QToolButton* GrayTitleBar::createButton(const QString& text, const QString& toolTip) {
    QToolButton* button = new QToolButton(this);
    button->setText(text);
    button->setToolTip(toolTip);
    button->setFocusPolicy(Qt::NoFocus);
    button->setProperty("windowControl", true);
    button->setAutoRaise(false);
    return button;
}

QString GrayTitleBar::displayTitle(const QString& sourceTitle) const {
    const int openParen = sourceTitle.indexOf('(');
    const int closeParen = sourceTitle.indexOf(')', openParen + 1);
    if(sourceTitle.startsWith(QStringLiteral("GrayDR")) &&
       openParen >= 0 && closeParen > openParen + 1) {
        return sourceTitle.mid(openParen + 1, closeParen - openParen - 1) +
               QStringLiteral("  ") + QChar(0x2014) + QStringLiteral("  GrayDR");
    }

    const QString initialPrefix = QStringLiteral("GrayDR - ");
    if(sourceTitle.startsWith(initialPrefix)) {
        const QString character = sourceTitle.mid(initialPrefix.length()).trimmed();
        if(!character.isEmpty()) {
            return character + QStringLiteral("  ") + QChar(0x2014) +
                   QStringLiteral("  GrayDR");
        }
    }
    return QStringLiteral("GrayDR");
}

void GrayTitleBar::positionTitle() {
    const QFontMetrics metrics(titleLabel->font());
    const int availableWidth = qMax(140, width() - 620);
    const int titleWidth = qMin(qMax(150, metrics.horizontalAdvance(titleLabel->text()) + 32),
                                qMin(380, availableWidth));
    titleLabel->setGeometry((width() - titleWidth) / 2, 6, titleWidth, 23);
    titleLabel->raise();
}

void GrayTitleBar::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    positionTitle();
}

bool GrayTitleBar::isDragRegion(const QPoint& globalPosition) const {
    const QPoint localPosition = mapFromGlobal(globalPosition);
    if(!rect().contains(localPosition)) {
        return false;
    }

    QWidget* child = childAt(localPosition);
    return !qobject_cast<QToolButton*>(child);
}

bool GrayTitleBar::eventFilter(QObject* watched, QEvent* event) {
    if(watched == window) {
        if(event->type() == QEvent::WindowTitleChange) {
            titleLabel->setText(displayTitle(window->windowTitle()));
            positionTitle();
        } else if(event->type() == QEvent::WindowStateChange) {
            updateWindowState();
        }
    }
    return QWidget::eventFilter(watched, event);
}

void GrayTitleBar::updateWindowState() {
    if(window->isMaximized()) {
        maximizeButton->setText(QString::fromUtf8("\xE2\x9D\x90"));
        maximizeButton->setToolTip(tr("Restore"));
    } else {
        maximizeButton->setText(QString::fromUtf8("\xE2\x96\xA1"));
        maximizeButton->setToolTip(tr("Maximize"));
    }
}
