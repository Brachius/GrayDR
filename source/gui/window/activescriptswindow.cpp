#include "window/activescriptswindow.h"
#include "copysource.h"

#include <QAbstractTextDocumentLayout>
#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QEvent>
#include <QFontDialog>
#include <QHeaderView>
#include <QPainter>
#include <QStyle>
#include <QStyledItemDelegate>
#include <QTextDocument>
#include <QTreeWidgetItem>

#include "custom/contextmenu.h"
#include "defaultvalues.h"
#include "dockappearance.h"
#include "generalsettings.h"
#include "mainwindow.h"
#include "text/highlight/highlighter.h"
#include "textutils.h"
#include "windowfacade.h"

namespace {
// Row text is HTML (DisplayRole) produced by the Highlighter; the plain
// text sits in UserRole for copy and change detection. QTreeView's stock
// row height does not reliably grow when a narrow dock wraps a long
// detail line, so each stacked row is sized from the available width and
// gets a quiet divider so adjacent scripts remain visually distinct.
class StackedScriptDelegate : public QStyledItemDelegate {
public:
    explicit StackedScriptDelegate(QObject* parent)
        : QStyledItemDelegate(parent) {}

    static int availableWidth(const QStyleOptionViewItem& option) {
        // Layout can ask for hints before the dock has a width; wrapping
        // at that phantom narrow width produced rows several lines
        // taller than their text, painting as huge blank gaps below each
        // script (user report 2026-08-27). Fall back to the view's real
        // width, and the resize relayout below keeps hints honest.
        int available = option.rect.width();
        if(available < 60 && option.widget != nullptr)
            available = option.widget->width() - 24;
        return available;
    }

    // Full row width minus the same 3 px side inset the paint uses; no
    // document margin. The first version's inner margins cost a dozen
    // pixels and wrapped "pouch-appraisal" at its hyphen (user 2026-09-08).
    static void prepare(QTextDocument& document,
                        const QStyleOptionViewItem& option,
                        const QString& html, int width) {
        document.setDefaultFont(option.font);
        document.setDocumentMargin(0.0);
        document.setHtml(html);
        document.setTextWidth(qMax(40, width - 6));
    }

    QSize sizeHint(const QStyleOptionViewItem& option,
                   const QModelIndex& index) const override {
        const int available = availableWidth(option);
        QTextDocument document;
        prepare(document, option, index.data(Qt::DisplayRole).toString(),
                available);
        return QSize(available,
                     qMax(20, static_cast<int>(document.size().height()) + 2));
    }

    void paint(QPainter* painter, const QStyleOptionViewItem& option,
               const QModelIndex& index) const override {
        QStyleOptionViewItem background = option;
        initStyleOption(&background, index);
        background.text.clear();
        QStyle* style = background.widget ? background.widget->style()
                                          : QApplication::style();
        style->drawControl(QStyle::CE_ItemViewItem, &background, painter,
                           background.widget);

        QTextDocument document;
        prepare(document, option, index.data(Qt::DisplayRole).toString(),
                option.rect.width());
        QAbstractTextDocumentLayout::PaintContext context;
        const bool selected = option.state & QStyle::State_Selected;
        context.palette.setColor(QPalette::Text, option.palette.color(
            selected ? QPalette::HighlightedText : QPalette::Text));
        painter->save();
        painter->translate(option.rect.left() + 3, option.rect.top() + 1);
        painter->setClipRect(QRect(0, 0, option.rect.width() - 3,
                                   option.rect.height() - 1));
        document.documentLayout()->draw(painter, context);
        painter->restore();

        QColor divider = option.palette.color(QPalette::Mid);
        divider.setAlpha(90);
        painter->save();
        painter->setPen(divider);
        painter->drawLine(option.rect.bottomLeft(), option.rect.bottomRight());
        painter->restore();
    }
};
}

ActiveScriptsWindow::ActiveScriptsWindow(MainWindow* parent)
    : QObject(parent) {
    facade = parent->getWindowFacade();
    // Same rules as the text windows; the timer bar hookup needs the
    // main window as parent exactly like the writer threads' instances.
    highlighter = new Highlighter(parent);

    tree = new QTreeWidget(parent);
    tree->setObjectName(QStringLiteral("activeScriptsTree"));
    tree->setColumnCount(1);
    tree->setHeaderHidden(true);
    // Status is stacked below each script/module name. This trades abundant
    // vertical space for width and removes the empty top-level tree gutter.
    tree->setRootIsDecorated(false);
    tree->setIndentation(12);
    tree->setWordWrap(true);
    tree->setTextElideMode(Qt::ElideNone);
    tree->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    tree->setItemDelegate(new StackedScriptDelegate(tree));
    tree->setSelectionMode(QAbstractItemView::ExtendedSelection);
    // Never take the keyboard (live 2026-09-14): with focus here Qt's own
    // Ctrl-C copied the current row's DISPLAY text (HTML with <br>) and
    // only that row; through the prompt the copy is copySelected().
    tree->setFocusPolicy(Qt::NoFocus);
    // Copyable row text without implying any kill semantics.
    tree->setEditTriggers(QAbstractItemView::NoEditTriggers);
    tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);

    buildContextMenu(parent);

    // Startup theming happens at CREATION for every dock (the facade's
    // signals only fire on appearance changes) — skipping this left the
    // tree stock white on launch (live-caught 2026-08-23).
    reloadAppearance();
    connect(facade, &WindowFacade::dockAppearanceChanged,
            this, &ActiveScriptsWindow::reloadAppearance);
    connect(facade, &WindowFacade::updateWindowSettings,
            this, &ActiveScriptsWindow::reloadHighlights);

    tree->viewport()->installEventFilter(this);
    connect(tree, &QTreeWidget::itemSelectionChanged, this, [this]() {
        if (!tree->selectedItems().isEmpty())
            CopySource::note(tree, [this]() { copySelected(); });
        else
            CopySource::forget(tree);
    });

    dock = new QDockWidget(tr("Active Scripts"), parent);
    dock->setObjectName(QStringLiteral("DockActiveScripts"));
    dock->setWidget(tree);
    // Registration is what makes a dock real: it docks the widget (or
    // restores its saved position) and adds the Options->Window toggle.
    // Without it the dock rendered as a dead child widget pinned at 0,0
    // (live-caught 2026-08-23).
    parent->addDockWidgetMainWindow(Qt::RightDockWidgetArea, dock);

    setRows({});
}

QDockWidget* ActiveScriptsWindow::getDockWidget() {
    return dock;
}

bool ActiveScriptsWindow::eventFilter(QObject* watched, QEvent* event) {
    if(watched == tree->viewport() && event->type() == QEvent::Resize)
        tree->doItemsLayout();
    return QObject::eventFilter(watched, event);
}

void ActiveScriptsWindow::reloadAppearance() {
    GeneralSettings* settings = GeneralSettings::getInstance();
    const QVariant storedFont =
        settings->getParameter(windowId + QStringLiteral("/font"), QVariant());
    if (storedFont.isNull()) {
        tree->setProperty(WINDOW_FONT_ID, QVariant());
        fontAct->setText(WINDOW_FONT_SET);
    } else {
        const QFont font = storedFont.value<QFont>();
        tree->setProperty(WINDOW_FONT_ID, font);
        fontAct->setText(font.family() + " "
                         + QString::number(font.pointSize()));
    }
    tree->setFont(DockAppearance::font(facade, windowId));

    // The column header is its own sub-widget with its own palette;
    // Button/Window drive its fill, not Base (live catch 2026-08-23).
    const QColor background = DockAppearance::background(facade, windowId);
    const QColor fontColor = DockAppearance::textColor(facade, windowId);
    QPalette themed = tree->palette();
    themed.setColor(QPalette::Base, background);
    themed.setColor(QPalette::Text, fontColor);
    themed.setColor(QPalette::Button, background);
    themed.setColor(QPalette::ButtonText, fontColor);
    themed.setColor(QPalette::Window, background);
    themed.setColor(QPalette::WindowText, fontColor);
    tree->setPalette(themed);
    tree->viewport()->setPalette(themed);
    tree->header()->setPalette(themed);
    tree->doItemsLayout();
}

void ActiveScriptsWindow::reloadHighlights() {
    highlighter->reloadSettings();
    for (QTreeWidgetItem* item : flatItems) {
        item->setText(0, rowHtml(item->data(0, Qt::UserRole).toString()));
    }
    tree->doItemsLayout();
}

// The standard dock context menu (user rule 2026-08-23: every dockable
// window carries the full window kit). Same shape as GenericWindow's:
// Appearance, per-window font/colors, copy. The log-oriented entries
// (Save as HTML, Clear) are meaningless for a live status tree.
void ActiveScriptsWindow::buildContextMenu(MainWindow* mainWindow) {
    ContextMenu* menu = new ContextMenu(tree);

    QAction* appearanceAct = new QAction(tr("&Appearance\t"), this);
    menu->addAction(appearanceAct);
    connect(appearanceAct, &QAction::triggered,
            mainWindow, &MainWindow::openAppearanceDialog);

    fontAct = new QAction(tr("&" WINDOW_FONT_SET "\t"), this);
    menu->addAction(fontAct);
    connect(fontAct, &QAction::triggered,
            this, &ActiveScriptsWindow::selectFont);

    QAction* clearFontAct = new QAction(tr("&" WINDOW_FONT_CLEAR "\t"), this);
    menu->addAction(clearFontAct);
    connect(clearFontAct, &QAction::triggered,
            this, &ActiveScriptsWindow::clearFont);

    DockAppearance::addColorActions(menu, tree, windowId, facade,
                                    [this]() { reloadAppearance(); });

    menu->addSeparator();

    QAction* copyAct = new QAction(tr("&Copy\t"), this);
    menu->addAction(copyAct);
    connect(copyAct, &QAction::triggered,
            this, &ActiveScriptsWindow::copySelected);

    tree->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(tree, &QTreeWidget::customContextMenuRequested, this,
            [this, menu](const QPoint& position) {
        menu->exec(tree->viewport()->mapToGlobal(position));
    });
}

void ActiveScriptsWindow::selectFont() {
    bool ok = false;
    QFont font = QFontDialog::getFont(&ok, tree->font(), tree);
    if (!ok) return;
    GeneralSettings::getInstance()->setParameter(
        windowId + QStringLiteral("/font"), font);
    reloadAppearance();
}

void ActiveScriptsWindow::clearFont() {
    GeneralSettings::getInstance()->setParameter(
        windowId + QStringLiteral("/font"), QVariant());
    reloadAppearance();
}

void ActiveScriptsWindow::copySelected() {
    QStringList lines;
    const QList<QTreeWidgetItem*> selected = tree->selectedItems();
    for (QTreeWidgetItem* item : selected) {
        lines.append(item->data(0, Qt::UserRole).toString());
    }
    if (!lines.isEmpty())
        QApplication::clipboard()->setText(
            lines.join(QStringLiteral("\n")));
}

QString ActiveScriptsWindow::rowPlainText(const ActiveScriptRow& row) const {
    QStringList lines;
    lines.append(row.label);
    QStringList status;
    if (!row.state.isEmpty()) status.append(row.state);
    if (!row.elapsed.isEmpty()) status.append(row.elapsed);
    if (!status.isEmpty()) lines.append(status.join(QStringLiteral("  ·  ")));
    if (!row.detail.isEmpty()) lines.append(row.detail);
    return lines.join('\n');
}

// One highlighter pass per line, so "entire row" rules color that line of
// the block (name, status, or detail), not the whole block.
QString ActiveScriptsWindow::rowHtml(const QString& plainText) const {
    QStringList rendered;
    const QStringList lines = plainText.split('\n');
    for (QString line : lines) {
        TextUtils::plainToHtml(line);
        QString html = highlighter->highlight(line);
        // Display-only: a non-breaking hyphen keeps names such as
        // "pouch-appraisal" whole, so a long line wraps at a space.
        html.replace(QLatin1Char('-'), QChar(0x2011));
        rendered.append(html);
    }
    return rendered.join(QStringLiteral("<br>"));
}

void ActiveScriptsWindow::setRows(const QList<ActiveScriptRow>& rows) {
    QStringList shape;
    shape.reserve(rows.size());
    for (const ActiveScriptRow& row : rows) {
        shape.append(QString::number(row.depth) + QLatin1Char(':')
                     + row.label);
    }
    if (!rows.isEmpty() && shape == lastShape
            && flatItems.size() == rows.size()) {
        // Same scripts, same hierarchy: only clocks/status text moved.
        // Touch item text in place; no teardown, no re-expand, and no
        // highlighter pass for a row whose text did not change.
        for (int index = 0; index < rows.size(); ++index) {
            const QString text = rowPlainText(rows.at(index));
            QTreeWidgetItem* item = flatItems.at(index);
            if (item->data(0, Qt::UserRole).toString() == text) continue;
            item->setData(0, Qt::UserRole, text);
            item->setText(0, rowHtml(text));
        }
        return;
    }

    lastShape = shape;
    flatItems.clear();
    tree->clear();
    if (rows.isEmpty()) {
        const QString text = tr("No GrayDR scripts running");
        QTreeWidgetItem* empty = new QTreeWidgetItem({ text });
        empty->setData(0, Qt::UserRole, text);
        empty->setFlags(Qt::NoItemFlags);
        tree->addTopLevelItem(empty);
        lastShape.clear();
        return;
    }
    // Rows arrive depth-annotated in tree order; parents precede their
    // children, so a simple ancestry stack rebuilds the hierarchy.
    QList<QTreeWidgetItem*> ancestry;
    for (const ActiveScriptRow& row : rows) {
        const QString text = rowPlainText(row);
        QTreeWidgetItem* item = new QTreeWidgetItem({ rowHtml(text) });
        item->setData(0, Qt::UserRole, text);
        flatItems.append(item);
        // Waiting/cooldown/disabled/failed remain explicit status text; no
        // state is communicated by color alone.
        while (ancestry.size() > row.depth) ancestry.removeLast();
        if (row.depth == 0 || ancestry.isEmpty()) {
            tree->addTopLevelItem(item);
            ancestry = { item };
        } else {
            ancestry.last()->addChild(item);
            ancestry.append(item);
        }
    }
    tree->expandAll();
}
