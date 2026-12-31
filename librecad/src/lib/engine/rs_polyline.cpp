/****************************************************************************
**
** This file is part of the LibreCAD project, a 2D CAD program
**
** Copyright (C) 2010 R. van Twisk (librecad@rvt.dds.nl)
** Copyright (C) 2001-2003 RibbonSoft. All rights reserved.
**
**
** This file may be distributed and/or modified under the terms of the
** GNU General Public License version 2 as published by the Free Software
** Foundation and appearing in the file gpl-2.0.txt included in the
** packaging of this file.
**
** This program is distributed in the hope that it will be useful,
** but WITHOUT ANY WARRANTY; without even the implied warranty of
** MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
** GNU General Public License for more details.
**
** You should have received a copy of the GNU General Public License
** along with this program; if not, write to the Free Software
** Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301  USA
**
** This copyright notice MUST APPEAR in all copies of the script!
**
**********************************************************************/
#include<algorithm>
#include<cassert>
#include<cmath>
#include<iostream>

#include <QBrush>
#include <QPainterPath>
#include <QPainterPathStroker>
#include <QPolygonF>

#include "rs_polyline.h"

#include "rs_arc.h"
#include "rs_debug.h"
#include "rs_graphicview.h"
#include "rs_information.h"
#include "rs_line.h"
#include "rs_math.h"
#include "rs_painter.h"
#include "rs_pen.h"

namespace {
// Polyline width (kai fork 2026-11-20, plantlib card librecad-factory-drawings step 57 ข): the segments in order -
// segment k starts at vertex k (RS_Polyline makes one line / arc per vertex, the closing one last)
std::vector<const RS_Entity*> widthSegments(const RS_EntityContainer& c) {
    std::vector<const RS_Entity*> segs;
    for (const RS_Entity* e: c) {
        if (e != nullptr && (e->rtti() == RS2::EntityLine || e->rtti() == RS2::EntityArc))
            segs.push_back(e);
    }
    return segs;
}

// world points along a segment, from its start: a line's two ends, an arc split so each chord sits well under a pixel
// from the arc at this zoom (pxPerUnit)
std::vector<RS_Vector> widthSegmentPoints(const RS_Entity* e, double pxPerUnit) {
    if (e->rtti() != RS2::EntityArc)
        return {e->getStartpoint(), e->getEndpoint()};
    const auto* a = static_cast<const RS_Arc*>(e);
    const double r = a->getRadius();
    const double sweep = a->getAngleLength();
    const int n = std::clamp(static_cast<int>(std::ceil(sweep * std::sqrt(std::max(1., r * pxPerUnit)))), 2, 720);
    const double dir = a->isReversed() ? -1. : 1.;
    std::vector<RS_Vector> pts;
    pts.reserve(n + 1);
    for (int i = 0; i <= n; ++i)
        pts.push_back(a->getCenter() + RS_Vector::polar(r, a->getAngle1() + dir * sweep * i / n));
    return pts;
}

// RS_Polyline::offset (kai fork, card librecad-factory-drawings step 181): one segment moved sideways, and where it
// starts and ends once it is joined to its neighbours
struct OffsetSegment {
    size_t source;                    // the segment it was made from
    std::unique_ptr<RS_Entity> moved; // nullptr: an arc whose radius is used up
    double turn = 0.;                 // line: 0, arc: 1 counterclockwise, -1 clockwise
    double size = 0.;                 // length of the moved line, angle of the arc
    double usedUp = 0.;               // moved == nullptr: at which part of the distance the radius was used up
    RS_Vector from, to;
    bool open = false;                // does not meet the next one: a line goes there
};

RS_Vector unitDirection(const RS_Entity& line) {
    const RS_Vector v = line.getEndpoint() - line.getStartpoint();
    return v / v.magnitude();
}

double cross(const RS_Vector& a, const RS_Vector& b) {
    return a.x * b.y - a.y * b.x;
}

/** size between from and to; 0 or less: the neighbours meet before the segment starts */
double joinedSize(const OffsetSegment& s) {
    if (s.turn == 0.)
        return RS_Vector::dotP(s.to - s.from, unitDirection(*s.moved));
    const RS_Vector center = s.moved->getCenter();
    const auto angle = [&](const RS_Vector& a, const RS_Vector& b) {
        return s.turn * std::remainder(center.angleTo(b) - center.angleTo(a), 2. * M_PI);
    };
    return s.size + angle(s.moved->getEndpoint(), s.to) - angle(s.moved->getStartpoint(), s.from);
}

/** lets a end and b start where they meet; false: they do not, both keep their ends */
bool joinOffset(OffsetSegment& a, OffsetSegment& b, double distance) {
    a.open = false;
    if (!a.moved || !b.moved)
        return true; // the one without a radius goes before the result is made
    a.to = a.moved->getEndpoint();
    b.from = b.moved->getStartpoint();
    const RS_Vector middle = (a.to + b.from) * 0.5;
    const double gap = a.to.distanceTo(b.from);
    const bool lines = a.turn == 0. && b.turn == 0.;
    bool meet = gap <= (lines ? 1e-6 : 1e-3) * distance; // tangent: an intersection would be ill-defined
    RS_Vector at = middle;
    if (!meet) {
        const RS_VectorSolutions all = RS_Information::getIntersection(a.moved.get(), b.moved.get());
        if (all.hasValid()) {
            at = all.getClosest(middle);
            meet = at.valid && at.distanceTo(middle) <= gap + (lines ? 100. : 10.) * distance;
        }
    }
    if (!meet && lines) { // one behind the other on the same line
        const RS_Vector u = unitDirection(*a.moved);
        at = middle;
        meet = RS_Vector::dotP(u, unitDirection(*b.moved)) > 0. && std::abs(cross(u, b.from - a.to)) <= 1e-6 * distance;
    }
    if (meet)
        a.to = b.from = at;
    a.open = !meet;
    return meet;
}

/** the side of the polyline coord is on: 1 left, -1 right of the way it runs, seen from the segment nearest to coord */
double offsetSide(const std::vector<const RS_Entity*>& segments, const RS_Vector& coord, bool closed) {
    size_t nearest = 0;
    double best = RS_MAXDOUBLE;
    RS_Vector foot;
    for (size_t i = 0; i < segments.size(); ++i) {
        const RS_Vector p = segments[i]->getNearestPointOnEntity(coord, true);
        const double d = p.valid ? p.distanceTo(coord) : RS_MAXDOUBLE;
        if (d < best) {
            best = d;
            nearest = i;
            foot = p;
        }
    }
    const RS_Entity* e = segments[nearest];
    const size_t n = segments.size();
    const RS_Vector v = coord - foot;
    // at a corner the side is that of the segment coord is farther beside
    const auto atCorner = [&](const RS_Entity* before, const RS_Entity* after) {
        const double c1 = cross(RS_Vector::polar(1., before->getDirection2() + M_PI), v);
        const double c2 = cross(RS_Vector::polar(1., after->getDirection1()), v);
        return (std::abs(c1) > std::abs(c2) ? c1 : c2) < 0. ? -1. : 1.;
    };
    if (foot.distanceTo(e->getStartpoint()) < RS_TOLERANCE && (nearest > 0 || closed))
        return atCorner(segments[(nearest + n - 1) % n], e);
    if (foot.distanceTo(e->getEndpoint()) < RS_TOLERANCE && (nearest + 1 < n || closed))
        return atCorner(e, segments[(nearest + 1) % n]);
    if (e->rtti() == RS2::EntityArc) {
        const auto* arc = static_cast<const RS_Arc*>(e);
        return (coord.distanceTo(arc->getCenter()) < arc->getRadius()) != arc->isReversed() ? 1. : -1.;
    }
    return cross(unitDirection(*e), coord - e->getStartpoint()) < 0. ? -1. : 1.;
}

/** the segment moved to its side; without moved when it is an arc that has no radius left there */
OffsetSegment moveSegment(const RS_Entity& e, size_t source, double side, double distance) {
    OffsetSegment s;
    s.source = source;
    if (e.rtti() == RS2::EntityArc) {
        const auto& arc = static_cast<const RS_Arc&>(e);
        s.turn = arc.isReversed() ? -1. : 1.;
        s.size = arc.getAngleLength();
        const double radius = arc.getRadius() - side * s.turn * distance;
        s.usedUp = arc.getRadius() / distance;
        if (radius <= 1e-6 * distance)
            return s;
        s.moved.reset(new RS_Arc(nullptr, RS_ArcData(arc.getCenter(), radius, arc.getAngle1(), arc.getAngle2(),
                                                     arc.isReversed())));
    } else {
        const RS_Vector u = unitDirection(e);
        const RS_Vector by = RS_Vector(-u.y, u.x) * (side * distance);
        s.moved.reset(new RS_Line(nullptr, e.getStartpoint() + by, e.getEndpoint() + by));
        s.size = e.getLength();
    }
    s.from = s.moved->getStartpoint();
    s.to = s.moved->getEndpoint();
    return s;
}

/** joins the segments and takes out those that have no room; false: nothing is left */
bool joinSegments(std::vector<OffsetSegment>& s, bool closed, double distance) {
    const auto joinAfter = [&](size_t i) { // with the next one; at the ends of an open polyline nothing to join
        if (i + 1 < s.size())
            return joinOffset(s[i], s[i + 1], distance);
        if (closed)
            return joinOffset(s[i], s[0], distance);
        s[i].open = false;
        if (s[i].moved)
            s[i].to = s[i].moved->getEndpoint();
        return true;
    };
    const auto enough = [&] {
        return closed ? s.size() > 2 || (s.size() == 2 && (s[0].turn != 0. || s[1].turn != 0.)) : !s.empty();
    };
    if (s.empty() || (closed && s.size() < 2)) // two lines, there and back, are a figure until one of them goes
        return false;
    for (size_t i = 0; i < s.size(); ++i)
        joinAfter(i);
    while (true) {
        // the one that runs out of room first
        size_t out = s.size();
        double first = RS_MAXDOUBLE;
        for (size_t i = 0; i < s.size(); ++i) {
            double part = s[i].usedUp;
            if (s[i].moved) {
                const double left = joinedSize(s[i]);
                if (left > 1e-9 * (s[i].turn == 0. ? distance : 1.))
                    continue;
                part = s[i].size / (s[i].size - left);
            }
            if (part < first) {
                first = part;
                out = i;
            }
        }
        if (out == s.size())
            return true;
        while (true) {
            s.erase(s.begin() + out);
            if (!enough())
                return false;
            if (!closed && out == 0) {
                if (s[0].moved)
                    s[0].from = s[0].moved->getStartpoint();
                break;
            }
            const size_t before = (out + s.size() - 1) % s.size();
            const size_t after = out % s.size();
            if (joinAfter(before) || (!closed && out == s.size()))
                break;
            if (s[before].turn != 0. || s[after].turn != 0.
                    || RS_Vector::dotP(unitDirection(*s[before].moved), unitDirection(*s[after].moved)) > 0.)
                break;
            // the two sides of a slot narrower than twice the distance: it is gone
            out = s[before].size < s[after].size ? before : after;
        }
    }
}
}

RS_PolylineData::RS_PolylineData(const RS_Vector& _startpoint,
				const RS_Vector& _endpoint,
				bool _closed):
	startpoint(_startpoint)
	,endpoint(_endpoint)
{

	if (_closed) {
		setFlag(RS2::FlagClosed);
	}
}

std::ostream& operator << (std::ostream& os,
								  const RS_PolylineData& pd) {
	os << "(" << pd.startpoint <<
	"/" << pd.endpoint <<
	")";
	return os;
}
/**
 * Constructor.
 */
RS_Polyline::RS_Polyline(RS_EntityContainer* parent)
	:RS_EntityContainer(parent, true)
	,closingEntity(nullptr)
	,nextBulge(0.)
{
}


/**
 * Constructor.
 * @param d Polyline data
 */
RS_Polyline::RS_Polyline(RS_EntityContainer* parent,
                         const RS_PolylineData& d)
		:RS_EntityContainer(parent, true)
		,data(d)
		,closingEntity(nullptr)
		,nextBulge(0.)
{
	calculateBorders();
}

RS_Entity* RS_Polyline::clone() const {
	RS_Polyline* p = new RS_Polyline(*this);
	p->setOwner(isOwner());
	p->initId();
	p->detach();
	return p;
}

/**
 * Removes the last vertex of this polyline.
 */
void RS_Polyline::removeLastVertex() {
		RS_Entity* l = last();
		if (l) {
				removeEntity(l);
				l = last();
				if (l) {
						if (l->isAtomic()) {
								data.endpoint = l->getEndpoint();
                        }
                        else {
                                RS_DEBUG->print(RS_Debug::D_WARNING,
                                        "RS_Polyline::removeLastVertex: "
                                        "polyline contains non-atomic entity");
                        }
                }
        }
}


/**
 * Adds a vertex from the endpoint of the last segment or
 * from the startpoint of the first segment to 'v' or
 * sets the startpoint to the point 'v'.
 *
 * The very first vertex added with this method is the startpoint.
 *
 * @param v vertex coordinate to be added
 * @param bulge The bulge of the arc or 0 for a line segment (see DXF documentation)
 * @param prepend true: prepend at start instead of append at end
 *
 * @return Pointer to the entity that was added or nullptr if this
 *         was the first vertex added.
 */
RS_Entity* RS_Polyline::addVertex(const RS_Vector& v, double bulge, bool prepend) {

	RS_Entity* entity=nullptr;
    //static double nextBulge = 0.0;

    // very first vertex:
    if (!data.startpoint.valid) {
        data.startpoint = data.endpoint = v;
        nextBulge = bulge;
    }

    // consequent vertices:
    else {
        // add entity to the polyline:
        std::unique_ptr<RS_Entity> vertex = createVertex(v, nextBulge, prepend);
        entity = vertex.get();
        if (entity != nullptr) {
            if (!prepend) {
                RS_EntityContainer::addEntity(entity);
                data.endpoint = v;
            } else {
                RS_EntityContainer::insertEntity(0, entity);
                data.startpoint = v;
            }
            vertex.release();
        }
        nextBulge = bulge;
        endPolyline();
    }
    return entity;
}


/**
 * Appends a vertex list from the endpoint of the last segment
 * sets the startpoint to the first point if not exist.
 *
 * The very first vertex added with this method is the startpoint if not exists.
 *
 * @param vl list of vertexs coordinate to be added
 * @param Pair are RS_Vector of coord and the bulge of the arc or 0 for a line segment (see DXF documentation)
 *
 * @return None
 */
void RS_Polyline::appendVertexs(const std::vector< std::pair<RS_Vector, double> >& vl) {
	RS_Entity* entity=nullptr;
    //static double nextBulge = 0.0;
	if (!vl.size()) return;
	size_t idx = 0;
    // very first vertex:
    if (!data.startpoint.valid) {
		data.startpoint = data.endpoint = vl.at(idx).first;
        nextBulge = vl.at(idx++).second;
    }

    // consequent vertices:
    for (; idx< vl.size();idx++){
        std::unique_ptr<RS_Entity> vertex = createVertex(vl.at(idx).first, nextBulge, false);
        data.endpoint = vertex->getEndpoint();
        entity=vertex.get();
        vertex.release();
        RS_EntityContainer::addEntity(entity);
        nextBulge = vl.at(idx).second;
    }

    endPolyline();
}


/**
 * Creates a vertex from the endpoint of the last element or
 * sets the startpoint to the point 'v'.
 *
 * The very first vertex added is the starting point.
 *
 * @param v vertex coordinate
 * @param bulge The bulge of the arc (see DXF documentation)
 * @param prepend true: Prepend instead of append at end
 *
 * @return Pointer to the entity that was created or nullptr if this
 *         was the first vertex added.
 */
std::unique_ptr<RS_Entity> RS_Polyline::createVertex(const RS_Vector& v, double bulge, bool prepend) {

    std::unique_ptr<RS_Entity> entity;

    RS_DEBUG->print("RS_Polyline::createVertex: %f/%f to %f/%f bulge: %f",
                    data.endpoint.x, data.endpoint.y, v.x, v.y, bulge);

    // create line for the polyline:
    if (std::abs(bulge)<RS_TOLERANCE || std::abs(bulge) >= RS_MAXDOUBLE) {
        entity = std::make_unique<RS_Line>(this,
                                           prepend ? v : data.endpoint,
                                           prepend ? data.startpoint : v);
        entity->setSelected(isSelected());
        entity->setPen(RS_Pen(RS2::FlagInvalid));
        entity->setLayer(nullptr);
    } else {
        // create arc for the polyline:
        bool reversed = std::signbit(bulge);
        double alpha = std::atan(std::abs(bulge)) * 4.0;

        RS_Vector start = prepend ? data.startpoint : data.endpoint;
        RS_Vector middle = (start + v)/2.0;
        double dist=start.distanceTo(v)/2.0;
        double angle=start.angleTo(v);

        // alpha can't be 0.0 at this point
        double const radius = std::abs(dist / std::sin(alpha/2.0));

        double const wu = std::abs(radius*radius - dist*dist);
        double angleNew = reversed ? angle - M_PI_2 : angle + M_PI_2;
        double h = (std::abs(alpha)>M_PI) ? -std::sqrt(wu) : std::sqrt(wu);

        RS_Vector center = RS_Vector::polar(h, angleNew);
        center += middle;
        double a1 = center.angleTo(prepend ? v : data.endpoint);
        double a2 = center.angleTo(prepend ? data.startpoint : v);

        RS_ArcData const d(center, radius,
                     a1, a2,
                     reversed);

        entity = std::make_unique<RS_Arc>(this, d);
        entity->setSelected(isSelected());
        entity->setPen(RS_Pen(RS2::FlagInvalid));
        entity->setLayer(nullptr);
    }

    return entity;
}


/**
 * Ends polyline and adds the last entity if the polyline is closed
 */
void RS_Polyline::endPolyline() {
        RS_DEBUG->print("RS_Polyline::endPolyline");

    if (isClosed()) {
                RS_DEBUG->print("RS_Polyline::endPolyline: adding closing entity");

        // remove old closing entity:
		if (closingEntity) {
            removeEntity(closingEntity);
        }

        // add closing entity to the polyline:
        std::unique_ptr<RS_Entity> vertex = createVertex(data.startpoint, nextBulge);
        closingEntity = vertex.get();
        vertex.release();
		if (closingEntity && closingEntity->getLength()>1.0E-4) {
            RS_EntityContainer::addEntity(closingEntity);
            //data.endpoint = data.startpoint;
        }
    }
    calculateBorders();
}

//RLZ: rewrite this:
void RS_Polyline::setClosed(bool cl, double bulge) {
    Q_UNUSED(bulge);
    bool areClosed = isClosed();
    setClosed(cl);
    if (isClosed()) {
        endPolyline();
    } else if (areClosed){
        removeLastVertex();
    }
}

/** sets a new start point of the polyline */
void RS_Polyline::setStartpoint(RS_Vector const& v) {
	data.startpoint = v;
	if (!data.endpoint.valid) {
		data.endpoint = v;
	}
}

/** @return Start point of the entity */
RS_Vector RS_Polyline::getStartpoint() const {
	return data.startpoint;
}

/** sets a new end point of the polyline */
void RS_Polyline::setEndpoint(RS_Vector const& v) {
	data.endpoint = v;
}

void RS_Polyline::setLayer(const QString& name) {
    RS_Entity::setLayer(name);
    // set layer for sub-entities
    for (auto *e : entities) {
        e->setLayer(layer);
    }
}

void RS_Polyline::setLayer(RS_Layer* l) {
    layer = l;
    // set layer for sub-entities
    for (auto *e : entities) {
        e->setLayer(layer);
    }
}

/** @return End point of the entity */
RS_Vector RS_Polyline::getEndpoint() const {
	return data.endpoint;
}

/**
 * @return The bulge of the closing entity.
 */
double RS_Polyline::getClosingBulge() const{
	if (isClosed()) {
		RS_Entity const* e = last();
		if (e && e->rtti()==RS2::EntityArc) {
			return static_cast<RS_Arc const*>(e)->getBulge();
		}
	}

	return 0.0;
}

bool RS_Polyline::isClosed() const {
	return data.getFlag(RS2::FlagClosed);
}

void RS_Polyline::setClosed(bool cl) {
	if (cl) {
		data.setFlag(RS2::FlagClosed);
	}
	else {
		data.delFlag(RS2::FlagClosed);
	}
}

/**
 * Sets the polylines start and endpoint to match the first and last vertex.
 */
void RS_Polyline::updateEndpoints() {
    const RS_Entity* e1 = first();
    const RS_Entity* e2 = last();
    if (e1 && e1->isAtomic()) {
        setStartpoint(e1->getStartpoint());
    }
    if (e2 && e2->isAtomic()) {
        // closed: the last segment goes back to the start, the last vertex is where it begins
        setEndpoint(isClosed() && count() > 1 ? e2->getStartpoint() : e2->getEndpoint());
    }
}



/**
 * Reimplementation of the addEntity method for a normal container.
 * This reimplementation deletes the given entity!
 *
 * To add entities use addVertex() or addSegment() instead.
 */
void RS_Polyline::addEntity(RS_Entity* /*entity*/) {
    RS_DEBUG->print(RS_Debug::D_WARNING, "RS_Polyline::addEntity:"
					" should never be called\n"
					"use addVertex() or addSegment() instead"
					);
	assert(false);
}


/**
 * Adds a segment to the polyline.
 */
/*void RS_Polyline::addSegment(RS_Entity* entity) {
        RS_EntityContainer::addEntity(entity);
        // TODO: reorder and check polyline
}*/



RS_VectorSolutions RS_Polyline::getRefPoints() const{
	RS_VectorSolutions ret{{data.startpoint}};
	for(auto e: *this){
		if (e->isAtomic()) {
			ret.push_back(e->getEndpoint());
		}
	}

    ret.push_back( data.endpoint);

    return ret;
}

RS_Vector RS_Polyline::getNearestRef( const RS_Vector& coord,
                                      double* dist /*= nullptr*/) const
{
    // override the RS_EntityContainer method
    // use RS_Entity instead for vertex dragging
    return RS_Entity::getNearestRef( coord, dist);
}

RS_Vector RS_Polyline::getNearestSelectedRef( const RS_Vector& coord,
                                              double* dist /*= nullptr*/) const
{
    // override the RS_EntityContainer method
    // use RS_Entity instead for vertex dragging
    return RS_Entity::getNearestSelectedRef( coord, dist);
}

/*
void RS_Polyline::reorder() {
        // current point:
        RS_Vector cp;

        bool done = false;
        do {

        } while(!done);
}
*/


/**
  * Moves the polyline sideways: every segment by distance, joined where the neighbours meet. A segment that has no room
  * left (a fillet smaller than the distance, a short side inside) goes and its neighbours are joined; segments of no
  * length are left out; neighbours that do not meet get a line between them. A part of the result may still cross
  * another part of it.
  *
  *@ coord, indicate direction of offset
  *@ distance of offset
  *@return false: not possible, the polyline is as before
  */
bool RS_Polyline::offset(const RS_Vector& coord, const double& distance){
    const double by = std::abs(distance);
    if (by < RS_TOLERANCE)
        return true;
    std::vector<const RS_Entity*> segments;
    std::vector<size_t> source;
    size_t index = 0;
    for (const RS_Entity* e: *this) {
        if (e->rtti() != RS2::EntityLine && e->rtti() != RS2::EntityArc)
            return false;
        if (e->getLength() > std::max(1e-6 * by, RS_TOLERANCE)) {
            segments.push_back(e);
            source.push_back(index);
        }
        ++index;
    }
    if (segments.empty())
        return false;

    const double side = offsetSide(segments, coord, isClosed());
    std::vector<OffsetSegment> moved;
    for (size_t i = 0; i < segments.size(); ++i)
        moved.push_back(moveSegment(*segments[i], source[i], side, by));
    if (!joinSegments(moved, isClosed(), by))
        return false;
    for (const OffsetSegment& s: moved) {
        if (s.turn != 0. && joinedSize(s) > 2. * M_PI - RS_TOLERANCE_ANGLE)
            return false;
    }

    const bool hasWidths = data.widths.size() == widthVertexCount();
    std::vector<std::pair<double, double>> widths;
    clear();
    closingEntity = nullptr;
    data.startpoint = data.endpoint = moved.front().from;
    const auto add = [this](const RS_Vector& to, double bulge) {
        RS_EntityContainer::addEntity(createVertex(to, bulge).release());
        data.endpoint = to;
    };
    for (size_t i = 0; i < moved.size(); ++i) {
        const OffsetSegment& s = moved[i];
        const OffsetSegment& next = moved[(i + 1) % moved.size()];
        add(s.to, s.turn * std::tan(joinedSize(s) / 4.));
        if (hasWidths)
            widths.push_back(data.widths[s.source]);
        if (s.open) {
            add(next.from, 0.);
            if (hasWidths)
                widths.emplace_back(data.widths[s.source].second, data.widths[next.source].first);
        }
    }
    if (hasWidths && !isClosed())
        widths.push_back(data.widths.back());
    data.widths = widths;
    if (isClosed())
        closingEntity = last();
    updateEndpoints();
    calculateBorders();
    return true;
}

void RS_Polyline::move(const RS_Vector& offset) {
    RS_EntityContainer::move(offset);
    data.startpoint.move(offset);
    data.endpoint.move(offset);
    calculateBorders();
}



void RS_Polyline::rotate(const RS_Vector& center, const double& angle) {
    rotate(center, RS_Vector(angle));
}


void RS_Polyline::rotate(const RS_Vector& center, const RS_Vector& angleVector) {
    RS_EntityContainer::rotate(center, angleVector);
    data.startpoint.rotate(center, angleVector);
    data.endpoint.rotate(center, angleVector);
    calculateBorders();
}



void RS_Polyline::scale(const RS_Vector& center, const RS_Vector& factor) {
    RS_EntityContainer::scale(center, factor);
    data.startpoint.scale(center, factor);
    data.endpoint.scale(center, factor);
    // widths scale with the drawing (AutoCAD SCALE; a block inserted at a scale) - one factor: a band has no direction
    const double f = std::sqrt(std::abs(factor.x * factor.y));
    data.constWidth *= f;
    for (auto& w: data.widths) {
        w.first *= f;
        w.second *= f;
    }
    calculateBorders();
}



void RS_Polyline::mirror(const RS_Vector& axisPoint1, const RS_Vector& axisPoint2) {
    RS_EntityContainer::mirror(axisPoint1, axisPoint2);
    data.startpoint.mirror(axisPoint1, axisPoint2);
    data.endpoint.mirror(axisPoint1, axisPoint2);
    calculateBorders();
}



void RS_Polyline::moveRef(const RS_Vector& ref, const RS_Vector& offset) {
        RS_EntityContainer::moveRef(ref, offset);
    if (ref.distanceTo(data.startpoint)<1.0e-4) {
       data.startpoint.move(offset);
    }
    if (ref.distanceTo(data.endpoint)<1.0e-4) {
       data.endpoint.move(offset);
    }
    calculateBorders();
    //update();
}

void RS_Polyline::revertDirection() {
	RS_EntityContainer::revertDirection();
	// closed: the start point stays the start point
	updateEndpoints();
	// per-vertex widths follow the vertex order: kept only when they are all the same (the order does not matter)
	if (!data.widths.empty() && std::any_of(data.widths.begin(), data.widths.end(),
	                                        [&](const auto& w) { return w != data.widths.front(); }))
		data.widths.clear();
}

void RS_Polyline::stretch(const RS_Vector& firstCorner,
                          const RS_Vector& secondCorner,
                          const RS_Vector& offset) {

    RS_EntityContainer::stretch(firstCorner, secondCorner, offset);
    updateEndpoints();
    calculateBorders();
}


/**
 * Slightly optimized drawing for polylines.
 */
void RS_Polyline::draw(RS_Painter* painter,RS_GraphicView* view, double& /*patternOffset*/) {

    if (painter == nullptr || view == nullptr)
	    return;
    if (hasWidth())
        drawWidth(painter, view);
    // Issue #2326, directly draw entities, as RS_Painter::drawPolyline() may have precision issues
    double offset = 0.;
    for(RS_Entity* e: std::as_const(*this)) {
        if (e != nullptr)
            e->draw(painter, view, offset);
    }
}




size_t RS_Polyline::widthVertexCount() const {
    return widthSegments(*this).size() + (isClosed() ? 0 : 1);
}

bool RS_Polyline::hasWidth() const {
    if (data.constWidth > 0.)
        return true;
    if (data.widths.empty() || data.widths.size() != widthVertexCount())
        return false;
    return std::any_of(data.widths.begin(), data.widths.end(),
                       [](const auto& w) { return w.first > 0. || w.second > 0.; });
}

void RS_Polyline::setWidthFrom(const RS_Polyline& other) {
    const auto from = other.data.widths; // other may be this one
    data.constWidth = other.data.constWidth;
    data.widths.clear();
    if (from.empty() || data.constWidth > 0.)
        return;
    const double w = from.front().first;
    if (std::all_of(from.begin(), from.end(), [w](const auto& p) { return p.first == w && p.second == w; }))
        data.constWidth = w;
    else if (from.size() == widthVertexCount())
        data.widths = from;
}

void RS_Polyline::setWidthFromSplit(const RS_Polyline& other, size_t k, double t) {
    setWidthFrom(other);
    const auto& from = other.data.widths;
    if (data.constWidth > 0. || k == 0 || k > from.size() || from.size() + 1 != widthVertexCount())
        return;
    data.widths = from;
    const auto w = from[k - 1];
    const double middle = w.first + (w.second - w.first) * t;
    data.widths[k - 1].second = middle;
    data.widths.insert(data.widths.begin() + k, {middle, w.second});
}

std::pair<double, double> RS_Polyline::segmentWidth(size_t k) const {
    if (data.constWidth > 0.)
        return {data.constWidth, data.constWidth};
    if (k < data.widths.size())
        return data.widths[k];
    return {0., 0.};
}

/**
 * Polyline width (kai fork 2026-11-20, plantlib card librecad-factory-drawings step 57 ข - user "ทำทาง ข"): LibreCAD
 * read no width, so a donut junction dot was a hollow ring and a wide border a thin line. The band is filled with the
 * pen colour (selected / highlighted too) before the centre line, the way RS_Hatch fills a solid hatch. One width all
 * along: one stroked path - flat ends at the end vertices and mitred joints, as AutoCAD draws it. Widths that change
 * (tapers, per-segment widths): each segment its own band, the width linear along it (no joint between them).
 * Gotchas: the borders stay the centre line's (zoom to extents can cut half a band); a linetype does not dash the band.
 */
void RS_Polyline::drawWidth(RS_Painter* painter, RS_GraphicView* view) const {
    // dxf-tools dwgtask.py looks for this text in the LibreCAD.exe that runs it: a build that draws polyline widths
    // gets no width fills from dwg2lc.py (--no-widthfill, card step 57). Printed at debug level only - used, so the
    // linker keeps it.
    static bool marked = false;
    if (!marked) {
        RS_DEBUG->print(RS_Debug::D_DEBUGGING, "KAI-FEATURE:polyline-width");
        marked = true;
    }
    const auto segs = widthSegments(*this);
    if (segs.empty())
        return;
    const double px = view->toGuiDX(1.0);
    auto gui = [view](const RS_Vector& v) {
        const RS_Vector g = view->toGui(v);
        return QPointF(g.x, g.y);
    };
    const auto w0 = segmentWidth(0);
    bool uniform = true;
    for (size_t k = 0; k < segs.size() && uniform; ++k) {
        const auto w = segmentWidth(k);
        uniform = std::abs(w.first - w0.first) < RS_TOLERANCE && std::abs(w.second - w0.first) < RS_TOLERANCE;
    }
    const RS_Pen pen = painter->getPen();
    const QBrush brush = painter->brush();
    painter->setBrush(pen.getColor());
    painter->disablePen();
    if (uniform) {
        if (w0.first > 0.) {
            QPainterPath line;
            for (size_t k = 0; k < segs.size(); ++k) {
                const auto pts = widthSegmentPoints(segs[k], px);
                for (size_t i = 0; i < pts.size(); ++i) {
                    if (k == 0 && i == 0)
                        line.moveTo(gui(pts[i]));
                    else if (i > 0)
                        line.lineTo(gui(pts[i]));
                }
            }
            if (isClosed())
                line.closeSubpath();
            QPainterPathStroker stroker;
            stroker.setWidth(w0.first * px);
            stroker.setCapStyle(Qt::FlatCap);
            stroker.setJoinStyle(Qt::MiterJoin);
            stroker.setMiterLimit(50.);
            QPainterPath band = stroker.createStroke(line);
            band.setFillRule(Qt::WindingFill);
            painter->drawPath(band);
        }
    } else {
        for (size_t k = 0; k < segs.size(); ++k) {
            const auto w = segmentWidth(k);
            if (w.first <= 0. && w.second <= 0.)
                continue;
            const auto pts = widthSegmentPoints(segs[k], px);
            std::vector<double> along(pts.size(), 0.);
            for (size_t i = 1; i < pts.size(); ++i)
                along[i] = along[i - 1] + pts[i].distanceTo(pts[i - 1]);
            const double len = along.back();
            if (len <= RS_TOLERANCE)
                continue;
            const bool arc = segs[k]->rtti() == RS2::EntityArc;
            const RS_Vector c = arc ? static_cast<const RS_Arc*>(segs[k])->getCenter() : RS_Vector(0., 0.);
            const RS_Vector d = pts.back() - pts.front();
            const RS_Vector nLine = RS_Vector(-d.y, d.x).normalized();
            QPolygonF left, right;
            for (size_t i = 0; i < pts.size(); ++i) {
                const RS_Vector n = arc ? (pts[i] - c).normalized() : nLine;
                const double half = 0.5 * (w.first + (w.second - w.first) * along[i] / len);
                left << gui(pts[i] + n * half);
                right.prepend(gui(pts[i] - n * half));
            }
            QPainterPath band;
            band.addPolygon(left + right);
            band.closeSubpath();
            band.setFillRule(Qt::WindingFill);
            painter->drawPath(band);
        }
    }
    painter->setBrush(brush);
    painter->setPen(pen);
}


/**
 * Dumps the point's data to stdout.
 */
std::ostream& operator << (std::ostream& os, const RS_Polyline& l) {
    os << " Polyline: " << l.getData() << " {\n";

    os << (RS_EntityContainer&)l;

    os << "\n}\n";

    return os;
}

