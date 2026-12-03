#include "mastertrainstudiopage.h"

#include "schemavalueeditor.h"

#include "../engine/userconfigurationservice.h"

#include <QAbstractItemView>
#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QDir>
#include <QDialog>
#include <QDialogButtonBox>
#include <QEvent>
#include <QFrame>
#include <QFont>
#include <QGridLayout>
#include <QGroupBox>
#include <QHash>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QJsonArray>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPointer>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollArea>
#include <QScrollBar>
#include <QStandardItemModel>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

namespace {

enum ArgumentRole {
    ArgumentTokenRole = Qt::UserRole + 100,
    CustomArgumentRole
};

QStringList argumentTokens(const QString &arguments) {
    return arguments.split(QRegularExpression(QStringLiteral("\\s+")),
                           QString::SkipEmptyParts);
}

QString joinedArguments(const QStringList &arguments) {
    return arguments.join(QLatin1Char(' '));
}

class MultiSelectComboBox final : public QComboBox {
public:
    explicit MultiSelectComboBox(QWidget *parent = nullptr)
        : QComboBox(parent), model_(new QStandardItemModel(this)) {
        setModel(model_);
        setEditable(true);
        setInsertPolicy(QComboBox::NoInsert);
        lineEdit()->setReadOnly(true);
        lineEdit()->setPlaceholderText(tr("None"));
        view()->viewport()->installEventFilter(this);
        connect(model_, &QStandardItemModel::itemChanged, this,
                [this](QStandardItem *) {
            if (updating_) return;
            updateSummary();
            if (changed_) changed_(selectedValues());
        });
    }

    void setDefinition(
            const GrayEngine::MasterTrainActivityDefinition *definition,
            const QStringList &selected) {
        updating_ = true;
        model_->clear();
        help_.clear();
        customPrompt_.clear();
        customPrefix_.clear();
        QStringList choices;
        if (definition) {
            choices = definition->argumentChoices;
            help_ = definition->argumentHelp;
            customPrompt_ = definition->customArgumentPrompt;
            customPrefix_ = definition->customArgumentPrefix;
        }
        // Keep the stored command-line order stable. Some activities expect a
        // named target before their optional flags (for example, buff sets).
        for (const QString &value : selected)
            addChoice(value, true);
        for (const QString &choice : choices)
            if (!selected.contains(choice)) addChoice(choice, false);
        if (!customPrompt_.isEmpty()) {
            QStandardItem *custom = new QStandardItem(
                tr("Other... (%1)").arg(customPrompt_));
            custom->setData(true, CustomArgumentRole);
            custom->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
            custom->setToolTip(help_);
            model_->appendRow(custom);
        }
        updating_ = false;
        setToolTip(help_);
        setEnabled(model_->rowCount() > 0);
        updateSummary();
    }

    QStringList selectedValues() const {
        QStringList values;
        for (int row = 0; row < model_->rowCount(); ++row) {
            QStandardItem *item = model_->item(row);
            if (!item->data(ArgumentTokenRole).toString().isEmpty()
                    && item->checkState() == Qt::Checked) {
                values.append(item->data(ArgumentTokenRole).toString());
            }
        }
        return values;
    }

    void setSelectionChangedHandler(
            std::function<void(const QStringList&)> handler) {
        changed_ = std::move(handler);
    }

    bool hasUsableEditor() const {
        return model_->rowCount() > 0;
    }

protected:
    void hidePopup() override {
        QComboBox::hidePopup();
        // QComboBox restores its current item's text while closing. Reapply
        // the actual checked-token summary after that base behavior.
        QTimer::singleShot(0, this, [this]() { updateSummary(); });
    }

    bool eventFilter(QObject *watched, QEvent *event) override {
        if (watched == view()->viewport()
                && event->type() == QEvent::MouseButtonRelease) {
            QMouseEvent *mouse = static_cast<QMouseEvent*>(event);
            const QModelIndex index = view()->indexAt(mouse->pos());
            if (!index.isValid()) return true;
            QStandardItem *item = model_->itemFromIndex(index);
            if (!item) return true;
            if (item->data(CustomArgumentRole).toBool()) {
                hidePopup();
                QPointer<MultiSelectComboBox> guard(this);
                QTimer::singleShot(0, this, [guard]() {
                    if (guard) guard->addCustomChoice();
                });
                return true;
            }
            if (!item->data(ArgumentTokenRole).toString().isEmpty()) {
                item->setCheckState(item->checkState() == Qt::Checked
                                    ? Qt::Unchecked : Qt::Checked);
            }
            return true;
        }
        return QComboBox::eventFilter(watched, event);
    }

private:
    void addChoice(const QString &value, bool selected) {
        QStandardItem *item = new QStandardItem(value);
        item->setData(value, ArgumentTokenRole);
        item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable
                       | Qt::ItemIsUserCheckable);
        item->setCheckState(selected ? Qt::Checked : Qt::Unchecked);
        item->setToolTip(help_);
        model_->appendRow(item);
    }

    void addCustomChoice() {
        bool ok = false;
        const QString label = customPrefix_.isEmpty()
                ? tr("Argument:") : tr("Value after %1").arg(customPrefix_);
        const QString value = QInputDialog::getText(
            this, tr("Add argument"), label, QLineEdit::Normal,
            QString(), &ok).trimmed();
        if (!ok || value.isEmpty()) return;
        if (value.contains(QRegularExpression(QStringLiteral("\\s")))) return;
        const QString token = customPrefix_ + value;
        for (int row = 0; row < model_->rowCount(); ++row) {
            QStandardItem *item = model_->item(row);
            if (item->data(ArgumentTokenRole).toString() == token) {
                item->setCheckState(Qt::Checked);
                return;
            }
        }
        updating_ = true;
        QStandardItem *item = new QStandardItem(token);
        item->setData(token, ArgumentTokenRole);
        item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable
                       | Qt::ItemIsUserCheckable);
        item->setCheckState(Qt::Checked);
        item->setToolTip(help_);
        // A named target belongs before optional flags on the command line.
        model_->insertRow(0, item);
        updating_ = false;
        updateSummary();
        if (changed_) changed_(selectedValues());
    }

    void updateSummary() {
        const QStringList values = selectedValues();
        lineEdit()->setText(values.isEmpty() ? tr("None")
                                             : values.join(QStringLiteral(", ")));
    }

    QStandardItemModel *model_ = nullptr;
    QString help_;
    QString customPrompt_;
    QString customPrefix_;
    std::function<void(const QStringList&)> changed_;
    bool updating_ = false;
};

void clearLayout(QLayout *layout) {
    while (QLayoutItem *item = layout->takeAt(0)) {
        if (item->widget()) delete item->widget();
        delete item;
    }
}

bool editManifestOptions(QWidget *parent, const QString &title,
                         const QJsonObject &schema, QJsonObject *options) {
    if (schema.isEmpty() || !options) return false;
    QDialog dialog(parent);
    dialog.setWindowTitle(title);
    dialog.resize(720, 520);
    QVBoxLayout *layout = new QVBoxLayout(&dialog);
    QLabel *help = new QLabel(QObject::tr(
        "These settings are defined by the script. Lists and named maps can "
        "be expanded and edited at any depth."), &dialog);
    help->setWordWrap(true);
    layout->addWidget(help);
    SchemaValueEditor *editor = new SchemaValueEditor(&dialog);
    editor->setSchema(schema);
    editor->setValue(options->toVariantMap());
    editor->setOverrideControl(false, true);
    layout->addWidget(editor, 1);
    QDialogButtonBox *buttons = new QDialogButtonBox(
        QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    QObject::connect(buttons, &QDialogButtonBox::accepted,
                     &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected,
                     &dialog, &QDialog::reject);
    layout->addWidget(buttons);
    if (dialog.exec() != QDialog::Accepted) return false;
    const QJsonValue value = QJsonValue::fromVariant(editor->value());
    if (!value.isObject()) return false;
    *options = value.toObject();
    return true;
}

const QStringList &configurableHuntResults() {
    static const QStringList reasons = {
        QStringLiteral("high_skills"), QStringLiteral("low_skills"),
        QStringLiteral("duration"), QStringLiteral("burgle_time"),
        QStringLiteral("bleeding"), QStringLiteral("low_vitality"),
        QStringLiteral("boxes_full"),
        QStringLiteral("no_moons"), QStringLiteral("manual_stop"),
        QStringLiteral("familiar_drag"), QStringLiteral("encumbrance"),
        QStringLiteral("default")
    };
    return reasons;
}

QString huntResultLabel(const QString &reason) {
    static const QHash<QString, QString> labels = {
        {QStringLiteral("high_skills"), QObject::tr("High skills threshold")},
        {QStringLiteral("low_skills"), QObject::tr("Low skills threshold")},
        {QStringLiteral("duration"), QObject::tr("Time expired")},
        {QStringLiteral("burgle_time"), QObject::tr("Burgle is ready")},
        {QStringLiteral("bleeding"), QObject::tr("Bleeding")},
        {QStringLiteral("low_vitality"), QObject::tr("Low vitality")},
        {QStringLiteral("boxes_full"), QObject::tr("Maximum boxes reached")},
        {QStringLiteral("no_moons"), QObject::tr("Required moons unavailable")},
        {QStringLiteral("manual_stop"), QObject::tr("Manual stop")},
        {QStringLiteral("familiar_drag"), QObject::tr("Familiar drag")},
        {QStringLiteral("encumbrance"), QObject::tr("Encumbrance limit")},
        {QStringLiteral("default"), QObject::tr("Any other result")}
    };
    return labels.value(reason, reason);
}

QString huntResultHelp(const QString &reason) {
    static const QHash<QString, QString> help = {
        {QStringLiteral("high_skills"), QObject::tr("Used when every configured high-skill Hunt cutoff has reached its threshold.")},
        {QStringLiteral("low_skills"), QObject::tr("Used when every configured low-skill Hunt cutoff has reached its threshold.")},
        {QStringLiteral("duration"), QObject::tr("Used when the Hunt reaches its configured time limit.")},
        {QStringLiteral("burgle_time"), QObject::tr("Used when the Burgle cooldown becomes ready during the Hunt.")},
        {QStringLiteral("bleeding"), QObject::tr("Used when Hunt stops because the character is bleeding.")},
        {QStringLiteral("low_vitality"), QObject::tr("Used when the Hunt leaves because vitality fell under Stop hunting below vitality.")},
        {QStringLiteral("boxes_full"), QObject::tr("Used when a box-collection Hunt reaches Maximum boxes carried.")},
        {QStringLiteral("no_moons"), QObject::tr("Used when Hunt cannot continue because its required moons are unavailable.")},
        {QStringLiteral("manual_stop"), QObject::tr("Used when the Hunt is stopped manually.")},
        {QStringLiteral("familiar_drag"), QObject::tr("Used when a familiar drags the character out of the hunting area.")},
        {QStringLiteral("encumbrance"), QObject::tr("Used when Hunt reaches its configured encumbrance limit.")},
        {QStringLiteral("default"), QObject::tr("Fallback used for any Hunt result that has no specifically configured handler.")}
    };
    return help.value(reason);
}

QJsonObject tarantulaStopSchema() {
    QJsonObject properties;
    properties.insert(QStringLiteral("threshold"), QJsonObject{
        {QStringLiteral("type"), QStringLiteral("integer")},
        {QStringLiteral("label"), QObject::tr("Stop Tarantula mindstate")},
        {QStringLiteral("help"), QObject::tr("Stop Tarantula after every listed skill reaches this learning mindstate. Hunt itself continues.")},
        {QStringLiteral("minimum"), 0}, {QStringLiteral("maximum"), 34},
        {QStringLiteral("default"), 30}
    });
    properties.insert(QStringLiteral("skills"), QJsonObject{
        {QStringLiteral("type"), QStringLiteral("array")},
        {QStringLiteral("label"), QObject::tr("Skills that stop Tarantula")},
        {QStringLiteral("help"), QObject::tr("Tarantula stops for the rest of this entire Master Train Hunt cycle after every listed skill reaches the threshold. It becomes available again when the full training routine loops back to Hunt. Leave empty to disable the cutoff.")},
        {QStringLiteral("items"), QJsonObject{
            {QStringLiteral("type"), QStringLiteral("string")},
            {QStringLiteral("help"), QObject::tr("A skill that must reach the cutoff mindstate.")}
        }}
    });
    return QJsonObject{{QStringLiteral("type"), QStringLiteral("object")},
                       {QStringLiteral("properties"), properties}};
}

QJsonObject huntResultSchema(
        const QList<GrayEngine::MasterTrainActivityDefinition> &catalog) {
    QJsonArray activities;
    for (const auto &definition : catalog)
        activities.append(definition.activity);
    QJsonObject actionProperties;
    actionProperties.insert(QStringLiteral("activity"), QJsonObject{
        {QStringLiteral("type"), QStringLiteral("enum")},
        {QStringLiteral("label"), QObject::tr("Activity")},
        {QStringLiteral("help"), QObject::tr("Activity to run for this Hunt result.")},
        {QStringLiteral("choices"), activities}
    });
    actionProperties.insert(QStringLiteral("args"), QJsonObject{
        {QStringLiteral("type"), QStringLiteral("string")},
        {QStringLiteral("label"), QObject::tr("Arguments")},
        {QStringLiteral("help"), QObject::tr("Optional arguments passed to this result activity.")}
    });
    actionProperties.insert(QStringLiteral("room"), QJsonObject{
        {QStringLiteral("type"), QStringLiteral("string")},
        {QStringLiteral("label"), QObject::tr("Room")},
        {QStringLiteral("help"), QObject::tr("Optional GrayDR room UID or configured room name to enter before this result activity.")}
    });
    QJsonObject properties;
    properties.insert(QStringLiteral("actions"), QJsonObject{
        {QStringLiteral("type"), QStringLiteral("array")},
        {QStringLiteral("label"), QObject::tr("Result activities")},
        {QStringLiteral("help"), QObject::tr("Ordered activities run after Hunt returns this result.")},
        {QStringLiteral("items"), QJsonObject{
            {QStringLiteral("type"), QStringLiteral("object")},
            {QStringLiteral("properties"), actionProperties}
        }}
    });
    properties.insert(QStringLiteral("hunt_again"), QJsonObject{
        {QStringLiteral("type"), QStringLiteral("boolean")},
        {QStringLiteral("label"), QObject::tr("Hunt again")},
        {QStringLiteral("help"), QObject::tr("After the result activities finish, repeat this same Hunt card. Leave off to continue to the next Master Train card.")},
        {QStringLiteral("default"), false}
    });
    properties.insert(QStringLiteral("quit_game"), QJsonObject{
        {QStringLiteral("type"), QStringLiteral("boolean")},
        {QStringLiteral("label"), QObject::tr("Quit game")},
        {QStringLiteral("help"), QObject::tr("Send QUIT after the result activities, then stop Master Train with an emergency-logout error.")},
        {QStringLiteral("default"), false}
    });
    return QJsonObject{{QStringLiteral("type"), QStringLiteral("object")},
                       {QStringLiteral("properties"), properties}};
}

QString canonicalLegacyResultActivity(const QString &name) {
    static const QHash<QString, QString> aliases = {
        {QStringLiteral("appraise_pouches"), QStringLiteral("pouch-appraisal")},
        {QStringLiteral("perc_trader"), QStringLiteral("trader-perc")},
        {QStringLiteral("medic_check"), QStringLiteral("medic-check")},
        {QStringLiteral("orbs"), QStringLiteral("memory-orbs")},
        {QStringLiteral("Barb_Magic"), QStringLiteral("barb-magic")}
    };
    return aliases.value(name, name);
}

QJsonObject normalizedHuntResultHandler(QJsonObject handler) {
    QJsonArray source = handler.value(QStringLiteral("actions")).toArray();
    if (source.isEmpty())
        source = handler.value(QStringLiteral("scripts")).toArray();
    QJsonArray actions;
    for (const QJsonValue &value : source) {
        QJsonObject action;
        if (value.isString()) {
            action.insert(QStringLiteral("activity"),
                          canonicalLegacyResultActivity(value.toString()));
        } else if (value.isObject()) {
            action = value.toObject();
            QString activity = action.value(QStringLiteral("activity"))
                .toString();
            if (activity.isEmpty())
                activity = action.value(QStringLiteral("script")).toString();
            if (activity.isEmpty())
                activity = action.value(QStringLiteral("routine")).toString();
            if (!activity.isEmpty())
                action.insert(QStringLiteral("activity"),
                              canonicalLegacyResultActivity(activity));
            action.remove(QStringLiteral("script"));
            action.remove(QStringLiteral("routine"));
            if (action.value(QStringLiteral("args")).isArray()) {
                QStringList arguments;
                for (const QJsonValue &argument : action
                         .value(QStringLiteral("args")).toArray())
                    arguments.append(argument.toVariant().toString());
                action.insert(QStringLiteral("args"),
                              arguments.join(QLatin1Char(' ')));
            }
        }
        if (!action.isEmpty()) actions.append(action);
    }
    if (!actions.isEmpty())
        handler.insert(QStringLiteral("actions"), actions);
    handler.remove(QStringLiteral("scripts"));
    return handler;
}

} // namespace

MasterTrainStudioPage::MasterTrainStudioPage(
        GrayEngine::UserConfigurationService *service,
        const QString &characterId, QWidget *parent)
    : QWidget(parent), service_(service), characterId_(characterId),
      catalogDefinitions_(GrayEngine::masterTrainActivityCatalog(
          QDir(QCoreApplication::applicationDirPath()).filePath(
              QStringLiteral("scripts/activities")),
          QDir(QCoreApplication::applicationDirPath()).filePath(
              QStringLiteral("scripts/configuration-studio.yaml")))) {
    QVBoxLayout *layout = new QVBoxLayout(this);
    QLabel *description = new QLabel(
        tr("Activities run from top to bottom. Each card keeps the main "
           "activity, its room, and its ordered Before and After activities "
           "together. Hover over an activity for its description."), this);
    description->setWordWrap(true);
    description->setToolTip(tr(
        "Master Train runs each numbered card from top to bottom. Before activities run first, then the main activity, then After activities."));
    layout->addWidget(description);

    QHBoxLayout *controls = new QHBoxLayout;
    QPushButton *addActivity = new QPushButton(tr("Add Activity"), this);
    addActivity->setObjectName(QStringLiteral("masterTrainAddActivity"));
    addActivity->setToolTip(tr(
        "Add another main activity to the bottom of this training routine."));
    loop_ = new QCheckBox(tr("Loop entire training routine"), this);
    loop_->setToolTip(tr(
        "After the final activity completes, Master Train starts again at the first activity. When unchecked, Master Train stops after one complete pass."));
    resume_ = new QCheckBox(tr("Resume saved position after restart"), this);
    resume_->setToolTip(tr(
        "Continue at the last saved activity after Master Train or GrayDR restarts."));
    controls->addWidget(addActivity);
    controls->addSpacing(12);
    controls->addWidget(loop_);
    controls->addWidget(resume_);
    controls->addStretch(1);
    layout->addLayout(controls);

    cardsScroll_ = new QScrollArea(this);
    cardsScroll_->setObjectName(QStringLiteral("masterTrainCardsScroll"));
    cardsScroll_->setWidgetResizable(true);
    cardsScroll_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    cardsScroll_->setToolTip(tr(
        "Scroll through the ordered training routine. Using the mouse wheel over a closed dropdown scrolls this page."));
    cardsHost_ = new QWidget(cardsScroll_);
    cardsHost_->setObjectName(QStringLiteral("masterTrainCardsHost"));
    cardsLayout_ = new QVBoxLayout(cardsHost_);
    cardsLayout_->setContentsMargins(4, 4, 4, 4);
    cardsLayout_->setSpacing(10);
    cardsScroll_->setWidget(cardsHost_);
    layout->addWidget(cardsScroll_, 1);

    status_ = new QLabel(this);
    status_->setWordWrap(true);
    status_->setToolTip(tr(
        "Shows whether this Master Train routine has unsaved changes or could not be loaded or saved."));
    layout->addWidget(status_);

    connect(addActivity, &QPushButton::clicked,
            this, &MasterTrainStudioPage::addTrainingActivity);
    connect(loop_, &QCheckBox::toggled, this, [this]() { markChanged(); });
    connect(resume_, &QCheckBox::toggled, this, [this]() { markChanged(); });

    reloadFromConfiguration();
}

const GrayEngine::MasterTrainActivityDefinition *
MasterTrainStudioPage::definitionFor(const QString &activity) const {
    for (const auto &definition : catalogDefinitions_)
        if (definition.activity == activity) return &definition;
    return nullptr;
}

void MasterTrainStudioPage::rebuildCards(int focusCard, bool scrollToCard) {
    loading_ = true;
    const int previousScroll = cardsScroll_->verticalScrollBar()->value();
    clearLayout(cardsLayout_);

    QStringList roomSuggestions;
    for (const auto &entry : planModel_)
        if (!entry.room.isEmpty() && !roomSuggestions.contains(entry.room))
            roomSuggestions.append(entry.room);

    QWidget *focusWidget = nullptr;
    if (planModel_.isEmpty()) {
        QLabel *empty = new QLabel(
            tr("No training activities have been added yet."), cardsHost_);
        empty->setObjectName(QStringLiteral("masterTrainEmptyPlan"));
        empty->setAlignment(Qt::AlignCenter);
        empty->setToolTip(tr(
            "This character has no Master Train activities. Use Add Activity to create the first step."));
        cardsLayout_->addWidget(empty);
    }

    for (int planIndex = 0; planIndex < planModel_.size(); ++planIndex) {
        GrayEngine::MasterTrainActivity &entry = planModel_[planIndex];
        QFrame *card = new QFrame(cardsHost_);
        card->setObjectName(
            QStringLiteral("masterTrainCard.%1").arg(planIndex));
        card->setFrameShape(QFrame::StyledPanel);
        card->setProperty("masterTrainCard", true);
        QVBoxLayout *cardLayout = new QVBoxLayout(card);
        cardLayout->setContentsMargins(10, 8, 10, 10);
        cardLayout->setSpacing(8);

        QHBoxLayout *header = new QHBoxLayout;
        QLabel *number = new QLabel(QString::number(planIndex + 1), card);
        number->setObjectName(
            QStringLiteral("masterTrainCardNumber.%1").arg(planIndex));
        number->setMinimumWidth(28);
        number->setAlignment(Qt::AlignCenter);
        number->setToolTip(tr("Position of this activity in the training routine."));
        QLabel *title = new QLabel(
            entry.activity.isEmpty() ? tr("Choose activity") : entry.activity,
            card);
        title->setObjectName(
            QStringLiteral("masterTrainCardTitle.%1").arg(planIndex));
        if (const auto *definition = definitionFor(entry.activity))
            title->setToolTip(definition->description);
        QFont titleFont = title->font();
        titleFont.setBold(true);
        title->setFont(titleFont);
        QPushButton *up = new QPushButton(tr("Move Up"), card);
        QPushButton *down = new QPushButton(tr("Move Down"), card);
        QPushButton *remove = new QPushButton(tr("Remove"), card);
        QToolButton *collapse = new QToolButton(card);
        up->setObjectName(
            QStringLiteral("masterTrainMoveUp.%1").arg(planIndex));
        down->setObjectName(
            QStringLiteral("masterTrainMoveDown.%1").arg(planIndex));
        remove->setObjectName(
            QStringLiteral("masterTrainRemoveActivity.%1").arg(planIndex));
        collapse->setObjectName(
            QStringLiteral("masterTrainCollapse.%1").arg(planIndex));
        up->setEnabled(planIndex > 0);
        down->setEnabled(planIndex + 1 < planModel_.size());
        up->setToolTip(tr("Move this activity one position earlier in the training routine."));
        down->setToolTip(tr("Move this activity one position later in the training routine."));
        remove->setToolTip(tr("Remove this main activity and its Before and After activities from the routine."));
        const bool collapsed = collapsedCards_.contains(planIndex);
        collapse->setText(collapsed ? QStringLiteral("+")
                                    : QStringLiteral("−"));
        collapse->setToolTip(collapsed ? tr("Expand activity")
                                       : tr("Collapse activity"));
        header->addWidget(number);
        header->addWidget(title);
        header->addStretch(1);
        header->addWidget(up);
        header->addWidget(down);
        header->addWidget(remove);
        header->addWidget(collapse);
        cardLayout->addLayout(header);

        QWidget *body = new QWidget(card);
        body->setObjectName(
            QStringLiteral("masterTrainCardBody.%1").arg(planIndex));
        QVBoxLayout *bodyLayout = new QVBoxLayout(body);
        bodyLayout->setContentsMargins(0, 0, 0, 0);
        bodyLayout->setSpacing(8);

        QHBoxLayout *top = new QHBoxLayout;
        QGroupBox *mainGroup = new QGroupBox(tr("Main Activity"), body);
        mainGroup->setObjectName(
            QStringLiteral("masterTrainMainGroup.%1").arg(planIndex));
        QGridLayout *mainLayout = new QGridLayout(mainGroup);
        QLabel *activityLabel = new QLabel(tr("Activity"), mainGroup);
        activityLabel->setToolTip(tr(
            "The primary script run for this step of the training routine."));
        QLabel *argumentsLabel = new QLabel(tr("Arguments"), mainGroup);
        argumentsLabel->setToolTip(tr(
            "Optional script arguments. Available choices depend on the selected activity."));
        QComboBox *activity = new QComboBox(mainGroup);
        activity->setObjectName(
            QStringLiteral("masterTrainMainActivity.%1").arg(planIndex));
        activity->addItem(tr("Choose activity..."), QString());
        activity->setToolTip(tr(
            "Choose the primary script for this training step."));
        for (const auto &definition : catalogDefinitions_) {
            activity->addItem(definition.activity, definition.activity);
            activity->setItemData(activity->count() - 1,
                                  definition.description, Qt::ToolTipRole);
        }
        if (!entry.activity.isEmpty()
                && activity->findData(entry.activity) < 0)
            activity->addItem(entry.activity, entry.activity);
        activity->setCurrentIndex(qMax(0, activity->findData(entry.activity)));
        if (const auto *definition = definitionFor(entry.activity))
            activity->setToolTip(definition->description);
        MultiSelectComboBox *arguments = new MultiSelectComboBox(mainGroup);
        arguments->setObjectName(
            QStringLiteral("masterTrainMainArguments.%1").arg(planIndex));
        arguments->setDefinition(definitionFor(entry.activity),
                                 argumentTokens(entry.arguments));
        if (arguments->toolTip().isEmpty())
            arguments->setToolTip(tr(
                "This activity has no configured argument choices."));
        mainLayout->addWidget(activityLabel, 0, 0);
        mainLayout->addWidget(argumentsLabel, 0, 1);
        mainLayout->addWidget(activity, 1, 0);
        mainLayout->addWidget(arguments, 1, 1);
        if (!arguments->hasUsableEditor()) {
            argumentsLabel->setVisible(false);
            arguments->setVisible(false);
            mainLayout->addWidget(activity, 1, 0, 1, 2);
        }
        QPushButton *mainOptions = new QPushButton(tr("Script Options..."),
                                                   mainGroup);
        mainOptions->setObjectName(
            QStringLiteral("masterTrainMainOptions.%1").arg(planIndex));
        const auto *mainDefinition = definitionFor(entry.activity);
        mainOptions->setVisible(mainDefinition
                                && !mainDefinition->optionsSchema.isEmpty());
        mainOptions->setToolTip(tr(
            "Configure options that apply only to this invocation of the selected activity."));
        mainLayout->addWidget(mainOptions, 2, 0, 1, 2, Qt::AlignLeft);

        if (entry.activity == QStringLiteral("hunt")) {
            QCheckBox *boxCollection = new QCheckBox(
                tr("Box-collection Hunt"), mainGroup);
            boxCollection->setObjectName(
                QStringLiteral("masterTrainHuntBoxes.%1").arg(planIndex));
            boxCollection->setChecked(
                entry.extra.value(QStringLiteral("boxes")).toBool()
                || entry.extra.value(QStringLiteral("stop_on_boxes")).toBool());
            boxCollection->setToolTip(tr(
                "Enable the box-specific Hunt policy for this card. The Hunt starts only when carried boxes are at or below Box-hunt start threshold and ends at Maximum boxes carried. This does not control ordinary box looting during other hunts."));
            mainLayout->addWidget(boxCollection, 3, 0, 1, 2,
                                  Qt::AlignLeft);
            connect(boxCollection, &QCheckBox::toggled, this,
                    [this, planIndex](bool enabled) {
                if (loading_) return;
                QJsonObject &extra = planModel_[planIndex].extra;
                extra.remove(QStringLiteral("stop_on_boxes"));
                if (enabled)
                    extra.insert(QStringLiteral("boxes"), true);
                else
                    extra.remove(QStringLiteral("boxes"));
                markChanged();
            });

            QCheckBox *useTarantula = new QCheckBox(
                tr("Use Tarantula for this Hunt"), mainGroup);
            useTarantula->setObjectName(
                QStringLiteral("masterTrainHuntTarantula.%1").arg(planIndex));
            useTarantula->setChecked(
                entry.extra.value(QStringLiteral("tarantula")).toBool());
            useTarantula->setToolTip(tr(
                "Allow Tarantula sacrifices during this Hunt card. This is configured separately for every Hunt and is off unless checked."));
            QPushButton *tarantulaCutoff = new QPushButton(
                tr("Tarantula Cutoff..."), mainGroup);
            tarantulaCutoff->setObjectName(
                QStringLiteral("masterTrainHuntTarantulaStop.%1")
                    .arg(planIndex));
            tarantulaCutoff->setEnabled(useTarantula->isChecked());
            tarantulaCutoff->setToolTip(tr(
                "Choose the skills and mindstate that stop only Tarantula for the remainder of this entire Master Train Hunt cycle. Hunt continues normally."));
            mainLayout->addWidget(useTarantula, 4, 0, Qt::AlignLeft);
            mainLayout->addWidget(tarantulaCutoff, 4, 1, Qt::AlignLeft);
            connect(useTarantula, &QCheckBox::toggled, this,
                    [this, planIndex, tarantulaCutoff](bool enabled) {
                if (loading_) return;
                QJsonObject &extra = planModel_[planIndex].extra;
                if (enabled)
                    extra.insert(QStringLiteral("tarantula"), true);
                else
                    extra.remove(QStringLiteral("tarantula"));
                tarantulaCutoff->setEnabled(enabled);
                markChanged();
            });
            connect(tarantulaCutoff, &QPushButton::clicked, this,
                    [this, planIndex]() {
                QJsonObject stop = planModel_[planIndex].extra
                    .value(QStringLiteral("tarantula_stop")).toObject();
                if (editManifestOptions(this, tr("Tarantula Hunt Cutoff"),
                                        tarantulaStopSchema(), &stop)) {
                    planModel_[planIndex].extra.insert(
                        QStringLiteral("tarantula_stop"), stop);
                    markChanged();
                }
            });

            // Named hunt (2026-09-08): the step's argument is the hunt
            // name from the Studio's hunt list; blank = the main hunt.
            QLabel *huntLabel = new QLabel(tr("Hunt"), mainGroup);
            huntLabel->setToolTip(tr(
                "Which of this character's named hunts this step runs. "
                "Main hunt uses the character's own settings; a named hunt "
                "uses its settings for the whole step, Before/After and "
                "Hunt Results included."));
            QComboBox *huntName = new QComboBox(mainGroup);
            huntName->setObjectName(
                QStringLiteral("masterTrainHuntName.%1").arg(planIndex));
            huntName->setToolTip(huntLabel->toolTip());
            huntName->addItem(tr("Main hunt (character settings)"), QString());
            const QStringList hunts = service_
                ? service_->huntIds(characterId_) : QStringList();
            for (const QString &hunt : hunts) huntName->addItem(hunt, hunt);
            const QString current = entry.arguments.trimmed();
            if (!current.isEmpty() && huntName->findData(current) < 0) {
                huntName->addItem(tr("%1 (not in the hunt list)").arg(current),
                                  current);
            }
            huntName->setCurrentIndex(qMax(0, huntName->findData(current)));
            mainLayout->addWidget(huntLabel, 5, 0, Qt::AlignLeft);
            mainLayout->addWidget(huntName, 5, 1);
            connect(huntName, QOverload<int>::of(&QComboBox::currentIndexChanged),
                    this, [this, planIndex, huntName](int index) {
                if (loading_ || index < 0) return;
                planModel_[planIndex].arguments =
                    huntName->itemData(index).toString();
                markChanged();
            });
        }
        mainLayout->setColumnStretch(0, 1);
        mainLayout->setColumnStretch(1, 1);

        QGroupBox *roomGroup = new QGroupBox(tr("Room"), body);
        roomGroup->setToolTip(
            tr("Optional GrayDR room UID or configured room name to enter before this activity. Leave blank to stay in the current room."));
        roomGroup->setObjectName(
            QStringLiteral("masterTrainRoomGroup.%1").arg(planIndex));
        // Buffs used to hide the Room box ("self-casts work anywhere").
        // Wrong: these are max-mana casts, and the room's mana level
        // matters a lot (user, 2026-08-29). Every activity, buffs
        // included, may name a room.
        QVBoxLayout *roomLayout = new QVBoxLayout(roomGroup);
        QComboBox *room = new QComboBox(roomGroup);
        room->setObjectName(
            QStringLiteral("masterTrainRoom.%1").arg(planIndex));
        room->setEditable(true);
        room->setInsertPolicy(QComboBox::NoInsert);
        room->lineEdit()->setPlaceholderText(tr("None"));
        room->setToolTip(tr(
            "Optional GrayDR room UID or configured room name to travel to before running this activity. Examples: 2032019, safe_room, safe room, magic_room, engineering_room. Leave blank to stay in the current room."));
        room->addItems(roomSuggestions);
        room->setCurrentText(entry.room);
        roomLayout->addWidget(room);
        roomLayout->addStretch(1);
        top->addWidget(mainGroup, 3);
        top->addWidget(roomGroup, 1);
        bodyLayout->addLayout(top);

        const int visibleHookRows = qMin(
            5, qMax(1, qMax(entry.before.size(), entry.after.size())));
        const int hookAreaHeight = visibleHookRows * 34
                + (visibleHookRows - 1) * 4 + 4;

        auto buildHooks = [this, body, planIndex, hookAreaHeight](
                bool before) -> QGroupBox* {
            GrayEngine::MasterTrainActivity &plan = planModel_[planIndex];
            QList<GrayEngine::MasterTrainInvocation> &hooks =
                before ? plan.before : plan.after;
            const QString sideName = before ? QStringLiteral("Before")
                                            : QStringLiteral("After");
            QGroupBox *group = new QGroupBox(
                before ? tr("Before") : tr("After"), body);
            group->setObjectName(QStringLiteral("masterTrain%1Group.%2")
                .arg(sideName).arg(planIndex));
            group->setToolTip(before
                ? tr("Activities run in this order before the main activity.")
                : tr("Activities run in this order after the main activity."));
            QVBoxLayout *layout = new QVBoxLayout(group);
            QGridLayout *labels = new QGridLayout;
            labels->setContentsMargins(0, 0, 0, 0);
            QLabel *hookActivityLabel = new QLabel(tr("Activity"), group);
            hookActivityLabel->setToolTip(before
                ? tr("Script run before this card's main activity.")
                : tr("Script run after this card's final main activity."));
            QLabel *hookArgumentsLabel = new QLabel(tr("Arguments"), group);
            hookArgumentsLabel->setToolTip(tr(
                "Optional arguments passed to this Before or After activity."));
            labels->addWidget(hookActivityLabel, 0, 0);
            labels->addWidget(hookArgumentsLabel, 0, 1);
            labels->setColumnStretch(0, 5);
            labels->setColumnStretch(1, 4);
            layout->addLayout(labels);

            QScrollArea *scroll = new QScrollArea(group);
            scroll->setObjectName(QStringLiteral("masterTrain%1Scroll.%2")
                .arg(sideName).arg(planIndex));
            scroll->setWidgetResizable(true);
            scroll->setFrameShape(QFrame::NoFrame);
            scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
            scroll->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
            scroll->setFixedHeight(hookAreaHeight);
            scroll->setToolTip(before
                ? tr("Scroll through the ordered activities that run before this main activity.")
                : tr("Scroll through the ordered activities that run after this main activity."));
            QWidget *rows = new QWidget(scroll);
            QGridLayout *rowsLayout = new QGridLayout(rows);
            rowsLayout->setContentsMargins(0, 0, 0, 0);
            rowsLayout->setSpacing(4);
            if (hooks.isEmpty()) {
                QLabel *none = new QLabel(tr("None"), rows);
                none->setToolTip(before
                    ? tr("No activities run before this main activity.")
                    : tr("No activities run after this main activity."));
                none->setObjectName(QStringLiteral("masterTrain%1Empty.%2")
                    .arg(sideName).arg(planIndex));
                rowsLayout->addWidget(none, 0, 0, 1, 3);
            }
            for (int hookIndex = 0; hookIndex < hooks.size(); ++hookIndex) {
                GrayEngine::MasterTrainInvocation &invocation = hooks[hookIndex];
                QComboBox *hookActivity = new QComboBox(rows);
                hookActivity->setObjectName(
                    QStringLiteral("masterTrain%1Activity.%2.%3")
                        .arg(sideName).arg(planIndex).arg(hookIndex));
                hookActivity->addItem(tr("Choose activity..."), QString());
                hookActivity->setToolTip(before
                    ? tr("Choose a script to run before the main activity.")
                    : tr("Choose a script to run after the main activity."));
                for (const auto &definition : catalogDefinitions_) {
                    hookActivity->addItem(definition.activity,
                                          definition.activity);
                    hookActivity->setItemData(hookActivity->count() - 1,
                        definition.description, Qt::ToolTipRole);
                }
                if (!invocation.activity.isEmpty()
                        && hookActivity->findData(invocation.activity) < 0)
                    hookActivity->addItem(invocation.activity,
                                          invocation.activity);
                hookActivity->setCurrentIndex(qMax(
                    0, hookActivity->findData(invocation.activity)));
                if (const auto *definition = definitionFor(invocation.activity))
                    hookActivity->setToolTip(definition->description);

                MultiSelectComboBox *hookArguments =
                    new MultiSelectComboBox(rows);
                hookArguments->setObjectName(
                    QStringLiteral("masterTrain%1Arguments.%2.%3")
                        .arg(sideName).arg(planIndex).arg(hookIndex));
                hookArguments->setDefinition(
                    definitionFor(invocation.activity),
                    argumentTokens(invocation.arguments));
                if (hookArguments->toolTip().isEmpty())
                    hookArguments->setToolTip(tr(
                        "Optional arguments for this Before or After activity."));
                QToolButton *removeHook = new QToolButton(rows);
                removeHook->setText(QStringLiteral("×"));
                removeHook->setToolTip(before ? tr("Remove Before activity")
                                              : tr("Remove After activity"));
                removeHook->setObjectName(
                    QStringLiteral("masterTrainRemove%1.%2.%3")
                        .arg(sideName).arg(planIndex).arg(hookIndex));
                QPushButton *hookOptions = new QPushButton(tr("Options..."), rows);
                hookOptions->setObjectName(
                    QStringLiteral("masterTrain%1Options.%2.%3")
                        .arg(sideName).arg(planIndex).arg(hookIndex));
                const auto *hookDefinition = definitionFor(invocation.activity);
                hookOptions->setVisible(hookDefinition
                                        && !hookDefinition->optionsSchema.isEmpty());
                hookOptions->setToolTip(tr(
                    "Configure options that apply only to this Before or After activity invocation."));
                if (hookArguments->hasUsableEditor()) {
                    rowsLayout->addWidget(hookActivity, hookIndex, 0);
                    rowsLayout->addWidget(hookArguments, hookIndex, 1);
                } else {
                    hookArguments->setVisible(false);
                    rowsLayout->addWidget(hookActivity, hookIndex, 0, 1, 2);
                }
                rowsLayout->addWidget(hookOptions, hookIndex, 2);
                rowsLayout->addWidget(removeHook, hookIndex, 3);
                rowsLayout->setRowMinimumHeight(hookIndex, 34);
                rowsLayout->setColumnStretch(0, 5);
                rowsLayout->setColumnStretch(1, 4);

                connect(hookActivity,
                    QOverload<int>::of(&QComboBox::currentIndexChanged), this,
                    [this, planIndex, before, hookIndex, hookActivity,
                     hookArguments](int) {
                    if (loading_) return;
                    QList<GrayEngine::MasterTrainInvocation> &values = before
                        ? planModel_[planIndex].before
                        : planModel_[planIndex].after;
                    if (hookIndex < 0 || hookIndex >= values.size()) return;
                    values[hookIndex].activity =
                        hookActivity->currentData().toString();
                    values[hookIndex].arguments.clear();
                    values[hookIndex].extra = QJsonObject();
                    hookArguments->setDefinition(
                        definitionFor(values[hookIndex].activity), {});
                    hookActivity->setToolTip(
                        definitionFor(values[hookIndex].activity)
                            ? definitionFor(values[hookIndex].activity)->description
                            : QString());
                    markChanged();
                    QTimer::singleShot(0, this, [this, planIndex]() {
                        rebuildCards(planIndex, true);
                    });
                });
                hookArguments->setSelectionChangedHandler(
                    [this, planIndex, before, hookIndex](
                            const QStringList &selected) {
                    if (loading_) return;
                    QList<GrayEngine::MasterTrainInvocation> &values = before
                        ? planModel_[planIndex].before
                        : planModel_[planIndex].after;
                    if (hookIndex < 0 || hookIndex >= values.size()) return;
                    values[hookIndex].arguments = joinedArguments(selected);
                    markChanged();
                });
                connect(removeHook, &QToolButton::clicked, this,
                    [this, planIndex, before, hookIndex]() {
                    this->removeHook(planIndex, before, hookIndex);
                });
                connect(hookOptions, &QPushButton::clicked, this,
                    [this, planIndex, before, hookIndex]() {
                    QList<GrayEngine::MasterTrainInvocation> &values = before
                        ? planModel_[planIndex].before
                        : planModel_[planIndex].after;
                    if (hookIndex < 0 || hookIndex >= values.size()) return;
                    const auto *definition = definitionFor(
                        values[hookIndex].activity);
                    if (!definition) return;
                    if (editManifestOptions(this,
                            tr("%1 Options").arg(definition->label),
                            definition->optionsSchema,
                            &values[hookIndex].extra))
                        markChanged();
                });
            }
            scroll->setWidget(rows);
            layout->addWidget(scroll);
            QPushButton *add = new QPushButton(
                before ? tr("Add Before Activity") : tr("Add After Activity"),
                group);
            add->setObjectName(QStringLiteral("masterTrainAdd%1.%2")
                .arg(sideName).arg(planIndex));
            add->setToolTip(before
                ? tr("Add an activity that runs before this card's main activity.")
                : tr("Add an activity that runs after this card's main activity."));
            layout->addWidget(add, 0, Qt::AlignLeft);
            connect(add, &QPushButton::clicked, this,
                    [this, planIndex, before]() { addHook(planIndex, before); });
            return group;
        };

        QHBoxLayout *hooks = new QHBoxLayout;
        hooks->addWidget(buildHooks(true), 1);
        hooks->addWidget(buildHooks(false), 1);
        bodyLayout->addLayout(hooks);

        if (entry.activity == QStringLiteral("hunt")) {
            QGroupBox *resultsGroup = new QGroupBox(tr("Hunt Results"), body);
            resultsGroup->setObjectName(
                QStringLiteral("masterTrainHuntResults.%1").arg(planIndex));
            resultsGroup->setToolTip(tr(
                "Configure what Master Train does for selected Hunt stop reasons. Only handlers you add are shown. Unconfigured reasons continue to the next training card unless the Default handler applies."));
            QVBoxLayout *resultsLayout = new QVBoxLayout(resultsGroup);
            QJsonObject results = entry.extra
                .value(QStringLiteral("hunt_results")).toObject();
            bool hasVisibleResults = false;
            for (const QString &reason : configurableHuntResults()) {
                if (!results.contains(reason)
                        || !results.value(reason).isObject()) continue;
                hasVisibleResults = true;
                const QJsonObject handler = results.value(reason).toObject();
                QHBoxLayout *row = new QHBoxLayout;
                QLabel *reasonLabel = new QLabel(huntResultLabel(reason),
                                                  resultsGroup);
                reasonLabel->setObjectName(
                    QStringLiteral("masterTrainHuntResultLabel.%1.%2")
                        .arg(planIndex).arg(reason));
                reasonLabel->setToolTip(huntResultHelp(reason));
                const int actionCount = handler
                    .value(QStringLiteral("actions")).toArray().size()
                    + handler.value(QStringLiteral("scripts")).toArray().size();
                QStringList summary;
                summary.append(tr("%1 result activities").arg(actionCount));
                summary.append(handler.value(QStringLiteral("hunt_again")).toBool()
                    ? tr("hunt again") : tr("continue routine"));
                if (handler.value(QStringLiteral("quit_game")).toBool())
                    summary.append(tr("quit game"));
                QLabel *handlerSummary = new QLabel(summary.join(
                    QStringLiteral(" · ")), resultsGroup);
                handlerSummary->setToolTip(tr(
                    "Summary of this configured Hunt-result handler."));
                QPushButton *edit = new QPushButton(tr("Edit..."), resultsGroup);
                edit->setObjectName(
                    QStringLiteral("masterTrainEditHuntResult.%1.%2")
                        .arg(planIndex).arg(reason));
                edit->setToolTip(tr(
                    "Edit the ordered result activities, whether this Hunt repeats, and whether the game quits."));
                QToolButton *removeResult = new QToolButton(resultsGroup);
                removeResult->setText(QStringLiteral("×"));
                removeResult->setObjectName(
                    QStringLiteral("masterTrainRemoveHuntResult.%1.%2")
                        .arg(planIndex).arg(reason));
                removeResult->setToolTip(tr("Remove this Hunt-result handler."));
                row->addWidget(reasonLabel, 2);
                row->addWidget(handlerSummary, 3);
                row->addWidget(edit);
                row->addWidget(removeResult);
                resultsLayout->addLayout(row);
                connect(edit, &QPushButton::clicked, this,
                        [this, planIndex, reason]() {
                    QJsonObject results = planModel_[planIndex].extra
                        .value(QStringLiteral("hunt_results")).toObject();
                    QJsonObject handler = normalizedHuntResultHandler(
                        results.value(reason).toObject());
                    if (editManifestOptions(this,
                            tr("%1 Hunt Result").arg(huntResultLabel(reason)),
                            huntResultSchema(catalogDefinitions_), &handler)) {
                        results.insert(reason, handler);
                        planModel_[planIndex].extra.insert(
                            QStringLiteral("hunt_results"), results);
                        markChanged();
                        QTimer::singleShot(0, this, [this, planIndex]() {
                            rebuildCards(planIndex, true);
                        });
                    }
                });
                connect(removeResult, &QToolButton::clicked, this,
                        [this, planIndex, reason]() {
                    QJsonObject results = planModel_[planIndex].extra
                        .value(QStringLiteral("hunt_results")).toObject();
                    results.remove(reason);
                    if (results.isEmpty())
                        planModel_[planIndex].extra.remove(
                            QStringLiteral("hunt_results"));
                    else
                        planModel_[planIndex].extra.insert(
                            QStringLiteral("hunt_results"), results);
                    markChanged();
                    QTimer::singleShot(0, this, [this, planIndex]() {
                        rebuildCards(planIndex, true);
                    });
                });
            }
            if (!hasVisibleResults) {
                QLabel *none = new QLabel(
                    tr("No Hunt-result handlers configured."), resultsGroup);
                none->setObjectName(
                    QStringLiteral("masterTrainHuntResultsEmpty.%1")
                        .arg(planIndex));
                none->setToolTip(tr(
                    "Add only the stop reasons that need result activities, Hunt repetition, or emergency logout behavior."));
                resultsLayout->addWidget(none);
            }
            QComboBox *addResult = new QComboBox(resultsGroup);
            addResult->setObjectName(
                QStringLiteral("masterTrainAddHuntResult.%1").arg(planIndex));
            addResult->addItem(tr("Add Hunt Result..."), QString());
            addResult->setToolTip(tr(
                "Add a handler for one supported Hunt stop reason. This list does not pre-create or display unused handlers."));
            for (const QString &reason : configurableHuntResults()) {
                if (results.contains(reason)) continue;
                addResult->addItem(huntResultLabel(reason), reason);
                addResult->setItemData(addResult->count() - 1,
                                       huntResultHelp(reason), Qt::ToolTipRole);
            }
            resultsLayout->addWidget(addResult, 0, Qt::AlignLeft);
            connect(addResult,
                    QOverload<int>::of(&QComboBox::currentIndexChanged), this,
                    [this, planIndex, addResult](int) {
                if (loading_) return;
                const QString reason = addResult->currentData().toString();
                if (reason.isEmpty()) return;
                QJsonObject results = planModel_[planIndex].extra
                    .value(QStringLiteral("hunt_results")).toObject();
                results.insert(reason, QJsonObject());
                planModel_[planIndex].extra.insert(
                    QStringLiteral("hunt_results"), results);
                markChanged();
                QTimer::singleShot(0, this, [this, planIndex]() {
                    rebuildCards(planIndex, true);
                });
            });
            bodyLayout->addWidget(resultsGroup);
        }
        body->setVisible(!collapsed);
        cardLayout->addWidget(body);
        cardsLayout_->addWidget(card);
        if (planIndex == focusCard) focusWidget = card;

        connect(activity,
            QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            [this, planIndex, activity, arguments, title](int) {
            if (loading_) return;
            GrayEngine::MasterTrainActivity &value = planModel_[planIndex];
            value.activity = activity->currentData().toString();
            value.arguments.clear();
            value.extra = QJsonObject();
            const auto *definition = definitionFor(value.activity);
            arguments->setDefinition(definition, {});
            title->setText(value.activity.isEmpty()
                           ? tr("Choose activity") : value.activity);
            title->setToolTip(definition ? definition->description : QString());
            activity->setToolTip(
                definition ? definition->description : QString());
            markChanged();
            QTimer::singleShot(0, this, [this, planIndex]() {
                rebuildCards(planIndex, true);
            });
        });
        arguments->setSelectionChangedHandler(
            [this, planIndex](const QStringList &selected) {
            if (loading_) return;
            planModel_[planIndex].arguments = joinedArguments(selected);
            markChanged();
        });
        connect(room, &QComboBox::currentTextChanged, this,
                [this, planIndex](const QString &text) {
            if (loading_) return;
            planModel_[planIndex].room = text.trimmed();
            markChanged();
        });
        connect(mainOptions, &QPushButton::clicked, this,
                [this, planIndex]() {
            GrayEngine::MasterTrainActivity &value = planModel_[planIndex];
            const auto *definition = definitionFor(value.activity);
            if (!definition) return;
            if (editManifestOptions(this,
                    tr("%1 Options").arg(definition->label),
                    definition->optionsSchema, &value.extra))
                markChanged();
        });
        connect(up, &QPushButton::clicked, this,
                [this, planIndex]() { moveActivity(planIndex, -1); });
        connect(down, &QPushButton::clicked, this,
                [this, planIndex]() { moveActivity(planIndex, 1); });
        connect(remove, &QPushButton::clicked, this,
                [this, planIndex]() { removeActivity(planIndex); });
        connect(collapse, &QToolButton::clicked, this,
                [this, planIndex, body, collapse]() {
            if (collapsedCards_.contains(planIndex)) {
                collapsedCards_.remove(planIndex);
                body->show();
                collapse->setText(QStringLiteral("−"));
                collapse->setToolTip(tr("Collapse activity"));
            } else {
                collapsedCards_.insert(planIndex);
                body->hide();
                collapse->setText(QStringLiteral("+"));
                collapse->setToolTip(tr("Expand activity"));
            }
        });
    }

    cardsLayout_->addStretch(1);
    loading_ = false;
    cardsScroll_->verticalScrollBar()->setValue(previousScroll);
    if (scrollToCard && focusWidget) {
        QPointer<QWidget> guard(focusWidget);
        QTimer::singleShot(0, this, [this, guard]() {
            if (guard) cardsScroll_->ensureWidgetVisible(guard, 8, 8);
        });
    }
}

void MasterTrainStudioPage::addTrainingActivity() {
    GrayEngine::MasterTrainActivity activity;
    planModel_.append(activity);
    const int index = planModel_.size() - 1;
    collapsedCards_.remove(index);
    markChanged();
    QTimer::singleShot(0, this, [this, index]() {
        rebuildCards(index, true);
    });
}

void MasterTrainStudioPage::addHook(int planIndex, bool before) {
    if (planIndex < 0 || planIndex >= planModel_.size()) return;
    GrayEngine::MasterTrainInvocation invocation;
    if (before)
        planModel_[planIndex].before.append(invocation);
    else
        planModel_[planIndex].after.append(invocation);
    markChanged();
    QTimer::singleShot(0, this, [this, planIndex]() {
        rebuildCards(planIndex, true);
    });
}

void MasterTrainStudioPage::removeHook(
        int planIndex, bool before, int hookIndex) {
    if (planIndex < 0 || planIndex >= planModel_.size()) return;
    QList<GrayEngine::MasterTrainInvocation> &hooks = before
        ? planModel_[planIndex].before : planModel_[planIndex].after;
    if (hookIndex < 0 || hookIndex >= hooks.size()) return;
    hooks.removeAt(hookIndex);
    markChanged();
    QTimer::singleShot(0, this, [this, planIndex]() {
        rebuildCards(planIndex, true);
    });
}

void MasterTrainStudioPage::moveActivity(int planIndex, int offset) {
    const int target = planIndex + offset;
    if (planIndex < 0 || planIndex >= planModel_.size()
            || target < 0 || target >= planModel_.size()) return;
    planModel_.swap(planIndex, target);
    const bool sourceCollapsed = collapsedCards_.contains(planIndex);
    const bool targetCollapsed = collapsedCards_.contains(target);
    collapsedCards_.remove(planIndex);
    collapsedCards_.remove(target);
    if (sourceCollapsed) collapsedCards_.insert(target);
    if (targetCollapsed) collapsedCards_.insert(planIndex);
    markChanged();
    QTimer::singleShot(0, this, [this, target]() {
        rebuildCards(target, true);
    });
}

void MasterTrainStudioPage::removeActivity(int planIndex) {
    if (planIndex < 0 || planIndex >= planModel_.size()) return;
    planModel_.removeAt(planIndex);
    QSet<int> shifted;
    for (int collapsed : collapsedCards_) {
        if (collapsed < planIndex) shifted.insert(collapsed);
        else if (collapsed > planIndex) shifted.insert(collapsed - 1);
    }
    collapsedCards_ = shifted;
    markChanged();
    const int focus = qMin(planIndex, planModel_.size() - 1);
    QTimer::singleShot(0, this, [this, focus]() {
        rebuildCards(focus, true);
    });
}

GrayEngine::MasterTrainConfiguration MasterTrainStudioPage::collect(
        QString *error) const {
    // Start from the loaded document so top-level options unknown to this
    // editor survive an ordinary visible-field change.
    GrayEngine::MasterTrainConfiguration configuration = loaded_;
    configuration.loop = loop_->isChecked();
    configuration.resume = resume_->isChecked();
    configuration.plan = planModel_;
    for (auto &step : configuration.plan) {
        if (step.activity != QStringLiteral("hunt")) continue;
        QJsonObject results = step.extra
            .value(QStringLiteral("hunt_results")).toObject();
        // already_trained is an internal safety outcome, not a user policy.
        // Saving through Studio removes legacy copies so it cannot be made
        // repeatable in YAML or confused with configurable Hunt results.
        results.remove(QStringLiteral("already_trained"));
        if (results.isEmpty())
            step.extra.remove(QStringLiteral("hunt_results"));
        else
            step.extra.insert(QStringLiteral("hunt_results"), results);
    }
    for (int row = 0; row < configuration.plan.size(); ++row) {
        const auto &step = configuration.plan.at(row);
        if (!GrayEngine::isCanonicalActivityName(step.activity)) {
            if (error)
                *error = tr("Activity %1 needs a selection.").arg(row + 1);
            return {};
        }
        if (!step.room.isEmpty()) {
            bool roomOk = false;
            step.room.toInt(&roomOk);
            const QRegularExpression roomName(
                QStringLiteral("^[A-Za-z][A-Za-z0-9_. -]*$"));
            if (!roomOk && !roomName.match(step.room).hasMatch()) {
                if (error)
                    *error = tr("Room for activity %1 must be a GrayDR room UID or configured room name.")
                                 .arg(row + 1);
                return {};
            }
        }
        auto validateHooks = [this, error, row](
                const QList<GrayEngine::MasterTrainInvocation> &hooks,
                const QString &side) {
            for (int hook = 0; hook < hooks.size(); ++hook) {
                if (!GrayEngine::isCanonicalActivityName(
                        hooks.at(hook).activity)) {
                    if (error) {
                        *error = tr("%1 activity %2 under activity %3 needs a selection.")
                            .arg(side).arg(hook + 1).arg(row + 1);
                    }
                    return false;
                }
            }
            return true;
        };
        if (!validateHooks(step.before, tr("Before"))
                || !validateHooks(step.after, tr("After")))
            return {};
    }
    return configuration;
}

void MasterTrainStudioPage::markChanged() {
    if (loading_) return;
    status_->setText(tr("Unsaved Master Train changes."));
    if (changeHandler_) changeHandler_();
}

bool MasterTrainStudioPage::isDirty() const {
    GrayEngine::MasterTrainConfiguration current;
    current.loop = loop_->isChecked();
    current.resume = resume_->isChecked();
    current.plan = planModel_;
    return !(current == loaded_);
}

bool MasterTrainStudioPage::applyPendingTo(QJsonObject *characterRoot,
                                           QString *error) {
    QString localError;
    const GrayEngine::MasterTrainConfiguration configuration = collect(&localError);
    if (!localError.isEmpty()) {
        if (error) *error = localError;
        return false;
    }
    if (configuration.isEmpty())
        characterRoot->remove(QStringLiteral("master_train"));
    else
        characterRoot->insert(QStringLiteral("master_train"),
                              GrayEngine::masterTrainConfigurationToJson(configuration));
    return true;
}

bool MasterTrainStudioPage::saveChanges(QString *error) {
    QString localError;
    const GrayEngine::MasterTrainConfiguration configuration = collect(&localError);
    if (!localError.isEmpty()) {
        status_->setText(localError);
        if (error) *error = localError;
        return false;
    }
    if (configuration == loaded_) return true;
    if (!service_->commitMasterTrainConfiguration(characterId_, configuration,
                                                   &localError)) {
        status_->setText(tr("Could not save Master Train: %1").arg(localError));
        if (error) *error = localError;
        return false;
    }
    loaded_ = configuration;
    planModel_ = configuration.plan;
    status_->setText(tr("Master Train saved."));
    return true;
}

void MasterTrainStudioPage::reloadFromConfiguration() {
    const GrayEngine::MasterTrainConfigurationParseResult loaded =
        service_->masterTrainConfiguration(characterId_);
    if (!loaded.ok) {
        status_->setText(tr("Could not load Master Train: %1").arg(loaded.error));
        return;
    }
    loading_ = true;
    loaded_ = loaded.configuration;
    planModel_ = loaded_.plan;
    loop_->setChecked(loaded_.loop);
    resume_->setChecked(loaded_.resume);
    collapsedCards_.clear();
    for (int row = 1; row < planModel_.size(); ++row)
        collapsedCards_.insert(row);
    loading_ = false;
    rebuildCards(planModel_.isEmpty() ? -1 : 0, false);
    status_->clear();
}
