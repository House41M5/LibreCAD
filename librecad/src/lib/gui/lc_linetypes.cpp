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

// The drawing's linetypes managed as AutoCAD does - see lc_linetypes.h.

#include <algorithm>
#include <cmath>

#include <QColor>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFont>
#include <QPainter>
#include <QPixmap>
#include <QPolygonF>
#include <QSet>
#include <QSize>

#include "lc_linetypes.h"
#include "lc_shxshapes.h"
#include "rs_arc.h"
#include "rs_block.h"
#include "rs_blocklist.h"
#include "rs_entity.h"
#include "rs_entitycontainer.h"
#include "rs_filterdxfrw.h"
#include "rs_font.h"
#include "rs_fontlist.h"
#include "rs_layer.h"
#include "rs_layerlist.h"
#include "rs_line.h"
#include "rs_system.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

namespace {

QString tr(const char* text)
{
    return QCoreApplication::translate("LC_LineTypes", text);
}

/** splits at the commas outside [ ] and " " */
QStringList splitTop(const QString& s)
{
    QStringList out;
    QString cur;
    int depth = 0;
    bool quoted = false;
    for (const QChar c: s) {
        if (c == '"') {
            quoted = !quoted;
        } else if (!quoted && c == '[') {
            ++depth;
        } else if (!quoted && c == ']') {
            --depth;
        } else if (!quoted && depth == 0 && c == ',') {
            out << cur.trimmed();
            cur.clear();
            continue;
        }
        cur += c;
    }
    out << cur.trimmed();
    return out;
}

/** "180", "180d", "3.14r", "200g" -> degrees */
bool angleDegrees(QString v, double& deg)
{
    v = v.trimmed().toLower();
    double factor = 1.;
    if (v.endsWith('r')) {
        factor = 180. / M_PI;
        v.chop(1);
    } else if (v.endsWith('g')) {
        factor = 0.9;
        v.chop(1);
    } else if (v.endsWith('d')) {
        v.chop(1);
    }
    bool ok = false;
    deg = v.toDouble(&ok) * factor;
    return ok;
}

/**
 * [ZIG,ltypeshp.shx,x=-.2,s=.2] or ["GAS",STANDARD,S=.1,U=0.0,X=-0.1,Y=-.05] -> el.
 * Empty: fine; else what is wrong with it.
 */
QString parseElement(const QString& token, const QString& linDir, const QString& drawingFile,
                     const RS_Graphic* graphic, RS_Graphic::DxfLineTypeElement& el)
{
    QString inner = token.trimmed();
    if (!inner.startsWith('[') || !inner.endsWith(']'))
        return tr("bad element %1").arg(token);
    inner = inner.mid(1, inner.size() - 2);
    const QStringList parts = splitTop(inner);
    if (parts.size() < 2 || parts[0].isEmpty() || parts[1].isEmpty())
        return tr("bad element %1").arg(token);
    for (int i = 2; i < parts.size(); ++i) {
        const int eq = parts[i].indexOf('=');
        if (eq < 1)
            return tr("bad element %1").arg(token);
        const QString key = parts[i].left(eq).trimmed().toLower();
        const QString value = parts[i].mid(eq + 1);
        bool ok = false;
        double v = 0.;
        if (key == "r" || key == "u" || key == "a")
            ok = angleDegrees(value, v);
        else
            v = value.trimmed().toDouble(&ok);
        if (!ok)
            return tr("bad value %1").arg(parts[i]);
        if (key == "s") {
            el.scale = v;
        } else if (key == "r") {
            el.rotation = v;
        } else if (key == "u") {    // upright: 74 bit 8 (ODA setShapeIsUprightAt; ezdxf 1.4 compiles U as R)
            el.rotation = v;
            el.flags |= 8;
        } else if (key == "a") {
            el.rotation = v;
            el.flags |= 1;
        } else if (key == "x") {
            el.x = v;
        } else if (key == "y") {
            el.y = v;
        } else {
            return tr("unknown %1").arg(parts[i]);
        }
    }

    const QString first = parts[0];
    if (first.startsWith('"')) {
        // text with a text style of the drawing: the style a linetype of the drawing already uses, else txt
        el.flags |= 2;
        el.shape = 0;
        el.text = first.mid(1, first.size() - (first.endsWith('"') && first.size() > 1 ? 2 : 1));
        el.styleName = parts[1];
        el.styleFont = "txt";
        if (graphic != nullptr) {
            for (const RS_Graphic::DxfLineType& lt: graphic->getDxfLineTypes()) {
                for (const RS_Graphic::DxfLineTypeElement& other: lt.elements) {
                    if ((other.flags & 2) && !other.styleFont.isEmpty()
                            && other.styleName.compare(el.styleName, Qt::CaseInsensitive) == 0) {
                        el.styleName = other.styleName;
                        el.styleFont = other.styleFont;
                        el.styleBigFont = other.styleBigFont;
                        el.styleFlags = other.styleFlags;
                        el.styleHeight = other.styleHeight;
                        el.styleWidth = other.styleWidth;
                        el.styleOblique = other.styleOblique;
                        return {};
                    }
                }
            }
        }
        return {};
    }

    // a shape of a shapes file: the .lin file's folder first, then where LC_Shx::find looks
    const QString file = parts[1];
    QString local = QDir(linDir).filePath(file);
    if (QFileInfo(local).suffix().isEmpty())
        local += ".shx";
    const QString lookup = !linDir.isEmpty() && QFileInfo::exists(local) ? local : file;
    el.flags |= 4;
    el.shape = LC_Shx::shapeNumber(lookup, drawingFile, first);
    el.styleName.clear();          // a shapes file's STYLE has no name, as AutoCAD writes it
    el.styleFont = QFileInfo(file).fileName();
    el.styleFlags = 1;
    if (el.shape == 0)
        return tr("shape %1 not found in %2").arg(first, file);
    return {};
}

} // namespace

std::vector<LC_LineTypes::LinEntry> LC_LineTypes::parseLin(const QString& text, const QString& linDir,
                                                           const QString& drawingFile, const RS_Graphic* graphic)
{
    std::vector<LinEntry> out;
    bool pending = false;       // a "*NAME" line waits for its definition
    QString all = text;
    all.replace("\r\n", "\n");
    for (const QString& line: all.split('\n')) {
        const QString l = line.trimmed();
        if (l.isEmpty() || l.startsWith(';'))
            continue;
        if (l.startsWith('*')) {
            LinEntry e;
            const int comma = l.indexOf(',');
            e.lineType.name = (comma < 0 ? l.mid(1) : l.mid(1, comma - 1)).trimmed();
            e.lineType.description = comma < 0 ? QString() : l.mid(comma + 1).trimmed();
            e.problem = e.lineType.name.isEmpty() ? tr("no name") : tr("no definition line");
            out.push_back(e);
            pending = true;
            continue;
        }
        if (!pending)
            continue;
        pending = false;
        LinEntry& e = out.back();
        if (e.lineType.name.isEmpty())
            continue;
        QStringList tokens = splitTop(l);
        if (!tokens.isEmpty() && tokens.first().compare("A", Qt::CaseInsensitive) == 0)
            tokens.removeFirst();
        RS_Graphic::DxfLineType& lt = e.lineType;
        std::vector<RS_Graphic::DxfLineTypeElement> elements;
        QString problem;
        for (const QString& t: tokens) {
            if (t.isEmpty())
                continue;
            if (t.startsWith('[')) {
                if (lt.pattern.empty()) {
                    problem = tr("an element before the first dash");
                    break;
                }
                RS_Graphic::DxfLineTypeElement el;
                problem = parseElement(t, linDir, drawingFile, graphic, el);
                if (!problem.isEmpty())
                    break;
                elements.resize(lt.pattern.size());
                elements.back() = el;     // drawn at the end of the dash or gap before it
            } else {
                bool ok = false;
                const double v = t.toDouble(&ok);
                if (!ok) {
                    problem = tr("bad value %1").arg(t);
                    break;
                }
                lt.pattern.push_back(v);
            }
        }
        if (problem.isEmpty() && !elements.empty()) {
            elements.resize(lt.pattern.size());
            lt.elements = elements;
        }
        e.problem = problem;
    }
    return out;
}

std::vector<LC_LineTypes::LinEntry> LC_LineTypes::readLin(const QString& path, const QString& drawingFile,
                                                          const RS_Graphic* graphic, QString* error)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        if (error != nullptr)
            *error = f.errorString();
        return {};
    }
    const QByteArray bytes = f.read(8 << 20);
    QString text = QString::fromUtf8(bytes);
    if (text.contains(QChar(0xFFFD)))   // not UTF-8: the ANSI code page AutoCAD writes .lin files in
        text = QString::fromLocal8Bit(bytes);
    return parseLin(text, QFileInfo(path).absolutePath(), drawingFile, graphic);
}

QStringList LC_LineTypes::findLinFiles(const QString& drawingFile)
{
    QStringList dirs;
    if (!drawingFile.isEmpty())
        dirs << QFileInfo(drawingFile).absolutePath();
    dirs << RS_SYSTEM->getDirectoryList("linetypes");
#ifdef Q_OS_WIN
    // AutoCAD keeps acad.lin / acadiso.lin, DWG TrueView dwgviewr.lin / dwgviewriso.lin in a Support folder
    for (const char* env: {"ProgramW6432", "ProgramFiles"}) {
        const QString base = qEnvironmentVariable(env);
        if (base.isEmpty())
            continue;
        QDir autodesk(QDir::fromNativeSeparators(base) + "/Autodesk");
        const QStringList products = autodesk.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name | QDir::Reversed);
        for (const QString& product: products) {
            dirs << autodesk.filePath(product + "/Support");
            QDir cache(autodesk.filePath(product + "/UserDataCache"));
            for (const QString& language: cache.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name))
                dirs << cache.filePath(language + "/Support");
        }
    }
#endif
    QStringList files;
    QSet<QString> seen;
    for (const QString& dir: dirs) {
        QDir d(dir);
        for (const QString& name: d.entryList({"*.lin"}, QDir::Files | QDir::Readable, QDir::Name)) {
            const QString path = d.absoluteFilePath(name);
            const QString key = QFileInfo(path).canonicalFilePath().toLower();
            if (seen.contains(key))
                continue;
            seen.insert(key);
            files << QDir::toNativeSeparators(path);
        }
    }
    return files;
}

QHash<QString, int> LC_LineTypes::usage(RS_Graphic* graphic)
{
    QHash<QString, int> used;
    if (graphic == nullptr)
        return used;
    auto add = [&used](const RS_Pen& pen) {
        const RS2::LineType t = pen.getLineType();
        if (t == RS2::LineByLayer || t == RS2::LineByBlock || t == RS2::LineTypeUnchanged)
            return;
        QString name = pen.getLineTypeName();      // else the name it is saved under (DASHED for Dash)
        if (name.isEmpty())
            name = RS_FilterDXFRW::lineTypeToName(t);
        ++used[name.toUpper()];
    };
    auto addAll = [&add](RS_EntityContainer* container) {
        for (RS_Entity* e: *container) {
            if (e != nullptr && !e->isUndone())
                add(e->getPen(false));
        }
    };
    RS_LayerList* layers = graphic->getLayerList();
    for (unsigned i = 0; layers != nullptr && i < layers->count(); ++i)
        add(layers->at(i)->getPen());
    addAll(graphic);
    RS_BlockList* blocks = graphic->getBlockList();
    for (int i = 0; blocks != nullptr && i < blocks->count(); ++i)
        addAll(blocks->at(i));
    return used;
}

namespace {

/** strokes of the lines and arcs of a LibreCAD letter (polylines, letters it includes), font units */
void letterStrokes(const RS_EntityContainer* container, LC_Shx::Shape& out)
{
    for (const RS_Entity* e: *container) {
        if (e == nullptr || e->isUndone())
            continue;
        if (e->rtti() == RS2::EntityLine) {
            const auto* line = static_cast<const RS_Line*>(e);
            out.push_back({{line->getStartpoint().x, line->getStartpoint().y},
                           {line->getEndpoint().x, line->getEndpoint().y}});
        } else if (e->rtti() == RS2::EntityArc) {
            const auto* arc = static_cast<const RS_Arc*>(e);
            const double sweep = arc->getAngleLength() * (arc->isReversed() ? -1. : 1.);
            const int n = std::max(2, int(std::ceil(std::fabs(sweep) / (M_PI / 16.))));
            LC_Shx::Stroke stroke;
            for (int i = 0; i <= n; ++i) {
                const RS_Vector p = arc->getCenter()
                                    + RS_Vector::polar(arc->getRadius(), arc->getAngle1() + sweep * i / n);
                stroke.push_back({p.x, p.y});
            }
            out.push_back(std::move(stroke));
        } else if (e->isContainer()) {      // a polyline's segments, a letter included in this one
            letterStrokes(static_cast<const RS_EntityContainer*>(e), out);
        }
    }
}

/** text in LibreCAD's font `name` ("standard" if there is none), laid out as RS_Text does, capitals 1 high */
LC_Shx::Shape lffText(const QString& name, const QString& text)
{
    LC_Shx::Shape out;
    RS_Font* font = RS_FONTLIST->requestFont(name.isEmpty() ? QString("standard") : name);
    if (font == nullptr)
        return out;
    const double k = 1. / 9.;       // LibreCAD letters: capitals 9 high
    double x = 0.;
    for (const QChar ch: text) {
        if (ch.unicode() == 0x20) {
            x += font->getWordSpacing();
            continue;
        }
        RS_Block* letter = font->findLetter(QString(ch));
        if (letter == nullptr)
            letter = font->findLetter(QString(QChar(0xfffd)));
        if (letter == nullptr)
            continue;
        LC_Shx::Shape strokes;
        letterStrokes(letter, strokes);
        double right = -1.;
        for (LC_Shx::Stroke& stroke: strokes) {
            for (LC_Shx::Point& p: stroke) {
                right = std::max(right, p.x);
                p.x += x;
            }
            out.push_back(std::move(stroke));
        }
        if (right >= 0.)        // RS_Text: a letter with nothing right of its origin takes no room
            x += right + font->getLetterSpacing();
    }
    for (LC_Shx::Stroke& stroke: out)
        for (LC_Shx::Point& p: stroke) {
            p.x *= k;
            p.y *= k;
        }
    return out;
}

} // namespace

const LC_Shx::Shape* LC_LineTypes::elementStrokes(const RS_Graphic::DxfLineTypeElement& el, const QString& drawingFile)
{
    static std::map<QString, LC_Shx::Shape> cache;     // node-stable: the pointers handed out stay good
    const bool shape = el.flags & 4, text = !shape && (el.flags & 2) && !el.text.trimmed().isEmpty();
    if (!shape && !text)
        return nullptr;
    const double s = el.scale != 0. ? el.scale : 1.;   // ezdxf writes 0 for a .lin element with no S=
    const QString drawingDir = drawingFile.isEmpty() ? QString() : QFileInfo(drawingFile).absolutePath();
    QString key = QString("%1|%2|%3|%4|").arg(int(shape)).arg(el.styleFont, drawingDir).arg(s, 0, 'g', 15);
    if (shape)
        key += QString::number(el.shape);
    else
        key += QString("%1|%2|%3|").arg(el.styleHeight, 0, 'g', 15).arg(el.styleWidth, 0, 'g', 15)
                   .arg(el.styleOblique, 0, 'g', 15) + el.text;
    auto it = cache.find(key);
    if (it != cache.end())
        return it->second.empty() ? nullptr : &it->second;

    LC_Shx::Shape out;
    if (shape) {
        if (const LC_Shx::Shape* found = LC_Shx::find(el.styleFont, drawingFile, el.shape)) {
            out = *found;
            for (LC_Shx::Stroke& stroke: out)
                for (LC_Shx::Point& p: stroke) {
                    p.x *= s;
                    p.y *= s;
                }
        }
    } else {
        const QString font = el.styleFont.trimmed();
        const QString suffix = QFileInfo(font).suffix().toLower();
        const LC_Shx::Shape* shx = !font.isEmpty() && (suffix.isEmpty() || suffix == "shx")
                                   ? LC_Shx::text(font, drawingFile, el.text) : nullptr;
        out = shx != nullptr ? *shx : lffText(QFileInfo(font).completeBaseName(), el.text);
        const double height = el.styleHeight > 0. ? el.styleHeight * s : s;
        const double width = el.styleWidth > 0. ? el.styleWidth : 1.;
        const double shear = std::tan(el.styleOblique * M_PI / 180.);
        for (LC_Shx::Stroke& stroke: out)
            for (LC_Shx::Point& p: stroke) {
                p.x = height * (p.x * width + p.y * shear);
                p.y *= height;
            }
    }
    it = cache.emplace(key, std::move(out)).first;
    return it->second.empty() ? nullptr : &it->second;
}

QIcon LC_LineTypes::icon(const RS_Graphic::DxfLineType& lt, const QString& drawingFile, const QSize& size,
                         const QColor& color)
{
    static QHash<QString, QIcon> cache;
    QString key = lt.name + '|' + drawingFile + '|' + QString::number(size.width()) + 'x'
                  + QString::number(size.height()) + '|' + color.name();
    for (double v: lt.pattern)
        key += ',' + QString::number(v, 'g', 12);
    for (const RS_Graphic::DxfLineTypeElement& el: lt.elements)
        key += QString("|%1 %2 %3 %4 %5 %6 ").arg(el.flags).arg(el.shape).arg(el.scale).arg(el.rotation)
                       .arg(el.x).arg(el.y) + el.text + ' ' + el.styleFont
               + QString(" %1 %2 %3").arg(el.styleHeight).arg(el.styleWidth).arg(el.styleOblique);
    auto it = cache.constFind(key);
    if (it != cache.constEnd())
        return it.value();

    const qreal dpr = 2.;           // sharp on a scaled screen too
    QPixmap pm(size * dpr);
    pm.setDevicePixelRatio(dpr);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    QPen pen(color, 1.);
    pen.setCapStyle(Qt::FlatCap);
    p.setPen(pen);
    const double w = size.width();
    const double yc = size.height() / 2.;
    double total = 0.;
    for (double v: lt.pattern)
        total += std::fabs(v);
    if (total <= 0.) {
        p.drawLine(QPointF(0., yc), QPointF(w, yc));
    } else {
        // px per drawing unit: two and a half repeats, fewer for shapes and text so they can be seen - but
        // small enough for the shapes / text to fit the height (ZIGZAG's teeth stand .2 above the line)
        double k = w / ((lt.elements.empty() ? 2.5 : 1.6) * total);
        double reach = 0.;      // drawing units above / below the line
        for (const RS_Graphic::DxfLineTypeElement& el: lt.elements) {
            const double turn = el.rotation * M_PI / 180.;
            if (const LC_Shx::Shape* strokes = elementStrokes(el, drawingFile)) {
                for (const LC_Shx::Stroke& stroke: *strokes) {
                    for (const LC_Shx::Point& pt: stroke)
                        reach = std::max(reach, std::fabs(el.y + pt.x * std::sin(turn) + pt.y * std::cos(turn)));
                }
            }
        }
        if (reach > 0.)
            k = std::min(k, (yc - .5) / reach);
        double x = 0.;
        for (int repeat = 0; x < w && repeat < 1000; ++repeat) {
            for (size_t i = 0; i < lt.pattern.size() && x < w; ++i) {
                const double v = lt.pattern[i];
                const double len = std::fabs(v) * k;
                if (v > 0.)
                    p.drawLine(QPointF(x, yc), QPointF(std::min(x + len, w), yc));
                else if (v == 0.)
                    p.drawEllipse(QPointF(x, yc), .6, .6);
                x += len;
                if (i >= lt.elements.size() || (lt.elements[i].flags & 6) == 0)
                    continue;
                const RS_Graphic::DxfLineTypeElement& el = lt.elements[i];
                const double turn = el.rotation * M_PI / 180.;     // the sample runs along +x
                const QPointF at(x + el.x * k, yc - el.y * k);
                const LC_Shx::Shape* strokes = elementStrokes(el, drawingFile);
                if (strokes == nullptr)
                    continue;
                for (const LC_Shx::Stroke& stroke: *strokes) {
                    QPolygonF poly;
                    for (const LC_Shx::Point& pt: stroke) {
                        const double px = pt.x * k, py = pt.y * k;
                        poly << QPointF(at.x() + px * std::cos(turn) - py * std::sin(turn),
                                        at.y() - (px * std::sin(turn) + py * std::cos(turn)));
                    }
                    if (poly.size() == 1 || poly.boundingRect().width() + poly.boundingRect().height() < .2)
                        p.drawEllipse(poly.first(), .6, .6);
                    else
                        p.drawPolyline(poly);
                }
            }
        }
    }
    p.end();
    const QIcon result(pm);
    cache.insert(key, result);
    return result;
}
