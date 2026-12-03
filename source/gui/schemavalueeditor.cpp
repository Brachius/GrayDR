#include "schemavalueeditor.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDoubleValidator>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QIntValidator>
#include <QJsonArray>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSizePolicy>
#include <QTimer>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <climits>
#include <cmath>
#include <functional>

namespace {

enum ItemRole {
    TypeRole = Qt::UserRole + 1,
    KeyRole,
    SchemaRole,
    OriginalRole,
    OptionalRole,
    OptionalBooleanRole,
    AlwaysExpandedRole,
    HadValueRole
};

// Where an unchecked optional property keeps its value (2026-09-29):
// "<key>_disabled" beside the key. Scripts never read it.
QString parkedKey(const QString &key) {
    return key + QStringLiteral("_disabled");
}

QString normalizedType(const QJsonObject &schema) {
    QString type = schema.value(QStringLiteral("type"))
            .toString(QStringLiteral("any")).trimmed().toLower();
    if (type == QStringLiteral("list")) type = QStringLiteral("array");
    if (type == QStringLiteral("text")) type = QStringLiteral("string");
    if (type == QStringLiteral("choice")) type = QStringLiteral("enum");
    return type;
}

QString nodeLabel(const QString &key, const QJsonObject &schema) {
    return schema.value(QStringLiteral("label")).toString(
                key.isEmpty() ? QObject::tr("Value") : key);
}

bool isIndexKey(const QString &key) {
    if (key.isEmpty()) return false;
    for (const QChar &character : key)
        if (!character.isDigit()) return false;
    return true;
}

// The row label for an entry of a collection (user 2026-09-07: "it says
// 'Buffs in this set' 3 times and doesn't even say what the set is"). The
// schema label says what an entry IS ("Buff", "Buffs in this set"); the
// row must say WHICH one: a map entry shows its own key (the set name,
// "buff_om"), a list entry shows its "name" property when it has one
// (the spell), else "<label> N". Non-entries keep the schema label.
QString collectionEntryLabel(const QString &key, const QJsonObject &schema,
                             const QJsonValue &value, bool entry) {
    if (!entry) return nodeLabel(key, schema);
    if (!isIndexKey(key)) return key;
    if (!value.isObject()) return key;  // scalar list rows keep their number
    const QString name = value.toObject()
            .value(QStringLiteral("name")).toString().trimmed();
    if (!name.isEmpty()) return name;
    const QString label = schema.value(QStringLiteral("label")).toString();
    return label.isEmpty() ? key : QStringLiteral("%1 %2").arg(label, key);
}

QJsonObject collectionSchema(const QJsonObject &schema, const QString &type) {
    if (type == QStringLiteral("array"))
        return schema.value(QStringLiteral("items")).toObject();
    QJsonObject result = schema.value(QStringLiteral("values")).toObject();
    if (result.isEmpty())
        result = schema.value(QStringLiteral("additional_properties")).toObject();
    return result;
}

} // namespace

SchemaValueEditor::SchemaValueEditor(QWidget *parent)
    : QWidget(parent) {
    QVBoxLayout *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    override_ = new QCheckBox(tr("Set a custom value"), this);
    override_->setObjectName(QStringLiteral("schemaValueOverride"));
    override_->setToolTip(tr(
        "Override the inherited/default value for this character. Leave unchecked to keep using the displayed default."));
    tree_ = new QTreeWidget(this);
    tree_->setObjectName(QStringLiteral("schemaValueTree"));
    tree_->setColumnCount(3);
    tree_->setHeaderLabels({tr("Setting"), tr("Value"), tr("Actions")});
    tree_->setRootIsDecorated(true);
    tree_->setAlternatingRowColors(true);
    tree_->setMinimumHeight(480);
    tree_->setMinimumWidth(620);
    tree_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    tree_->setIndentation(20);
    tree_->setTextElideMode(Qt::ElideRight);
    tree_->setUniformRowHeights(false);
    tree_->header()->setStretchLastSection(false);
    tree_->header()->setMinimumSectionSize(140);
    tree_->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    tree_->header()->setSectionResizeMode(1, QHeaderView::Stretch);
    tree_->header()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    layout->addWidget(override_);
    layout->addWidget(tree_, 1);
    connect(this, &SchemaValueEditor::edited, this, [this]() {
        if (!rebuilding_) touched_ = true;
    });
    connect(override_, &QCheckBox::toggled, this, [this](bool checked) {
        tree_->setEnabled(checked);
        if (!rebuilding_) emit edited();
    });
    connect(tree_, &QTreeWidget::itemExpanded, this,
            [this](QTreeWidgetItem*) { refreshGeometry(); });
    connect(tree_, &QTreeWidget::itemCollapsed, this,
            [this](QTreeWidgetItem *item) {
        if (item->data(0, AlwaysExpandedRole).toBool())
            item->setExpanded(true);
        refreshGeometry();
    });
}

void SchemaValueEditor::setSchema(const QJsonObject &schema) {
    schema_ = schema;
    tree_->setToolTip(schema_.value(QStringLiteral("help")).toString());
    rebuild();
}

void SchemaValueEditor::setValue(const QVariant &value) {
    sourceValue_ = value.isValid() ? QJsonValue::fromVariant(value)
                                   : defaultValue(schema_);
    rebuild();
}

void SchemaValueEditor::setOverrideControl(bool visible, bool enabled) {
    rebuilding_ = true;
    overrideControlVisible_ = visible;
    override_->setVisible(visible);
    override_->setChecked(enabled);
    tree_->setEnabled(!visible || enabled);
    rebuilding_ = false;
}

bool SchemaValueEditor::overrideEnabled() const {
    return !overrideControlVisible_ || override_->isChecked();
}

QVariant SchemaValueEditor::value() const {
    if (!overrideEnabled() || !rootItem_) return {};
    return nodeValue(rootItem_).toVariant();
}

QVariant SchemaValueEditor::rawValue() const {
    if (!rootItem_) return {};
    return nodeValue(rootItem_).toVariant();
}

void SchemaValueEditor::rebuild() {
    rebuilding_ = true;
    tree_->clear();
    rootItem_ = appendNode(nullptr, QString(), schema_, sourceValue_, false);
    // Open the named hierarchy, but keep deeper lists collapsed until the
    // user asks for them. Large buff/spell maps otherwise open as hundreds
    // of anonymous numeric rows and bury the spell names.
    if (rootItem_) {
        tree_->expandToDepth(1);
        std::function<void(QTreeWidgetItem*)> collapseAdvanced =
            [&collapseAdvanced](QTreeWidgetItem *item) {
            if (item->data(0, TypeRole).toString()
                    == QStringLiteral("presentation_group"))
                item->setExpanded(false);
            if (item->data(0, AlwaysExpandedRole).toBool())
                item->setExpanded(true);
            for (int index = 0; index < item->childCount(); ++index)
                collapseAdvanced(item->child(index));
        };
        collapseAdvanced(rootItem_);
    }
    rebuilding_ = false;
    refreshGeometry();
}

QJsonValue SchemaValueEditor::defaultValue(const QJsonObject &schema) const {
    const QJsonValue declared = schema.value(QStringLiteral("default"));
    if (!declared.isUndefined()) return declared;
    const QString type = normalizedType(schema);
    if (type == QStringLiteral("object") || type == QStringLiteral("map"))
        return QJsonObject();
    if (type == QStringLiteral("array")) return QJsonArray();
    if (type == QStringLiteral("boolean")) return false;
    if (type == QStringLiteral("integer") || type == QStringLiteral("number"))
        return 0;
    if (type == QStringLiteral("enum")) {
        const QJsonArray choices = schema.value(QStringLiteral("choices")).toArray();
        if (!choices.isEmpty()) {
            const QJsonValue first = choices.first();
            return first.isObject()
                    ? first.toObject().value(QStringLiteral("value")) : first;
        }
    }
    return QString();
}

QTreeWidgetItem *SchemaValueEditor::appendNode(
        QTreeWidgetItem *parent, const QString &key,
        const QJsonObject &schema, const QJsonValue &input,
        bool optional, bool removable, bool parked) {
    QPushButton *collectionAdd = nullptr;
    QString type = normalizedType(schema);
    const QJsonValue value = input.isUndefined() ? defaultValue(schema) : input;
    if (type == QStringLiteral("any")) {
        if (value.isObject()) type = QStringLiteral("map");
        else if (value.isArray()) type = QStringLiteral("array");
        else if (value.isBool()) type = QStringLiteral("boolean");
        else if (value.isDouble()) {
            type = std::floor(value.toDouble()) == value.toDouble()
                    ? QStringLiteral("integer") : QStringLiteral("number");
        } else type = QStringLiteral("string");
    }
    QTreeWidgetItem *item = parent ? new QTreeWidgetItem(parent)
                                   : new QTreeWidgetItem(tree_);
    QString help = schema.value(QStringLiteral("help")).toString().trimmed();
    if (help.isEmpty() && parent) {
        help = parent->data(0, SchemaRole).toJsonObject()
                .value(QStringLiteral("help")).toString().trimmed();
    }
    if (help.isEmpty())
        help = schema_.value(QStringLiteral("help")).toString().trimmed();
    item->setText(0, collectionEntryLabel(key, schema, value, removable));
    item->setToolTip(0, help);
    item->setToolTip(1, help);
    item->setToolTip(2, help);
    item->setData(0, TypeRole, type);
    item->setData(0, KeyRole, key);
    item->setData(0, SchemaRole, schema);
    item->setData(0, OriginalRole, value);
    item->setData(0, OptionalRole, optional);
    // Had a value of its own (set or parked): unchecking parks it instead
    // of dropping it. A never-set optional stays absent when unchecked.
    item->setData(0, HadValueRole, !input.isUndefined());
    // Embedded checkboxes and editors are taller than QTreeWidget's default
    // text row. Give every node a real control-sized row so labels and
    // widgets never paint over their neighbours.
    for (int column = 0; column < tree_->columnCount(); ++column)
        item->setSizeHint(column, QSize(-1, 36));

    const bool alwaysExpanded = schema.value(
        QStringLiteral("always_expanded")).toBool(false)
        || (key.compare(QStringLiteral("cambrinth"), Qt::CaseInsensitive) == 0
            && (type == QStringLiteral("array") || value.isArray()));
    item->setData(0, AlwaysExpandedRole, alwaysExpanded);

    const bool optionalBoolean = optional && type == QStringLiteral("boolean");
    item->setData(0, OptionalBooleanRole, optionalBoolean);
    if (optional) {
        QCheckBox *include = new QCheckBox(nodeLabel(key, schema), tree_);
        if (optionalBoolean) {
            include->setTristate(true);
            include->setCheckState(input.isUndefined() ? Qt::PartiallyChecked
                : (value.toBool() ? Qt::Checked : Qt::Unchecked));
            const auto updateBooleanText = [include, key, schema](int state) {
                const QString stateText = state == Qt::PartiallyChecked
                    ? QObject::tr("Unset")
                    : (state == Qt::Checked ? QObject::tr("Yes")
                                            : QObject::tr("No"));
                include->setText(QStringLiteral("%1: %2")
                    .arg(nodeLabel(key, schema), stateText));
            };
            updateBooleanText(include->checkState());
            connect(include, &QCheckBox::stateChanged, this,
                    [this, updateBooleanText](int state) {
                updateBooleanText(state);
                if (!rebuilding_) emit edited();
            });
        } else {
            include->setChecked(!input.isUndefined() && !parked);
        }
        include->setToolTip(optionalBoolean ? help : help + (help.isEmpty() ? QString() : QStringLiteral("\n\n"))
            + tr("Unchecked, this setting is not used but what is typed in it is kept."));
        include->setMinimumHeight(30);
        tree_->setItemWidget(item, 0, include);
        // The checkbox owns the visible label. Leaving the QTreeWidgetItem's
        // identical text underneath a transparent checkbox paints both
        // strings on top of each other and makes every optional row look
        // garbled.
        item->setText(0, QString());
        if (!optionalBoolean) {
            connect(include, &QCheckBox::toggled, this,
                    [this, item](bool checked) {
                setNodeEnabled(item, checked);
                if (!rebuilding_) emit edited();
            });
        }
    }

    if (type == QStringLiteral("object")) {
        const QJsonObject object = value.toObject();
        const QJsonObject properties = schema.value(
                QStringLiteral("properties")).toObject();
        QStringList keys = properties.keys();
        std::sort(keys.begin(), keys.end(), [&properties](const QString &a,
                                                          const QString &b) {
            const int left = properties.value(a).toObject()
                    .value(QStringLiteral("order")).toInt(1000);
            const int right = properties.value(b).toObject()
                    .value(QStringLiteral("order")).toInt(1000);
            return left == right ? a < b : left < right;
        });
        QStringList advancedKeys;
        for (const QString &property : keys) {
            const QJsonObject childSchema = properties.value(property).toObject();
            if (childSchema.value(QStringLiteral("advanced")).toBool(false)) {
                advancedKeys.append(property);
                continue;
            }
            const bool required = childSchema.value(
                    QStringLiteral("required")).toBool(false);
            QJsonValue childInput = object.value(property);
            bool childParked = false;
            if (childInput.isUndefined() && !required
                    && object.contains(parkedKey(property))) {
                childInput = object.value(parkedKey(property));
                childParked = true;
            }
            appendNode(item, property, childSchema, childInput, !required,
                       false, childParked);
        }
        if (!advancedKeys.isEmpty()) {
            int configured = 0;
            for (const QString &property : advancedKeys)
                if (object.contains(property)) ++configured;
            QTreeWidgetItem *group = new QTreeWidgetItem(item);
            const QString owner = nodeLabel(
                item->data(0, KeyRole).toString(),
                item->data(0, SchemaRole).toJsonObject());
            group->setText(0, configured > 0
                ? tr("%1 advanced options (%2 configured)")
                    .arg(owner).arg(configured)
                : tr("%1 advanced options").arg(owner));
            group->setToolTip(0, tr(
                "Uncommon script controls. Leave these collapsed unless the normal fields are not sufficient."));
            group->setData(0, TypeRole, QStringLiteral("presentation_group"));
            for (int column = 0; column < tree_->columnCount(); ++column)
                group->setSizeHint(column, QSize(-1, 36));
            for (const QString &property : advancedKeys) {
                const QJsonObject childSchema = properties.value(property).toObject();
                const bool required = childSchema.value(
                        QStringLiteral("required")).toBool(false);
                QJsonValue childInput = object.value(property);
                bool childParked = false;
                if (childInput.isUndefined() && !required
                        && object.contains(parkedKey(property))) {
                    childInput = object.value(parkedKey(property));
                    childParked = true;
                }
                appendNode(group, property, childSchema, childInput, !required,
                           false, childParked);
            }
        }
    } else if (type == QStringLiteral("array") || type == QStringLiteral("map")) {
        const QJsonArray fixedKeys = schema.value(
                QStringLiteral("fixed_keys")).toArray();
        if (fixedKeys.isEmpty()) {
            collectionAdd = new QPushButton(
                type == QStringLiteral("array") ? tr("Add item") : tr("Add entry"), tree_);
            collectionAdd->setToolTip(help);
            if (!removable) tree_->setItemWidget(item, 2, collectionAdd);
            connect(collectionAdd, &QPushButton::clicked, this,
                    [this, item]() { addCollectionEntry(item); });
        }
        const QJsonObject childSchema = collectionSchema(schema, type);
        if (type == QStringLiteral("array")) {
            const QJsonArray array = value.toArray();
            for (int index = 0; index < array.size(); ++index)
                appendNode(item, QString::number(index + 1), childSchema,
                           array.at(index), false, true);
        } else if (!fixedKeys.isEmpty()) {
            const QJsonObject object = value.toObject();
            for (const QJsonValue &definition : fixedKeys) {
                const QJsonObject choice = definition.isObject()
                        ? definition.toObject() : QJsonObject();
                const QString fixedKey = definition.isObject()
                        ? choice.value(QStringLiteral("value")).toString()
                        : definition.toString();
                if (fixedKey.isEmpty()) continue;
                QJsonObject fixedSchema = childSchema;
                fixedSchema.insert(QStringLiteral("label"),
                    choice.value(QStringLiteral("label")).toString(fixedKey));
                appendNode(item, fixedKey, fixedSchema,
                           object.value(fixedKey), true, false);
            }
        } else {
            const QJsonObject object = value.toObject();
            for (auto it = object.constBegin(); it != object.constEnd(); ++it)
                appendNode(item, it.key(), childSchema, it.value(), false, true);
        }
    } else {
        QWidget *editor = nullptr;
        if (type == QStringLiteral("boolean")) {
            if (!optionalBoolean) {
                QCheckBox *check = new QCheckBox(tree_);
                check->setChecked(value.toBool());
                check->setText(check->isChecked() ? tr("Yes") : tr("No"));
                check->setMinimumHeight(30);
                connect(check, &QCheckBox::toggled, this,
                        [this, check](bool checked) {
                    check->setText(checked ? tr("Yes") : tr("No"));
                    if (!rebuilding_) emit edited();
                });
                editor = check;
            }
        } else if (type == QStringLiteral("enum")) {
            QComboBox *combo = new QComboBox(tree_);
            const QJsonArray choices = schema.value(QStringLiteral("choices")).toArray();
            for (const QJsonValue &choice : choices) {
                if (choice.isObject()) {
                    const QJsonObject object = choice.toObject();
                    combo->addItem(object.value(QStringLiteral("label"))
                                   .toString(object.value(QStringLiteral("value")).toVariant().toString()),
                                   object.value(QStringLiteral("value")).toVariant());
                } else {
                    combo->addItem(choice.toVariant().toString(), choice.toVariant());
                }
            }
            const int selected = combo->findData(value.toVariant());
            if (selected >= 0) combo->setCurrentIndex(selected);
            connect(combo, QOverload<int>::of(&QComboBox::currentIndexChanged),
                    this, [this](int) { if (!rebuilding_) emit edited(); });
            editor = combo;
        } else {
            QLineEdit *line = new QLineEdit(tree_);
            if (type == QStringLiteral("integer")) {
                line->setValidator(new QIntValidator(
                    schema.value(QStringLiteral("minimum")).toInt(INT_MIN),
                    schema.value(QStringLiteral("maximum")).toInt(INT_MAX), line));
            } else if (type == QStringLiteral("number")) {
                line->setValidator(new QDoubleValidator(line));
            }
            line->setText(type == QStringLiteral("integer")
                    || type == QStringLiteral("number")
                    ? QString::number(value.toDouble(), 'g', 15)
                    : value.toVariant().toString());
            // A list entry is labelled by its "name"; keep the row's
            // label following the field as it is typed, so a new spell's
            // row reads "Visage" the moment the name is entered.
            const bool namesParentRow = key == QStringLiteral("name")
                && parent != nullptr
                && isIndexKey(parent->data(0, KeyRole).toString())
                && parent->data(0, OriginalRole).toJsonValue().isObject();
            connect(line, &QLineEdit::textChanged, this,
                    [this, parent, namesParentRow](const QString &text) {
                if (namesParentRow) {
                    const QString typed = text.trimmed();
                    parent->setText(0, typed.isEmpty()
                        ? collectionEntryLabel(
                              parent->data(0, KeyRole).toString(),
                              parent->data(0, SchemaRole).toJsonObject(),
                              QJsonObject(), true)
                        : typed);
                }
                if (!rebuilding_) emit edited();
            });
            editor = line;
        }
        if (editor) {
            editor->setMinimumHeight(30);
            tree_->setItemWidget(item, 1, editor);
            editor->setToolTip(help);
        }
    }

    if (removable) {
        QWidget *actions = new QWidget(tree_);
        actions->setMinimumHeight(32);
        QHBoxLayout *layout = new QHBoxLayout(actions);
        layout->setContentsMargins(0, 0, 0, 0);
        QPushButton *up = new QPushButton(QStringLiteral("↑"), actions);
        QPushButton *down = new QPushButton(QStringLiteral("↓"), actions);
        QPushButton *remove = new QPushButton(tr("Remove"), actions);
        up->setMinimumHeight(28);
        down->setMinimumHeight(28);
        remove->setMinimumHeight(28);
        up->setToolTip(tr("Move this entry earlier in the ordered list."));
        down->setToolTip(tr("Move this entry later in the ordered list."));
        remove->setToolTip(tr("Remove this entry from the configured value."));
        actions->setToolTip(help);
        const QString parentType = parent ? parent->data(0, TypeRole).toString()
                                          : QString();
        // A set of skills has no order; the arrows only invite mistakes
        // (Brachius 2026-09-22). A list schema says so with `unordered: true`.
        const bool ordered = parentType == QStringLiteral("array")
            && !parent->data(0, SchemaRole).toJsonObject()
                    .value(QStringLiteral("unordered")).toBool();
        up->setVisible(ordered);
        down->setVisible(ordered);
        if (collectionAdd) layout->addWidget(collectionAdd);
        layout->addWidget(up);
        layout->addWidget(down);
        layout->addWidget(remove);
        tree_->setItemWidget(item, 2, actions);
        connect(up, &QPushButton::clicked, this,
                [this, item]() { moveNode(item, -1); });
        connect(down, &QPushButton::clicked, this,
                [this, item]() { moveNode(item, 1); });
        connect(remove, &QPushButton::clicked, this,
                [this, item]() { removeNode(item); });
    }
    if (optional && !optionalBoolean) {
        QCheckBox *include = qobject_cast<QCheckBox*>(tree_->itemWidget(item, 0));
        setNodeEnabled(item, include && include->isChecked());
    }
    if (alwaysExpanded) item->setExpanded(true);
    return item;
}

void SchemaValueEditor::setNodeEnabled(QTreeWidgetItem *item, bool enabled) {
    for (int column = 1; column < tree_->columnCount(); ++column) {
        if (QWidget *widget = tree_->itemWidget(item, column))
            widget->setEnabled(enabled);
    }
    for (int index = 0; index < item->childCount(); ++index) {
        QTreeWidgetItem *child = item->child(index);
        if (QCheckBox *include = qobject_cast<QCheckBox*>(
                tree_->itemWidget(child, 0))) {
            include->setEnabled(enabled);
            setNodeEnabled(child, enabled && include->isChecked());
        } else {
            setNodeEnabled(child, enabled);
        }
    }
}

// An unchecked optional property of an object: its value is parked under
// "<key>_disabled" when it had one or was typed into, else it is absent.
void SchemaValueEditor::storeProperty(QJsonObject *result,
                                      QTreeWidgetItem *child) const {
    const QString key = child->data(0, KeyRole).toString();
    const QJsonValue value = nodeValue(child);
    if (!value.isUndefined()) {
        result->insert(key, value);
        result->remove(parkedKey(key));
        return;
    }
    result->remove(key);
    if (child->data(0, OptionalBooleanRole).toBool()
            || !child->data(0, OptionalRole).toBool()) {
        return;
    }
    const QJsonValue raw = nodeValue(child, true);
    const bool hadValue = child->data(0, HadValueRole).toBool();
    if (hadValue || raw != defaultValue(child->data(0, SchemaRole).toJsonObject()))
        result->insert(parkedKey(key), raw);
    else
        result->remove(parkedKey(key));
}

QJsonValue SchemaValueEditor::nodeValue(QTreeWidgetItem *item,
                                        bool ignoreInclude) const {
    const QString type = item->data(0, TypeRole).toString();
    if (item->data(0, OptionalBooleanRole).toBool()) {
        QCheckBox *check = qobject_cast<QCheckBox*>(tree_->itemWidget(item, 0));
        if (!check || check->checkState() == Qt::PartiallyChecked)
            return QJsonValue(QJsonValue::Undefined);
        return check->checkState() == Qt::Checked;
    }
    if (item->data(0, OptionalRole).toBool() && !ignoreInclude) {
        QCheckBox *include = qobject_cast<QCheckBox*>(tree_->itemWidget(item, 0));
        if (include && !include->isChecked()) return QJsonValue(QJsonValue::Undefined);
    }
    if (type == QStringLiteral("object")) {
        QJsonObject result = item->data(0, OriginalRole).toJsonValue().toObject();
        for (int index = 0; index < item->childCount(); ++index) {
            QTreeWidgetItem *child = item->child(index);
            if (child->data(0, TypeRole).toString()
                    == QStringLiteral("presentation_group")) {
                for (int nested = 0; nested < child->childCount(); ++nested)
                    storeProperty(&result, child->child(nested));
                continue;
            }
            storeProperty(&result, child);
        }
        return result;
    }
    if (type == QStringLiteral("map")) {
        QJsonObject result;
        for (int index = 0; index < item->childCount(); ++index) {
            QTreeWidgetItem *child = item->child(index);
            const QJsonValue value = nodeValue(child);
            if (!value.isUndefined())
                result.insert(child->data(0, KeyRole).toString(), value);
        }
        return result;
    }
    if (type == QStringLiteral("array")) {
        QJsonArray result;
        for (int index = 0; index < item->childCount(); ++index)
            result.append(nodeValue(item->child(index)));
        return result;
    }
    QWidget *editor = tree_->itemWidget(item, 1);
    if (QCheckBox *check = qobject_cast<QCheckBox*>(editor))
        return check->isChecked();
    if (QComboBox *combo = qobject_cast<QComboBox*>(editor))
        return QJsonValue::fromVariant(combo->currentData());
    QLineEdit *line = qobject_cast<QLineEdit*>(editor);
    if (!line) return item->data(0, OriginalRole).toJsonValue();
    const QString text = line->text().trimmed();
    if (type == QStringLiteral("integer")) return text.toLongLong();
    if (type == QStringLiteral("number")) return text.toDouble();
    return text;
}

void SchemaValueEditor::addCollectionEntry(QTreeWidgetItem *container) {
    const QJsonObject schema = container->data(0, SchemaRole).toJsonObject();
    const QString type = container->data(0, TypeRole).toString();
    QString key;
    if (type == QStringLiteral("map")) {
        bool ok = false;
        key = QInputDialog::getText(this, tr("Add entry"), tr("Entry name:"),
                                    QLineEdit::Normal, QString(), &ok).trimmed();
        if (!ok || key.isEmpty()) return;
        for (int index = 0; index < container->childCount(); ++index)
            if (container->child(index)->data(0, KeyRole).toString() == key) return;
    } else {
        key = QString::number(container->childCount() + 1);
    }
    const QJsonObject childSchema = collectionSchema(schema, type);
    QTreeWidgetItem *child = appendNode(container, key, childSchema,
                                        defaultValue(childSchema), false, true);
    container->setExpanded(true);
    tree_->scrollToItem(child);
    refreshGeometry();
    emit edited();
}

void SchemaValueEditor::removeNode(QTreeWidgetItem *item) {
    QTreeWidgetItem *parent = item->parent();
    if (!parent) return;
    delete parent->takeChild(parent->indexOfChild(item));
    updateCollectionLabels(parent);
    refreshGeometry();
    emit edited();
}

void SchemaValueEditor::moveNode(QTreeWidgetItem *item, int offset) {
    QTreeWidgetItem *parent = item->parent();
    if (!parent) return;
    if (parent->data(0, TypeRole).toString() != QStringLiteral("array")) return;
    const int from = parent->indexOfChild(item);
    const int to = from + offset;
    if (to < 0 || to >= parent->childCount()) return;
    // Never re-parent a live row: QTreeWidget releases the row's editors
    // the moment it leaves the tree, and the next value() read then
    // dereferenced the missing line edit (GrayDR crashed, Brachius 2026-09-22,
    // the "Stop on" skills list's down arrow). Move the VALUE and rebuild
    // the list's rows from the values instead.
    QJsonArray values = nodeValue(parent).toArray();
    if (from >= values.size() || to >= values.size()) return;
    const QJsonValue moved = values.at(from);
    values.removeAt(from);
    values.insert(to, moved);
    const QJsonObject childSchema = collectionSchema(
        parent->data(0, SchemaRole).toJsonObject(), QStringLiteral("array"));
    rebuilding_ = true;
    while (parent->childCount() > 0) delete parent->takeChild(0);
    for (int index = 0; index < values.size(); ++index)
        appendNode(parent, QString::number(index + 1), childSchema,
                   values.at(index), false, true);
    rebuilding_ = false;
    parent->setExpanded(true);
    updateCollectionLabels(parent);
    refreshGeometry();
    emit edited();
}

void SchemaValueEditor::refreshGeometry() {
    if (geometryRefreshPending_) return;
    geometryRefreshPending_ = true;
    QTimer::singleShot(0, this, [this]() {
        geometryRefreshPending_ = false;
        tree_->doItemsLayout();
        tree_->viewport()->updateGeometry();
        tree_->viewport()->update();
        tree_->updateGeometry();
        updateGeometry();
    });
}

void SchemaValueEditor::updateCollectionLabels(QTreeWidgetItem *container) {
    if (container->data(0, TypeRole).toString() != QStringLiteral("array")) return;
    for (int index = 0; index < container->childCount(); ++index) {
        QTreeWidgetItem *child = container->child(index);
        const QString key = QString::number(index + 1);
        child->setData(0, KeyRole, key);
        // Re-label from the entry's CURRENT name field (the typed text,
        // not the original value), falling back to "<label> N" / N.
        QString typed;
        for (int row = 0; row < child->childCount(); ++row) {
            QTreeWidgetItem *field = child->child(row);
            if (field->data(0, KeyRole).toString() != QStringLiteral("name"))
                continue;
            if (auto *line = qobject_cast<QLineEdit *>(tree_->itemWidget(field, 1)))
                typed = line->text().trimmed();
            break;
        }
        child->setText(0, typed.isEmpty()
            ? collectionEntryLabel(key, child->data(0, SchemaRole).toJsonObject(),
                                   child->data(0, OriginalRole).toJsonValue(), true)
            : typed);
    }
}
