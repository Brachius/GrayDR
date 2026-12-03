#include "keyboardfilter.h"
#include "commandline.h"

#include <QApplication>
#include <QWidget>

KeyboardFilter::KeyboardFilter(QObject *parent) : QObject(parent) {
    Q_UNUSED(parent)
}

void KeyboardFilter::reloadSettings() {
}

bool KeyboardFilter::eventFilter(QObject *object, QEvent *event) {
    commandLine = (CommandLine*)object;

    if (event->type() == QEvent::KeyPress) {
        QKeyEvent *keyEvent = (QKeyEvent*)event;
        Qt::KeyboardModifiers modifiers = keyEvent->modifiers() & ~Qt::KeypadModifier;
        if (modifiers == Qt::ControlModifier && keyEvent->matches(QKeySequence::Copy)) {
            commandLine->doCopy();
            return true;
        }
        if (modifiers == Qt::NoModifier) {
            switch(keyEvent->key()) {
                case Qt::Key_Up:
                    commandLine->historyBack();
                    return true;
                case Qt::Key_Down:
                    commandLine->historyForward();
                    return true;
                case Qt::Key_Escape:
                    commandLine->clear();
                    commandLine->historyCounter = -1;
                    return true;
                case Qt::Key_Tab:
                    commandLine->completeCommand();
                    return true;
                case Qt::Key_End:
                case Qt::Key_Home:
                case Qt::Key_PageUp:
                case Qt::Key_PageDown:
                    commandLine->windowControl(keyEvent->key());
                    return true;
                default:
                    break;
            }
        }
        return false;
    }

    /* workaround to give back focus to
     * command line from alt -> menu */
    if (event->type() == QEvent::FocusOut) {
        QWidget* focusWidget = QApplication::focusWidget();
        // Other editable controls in the isolated engine dock are legitimate
        // focus targets. Only reclaim focus when Qt has not moved it to
        // another widget in this GrayDR window.
        if(focusWidget != nullptr && focusWidget != commandLine
                && focusWidget->window() == commandLine->window()) {
            return false;
        }
        commandLine->setFocus();
        return true;
    }

    return false;
}

KeyboardFilter::~KeyboardFilter() {
}
