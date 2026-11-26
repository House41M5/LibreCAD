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

// Linetype Manager and Load or Reload Linetypes - see lc_dlglinetypes.h.

#include <algorithm>
#include <cmath>

#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QSet>
#include <QTableWidget>
#include <QTreeWidget>
#include <QVBoxLayout>

#include "lc_dlglinetypes.h"
#include "rs_filterdxfrw.h"
#include "rs_math.h"
#include "rs_pen.h"
#include "rs_settings.h"

namespace {

const int TypeRole = Qt::UserRole;
const int NameRole = Qt::UserRole + 1;
const QSize SampleSize(96, 18);

double positive(const QString& text, double fallback)
{
    bool ok = false;
    const double v = RS_Math::eval(text, &ok);
    return ok && v > 0. ? v : fallback;
}

} // namespace

LC_DlgLineTypes::LC_DlgLineTypes(QWidget* parent, RS_Graphic* g, const RS_Pen& current)
    : QDialog(parent)
    , graphic(g)
    , curType(current.getLineType())
    , curName(current.getLineTypeName())
    , curScale(current.getLineTypeScale() > 0. ? current.getLineTypeScale() : 1.)
{
    setWindowTitle(tr("Linetype Manager"));
    if (graphic != nullptr) {
        drawingFile = graphic->getFilename();
        table = graphic->getDxfLineTypes();
        used = LC_LineTypes::usage(graphic);
    }

    auto* top = new QVBoxLayout(this);
    lCurrent = new QLabel(this);
    top->addWidget(lCurrent);

    list = new QTableWidget(0, 4, this);
    list->setHorizontalHeaderLabels({tr("Linetype"), tr("Appearance"), tr("Description"), tr("In use")});
    list->setSelectionBehavior(QAbstractItemView::SelectRows);
    list->setSelectionMode(QAbstractItemView::ExtendedSelection);
    list->setEditTriggers(QAbstractItemView::NoEditTriggers);
    list->verticalHeader()->hide();
    list->setIconSize(SampleSize);
    list->setWordWrap(false);
    list->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    list->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Fixed);
    list->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Stretch);
    list->horizontalHeader()->setSectionResizeMode(3, QHeaderView::ResizeToContents);
    list->setColumnWidth(1, SampleSize.width() + 12);
    top->addWidget(list, 1);

    auto* buttons = new QHBoxLayout;
    buttons->addStretch(1);
    bLoad = new QPushButton(tr("&Load..."), this);
    bDelete = new QPushButton(tr("&Delete"), this);
    bCurrent = new QPushButton(tr("&Current"), this);
    bLoad->setToolTip(tr("Add linetypes of a .lin file (AutoCAD's format) to this drawing"));
    bDelete->setToolTip(tr("Remove linetypes no layer or object uses"));
    bCurrent->setToolTip(tr("New objects get this linetype"));
    buttons->addWidget(bLoad);
    buttons->addWidget(bDelete);
    buttons->addWidget(bCurrent);
    top->addLayout(buttons);

    auto* details = new QGroupBox(tr("Details"), this);
    auto* form = new QFormLayout(details);
    leGlobal = new QLineEdit(details);
    leObject = new QLineEdit(details);
    leGlobal->setText(QString::number(graphic != nullptr ? graphic->getVariableDouble("$LTSCALE", 1.) : 1.));
    leObject->setText(QString::number(curScale));
    leGlobal->setToolTip(tr("LTSCALE: every linetype of the drawing is drawn this many times larger"));
    leObject->setToolTip(tr("Linetype scale new objects get (each object keeps its own, see Properties)"));
    form->addRow(tr("Global scale factor:"), leGlobal);
    form->addRow(tr("Current object scale:"), leObject);
    top->addWidget(details);

    auto* box = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    top->addWidget(box);

    connect(box, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(box, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(bLoad, &QPushButton::clicked, this, &LC_DlgLineTypes::load);
    connect(bDelete, &QPushButton::clicked, this, &LC_DlgLineTypes::remove);
    connect(bCurrent, &QPushButton::clicked, this, &LC_DlgLineTypes::makeCurrent);
    connect(list, &QTableWidget::itemSelectionChanged, this, &LC_DlgLineTypes::updateButtons);

    fill();
    resize(760, 480);
}

bool LC_DlgLineTypes::isCurrent(RS2::LineType type, const QString& name) const
{
    if (!curName.isEmpty())
        return name.compare(curName, Qt::CaseInsensitive) == 0;
    if (name.isEmpty())
        return type == curType;
    // LibreCAD's own type is saved under its DXF name: that linetype of the drawing is the one drawn
    return curType != RS2::LineByLayer && curType != RS2::LineByBlock && curType != RS2::SolidLine
           && name.compare(RS_FilterDXFRW::lineTypeToName(curType), Qt::CaseInsensitive) == 0;
}

void LC_DlgLineTypes::fill(const QString& select)
{
    struct Row {
        QString shown;
        RS2::LineType type;
        QString name;
        QString description;
        const RS_Graphic::DxfLineType* lineType;
    };
    std::vector<Row> rows = {
        {"ByLayer", RS2::LineByLayer, QString(), QString(), nullptr},
        {"ByBlock", RS2::LineByBlock, QString(), QString(), nullptr},
        {"Continuous", RS2::SolidLine, QString(), tr("Solid line"), nullptr},
    };
    std::vector<const RS_Graphic::DxfLineType*> sorted;
    for (const RS_Graphic::DxfLineType& lt: table) {
        if (lt.name.compare("CONTINUOUS", Qt::CaseInsensitive) != 0)
            sorted.push_back(&lt);
    }
    std::sort(sorted.begin(), sorted.end(), [](const RS_Graphic::DxfLineType* a, const RS_Graphic::DxfLineType* b) {
        return a->name.compare(b->name, Qt::CaseInsensitive) < 0;
    });
    for (const RS_Graphic::DxfLineType* lt: sorted)
        rows.push_back({lt->name, RS_FilterDXFRW::nameToLineType(lt->name), lt->name, lt->description, lt});

    const QColor ink = palette().color(QPalette::Text);
    const RS_Graphic::DxfLineType solid{};
    list->setRowCount(0);
    list->setRowCount(int(rows.size()));
    int selectRow = -1;
    for (int r = 0; r < int(rows.size()); ++r) {
        const Row& row = rows[size_t(r)];
        auto* name = new QTableWidgetItem(row.shown);
        name->setData(TypeRole, int(row.type));
        name->setData(NameRole, row.name);
        if (isCurrent(row.type, row.name)) {
            QFont bold = name->font();
            bold.setBold(true);
            name->setFont(bold);
            if (select.isEmpty())
                selectRow = r;
        }
        if (!select.isEmpty() && row.name.compare(select, Qt::CaseInsensitive) == 0)
            selectRow = r;
        auto* sample = new QTableWidgetItem;
        if (row.lineType != nullptr)
            sample->setIcon(LC_LineTypes::icon(*row.lineType, drawingFile, SampleSize, ink));
        else if (row.type == RS2::SolidLine)
            sample->setIcon(LC_LineTypes::icon(solid, drawingFile, SampleSize, ink));
        auto* description = new QTableWidgetItem(row.description);
        description->setToolTip(row.description);
        QString count;
        if (row.type != RS2::LineByLayer && row.type != RS2::LineByBlock) {
            const int n = used.value(row.name.isEmpty() ? QString("CONTINUOUS") : row.name.toUpper());
            if (n > 0)
                count = QString::number(n);
        }
        auto* inUse = new QTableWidgetItem(count);
        inUse->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
        list->setItem(r, 0, name);
        list->setItem(r, 1, sample);
        list->setItem(r, 2, description);
        list->setItem(r, 3, inUse);
    }
    if (selectRow >= 0) {
        list->selectRow(selectRow);
        list->scrollToItem(list->item(selectRow, 0));
    }

    QString current;
    if (curType == RS2::LineByLayer)
        current = "ByLayer";
    else if (curType == RS2::LineByBlock)
        current = "ByBlock";
    else if (!curName.isEmpty())
        current = curName;
    else if (curType == RS2::SolidLine)
        current = "Continuous";
    else if (curType == RS2::NoPen)
        current = tr("No Pen");
    else
        current = RS_FilterDXFRW::lineTypeToName(curType);
    lCurrent->setText(tr("Current linetype: %1").arg(current));
    updateButtons();
}

void LC_DlgLineTypes::updateButtons()
{
    const QModelIndexList rows = list->selectionModel()->selectedRows();
    bool anyOwn = false;
    for (const QModelIndex& index: rows)
        anyOwn = anyOwn || !list->item(index.row(), 0)->data(NameRole).toString().isEmpty();
    bDelete->setEnabled(anyOwn);
    bCurrent->setEnabled(rows.size() == 1);
}

void LC_DlgLineTypes::makeCurrent()
{
    const QModelIndexList rows = list->selectionModel()->selectedRows();
    if (rows.size() != 1)
        return;
    const QTableWidgetItem* item = list->item(rows.first().row(), 0);
    curType = RS2::LineType(item->data(TypeRole).toInt());
    curName = item->data(NameRole).toString();
    fill(curName);
}

void LC_DlgLineTypes::remove()
{
    QStringList refused;
    QSet<QString> gone;
    for (const QModelIndex& index: list->selectionModel()->selectedRows()) {
        const QTableWidgetItem* item = list->item(index.row(), 0);
        const QString name = item->data(NameRole).toString();
        const RS2::LineType type = RS2::LineType(item->data(TypeRole).toInt());
        if (name.isEmpty()) {
            refused << tr("%1: always in a drawing").arg(item->text());
        } else if (isCurrent(type, name)) {
            refused << tr("%1: the current linetype").arg(name);
        } else if (used.value(name.toUpper()) > 0) {
            refused << tr("%1: in use by %2 layers / objects").arg(name).arg(used.value(name.toUpper()));
        } else {
            gone.insert(name.toUpper());
        }
    }
    if (!gone.isEmpty()) {
        table.erase(std::remove_if(table.begin(), table.end(), [&gone](const RS_Graphic::DxfLineType& lt) {
                        return gone.contains(lt.name.toUpper());
                    }), table.end());
        tableChanged = true;
        fill();
    }
    if (!refused.isEmpty())
        QMessageBox::information(this, tr("Delete Linetypes"), tr("Not deleted:\n%1").arg(refused.join('\n')));
}

void LC_DlgLineTypes::load()
{
    LC_DlgLoadLineTypes dlg(this, graphic, drawingFile);
    if (dlg.exec() != QDialog::Accepted)
        return;
    const std::vector<RS_Graphic::DxfLineType> chosen = dlg.selected();
    if (chosen.empty())
        return;
    auto indexOf = [this](const QString& name) {
        for (size_t i = 0; i < table.size(); ++i) {
            if (table[i].name.compare(name, Qt::CaseInsensitive) == 0)
                return int(i);
        }
        return -1;
    };
    QStringList again;
    for (const RS_Graphic::DxfLineType& lt: chosen) {
        if (indexOf(lt.name) >= 0)
            again << lt.name;
    }
    bool reload = true;
    if (!again.isEmpty()) {
        reload = QMessageBox::question(this, tr("Reload Linetypes"),
                                       tr("Already in this drawing:\n%1\n\nReload them from the file?")
                                           .arg(again.join(", ")),
                                       QMessageBox::Yes | QMessageBox::No) == QMessageBox::Yes;
    }
    QString first;
    for (const RS_Graphic::DxfLineType& lt: chosen) {
        const int i = indexOf(lt.name);
        if (i >= 0) {
            if (!reload)
                continue;
            table[size_t(i)] = lt;
        } else {
            table.push_back(lt);
        }
        tableChanged = true;
        if (first.isEmpty())
            first = lt.name;
    }
    fill(first);
}

double LC_DlgLineTypes::currentScale() const
{
    return positive(leObject->text(), curScale);
}

bool LC_DlgLineTypes::applyToGraphic()
{
    if (graphic == nullptr)
        return false;
    const double old = graphic->getVariableDouble("$LTSCALE", 1.);
    const double ltscale = positive(leGlobal->text(), old);
    const bool scaleChanged = std::fabs(ltscale - old) > 1e-12;
    if (!tableChanged && !scaleChanged)
        return false;
    // table and global scale as one undo cycle: Ctrl+Z after OK puts both back (step 28)
    graphic->changeLineTypeTable(tableChanged ? table : graphic->getDxfLineTypes(), scaleChanged ? ltscale : old);
    return true;
}

// ---------------------------------------------------------------------------------------------------------------

LC_DlgLoadLineTypes::LC_DlgLoadLineTypes(QWidget* parent, const RS_Graphic* g, const QString& file)
    : QDialog(parent)
    , graphic(g)
    , drawingFile(file)
{
    setWindowTitle(tr("Load or Reload Linetypes"));
    auto* top = new QVBoxLayout(this);
    auto* source = new QHBoxLayout;
    source->addWidget(new QLabel(tr("File:"), this));
    cbFile = new QComboBox(this);
    cbFile->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    cbFile->setMinimumContentsLength(40);
    source->addWidget(cbFile, 1);
    auto* bFile = new QPushButton(tr("F&ile..."), this);
    source->addWidget(bFile);
    top->addLayout(source);

    tree = new QTreeWidget(this);
    tree->setColumnCount(2);
    tree->setHeaderLabels({tr("Available Linetypes"), tr("Description")});
    tree->setRootIsDecorated(false);
    tree->setSelectionMode(QAbstractItemView::ExtendedSelection);
    tree->setIconSize(SampleSize);
    top->addWidget(tree, 1);
    lInfo = new QLabel(this);
    lInfo->setWordWrap(true);
    top->addWidget(lInfo);
    auto* box = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    top->addWidget(box);

    connect(box, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(box, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(bFile, &QPushButton::clicked, this, &LC_DlgLoadLineTypes::chooseFile);
    connect(tree, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem* item) {
        if (item != nullptr && (item->flags() & Qt::ItemIsEnabled))
            accept();
    });

    cbFile->addItem(tr("LibreCAD (built-in, millimetres)"), QString());
    for (const QString& path: LC_LineTypes::findLinFiles(drawingFile))
        addSource(path);
    RS_SETTINGS->beginGroup("/LineTypes");
    const QString last = RS_SETTINGS->readEntry("/LinFile", QString());
    RS_SETTINGS->endGroup();
    if (!last.isEmpty() && QFileInfo::exists(last))
        addSource(last);

    // as AutoCAD: the file used last, else the metric (ISO) file for a metric drawing
    int start = last.isEmpty() ? -1 : cbFile->findData(QDir::toNativeSeparators(last));
    const bool metric = graphic != nullptr
                        && graphic->getVariableInt("$MEASUREMENT", graphic->getUnit() == RS2::Inch ? 0 : 1) == 1;
    for (int i = 1; start < 0 && i < cbFile->count(); ++i) {
        const bool iso = QFileInfo(cbFile->itemData(i).toString()).fileName().contains("iso", Qt::CaseInsensitive);
        if (iso == metric)
            start = i;
    }
    if (start < 0)
        start = 0;
    cbFile->setCurrentIndex(start);
    connect(cbFile, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &LC_DlgLoadLineTypes::sourceChanged);
    sourceChanged(start);
    resize(680, 460);
}

void LC_DlgLoadLineTypes::addSource(const QString& path)
{
    const QString native = QDir::toNativeSeparators(path);
    for (int i = 0; i < cbFile->count(); ++i) {
        if (cbFile->itemData(i).toString().compare(native, Qt::CaseInsensitive) == 0)
            return;
    }
    cbFile->addItem(native, native);
    cbFile->setItemData(cbFile->count() - 1, native, Qt::ToolTipRole);
}

void LC_DlgLoadLineTypes::chooseFile()
{
    QString dir = cbFile->currentData().toString();
    dir = dir.isEmpty() ? (drawingFile.isEmpty() ? QString() : QFileInfo(drawingFile).absolutePath())
                        : QFileInfo(dir).absolutePath();
    const QString path = QFileDialog::getOpenFileName(this, tr("Select Linetype File"), dir,
                                                      tr("Linetype files (*.lin);;All files (*.*)"));
    if (path.isEmpty())
        return;
    addSource(path);
    for (int i = 0; i < cbFile->count(); ++i) {
        if (cbFile->itemData(i).toString().compare(QDir::toNativeSeparators(path), Qt::CaseInsensitive) == 0)
            cbFile->setCurrentIndex(i);
    }
}

void LC_DlgLoadLineTypes::sourceChanged(int index)
{
    const QString path = cbFile->itemData(index).toString();
    entries.clear();
    QString error;
    if (path.isEmpty()) {
        for (const RS_Graphic::DxfLineType& lt: RS_FilterDXFRW::builtInLineTypes())
            entries.push_back({lt, QString()});
    } else {
        entries = LC_LineTypes::readLin(path, drawingFile, graphic, &error);
        if (error.isEmpty()) {
            RS_SETTINGS->beginGroup("/LineTypes");
            RS_SETTINGS->writeEntry("/LinFile", path);
            RS_SETTINGS->endGroup();
        }
    }
    tree->clear();
    const QColor ink = palette().color(QPalette::Text);
    int bad = 0;
    for (size_t i = 0; i < entries.size(); ++i) {
        const LC_LineTypes::LinEntry& e = entries[i];
        auto* item = new QTreeWidgetItem(tree);
        item->setText(0, e.lineType.name);
        item->setData(0, Qt::UserRole, int(i));
        if (e.problem.isEmpty()) {
            item->setIcon(0, LC_LineTypes::icon(e.lineType, drawingFile, SampleSize, ink));
            item->setText(1, e.lineType.description);
            item->setToolTip(1, e.lineType.description);
        } else {
            ++bad;
            item->setFlags(item->flags() & ~(Qt::ItemIsEnabled | Qt::ItemIsSelectable));
            item->setText(1, e.problem);
            item->setToolTip(0, e.problem);
            item->setToolTip(1, e.problem);
        }
    }
    tree->resizeColumnToContents(0);
    if (!error.isEmpty())
        lInfo->setText(tr("Cannot read the file: %1").arg(error));
    else if (bad > 0)
        lInfo->setText(tr("%1 linetypes, %2 cannot be loaded (greyed out: the reason is in the description).")
                           .arg(entries.size()).arg(bad));
    else
        lInfo->setText(tr("%1 linetypes. Ctrl+A selects them all.").arg(entries.size()));
}

std::vector<RS_Graphic::DxfLineType> LC_DlgLoadLineTypes::selected() const
{
    std::vector<RS_Graphic::DxfLineType> out;
    for (int i = 0; i < tree->topLevelItemCount(); ++i) {
        const QTreeWidgetItem* item = tree->topLevelItem(i);
        if (!item->isSelected())
            continue;
        const int k = item->data(0, Qt::UserRole).toInt();
        if (k >= 0 && size_t(k) < entries.size() && entries[size_t(k)].problem.isEmpty())
            out.push_back(entries[size_t(k)].lineType);
    }
    return out;
}
