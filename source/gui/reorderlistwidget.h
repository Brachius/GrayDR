#ifndef REORDERLISTWIDGET_H
#define REORDERLISTWIDGET_H

#include <QListWidget>
#include <QMouseEvent>

// A list whose rows are reordered by holding the left button and moving
// over the neighbours: the held row follows the pointer. It does not use
// Windows drag-and-drop at all (Brachius 2026-10-04: in the Organize fields
// dialog a drag started, was cancelled at once by something else in the
// program, and nothing moved). Clicks, check boxes and Ctrl/Shift
// selection work as in any list.
class ReorderListWidget : public QListWidget {
public:
    explicit ReorderListWidget(QWidget* parent = nullptr)
        : QListWidget(parent) {
        setDragEnabled(false);
        setDragDropMode(QAbstractItemView::NoDragDrop);
    }

protected:
    void mousePressEvent(QMouseEvent* event) override {
        heldRow_ = -1;
        if (event->button() == Qt::LeftButton
                && event->modifiers() == Qt::NoModifier) {
            if (QListWidgetItem* item = itemAt(event->pos()))
                heldRow_ = row(item);
        }
        QListWidget::mousePressEvent(event);
    }

    void mouseMoveEvent(QMouseEvent* event) override {
        if (heldRow_ < 0 || !(event->buttons() & Qt::LeftButton)) {
            QListWidget::mouseMoveEvent(event);
            return;
        }
        // No base call while a row is held: the base would rubber-band
        // select the rows the pointer crosses.
        QListWidgetItem* under = itemAt(event->pos());
        if (!under) return;
        const int target = row(under);
        if (target == heldRow_) return;
        QListWidgetItem* moving = takeItem(heldRow_);
        insertItem(target, moving);
        setCurrentRow(target);
        heldRow_ = target;
    }

    void mouseReleaseEvent(QMouseEvent* event) override {
        heldRow_ = -1;
        QListWidget::mouseReleaseEvent(event);
    }

private:
    int heldRow_ = -1;
};

#endif // REORDERLISTWIDGET_H
