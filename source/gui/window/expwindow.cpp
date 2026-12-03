#include "expwindow.h"

#include "custom/contextmenu.h"
#include "generalsettings.h"
#include "mainwindow.h"
#include "windowfacade.h"
#include "gridwriterthread.h"
#include "gamedatacontainer.h"
#include "defaultvalues.h"
#include "dockappearance.h"
#include "snapshot.h"
#include "textutils.h"
#include "copysource.h"

#include <QApplication>
#include <QClipboard>
#include <QContextMenuEvent>
#include <QFontDialog>
#include <QRegularExpression>
#include <QScrollBar>
#include <QTimer>
#include <QTextCursor>

#include <algorithm>

ExperienceTextWindow::ExperienceTextWindow(QString title, QWidget *parent)
    : QTextEdit(parent) {
    mainWindow = static_cast<MainWindow*>(parent);
    windowFacade = mainWindow->getWindowFacade();
    settings = GeneralSettings::getInstance();
    snapshot = new Snapshot(this);
    windowId = title.simplified().remove(' ') + "Window";
    appendEnabled = false;
    streamEnabled = false;

    buildContextMenu();
    reloadSettings();

    setReadOnly(true);
    setUndoRedoEnabled(false);
    // Never take the keyboard (live 2026-09-14): a click here kept the
    // keyboard until the prompt was clicked again, so Ctrl-C from a
    // later Room highlight went to this panel and copied nothing.
    setFocusPolicy(Qt::NoFocus);
    setLineWrapMode(QTextEdit::NoWrap);
    setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    document()->setDocumentMargin(2.0);

    connect(this, &QTextEdit::copyAvailable, this, [this](bool enabled) {
        copyAct->setEnabled(enabled);
    });
    connect(this, &QTextEdit::selectionChanged, this, [this]() {
        if (textCursor().hasSelection())
            CopySource::note(this, [this]() { copySelected(); });
        else
            CopySource::forget(this);
    });
}

QColor ExperienceTextWindow::getBgColor() {
    return viewport()->palette().color(QPalette::Base);
}

QColor ExperienceTextWindow::getTextColor() {
    return viewport()->palette().color(QPalette::Text);
}

QTextDocument* ExperienceTextWindow::getDocument() {
    return document();
}

QString ExperienceTextWindow::getObjectName() {
    return objectName();
}

QPlainTextEdit* ExperienceTextWindow::getMainWindow() {
    return windowFacade->getGameWindow();
}

void ExperienceTextWindow::setAppend(bool append) {
    appendEnabled = append;
}

bool ExperienceTextWindow::append() {
    return appendEnabled;
}

void ExperienceTextWindow::setStream(bool stream) {
    streamEnabled = stream;
}

bool ExperienceTextWindow::stream() {
    return streamEnabled;
}

void ExperienceTextWindow::reloadSettings() {
    settings = GeneralSettings::getInstance();

    QVariant fontValue = settings->getParameter(windowId + "/font", QVariant());
    if(!fontValue.isNull()) {
        const QFont windowFont = fontValue.value<QFont>();
        setProperty(WINDOW_FONT_ID, windowFont);
        fontAct->setText(windowFont.family() + " " + QString::number(windowFont.pointSize()));
    } else {
        setProperty(WINDOW_FONT_ID, QVariant());
        fontAct->setText(WINDOW_FONT_SET);
    }
    setFont(DockAppearance::font(windowFacade, windowId));

    // Own colors when set, else the shared dock default. Re-run on every
    // dockAppearanceChanged so an Appearance change lands at once (this
    // window used to update only at relaunch — open defect 2026-08-27).
    QPalette windowPalette = palette();
    windowPalette.setColor(QPalette::Text,
                           DockAppearance::textColor(windowFacade, windowId));
    windowPalette.setColor(QPalette::Base,
                           DockAppearance::background(windowFacade, windowId));
    setPalette(windowPalette);
    viewport()->setPalette(windowPalette);
}

void ExperienceTextWindow::buildContextMenu() {
    menu = new ContextMenu(this);

    appearanceAct = new QAction(tr("&Appearance\t"), this);
    menu->addAction(appearanceAct);
    connect(appearanceAct, &QAction::triggered, this, [this]() { changeAppearance(); });

    fontAct = new QAction(tr("&" WINDOW_FONT_SET "\t"), this);
    menu->addAction(fontAct);
    connect(fontAct, &QAction::triggered, this, [this]() { selectFont(); });

    clearFontAct = new QAction(tr("&" WINDOW_FONT_CLEAR "\t"), this);
    menu->addAction(clearFontAct);
    connect(clearFontAct, &QAction::triggered, this, [this]() { clearFont(); });

    DockAppearance::addColorActions(menu, this, windowId, windowFacade,
                                    [this]() { reloadSettings(); });

    menu->addSeparator();

    copyAct = new QAction(tr("&Copy\t"), this);
    copyAct->setEnabled(false);
    menu->addAction(copyAct);
    connect(copyAct, &QAction::triggered, this, [this]() { copySelected(); });

    selectAct = new QAction(tr("&Select all\t"), this);
    menu->addAction(selectAct);
    connect(selectAct, &QAction::triggered, this, &QTextEdit::selectAll);

    menu->addSeparator();

    saveAct = new QAction(tr("&Save as HTML\t"), this);
    menu->addAction(saveAct);
    connect(saveAct, &QAction::triggered, this, [this]() { saveAsHtml(); });

    menu->addSeparator();

    clearAct = new QAction(tr("&Clear\t"), this);
    menu->addAction(clearAct);
    connect(clearAct, &QAction::triggered, this, &QTextEdit::clear);
}

void ExperienceTextWindow::contextMenuEvent(QContextMenuEvent *event) {
    QPoint point = event->globalPos();
    point.rx()--;
    point.ry()--;
    menu->exec(point);
}

// The panel is a two-column table, so a raw copy puts each cell on its
// own line ("Scholarship:" / "78 28% very engaged", live 2026-09-14).
// Re-join a label line with its value line and squeeze the blank runs
// so the clipboard reads like the panel.
void ExperienceTextWindow::copySelected() {
    QTextCursor cursor = textCursor();
    if (!cursor.hasSelection())
        return;
    const QStringList raw = cursor.selection().toPlainText()
        .split(QLatin1Char('\n'));
    QStringList lines;
    for (int index = 0; index < raw.size(); ++index) {
        QString line = raw.at(index).trimmed();
        if (line.endsWith(QLatin1Char(':')) && index + 1 < raw.size()) {
            const QString value = raw.at(index + 1).trimmed();
            if (!value.isEmpty()) {
                line += QLatin1Char(' ') + value;
                ++index;
            }
        }
        if (line.isEmpty() && !lines.isEmpty() && lines.last().isEmpty())
            continue;
        lines << line;
    }
    while (!lines.isEmpty() && lines.first().isEmpty()) lines.removeFirst();
    while (!lines.isEmpty() && lines.last().isEmpty()) lines.removeLast();
    QApplication::clipboard()->setText(lines.join(QLatin1Char('\n')));
    cursor.clearSelection();
    setTextCursor(cursor);
}

void ExperienceTextWindow::saveAsHtml() {
    snapshot->save();
}

void ExperienceTextWindow::changeAppearance() {
    mainWindow->openAppearanceDialog();
}

void ExperienceTextWindow::selectFont() {
    bool ok;
    QFont selectedFont = QFontDialog::getFont(&ok, font(), this);
    if(ok) {
        fontAct->setText(selectedFont.family() + " " + QString::number(selectedFont.pointSize()));
        settings->setParameter(windowId + "/font", selectedFont);
        setProperty(WINDOW_FONT_ID, selectedFont);
        setFont(selectedFont);
    }
}

void ExperienceTextWindow::clearFont() {
    fontAct->setText(WINDOW_FONT_SET);
    settings->setParameter(windowId + "/font", QVariant());
    setProperty(WINDOW_FONT_ID, QVariant());
    setFont(DockAppearance::font(windowFacade, windowId));
}

ExperienceTextWindow::~ExperienceTextWindow() {
    delete appearanceAct;
    delete copyAct;
    delete selectAct;
    delete saveAct;
    delete clearAct;
    delete fontAct;
    delete clearFontAct;
    delete menu;
    delete snapshot;
}

namespace {
const QString gainColor = QStringLiteral("#55b9c9");

QString plainText(QString text) {
    TextUtils::htmlToPlain(text);
    return text.simplified();
}

QString escaped(QString text) {
    TextUtils::plainToHtml(text);
    return text;
}

bool isSummaryLabel(const QString &label) {
    const QString normalized = label.simplified().toLower();
    return normalized == QStringLiteral("rested exp stored")
            || normalized == QStringLiteral("usable this cycle")
            || normalized == QStringLiteral("cycle refreshes")
            || normalized == QStringLiteral("tdp")
            || normalized == QStringLiteral("tdps")
            || normalized == QStringLiteral("favors");
}

QString summaryKey(const QString &label) {
    const QString normalized = label.simplified().toLower();
    if(normalized == QStringLiteral("tdp") || normalized == QStringLiteral("tdps")) {
        return QStringLiteral("tdps");
    }
    return normalized;
}

void addSummaryValues(const QString &text, QMap<QString, QString> &summary) {
    static const QRegularExpression expression(
                QStringLiteral("(Rested EXP Stored|Usable This Cycle|Cycle Refreshes|TDPs?|Favors)\\s*:\\s*(.*?)(?=(?:Rested EXP Stored|Usable This Cycle|Cycle Refreshes|TDPs?|Favors)\\s*:|$)"),
                QRegularExpression::CaseInsensitiveOption);
    QRegularExpressionMatchIterator matches = expression.globalMatch(text);
    while(matches.hasNext()) {
        const QRegularExpressionMatch match = matches.next();
        summary.insert(summaryKey(match.captured(1)), match.captured(2).simplified());
    }
}

// label/value arrive as HTML already (escaped text, plus any highlight
// spans the writer thread added).
QString rowHtmlFromHtml(const QString &labelHtml, const QString &valueHtml,
                        bool gained) {
    const QString style = gained
            ? QStringLiteral(" style=\"color:%1;\"").arg(gainColor)
            : QString();
    return QStringLiteral("<tr%1><td width=\"50%\" align=\"right\" style=\"padding:0 4px 0 0;\">%2:</td>"
                          "<td width=\"50%\" align=\"left\" style=\"padding:0;\">%3</td></tr>")
            .arg(style, labelHtml, valueHtml);
}

QString rowHtml(const QString &label, const QString &value, bool gained) {
    return rowHtmlFromHtml(escaped(label), escaped(value), gained);
}

// Splits a writer-rendered "Label: detail" HTML value at its first colon
// outside a tag, keeping highlight spans intact on both sides: a span
// that straddles the colon is closed before it and reopened after it.
// Before 2026-09-08 the window flattened the value to plain text first,
// which silently threw the user's highlight rules away (user report:
// "format text like I can in the story window").
bool splitRenderedRow(const QString &html, QString &labelHtml,
                      QString &detailHtml) {
    QStringList openSpans;
    int index = 0;
    while(index < html.size()) {
        const QChar ch = html.at(index);
        if(ch == QLatin1Char('<')) {
            const int close = html.indexOf(QLatin1Char('>'), index);
            if(close < 0) break;
            const QString tag = html.mid(index, close - index + 1);
            if(tag.startsWith(QStringLiteral("<span"), Qt::CaseInsensitive))
                openSpans.append(tag);
            else if(tag.startsWith(QStringLiteral("</span"), Qt::CaseInsensitive)
                    && !openSpans.isEmpty())
                openSpans.removeLast();
            index = close + 1;
            continue;
        }
        if(ch == QLatin1Char(':')) {
            labelHtml = html.left(index);
            detailHtml = html.mid(index + 1);
            for(int i = 0; i < openSpans.size(); ++i)
                labelHtml += QStringLiteral("</span>");
            detailHtml.prepend(openSpans.join(QString()));
            labelHtml = labelHtml.trimmed();
            detailHtml = detailHtml.trimmed();
            return true;
        }
        ++index;
    }
    return false;
}

struct SkillGroup {
    QString title;
    QStringList skills;
};

struct SkillRow {
    QString key;
    QString label;
    QString detail;
    QString labelHtml;   // display form, highlights preserved
    QString detailHtml;
    bool gained = false;
    int group = -1;
    int order = -1;
};

const QList<SkillGroup>& skillGroups() {
    static const QList<SkillGroup> groups = {
        { QStringLiteral("ARMOR"), QStringList()
            << QStringLiteral("Shield Usage")
            << QStringLiteral("Light Armor")
            << QStringLiteral("Chain Armor")
            << QStringLiteral("Brigandine")
            << QStringLiteral("Plate Armor")
            << QStringLiteral("Defending")
            << QStringLiteral("Conviction") },
        { QStringLiteral("WEAPON"), QStringList()
            << QStringLiteral("Parry Ability")
            << QStringLiteral("Small Edged")
            << QStringLiteral("Large Edged")
            << QStringLiteral("Twohanded Edged")
            << QStringLiteral("Small Blunt")
            << QStringLiteral("Large Blunt")
            << QStringLiteral("Twohanded Blunt")
            << QStringLiteral("Slings")
            << QStringLiteral("Bow")
            << QStringLiteral("Crossbow")
            << QStringLiteral("Staves")
            << QStringLiteral("Polearms")
            << QStringLiteral("Light Thrown")
            << QStringLiteral("Heavy Thrown")
            << QStringLiteral("Brawling")
            << QStringLiteral("Offhand Weapon")
            << QStringLiteral("Melee Mastery")
            << QStringLiteral("Missile Mastery")
            << QStringLiteral("Expertise") },
        { QStringLiteral("MAGIC"), QStringList()
            << QStringLiteral("Primary Magic")
            << QStringLiteral("Life Magic")
            << QStringLiteral("Elemental Magic")
            << QStringLiteral("Holy Magic")
            << QStringLiteral("Arcane Magic")
            << QStringLiteral("Lunar Magic")
            << QStringLiteral("Inner Magic")
            << QStringLiteral("Inner Fire")
            << QStringLiteral("Attunement")
            << QStringLiteral("Sorcery")
            << QStringLiteral("Arcana")
            << QStringLiteral("Targeted Magic")
            << QStringLiteral("Augmentation")
            << QStringLiteral("Debilitation")
            << QStringLiteral("Utility")
            << QStringLiteral("Warding")
            << QStringLiteral("Summoning")
            << QStringLiteral("Astrology")
            << QStringLiteral("Theurgy") },
        { QStringLiteral("LORE"), QStringList()
            << QStringLiteral("Scholarship")
            << QStringLiteral("Mechanical Lore")
            << QStringLiteral("Forging")
            << QStringLiteral("Outfitting")
            << QStringLiteral("Engineering")
            << QStringLiteral("Alchemy")
            << QStringLiteral("Enchanting")
            << QStringLiteral("Tactics")
            << QStringLiteral("Performance")
            << QStringLiteral("Appraisal")
            << QStringLiteral("Trading")
            << QStringLiteral("Empathy")
            << QStringLiteral("Bardic Lore") },
        { QStringLiteral("SURVIVAL"), QStringList()
            << QStringLiteral("Evasion")
            << QStringLiteral("Athletics")
            << QStringLiteral("Perception")
            << QStringLiteral("Scouting")
            << QStringLiteral("Stealth")
            << QStringLiteral("Locksmithing")
            << QStringLiteral("Thievery")
            << QStringLiteral("First Aid")
            << QStringLiteral("Outdoorsmanship")
            << QStringLiteral("Backstab")
            << QStringLiteral("Skinning")
            << QStringLiteral("Thanatology")
            << QStringLiteral("Instinct") }
    };
    return groups;
}

QString normalizedSkill(QString skill) {
    skill = skill.simplified().toLower();
    // Older feeds used the pre-skill-combine weapon names. Keep them in the
    // modern Crossbow position without changing what the game displays.
    if(skill == QStringLiteral("bows")) return QStringLiteral("bow");
    if(skill == QStringLiteral("crossbows")
            || skill == QStringLiteral("light crossbow")
            || skill == QStringLiteral("heavy crossbow")) {
        return QStringLiteral("crossbow");
    }
    if(skill == QStringLiteral("climbing")) return QStringLiteral("athletics");
    if(skill == QStringLiteral("performing")) return QStringLiteral("performance");
    return skill;
}

void locateSkill(const QString &key, int &groupIndex, int &skillIndex) {
    const QString normalized = normalizedSkill(key);
    const QList<SkillGroup>& groups = skillGroups();
    for(int group = 0; group < groups.size(); ++group) {
        for(int skill = 0; skill < groups.at(group).skills.size(); ++skill) {
            if(normalizedSkill(groups.at(group).skills.at(skill)) == normalized) {
                groupIndex = group;
                skillIndex = skill;
                return;
            }
        }
    }
}

QString groupHeaderHtml(const QString &title) {
    return QStringLiteral(
        "<tr><td colspan=\"2\" align=\"center\" style=\"padding:8px 0 3px 0;\">"
        "<span style=\"font-weight:bold;\">&#9472;&#9472;&#9472;&#9472;&#9472;&#9472;&#9472;&#9472;&#9472;&#9472;&#9472;&#9472;<br>"
        "%1<br>&#9472;&#9472;&#9472;&#9472;&#9472;&#9472;&#9472;&#9472;&#9472;&#9472;&#9472;&#9472;</span>"
        "</td></tr>").arg(escaped(title));
}

QString centeredSummaryHtml(const QStringList &rows) {
    if(rows.isEmpty()) return QString();
    return QStringLiteral(
        "<div style=\"margin-top:10px;\"><table align=\"center\" cellspacing=\"0\" "
        "cellpadding=\"0\" style=\"white-space:nowrap;\">%1</table></div>")
        .arg(rows.join(QString()));
}
}

ExpWindow::ExpWindow(QObject *parent) : QObject(parent) {
    mainWindow = (MainWindow*)parent;
    windowFacade = (WindowFacade*)mainWindow->getWindowFacade();
    // Per-window session data (see roomwindow.cpp) — not the singleton.
    gameDataContainer = mainWindow->getGameDataContainer();

    dock = new QDockWidget(tr(DOCK_TITLE_EXP), mainWindow);
    dock->setObjectName(tr(DOCK_TITLE_EXP));
    dock->setAllowedAreas(Qt::LeftDockWidgetArea | Qt::RightDockWidgetArea | Qt::TopDockWidgetArea);

    window = new ExperienceTextWindow(DOCK_TITLE_EXP, mainWindow);
    window->setObjectName(DOCK_TITLE_EXP);
    dock->setWidget(window);

    writer = new GridWriterThread(mainWindow, window->objectName());

    mainWindow->addDockWidgetMainWindow(Qt::RightDockWidgetArea, dock);

    connect(windowFacade, SIGNAL(updateWindowSettings()), writer, SLOT(updateSettings()));
    connect(windowFacade, &WindowFacade::updateWindowSettings,
            window, &ExperienceTextWindow::reloadSettings);
    connect(windowFacade, &WindowFacade::dockAppearanceChanged,
            window, &ExperienceTextWindow::reloadSettings);
    connect(writer, SIGNAL(writeGrid(GridItems)), this, SLOT(writeExpWindow(GridItems)));

    rebuildTimer = new QTimer(this);
    rebuildTimer->setObjectName(QStringLiteral("exp-coalesce"));
    rebuildTimer->setSingleShot(true);
    rebuildTimer->setInterval(250);
    connect(rebuildTimer, &QTimer::timeout, this, &ExpWindow::renderNow);
}

QDockWidget* ExpWindow::getDockWidget() {
    return dock;
}

void ExpWindow::write(QString name, QString text) {
    writer->addItem(name, text);
    if(!writer->isRunning()) writer->start();
}

void ExpWindow::refresh() {
    // Appearance/style changes flow through the same coalescer; the
    // style is part of the skip comparison, so a pure restyle still
    // renders.
    scheduleRebuild();
}

void ExpWindow::scheduleRebuild() {
    if(!rebuildTimer->isActive()) rebuildTimer->start();
}

void ExpWindow::writeExpWindow(GridItems items) {
    currentItems = items;
    scheduleRebuild();
}

void ExpWindow::renderNow() {
    const GridItems items = currentItems;

    QScrollBar* verticalScrollBar = window->verticalScrollBar();
    const int previousScrollValue = verticalScrollBar->value();
    const int previousScrollMaximum = verticalScrollBar->maximum();
    const bool followBottom = previousScrollMaximum > 0
            && previousScrollValue == previousScrollMaximum;

    QList<SkillRow> skills;
    QMap<QString, QString> summary;

    foreach(QString key, items.keys()) {
        QString renderedValue = items.value(key);
        const bool gained = renderedValue.startsWith(QChar(0xE000));
        if(gained) {
            renderedValue.remove(0, 1);
        }
        const QString value = plainText(renderedValue);
        addSummaryValues(value, summary);

        int colon = value.indexOf(':');
        // Free-to-play accounts get an advert in the rested-experience
        // slot ("[Unlock Rested Experience (and more!) by visiting the
        // SimuCoin Store!]") instead of "Rested EXP Stored: N". It has
        // no colon, so it used to render as a skill named "rexp" whose
        // long value stretched the whole table (Matza, 2026-09-10).
        if(colon < 0 && key.simplified().compare(QStringLiteral("rexp"),
                                                 Qt::CaseInsensitive) == 0) {
            continue;
        }
        QString label = colon >= 0 ? value.left(colon).simplified() : key.simplified();
        QString detail = colon >= 0 ? value.mid(colon + 1).simplified() : value;

        if(isSummaryLabel(label)) {
            const QString normalized = summaryKey(label);
            if(!summary.contains(normalized)) {
                summary.insert(normalized, detail);
            }
        } else if(!detail.isEmpty()) {
            SkillRow row;
            row.key = key;
            row.label = label;
            row.detail = detail;
            if(!splitRenderedRow(renderedValue, row.labelHtml, row.detailHtml)) {
                row.labelHtml = escaped(label);
                row.detailHtml = renderedValue.trimmed();
            }
            row.gained = gained;
            locateSkill(key, row.group, row.order);
            skills.append(row);
        }
    }

    std::sort(skills.begin(), skills.end(), [](const SkillRow &left,
                                                const SkillRow &right) {
        const int leftGroup = left.group < 0 ? skillGroups().size() : left.group;
        const int rightGroup = right.group < 0 ? skillGroups().size() : right.group;
        if(leftGroup != rightGroup) return leftGroup < rightGroup;
        if(left.group >= 0 && left.order != right.order) return left.order < right.order;
        return QString::localeAwareCompare(left.key, right.key) < 0;
    });

    static const QStringList summaryOrder = QStringList()
            << QStringLiteral("rested exp stored")
            << QStringLiteral("usable this cycle")
            << QStringLiteral("cycle refreshes")
            << QStringLiteral("tdps")
            << QStringLiteral("favors");
    static const QMap<QString, QString> summaryLabels = {
        {QStringLiteral("rested exp stored"), QStringLiteral("Rested EXP Stored")},
        {QStringLiteral("usable this cycle"), QStringLiteral("Usable This Cycle")},
        {QStringLiteral("cycle refreshes"), QStringLiteral("Cycle Refreshes")},
        {QStringLiteral("tdps"), QStringLiteral("TDPs")},
        {QStringLiteral("favors"), QStringLiteral("Favors")}
    };

    QStringList summaryRows;
    foreach(const QString &key, summaryOrder) {
        if(summary.contains(key) && !summary.value(key).isEmpty()) {
            summaryRows << rowHtml(summaryLabels.value(key), summary.value(key), false);
        }
    }

    QString html = QStringLiteral("<table width=\"100%\" cellspacing=\"0\" cellpadding=\"0\" style=\"white-space:nowrap;\">");
    int activeGroup = -2;
    for(const SkillRow &skill : skills) {
        if(skill.group != activeGroup) {
            activeGroup = skill.group;
            const QString title = activeGroup >= 0
                    ? skillGroups().at(activeGroup).title
                    : QStringLiteral("OTHER");
            html += groupHeaderHtml(title);
        }
        html += rowHtmlFromHtml(skill.labelHtml, skill.detailHtml, skill.gained);
    }
    html += QStringLiteral("</table>");
    html += centeredSummaryHtml(summaryRows);

    const QString style = windowFacade->getStyle();
    if(html == lastRenderedHtml && style == lastRenderedStyle) {
        // Most exp pulses change nothing the window displays; skipping
        // the identical rebuild avoids a full table re-layout.
        return;
    }
    lastRenderedHtml = html;
    lastRenderedStyle = style;

    window->document()->setDefaultStyleSheet(style);
    window->setHtml(html);

    if(followBottom) {
        verticalScrollBar->setValue(verticalScrollBar->maximum());
    } else {
        verticalScrollBar->setValue(qMin(previousScrollValue, verticalScrollBar->maximum()));
    }
}

ExpWindow::~ExpWindow() {
    delete writer;
}
