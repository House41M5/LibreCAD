#ifndef LC_DIALOGFIT_H
#define LC_DIALOGFIT_H

#include <QObject>

/**
 * Opens each dialog large enough for its contents, and keeps it from getting smaller (kai fork 2026-12-31).
 * Many .ui files give a dialog a size and a minimum size in pixels, made for a 96 dpi screen. That minimum takes the
 * place of the one the layout works out, so with larger letters (Windows at 150 %) the rows were squeezed over each
 * other: the Pen box of the Circle dialog could not be read.
 */
class LC_DialogFit : public QObject
{
public:
    using QObject::QObject;
    bool eventFilter(QObject* object, QEvent* event) override;
};

#endif
