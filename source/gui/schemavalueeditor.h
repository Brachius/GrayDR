#ifndef SCHEMAVALUEEDITOR_H
#define SCHEMAVALUEEDITOR_H

#include <QJsonObject>
#include <QJsonValue>
#include <QWidget>

class QCheckBox;
class QTreeWidget;
class QTreeWidgetItem;

// Friendly recursive editor for script-owned manifest values. It deliberately
// knows nothing about individual scripts: objects, maps and lists compose the
// same scalar controls at any depth.
class SchemaValueEditor : public QWidget {
    Q_OBJECT

public:
    explicit SchemaValueEditor(QWidget *parent = nullptr);

    void setSchema(const QJsonObject &schema);
    void setValue(const QVariant &value);
    QVariant value() const;
    // The tree's value whatever the "Set a custom value" box says: what
    // gets parked when the box is unchecked (2026-09-29).
    QVariant rawValue() const;
    // True once the user changed anything here (a box or a value).
    bool touched() const { return touched_; }
    void setOverrideControl(bool visible, bool enabled);
    bool overrideEnabled() const;

signals:
    void edited();

private:
    // parked: the value came from "<key>_disabled" and shows unchecked.
    QTreeWidgetItem *appendNode(QTreeWidgetItem *parent, const QString &key,
                                const QJsonObject &schema,
                                const QJsonValue &value, bool optional,
                                bool removable = false, bool parked = false);
    // ignoreInclude: the value under an unchecked include box (for parking).
    QJsonValue nodeValue(QTreeWidgetItem *item, bool ignoreInclude = false) const;
    void storeProperty(QJsonObject *result, QTreeWidgetItem *child) const;
    void rebuild();
    void addCollectionEntry(QTreeWidgetItem *container);
    void removeNode(QTreeWidgetItem *item);
    void moveNode(QTreeWidgetItem *item, int offset);
    void updateCollectionLabels(QTreeWidgetItem *container);
    void setNodeEnabled(QTreeWidgetItem *item, bool enabled);
    void refreshGeometry();
    QJsonValue defaultValue(const QJsonObject &schema) const;

    QJsonObject schema_;
    QJsonValue sourceValue_;
    QCheckBox *override_ = nullptr;
    QTreeWidget *tree_ = nullptr;
    QTreeWidgetItem *rootItem_ = nullptr;
    bool overrideControlVisible_ = false;
    bool rebuilding_ = false;
    bool geometryRefreshPending_ = false;
    bool touched_ = false;
};

#endif // SCHEMAVALUEEDITOR_H
