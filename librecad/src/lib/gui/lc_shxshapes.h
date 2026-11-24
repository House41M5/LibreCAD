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
 * Text fonts too (2026-11-24, user "เดินต่อ กับ linetype": the "GAS" of GAS_LINE was a gap): "shapes 1.x" fonts
 * (shape 0 = the font's header) and "unifont 1.0" (txt.shx, simplex.shx ... of DWG TrueView), letter = shape of
 * its character code, see text().
 * Gotchas: the sub-shape number after code 7 in a unifont file is 2 bytes, high byte first (all 28 unifont files
 * of TrueView 2027 that use it name a shape they have only so; ezdxf 1.4 reads it low byte first). Bigfont files
 * (Asian fonts) are not read.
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

/** a text font's header: letters stand `above` units over the baseline (0: a shapes file, no font) */
struct FontInfo {
    int above = 0;
    int below = 0;
    bool unicode = false;   // unifont: shape number = Unicode code point; else the character's byte
};

/**
 * bytes of an "AutoCAD-86 shapes 1.0/1.1" or "unifont 1.0" file -> codes of each shape (and their names, and the
 * font header); false: not such a file
 */
bool parse(const std::vector<unsigned char>& data, Codes& codes, Names* names = nullptr, FontInfo* font = nullptr);

/** strokes of shape `number` (sub-shapes followed); empty if there is no such shape. end: where the pen stops */
Shape render(const Codes& codes, int number, Point* end = nullptr);

/**
 * strokes of the letters `numbers` (shape numbers) side by side from (0, 0), in font units: each letter starts where
 * the last one left the pen, put back on the baseline (as ezdxf render_text). width: where the pen ends
 */
Shape renderText(const Codes& codes, const std::vector<int>& numbers, double* width = nullptr);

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

/**
 * Strokes of `text` in the text font `fontFile` (.shx; no suffix: .shx), looked up as find() does and cached: the
 * baseline from (0, 0) along +x, capital letters 1 high (the font's "above"). Characters the font has no letter for
 * are left out. nullptr: no such file, or a shapes file (no font header). width: the advance of the whole text.
 * kai fork 2026-11-24 (user: "เดินต่อ กับ linetype" - text in linetypes, GAS_LINE).
 */
const Shape* text(const QString& fontFile, const QString& drawingFile, const QString& text, double* width = nullptr);

} // namespace LC_Shx

#endif
