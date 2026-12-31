/****************************************************************************
**
** This file is part of the LibreCAD project, a 2D CAD program
**
** This program is free software; you can redistribute it and/or modify
** it under the terms of the GNU General Public License as published by
** the Free Software Foundation; either version 2 of the License, or
** (at your option) any later version.
**
** This program is distributed in the hope that it will be useful,
** but WITHOUT ANY WARRANTY; without even the implied warranty of
** MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
** GNU General Public License for more details.
**
** You should have received a copy of the GNU General Public License
** along with this program; if not, write to the Free Software
** Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301, USA.
**
**********************************************************************/
/*
/*
 * Context: RS_Polyline::offset (kai fork, card librecad-factory-drawings step 182, 2026-12-31). Joining each moved
 * segment only to its neighbours left results that cross themselves, and a figure that falls apart at a narrow neck
 * came back as one piece.
 * How: every segment is moved sideways and every corner that opens gets an arc around its vertex. All of these are cut
 * where they meet each other and the same made on the other side; a stretch between two cuts is wholly nearer than the
 * distance to the original or wholly not, so one point decides. The stretches kept are chained to parts. At last the
 * arcs at corners are replaced by the point where the neighbours meet, as far as nothing else is in the way there.
 * Bound: an original that crosses itself is cut apart at the crossing: a closed one gives parts that are not closed.
 */
#ifndef LC_POLYLINEOFFSET_H
#define LC_POLYLINEOFFSET_H

#include <algorithm>
#include <cmath>
#include <memory>
#include <vector>

namespace LC_PolylineOffset {

struct Point {
    double x = 0.;
    double y = 0.;
};
inline Point operator+(const Point& a, const Point& b) { return {a.x + b.x, a.y + b.y}; }
inline Point operator-(const Point& a, const Point& b) { return {a.x - b.x, a.y - b.y}; }
inline Point operator*(const Point& a, double f) { return {a.x * f, a.y * f}; }
inline double dot(const Point& a, const Point& b) { return a.x * b.x + a.y * b.y; }
inline double cross(const Point& a, const Point& b) { return a.x * b.y - a.y * b.x; }
inline double size(const Point& a) { return std::hypot(a.x, a.y); }
inline double angle(const Point& a) { return std::atan2(a.y, a.x); }
inline Point polar(double r, double a) { return {r * std::cos(a), r * std::sin(a)}; }

constexpr double kPi = 3.14159265358979323846;

/** a line (turn 0) or an arc, run through from `from` to `to` */
struct Segment {
    Point from, to;
    double turn = 0.;  // arc: 1 counterclockwise, -1 clockwise
    Point center;
    double radius = 0.;
    double start = 0.; // angle at `from`
    double sweep = 0.; // > 0
    size_t source = 0; // number of the segment of the original it comes from
    bool corner = false; // the arc around a vertex
    size_t id = 0;       // in Offset: which of the stretches kept

    static Segment line(const Point& from, const Point& to, size_t source) {
        Segment s;
        s.from = from;
        s.to = to;
        s.source = source;
        return s;
    }
    static Segment arc(const Point& center, double radius, double start, double sweep, double turn, size_t source) {
        Segment s;
        s.turn = turn;
        s.center = center;
        s.radius = radius;
        s.start = start;
        s.sweep = sweep;
        s.source = source;
        s.from = s.at(0.);
        s.to = s.at(1.);
        return s;
    }

    Point at(double t) const {
        return turn == 0. ? from + (to - from) * t : center + polar(radius, start + turn * sweep * t);
    }
    double length() const { return turn == 0. ? size(to - from) : radius * sweep; }
    double bulge() const { return turn * std::tan(sweep / 4.); }
    /** unit vector along the way it runs */
    Point direction(double t) const {
        if (turn != 0.)
            return polar(1., start + turn * (sweep * t + kPi / 2.));
        return (to - from) * (1. / size(to - from));
    }
    /** where p, a point on the line or circle, is: 0 at from, 1 at to, outside of 0..1 beyond them */
    double where(const Point& p) const {
        if (turn == 0.)
            return dot(p - from, to - from) / dot(to - from, to - from);
        return 0.5 + std::remainder(turn * (angle(p - center) - start) - sweep / 2., 2. * kPi) / sweep;
    }
    /** the stretch t0..t1; also beyond the ends */
    Segment part(double t0, double t1) const {
        Segment s = *this;
        s.from = at(t0);
        s.to = at(t1);
        s.start = start + turn * sweep * t0;
        s.sweep = sweep * (t1 - t0);
        return s;
    }
    /** whether p is nearer than limit; asked very often, so the root and the angle come last */
    bool nearerThan(const Point& p, double limit) const {
        const Point v = p - from, w = p - to;
        const double limit2 = limit * limit;
        if (limit <= 0.)
            return false;
        if (turn != 0. && std::abs(size(p - center) - radius) >= limit)
            return false;
        if (dot(v, v) < limit2 || dot(w, w) < limit2)
            return true;
        if (turn != 0.) {
            const double t = size(p - center) < 1e-12 * radius ? 0.5 : where(p);
            return t > 0. && t < 1.;
        }
        const Point u = to - from;
        const double beside = cross(v, u);
        return dot(v, u) > 0. && dot(w, u) < 0. && beside * beside < limit2 * dot(u, u);
    }
};

struct Box {
    double x0, y0, x1, y1;
    Box(double left, double bottom, double right, double top) : x0(left), y0(bottom), x1(right), y1(top) {}
    explicit Box(const Segment& s, double margin = 0.)
        : x0(std::min(s.from.x, s.to.x)), y0(std::min(s.from.y, s.to.y))
        , x1(std::max(s.from.x, s.to.x)), y1(std::max(s.from.y, s.to.y)) {
        if (s.turn != 0.) {
            const Point c = s.center;
            const double r = s.radius;
            for (const Point& p: {Point{c.x - r, c.y}, Point{c.x + r, c.y}, Point{c.x, c.y - r}, Point{c.x, c.y + r}}) {
                const double t = s.where(p);
                if (t > 0. && t < 1.) {
                    x0 = std::min(x0, p.x);
                    y0 = std::min(y0, p.y);
                    x1 = std::max(x1, p.x);
                    y1 = std::max(y1, p.y);
                }
            }
        }
        x0 -= margin;
        y0 -= margin;
        x1 += margin;
        y1 += margin;
    }
    bool touches(const Box& b) const { return x0 <= b.x1 && b.x0 <= x1 && y0 <= b.y1 && b.y0 <= y1; }
};

/** the points the two lines / circles share, also beyond the ends of a and b; where they lie on each other: the ends */
inline std::vector<Point> shared(const Segment& a, const Segment& b, double tolerance) {
    if (a.turn == 0. && b.turn == 0.) {
        const Point u = a.direction(0.), v = b.direction(0.);
        const double c = cross(u, v);
        if (std::abs(c) > 1e-9)
            return {a.from + u * (cross(b.from - a.from, v) / c)};
        if (std::abs(cross(b.from - a.from, u)) > tolerance)
            return {};
        return {a.from, a.to, b.from, b.to};
    }
    if (a.turn == 0. || b.turn == 0.) {
        const Segment& l = a.turn == 0. ? a : b;
        const Segment& c = a.turn == 0. ? b : a;
        const Point u = l.direction(0.);
        const Point foot = l.from + u * dot(c.center - l.from, u);
        const double h = size(foot - c.center);
        if (h > c.radius + tolerance)
            return {};
        const double half = std::sqrt(std::max(0., (c.radius - h) * (c.radius + h)));
        return {foot - u * half, foot + u * half};
    }
    const Point v = b.center - a.center;
    const double d = size(v);
    if (d <= tolerance) {
        if (std::abs(a.radius - b.radius) > tolerance)
            return {};
        return {a.from, a.to, b.from, b.to};
    }
    if (d > a.radius + b.radius + tolerance || d < std::abs(a.radius - b.radius) - tolerance)
        return {};
    const double x = (d + (a.radius - b.radius) * (a.radius + b.radius) / d) / 2.;
    const double y = std::sqrt(std::max(0., (a.radius - x) * (a.radius + x)));
    const Point u = v * (1. / d);
    const Point foot = a.center + u * x;
    return {foot + Point{-u.y, u.x} * y, foot - Point{-u.y, u.x} * y};
}

/** finds the boxes near a place without looking at all of them */
class Grid {
public:
    /** for about count boxes within the box all */
    Grid(const Box& all, size_t count) : m_all(all) {
        const double width = all.x1 - all.x0, height = all.y1 - all.y0;
        m_cell = std::max(std::sqrt(width * height / (count + 1.)), std::max(width, height) / (count + 1.));
        m_columns = 1 + index(width);
        m_cells.resize(m_columns * (1 + index(height)));
    }
    void add(const Box& b) {
        eachCell(b, [this](std::vector<size_t>& cell) {
            cell.push_back(m_boxes.size());
            return false;
        });
        m_boxes.push_back(b);
        m_seen.push_back(0);
    }
    /** calls f(number) for each box that touches b until f returns true; returns whether it did */
    template<class F> bool any(const Box& b, F f) {
        ++m_turn;
        return eachCell(b, [&](std::vector<size_t>& cell) {
            for (size_t k: cell) {
                if (m_seen[k] == m_turn)
                    continue;
                m_seen[k] = m_turn;
                if (m_boxes[k].touches(b) && f(k))
                    return true;
            }
            return false;
        });
    }

private:
    size_t index(double x) const { return m_cell > 0. && x > 0. ? static_cast<size_t>(x / m_cell) : 0; }
    template<class F> bool eachCell(const Box& b, F f) {
        const size_t rows = m_cells.size() / m_columns;
        const size_t right = std::min(index(b.x1 - m_all.x0), m_columns - 1);
        const size_t top = std::min(index(b.y1 - m_all.y0), rows - 1);
        for (size_t y = std::min(index(b.y0 - m_all.y0), rows - 1); y <= top; ++y) {
            for (size_t x = std::min(index(b.x0 - m_all.x0), m_columns - 1); x <= right; ++x) {
                if (f(m_cells[y * m_columns + x]))
                    return true;
            }
        }
        return false;
    }

    Box m_all;
    double m_cell = 0.;
    size_t m_columns = 1;
    std::vector<std::vector<size_t>> m_cells;
    std::vector<Box> m_boxes;
    std::vector<size_t> m_seen; // in which search it was looked at last
    size_t m_turn = 0;
};

inline Box around(const std::vector<Segment>& all, double margin) {
    Box b(all.front(), margin);
    for (const Segment& s: all) {
        const Box o(s, margin);
        b = {std::min(b.x0, o.x0), std::min(b.y0, o.y0), std::max(b.x1, o.x1), std::max(b.y1, o.y1)};
    }
    return b;
}

struct Part {
    std::vector<Segment> segments;
    bool closed = false;
    double length() const {
        double sum = 0.;
        for (const Segment& s: segments)
            sum += s.length();
        return sum;
    }
};

class Offset {
public:
    /** @param side 1: to the left of the way the polyline runs, -1: to the right */
    Offset(const std::vector<Segment>& original, bool closed, double side, double distance)
        : m_original(original), m_closed(closed), m_side(side), m_distance(distance)
        , m_near(around(original, 1.001 * distance), original.size()) {
        double far = 0.;
        for (const Segment& s: original)
            far = std::max({far, std::abs(s.from.x), std::abs(s.from.y)});
        m_tolerance = std::max(1e-9 * distance, 1e-14 * far);
        m_beside = 100. * m_tolerance;
        for (const Segment& s: original)
            m_near.add(Box(s, 1.001 * distance));
    }

    /** the parts in the order they come along the original; none: there is no room */
    std::vector<Part> compute() {
        std::vector<Part> parts = chain(keep(moved(m_side)));
        if (!parts.empty())
            sharpen(parts);
        return parts;
    }

private:
    /** every segment moved to the side, with an arc around each vertex where a gap opens */
    std::vector<Segment> moved(double side) const {
        std::vector<Segment> out;
        const size_t n = m_original.size();
        for (size_t i = 0; i < n; ++i) {
            const Segment& s = m_original[i];
            if (s.turn == 0.) {
                const Point u = s.direction(0.);
                const Point by = Point{-u.y, u.x} * (side * m_distance);
                out.push_back(Segment::line(s.from + by, s.to + by, s.source));
            } else if (s.radius - side * s.turn * m_distance > 1e-6 * m_distance) {
                out.push_back(Segment::arc(s.center, s.radius - side * s.turn * m_distance, s.start, s.sweep, s.turn,
                                           s.source));
            }
            if (i + 1 == n && !m_closed)
                break;
            const Point u = s.direction(1.), v = m_original[(i + 1) % n].direction(0.);
            const double turn = std::atan2(cross(u, v), dot(u, v));
            if (turn * side < -1e-9 || std::abs(turn) > kPi - 1e-6) {
                out.push_back(Segment::arc(s.to, m_distance, angle(u) + side * kPi / 2., std::abs(turn), -side,
                                           s.source));
                out.back().corner = true;
            }
        }
        return out;
    }

    bool nearerThan(const Point& p, double limit) {
        return m_near.any({p.x, p.y, p.x, p.y}, [&](size_t i) { return m_original[i].nearerThan(p, limit); });
    }

    /** the stretches of the moved segments that are not nearer to the original than the distance */
    std::vector<Segment> keep(const std::vector<Segment>& all) {
        std::vector<Segment> cutters = all; // with the other side and the ends: all around the original
        const auto other = moved(-m_side);
        cutters.insert(cutters.end(), other.begin(), other.end());
        if (!m_closed) {
            for (const Point& end: {m_original.front().from, m_original.back().to})
                cutters.push_back(Segment::arc(end, m_distance, 0., 2. * kPi, 1., 0));
        }
        Grid grid(around(cutters, m_beside), cutters.size());
        for (const Segment& c: cutters)
            grid.add(Box(c, m_beside));

        std::vector<Segment> out;
        std::vector<double> cuts;
        for (size_t i = 0; i < all.size(); ++i) {
            const Segment& s = all[i];
            const double length = s.length();
            if (length <= m_beside || nearerThan(s.at(0.5), m_distance - length / 2. - m_beside))
                continue; // no room for any of it
            const double end = m_tolerance / length;
            cuts = {0., 1.};
            grid.any(Box(s), [&](size_t k) {
                const double beyond = m_beside / cutters[k].length();
                if (k != i) {
                    for (const Point& p: shared(s, cutters[k], m_tolerance)) {
                        const double t = s.where(p), u = cutters[k].where(p);
                        if (t > end && t < 1. - end && u > -beyond && u < 1. + beyond)
                            cuts.push_back(t);
                    }
                }
                return false;
            });
            std::sort(cuts.begin(), cuts.end());
            double from = -1.; // where the stretch kept began
            for (size_t k = 0; k + 1 < cuts.size(); ++k) {
                if (cuts[k + 1] - cuts[k] <= end)
                    continue;
                // a bit farther out than the middle: where two sides just touch, there is no room either
                const double t = (cuts[k] + cuts[k + 1]) / 2.;
                const Point u = s.direction(t);
                const Point p = s.at(t) + Point{-u.y, u.x} * (m_side * m_beside);
                const bool free = !nearerThan(p, m_distance + m_beside / 2.);
                if (free && from < 0.)
                    from = cuts[k];
                if (!free && from >= 0.) {
                    out.push_back(s.part(from, cuts[k]));
                    from = -1.;
                }
            }
            if (from >= 0.)
                out.push_back(s.part(from, 1.));
        }
        return out;
    }

    /** puts the stretches together that go on where another one ends */
    std::vector<Part> chain(const std::vector<Segment>& kept) const {
        const size_t none = kept.size();
        std::vector<size_t> next(kept.size(), none);
        std::vector<bool> hasBefore(kept.size(), false);
        std::vector<std::pair<double, size_t>> starts;
        for (size_t i = 0; i < kept.size(); ++i)
            starts.emplace_back(kept[i].from.x, i);
        std::sort(starts.begin(), starts.end());
        // nearest first: a stretch shorter than the reach must not be passed over
        for (double reach: {10. * m_beside, 1e-3 * m_distance}) {
            for (size_t i = 0; i < kept.size(); ++i) {
                if (next[i] != none)
                    continue;
                const Point p = kept[i].to;
                double best = -10.;
                for (auto s = std::lower_bound(starts.begin(), starts.end(), std::make_pair(p.x - reach, size_t(0)));
                     s != starts.end() && s->first <= p.x + reach; ++s) {
                    const size_t k = s->second;
                    if (hasBefore[k] || size(kept[k].from - p) > reach
                            || (k == i && kept[i].length() <= 4. * reach))
                        continue;
                    const Point u = kept[i].direction(1.), v = kept[k].direction(0.);
                    const double turn = m_side * std::atan2(cross(u, v), dot(u, v));
                    if (turn > best) {
                        best = turn;
                        next[i] = k;
                    }
                }
                if (next[i] != none)
                    hasBefore[next[i]] = true;
            }
        }
        std::vector<Part> parts;
        std::vector<bool> used(kept.size(), false);
        for (bool closed: {false, true}) {
            for (size_t i = 0; i < kept.size(); ++i) {
                if (used[i] || (!closed && hasBefore[i]))
                    continue;
                Part p;
                p.closed = closed;
                for (size_t k = i; k != none && !used[k]; k = next[k]) {
                    used[k] = true;
                    p.segments.push_back(kept[k]);
                }
                if (p.length() > 1e-6 * m_distance)
                    parts.push_back(std::move(p));
            }
        }
        std::stable_sort(parts.begin(), parts.end(), [](const Part& a, const Part& b) {
            return a.segments.front().source < b.segments.front().source;
        });
        return parts;
    }

    /** true when s, a stretch beyond an end, meets another part of the result than a and b or cuts off one of the arcs between them */
    bool inTheWay(const Segment& s, size_t a, size_t b, const std::vector<bool>& arcs) {
        if (s.length() <= m_beside)
            return false;
        const bool met = m_result->grid.any(Box(s, m_beside), [&](size_t k) {
            const Segment& o = m_result->all[k];
            if (arcs[o.id]) // touches the one it goes on from
                return s.nearerThan(o.center, m_distance * (1. - 1e-6));
            if (o.id == a || o.id == b)
                return false;
            for (const Point& p: shared(s, o, m_tolerance)) {
                const double t = s.where(p), u = o.where(p);
                if (t > 0. && t < 1. && u >= 0. && u <= 1.)
                    return true;
            }
            return false;
        });
        for (double t: {0.25, 0.5, 0.75, 1.}) {
            if (met || nearerThan(s.at(t), m_distance * (1. - 1e-6)))
                return true;
        }
        return false;
    }

    /** the point a, going on, and b, begun earlier, share instead of the arcs between them */
    bool meeting(const Segment& a, const Segment& b, Point& at) const {
        const bool lines = a.turn == 0. && b.turn == 0.;
        const Point middle = (a.to + b.from) * 0.5;
        const double gap = size(b.from - a.to);
        if (lines && std::abs(cross(a.direction(1.), b.direction(0.))) <= 1e-9) {
            at = middle;
            return dot(a.direction(1.), b.direction(0.)) > 0.
                    && std::abs(cross(a.direction(1.), b.from - a.to)) <= 1e-6 * m_distance;
        }
        double best = gap + (lines ? 100. : 10.) * m_distance;
        bool found = false;
        for (const Point& p: shared(a, b, m_tolerance)) {
            if (size(p - middle) <= best) {
                best = size(p - middle);
                at = p;
                found = true;
            }
        }
        // beyond the ends only: what is kept of the segments themselves is the parallel
        return found && a.where(at) * a.length() >= a.length() - m_beside && b.where(at) * b.length() <= m_beside;
    }

    struct Drawn {
        std::vector<Segment> all; // the stretches kept, then what was added to their ends
        Grid grid;
        void add(const Segment& s) {
            all.push_back(s);
            grid.add(Box(s));
        }
    };

    /** replaces the arcs around vertices by the point where their neighbours meet */
    void sharpen(std::vector<Part>& parts) {
        std::vector<Segment> all;
        for (Part& p: parts) {
            for (Segment& s: p.segments) {
                s.id = all.size();
                all.push_back(s);
            }
        }
        m_result.reset(new Drawn{{}, Grid(around(all, m_distance), all.size())});
        for (const Segment& s: all)
            m_result->add(s);
        std::vector<bool> arcs(all.size(), false); // those looked at now
        for (Part& p: parts)
            sharpen(p, arcs);
    }

    void sharpen(Part& part, std::vector<bool>& arcs) {
        auto& old = part.segments;
        const auto plain = std::find_if(old.begin(), old.end(), [](const Segment& s) { return !s.corner; });
        if (plain == old.end())
            return;
        if (part.closed) // no run of arcs goes over the end of the list
            std::rotate(old.begin(), plain, old.end());
        std::vector<Segment> out;
        for (size_t i = 0, next = 0; i < old.size(); i = next) {
            next = i + 1;
            while (next < old.size() && old[next].corner)
                ++next;
            const size_t last = next % old.size();
            const bool sharp = !old[i].corner && next > i + 1 && last != i && (next < old.size() || part.closed);
            for (size_t k = i + 1; k < next; ++k)
                arcs[old[k].id] = true;
            const bool done = sharp && meet(old[i], old[last], arcs);
            for (size_t k = i + 1; k < next; ++k)
                arcs[old[k].id] = false;
            out.push_back(old[i]);
            if (!done)
                out.insert(out.end(), old.begin() + i + 1, old.begin() + next);
            else if (last == 0)
                out.front() = old[0]; // its start was moved only now
        }
        old = std::move(out);
    }

    /** makes a longer and b begin earlier up to the point they share; false: not possible */
    bool meet(Segment& a, Segment& b, const std::vector<bool>& arcs) {
        Point at;
        if (!meeting(a, b, at))
            return false;
        const double ta = std::max(1., a.where(at)), tb = std::min(0., b.where(at));
        const Segment moreA = a.part(1., ta), moreB = b.part(tb, 0.);
        if (std::max(a.sweep * ta, b.sweep * (1. - tb)) > 2. * kPi - 1e-6 || inTheWay(moreA, a.id, b.id, arcs)
                || inTheWay(moreB, a.id, b.id, arcs))
            return false;
        m_result->add(moreA);
        m_result->add(moreB);
        a = a.part(0., ta);
        b = b.part(tb, 1.);
        a.to = b.from = at;
        return true;
    }

    const std::vector<Segment>& m_original;
    bool m_closed;
    double m_side;
    double m_distance;
    Grid m_near;        // the original, each box grown by a bit more than the distance
    double m_tolerance; // below: the same point
    std::unique_ptr<Drawn> m_result;
    double m_beside;    // how far beside a moved segment its room is looked at
};

}
#endif
