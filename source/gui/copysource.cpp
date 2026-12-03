#include "copysource.h"

#include <QPointer>

namespace {
QPointer<QWidget> currentWidget;
std::function<void()> currentCopier;
}

void CopySource::note(QWidget* widget, std::function<void()> copier)
{
    currentWidget = widget;
    currentCopier = std::move(copier);
}

void CopySource::forget(QWidget* widget)
{
    if (currentWidget.data() != widget)
        return;
    currentWidget.clear();
    currentCopier = nullptr;
}

bool CopySource::copyCurrent()
{
    if (currentWidget.isNull() || !currentCopier)
        return false;
    currentCopier();
    return true;
}
