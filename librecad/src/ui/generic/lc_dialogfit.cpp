#include "lc_dialogfit.h"

#include <QDialog>
#include <QEvent>
#include <QLayout>
#include <QMessageBox>
#include <QScreen>

bool LC_DialogFit::eventFilter(QObject* object, QEvent* event)
{
    // sent before the window is on the screen, with the contents filled in
    if (event->type() == QEvent::Show && !event->spontaneous()) {
        auto* dialog = qobject_cast<QDialog*>(object);
        QLayout* layout = dialog != nullptr ? dialog->layout() : nullptr;
        if (layout != nullptr && dialog->isWindow() && qobject_cast<QMessageBox*>(dialog) == nullptr
            && layout->sizeConstraint() != QLayout::SetFixedSize) {
            layout->activate();
            const QSize screen = dialog->screen() != nullptr ? dialog->screen()->availableSize() * 9 / 10
                                                             : QSize(QWIDGETSIZE_MAX, QWIDGETSIZE_MAX);
            const QSize needed = layout->totalMinimumSize().boundedTo(screen);
            const bool tooSmall = dialog->width() < needed.width() || dialog->height() < needed.height();
            dialog->setMinimumSize(dialog->minimumSize().expandedTo(needed));
            if (tooSmall)
                dialog->resize(dialog->size().expandedTo(layout->totalSizeHint().boundedTo(screen)));
        }
    }
    return QObject::eventFilter(object, event);
}
