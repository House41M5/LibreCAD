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

#ifndef LC_LINETYPES_H
#define LC_LINETYPES_H

#include <vector>

#include <QHash>
#include <QIcon>
#include <QString>
#include <QStringList>

#include "lc_shxshapes.h"
#include "rs_graphic.h"

class QColor;
class QSize;

/**
 * The drawing's linetypes managed as AutoCAD does (Linetype Manager, Load from a .lin file, Delete, Current).
 * kai fork 2026-11-24, plans-win card libredwg-ltype-text-dwg step 19 (user: "จัดการ Line type มีเหมือน autocad"):
 * before, a drawing's own linetypes (ZIGZAG, HIDDEN ... read from its file) could not be chosen for a new line, and
 * none could be added - the Line type lists held LibreCAD's built-in screen patterns only.
 *
 * The table is RS_Graphic::getDxfLineTypes(): what is in it is drawn in drawing units x $LTSCALE x the entity's
 * scale and written to DXF as it is. .lin files: AutoCAD's format ("*NAME,description" then "A,dash,gap,..." with
 * [SHAPE,file.shx,S=,R=,A=,X=,Y=] and ["TEXT",STYLE,S=,R=,U=,X=,Y=] elements), read the way ezdxf's
 * tools/complex_ltype.py compiles them, but U= sets the upright flag (74 bit 8, ezdxf takes it as R=). LibreCAD
 * ships no .lin: the files found are the drawing's folder, LibreCAD's "linetypes" folders and installed Autodesk
 * products (DWG TrueView: dwgviewr.lin, dwgviewriso.lin), plus LibreCAD's own set (RS_FilterDXFRW::builtInLineTypes).
 * Gotchas: a shape element needs its .shx to be found (as in AutoCAD, the linetype is refused without it). Text
 * elements are drawn since 2026-11-24 (user "เดินต่อ กับ linetype", elementStrokes), upright (U=) ones the same
 * evening (RS_GraphicView::drawComplexLineType).
 */
namespace LC_LineTypes {

/** one linetype of a .lin file; problem not empty: it cannot be loaded (why) */
struct LinEntry {
    RS_Graphic::DxfLineType lineType;
    QString problem;
};

/**
 * Linetypes of .lin file text. linDir: the file's folder (shape files are looked for there first);
 * drawingFile: the open drawing (its folder next); graphic: text styles of its linetypes are reused by name.
 */
std::vector<LinEntry> parseLin(const QString& text, const QString& linDir, const QString& drawingFile,
                               const RS_Graphic* graphic);
/** the same from a file; empty (and *error set) if it cannot be read */
std::vector<LinEntry> readLin(const QString& path, const QString& drawingFile, const RS_Graphic* graphic,
                              QString* error = nullptr);

/** .lin files on this machine, the drawing's folder first */
QStringList findLinFiles(const QString& drawingFile);

/** upper-case linetype name -> layers and entities (blocks included) saved with it; ByLayer/ByBlock not counted */
QHash<QString, int> usage(RS_Graphic* graphic);

/** the linetype drawn as a short sample (dashes, dots, shapes, text) for lists; cached */
QIcon icon(const RS_Graphic::DxfLineType& lt, const QString& drawingFile, const QSize& size, const QColor& color);

/**
 * Strokes of the shape or the text of a complex linetype element (DXF 74 flag 4 / 2), in drawing units for linetype
 * scale 1, from the point the element hangs at, before its turn (the caller moves it by X=/Y= and turns it by R=:
 * RS_GraphicView::drawComplexLineType, icon): a shape x its S=; a text from its baseline-left point, capital letters
 * S= high (x the style's height when that is fixed - AutoCAD), the style's width factor and oblique angle applied.
 * Text font: the style's .shx (LC_Shx::text - txt.shx, simplex.shx ... of DWG TrueView), else LibreCAD's font of
 * the same name (arial.ttf -> "arial"), else LibreCAD's "standard" (AutoCAD draws TrueType fonts as they are).
 * nullptr: no such shape / nothing to draw. Cached.
 * kai fork 2026-11-24, plans-win card libredwg-ltype-text-dwg step 20 (user: "เดินต่อ กับ linetype").
 */
const LC_Shx::Shape* elementStrokes(const RS_Graphic::DxfLineTypeElement& el, const QString& drawingFile);

} // namespace LC_LineTypes

#endif
