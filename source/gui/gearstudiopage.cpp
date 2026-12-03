#include "gearstudiopage.h"

#include "../engine/enginesession.h"
#include "../engine/geardetector.h"
#include "../engine/userconfigurationservice.h"
#include "gearrules.h"

#include <algorithm>

#include <QAbstractItemView>
#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLayoutItem>
#include <QPushButton>
#include <QScrollArea>
#include <QTableWidget>
#include <QVBoxLayout>

namespace {

enum GearColumn {
    ColDescription = 0,
    ColAdjective,
    ColNoun,
    ColBelt,
    // Where the item is put away (Brachius 2026-10-04: pick's removed
    // brawling gear needed a home). Saved per item all along; this is
    // its editor. Blank = tie to the belt, sheathe, or a plain STOW.
    ColContainer,
    ColSwap,
    ColRepair,
    GearColumnCount
};

enum BeltColumn {
    BeltColName = 0,
    BeltColAdjective,
    BeltColNoun,
    BeltColumnCount
};

void fitTableToRows(QTableWidget* table) {
    if (!table) return;
    table->resizeRowsToContents();
    int height = table->horizontalHeader()->height()
            + (2 * table->frameWidth()) + 2;
    for (int row = 0; row < table->rowCount(); ++row)
        height += table->rowHeight(row);
    // Empty tables still need to look like editable tables rather than a
    // clipped header slit. Populated tables expand to their rows and the one
    // outer Gear-page scroll area handles overflow.
    table->setFixedHeight(qMax(72, height));
}

} // namespace

// --- GearStudioPage --------------------------------------------------------

GearStudioPage::GearStudioPage(
        GrayEngine::UserConfigurationService* service,
        const QString& characterId, GrayEngine::EngineSession* session,
        std::function<GrayEngine::GearDetector::HandState()> handStateProvider,
        std::function<void(const QString&)> gameAnnounce,
        QWidget* parent)
    : QWidget(parent), service_(service), characterId_(characterId),
      session_(session), handStateProvider_(std::move(handStateProvider)),
      gameAnnounce_(std::move(gameAnnounce)) {
    QVBoxLayout* layout = new QVBoxLayout(this);

    QLabel* introduction = new QLabel(
        tr("Owned gear for %1. Configure everything once and leave it: "
           "worn state and repair decisions are derived, not declared. "
           "Repair defaults follow the game rules and the training plan; "
           "use the Repair column only for oddballs.")
            .arg(characterId),
        this);
    introduction->setWordWrap(true);
    introduction->setToolTip(tr(
        "This page records gear the character owns. Worn state and normal repair behavior are derived automatically; use Repair only for exceptions."));
    layout->addWidget(introduction);

    QScrollArea* groupsScroll = new QScrollArea(this);
    groupsScroll->setObjectName(QStringLiteral("gearGroupsScroll"));
    groupsScroll->setWidgetResizable(true);
    groupsScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    groupsScroll->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    groupsScroll->setToolTip(tr(
        "Scroll through every gear category. Empty categories remain visible so items can be added directly."));
    QWidget* groups = new QWidget(groupsScroll);
    groupsLayout_ = new QVBoxLayout(groups);
    groupsLayout_->setContentsMargins(8, 8, 8, 12);
    groupsLayout_->setSpacing(12);
    groupsScroll->setWidget(groups);
    layout->addWidget(groupsScroll, 1);

    status_ = new QLabel(this);
    status_->setWordWrap(true);
    status_->setToolTip(tr(
        "Shows gear loading, validation, save, and autodetection results."));
    layout->addWidget(status_);

    QHBoxLayout* buttons = new QHBoxLayout();
    autodetect_ = new QPushButton(tr("Autodetect from game"), this);
    autodetect_->setObjectName(QStringLiteral("gearAutodetect"));
    autodetect_->setToolTip(
        tr("Sweeps INVENTORY (a few seconds of roundtime) and fills this "
           "page from what the character actually owns and wears."));
    buttons->addWidget(autodetect_);
    buttons->addStretch(1);
    layout->addLayout(buttons);

    autodetect_->setEnabled(session_ != nullptr);
    if (!session_) {
        status_->setText(
            tr("Autodetect needs a connected session for this character."));
    }

    connect(autodetect_, &QPushButton::clicked, this,
            &GearStudioPage::autodetect);

    reload();
}

void GearStudioPage::reloadFromConfiguration() {
    const GrayEngine::GearConfigurationParseResult loaded =
        service_->gearConfiguration(characterId_);
    if (!loaded.ok) {
        status_->setText(tr("Could not load gear: %1").arg(loaded.error));
        return;
    }
    loaded_ = loaded.configuration;
    loading_ = true;
    populate(loaded_);
    loading_ = false;
}

namespace {

QString normalizedCategory(QString category) {
    category = category.trimmed().toLower();
    return category.isEmpty() ? QStringLiteral("other") : category;
}

QStringList standardCategories() {
    return {QStringLiteral("armor"), QStringLiteral("shield"),
            QStringLiteral("brawling"), QStringLiteral("weapon"),
            QStringLiteral("tool"), QStringLiteral("other")};
}

QString categoryHeading(const QString& category) {
    if (category == QStringLiteral("armor")) return QObject::tr("Armor");
    if (category == QStringLiteral("shield")) return QObject::tr("Shields");
    if (category == QStringLiteral("brawling"))
        return QObject::tr("Brawling (no damage; parry devices excepted)");
    if (category == QStringLiteral("weapon")) return QObject::tr("Weapons");
    if (category == QStringLiteral("tool"))
        return QObject::tr("Crafting tools");
    if (category == QStringLiteral("other")) return QObject::tr("Other");
    return category.isEmpty() ? QObject::tr("Other") : category;
}

} // namespace

void GearStudioPage::populate(
        const GrayEngine::GearConfiguration& configuration) {
    clearCategoryGroups();
    for (const QString& category : standardCategories())
        addCategoryGroup(category);
    for (const GrayEngine::GearConfigurationItem& item : configuration.items)
        addItemRow(item);
    addBeltGroup();
    for (const GrayEngine::GearConfigurationBelt& belt : configuration.belts)
        addBeltRow(belt);
    groupsLayout_->addStretch(1);
}

// Tool belts are rows of their own (Brachius 2026-10-04): the Name is what a
// tool row's Belt column says; Adjective + Noun are the words the scripts
// type for the belt ("tie my hammer to my forger's belt"). The crafting
// scripts read tools and belts from this page only.
void GearStudioPage::addBeltGroup() {
    QGroupBox* group = new QGroupBox(tr("Tool belts"), this);
    group->setObjectName(QStringLiteral("gearGroup.belts"));
    group->setToolTip(tr(
        "One row per tool belt. A crafting tool is tied to the belt named in its Belt column."));
    QVBoxLayout* groupLayout = new QVBoxLayout(group);
    QTableWidget* table = new QTableWidget(0, BeltColumnCount, group);
    table->setObjectName(QStringLiteral("gearTable.belts"));
    table->setToolTip(tr(
        "Name is the belt as the tool rows' Belt column names it. Adjective and Noun are the two words used for the belt in game commands; leave both blank to use the Name as it is."));
    table->setHorizontalHeaderLabels(
        QStringList() << tr("Name") << tr("Adjective") << tr("Noun"));
    table->verticalHeader()->setVisible(false);
    table->setAlternatingRowColors(true);
    table->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    table->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    table->horizontalHeader()->setSectionResizeMode(
        BeltColName, QHeaderView::Stretch);
    table->horizontalHeader()->setSectionResizeMode(
        BeltColAdjective, QHeaderView::ResizeToContents);
    table->horizontalHeader()->setSectionResizeMode(
        BeltColNoun, QHeaderView::ResizeToContents);
    fitTableToRows(table);
    groupLayout->addWidget(table);

    QHBoxLayout* actions = new QHBoxLayout;
    QPushButton* add = new QPushButton(tr("Add belt"), group);
    QPushButton* remove = new QPushButton(tr("Remove selected"), group);
    add->setToolTip(tr("Add a blank tool belt row."));
    remove->setToolTip(tr("Remove the currently selected tool belt row."));
    actions->addWidget(add);
    actions->addWidget(remove);
    actions->addStretch(1);
    groupLayout->addLayout(actions);

    connect(add, &QPushButton::clicked, this, [this]() {
        addBeltRow(GrayEngine::GearConfigurationBelt());
        if (changeHandler_) changeHandler_();
    });
    connect(remove, &QPushButton::clicked, this, [this, table]() {
        const int row = table->currentRow();
        if (row >= 0) {
            table->removeRow(row);
            fitTableToRows(table);
            if (changeHandler_) changeHandler_();
        }
    });
    connect(table, &QTableWidget::itemChanged, this, [this]() {
        if (!loading_ && changeHandler_) changeHandler_();
    });

    beltTable_ = table;
    groupsLayout_->addWidget(group);
}

void GearStudioPage::addBeltRow(const GrayEngine::GearConfigurationBelt& belt) {
    if (!beltTable_) return;
    const bool wasLoading = loading_;
    loading_ = true;
    const int row = beltTable_->rowCount();
    beltTable_->insertRow(row);
    QTableWidgetItem* name = new QTableWidgetItem(belt.name);
    // The full description rides along unseen so a save keeps it.
    name->setData(Qt::UserRole, belt.description);
    name->setToolTip(tr(
        "The belt as the tool rows' Belt column names it."));
    beltTable_->setItem(row, BeltColName, name);
    QTableWidgetItem* adjective = new QTableWidgetItem(belt.adjective);
    adjective->setToolTip(tr(
        "Belt adjective used with the noun in game commands."));
    beltTable_->setItem(row, BeltColAdjective, adjective);
    QTableWidgetItem* noun = new QTableWidgetItem(belt.noun);
    noun->setToolTip(tr("Belt noun used in game commands."));
    beltTable_->setItem(row, BeltColNoun, noun);
    fitTableToRows(beltTable_);
    loading_ = wasLoading;
}

void GearStudioPage::clearCategoryGroups() {
    itemTables_.clear();
    categoryOrder_.clear();
    beltTable_ = nullptr;
    while (QLayoutItem* item = groupsLayout_->takeAt(0)) {
        delete item->widget();
        delete item;
    }
}

QTableWidget* GearStudioPage::addCategoryGroup(const QString& requestedCategory) {
    const QString category = normalizedCategory(requestedCategory);
    if (itemTables_.contains(category)) return itemTables_.value(category);

    QGroupBox* group = new QGroupBox(categoryHeading(category), this);
    group->setObjectName(QStringLiteral("gearGroup.") + category);
    group->setToolTip(tr(
        "Items in the %1 gear category. Add owned items here or use Autodetect from game.")
        .arg(categoryHeading(category)));
    QVBoxLayout* groupLayout = new QVBoxLayout(group);
    QTableWidget* table = new QTableWidget(0, GearColumnCount, group);
    table->setObjectName(QStringLiteral("gearTable.") + category);
    table->setToolTip(tr(
        "Owned %1 items. Description is the full displayed item text; adjective and noun are used in game commands; Belt names the attached belt; Container is where the item is put away (blank = a plain STOW); Repair overrides automatic repair policy only when necessary.")
        .arg(categoryHeading(category)));
    table->setProperty("gearCategory", category);
    table->setHorizontalHeaderLabels(
        QStringList() << tr("Description") << tr("Adjective") << tr("Noun")
                      << tr("Belt") << tr("Container") << tr("Swap")
                      << tr("Repair"));
    // SWAP is a weapon verb (multi-form weapons); the column would only
    // confuse the other categories.
    if (category != QStringLiteral("weapon"))
        table->setColumnHidden(ColSwap, true);
    table->verticalHeader()->setVisible(false);
    table->setAlternatingRowColors(true);
    table->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    table->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    table->horizontalHeader()->setSectionResizeMode(
        ColDescription, QHeaderView::Stretch);
    table->horizontalHeader()->setSectionResizeMode(
        ColAdjective, QHeaderView::ResizeToContents);
    table->horizontalHeader()->setSectionResizeMode(
        ColNoun, QHeaderView::ResizeToContents);
    table->horizontalHeader()->setSectionResizeMode(
        ColBelt, QHeaderView::ResizeToContents);
    table->horizontalHeader()->setSectionResizeMode(
        ColContainer, QHeaderView::ResizeToContents);
    table->horizontalHeader()->setSectionResizeMode(
        ColSwap, QHeaderView::ResizeToContents);
    table->horizontalHeader()->setSectionResizeMode(
        ColRepair, QHeaderView::ResizeToContents);
    fitTableToRows(table);
    groupLayout->addWidget(table);

    QHBoxLayout* actions = new QHBoxLayout;
    QPushButton* add = new QPushButton(tr("Add item"), group);
    QPushButton* remove = new QPushButton(tr("Remove selected"), group);
    add->setToolTip(tr("Add a blank owned-item row to this gear category."));
    remove->setToolTip(tr("Remove the currently selected owned-item row from this gear category."));
    actions->addWidget(add);
    actions->addWidget(remove);
    actions->addStretch(1);
    groupLayout->addLayout(actions);

    connect(add, &QPushButton::clicked, this, [this, category]() {
        GrayEngine::GearConfigurationItem item;
        item.category = category;
        addItemRow(item);
        if (changeHandler_) changeHandler_();
    });
    connect(remove, &QPushButton::clicked, this, [this, table]() {
        const int row = table->currentRow();
        if (row >= 0) {
            table->removeRow(row);
            fitTableToRows(table);
            if (changeHandler_) changeHandler_();
        }
    });
    connect(table, &QTableWidget::itemChanged, this, [this]() {
        if (!loading_ && changeHandler_) changeHandler_();
    });

    itemTables_.insert(category, table);
    categoryOrder_.append(category);
    groupsLayout_->addWidget(group);
    return table;
}

void GearStudioPage::addItemRow(const GrayEngine::GearConfigurationItem& item) {
    QTableWidget* table = addCategoryGroup(item.category);
    const int row = table->rowCount();
    table->insertRow(row);
    table->setItem(row, ColDescription,
                   new QTableWidgetItem(item.description));
    table->setItem(row, ColAdjective, new QTableWidgetItem(item.adjective));
    table->setItem(row, ColNoun, new QTableWidgetItem(item.noun));
    table->setItem(row, ColBelt, new QTableWidgetItem(item.belt));
    table->setItem(row, ColContainer,
                   new QTableWidgetItem(item.storageContainer));
    table->item(row, ColContainer)->setToolTip(tr(
        "Where this item is put away when a script takes it off or "
        "finishes with it, for example \"thigh bag\". Leave blank and the "
        "item is tied to its belt, sheathed, or put away with a plain STOW."));
    table->item(row, ColDescription)->setToolTip(tr(
        "Full item description as shown by the game."));
    table->item(row, ColAdjective)->setToolTip(tr(
        "Item adjective used with the noun in game commands."));
    table->item(row, ColNoun)->setToolTip(tr(
        "Required item noun used in game commands."));
    table->item(row, ColBelt)->setToolTip(tr(
        "Optional worn belt or attachment point holding this item."));

    QCheckBox* swap = new QCheckBox(table);
    swap->setChecked(item.swappable);
    swap->setToolTip(tr(
        "Multi-form weapon: combat uses the game's SWAP verb to shift it "
        "into the form that trains the requested skill (a bastard sword "
        "swapping between one-handed and two-handed, for example)."));
    connect(swap, &QCheckBox::toggled, this, [this](bool) {
        if (!loading_ && changeHandler_) changeHandler_();
    });
    table->setCellWidget(row, ColSwap, swap);

    QComboBox* repair = new QComboBox(table);
    repair->addItem(tr("derived"), QString());
    repair->addItem(tr("always"), QStringLiteral("always"));
    repair->addItem(tr("never"), QStringLiteral("never"));
    repair->setToolTip(tr(
        "Repair policy for this item: derived follows normal game/training rules, always forces repair, and never excludes it from repair."));
    const int selected = repair->findData(item.repairOverride);
    repair->setCurrentIndex(selected >= 0 ? selected : 0);
    connect(repair, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            [this](int) {
        if (!loading_ && changeHandler_) changeHandler_();
    });
    table->setCellWidget(row, ColRepair, repair);
    fitTableToRows(table);
}

GrayEngine::GearConfiguration GearStudioPage::collect() const {
    GrayEngine::GearConfiguration configuration;
    if (beltTable_) {
        for (int row = 0; row < beltTable_->rowCount(); ++row) {
            auto text = [this, row](int column) {
                return beltTable_->item(row, column)
                           ? beltTable_->item(row, column)->text().trimmed()
                           : QString();
            };
            GrayEngine::GearConfigurationBelt belt;
            belt.name = text(BeltColName);
            if (belt.name.isEmpty()) continue;
            if (beltTable_->item(row, BeltColName))
                belt.description = beltTable_->item(row, BeltColName)
                                       ->data(Qt::UserRole).toString();
            belt.adjective = text(BeltColAdjective);
            belt.noun = text(BeltColNoun);
            configuration.belts.append(belt);
        }
    }
    for (const QString& category : categoryOrder_) {
        QTableWidget* table = itemTables_.value(category);
        if (!table) continue;
        for (int row = 0; row < table->rowCount(); ++row) {
            auto text = [table, row](int column) {
                return table->item(row, column)
                           ? table->item(row, column)->text().trimmed()
                           : QString();
            };
            GrayEngine::GearConfigurationItem item;
            item.description = text(ColDescription);
            item.adjective = text(ColAdjective);
            item.noun = text(ColNoun);
            item.category = category;
            item.belt = text(ColBelt);
            item.storageContainer = text(ColContainer);
            QComboBox* repair = qobject_cast<QComboBox*>(
                table->cellWidget(row, ColRepair));
            if (repair) item.repairOverride = repair->currentData().toString();
            QCheckBox* swap = qobject_cast<QCheckBox*>(
                table->cellWidget(row, ColSwap));
            if (swap) item.swappable = swap->isChecked();
            if (item.noun.isEmpty()) continue;
            for (const GrayEngine::GearConfigurationItem& old : loaded_.items) {
                if (old.noun.compare(item.noun, Qt::CaseInsensitive) == 0 &&
                    old.adjective.compare(item.adjective,
                                          Qt::CaseInsensitive) == 0) {
                    item.normallyWorn = old.normallyWorn;
                    item.hindersLockpicking = old.hindersLockpicking;
                    break;
                }
            }
            configuration.items.append(item);

            if (!item.belt.isEmpty()) {
                bool known = false;
                for (const GrayEngine::GearConfigurationBelt& belt :
                     configuration.belts) {
                    if (belt.name == item.belt) {
                        known = true;
                        break;
                    }
                }
                if (!known) {
                    GrayEngine::GearConfigurationBelt belt;
                    belt.name = item.belt;
                    configuration.belts.append(belt);
                }
            }
        }
    }
    // This page has no control for the adjustable-tongs flag (it is set
    // from script manifests, e.g. the Forging section). Rebuilding the
    // gear block without carrying it forward silently erased a saved
    // gear.adjustable_tongs on the next save (hit live 2026-08-19).
    configuration.adjustableTongs = loaded_.adjustableTongs;
    return configuration;
}

void GearStudioPage::autodetect() {
    if (!session_ || (detector_ && detector_->isRunning())) return;

    if (!detector_) {
        // The detector talks to the session directly, so it must LIVE
        // on the session's thread (threaded engines, 2026-08-31):
        // parentless, configured before the move, then moved. Its
        // signals back to this page are queued automatically, and the
        // hand-state provider now runs on the session's own thread —
        // the same-thread read it always should have been.
        detector_ = new GrayEngine::GearDetector(session_);
        detector_->setExclusions(
            gearRuleList(QStringLiteral("storage_container_nouns")),
            gearRuleList(QStringLiteral("ammo_nouns")));
        detector_->setCraftingToolNouns(
            gearRuleList(QStringLiteral("crafting_tool_nouns")));
        detector_->setHandStateProvider(handStateProvider_);
        detector_->moveToThread(session_->thread());
        connect(this, &QObject::destroyed, detector_,
                &QObject::deleteLater);
        connect(detector_, &GrayEngine::GearDetector::finished, this,
                [this](GrayEngine::GearConfiguration configuration,
                       QStringList notes) {
            // Keep the user's repair overrides for items that survived.
            const GrayEngine::GearConfiguration existing = collect();
            for (GrayEngine::GearConfigurationItem& item :
                 configuration.items) {
                for (const GrayEngine::GearConfigurationItem& old :
                     existing.items) {
                    if (old.description == item.description) {
                        item.repairOverride = old.repairOverride;
                        item.storageContainer = old.storageContainer;
                        item.normallyWorn = old.normallyWorn;
                        item.hindersLockpicking = old.hindersLockpicking;
                        item.swappable = old.swappable;
                        break;
                    }
                }
            }
            // Keep the words typed for each belt that is still there.
            for (GrayEngine::GearConfigurationBelt& belt :
                 configuration.belts) {
                for (const GrayEngine::GearConfigurationBelt& old :
                     existing.belts) {
                    if (old.name == belt.name) {
                        belt.adjective = old.adjective;
                        belt.noun = old.noun;
                        break;
                    }
                }
            }
            populate(configuration);
            if (changeHandler_) changeHandler_();
            autodetect_->setEnabled(true);
            QString summary = tr("Autodetect found %1 items and %2 belts. "
                                 "Review, then click Save Changes to keep it.")
                                  .arg(configuration.items.size())
                                  .arg(configuration.belts.size());
            if (!notes.isEmpty()) {
                summary += QLatin1Char(' ') + notes.join(QStringLiteral("; "));
            }
            status_->setText(summary);
            if (gameAnnounce_) {
                gameAnnounce_(tr("Gear detection complete. Items added to "
                                 "Configuration studio."));
            }
        });
        connect(detector_, &GrayEngine::GearDetector::failed, this,
                [this](QString error) {
            autodetect_->setEnabled(true);
            status_->setText(tr("Autodetect failed: %1").arg(error));
            if (gameAnnounce_) {
                gameAnnounce_(tr("Gear detection failed: %1").arg(error));
            }
        });
        connect(detector_, &GrayEngine::GearDetector::progress, this,
                [this](QString message) { status_->setText(message); });
    }

    // Queued start on the detector's (session's) thread; a refusal
    // arrives through the failed() connection above.
    QMetaObject::invokeMethod(detector_, "startAsync",
                              Qt::QueuedConnection);
    autodetect_->setEnabled(false);
    status_->setText(
        tr("Sweeping inventory (expect a few seconds of roundtime)..."));
}

bool GearStudioPage::isDirty() const {
    return !(collect() == loaded_);
}

bool GearStudioPage::applyPendingTo(QJsonObject* characterRoot, QString* error) {
    Q_UNUSED(error);
    const GrayEngine::GearConfiguration current = collect();
    if (current.isEmpty()) characterRoot->remove(QStringLiteral("gear"));
    else characterRoot->insert(QStringLiteral("gear"),
                               GrayEngine::gearConfigurationToJson(current));
    characterRoot->remove(QStringLiteral("combat_gear"));
    return true;
}

bool GearStudioPage::saveChanges(QString* error) {
    GrayEngine::GearConfiguration current = collect();
    if (current == loaded_) return true;
    // The flag may have been rewritten moments ago in this same save by
    // the generic settings commit (Forging section); the freshly stored
    // value wins over this page's stale copy.
    const GrayEngine::GearConfigurationParseResult stored =
        service_->gearConfiguration(characterId_);
    if (stored.ok) current.adjustableTongs = stored.configuration.adjustableTongs;
    QString localError;
    if (!service_->commitGearConfiguration(characterId_, current,
                                            &localError)) {
        status_->setText(tr("Save failed: %1").arg(localError));
        if (error) *error = localError;
        return false;
    }
    loaded_ = current;
    status_->setText(tr("Gear saved."));
    return true;
}
