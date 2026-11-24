/****************************************************************************
**
** This file is part of the LibreCAD project, a 2D CAD program
**
** This file may be distributed and/or modified under the terms of the
** GNU General Public License version 2 as published by the Free Software
** Foundation and appearing in the file gpl-2.0.txt included in the
** packaging of this file.
**
**********************************************************************/

#ifndef LC_DLGLINETYPES_H
#define LC_DLGLINETYPES_H

#include <vector>

#include <QDialog>
#include <QHash>

#include "lc_linetypes.h"
#include "rs.h"
#include "rs_graphic.h"

class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QTableWidget;
class QTreeWidget;
class RS_Pen;

/**
 * Linetype Manager, as AutoCAD's (LINETYPE): the drawing's linetypes with their appearance, Load... from a .lin file,
 * Delete (unused ones), Current (the pen new objects get), Global scale factor ($LTSCALE) and Current object scale.
 * Changes are kept here until OK: then applyToGraphic() and the current* getters.
 * kai fork 2026-11-24, card libredwg-ltype-text-dwg step 19 (user: "จัดการ Line type มีเหมือน autocad").
 * Gotchas: no undo for the table (as LibreCAD keeps no undo for layers either); a linetype in use cannot be deleted
 * (LC_LineTypes::usage counts layers and entities of the drawing and its blocks).
 */
class LC_DlgLineTypes: public QDialog {
    Q_OBJECT
public:
    LC_DlgLineTypes(QWidget* parent, RS_Graphic* graphic, const RS_Pen& current);

    /** loaded / deleted linetypes and $LTSCALE into the drawing; true: the drawing changed */
    bool applyToGraphic();
    RS2::LineType currentLineType() const {
        return curType;
    }
    QString currentLineTypeName() const {
        return curName;
    }
    double currentScale() const;

private slots:
    void load();
    void remove();
    void makeCurrent();
    void updateButtons();

private:
    void fill(const QString& select = QString());
    bool isCurrent(RS2::LineType type, const QString& name) const;

    RS_Graphic* graphic;
    QString drawingFile;
    std::vector<RS_Graphic::DxfLineType> table;
    bool tableChanged = false;
    QHash<QString, int> used;
    RS2::LineType curType;
    QString curName;
    double curScale;

    QLabel* lCurrent;
    QTableWidget* list;
    QPushButton* bLoad;
    QPushButton* bDelete;
    QPushButton* bCurrent;
    QLineEdit* leGlobal;
    QLineEdit* leObject;
};

/** Load or Reload Linetypes: the linetypes of a .lin file (or LibreCAD's own) to choose from */
class LC_DlgLoadLineTypes: public QDialog {
    Q_OBJECT
public:
    LC_DlgLoadLineTypes(QWidget* parent, const RS_Graphic* graphic, const QString& drawingFile);
    std::vector<RS_Graphic::DxfLineType> selected() const;

private slots:
    void chooseFile();
    void sourceChanged(int index);

private:
    void addSource(const QString& path);

    const RS_Graphic* graphic;
    QString drawingFile;
    std::vector<LC_LineTypes::LinEntry> entries;
    QComboBox* cbFile;
    QTreeWidget* tree;
    QLabel* lInfo;
};

#endif
