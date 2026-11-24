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

// Shape files for complex linetypes - see lc_shxshapes.h. LC_SHX_NO_QT builds parse() and render() alone (the
// standalone check against ezdxf: dxf-tools rtsuite\ltshapes\).

#include <algorithm>
#include <cmath>
#include <cstring>

#include "lc_shxshapes.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

namespace {

// direction codes 0..F of a vector byte (length in the high nibble)
const double VX[16] = {1., 1., 1., .5, 0., -.5, -1., -1., -1., -1., -1., -.5, 0., .5, 1., 1.};
const double VY[16] = {0., .5, 1., 1., 1., 1., 1., .5, 0., -.5, -1., -1., -1., -1., -1., -.5};

/**
 * codes of one shape from its record, arguments decoded as ezdxf parse_shape_codes; false: record ends early.
 * wide: unifont - the sub-shape number after code 7 is 2 bytes, high byte first
 */
bool decode(const std::vector<unsigned char>& d, size_t p, size_t end, std::vector<int>& out, bool wide = false)
{
    auto u8 = [&](int& v) {
        if (p >= end)
            return false;
        v = d[p++];
        return true;
    };
    auto i8 = [&](int& v) {         // two's complement: displacements, bulges
        if (!u8(v))
            return false;
        if (v > 127)
            v -= 256;
        return true;
    };
    auto octant = [&](int& v) {     // sign bit + magnitude: the direction of an arc
        if (!u8(v))
            return false;
        if (v & 128)
            v = -(v & 127);
        return true;
    };
    for (;;) {
        int code = 0, a = 0, b = 0, c = 0;
        if (!u8(code))
            return false;
        out.push_back(code);
        switch (code) {
        case 0:
            return true;
        case 3:
        case 4:
            if (!u8(a))
                return false;
            out.push_back(a);
            break;
        case 7:
            if (!u8(a) || (wide && !u8(b)))
                return false;
            out.push_back(wide ? (a << 8) | b : a);
            break;
        case 8:
            if (!i8(a) || !i8(b))
                return false;
            out.insert(out.end(), {a, b});
            break;
        case 9:
            do {
                if (!i8(a) || !i8(b))
                    return false;
                out.insert(out.end(), {a, b});
            } while (a || b);
            break;
        case 10:
            if (!u8(a) || !octant(b))
                return false;
            out.insert(out.end(), {a, b});
            break;
        case 11:
            for (int k = 0; k < 4; ++k) {
                if (!u8(a))
                    return false;
                out.push_back(a);
            }
            if (!octant(a))
                return false;
            out.push_back(a);
            break;
        case 12:
            if (!i8(a) || !i8(b) || !i8(c))
                return false;
            out.insert(out.end(), {a, b, c});
            break;
        case 13:
            for (;;) {
                if (!i8(a) || !i8(b))
                    return false;
                out.insert(out.end(), {a, b});
                if (!a && !b)
                    break;
                if (!i8(c))
                    return false;
                out.push_back(c);
            }
            break;
        default:    // 1 2 5 6 14 and vectors: no arguments
            break;
        }
    }
}

struct Renderer {
    const LC_Shx::Codes& codes;
    LC_Shx::Shape out;
    LC_Shx::Stroke run;
    LC_Shx::Point at;
    bool pen = true;
    double unit = 1.;
    std::vector<LC_Shx::Point> stack;

    explicit Renderer(const LC_Shx::Codes& c): codes(c) {}

    void flush()
    {
        if (run.size() >= 2)
            out.push_back(run);
        run.clear();
    }
    void go(const LC_Shx::Point& p, bool draw)
    {
        if (draw) {
            if (run.empty())
                run.push_back(at);
            run.push_back(p);
        } else {
            flush();
        }
        at = p;
    }
    void displace(double x, double y)
    {
        go({at.x + x * unit, at.y + y * unit}, pen);
    }
    /** arc of radius r from the pen, which is at angle a0 on it, turning by sweep (radians, + counter-clockwise) */
    void arc(double r, double a0, double sweep)
    {
        if (!(r > 0.))
            return;
        const LC_Shx::Point c{at.x - r * std::cos(a0), at.y - r * std::sin(a0)};
        const int n = std::max(2, int(std::ceil(std::abs(sweep) / (M_PI / 16.))));
        for (int i = 1; i <= n; ++i) {
            const double a = a0 + sweep * i / n;
            go({c.x + r * std::cos(a), c.y + r * std::sin(a)}, pen);
        }
    }
    /** chord (x, y) with bulge b/127 = tan(sweep/4), + counter-clockwise; 0 or pen up: straight */
    void bulge(int x, int y, int b)
    {
        const double dx = x * unit, dy = y * unit, chord = std::hypot(dx, dy);
        if (!pen || b == 0 || chord <= 0.) {
            displace(x, y);
            return;
        }
        const double sweep = 4. * std::atan(b / 127.);
        const double r = chord / (2. * std::sin(std::abs(sweep) / 2.));
        const double toCentre = std::atan2(dy, dx) + (sweep > 0. ? M_PI / 2. : -M_PI / 2.) - sweep / 2.;
        const LC_Shx::Point end{at.x + dx, at.y + dy};
        arc(r, toCentre + M_PI, sweep);
        at = end;
        if (!run.empty())
            run.back() = end;
    }

    void draw(int number, int depth)
    {
        auto found = codes.find(number);
        if (found == codes.end() || depth > 8)
            return;
        const std::vector<int>& c = found->second;
        pen = true;     // as ezdxf: every shape, a sub-shape too, starts with the pen down
        bool skip = false;  // code 14: the next command is for vertical text only
        size_t i = 0;
        auto arg = [&](size_t k) { return i + k < c.size() ? c[i + k] : 0; };
        while (i < c.size()) {
            const int code = c[i++];
            if (code == 0)
                break;
            const bool run_it = !skip;
            skip = false;
            switch (code) {
            case 1:
                if (run_it)
                    pen = true;
                break;
            case 2:
                if (run_it)
                    pen = false;
                break;
            case 3:
            case 4:
                if (run_it && arg(0) > 0)
                    unit = code == 3 ? unit / arg(0) : unit * arg(0);
                i += 1;
                break;
            case 5:
                if (run_it)
                    stack.push_back(at);
                break;
            case 6:
                if (run_it && !stack.empty()) {
                    go(stack.back(), false);
                    stack.pop_back();
                }
                break;
            case 7: {
                const int sub = arg(0);
                i += 1;
                if (run_it)
                    draw(sub, depth + 1);
                break;
            }
            case 8:
                if (run_it)
                    displace(arg(0), arg(1));
                i += 2;
                break;
            case 9:
                for (;;) {
                    const int x = arg(0), y = arg(1);
                    i += 2;
                    if ((!x && !y) || i > c.size())
                        break;
                    if (run_it)
                        displace(x, y);
                }
                break;
            case 10: {      // octant arc: radius, (-)0SC = start octant S, C octants (0: all 8), - clockwise
                const int r = arg(0), spec = arg(1);
                i += 2;
                const int span = (std::abs(spec) & 15) ? (std::abs(spec) & 15) : 8;
                const double start = ((std::abs(spec) >> 4) & 15) * M_PI / 4.;
                if (run_it)
                    arc(r * unit, start, (spec < 0 ? -span : span) * M_PI / 4.);
                break;
            }
            case 11: {      // fractional arc: start/end offsets in 45/256 degrees from the octant boundaries
                const int so = arg(0), eo = arg(1) ? arg(1) : 256, r = (arg(2) << 8) + arg(3), spec = arg(4);
                i += 5;
                const bool ccw = spec >= 0;
                const int s = (std::abs(spec) >> 4) & 15, n = std::abs(spec) & 15;
                const double unitDeg = 45. / 256.;
                double a0 = 0., a1 = 0.;
                if (ccw) {
                    a0 = s * 45. + so * unitDeg;
                    a1 = (s + n - 1) * 45. + eo * unitDeg;
                } else {
                    a0 = s * 45. - so * unitDeg;
                    a1 = (s - n + 1) * 45. - eo * unitDeg;
                }
                double sweep = a1 - a0;
                while (ccw && sweep <= 0.)
                    sweep += 360.;
                while (!ccw && sweep >= 0.)
                    sweep -= 360.;
                if (run_it)
                    arc(r * unit, a0 * M_PI / 180., sweep * M_PI / 180.);
                break;
            }
            case 12:
                if (run_it)
                    bulge(arg(0), arg(1), arg(2));
                i += 3;
                break;
            case 13:
                for (;;) {
                    const int x = arg(0), y = arg(1);
                    if ((!x && !y) || i + 2 > c.size()) {
                        i += 2;
                        break;
                    }
                    if (run_it)
                        bulge(x, y, arg(2));
                    i += 3;
                }
                break;
            case 14:    // a 14 that is itself skipped still skips the next one, as ezdxf: romand.shx and
                skip = true;    // scripts.shx begin accented letters with 14,14,3,2 ... 14,4,2 (vertical only)
                break;
            default:
                if (code > 15 && run_it)
                    displace(VX[code & 15] * ((code >> 4) & 15), VY[code & 15] * ((code >> 4) & 15));
                break;
            }
        }
    }
};

} // namespace

bool LC_Shx::parse(const std::vector<unsigned char>& d, Codes& codes, Names* names, FontInfo* font)
{
    static const char shapes[] = "AutoCAD-86 shapes 1.", unifont[] = "AutoCAD-86 unifont 1.0";
    auto u16 = [&](size_t at) { return int(d[at]) | (int(d[at + 1]) << 8); };
    FontInfo info;
    // one record: name, 0, codes - shape 0 of a font is its header: name, 0, above, below, modes, 0
    auto record = [&](int number, size_t p, size_t end, bool wide) {
        size_t q = p;
        while (q < end && d[q])     // the shape's name
            ++q;
        if (q >= end)
            return;
        if (number == 0) {
            if (q + 2 < end) {
                info.above = d[q + 1];
                info.below = d[q + 2];
            }
            return;
        }
        std::vector<int> c;
        if (!decode(d, q + 1, end, c, wide))
            return;
        codes[number] = std::move(c);
        if (names != nullptr && q > p) {
            std::string name(reinterpret_cast<const char*>(d.data() + p), q - p);
            std::transform(name.begin(), name.end(), name.begin(),
                           [](unsigned char ch) { return char(ch >= 'a' && ch <= 'z' ? ch - 32 : ch); });
            names->emplace(name, number);   // the first of a name, as AutoCAD takes it
        }
    };

    if (d.size() > 0x1F && std::memcmp(d.data(), unifont, sizeof(unifont) - 1) == 0 && d[0x18] == 0x1A) {
        // after "AutoCAD-86 unifont 1.0\r\n": 0x1A, u32 count, u16 header size, header (as shape 0), then records
        // of u16 number, u16 size, name, 0, codes
        const size_t header = 0x1F, headerEnd = header + u16(0x1D);
        if (headerEnd > d.size())
            return false;
        size_t q = header;
        while (q < headerEnd && d[q])
            ++q;
        if (q + 2 < headerEnd) {
            info.above = d[q + 1];
            info.below = d[q + 2];
        }
        info.unicode = true;
        for (size_t p = headerEnd; p + 4 <= d.size();) {
            const int number = u16(p), length = u16(p + 2);
            const size_t end = p + 4 + length;
            if (end > d.size())
                return false;
            record(number, p + 4, end, true);
            p = end;
        }
    } else {
        const size_t start = 0x17;  // after "AutoCAD-86 shapes 1.0\r\n": 0x1A, first, last, count, index
        if (d.size() < start + 7 || std::memcmp(d.data(), shapes, sizeof(shapes) - 1) != 0 || d[start] != 0x1A)
            return false;
        const int count = u16(start + 5);
        size_t p = start + 7;
        if (p + size_t(count) * 4 > d.size())
            return false;
        std::vector<std::pair<int, int>> index;
        for (int k = 0; k < count; ++k, p += 4)
            index.emplace_back(u16(p), u16(p + 2));
        for (const auto& [number, length]: index) {
            const size_t end = p + length;
            if (end > d.size())
                return false;
            record(number, p, end, false);
            p = end;
        }
    }
    if (font != nullptr)
        *font = info;
    return !codes.empty();
}

LC_Shx::Shape LC_Shx::render(const Codes& codes, int number, Point* end)
{
    Renderer r(codes);
    r.draw(number, 0);
    r.flush();
    if (end != nullptr)
        *end = r.at;
    return std::move(r.out);
}

LC_Shx::Shape LC_Shx::renderText(const Codes& codes, const std::vector<int>& numbers, double* width)
{
    Shape out;
    double x = 0.;
    for (int number: numbers) {
        if (codes.find(number) == codes.end())
            continue;
        Point end;
        Shape letter = render(codes, number, &end);
        for (Stroke& stroke: letter) {
            for (Point& p: stroke)
                p.x += x;
            out.push_back(std::move(stroke));
        }
        x += end.x;     // the pen goes back to the baseline (ezdxf: arcs of some letters end a little off it)
    }
    if (width != nullptr)
        *width = x;
    return out;
}

#ifndef LC_SHX_NO_QT

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QStringList>

#include "rs_debug.h"
#include "rs_system.h"

namespace {

struct Loaded {
    bool ok = false;
    LC_Shx::Codes codes;
    LC_Shx::Names names;
    LC_Shx::FontInfo font;
    std::map<int, LC_Shx::Shape> shapes;
    std::map<QString, std::pair<LC_Shx::Shape, double>> texts;     // text -> strokes (1 high), width
};

/** the shapes file `fontFile` as find() looks it up, read once (a miss too); nullptr: no font named */
Loaded* load(const QString& fontFile, const QString& drawingFile)
{
    using namespace LC_Shx;
    static std::map<QString, Loaded> files;    // file name (lower case) | its own folder | drawing folder; node-stable

    const QString font = fontFile.trimmed();
    if (font.isEmpty())
        return nullptr;
    QString name = QFileInfo(font).fileName();
    if (QFileInfo(name).suffix().isEmpty())
        name += ".shx";
    const QString drawingDir = drawingFile.isEmpty() ? QString() : QFileInfo(drawingFile).absolutePath();
    const QString ownDir = QFileInfo(font).isAbsolute() ? QFileInfo(font).absolutePath() : QString();
    const QString key = name.toLower() + '|' + ownDir + '|' + drawingDir;
    auto it = files.find(key);
    if (it == files.end()) {
        Loaded loaded;
        QStringList dirs;
        if (!ownDir.isEmpty())
            dirs << ownDir;
        if (!drawingDir.isEmpty())
            dirs << drawingDir;
        dirs << RS_SYSTEM->getDirectoryList("fonts");
#ifdef Q_OS_WIN
        // DWG TrueView / AutoCAD keep ltypeshp.shx in <product>\Fonts: newest product name first
        for (const char* env: {"ProgramW6432", "ProgramFiles"}) {
            const QString base = qEnvironmentVariable(env);
            if (base.isEmpty())
                continue;
            QDir autodesk(QDir::fromNativeSeparators(base) + "/Autodesk");
            const QStringList products = autodesk.entryList(QDir::Dirs | QDir::NoDotAndDotDot,
                                                            QDir::Name | QDir::Reversed);
            for (const QString& product: products)
                dirs << autodesk.filePath(product + "/Fonts");
        }
#endif
        for (const QString& dir: dirs) {
            QFile f(QDir(dir).filePath(name));
            if (!f.open(QIODevice::ReadOnly))
                continue;
            const QByteArray bytes = f.read(16 << 20);
            const std::vector<unsigned char> data(bytes.begin(), bytes.end());
            if (parse(data, loaded.codes, &loaded.names, &loaded.font)) {
                loaded.ok = true;
                RS_DEBUG->print("LC_Shx::find: %s from %s", qPrintable(name), qPrintable(f.fileName()));
                break;
            }
            loaded.codes.clear();
            loaded.names.clear();
        }
        if (!loaded.ok)
            RS_DEBUG->print(RS_Debug::D_WARNING, "LC_Shx::find: no shapes file %s - linetype shapes left as gaps",
                            qPrintable(name));
        it = files.emplace(key, std::move(loaded)).first;
    }
    return &it->second;
}

} // namespace

const LC_Shx::Shape* LC_Shx::find(const QString& fontFile, const QString& drawingFile, int number)
{
    Loaded* loaded = load(fontFile, drawingFile);
    if (loaded == nullptr || !loaded->ok || loaded->codes.find(number) == loaded->codes.end())
        return nullptr;
    auto shape = loaded->shapes.find(number);
    if (shape == loaded->shapes.end())
        shape = loaded->shapes.emplace(number, render(loaded->codes, number)).first;
    return &shape->second;
}

int LC_Shx::shapeNumber(const QString& fontFile, const QString& drawingFile, const QString& name)
{
    Loaded* loaded = load(fontFile, drawingFile);
    if (loaded == nullptr || !loaded->ok)
        return 0;
    auto it = loaded->names.find(name.trimmed().toUpper().toStdString());
    return it == loaded->names.end() ? 0 : it->second;
}

const LC_Shx::Shape* LC_Shx::text(const QString& fontFile, const QString& drawingFile, const QString& text,
                                  double* width)
{
    Loaded* loaded = load(fontFile, drawingFile);
    if (loaded == nullptr || !loaded->ok || loaded->font.above <= 0)
        return nullptr;
    auto it = loaded->texts.find(text);
    if (it == loaded->texts.end()) {
        std::vector<int> numbers;
        for (const uint c: text.toUcs4()) {
            if (loaded->font.unicode)
                numbers.push_back(int(c));
            else if (c < 256)       // a shapes 1.x font: its letters are numbered by byte (ASCII, Latin-1)
                numbers.push_back(int(c));
        }
        double w = 0.;
        Shape strokes = renderText(loaded->codes, numbers, &w);
        const double k = 1. / loaded->font.above;
        for (Stroke& stroke: strokes)
            for (Point& p: stroke) {
                p.x *= k;
                p.y *= k;
            }
        it = loaded->texts.emplace(text, std::make_pair(std::move(strokes), w * k)).first;
    }
    if (width != nullptr)
        *width = it->second.second;
    return &it->second.first;
}

#endif // LC_SHX_NO_QT
