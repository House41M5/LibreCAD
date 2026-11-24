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

#ifndef LC_SHXSHAPES_H
#define LC_SHXSHAPES_H

#include <map>
#include <string>
#include <vector>

class QString;

/**
 * Shapes of AutoCAD shape files (.shx "AutoCAD-86 shapes 1.0/1.1", e.g. ltypeshp.shx) for the shape elements of
 * complex linetypes (ZIGZAG, BATTING, TRACKS ...).
 * kai fork 2026-11-24, plans-win card libredwg-ltype-text-dwg (user: drawing 20.dwg opened with "Open DWG...",
 * "Line type: ZIGZAG ไม่มี"): a shape element was drawn as its gap, so a ZIGZAG wire showed as a row of dots.
 *
 * The file is looked up by the font of the element's STYLE (DXF 340 -> STYLE 3) in: the drawing's folder,
 * LibreCAD's "fonts" folders, then the Fonts folders of installed Autodesk products (DWG TrueView). LibreCAD ships
 * no .shx (Autodesk's may not be redistributed). No file, not a shapes file or no such shape: the element stays a
 * gap, as before.
 * Codes are read and drawn as ezdxf.fonts.shapefile does (the reference this was checked against), except arcs:
 * an arc here always starts at the pen and ends where its own direction takes it (AutoCAD's shape reference).
 * Gotchas: unifont / bigfont files (text fonts) are not shapes files - only "shapes 1.x" is read.
 */
namespace LC_Shx {

struct Point {
    double x = 0.;
    double y = 0.;
};
/** one pen-down run of a shape, in shape units (vector length 1) */
using Stroke = std::vector<Point>;
using Shape = std::vector<Stroke>;
/** shape number -> its codes, arguments decoded (signed where the format is signed) */
using Codes = std::map<int, std::vector<int>>;

/** shape name (upper case, as a .lin file names it: ZIG) -> its number */
using Names = std::map<std::string, int>;

/** bytes of an "AutoCAD-86 shapes 1.0/1.1" file -> codes of each shape (and their names); false: not such a file */
bool parse(const std::vector<unsigned char>& data, Codes& codes, Names* names = nullptr);

/** strokes of shape `number` (sub-shapes followed); empty if there is no such shape */
Shape render(const Codes& codes, int number);

/**
 * Strokes of shape `number` of the shape file `fontFile` (e.g. "ltypeshp.shx" from the STYLE table), looked up as
 * above and cached (a miss too). drawingFile: the open drawing, its folder is searched first. nullptr: not found.
 */
const Shape* find(const QString& fontFile, const QString& drawingFile, int number);

/**
 * Number of the shape called `name` in `fontFile` (a .lin file names shapes: [ZIG,ltypeshp.shx]), looked up as find()
 * does; fontFile may be a full path (the .lin file's folder). 0: no such file or shape.
 * kai fork 2026-11-24 (user: "จัดการ Line type มีเหมือน autocad" - Load from a .lin file).
 */
int shapeNumber(const QString& fontFile, const QString& drawingFile, const QString& name);

} // namespace LC_Shx

#endif
