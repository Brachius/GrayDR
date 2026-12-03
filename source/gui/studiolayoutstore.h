#ifndef STUDIOLAYOUTSTORE_H
#define STUDIOLAYOUTSTORE_H

#include <QHash>
#include <QString>
#include <QStringList>

// Configuration Studio presentation preferences, keyed by section
// ("character:crafting"). Two layers: the shared layer (character
// argument empty) applies to every character; a character layer holds
// that character's deltas on top of it — extra hidden fields, "shown"
// markers that undo a shared hide, an order that replaces the shared
// order, and moves that override shared moves. Presentation state
// only — never part of engine.yaml, so organizing the Studio can never
// dirty or conflict with real configuration.
class StudioLayoutStore {
public:
    static QStringList hiddenFields(const QString& sectionKey,
                                    const QString& character = QString());
    static QStringList shownFields(const QString& sectionKey,
                                   const QString& character);
    static QStringList fieldOrder(const QString& sectionKey,
                                  const QString& character = QString());
    static void setHidden(const QString& sectionKey, const QString& fieldId,
                          bool hidden, const QString& character = QString());
    static void setShown(const QString& sectionKey, const QString& fieldId,
                         bool shown, const QString& character);
    static void setLayout(const QString& sectionKey, const QStringList& hidden,
                          const QStringList& order,
                          const QString& character = QString(),
                          const QStringList& shown = QStringList());
    // Presentation-only recategorization: show a field on another
    // section's page. The setting id and yaml location never change.
    static QHash<QString, QString> sectionOverrides(
        const QString& character = QString());
    static void moveField(const QString& fieldId, const QString& sectionId,
                          const QString& fromSectionKey,
                          const QString& toSectionKey,
                          const QString& character = QString());
};

#endif // STUDIOLAYOUTSTORE_H
