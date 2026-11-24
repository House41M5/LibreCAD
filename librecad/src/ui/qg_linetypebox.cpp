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


#include "qg_linetypebox.h"

#include <algorithm>
#include <vector>

#include "lc_linetypes.h"
#include "rs_debug.h"
#include "rs_filterdxfrw.h"
#include "rs_graphic.h"

std::function<RS_Graphic*()> QG_LineTypeBox::graphicSource;
std::function<void(QWidget*)> QG_LineTypeBox::openManager;

namespace {

const int NameRole = Qt::UserRole + 1;
const int OtherItem = -1000;    // "Other..." (no RS2::LineType)

struct BuiltIn {
    const char* icon;
    const char* text;
    RS2::LineType type;
};

/** LibreCAD's own types, after No Pen and Continuous */
const BuiltIn builtIns[] = {
    {":ui/linetype02.png", QT_TRANSLATE_NOOP("QG_LineTypeBox", "Dot"), RS2::DotLine},
    {":ui/linetype02.png", QT_TRANSLATE_NOOP("QG_LineTypeBox", "Dot (tiny)"), RS2::DotLineTiny},
    {":ui/linetype02.png", QT_TRANSLATE_NOOP("QG_LineTypeBox", "Dot (small)"), RS2::DotLine2},
    {":ui/linetype02.png", QT_TRANSLATE_NOOP("QG_LineTypeBox", "Dot (large)"), RS2::DotLineX2},
    {":ui/linetype03.png", QT_TRANSLATE_NOOP("QG_LineTypeBox", "Dash"), RS2::DashLine},
    {":ui/linetype03.png", QT_TRANSLATE_NOOP("QG_LineTypeBox", "Dash (tiny)"), RS2::DashLineTiny},
    {":ui/linetype03.png", QT_TRANSLATE_NOOP("QG_LineTypeBox", "Dash (small)"), RS2::DashLine2},
    {":ui/linetype03.png", QT_TRANSLATE_NOOP("QG_LineTypeBox", "Dash (large)"), RS2::DashLineX2},
    {":ui/linetype04.png", QT_TRANSLATE_NOOP("QG_LineTypeBox", "Dash Dot"), RS2::DashDotLine},
    {":ui/linetype04.png", QT_TRANSLATE_NOOP("QG_LineTypeBox", "Dash Dot (tiny)"), RS2::DashDotLineTiny},
    {":ui/linetype04.png", QT_TRANSLATE_NOOP("QG_LineTypeBox", "Dash Dot (small)"), RS2::DashDotLine2},
    {":ui/linetype04.png", QT_TRANSLATE_NOOP("QG_LineTypeBox", "Dash Dot (large)"), RS2::DashDotLineX2},
    {":ui/linetype05.png", QT_TRANSLATE_NOOP("QG_LineTypeBox", "Divide"), RS2::DivideLine},
    {":ui/linetype05.png", QT_TRANSLATE_NOOP("QG_LineTypeBox", "Divide (tiny)"), RS2::DivideLineTiny},
    {":ui/linetype05.png", QT_TRANSLATE_NOOP("QG_LineTypeBox", "Divide (small)"), RS2::DivideLine2},
    {":ui/linetype05.png", QT_TRANSLATE_NOOP("QG_LineTypeBox", "Divide (large)"), RS2::DivideLineX2},
    {":ui/linetype06.png", QT_TRANSLATE_NOOP("QG_LineTypeBox", "Center"), RS2::CenterLine},
    {":ui/linetype06.png", QT_TRANSLATE_NOOP("QG_LineTypeBox", "Center (tiny)"), RS2::CenterLineTiny},
    {":ui/linetype06.png", QT_TRANSLATE_NOOP("QG_LineTypeBox", "Center (small)"), RS2::CenterLine2},
    {":ui/linetype06.png", QT_TRANSLATE_NOOP("QG_LineTypeBox", "Center (large)"), RS2::CenterLineX2},
    {":ui/linetype07.png", QT_TRANSLATE_NOOP("QG_LineTypeBox", "Border"), RS2::BorderLine},
    {":ui/linetype07.png", QT_TRANSLATE_NOOP("QG_LineTypeBox", "Border (tiny)"), RS2::BorderLineTiny},
    {":ui/linetype07.png", QT_TRANSLATE_NOOP("QG_LineTypeBox", "Border (small)"), RS2::BorderLine2},
    {":ui/linetype07.png", QT_TRANSLATE_NOOP("QG_LineTypeBox", "Border (large)"), RS2::BorderLineX2},
};

} // namespace

/**
 * Default Constructor. You must call init manually if you choose
 * to use this constructor.
 */
QG_LineTypeBox::QG_LineTypeBox(QWidget* parent)
        : QComboBox(parent) {
}

/**
 * Constructor that calls init and provides a fully functional
 * combobox for choosing linetypes.
 *
 * @param showByLayer true: Show attribute ByLayer, ByBlock.
 */
QG_LineTypeBox::QG_LineTypeBox(bool showByLayer, bool showUnchanged,
		QWidget* parent, const char* name)
        : QComboBox(parent) {
    setObjectName(name);
    init(showByLayer, showUnchanged);
}


/**
 * Destructor
 */
QG_LineTypeBox::~QG_LineTypeBox() {}


/**
 * Initialisation (called from constructor or manually, again by dialogs that reuse the box).
 *
 * @param showByLayer true: Show attribute ByLayer, ByBlock.
 */
void QG_LineTypeBox::init(bool showByLayer, bool showUnchanged) {
    this->showByLayer = showByLayer;
    this->showUnchanged = showUnchanged;
    unchanged = false;
    currentName.clear();
    fill();

    connect(this, SIGNAL(activated(int)),
            this, SLOT(slotLineTypeChanged(int)), Qt::UniqueConnection);

    setCurrentIndex(0);
    slotLineTypeChanged(currentIndex());
}

/**
 * The items: Unchanged, By Layer / By Block, No Pen, Continuous, the drawing's linetypes by name, LibreCAD's own
 * types (but those the drawing defines itself), then Other... (the Linetype Manager).
 */
void QG_LineTypeBox::fill() {
    const bool blocked = blockSignals(true);
    clear();
    if (showUnchanged) {
        addItem(QIcon(":ui/linetype00.png"), tr("- Unchanged -"), RS2::LineTypeUnchanged);
    }
    if (showByLayer) {
        addItem(QIcon(":ui/linetype00.png"), tr("By Layer"), RS2::LineByLayer);
        addItem(QIcon(":ui/linetype00.png"), tr("By Block"), RS2::LineByBlock);
    }
    addItem(QIcon(":ui/linetype00.png"), tr("No Pen"), RS2::NoPen);
    addItem(QIcon(":ui/linetype01.png"), tr("Continuous"), RS2::SolidLine);

    // the drawing's own (from its file or loaded): drawn in drawing units, written back by their names
    QStringList own;
    RS_Graphic* graphic = graphicSource ? graphicSource() : nullptr;
    if (graphic != nullptr) {
        std::vector<const RS_Graphic::DxfLineType*> lts;
        for (const RS_Graphic::DxfLineType& lt: graphic->getDxfLineTypes()) {
            if (lt.name.compare("CONTINUOUS", Qt::CaseInsensitive) != 0)
                lts.push_back(&lt);
        }
        std::sort(lts.begin(), lts.end(), [](const RS_Graphic::DxfLineType* a, const RS_Graphic::DxfLineType* b) {
            return a->name.compare(b->name, Qt::CaseInsensitive) < 0;
        });
        const QColor ink = palette().color(QPalette::Text);
        for (const RS_Graphic::DxfLineType* lt: lts) {
            addItem(LC_LineTypes::icon(*lt, graphic->getFilename(), QSize(32, 12), ink), lt->name,
                    int(RS_FilterDXFRW::nameToLineType(lt->name)));
            setItemData(count() - 1, lt->name, NameRole);
            if (!lt->description.isEmpty())
                setItemData(count() - 1, lt->description, Qt::ToolTipRole);
            own << lt->name.toUpper();
        }
    }
    for (const BuiltIn& b: builtIns) {
        if (!own.contains(RS_FilterDXFRW::lineTypeToName(b.type)))
            addItem(QIcon(b.icon), tr(b.text), b.type);
    }
    // a name the drawing does not define (its LTYPE is missing) stays, so OK does not drop it
    if (!currentName.isEmpty() && indexOf(currentLineType, currentName) < 0) {
        addItem(QIcon(":ui/linetype01.png"), currentName, int(currentLineType));
        setItemData(count() - 1, currentName, NameRole);
        setItemData(count() - 1, tr("Not defined in this drawing: drawn and saved as %1")
                                     .arg(RS_FilterDXFRW::lineTypeToName(currentLineType)), Qt::ToolTipRole);
    }
    if (openManager) {
        insertSeparator(count());
        addItem(tr("Other..."), OtherItem);
        setItemData(count() - 1, tr("Linetype Manager: load linetypes from a .lin file, delete, set current"),
                    Qt::ToolTipRole);
    }
    blockSignals(blocked);
}

/** the item of a linetype: by name, else LibreCAD's type (or the drawing's linetype it is saved as); -1: none */
int QG_LineTypeBox::indexOf(RS2::LineType t, const QString& name) const {
    if (!name.isEmpty()) {
        for (int i = 0; i < count(); ++i) {
            if (itemData(i, NameRole).toString().compare(name, Qt::CaseInsensitive) == 0)
                return i;
        }
        return -1;
    }
    for (int i = 0; i < count(); ++i) {
        if (itemData(i, NameRole).toString().isEmpty() && itemData(i).isValid() && itemData(i).toInt() == int(t)
                && t != RS2::LineTypeUnchanged)
            return i;
    }
    const QString dxf = RS_FilterDXFRW::lineTypeToName(t);
    for (int i = 0; i < count(); ++i) {
        if (itemData(i, NameRole).toString().compare(dxf, Qt::CaseInsensitive) == 0)
            return i;
    }
    return -1;
}

void QG_LineTypeBox::refresh() {
    const bool wasUnchanged = unchanged;
    fill();
    int i = wasUnchanged ? findData(int(RS2::LineTypeUnchanged)) : indexOf(currentLineType, currentName);
    if (i < 0)
        i = 0;
    const bool blocked = blockSignals(true);
    setCurrentIndex(i);
    blockSignals(blocked);
    lastIndex = i;
}

void QG_LineTypeBox::showPopup() {
    refresh();      // the drawing may have changed since (Linetype Manager, another drawing)
    QComboBox::showPopup();
}

/**
 * Sets the currently selected linetype item to the given linetype (name: a linetype of the drawing).
 */
void QG_LineTypeBox::setLineType(RS2::LineType t, const QString& name) {

    RS_DEBUG->print("QG_LineTypeBox::setLineType %d %s\n", (int)t, qPrintable(name));

    if ((t == RS2::LineByLayer || t == RS2::LineByBlock) && !showByLayer) {
        RS_DEBUG->print(RS_Debug::D_WARNING,
                        "QG_LineTypeBox::setLineType: "
                        "Combobox doesn't support linetype BYLAYER / BYBLOCK");
    }
    currentLineType = t;
    currentName = (t == RS2::LineByLayer || t == RS2::LineByBlock) ? QString() : name;
    unchanged = false;
    fill();
    int index = indexOf(t, currentName);
    if (index < 0) {
        RS_DEBUG->print(RS_Debug::D_WARNING,
                        "QG_LineTypeBox::setLineType: "
                        "Combobox doesn't support linetype %d", (int) t);
        index = 0;
    }
    setCurrentIndex(index);

    slotLineTypeChanged(currentIndex());
}

/**
 * Sets the pixmap showing the linetype of the "By Layer" item.
 *
 * @todo needs an update, but not used currently
 */
void QG_LineTypeBox::setLayerLineType(RS2::LineType t) {
    const int index = findData(int(RS2::LineByLayer));
    if (showByLayer && index >= 0) {
        QPixmap pixmap;
        switch(t) {
        case RS2::NoPen:
            pixmap = QPixmap(":ui/linetype00.png");
            break;
        default:
        case RS2::SolidLine:
            pixmap = QPixmap(":ui/linetype01.png");
            break;
        case RS2::DashLine:
            pixmap = QPixmap(":ui/linetype02.png");
            break;
        case RS2::DotLine:
            pixmap = QPixmap(":ui/linetype03.png");
            break;
        case RS2::DashDotLine:
            pixmap = QPixmap(":ui/linetype04.png");
            break;
        case RS2::DivideLine:
            pixmap = QPixmap(":ui/linetype05.png");
            break;
        }

        setItemIcon(index, QIcon(pixmap));
        setItemText(index, tr("By Layer"));

        // needed for the first time a layer is added:
        slotLineTypeChanged(currentIndex());
    }
}

/**
 * Called when the linetype has changed. This method
 * sets the current linetype to the value chosen or, for "Other...",
 * opens the Linetype Manager.
 */
void QG_LineTypeBox::slotLineTypeChanged(int index) {

    RS_DEBUG->print("QG_LineTypeBox::slotLineTypeChanged %d\n", index);

    if (index < 0 || index >= count())
        return;
    const int data = itemData(index).toInt();
    if (data == OtherItem) {
        // back to the choice before, then the manager: it may load linetypes or set the current one
        const bool blocked = blockSignals(true);
        setCurrentIndex(lastIndex < count() ? lastIndex : 0);
        blockSignals(blocked);
        if (openManager)
            openManager(this);
        refresh();
        return;
    }

    unchanged = showUnchanged && data == RS2::LineTypeUnchanged;
    if (!unchanged) {
        currentLineType = (RS2::LineType) data;
        currentName = itemData(index, NameRole).toString();
    }
    lastIndex = index;

//    RS_DEBUG->print(RS_Debug::D_ERROR, "Current linetype is (%d): %d\n", index, currentLineType);

    emit lineTypeChanged(currentLineType);
}
