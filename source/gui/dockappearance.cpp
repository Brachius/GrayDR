#include "dockappearance.h"

#include <QAction>
#include <QColorDialog>
#include <QMenu>
#include <QVariant>

#include "generalsettings.h"
#include "windowfacade.h"

namespace {

QColor storedColor(const QString& windowId, const char* key) {
    const QVariant value = GeneralSettings::getInstance()->getParameter(
        windowId + QLatin1Char('/') + QLatin1String(key), QVariant());
    if (value.isNull()) return QColor();
    const QColor color = value.value<QColor>();
    return color.isValid() ? color : QColor();
}

void storeColor(const QString& windowId, const char* key, const QColor& color) {
    GeneralSettings::getInstance()->setParameter(
        windowId + QLatin1Char('/') + QLatin1String(key),
        color.isValid() ? QVariant(color) : QVariant());
}

} // namespace

namespace DockAppearance {

QFont font(WindowFacade* facade, const QString& windowId) {
    const QVariant value = GeneralSettings::getInstance()->getParameter(
        windowId + QStringLiteral("/font"), QVariant());
    QFont font = value.isNull() ? facade->dockFontDefault()
                                : value.value<QFont>();
    font.setStyleStrategy(QFont::PreferAntialias);
    return font;
}

QColor textColor(WindowFacade* facade, const QString& windowId) {
    const QColor own = storedColor(windowId, "fontColor");
    return own.isValid() ? own : facade->dockFontColorDefault();
}

QColor background(WindowFacade* facade, const QString& windowId) {
    const QColor own = storedColor(windowId, "background");
    return own.isValid() ? own : facade->dockBackgroundDefault();
}

bool hasOwnTextColor(const QString& windowId) {
    return storedColor(windowId, "fontColor").isValid();
}

bool hasOwnBackground(const QString& windowId) {
    return storedColor(windowId, "background").isValid();
}

void addColorActions(QMenu* menu, QWidget* dialogParent,
                     const QString& windowId, WindowFacade* facade,
                     std::function<void()> reapply) {
    QAction* textAct = new QAction(QObject::tr("Set Text Color\t"), menu);
    menu->addAction(textAct);
    QObject::connect(textAct, &QAction::triggered, menu,
                     [windowId, facade, dialogParent, reapply]() {
        const QColor chosen = QColorDialog::getColor(
            textColor(facade, windowId), dialogParent,
            QObject::tr("Text color for this window"));
        if (!chosen.isValid()) return;
        storeColor(windowId, "fontColor", chosen);
        reapply();
    });

    QAction* backgroundAct = new QAction(QObject::tr("Set Background\t"), menu);
    menu->addAction(backgroundAct);
    QObject::connect(backgroundAct, &QAction::triggered, menu,
                     [windowId, facade, dialogParent, reapply]() {
        const QColor chosen = QColorDialog::getColor(
            background(facade, windowId), dialogParent,
            QObject::tr("Background for this window"));
        if (!chosen.isValid()) return;
        storeColor(windowId, "background", chosen);
        reapply();
    });

    QAction* clearAct = new QAction(QObject::tr("Clear Colors\t"), menu);
    menu->addAction(clearAct);
    QObject::connect(clearAct, &QAction::triggered, menu,
                     [windowId, reapply]() {
        storeColor(windowId, "fontColor", QColor());
        storeColor(windowId, "background", QColor());
        reapply();
    });
}

} // namespace DockAppearance
