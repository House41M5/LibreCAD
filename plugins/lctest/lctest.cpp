// Context: round-trip test suite 2026-10-25 [Claude-Win@acer] - put LibreCAD's own DXF writer in the loop.
// What:    only when LC_TEST_RESAVE=<log file> is set: once the drawing is open (polled every second) the plugin runs its own menu entry
//          ("lctest touch") on the drawing given on the command line - execComm adds one POINT on layer LCTEST, because
//          RS_Graphic::save writes nothing for an unmodified drawing - then every drawing window saves itself through
//          the public slot QC_MDIWindow::slotFileSave(bool&, bool), and LibreCAD quits 3 s later. The comparison
//          ignores layer LCTEST. Without the variable the plugin does nothing (its menu entry only adds the point).
//          LC_TEST_API=<file> as well: before the point, edits through the plugin API the ways plugins call it. A line
//          of the file is "layer|how|source layer|key=value;..." for the one entity on that layer:
//            set   updateData() with the given keys only (pidlines)
//            back  getData(), the given keys changed, all of it to updateData() (circletools)
//            same  as back, the layer / line type / width / colour from the entity on the source layer (sameprop)
//            layer the layer's own properties read and written back by their names
//            file  a drawing (the source field) as a block of this one, inserted at x,y (the last field) on the layer
//                  (addBlockfromFromdisk + addInsert: pidlines)
//          Not part of the user's set-up: the test copies the dll into Documents/LibreCAD/plugins for the run and
//          removes it afterwards.
#include "lctest.h"
#include "document_interface.h"
#include <QAction>
#include <QApplication>
#include <QFile>
#include <QHash>
#include <QMdiArea>
#include <QMdiSubWindow>
#include <QPointF>
#include <QTimer>
#include <QVariant>
#include <cstdio>

static void logLine(const QString &s)
{
    if (FILE *f = std::fopen(qgetenv("LC_TEST_RESAVE").constData(), "a")) {
        std::fprintf(f, "%s\n", s.toUtf8().constData());
        std::fclose(f);
    }
}

static void apiEdits(Document_Interface *doc, const QString &list)
{
    QFile f(list);
    if (!f.open(QIODevice::ReadOnly))
        return logLine(QStringLiteral("api: no list"));
    QList<Plug_Entity *> all;
    doc->getAllEntities(&all, true);
    QHash<QString, Plug_Entity *> on;
    for (Plug_Entity *pe : all) {
        QHash<int, QVariant> d;
        pe->getData(&d);
        on.insert(d.value(DPI::LAYER).toString(), pe);
    }
    const QHash<QString, int> keys{{"layer", DPI::LAYER}, {"ltype", DPI::LTYPE}, {"width", DPI::LWIDTH}, {"color", DPI::COLOR}};
    int done = 0, lost = 0;
    for (const QString &row : QString::fromUtf8(f.readAll()).split('\n', Qt::SkipEmptyParts)) {
        const QStringList c = row.split('|');
        if (c.at(1) == QLatin1String("layer")) {
            const QString keep = doc->getCurrentLayer();
            int color = 0;
            QString width, ltype;
            doc->setLayer(c.at(0));
            doc->getCurrentLayerProperties(&color, &width, &ltype);
            doc->setCurrentLayerProperties(color, width, ltype);
            doc->setLayer(keep);
            ++done;
            continue;
        }
        if (c.at(1) == QLatin1String("file")) {
            const QString keep = doc->getCurrentLayer(), block = doc->addBlockfromFromdisk(c.at(2));
            doc->setLayer(c.at(0));
            doc->addInsert(block, QPointF(c.at(3).section(',', 0, 0).toDouble(), c.at(3).section(',', 1).toDouble()),
                           QPointF(1, 1), 0);
            doc->setLayer(keep);
            logLine(QStringLiteral("api: block %1").arg(block));
            ++done;
            continue;
        }
        Plug_Entity *pe = on.value(c.at(0)), *source = on.value(c.at(2));
        if (!pe || (c.at(1) == QLatin1String("same") && !source)) {
            ++lost;
            continue;
        }
        QHash<int, QVariant> d, from;
        if (c.at(1) != QLatin1String("set"))
            pe->getData(&d);
        if (c.at(1) == QLatin1String("same")) {
            source->getData(&from);
            for (int k : keys)
                d.insert(k, from.value(k));
        }
        for (const QString &kv : c.at(3).split(';', Qt::SkipEmptyParts)) {
            const QString k = kv.section('=', 0, 0), v = kv.section('=', 1);
            d.insert(keys.value(k), k == QLatin1String("color") ? QVariant(v.toInt()) : QVariant(v));
        }
        pe->updateData(&d);
        ++done;
    }
    qDeleteAll(all);
    logLine(QStringLiteral("api: %1 edited, %2 not found").arg(done).arg(lost));
}

PluginCapabilities LC_Test::getCapabilities() const
{
    PluginCapabilities pc;
    pc.menuEntryPoints << PluginMenuLocation(QStringLiteral("plugins_menu"), QStringLiteral("lctest touch"));
    if (!qEnvironmentVariableIsEmpty("LC_TEST_RESAVE")) {
        QObject *self = const_cast<LC_Test *>(this);
        // poll until the drawing from the command line is open (big files take longer than any fixed delay)
        auto *poll = new QTimer(self);
        QObject::connect(poll, &QTimer::timeout, [self, poll] {
            bool ready = false;
            for (QWidget *w : QApplication::topLevelWidgets())
                if (w->inherits("QC_ApplicationWindow"))
                    if (QMdiArea *mdi = w->findChild<QMdiArea *>())
                        for (QMdiSubWindow *sub : mdi->subWindowList())
                            ready = ready || sub->windowTitle().contains(QStringLiteral(".dxf"), Qt::CaseInsensitive);
            if (!ready)
                return;
            poll->stop();
            for (QAction *a : self->findChildren<QAction *>())
                if (a->text() == QStringLiteral("lctest touch"))
                    a->trigger();
            for (QWidget *w : QApplication::topLevelWidgets()) {
                if (!w->inherits("QC_ApplicationWindow"))
                    continue;
                if (QMdiArea *mdi = w->findChild<QMdiArea *>())
                    for (QMdiSubWindow *sub : mdi->subWindowList()) {
                        bool cancelled = false, ok = false;
                        const bool called = QMetaObject::invokeMethod(sub, "slotFileSave", Qt::DirectConnection,
                                                                      Q_RETURN_ARG(bool, ok), Q_ARG(bool &, cancelled),
                                                                      Q_ARG(bool, false));
                        logLine(QStringLiteral("window '%1' invoked=%2 saved=%3 cancelled=%4")
                                    .arg(sub->windowTitle()).arg(called).arg(ok).arg(cancelled));
                    }
            }
            QTimer::singleShot(3000, [] { QApplication::exit(0); });
        });
        poll->start(1000);
    }
    return pc;
}

void LC_Test::execComm(Document_Interface *doc, QWidget *, QString)
{
    if (!qEnvironmentVariableIsEmpty("LC_TEST_API"))
        apiEdits(doc, qEnvironmentVariable("LC_TEST_API"));
    const QString keep = doc->getCurrentLayer();
    doc->setLayer(QStringLiteral("LCTEST"));
    QPointF p(0, 0);
    doc->addPoint(&p);
    doc->setLayer(keep);
    logLine(QStringLiteral("touched: point on LCTEST"));
}
