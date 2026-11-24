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

#ifndef QG_LINETYPEBOX_H
#define QG_LINETYPEBOX_H

#include <functional>

#include <QComboBox>

#include "rs.h"

class RS_Graphic;

/**
 * A combobox for choosing a line type.
 * kai fork 2026-11-24 (card libredwg-ltype-text-dwg step 19, user: "จัดการ Line type มีเหมือน autocad"): it lists
 * the linetypes of the active drawing (ZIGZAG, HIDDEN ... from its file or loaded with the Linetype Manager) by
 * their names before LibreCAD's own, and ends with "Other..." (the Linetype Manager), as AutoCAD's list does.
 * A linetype of the drawing is chosen as its nearest built-in type plus its name (getLineTypeName), the way
 * RS_Pen carries a linetype read from a file. A built-in type the drawing defines itself (DASHED) is listed once,
 * by the drawing's name.
 */
class QG_LineTypeBox: public QComboBox {
    Q_OBJECT

public:
    QG_LineTypeBox(QWidget* parent=nullptr);
    QG_LineTypeBox(bool showByLayer, bool showUnchanged,
        QWidget* parent=nullptr, const char* name=nullptr);
    virtual ~QG_LineTypeBox();

    RS2::LineType getLineType() {
        return currentLineType;
    }
    /** DXF name of the drawing's linetype chosen (ZIGZAG); empty: LibreCAD's own type, By Layer ... */
    QString getLineTypeName() const {
        return currentName;
    }
    void setLineType(RS2::LineType w, const QString& name = QString());
    void setLayerLineType(RS2::LineType w);

    void init(bool showByLayer, bool showUnchanged);
    /** lists the active drawing's linetypes again (switched drawing, Linetype Manager), keeping the choice */
    void refresh();

	bool isUnchanged() {
		return unchanged;
	}

    /** the drawing whose linetypes are listed: the active one; set once by the application window */
    static std::function<RS_Graphic*()> graphicSource;
    /** "Other...": the Linetype Manager over `parent`; set once by the application window (unset: no item) */
    static std::function<void(QWidget* parent)> openManager;

protected:
    void showPopup() override;

private slots:
    void slotLineTypeChanged(int index);

signals:
    void lineTypeChanged(RS2::LineType);

private:
    void fill();
    int indexOf(RS2::LineType t, const QString& name) const;

    RS2::LineType currentLineType = RS2::SolidLine;
    QString currentName;
    bool showByLayer = false;
    bool showUnchanged = false;
    bool unchanged = false;
    int lastIndex = 0;
};

#endif

