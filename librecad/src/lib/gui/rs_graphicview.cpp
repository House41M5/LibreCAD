/****************************************************************************
**
** This file is part of the LibreCAD project, a 2D CAD program
**
** Copyright (C) 2015 A. Stebich (librecad@mail.lordofbikes.de)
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
#include<climits>
#include<cmath>

#include <QApplication>
#include <QDesktopWidget>
#include <QAction>
#include <QMouseEvent>
#include <QtAlgorithms>
#include "rs_graphicview.h"

#include "lc_linetypes.h"
#include "lc_shxshapes.h"
#include "rs_arc.h"
#include "rs_circle.h"
#include "rs_ellipse.h"
#include "rs_polyline.h"
#include "rs_spline.h"
#include "lc_splinepoints.h"

#include "rs_color.h"
#include "rs_debug.h"
#include "rs_dialogfactory.h"
#include "rs_eventhandler.h"
#include "rs_filterdxfrw.h"
#include "rs_graphic.h"
#include "rs_grid.h"
#include "rs_line.h"
#include "rs_linetypepattern.h"
#include "rs_math.h"
#include "rs_painter.h"
#include "rs_snapper.h"
#include "rs_settings.h"
#include "rs_units.h"

#ifdef EMU_C99
#include "emu_c99.h"
#endif

struct RS_GraphicView::ColorData {
    /** background color (any color) */
    RS_Color background;
    /** foreground color (black or white) */
    RS_Color foreground;
    /** grid color */
    RS_Color gridColor = Qt::gray;
    /** meta grid color */
    RS_Color metaGridColor;
    /** selected color */
    RS_Color selectedColor;
    /** highlighted color */
    RS_Color highlightedColor;
    /** Start handle color */
    RS_Color startHandleColor;
    /** Intermediate (not start/end vertex) handle color */
    RS_Color handleColor;
    /** End handle color */
    RS_Color endHandleColor;

    /** Relative-zero marker color */
    RS_Color relativeZeroColor;

    /* Relative-zero hidden state */
    bool hideRelativeZero = false;
};

namespace {
/**
 * DXF linetype pattern (group 49: + dash, - gap, 0 dot) in device pixels as alternating
 * dash, gap, ... starting with a dash. Empty = draw solid: no gaps, or the whole pattern
 * under 3 pixels (AutoCAD's dashes are just as unreadable there and look solid).
 */
QVector<double> dxfScreenPattern(const std::vector<double>& pattern, double pxPerUnit)
{
    QVector<double> runs;
    bool lastDash = false;
    double total = 0.;
    for (double d: pattern) {
        const bool dash = d >= 0.;
        const double len = std::abs(d) * pxPerUnit;
        total += len;
        if (!runs.isEmpty() && dash == lastDash)
            runs.back() += len;
        else
            runs.push_back(len);
        lastDash = dash;
    }
    if (runs.size() < 2 || !(total >= 3.))
        return {};
    const bool firstDash = pattern.front() >= 0.;
    if (runs.size() % 2 == 1) {
        // same kind at both ends: one run across the pattern's end
        if (firstDash) {
            runs.front() += runs.back();
            runs.pop_back();
        } else {
            runs.back() += runs.front();
            runs.pop_front();
        }
    } else if (!firstDash) {
        runs.push_back(runs.front());
        runs.pop_front();
    }
    if (runs.size() < 2)
        return {};
    for (int i = 0; i < runs.size(); i += 2)
        runs[i] = std::max(runs[i], 1.);    // dots
    return runs;
}
}

struct RS_GraphicView::DrawPass {
    RS_Graphic* graphic = nullptr;
    double unitFactor = 1.;
    double widthFactor = 1.;
    double toMillimeter = 1.;
    double ltscale = 1.;
    bool hasLineTypes = false;
    bool hasShapes = false;     // a linetype with shapes or texts: they reach outside the line

    // the last linetype looked up and its dashes on the screen: neighbours in a drawing mostly share them
    QString name;
    const RS_Graphic::DxfLineType* lineType = nullptr;
    const RS_Graphic::DxfLineType* patternOf = nullptr;
    double patternPixels = 0.;
    QVector<double> pattern;

    // the last entity that got a solid pen, neither selected nor highlighted: the next one with the same parent, layer
    // and own pen gets the same while nobody else has changed the pen of the painter (the lines of a hatch ...)
    struct {
        bool valid = false;
        unsigned penChanges = 0;
        const RS_EntityContainer* parent = nullptr;
        const RS_Layer* layer = nullptr;
        RS_Pen own;
    } last;
};

/**
 * Constructor.
 */
RS_GraphicView::RS_GraphicView(QWidget* parent, Qt::WindowFlags f)
    :QWidget(parent, f)
	,eventHandler{new RS_EventHandler{this}}
    , m_colorData{std::make_unique<ColorData>()}
    ,grid{std::make_unique<RS_Grid>(this)}
    ,defaultSnapMode{std::make_unique<RS_SnapMode>()}
	,drawingMode(RS2::ModeFull)
	,savedViews(16)
    ,previousViewTime{std::make_unique<QDateTime>(QDateTime::currentDateTime())}
{
    RS_SETTINGS->beginGroup("Colors");
    RS_GraphicView::setBackground(QColor(RS_SETTINGS->readEntry("/background", RS_Settings::background)));
    setGridColor(QColor(RS_SETTINGS->readEntry("/grid", RS_Settings::grid)));
    setMetaGridColor(QColor(RS_SETTINGS->readEntry("/meta_grid", RS_Settings::meta_grid)));
    setSelectedColor(QColor(RS_SETTINGS->readEntry("/select", RS_Settings::select)));
    setHighlightedColor(QColor(RS_SETTINGS->readEntry("/highlight", RS_Settings::highlight)));
    setStartHandleColor(QColor(RS_SETTINGS->readEntry("/start_handle", RS_Settings::start_handle)));
    setHandleColor(QColor(RS_SETTINGS->readEntry("/handle", RS_Settings::handle)));
    setEndHandleColor(QColor(RS_SETTINGS->readEntry("/end_handle", RS_Settings::end_handle)));
    setRelativeZeroColor(QColor(RS_SETTINGS->readEntry("/relativeZeroColor", RS_Settings::relativeZeroColor)));

    RS_SETTINGS->endGroup();

    auto groupGuide = RS_SETTINGS->beginGroupGuard("/Appearance");
    m_colorData->hideRelativeZero = RS_SETTINGS->readNumEntry("/hideRelativeZero", 0);
}

RS_GraphicView::~RS_GraphicView()
{
    qDeleteAll(overlayEntities);
}

/**
 * Must be called by any derived class in the destructor.
 */
void RS_GraphicView::cleanUp() {
	m_bIsCleanUp=true;
}

/**
 * Sets the pointer to the graphic which contains the entities
 * which are visualized by this widget.
 */
void RS_GraphicView::setContainer(RS_EntityContainer* container) {
	this->container = container;
	//adjustOffsetControls();
}



/**
 * Sets the zoom factor in X for this visualization of the graphic.
 */
void RS_GraphicView::setFactorX(double f) {
	if (!zoomFrozen) {
        factor.x = std::abs(f);
	}
}



/**
 * Sets the zoom factor in Y for this visualization of the graphic.
 */
void RS_GraphicView::setFactorY(double f) {
	if (!zoomFrozen) {
        factor.y = std::abs(f);
	}
}

/**
 * @return @p v as an offset. Out of the range of int a conversion is
 * undefined, so the value is first brought within half that range, which
 * leaves room for the sums made with offsets. Not a number gives the lower end.
 */
int RS_GraphicView::toOffset(double v) {
	const double limit = INT_MAX/2;
	return static_cast<int>(v > -limit ? std::min(v, limit) : -limit);
}

void RS_GraphicView::setOffset(int ox, int oy) {
	//    DEBUG_HEADER
	//    RS_DEBUG->print(/*RS_Debug::D_WARNING, */"set offset from (%d, %d) to (%d, %d)", getOffsetX(), getOffsetY(), ox, oy);
	setOffsetX(ox);
	setOffsetY(oy);
}

/**
 * @return true if the grid is switched on.
 */
bool RS_GraphicView::isGridOn() const{
	if (container) {
        RS_Graphic* graphic = container->getGraphic();
        if (graphic != nullptr) {
            return graphic->isGridOn();
		}
	}
	return true;
}

/**
 * @return true if the grid is isometric
 *
 *@Author: Dongxu Li
 */
bool RS_GraphicView::isGridIsometric() const{
	return grid->isIsometric();
}


void RS_GraphicView::setCrosshairType(RS2::CrosshairType chType){
	grid->setCrosshairType(chType);
}

RS2::CrosshairType RS_GraphicView::getCrosshairType() const{
	return grid->getCrosshairType();
}

/**
 * Centers the drawing in x-direction.
 */
void RS_GraphicView::centerOffsetX() {
	if (container && !zoomFrozen) {
		offsetX = toOffset(((getWidth()-borderLeft-borderRight)
						 - (container->getSize().x*factor.x))/2.0
						- (container->getMin().x*factor.x)) + borderLeft;
	}
}



/**
 * Centers the drawing in y-direction.
 */
void RS_GraphicView::centerOffsetY() {
	if (container && !zoomFrozen) {
		offsetY = toOffset((getHeight()-borderTop-borderBottom
						 - (container->getSize().y*factor.y))/2.0
						- (container->getMin().y*factor.y)) + borderBottom;
	}
}



/**
 * Centers the given coordinate in the view in x-direction.
 */
void RS_GraphicView::centerX(double v) {
	if (!zoomFrozen) {
		offsetX = toOffset((v*factor.x)
						- (double)(getWidth()-borderLeft-borderRight)/2.0);
	}
}



/**
 * Centers the given coordinate in the view in y-direction.
 */
void RS_GraphicView::centerY(double v) {
	if (!zoomFrozen) {
		offsetY = toOffset((v*factor.y)
						- (double)(getHeight()-borderTop-borderBottom)/2.0);
	}
}

/**
 * @return Current action or nullptr.
 */
RS_ActionInterface* RS_GraphicView::getDefaultAction() {
	if (eventHandler) {
		return eventHandler->getDefaultAction();
	} else {
        return nullptr;
	}
}



/**
 * Sets the default action of the event handler.
 */
void RS_GraphicView::setDefaultAction(RS_ActionInterface* action) {
	if (eventHandler) {
		eventHandler->setDefaultAction(action);
	}
}



/**
 * @return Current action or nullptr.
 */
RS_ActionInterface* RS_GraphicView::getCurrentAction() {
	if (eventHandler) {
		return eventHandler->getCurrentAction();
	} else {
        return nullptr;
	}
}



/**
 * Sets the current action of the event handler.
 */
void RS_GraphicView::setCurrentAction(RS_ActionInterface* action) {
	if (eventHandler) {
		eventHandler->setCurrentAction(action);
	}
}


/**
 * Kills all running selection actions. Called when a selection action
 * is launched to reduce confusion.
 */
void RS_GraphicView::killSelectActions() {
	if (eventHandler) {
		eventHandler->killSelectActions();
	}
}



/**
 * Kills all running actions.
 */
void RS_GraphicView::killAllActions() {
	if (eventHandler) {
		eventHandler->killAllActions();
	}
}



/**
 * Go back in menu or current action.
 */
void RS_GraphicView::back()
{
	if (eventHandler && eventHandler->hasAction())
    {
		eventHandler->back();
    }
}

/**
 * Go forward with the current action.
 */
void RS_GraphicView::enter() {
	if (eventHandler && eventHandler->hasAction()) {
		eventHandler->enter();
	}
}

/**
 * Called by the actual GUI class which implements a command line.
 */
void RS_GraphicView::commandEvent(RS_CommandEvent* e) {
	if (eventHandler) {
		eventHandler->commandEvent(e);
	}
}

/**
 * Enables coordinate input in the command line.
 */
void RS_GraphicView::enableCoordinateInput() {
	if (eventHandler) {
		eventHandler->enableCoordinateInput();
	}
}



/**
 * Disables coordinate input in the command line.
 */
void RS_GraphicView::disableCoordinateInput() {
	if (eventHandler) {
		eventHandler->disableCoordinateInput();
	}
}



/**
 * zooms in by factor f
 */
void RS_GraphicView::zoomIn(double f, const RS_Vector& center) {

	if (f<1.0e-6) {
		RS_DEBUG->print(RS_Debug::D_WARNING,
						"RS_GraphicView::zoomIn: invalid factor");
		return;
	}

    RS_Vector c = center;
    if (!c.valid) {
        //find mouse position
        c= getMousePosition();
    }

	zoomWindow(
				toGraph(0, 0)
				.scale(c, RS_Vector(1.0/f,1.0/f)),
				toGraph(getWidth(), getHeight())
				.scale(c, RS_Vector(1.0/f,1.0/f)));

	//adjustOffsetControls();
	//adjustZoomControls();
	// updateGrid();
	redraw();
}



/**
 * zooms in by factor f in x
 */
void RS_GraphicView::zoomInX(double f) {
	factor.x*=f;
	offsetX=toOffset((offsetX-getWidth()/2)*f)+getWidth()/2;
	adjustOffsetControls();
	adjustZoomControls();
	// updateGrid();
	redraw();
}



/**
 * zooms in by factor f in y
 */
void RS_GraphicView::zoomInY(double f) {
	factor.y*=f;
	offsetY=toOffset((offsetY-getHeight()/2)*f)+getHeight()/2;
	adjustOffsetControls();
	adjustZoomControls();
	//    updateGrid();
	redraw();
}



/**
 * zooms out by factor f
 */
void RS_GraphicView::zoomOut(double f, const RS_Vector& center) {
	if (f<1.0e-6) {
		RS_DEBUG->print(RS_Debug::D_WARNING,
						"RS_GraphicView::zoomOut: invalid factor");
		return;
	}
	zoomIn(1/f, center);
}



/**
 * zooms out by factor f in x
 */
void RS_GraphicView::zoomOutX(double f) {
	if (f<1.0e-6) {
		RS_DEBUG->print(RS_Debug::D_WARNING,
						"RS_GraphicView::zoomOutX: invalid factor");
		return;
	}
	factor.x/=f;
	offsetX=toOffset(offsetX/f);
	adjustOffsetControls();
	adjustZoomControls();
	//    updateGrid();
	redraw();
}



/**
 * zooms out by factor f y
 */
void RS_GraphicView::zoomOutY(double f) {
	if (f<1.0e-6) {
		RS_DEBUG->print(RS_Debug::D_WARNING,
						"RS_GraphicView::zoomOutY: invalid factor");
		return;
	}
	factor.y/=f;
	offsetY=toOffset(offsetY/f);
	adjustOffsetControls();
	adjustZoomControls();
	//    updateGrid();
	redraw();
}

/**
 * performs autozoom
 *
 * @param axis include axis in zoom
 * @param keepAspectRatio true: keep aspect ratio 1:1
 *                        false: factors in x and y are stretched to the max
 */
#include <iostream>
void RS_GraphicView::zoomAuto(bool axis, bool keepAspectRatio) {

	RS_DEBUG->print("RS_GraphicView::zoomAuto");


	if (container) {
        container->calculateBorders();

		double sx, sy;
		if (axis) {
			auto const dV = container->getMax() - container->getMin();
			sx = std::max(dV.x, 0.);
			sy = std::max(dV.y, 0.);
		} else {
			sx = container->getSize().x;
			sy = container->getSize().y;
		}
//		    std::cout<<" RS_GraphicView::zoomAuto("<<sx<<","<<sy<<")"<<std::endl;
//			std::cout<<" RS_GraphicView::zoomAuto("<<axis<<","<<keepAspectRatio<<")"<<std::endl;

		double fx=1., fy=1.;
		unsigned short fFlags=0;

		if (sx>RS_TOLERANCE) {
			fx = (getWidth()-borderLeft-borderRight) / sx;
		} else {
			fFlags += 1; //invalid x factor
		}

		if (sy>RS_TOLERANCE) {
			fy = (getHeight()-borderTop-borderBottom) / sy;
		} else {
			fFlags += 2; //invalid y factor
		}
		//    std::cout<<"0: fx= "<<fx<<"\tfy="<<fy<<std::endl;

		RS_DEBUG->print("f: %f/%f", fx, fy);

		switch(fFlags){
		case 1:
			fx=fy;
			break;
		case 2:
			fy=fx;
			break;
		case 3:
			return; //do not do anything, invalid factors
		default:
			if (keepAspectRatio) {
				fx = fy = std::min(fx, fy);
			}
			//                break;
		}
		//    std::cout<<"1: fx= "<<fx<<"\tfy="<<fy<<std::endl;

		RS_DEBUG->print("f: %f/%f", fx, fy);
		//exclude invalid factors
		fFlags=0;
		if (fx<RS_TOLERANCE||fx>RS_MAXDOUBLE) {
			fx=1.0;
			fFlags += 1;
		}
		if (fy<RS_TOLERANCE||fy>RS_MAXDOUBLE) {
			fy=1.0;
			fFlags += 2;
		}
		if(fFlags == 3 ) return;
		saveView();
		//        std::cout<<"2: fx= "<<fx<<"\tfy="<<fy<<std::endl;
		setFactorX(fx);
		setFactorY(fy);

		RS_DEBUG->print("f: %f/%f", fx, fy);


		//        RS_DEBUG->print("adjustZoomControls");
		adjustZoomControls();
		//        RS_DEBUG->print("centerOffsetX");
		centerOffsetX();
		//        RS_DEBUG->print("centerOffsetY");
		centerOffsetY();
		//        RS_DEBUG->print("adjustOffsetControls");
		adjustOffsetControls();
		//        RS_DEBUG->print("updateGrid");
		//    updateGrid();

		redraw();
	}
	RS_DEBUG->print("RS_GraphicView::zoomAuto OK");
}



/**
 * Shows previous view.
 */
void RS_GraphicView::zoomPrevious() {

	RS_DEBUG->print("RS_GraphicView::zoomPrevious");

	if (container) {
		restoreView();
	}
}



/**
 * Saves the current view as previous view to which we can
 * switch back later with @see restoreView().
 */
void RS_GraphicView::saveView() {
	if(getGraphic()) getGraphic()->setModified(true);
	QDateTime noUpdateWindow=QDateTime::currentDateTime().addMSecs(-500);
	//do not update view within 500 milliseconds
    if(*previousViewTime > noUpdateWindow) return;
    *previousViewTime = QDateTime::currentDateTime();
	savedViews[savedViewIndex]=std::make_tuple(offsetX,offsetY,factor);
	savedViewIndex = (savedViewIndex+1)%savedViews.size();
	if(savedViewCount<savedViews.size()) savedViewCount++;

	if(savedViewCount==1){
		emit previous_zoom_state(true);
	}
}



/**
 * Restores the view previously saved with
 * @see saveView().
 */
void RS_GraphicView::restoreView() {
	if(savedViewCount == 0) return;
	savedViewCount --;
	if(savedViewCount==0){
		emit previous_zoom_state(false);
	}
	savedViewIndex = (savedViewIndex + savedViews.size() - 1)%savedViews.size();

	offsetX = std::get<0>(savedViews[savedViewIndex]);
	offsetY = std::get<1>(savedViews[savedViewIndex]);
	factor = std::get<2>(savedViews[savedViewIndex]);

	adjustOffsetControls();
	adjustZoomControls();
	//    updateGrid();

	redraw();
}


/*	*
 *	Function name:
 *	Description:		Performs autozoom in Y axis only.
 *	Author(s):			..., Claude Sylvain
 *	Created:				?
 *	Last modified:		23 July 2011
 *
 *	Parameters:			bool axis:
 *								Axis in zoom.
 *
 *	Returns:				void
 *	*/

void RS_GraphicView::zoomAutoY(bool axis) {
	if (container) {
		double visibleHeight = 0.0;
		double minY = RS_MAXDOUBLE;
		double maxY = RS_MINDOUBLE;
		bool noChange = false;

		for(auto e: *container){

			if (e->rtti()==RS2::EntityLine) {
				RS_Line* l = (RS_Line*)e;
				double x1, x2;
				x1 = toGuiX(l->getStartpoint().x);
				x2 = toGuiX(l->getEndpoint().x);

				if (	((x1 > 0.0) && (x1 < (double) getWidth())) ||
						((x2 > 0.0) && (x2 < (double) getWidth())))
				{
					minY = std::min(minY, l->getStartpoint().y);
					minY = std::min(minY, l->getEndpoint().y);
					maxY = std::max(maxY, l->getStartpoint().y);
					maxY = std::max(maxY, l->getEndpoint().y);
				}
			}
		}

		if (axis) {
			visibleHeight = std::max(maxY, 0.0) - std::min(minY, 0.0);
		} else {
			visibleHeight = maxY-minY;
		}

		if (visibleHeight<1.0) {
			noChange = true;
		}

		double fy = 1.0;
		if (visibleHeight>1.0e-6) {
			fy = (getHeight()-borderTop-borderBottom)
					/ visibleHeight;
			if (factor.y<0.000001) {
				noChange = true;
			}
		}

		if (noChange==false) {
			setFactorY(fy);
			//centerOffsetY();
			offsetY = toOffset((getHeight()-borderTop-borderBottom
							 - (visibleHeight*factor.y))/2.0
							- (minY*factor.y)) + borderBottom;
			adjustOffsetControls();
			adjustZoomControls();
			//    updateGrid();

		}
		RS_DEBUG->print("Auto zoom y ok");
	}
}



/**
 * Zooms the area given by v1 and v2.
 *
 * @param keepAspectRatio true: keeps the aspect ratio 1:1
 *                        false: zooms exactly the selected range to the
 *                               current graphic view
 */
void RS_GraphicView::zoomWindow(RS_Vector v1, RS_Vector v2,
								bool keepAspectRatio) {



	double zoomX=480.0;    // Zoom for X-Axis
	double zoomY=640.0;    // Zoom for Y-Axis   (Set smaller one)
	int zoomBorder = 0;

	// Switch left/right and top/bottom is necessary:
	if(v1.x>v2.x) {
		std::swap(v1.x,v2.x);
	}
	if(v1.y>v2.y) {
		std::swap(v1.y,v2.y);
	}

	// Get zoom in X and zoom in Y:
	if(v2.x-v1.x>1.0e-6) {
		zoomX = getWidth() / (v2.x-v1.x);
	}
	if(v2.y-v1.y>1.0e-6) {
		zoomY = getHeight() / (v2.y-v1.y);
	}

	// Take smaller zoom:
	if (keepAspectRatio) {
		if(zoomX<zoomY) {
			if(getWidth()!=0) {
				zoomX = zoomY = ((double)(getWidth()-2*zoomBorder)) /
						(double)getWidth()*zoomX;
			}
		} else {
			if(getHeight()!=0) {
				zoomX = zoomY = ((double)(getHeight()-2*zoomBorder)) /
						(double)getHeight()*zoomY;
			}
		}
	}

    zoomX=std::abs(zoomX);
    zoomY=std::abs(zoomY);

	// Borders in pixel after zoom. Out of the range of int the conversion is
	// undefined, so the range is tested before it, with room for the sums below.
	for (const double pix: {v1.x*zoomX, v2.y*zoomY, v2.x*zoomX, v1.y*zoomY}) {
		if (!(std::abs(pix) < INT_MAX/2)) {
			RS_DIALOGFACTORY->commandMessage("Requested zooming factor out of range. Zooming not changed");
			return;
		}
	}
	int pixLeft  =(int)(v1.x*zoomX);
	int pixTop   =(int)(v2.y*zoomY);
	int pixRight =(int)(v2.x*zoomX);
	int pixBottom=(int)(v1.y*zoomY);
	saveView();

	// Set new offset for zero point:
	offsetX = - pixLeft + (getWidth() -pixRight +pixLeft)/2;
	offsetY = - pixTop + (getHeight() -pixBottom +pixTop)/2;
	factor.x = zoomX;
	factor.y = zoomY;

	adjustOffsetControls();
	adjustZoomControls();
	//    updateGrid();

	redraw();
}



/**
 * Centers the point v1.
 */
void RS_GraphicView::zoomPan(int dx, int dy) {
	//offsetX+=(int)toGuiDX(v1.x);
	//offsetY+=(int)toGuiDY(v1.y);

	offsetX += dx;
	offsetY -= dy;

	adjustOffsetControls();
	//adjustZoomControls();
	//    updateGrid();

	redraw();
}



/**
 * Scrolls in the given direction.
 */
void RS_GraphicView::zoomScroll(RS2::Direction direction) {
	switch (direction) {
	case RS2::Up:
		offsetY-=50;
		break;
	case RS2::Down:
		offsetY+=50;
		break;
	case RS2::Right:
		offsetX+=50;
		break;
	case RS2::Left:
		offsetX-=50;
		break;
	}
	adjustOffsetControls();
	adjustZoomControls();
	//    updateGrid();

	redraw();
}



/**
 * Zooms to page extends.
 */
void RS_GraphicView::zoomPage() {

	RS_DEBUG->print("RS_GraphicView::zoomPage");
	if (!container) {
		return;
	}

	RS_Graphic* graphic = container->getGraphic();
	if (!graphic) {
		return;
	}

	RS_Vector s = graphic->getPrintAreaSize()/graphic->getPaperScale();

	double fx, fy;

	if (s.x>RS_TOLERANCE) {
		fx = (getWidth()-borderLeft-borderRight) / s.x;
	} else {
		fx = 1.0;
	}

	if (s.y>RS_TOLERANCE) {
		fy = (getHeight()-borderTop-borderBottom) / s.y;
	} else {
		fy = 1.0;
	}

	RS_DEBUG->print("f: %f/%f", fx, fy);

	fx = fy = std::min(fx, fy);

	RS_DEBUG->print("f: %f/%f", fx, fy);

	if (fx<RS_TOLERANCE) {
		fx=fy=1.0;
	}

	setFactorX(fx);
	setFactorY(fy);

	RS_DEBUG->print("f: %f/%f", fx, fy);

	centerOffsetX();
	centerOffsetY();
	adjustOffsetControls();
	adjustZoomControls();
	//    updateGrid();

	redraw();
}



/**
 * Draws the entities within the given range.
 */
void RS_GraphicView::drawWindow_DEPRECATED(RS_Vector v1, RS_Vector v2) {
	RS_DEBUG->print("RS_GraphicView::drawWindow() begin");
	if (container) {
		for(auto se: *container){
			if (se->isInWindow(v1, v2)) {
                drawEntity(nullptr, se);
			}
		}
	}
	RS_DEBUG->print("RS_GraphicView::drawWindow() end");
}

/**
 * Draws the entities.
 * This function can only be called from within the paint event
 *
 */
void RS_GraphicView::drawLayer1(RS_Painter *painter) {

	// drawing paper border:
	if (isPrintPreview()) {
		drawPaper(painter);
	}

	// drawing meta grid:
	if (!isPrintPreview()) {

		//increase grid point size on for DPI>96
		int dpiX = qApp->desktop()->logicalDpiX();
        const bool isHiDpi = dpiX > 96;
		//        DEBUG_HEADER
		//        RS_DEBUG->print(RS_Debug::D_ERROR, "dpiX=%d\n",dpiX);
		const RS_Pen penSaved=painter->getPen();
        if(isHiDpi) {
			RS_Pen pen=penSaved;
			pen.setWidth(RS2::Width01);
			painter->setPen(pen);
		}

		//only drawGrid updates the grid layout (updatePointArray())
		drawMetaGrid(painter);
		//draw grid after metaGrid to avoid overwriting grid points by metaGrid lines
		//bug# 3430258
		drawGrid(painter);

        if(isDraftMode())
            drawDraftSign(painter);

        if(isHiDpi)
            painter->setPen(penSaved);
	}
}


/*	*
 *	Function name:
 *	Description: 		Do the drawing, step 2/3.
 *	Author(s):			..., Claude Sylvain
 *	Created:				?
 *	Last modified:		23 July 2011
 *
 *	Parameters:			RS_Painter *painter:
 *								...
 *
 *	Returns:				void
 *	*/

void RS_GraphicView::drawLayer2(RS_Painter *painter)
{
	m_drawPass = std::make_unique<DrawPass>(readDrawPass());
	if (painter->shouldDrawSelected() && m_selectedPassNoted) {
		for (const SelectedPassEntry& entry: m_selectedPass) {
			if (entry.handlesOnly)
				drawHandles(painter, entry.entity);
			else
				drawEntity(painter, entry.entity);
		}
		m_selectedPassNoted = false;
	} else {
		m_selectedPass.clear();
		m_notingSelected = !painter->shouldDrawSelected() && !isDraftMode();
		drawEntity(painter, container);	//	Draw all entities.
		m_selectedPassNoted = m_notingSelected;
		m_notingSelected = false;
	}
	m_drawPass.reset();

	//	If not in print preview, draw the absolute zero reference.
	//	----------------------------------------------------------
	if (!isPrintPreview())
		drawAbsoluteZero(painter);
}


void RS_GraphicView::drawLayer3(RS_Painter *painter) {
	// drawing zero points:
	if (!isPrintPreview()) {
		drawRelativeZero(painter);
		drawOverlay(painter);
	}
}


/*	*
 *	Function name:
 *
 *	Description:	- Sets the pen of the painter object to the suitable pen
 *						  for the given entity.
 *
 *	Author(s):		..., Claude Sylvain
 *	Created:			?
 *	Last modified:	17 November 2011
 *
 *	Parameters:		RS_Painter *painter:
 *							...
 *
 *						RS_Entity *e:
 *							...
 *
 *	Returns:			void
 */

namespace {
// e is part of a text (its letters), a hatch or a dimension: their lines keep LibreCAD's own dashes
bool insideTextHatchOrDimension(const RS_Entity* e)
{
    for (const RS_EntityContainer* p = e->getParent(); p != nullptr; p = p->getParent())
        if (p->rtti() >= RS2::EntityMText && p->rtti() <= RS2::EntityHatch)    // texts, dimensions, hatch (rs.h)
            return true;
    return false;
}

// e is part of a text (its letters) or a hatch: AutoCAD draws both solid whatever their linetype - DWG TrueView
// 2027, 2026-11-25 step 24: TEXT / MTEXT 60 high in CENTER, DASHED, HIDDEN (own or by layer) and ANSI31 hatches in
// HIDDEN all solid. A hatch pattern's own dashes are lines of their own, so they stay
bool insideTextOrHatch(const RS_Entity* e)
{
    for (const RS_EntityContainer* p = e->getParent(); p != nullptr; p = p->getParent()) {
        const RS2::EntityType t = p->rtti();
        if (t == RS2::EntityMText || t == RS2::EntityText || t == RS2::EntityHatch)
            return true;
    }
    return false;
}
} // namespace

RS_GraphicView::DrawPass RS_GraphicView::readDrawPass() const
{
    DrawPass pass;
    pass.graphic = container != nullptr ? container->getGraphic() : nullptr;
    if (pass.graphic == nullptr)
        return pass;
    const RS2::Unit unit = pass.graphic->getUnit();
    pass.unitFactor = RS_Units::convert(1.0, RS2::Millimeter, unit);
    pass.toMillimeter = RS_Units::convert(1.0, unit, RS2::Millimeter);
    if ((isPrinting() || isPrintPreview()) && pass.graphic->getPaperScale() > RS_TOLERANCE)
        pass.widthFactor = scaleLineWidth ? pass.graphic->getVariableDouble("$DIMSCALE", 1.0)
                                          : 1.0 / pass.graphic->getPaperScale();
    pass.ltscale = pass.graphic->getVariableDouble("$LTSCALE", 1.0);
    if (pass.ltscale <= 0.)
        pass.ltscale = 1.;
    pass.hasLineTypes = !pass.graphic->getDxfLineTypes().empty();
    for (const RS_Graphic::DxfLineType& lt: pass.graphic->getDxfLineTypes())
        for (const RS_Graphic::DxfLineTypeElement& el: lt.elements)
            pass.hasShapes = pass.hasShapes || (el.flags & 6) != 0;
    return pass;
}

double RS_GraphicView::unitToMillimeter() const
{
    return m_drawPass != nullptr ? m_drawPass->toMillimeter : readDrawPass().toMillimeter;
}

/** a line with nothing in the view, its width and handles included; false when not sure */
bool RS_GraphicView::outsideDrawnParts(const RS_Entity& e) const
{
    if (m_drawPass == nullptr || isPrinting() || e.isConstruction())
        return false;
    // the shapes of a linetype reach farther than its line: a longer one is cut until the view rests
    const double margin = (m_drawPass->hasShapes ? 48. : 16.) + toGuiDX(2.11 * m_drawPass->unitFactor * m_drawPass->widthFactor);
    const double left = toGuiX(e.getMin().x) - margin, right = toGuiX(e.getMax().x) + margin;
    const double top = toGuiY(e.getMax().y) - margin, bottom = toGuiY(e.getMin().y) + margin;
    for (const QRect& part: m_drawnParts)
        if (right >= part.left() && left <= part.right() && bottom >= part.top() && top <= part.bottom())
            return false;
    return true;
}

bool RS_GraphicView::lineOutsideView(const RS_Entity& line) const
{
    if (m_drawPass == nullptr || m_drawPass->hasShapes || isPrinting() || line.isConstruction())
        return false;
    // the widest pen is 2.11 mm; 16 pixels for the handles
    const double margin = 16. + toGuiDX(2.11 * m_drawPass->unitFactor * m_drawPass->widthFactor);
    return toGuiX(line.getMax().x) < -margin || toGuiX(line.getMin().x) > getWidth() + margin
        || toGuiY(line.getMin().y) < -margin || toGuiY(line.getMax().y) > getHeight() + margin;
}

namespace {
/** a container that draws nothing but its parts, each with drawEntity() */
bool drawnByParts(const RS_Entity* e)
{
    if (!e->isContainer())
        return false;
    switch (e->rtti()) {
    case RS2::EntityContainer:
    case RS2::EntityBlock:
    case RS2::EntityInsert:
    case RS2::EntityGraphic:
    case RS2::EntityHatch:      // lines; a solid one is no container
    case RS2::EntityDimAligned:
    case RS2::EntityDimLinear:
    case RS2::EntityDimRadial:
    case RS2::EntityDimDiametric:
    case RS2::EntityDimAngular:
    case RS2::EntityDimArc:
    case RS2::EntityDimLeader:
        return true;
    default:
        return false;
    }
}
}

/** the painter still has the pen that setPenForEntity() would work out for e (not selected, not highlighted) */
bool RS_GraphicView::hasLastPen(const RS_Painter& painter, const RS_Entity& e) const
{
    const auto& last = m_drawPass->last;
    return last.valid && last.penChanges == painter.penChanges() && last.parent == e.getParent()
        && last.layer == e.getLayer(false) && last.own.isSameAs(e.getOwnPen());
}

bool RS_GraphicView::drawHatchPattern(RS_Painter& painter, const RS_EntityContainer& pattern)
{
    if (m_drawPass == nullptr || isPrinting() || isPrintPreview() || isDraftMode() || painter.shouldDrawSelected()
        || painter.penChanges() == 0)
        return false;
    std::vector<RS_Vector> ends;        // lines that wait, all with the pen the painter has
    auto drawWaiting = [&]() {
        if (!ends.empty())
            painter.drawLines(ends);
        ends.clear();
    };
    const RS_Layer* layer = nullptr;
    bool frozen = false, first = true;
    for (RS_Entity* e: pattern) {
        if (e->rtti() != RS2::EntityLine || e->getFlag(RS2::FlagSelected) || e->isHighlighted() || e->isConstruction()) {
            drawWaiting();
            drawEntity(&painter, e);
            continue;
        }
        if (!e->getFlag(RS2::FlagVisible) || e->isUndone())
            continue;
        if (first || layer != e->getLayer(false)) {
            layer = e->getLayer(false);
            frozen = !e->isVisible();       // what is left of it: the layer, its own or that of the hatch
            first = false;
        }
        if (frozen || lineOutsideView(*e) || (!m_drawnParts.empty() && outsideDrawnParts(*e)))
            continue;
        if (!hasLastPen(painter, *e)) {
            drawWaiting();
            double patternOffset = 0.;
            setPenForEntity(&painter, e, patternOffset);
            if (!m_drawPass->last.valid) {
                drawEntity(&painter, e);
                continue;
            }
        }
        const auto* line = static_cast<const RS_Line*>(e);
        ends.push_back(toGui(line->getStartpoint()));
        ends.push_back(toGui(line->getEndpoint()));
    }
    drawWaiting();
    return true;
}

void RS_GraphicView::setPenForEntity(RS_Painter *painter,RS_Entity *e, double& patternOffset)
{
    DrawPass ownPass;
    if (m_drawPass == nullptr)
        ownPass = readDrawPass();
    DrawPass& pass = m_drawPass != nullptr ? *m_drawPass : ownPass;
    penShapeLineType.clear();
    const bool keeps = m_drawPass != nullptr && painter->penChanges() != 0 && !e->getFlag(RS2::FlagSelected)
                       && !e->isHighlighted();
    if (keeps && hasLastPen(*painter, *e))
        return;
    pass.last.valid = false;
	if (draftMode) {
        painter->setPen(RS_Pen(m_colorData->foreground,
							   RS2::Width00, RS2::SolidLine));
	}

	// Getting pen from entity (or layer)
	RS_Pen pen = e->getPen(true);
    // letters and hatch lines: solid, as AutoCAD (the file's linetype below is skipped for them)
    const bool solidAlways = insideTextOrHatch(e);
    if (solidAlways)
        pen.setLineType(RS2::SolidLine);

    // Avoid negative widths
    int w = std::max(static_cast<int>(pen.getWidth()), 0);

	// - Scale pen width.
	// - By default pen width is not scaled on print and print preview.
	//   This is the standard (AutoCAD like) behaviour.
	// bug# 3437941
	// ------------------------------------------------------------
	if (!draftMode)
	{
        if (pen.getAlpha() == 1.0) pen.setScreenWidth(toGuiDX(w / 100.0 * pass.unitFactor * pass.widthFactor));
	}
	else
	{
		//		pen.setWidth(RS2::Width00);
		pen.setScreenWidth(0);
	}

	// prevent drawing with 1-width which is slow:
	if (RS_Math::round(pen.getScreenWidth())==1) {
		pen.setScreenWidth(0.0);
	}

    // prevent background color on background drawing
    // and enhance visibility of black lines on dark backgrounds
    RS_Color    penColor{pen.getColor().stripFlags()};
    if ( penColor == m_colorData->background.stripFlags()
         || (penColor.toIntColor() == RS_Color::Black
             && penColor.colorDistance(m_colorData->background) < RS_Color::MinColorDistance)) {
        pen.setColor(m_colorData->foreground);
    }

    // a linetype read from the file: its own pattern in drawing units x $LTSCALE x entity scale,
    // as AutoCAD draws it, instead of the built-in pattern of fixed screen size. A line drawn here
    // has no name yet: it takes the file's linetype of the name it will be saved under, so it looks
    // the same before and after saving.
    if (!draftMode && !solidAlways && pass.hasLineTypes) {
        QString name = pen.getLineTypeName();  // WATERLINE etc. come as SolidLine with their name
        if (name.isEmpty() && pen.getLineType() != RS2::SolidLine)
            name = RS_FilterDXFRW::lineTypeToName(pen.getLineType());
        if (!name.isEmpty() && name != pass.name) {
            pass.name = name;
            pass.lineType = pass.graphic->findDxfLineType(name);
        }
        const RS_Graphic::DxfLineType* lt = name.isEmpty() ? nullptr : pass.lineType;
        if (lt) {
            const double pixels = toGuiDX(pass.ltscale * pen.getLineTypeScale());
            if (lt != pass.patternOf || pixels != pass.patternPixels) {
                pass.pattern = dxfScreenPattern(lt->pattern, pixels);
                pass.patternOf = lt;
                pass.patternPixels = pixels;
            }
            const QVector<double>& screen = pass.pattern;
            if (screen.isEmpty()) {
                pen.setLineType(RS2::SolidLine);
            } else {
                pen.setScreenPattern(screen);
                // shapes or text in it (ZIGZAG, GAS_LINE) and plain dashes (HIDDEN, CENTER ...: 158,310 entities in the 36
                // drawings of the kit, 2026-11-24 step 23): drawEntity draws it all as AutoCAD lays it out
                // (drawComplexLineType), the entity draws nothing - not when the pattern is under 3 pixels and drawn
                // solid; ellipses and splines too since step 25 (2026-11-25: 84 ellipses + 56 splines in the kit);
                // plain dashes in a dimension as before (texts and hatches never get here: solid, step 24 - a
                // dimension line follows DIMLTYPE in AutoCAD)
                const RS2::EntityType type = e->rtti();
                const bool drawnHere = type == RS2::EntityLine || type == RS2::EntityArc
                                       || type == RS2::EntityCircle || type == RS2::EntityPolyline
                                       || type == RS2::EntityEllipse || type == RS2::EntitySpline
                                       || type == RS2::EntitySplinePoints || type == RS2::EntityParabola;
                bool shapes = false;
                for (const RS_Graphic::DxfLineTypeElement& el: lt->elements)
                    shapes = shapes || (el.flags & 6) != 0;     // a shape or a text (GAS_LINE)
                if (drawnHere && (shapes || !insideTextHatchOrDimension(e))) {
                    penShapeLineType = lt->name;
                    penShapeScale = pass.ltscale * pen.getLineTypeScale();
                    pen.setLineType(RS2::NoPen);    // selected / highlighted below: their own pen, over it
                }
            }
        }
    }

    pen.setDashOffset(patternOffset);

    if (!isPrinting() && !isPrintPreview())
    {
        // this entity is selected:
        if (e->isSelected()) {
            pen.setLineType(RS2::DashLineTiny);
            pen.setWidth(RS2::Width00);
            pen.setColor(m_colorData->selectedColor);
        }

        // this entity is highlighted:
        if (e->isHighlighted()) {
            // Glowing effects on mouse hovering: use the "selected" color
            if (e->getParent() == overlayEntities[RS2::OverlayEffects])
            {
                // for glowing effects on mouse hovering, draw solid lines
                pen.setColor(m_colorData->selectedColor);
                pen.setLineType(RS2::SolidLine);
            } else {
                pen.setColor(m_colorData->highlightedColor);
            }
        }
	}

	// deleting not drawing:
	if (getDeleteMode()) {
        pen.setColor(m_colorData->background);
	}

	painter->setPen(pen);

    // a dashed one differs with the kind of the entity and where its dashes begin
    if (keeps && penShapeLineType.isEmpty() && painter->isPlainPen()) {
        pass.last.valid = true;
        pass.last.penChanges = painter->penChanges();
        pass.last.parent = e->getParent();
        pass.last.layer = e->getLayer(false);
        pass.last.own = e->getOwnPen();
    }
}


/**
 * Draws an entity. Might be recursively called e.g. for polylines.
 * If the class wide painter is nullptr a new painter will be created
 * and destroyed afterwards.
 *
 * @param patternOffset Offset of line pattern (used for connected
 *        lines e.g. in splines).
 * @param db Double buffering on (recommended) / off
 */
void RS_GraphicView::drawEntity(RS_Entity* /*e*/, double& /*patternOffset*/) {
	RS_DEBUG->print("RS_GraphicView::drawEntity(RS_Entity*,patternOffset) not supported anymore");
	// RVT_PORT this needs to be optimized
	// One way to do is to send a RS2::RedrawSelected, then the draw routine will only draw all selected entities
	// Dis-advantage is that we still need to iterate over all entities, but
	// this might be very fast
	// For now we just redraw the drawing until we are going to optimize drawing
	redraw(RS2::RedrawDrawing);
}
void RS_GraphicView::drawEntity(RS_Entity* /*e*/ /*patternOffset*/) {
	RS_DEBUG->print("RS_GraphicView::drawEntity(RS_Entity*,patternOffset) not supported anymore");
	// RVT_PORT this needs to be optimized
	// One way to do is to send a RS2::RedrawSelected, then the draw routine will only draw all selected entities
	// Dis-advantage is that we still need to iterate over all entities, but
	// this might be very fast
	// For now we just redraw the drawing until we are going to optimize drawing
	redraw(RS2::RedrawDrawing);
}
void RS_GraphicView::drawEntity(RS_Painter *painter, RS_Entity* e) {
	double offset(0.);
	drawEntity(painter,e,offset);
}
void RS_GraphicView::drawEntity(RS_Painter *painter, RS_Entity* e, double& patternOffset) {

	// update is disabled:
    // given entity is nullptr:
	if (!e) {
		return;
	}

	// entity is not visible:
	if (!e->isVisible()) {
		return;
	}
	if( isPrintPreview() || isPrinting() ) {
		// do not draw construction layer on print preview or print
		if( ! e->isPrint()
				||  e->isConstruction())
        return;
	}

    // test if the entity is in the viewport
    if (!isPrinting() &&
        e->rtti() != RS2::EntityGraphic &&
        e->rtti() != RS2::EntityLine &&
       (toGuiX(e->getMax().x)<0 || toGuiX(e->getMin().x)>getWidth() ||
        toGuiY(e->getMin().y)<0 || toGuiY(e->getMax().y)>getHeight())) {
        return;
    }
    if (e->rtti() == RS2::EntityLine && lineOutsideView(*e)) {
        return;
    }
    if (!m_drawnParts.empty() && e->rtti() != RS2::EntityGraphic && outsideDrawnParts(*e)) {
        return;
    }

    // left to the other pass (drawEntityPlain, drawComplexLineType): no pen to work out, only the handles below
    const bool otherPass = !isDraftMode() && (!e->isContainer() || e->rtti() == RS2::EntityPolyline)
                           && e->isSelected() != painter->shouldDrawSelected();
    const bool noting = m_notingSelected;
    const bool byParts = noting && drawnByParts(e);
    if (noting && !byParts && (otherPass || (e->isContainer() && e->rtti() != RS2::EntityPolyline))) {
        // selected, or a container that draws itself in both passes (texts, splines)
        m_selectedPass.push_back({e, false});
        m_notingSelected = false;       // not its parts as well
    }

	// set pen (color):
    if (!otherPass)
        setPenForEntity(painter, e, patternOffset);
    // a file linetype with shapes, drawn after the entity (NoPen): copied now, a container sets the pens of its children
    const QString shapeLineType = otherPass ? QString{} : penShapeLineType;
    const double shapeScale = penShapeScale;

	//RS_DEBUG->print("draw plain");
	if (otherPass) {
	} else if (isDraftMode()) {
        switch(e->rtti()){
        case RS2::EntityMText:
        case RS2::EntityText:
            // A text with no letters has no glyphs for the box to stand in for:
            // its box reports a rendering failure and must stay visible even
            // under a NoPen line type. A text that does have glyphs keeps its
            // own pen, exactly as it would outside draft mode.
            if (static_cast<RS_EntityContainer*>(e)->isEmpty()) {
                painter->drawPlaceholderRect(toGui(e->getMin()), toGui(e->getMax()));
            } else {
                painter->drawRect(toGui(e->getMin()), toGui(e->getMax()));
            }
            break;
        case RS2::EntityImage:
            // all images as rectangles:
            painter->drawRect(toGui(e->getMin()), toGui(e->getMax()));
            break;
        case RS2::EntityHatch:
            //skip hatches
            break;
        default:
            drawEntityPlain(painter, e, patternOffset);
        }
	} else {
		drawEntityPlain(painter, e, patternOffset);
	}
    if (!shapeLineType.isEmpty())
        drawComplexLineType(painter, e, shapeLineType, shapeScale);

    m_notingSelected = noting;
    if (byParts && e->isSelected())
        m_selectedPass.push_back({e, true});
    drawHandles(painter, e);
}

/** the reference points of a selected entity */
void RS_GraphicView::drawHandles(RS_Painter *painter, RS_Entity* e) {
	if (e->isSelected() && !(isPrinting() || isPrintPreview())) {
		if (!e->isParentSelected()) {
			RS_VectorSolutions const& s = e->getRefPoints();

			for (size_t i=0; i<s.getNumber(); ++i) {
				int sz = -1;
                RS_Color col = m_colorData->handleColor;
				if (i == 0) {
                    col = m_colorData->startHandleColor;
				}
				else if (i == s.getNumber() - 1) {
                    col = m_colorData->endHandleColor;
				}
				if (getDeleteMode()) {
                    painter->drawHandle(toGui(s.get(i)), m_colorData->background, sz);
				} else {
					painter->drawHandle(toGui(s.get(i)), col, sz);
				}
			}
		}
	}
}


/**
 * Draws an entity.
 * The painter must be initialized and all the attributes (pen) must be set.
 *
 * Views draw in two passes, unselected then selected (screen, print, export).
 * Containers pass the filter so that their children are filtered one by one,
 * but a polyline draws its segments itself (RS_Polyline::draw): filter it as
 * a whole, or it is drawn in both passes and its anti-aliased edges (arcs,
 * slanted segments) come out heavier than those of other entities.
 */
void RS_GraphicView::drawEntityPlain(RS_Painter *painter, RS_Entity* e, double& patternOffset) {
	if (!e) {
		return;
	}

	if ((!e->isContainer() || e->rtti() == RS2::EntityPolyline)
	        && e->isSelected() != painter->shouldDrawSelected()) {
		return;
	}

	e->draw(painter, this, patternOffset);

}
void RS_GraphicView::drawEntityPlain(RS_Painter *painter, RS_Entity* e) {
	if (!e) {
		return;
	}

	if ((!e->isContainer() || e->rtti() == RS2::EntityPolyline)
	        && e->isSelected() != painter->shouldDrawSelected()) {
		return;
	}
	double patternOffset(0.);
	e->draw(painter, this, patternOffset);
}

namespace {
/** point at `along` drawing units from the start of a line, arc or circle and the direction of travel there */
bool pointAlong(const RS_Entity* piece, double along, RS_Vector& at, double& angle)
{
    switch (piece->rtti()) {
    case RS2::EntityLine: {
        const auto* line = static_cast<const RS_Line*>(piece);
        const RS_Vector d = line->getEndpoint() - line->getStartpoint();
        const double length = d.magnitude();
        if (!(length > 0.))
            return false;
        angle = d.angle();
        at = line->getStartpoint() + d * (along / length);
        return true;
    }
    case RS2::EntityArc: {      // from angle1, clockwise when reversed (polyline segments with a negative bulge)
        const auto* arc = static_cast<const RS_Arc*>(piece);
        const double r = arc->getRadius();
        if (!(r > 0.))
            return false;
        const double turn = arc->isReversed() ? -1. : 1.;
        const double a = arc->getAngle1() + turn * along / r;
        at = arc->getCenter() + RS_Vector::polar(r, a);
        angle = a + turn * M_PI_2;
        return true;
    }
    case RS2::EntityCircle: {   // from angle 0, counter-clockwise
        const auto* circle = static_cast<const RS_Circle*>(piece);
        const double r = circle->getRadius();
        if (!(r > 0.))
            return false;
        at = circle->getCenter() + RS_Vector::polar(r, along / r);
        angle = along / r + M_PI_2;
        return true;
    }
    default:
        return false;
    }
}

/**
 * An ellipse or a spline as the points of a polyline in drawing units, from its start, for a linetype laid out along the
 * whole curve (2026-11-25 step 25, DWG TrueView 2027 with rtsuite\ltshapes\mkcurvetest.py: a whole ellipse takes its
 * patterns as a circle does, from its parameter 0; an elliptic arc and a spline, open or closed, as a line does).
 * perUnit: pixels per drawing unit - an ellipse within half a pixel; a spline: the lines LibreCAD draws it with
 * (RS_Spline) or quadratic pieces cut to about half a pixel (LC_SplinePoints). closed: a whole ellipse.
 */
bool curvePoints(const RS_Entity* piece, double perUnit, std::vector<RS_Vector>& points, bool& closed)
{
    points.clear();
    closed = false;
    switch (piece->rtti()) {
    case RS2::EntityEllipse: {
        const auto* ellipse = static_cast<const RS_Ellipse*>(piece);
        const RS_Vector major = ellipse->getMajorP();
        const RS_Vector minor = RS_Vector(-major.y, major.x) * ellipse->getRatio();
        const double a1 = ellipse->getAngle1(), a2 = ellipse->getAngle2();
        // a whole one too runs clockwise when reversed (mirrored in LibreCAD, a mirrored INSERT, normal -Z in the file):
        // DWG TrueView lays it from parameter 0 the way it runs (step 26)
        double sweep = ellipse->isReversed() ? -2. * M_PI : 2. * M_PI;
        closed = !ellipse->isEllipticArc() || std::abs(std::remainder(a2 - a1, 2. * M_PI)) < RS_TOLERANCE_ANGLE;
        if (!closed) {   // counter-clockwise from angle1 to angle2, clockwise when reversed (parameters, not angles)
            sweep = std::fmod(ellipse->isReversed() ? a1 - a2 : a2 - a1, 2. * M_PI);
            if (sweep <= 0.)
                sweep += 2. * M_PI;
            if (ellipse->isReversed())
                sweep = -sweep;
        }
        const double rPx = std::max(major.magnitude(), minor.magnitude()) * perUnit;
        const double step = rPx > 1. ? 2. * std::acos(std::max(-1., 1. - 0.5 / rPx)) : M_PI / 4.;
        const int n = std::min(20000, std::max(8, int(std::ceil(std::abs(sweep) / step))));
        for (int i = 0; i <= n; ++i) {
            const double t = a1 + sweep * i / n;
            points.push_back(ellipse->getCenter() + major * std::cos(t) + minor * std::sin(t));
        }
        break;
    }
    case RS2::EntitySpline:
        for (const RS_Entity* line: *static_cast<const RS_EntityContainer*>(piece)) {
            if (line == nullptr || line->rtti() != RS2::EntityLine)
                continue;
            if (points.empty())
                points.push_back(static_cast<const RS_Line*>(line)->getStartpoint());
            points.push_back(static_cast<const RS_Line*>(line)->getEndpoint());
        }
        break;
    case RS2::EntitySplinePoints:
    case RS2::EntityParabola: {
        const double sizePx = (piece->getMax() - piece->getMin()).magnitude() * perUnit;
        const int perQuad = std::min(256, std::max(8, int(std::ceil(std::sqrt(sizePx / 2.)))));
        points = static_cast<const LC_SplinePoints*>(piece)->getStrokePoints(perQuad);
        break;
    }
    default:
        break;
    }
    return points.size() >= 2;
}

/** part [t0, t1] of segment a-b inside the box lo-hi (Liang-Barsky); false: none */
bool clipToBox(const RS_Vector& a, const RS_Vector& b, const RS_Vector& lo, const RS_Vector& hi, double& t0, double& t1)
{
    t0 = 0.;
    t1 = 1.;
    const double from[2] = {a.x, a.y}, d[2] = {b.x - a.x, b.y - a.y}, mn[2] = {lo.x, lo.y}, mx[2] = {hi.x, hi.y};
    for (int i = 0; i < 2; ++i) {
        if (std::abs(d[i]) < 1e-300) {
            if (from[i] < mn[i] || from[i] > mx[i])
                return false;
            continue;
        }
        double u1 = (mn[i] - from[i]) / d[i], u2 = (mx[i] - from[i]) / d[i];
        if (u1 > u2)
            std::swap(u1, u2);
        t0 = std::max(t0, u1);
        t1 = std::min(t1, u2);
        if (t0 > t1)
            return false;
    }
    return true;
}
} // namespace

/**
 * An entity whose file linetype has shapes (ZIGZAG, BATTING ...), drawn here whole - dashes, dots, shapes and ends - the
 * way DWG TrueView draws it (kai fork 2026-11-24, shape files: lc_shxshapes.h); setPenForEntity gives the entity
 * itself NoPen. Measured on TrueView 2027 (dxf-tools rtsuite\ltshapes\mkzigtest.py): each line, arc, circle and
 * polyline segment holds n = floor(length / pattern) whole patterns, centred - the rest is drawn solid, half at each
 * end (a piece shorter than one pattern is solid all along); a shape sits at the end of the dash or gap it follows
 * (where .lin writes [ZIG,ltypeshp.shx,...]), moved x along the line and y to its left, turned by its rotation (from
 * the direction of the line, or from the x axis with flag 1), sized by its scale; all x $LTSCALE x the linetype scale
 * of the entity, as the dashes of other linetypes (setPenForEntity).
 * Text elements (GAS_LINE "GAS") the same way from their baseline-left point (2026-11-24, user "เดินต่อ กับ
 * linetype"; strokes: LC_LineTypes::elementStrokes - the style's .shx font, else a LibreCAD font).
 * The whole patterns run from the middle of their first dash (AutoCAD "A" alignment): a piece starts and ends with
 * the solid rest + half that dash - measured with GAS_LINE (dash 12.7) on TrueView 2027: a line of 80 ends in dashes
 * of 10.1 and 10.2 (rtsuite\ltshapes\mktexttest.py); ZIGZAG's first dash (.0001) did not show it. A circle instead
 * holds round(circumference / pattern) patterns, at least 2, stretched to fit it from angle 0 (ltcircle.py: the texts
 * of radius 12 at 91.5, 211.5, 331.5 degrees); one shorter than a pattern is solid.
 * Upright elements (U= of a .lin, 74 bit 8: GAS_LINE and HOT_WATER_SUPPLY of acadiso.lin have it), measured the same
 * evening (user "เดินต่อ linetype", mktexttest.py upright*, mkzigtest.py upright): where the piece runs to the left
 * at the element's place (cos of the direction < 0 - straight up or down does not), a text turns 180 degrees around
 * the pattern's point of symmetry half a pattern after the middle of its first dash (on a line that is the text the
 * pattern laid from the other end puts there: GA after a short dash stays after it, above the line; on a circle it
 * stays where it was, upside up: texts of r 20 at 45-65 and 117-137 degrees) and a shape around its own place
 * (ZIGZAG ends in a triangle). The direction of the piece decides, not the text's: U=30 on a line at 70 degrees stays
 * at 100, U=-30 at 110 turns to 260.
 * Plain linetypes (HIDDEN, DASHED, CENTER ... of the drawing's LTYPE table) come here too since 2026-11-24 step 23
 * (user "เดินต่อ linetype"; LibreCAD began each piece with a whole dash and ended it wherever the pattern ran out):
 * TrueView 2027 lays them by the same rules (rtsuite\ltshapes\mksimpletest.py: CENTER lines of 120 / 160 end in
 * dashes of 25.1 / 19.7 on both sides, one of 40 is solid, a polyline restarts at each vertex, a circle of r 20 holds
 * 2 patterns from angle 0, one of r 7 is solid) - except a pattern starting with a dot (DOT): a line of 100 has dots
 * at 0, 8.725 ... 91.275 and 100, no solid rest. Not for the lines of a text, hatch or dimension (setPenForEntity).
 * Gotchas: a polyline restarts the pattern at each vertex (AutoCAD PLINEGEN off - the flag is not read); DXF 50 of a
 * LTYPE element is degrees (dwg2dxf and ezdxf both write 180.0 for r=180); scale 0 (ezdxf writes it for a .lin shape
 * with no s=) is 1; a shape file not found leaves its shapes as gaps.
 */
void RS_GraphicView::drawComplexLineType(RS_Painter *painter, RS_Entity* e, const QString& lineType, double scale)
{
    // the pass of drawEntityPlain: unselected entities, then the selected ones (a spline: a container of the lines that
    // draw it, drawn by drawEntityPlain in both passes)
    if ((!e->isContainer() || e->rtti() == RS2::EntityPolyline || e->rtti() == RS2::EntitySpline)
        && e->isSelected() != painter->shouldDrawSelected())
        return;
    RS_Graphic* graphic = container ? container->getGraphic() : nullptr;
    const RS_Graphic::DxfLineType* lt = graphic ? graphic->findDxfLineType(lineType) : nullptr;

    struct Run {    // a dash (to > from) or a dot along one pattern, drawing units
        double from, to;
    };
    struct Place {
        double at;  // along one pattern, drawing units
        const RS_Graphic::DxfLineTypeElement* element;
        const LC_Shx::Shape* shape;
    };
    std::vector<Run> runs;
    std::vector<Place> places;
    double period = 0., reach = 0.;     // reach: the farthest a shape gets from its place
    if (lt != nullptr && scale > 0.) {
        for (size_t i = 0; i < lt->pattern.size(); ++i) {
            const double length = std::abs(lt->pattern[i]) * scale;
            if (lt->pattern[i] >= 0.)
                runs.push_back({period, period + length});
            period += length;
            if (i >= lt->elements.size() || !(lt->elements[i].flags & 6))
                continue;
            const RS_Graphic::DxfLineTypeElement& el = lt->elements[i];
            // its strokes, sized: shape x S=, text S= high (LC_LineTypes::elementStrokes)
            const LC_Shx::Shape* shape = LC_LineTypes::elementStrokes(el, graphic->getFilename());
            if (shape == nullptr)
                continue;
            double size = 0.;
            for (const LC_Shx::Stroke& stroke: *shape)
                for (const LC_Shx::Point& p: stroke)
                    size = std::max(size, std::hypot(p.x, p.y));
            reach = std::max(reach, (std::hypot(el.x, el.y) + size) * scale);
            places.push_back({period, &el, shape});
        }
    }

    // half the first dash of the pattern ("A" alignment: a pattern starts with a dash), drawing units
    const double halfDash = lt != nullptr && !lt->pattern.empty() && lt->pattern[0] > 0. && period > 0.
                            ? lt->pattern[0] * scale / 2. : 0.;
    // a pattern that starts with a dot (DOT: A,0,-6.35): a line or arc ends in that dot at each end, no solid rest
    const bool dotFirst = lt != nullptr && !lt->pattern.empty() && lt->pattern[0] >= 0. && !(halfDash > 0.)
                          && period > 0.;

    std::vector<const RS_Entity*> pieces;
    if (e->rtti() == RS2::EntityPolyline) {
        for (const RS_Entity* segment: *static_cast<RS_Polyline*>(e))
            if (segment != nullptr)
                pieces.push_back(segment);
    } else {
        pieces.push_back(e);
    }

    const RS_Pen pen = painter->getPen();
    RS_Pen solid = pen;
    solid.setLineType(RS2::SolidLine);
    painter->setPen(solid);

    // an ellipse or a spline piece: its polyline (curvePoints) and the length along it to each point; empty: a line, an
    // arc or a circle
    std::vector<RS_Vector> curve;
    std::vector<double> curveAt;
    auto pointOn = [&](const RS_Entity* piece, double along, RS_Vector& at, double& angle) -> bool {
        if (curve.size() < 2)
            return pointAlong(piece, along, at, angle);
        const size_t i = std::min(curve.size() - 1, std::max<size_t>(1,
            size_t(std::upper_bound(curveAt.begin(), curveAt.end(), along) - curveAt.begin())));
        const double span = curveAt[i] - curveAt[i - 1];
        const RS_Vector d = curve[i] - curve[i - 1];
        angle = d.angle();
        at = curve[i - 1] + (span > 0. ? d * ((along - curveAt[i - 1]) / span) : RS_Vector(0., 0.));
        return true;
    };

    // part [a, b] of a piece, as a line or as chords within half a pixel of the arc (a curve: its polyline)
    auto drawAlong = [&](const RS_Entity* piece, double a, double b) {
        RS_Vector p, q;
        double angle = 0.;
        if (curve.size() >= 2) {
            if (!pointOn(piece, a, p, angle) || !pointOn(piece, b, q, angle))
                return;
            RS_Vector previous = toGui(p);
            for (size_t i = std::upper_bound(curveAt.begin(), curveAt.end(), a) - curveAt.begin();
                 i < curve.size() && curveAt[i] < b; ++i) {
                const RS_Vector gui = toGui(curve[i]);
                painter->drawLine(previous, gui);
                previous = gui;
            }
            painter->drawLine(previous, toGui(q));
            return;
        }
        if (piece->rtti() == RS2::EntityLine) {
            if (pointAlong(piece, a, p, angle) && pointAlong(piece, b, q, angle))
                painter->drawLine(toGui(p), toGui(q));
            return;
        }
        const double r = piece->rtti() == RS2::EntityArc ? static_cast<const RS_Arc*>(piece)->getRadius()
                       : piece->rtti() == RS2::EntityCircle ? static_cast<const RS_Circle*>(piece)->getRadius() : 0.;
        const double rPx = toGuiDX(r);
        const double step = rPx > 1. ? 2. * std::acos(std::max(-1., 1. - 0.5 / rPx)) * r : b - a;
        const int n = std::min(4096, std::max(1, int(std::ceil((b - a) / std::max(step, 1e-12)))));
        if (!pointAlong(piece, a, p, angle))
            return;
        RS_Vector previous = toGui(p);
        for (int i = 1; i <= n; ++i) {
            if (!pointAlong(piece, a + (b - a) * i / n, q, angle))
                return;
            const RS_Vector gui = toGui(q);
            painter->drawLine(previous, gui);
            previous = gui;
        }
    };
    auto drawDot = [&](const RS_Entity* piece, double at) {
        RS_Vector p;
        double angle = 0.;
        if (pointOn(piece, at, p, angle)) {
            const RS_Vector gui = toGui(p);
            painter->drawLine(gui, gui + RS_Vector(1., 0.));
        }
    };
    // (a circle's patterns are stretched to fit it, not the x offset of a shape / text: the texts on TrueView's circles
    // lie .77 degree on average from that, 1.29 with the offset stretched too)
    // middle: along the piece, the point of symmetry of this pattern half a pattern after the middle of its first dash
    // - an upright text where the piece runs to the left turns over around it, a shape around its own place
    auto drawShape = [&](const RS_Entity* piece, double along, double middle, const Place& place) {
        RS_Vector at;
        double angle = 0.;
        if (!pointOn(piece, along, at, angle))
            return;
        const RS_Graphic::DxfLineTypeElement& el = *place.element;
        RS_Vector origin = at + RS_Vector(el.x, el.y).rotate(angle) * scale;
        double turn = RS_Math::deg2rad(el.rotation) + ((el.flags & 1) ? 0. : angle);
        if ((el.flags & 8) && !(el.flags & 1) && std::cos(angle) < -1e-9) {
            turn += M_PI;
            RS_Vector pivot;
            double unused = 0.;
            if ((el.flags & 2) && pointOn(piece, middle, pivot, unused))
                origin = pivot * 2. - origin;
        }
        const double c = std::cos(turn) * scale, s = std::sin(turn) * scale;    // strokes come sized
        for (const LC_Shx::Stroke& stroke: *place.shape) {
            RS_Vector previous;
            for (size_t j = 0; j < stroke.size(); ++j) {
                const LC_Shx::Point& p = stroke[j];
                const RS_Vector gui = toGui(origin + RS_Vector(p.x * c - p.y * s, p.x * s + p.y * c));
                if (j > 0)
                    painter->drawLine(previous, gui);
                previous = gui;
            }
        }
    };

    // the view in drawing units grown by the reach (printing: everything)
    const bool cull = !isPrinting() && !isPrintPreview();
    const RS_Vector viewMin = toGraph(0, getHeight()) - RS_Vector(reach, reach);
    const RS_Vector viewMax = toGraph(getWidth(), 0) + RS_Vector(reach, reach);
    for (const RS_Entity* piece: pieces) {
        const RS2::EntityType type = piece->rtti();
        const bool isCurve = type == RS2::EntityEllipse || type == RS2::EntitySpline
                             || type == RS2::EntitySplinePoints || type == RS2::EntityParabola;
        if (type != RS2::EntityLine && type != RS2::EntityArc && type != RS2::EntityCircle && !isCurve)
            continue;   // not in a polyline from a file
        // a curve: along its polyline, the pattern from its start to its end over the whole curve (as one piece)
        curve.clear();
        curveAt.clear();
        bool curveClosed = false;
        if (isCurve) {
            if (cull && !(piece->getMax().x >= viewMin.x && piece->getMin().x <= viewMax.x
                          && piece->getMax().y >= viewMin.y && piece->getMin().y <= viewMax.y))
                continue;
            if (!curvePoints(piece, toGuiDX(1.), curve, curveClosed)) {
                curve.clear();
                continue;
            }
            curveAt.push_back(0.);
            for (size_t i = 1; i < curve.size(); ++i)
                curveAt.push_back(curveAt.back() + (curve[i] - curve[i - 1]).magnitude());
        }
        const double length = isCurve ? curveAt.back() : piece->getLength();
        if (!(length > 0.))
            continue;
        double from = 0., to = length;      // the part of the piece in view
        if (cull) {
            bool visible = true;
            if (piece->rtti() == RS2::EntityLine) {
                const auto* line = static_cast<const RS_Line*>(piece);
                double t0 = 0., t1 = 1.;
                visible = clipToBox(line->getStartpoint(), line->getEndpoint(), viewMin, viewMax, t0, t1);
                from = t0 * length;
                to = t1 * length;
            } else {
                visible = piece->getMax().x >= viewMin.x && piece->getMin().x <= viewMax.x
                          && piece->getMax().y >= viewMin.y && piece->getMin().y <= viewMax.y;
            }
            if (!visible)
                continue;
        }
        // a circle (TrueView 2027, mktexttest.py circles: radius 15 13.5 12 9 5 3.5 -> 4 4 3 2 2 texts, solid): round(C /
        // pattern) patterns, at least 2, stretched to fit it from angle 0 - no rest, no half dash; a whole ellipse the
        // same from its parameter 0 (TrueView 2027, mkcurvetest.py closed: within .9 unit)
        const bool closed = type == RS2::EntityCircle || curveClosed;
        double whole = period > RS_TOLERANCE ? std::floor(length / period + 1e-9) : 0.;
        if (closed && whole >= 1.)
            whole = std::max(2., std::round(length / period));
        const double step = closed && whole >= 1. ? length / whole : std::max(period, RS_TOLERANCE);    // one pattern
        const double stretch = step / std::max(period, RS_TOLERANCE);
        const double first = std::max(0., std::floor((from - reach) / step) - 1.);
        const double last = std::min(whole - 1., std::ceil((to + reach) / step) + 1.);
        if (whole < 1. || last - first > 200000.) {
            drawAlong(piece, 0., length);      // shorter than one pattern (or a pattern far too fine): solid
            continue;
        }
        // a line, an arc: the rest, half at each end, and the patterns from the middle of their first dash (AutoCAD
        // "A" alignment): the piece starts with lead + half that dash and ends with the other half + lead
        const double lead = closed ? 0. : (length - whole * period) / 2.;
        const double shift = closed ? 0. : halfDash;
        const double start = lead - shift;
        if (!closed && dotFirst) {      // the first dot of the patterns moves to the start, one more at the end
            drawDot(piece, 0.);
            drawDot(piece, length);
        } else if (lead + shift > 0.) {
            drawAlong(piece, 0., lead + shift);
            drawAlong(piece, length - lead - shift, length);
        }
        for (double r = first; r <= last; r += 1.) {
            const double base = start + r * step;
            for (size_t k = 0; k < runs.size(); ++k) {
                const Run& run = runs[k];
                if (run.to > run.from) {
                    const double a = std::max(0., base + run.from * stretch);
                    const double b = std::min(length, base + run.to * stretch);
                    if (b > a)
                        drawAlong(piece, a, b);
                } else if (!(dotFirst && !closed && r == 0. && k == 0)) {    // a dot (that first one: at the start)
                    drawDot(piece, base + run.from * stretch);
                }
            }
            for (const Place& place: places)
                drawShape(piece, base + place.at * stretch, base + (halfDash + period / 2.) * stretch, place);
        }
    }
    painter->setPen(pen);
}

void RS_GraphicView::drawEntityHighlighted(RS_Entity* e, bool highlighted)
{
    if (e==nullptr)
        return;
    if (e->isHighlighted() != highlighted)
    {
        e->setHighlighted(highlighted);
        drawEntity(e);
    }
}

/**
 * Deletes an entity with the background color.
 * Might be recursively called e.g. for polylines.
 */
void RS_GraphicView::deleteEntity(RS_Entity* e) {

	// RVT_PORT When we delete a single entity, we can do this but we need to remove this then also from containerEntities
	RS_DEBUG->print("RS_GraphicView::deleteEntity will for now redraw the whole screen instead of just deleting the entity");
	setDeleteMode(true);
	drawEntity(e);
	setDeleteMode(false);
	redraw(RS2::RedrawDrawing);
}



/**
 * @return Pointer to the static pattern struct that belongs to the
 * given pattern type or nullptr.
 */
const RS_LineTypePattern* RS_GraphicView::getPattern(RS2::LineType t) {
    return RS_LineTypePattern::getPattern(t);
}



/**
 * This virtual method can be overwritten to draw the absolute
 * zero. It's called from within drawIt(). The default implementation
 * draws a simple red cross on the zero of the sheet
 * This function can ONLY be called from within a paintEvent because it will
 * use the painter
 *
 * @see drawIt()
 */
void RS_GraphicView::drawAbsoluteZero(RS_Painter *painter) {

    int const zr = 20;

    RS_Pen p(RS_Color(255,0,0), RS2::Width00, RS2::SolidLine);
	p.setScreenWidth(0);
	painter->setPen(p);
	//painter->setBrush(Qt::NoBrush);
    auto vp=toGui(RS_Vector(0,0));
    if( vp.x +zr<0 || vp.x-zr>getWidth()) return;
    if( vp.y +zr<0 || vp.y-zr>getHeight()) return;

    painter->drawLine(RS_Vector(vp.x-zr, vp.y),
                      RS_Vector(vp.x+zr, vp.y)
                      );
    painter->drawLine(RS_Vector(vp.x, vp.y-zr),
                      RS_Vector(vp.x, vp.y+zr)
                      );
}

/**
 * This virtual method can be overwritten to draw the relative
 * zero point. It's called from within drawIt(). The default implementation
 * draws a simple red round zero point. This is the point that was last created by the user, end of a line for example
 * This function can ONLY be called from within a paintEvent because it will
 * use the painter
 *
 * @see drawIt()
 */
void RS_GraphicView::drawRelativeZero(RS_Painter *painter) {

    if (!relativeZero.valid) {
		return;
	}

    RS2::LineType relativeZeroPenType = RS2::SolidLine;

    if (m_colorData->hideRelativeZero) relativeZeroPenType = RS2::NoPen;

    RS_Pen p(m_colorData->relativeZeroColor, RS2::Width00, relativeZeroPenType);
	p.setScreenWidth(0);
	painter->setPen(p);

    int const zr=5;
    auto vp=toGui(relativeZero);
    if( vp.x +zr<0 || vp.x-zr>getWidth()) return;
    if( vp.y +zr<0 || vp.y-zr>getHeight()) return;

    painter->drawLine(RS_Vector(vp.x-zr, vp.y),
                      RS_Vector(vp.x+zr, vp.y)
                      );
    painter->drawLine(RS_Vector(vp.x, vp.y-zr),
                      RS_Vector(vp.x, vp.y+zr)
                      );

    painter->drawCircle(vp, 5);
}



/**
 * Draws the paper border (for print previews).
 * This function can ONLY be called from within a paintEvent because it will
 * use the painter
 *
 * @see drawIt()
 */
void RS_GraphicView::drawPaper(RS_Painter *painter) {

	if (!container) {
		return;
	}

	RS_Graphic* graphic = container->getGraphic();
	if (graphic->getPaperScale()<1.0e-6) {
		return;
	}

	// draw paper:
	// RVT_PORT rewritten from     painter->setPen(Qt::gray);
	painter->setPen(QColor(Qt::gray));

	RS_Vector pinsbase = graphic->getPaperInsertionBase();
	RS_Vector printAreaSize = graphic->getPrintAreaSize();
	double scale = graphic->getPaperScale();

	RS_Vector v1 = toGui((RS_Vector(0,0)-pinsbase)/scale);
	RS_Vector v2 = toGui((printAreaSize-pinsbase)/scale);

	// Whole pixels as before, but kept as doubles: deep in a zoom these, and
	// their sums, leave the range of int.
	const double marginLeft = std::trunc(graphic->getMarginLeftInUnits() * factor.x / scale);
	const double marginTop = std::trunc(graphic->getMarginTopInUnits() * factor.y / scale);
	const double marginRight = std::trunc(graphic->getMarginRightInUnits() * factor.x / scale);
	const double marginBottom = std::trunc(graphic->getMarginBottomInUnits() * factor.y / scale);

	const double printAreaW = std::trunc(v2.x-v1.x);
	const double printAreaH = std::trunc(v2.y-v1.y);

	const double paperX1 = std::trunc(v1.x);
	const double paperY1 = std::trunc(v1.y);
	// Don't show margins between neighbor pages.
	const double paperW = printAreaW + marginLeft + marginRight;
	const double paperH = printAreaH - marginTop - marginBottom;

	int numX = graphic->getPagesNumHoriz();
	int numY = graphic->getPagesNumVert();

	// The edges of a rectangle are brought into range, not its size.
	const auto fillRect = [painter](double x, double y, double w, double h,
									const RS_Color& color) {
		x = std::trunc(x);
		y = std::trunc(y);
		const int x1 = toOffset(x);
		const int y1 = toOffset(y);
		painter->fillRect(x1, y1, toOffset(x + w) - x1, toOffset(y + h) - y1,
						  color);
	};

	// gray background:
	painter->fillRect(0,0, getWidth(), getHeight(),
					  RS_Color(200,200,200));

	// shadow:
	fillRect(paperX1+6, paperY1+6, paperW, paperH,
			 RS_Color(64,64,64));

	// border:
	fillRect(paperX1, paperY1, paperW, paperH,
			 RS_Color(64,64,64));

	// paper:
	fillRect(paperX1+1, paperY1-1, paperW-2, paperH+2,
			 RS_Color(180,180,180));

	// print area:
	fillRect(paperX1+1+marginLeft, paperY1-1-marginBottom,
			 printAreaW-2, printAreaH+2,
			 RS_Color(255,255,255));

	// don't paint boundaries if zoom is to small
    if (qMin(std::abs(printAreaW)/numX, std::abs(printAreaH)/numY) >= 3) {
		// boundaries between pages:
		for (int pX = 1; pX < numX; pX++) {
			double offset = (printAreaW*pX)/numX;
			fillRect(paperX1+marginLeft+offset, paperY1,
					 1, paperH,
					 RS_Color(64,64,64));
		}
		for (int pY = 1; pY < numY; pY++) {
			double offset = (printAreaH*pY)/numY;
			fillRect(paperX1, paperY1-marginBottom+offset,
					 paperW, 1,
					 RS_Color(64,64,64));
		}
	}
}


/**
 * Draws the grid.
 *
 * @see drawIt()
 */
void RS_GraphicView::drawGrid(RS_Painter *painter) {

	if (!(grid && isGridOn())) return;


	// draw grid:
	//painter->setPen(Qt::gray);
    painter->setPen(m_colorData->gridColor);

	//grid->updatePointArray();
	auto const& pts = grid->getPoints();
	for(auto const& v: pts){
		painter->drawGridPoint(toGui(v));
	}

	// draw grid info:
	//painter->setPen(Qt::white);
	QString info = grid->getInfo();
	//info = QString("%1 / %2")
	//       .arg(grid->getSpacing())
	//       .arg(grid->getMetaSpacing());

	updateGridStatusWidget(info);


}



/**
 * Draws the meta grid.
 *
 * @see drawIt()
 */
void RS_GraphicView::drawMetaGrid(RS_Painter *painter) {

	if (!(grid && isGridOn()) /*|| grid->getMetaSpacing()<0.0*/) {
		return;
	}

	//draw grid after metaGrid to avoid overwriting grid points by metaGrid lines
	//bug# 3430258
	grid->updatePointArray();
    RS_Pen pen(m_colorData->metaGridColor,
			   RS2::Width00,
               RS2::DotLineTiny);
	painter->setPen(pen);

	RS_Vector dv=grid->getMetaGridWidth().scale(factor);
    double dx=std::abs(dv.x);
    double dy=std::abs(dv.y); //potential bug, need to recover metaGrid.width
	// draw meta grid:
	auto mx = grid->getMetaX();
	for(auto const& x: mx){
		painter->drawLine(RS_Vector(toGuiX(x), 0),
						  RS_Vector(toGuiX(x), getHeight()));
		if(grid->isIsometric()){
			painter->drawLine(RS_Vector(toGuiX(x)+0.5*dx, 0),
							  RS_Vector(toGuiX(x)+0.5*dx, getHeight()));
		}
	}
	auto my = grid->getMetaY();
	if(grid->isIsometric()){//isometric metaGrid
        dx=std::abs(dx);
        dy=std::abs(dy);
		if(!my.size()|| dx<1||dy<1) return;
		RS_Vector baseMeta(toGui(RS_Vector(mx[0],my[0])));
		// x-x0=k*dx, x-remainder(x-x0,dx)
        RS_Vector vp0(-std::remainder(-baseMeta.x,dx)-dx,getHeight()-remainder(getHeight()-baseMeta.y,dy)+dy);
		RS_Vector vp1(vp0);
        RS_Vector vp2(getWidth()-std::remainder(getWidth()-baseMeta.x,dx)+dx,vp0.y);
		RS_Vector vp3(vp2);
        int cmx = std::round((vp2.x - vp0.x)/dx);
        int cmy = std::round((vp0.y + std::remainder(-baseMeta.y,dy)+dy)/dy);
		for(int i=cmx+cmy+2;i>=0;i--){
			if ( i <= cmx ) {
				vp0.x += dx;
				vp2.y -= dy;
			}else{
				vp0.y -= dy;
				vp2.x -= dx;
			}
			if ( i <= cmy ) {
				vp1.y -= dy;
				vp3.x -= dx;
			}else{
				vp1.x += dx;
				vp3.y -= dy;
			}
			painter->drawLine(vp0,vp1);
			painter->drawLine(vp2,vp3);
		}

	}else{//orthogonal

		for(auto const& y: my){
			painter->drawLine(RS_Vector(0, toGuiY(y)),
							  RS_Vector(getWidth(), toGuiY(y)));
		}
	}


}

void RS_GraphicView::drawDraftSign(RS_Painter *painter)
{
    const QString draftSign = tr("Draft");
    QRect boundingRect{0, 0, 64, 64};
    for (int i = 1; i <= 4; ++i) {
        painter->drawText(boundingRect, draftSign, &boundingRect);
        QPoint position{
            (i&1) ? getWidth() - boundingRect.width() : 0,
            (i&2) ? getHeight() - boundingRect.height() : 0};
        boundingRect.moveTopLeft(position);
    }
}

void RS_GraphicView::drawOverlay(RS_Painter *painter)
{
    double patternOffset(0.);
    m_drawPass = std::make_unique<DrawPass>(readDrawPass());

    foreach (auto ec, overlayEntities)
    {
        foreach (auto e, ec->getEntityList())
        {
            setPenForEntity(painter, e, patternOffset);
            e->draw(painter, this, patternOffset);
        }
    }
    m_drawPass.reset();
}

RS2::SnapRestriction RS_GraphicView::getSnapRestriction() const
{
	return defaultSnapRes;
}

RS_SnapMode RS_GraphicView::getDefaultSnapMode() const
{
    return *defaultSnapMode;
}

/**
 * Sets the default snap mode used by newly created actions.
 */
void RS_GraphicView::setDefaultSnapMode(RS_SnapMode sm) {
    *defaultSnapMode = sm;
	if (eventHandler) {
		eventHandler->setSnapMode(sm);
	}
}

/**
 * Sets a snap restriction (e.g. orthogonal).
 */
void RS_GraphicView::setSnapRestriction(RS2::SnapRestriction sr) {
	defaultSnapRes = sr;

	if (eventHandler) {
		eventHandler->setSnapRestriction(sr);
	}
}

/**
 * Translates a vector in real coordinates to a vector in screen coordinates.
 */
RS_Vector RS_GraphicView::toGui(const RS_Vector& v) const{
	return RS_Vector(toGuiX(v.x), toGuiY(v.y));
}

/**
 * Translates a real coordinate in X to a screen coordinate X.
 * @param visible Pointer to a boolean which will contain true
 * after the call if the coordinate is within the visible range.
 */
double RS_GraphicView::toGuiX(double x) const{
	return x*factor.x + offsetX;
}



/**
 * Translates a real coordinate in Y to a screen coordinate Y.
 */
double RS_GraphicView::toGuiY(double y) const{
	return -y*factor.y + getHeight() - offsetY;
}



/**
 * Translates a real coordinate distance to a screen coordinate distance.
 */
double RS_GraphicView::toGuiDX(double d) const{
	return d*factor.x;
}



/**
 * Translates a real coordinate distance to a screen coordinate distance.
 */
double RS_GraphicView::toGuiDY(double d) const{
	return d*factor.y;
}



/**
 * Translates a vector in screen coordinates to a vector in real coordinates.
 */
RS_Vector RS_GraphicView::toGraph(const RS_Vector& v) const{
	return RS_Vector(toGraphX(RS_Math::round(v.x)),
					 toGraphY(RS_Math::round(v.y)));
}



/**
 * Translates two screen coordinates to a vector in real coordinates.
 */
RS_Vector RS_GraphicView::toGraph(const QPointF& position) const
{
    return toGraph(position.x(), position.y());
}

/**
 * Translates two screen coordinates to a vector in real coordinates.
 */
RS_Vector RS_GraphicView::toGraph(int x, int y) const
{
    return RS_Vector(toGraphX(x), toGraphY(y));
}

/**
 * Translates a screen coordinate in X to a real coordinate X.
 */
double RS_GraphicView::toGraphX(int x) const{
	return (x - offsetX)/factor.x;
}



/**
 * Translates a screen coordinate in Y to a real coordinate Y.
 */
double RS_GraphicView::toGraphY(int y) const{
	return -(y - getHeight() + offsetY)/factor.y;
}



/**
 * Translates a screen coordinate distance to a real coordinate distance.
 */
double RS_GraphicView::toGraphDX(int d) const{
	return d/factor.x;
}



/**
 * Translates a screen coordinate distance to a real coordinate distance.
 */
double RS_GraphicView::toGraphDY(int d) const{
	return d/factor.y;
}


/**
 * Sets the relative zero coordinate (if not locked)
 * without deleting / drawing the point.
 */
void RS_GraphicView::setRelativeZero(const RS_Vector& pos) {
	if (relativeZeroLocked==false) {
		relativeZero = pos;
        emit relative_zero_changed(pos);
	}
}



/**
 * Sets the relative zero coordinate, deletes the old position
 * on the screen and draws the new one.
 */
void RS_GraphicView::moveRelativeZero(const RS_Vector& pos) {
	setRelativeZero(pos);
	redraw(RS2::RedrawOverlay);
}


/**
 * Gets the specified overlay container.
 */
RS_EntityContainer* RS_GraphicView::getOverlayContainer(RS2::OverlayGraphics position)
{
    if (overlayEntities[position]) {
        return overlayEntities[position];
    }

    overlayEntities[position]=new RS_EntityContainer(nullptr);
    if (position == RS2::OverlayEffects) {
        overlayEntities[position]->setOwner(true);
    }

	return overlayEntities[position];

}

RS_Grid* RS_GraphicView::getGrid() const{
	return grid.get();
}

RS_EventHandler* RS_GraphicView::getEventHandler() const{
    return eventHandler;
}

void RS_GraphicView::setBackground(const RS_Color& bg) {
    m_colorData->background = bg;

    RS_Color black(0,0,0);
    if (black.colorDistance( bg) >= RS_Color::MinColorDistance) {
        m_colorData->foreground = black;
    }
    else {
        m_colorData->foreground = RS_Color(255,255,255);
    }
}


RS_Color RS_GraphicView::getBackground() const{
    return m_colorData->background;
}

/**
     * @return Current foreground color.
     */
RS_Color RS_GraphicView::getForeground() const{
    return m_colorData->foreground;
}

/**
     * Sets the grid color.
     */
void RS_GraphicView::setGridColor(const RS_Color& c) {
    m_colorData->gridColor = c;
}

/**
     * Sets the meta grid color.
     */
void RS_GraphicView::setMetaGridColor(const RS_Color& c) {
    m_colorData->metaGridColor = c;
}

/**
     * Sets the selection color.
     */
void RS_GraphicView::setSelectedColor(const RS_Color& c) {
    m_colorData->selectedColor = c;
}

/**
     * Sets the highlight color.
     */
void RS_GraphicView::setHighlightedColor(const RS_Color& c) {
    m_colorData->highlightedColor = c;
}

/**
     * Sets the color for the first handle (start vertex)
     */
void RS_GraphicView::setStartHandleColor(const RS_Color& c) {
    m_colorData->startHandleColor = c;
}

/**
     * Sets the color for handles, that are neither start nor end vertices
     */
void RS_GraphicView::setHandleColor(const RS_Color& c) {
    m_colorData->handleColor = c;
}

/**
     * Sets the color for the last handle (end vertex)
     */
void RS_GraphicView::setEndHandleColor(const RS_Color& c) {
    m_colorData->endHandleColor = c;
}

void RS_GraphicView::setBorders(int left, int top, int right, int bottom) {
	borderLeft = left;
	borderTop = top;
	borderRight = right;
	borderBottom = bottom;
}

RS_Graphic* RS_GraphicView::getGraphic() const{
	if (container && container->rtti()==RS2::EntityGraphic) {
		return static_cast<RS_Graphic *>(container);
	} else {
		return nullptr;
	}
}

RS_EntityContainer* RS_GraphicView::getContainer() const{
	return container;
}

void RS_GraphicView::setFactor(double f) {
	setFactorX(f);
	setFactorY(f);
}

RS_Vector RS_GraphicView::getFactor() const{
	return factor;
}
int RS_GraphicView::getBorderLeft() const{
	return borderLeft;
}
int RS_GraphicView::getBorderTop() const{
	return borderTop;
}
int RS_GraphicView::getBorderRight() const{
	return borderRight;
}
int RS_GraphicView::getBorderBottom() const{
	return borderBottom;
}

void RS_GraphicView::freezeZoom(bool freeze) {
	zoomFrozen=freeze;
}
bool RS_GraphicView::isZoomFrozen() const{
	return zoomFrozen;
}
void RS_GraphicView::setOffsetX(int ox) {
	offsetX = ox;
}
void RS_GraphicView::setOffsetY(int oy) {
	offsetY = oy;
}
int RS_GraphicView::getOffsetX() const{
	return offsetX;
}
int RS_GraphicView::getOffsetY() const{
	return offsetY;
}
void RS_GraphicView::lockRelativeZero(bool lock) {
	relativeZeroLocked=lock;
}

bool RS_GraphicView::isRelativeZeroLocked() const{
	return relativeZeroLocked;
}

RS_Vector const& RS_GraphicView::getRelativeZero() const{
	return relativeZero;
}

void RS_GraphicView::setPrintPreview(bool pv) {
	printPreview = pv;
}

bool RS_GraphicView::isPrintPreview() const{
	return printPreview;
}

void RS_GraphicView::setPrinting(bool p) {
	printing = p;
}

bool RS_GraphicView::isPrinting() const{
	return printing;
}

bool RS_GraphicView::isDraftMode() const{
	return draftMode;
}

void RS_GraphicView::setDraftMode(bool dm) {
	draftMode=dm;
}

bool RS_GraphicView::isCleanUp(void) const
{
	return m_bIsCleanUp;
}

bool RS_GraphicView::isPanning() const {
    return panning;
}

void RS_GraphicView::setPanning(bool state) {
    panning = state;
}



/* Sets the color for the relative-zero marker. */
void RS_GraphicView::setRelativeZeroColor(const RS_Color& c)
{
    m_colorData->relativeZeroColor = c;
}

/* Sets the hidden state for the relative-zero marker. */
void RS_GraphicView::setRelativeZeroHiddenState(bool isHidden)
{
    m_colorData->hideRelativeZero = isHidden;
}

RS2::EntityType RS_GraphicView::getTypeToSelect() const{
    return typeToSelect;
}

void RS_GraphicView::setTypeToSelect(RS2::EntityType mType){
    typeToSelect = mType;
}
