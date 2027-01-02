/*****************************************************************************/
/*  dwgopen.cpp - "Open DWG..." / "Save as DWG..." for LibreCAD 2.2.1.6       */
/*                (converts through LibreDWG)                                */
/*                                                                           */
/*  This library is free software, licensed under the terms of the GNU       */
/*  General Public License as published by the Free Software Foundation,     */
/*  either version 2 of the License, or (at your option) any later version.  */
/*  You should have received a copy of the GNU General Public License        */
/*  along with this program.  If not, see <http://www.gnu.org/licenses/>.    */
/*****************************************************************************/
// Context: user 2026-10-25 "ทำปุ่มเปิด DWG ใน LibreCAD ให้เลย" then "ทำปุ่มบันทึกเป็น DWG ด้วย" [Claude-Win@acer].
//          LibreCAD 2.2.1.6 marks AutoCAD 2018 DWG (AC1032) unsupported (libdwgr.cpp:206-208), 35 of the user's
//          36 DWG are AC1032, and it cannot write DWG at all.
// What:    File menu + File toolbar:
//          "เปิด DWG…" (after Open) runs `python -I ~/dxf-tools/dwgtask.py dwg <file>` (LibreDWG dwg2dxf +
//          dwg2lc.py) and opens the DXF from its "OUT: <path>" line in a new tab.
//          The DWG itself is never written; the DXF goes to Documents/LibreCAD/from-dwg/, or to DWGTASK_OUT when
//          that is set (dwgtask.py reads it; the plugin reads it too, for the "converted before" question).
//          "บันทึกเป็น DWG…" (after Save as) converts the active drawing's DXF file with
//          `dwgtask.py todwg <dxf> <target>` (lc2dwg.py + ODA File Converter or LibreDWG dxf2dwg) into a DWG of the
//          version dwgtask.py picks and prints as "รุ่น DWG: …" (the source DWG's when the side file knows it, else
//          AutoCAD 2000); the boxes show that line. Until 2026-12-11 they said "AutoCAD 2000" whatever was written
//          (card librecad-factory-drawings step 149).
//          The end box lists every "แจ้ง: <line>" todwg prints (card step 161 c, 2026-12-16): the side file used or
//          why none, the writer, what did not come back (edited entities, dimensions left in pieces, links) - a
//          line starting "⚠" makes it a warning box. What those lines say is dwgtask.py's / lcside.py's to change.
//          Card step 161 b (2026-12-16): before the "converted before" box, "เปิด DWG…" asks `dwgtask.py check
//          <dwg>` whether from-dwg's DXF still goes with the DWG ("สถานะ: same|changed|other|unknown|none", from
//          the stamps its side file keeps): changed (edited in AutoCAD since?) / other (another DWG of that name)
//          = a warning box with "แปลงใหม่" the default - it opened the old DXF by default, and saving that back
//          wrote over the edit. todwg over a DWG changed since prints "ถาม: <line>" and exits 3, nothing
//          written: the user is asked, "บันทึกทับ" runs it again with --overwrite. An older dwgtask.py / a
//          failed check = the boxes as before.
//          Card step 161 g (2026-12-19): dwgtask.py names the DXF - <name>.dxf, or <name> (<folder>).dxf when that
//          one is another DWG's (two DWGs of one name in two folders shared one DXF) - so the check is asked every
//          time, with --own: its "DXF: <path>" is this DWG's DXF ("none" = not made yet: convert), the box opens
//          that one. An older dwgtask.py ignores --own and names <name>.dxf, as the plugin did. "บันทึกเป็น DWG…"
//          starts its save box at the DWG the drawing came from (`dwgtask.py source <dxf>`), not at the last folder
//          saved to with the DXF's name - a DXF from B saved last to A went over A's DWG of that name.
//          Card step 161 h (2026-12-19): the boxes' Thai buttons had their text up to the edges
//          ("เปิดไฟล์ที่แปลงไว้", "แปลงจากไฟล์ที่บันทึกไว้"): Qt sizes a button to the text width it measures + 11 px,
//          and measures Thai short of what it draws - roomyButtons() (numbers there).
//          Card step 162 a (2026-12-19): dwgtask.py dwg reads with ODA when LibreDWG cannot (an R12 DWG: READ ERROR
//          0x101) and says so in a "แจ้ง:" line - "เปิด DWG…" shows dwg's "แจ้ง:" lines in a box once the drawing
//          is open (a usual open prints none: no box).
//          Card step 160 item 5 b (2026-12-24): Qt wraps a box's text at spaces only, so a long path ran past the
//          box's right edge (a hidden desktop shot of the open box) - boxPath() breaks each path shown in a box.
//          Until 2026-10-25 both went through `ruby -S rake`; Smart App Control then blocked scoop's ruby
//          (event 3077 on x64-ucrt-ruby400.dll) and both buttons died - user chose to call Python directly.
//          rake dwg / todwg still exist and call the same dwgtask.py.
//          "เทียบแบบสองรุ่น…" (card step 207, 2027-01-02): the active drawing's saved DXF against an older DXF / DWG of
//          it - `dwgtask.py diff <old> <new>` (dwgdiff.py) makes a drawing of its own and that is opened: grey the
//          same, green only in this one, red only in the older, orange another layer. Neither file is written.
// Why a plugin: a dll in Documents/LibreCAD/plugins needs no admin and no new LibreCAD.exe.
//          LibreCAD only offers plugin entries that run on the open drawing (execPlug dereferences the current
//          window, and the actions are disabled with no drawing open) - so the actions are added to the File menu
//          directly and call QC_ApplicationWindow's public slot slotFileOpen(QString) / the "FileSave" action.
//          A plugin cannot ask LibreCAD for the drawing's file name (Document_Interface has no such call): the
//          active tab shows only the file name, so the full path comes from the Recent Files menu entries
//          (LibreCAD adds a file there on open and on save) - several or none matching -> the user is asked.
// Recover: delete Documents/LibreCAD/plugins/dwgopen0.dll and restart LibreCAD.
// Gotchas: LibreCAD marks a drawing modified right after opening it, so "unsaved changes" is asked, not assumed.
//          Nothing is overwritten silently: dwgtask.py keeps the old DXF / DWG as .bak-<time>.
//          "python" on PATH can be the Microsoft Store stub in WindowsApps (opens the Store, converts nothing) -
//          findPython skips it; PYTHON=<python.exe> in the environment overrides the search.
//          Test hooks (environment, read once at start-up): LC_DWGOPEN_FILE=<dwg> opens that DWG;
//          LC_DWGSAVE_TARGET=<dwg> saves the drawing opened on the command line as that DWG without any dialog
//          (status bar only); with LC_DWGSAVE_BOX=1 too the end box shows as well, for a run to see it.
//          LC_DWGDIFF_OLD=<dxf / dwg> compares the drawing opened on the command line with that one the same way.
//          QProcess from a GUI process starts children with CREATE_NO_WINDOW, so no console flashes.
//          name() is the plugin's name ("เปิด DWG"); boxes on the save path take saveTitle() instead - until
//          2026-11-18 they all said "เปิด DWG" (seen on Lenovo 11-15 18:30, card librecad-factory-drawings step 44).
#include "dwgopen.h"

#include <algorithm>

#include <QAction>
#include <QApplication>
#include <QDateTime>
#include <QDir>
#include <QEventLoop>
#include <QFileDialog>
#include <QFileInfo>
#include <QFontMetrics>
#include <QGuiApplication>
#include <QInputDialog>
#include <QLabel>
#include <QLocale>
#include <QMainWindow>
#include <QMdiArea>
#include <QMdiSubWindow>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QPainter>
#include <QProcess>
#include <QProgressDialog>
#include <QPushButton>
#include <QScreen>
#include <QSettings>
#include <QStandardPaths>
#include <QStatusBar>
#include <QStyle>
#include <QTabBar>
#include <QTimer>
#include <QToolBar>

namespace {

const int kTimeoutMs = 600 * 1000;  // dwgtask.py's guard.py stops LibreDWG at 300 s; the python steps take seconds

QString tr8(const char *s) { return QString::fromUtf8(s); }

// Card step 161 h: a box button as wide as its text + a text height a side, when Qt made it narrower. Measured on
// a hidden desktop at 150 % ("MS Shell Dlg 2" 8 pt): Qt's width of the Thai texts 118 / 159 / 171 / 215 px, drawn
// 133 / 181 / 191 / 235 - short by 15 / 22 / 20 / 20, never more than a pixel a character (18 / 23 / 23 / 32);
// "Cancel" 46 vs 48. Its button was 11 px wider than that width: 5-8 px between the Thai text and the edges
void roomyButtons(QMessageBox &box)
{
    for (QAbstractButton *b : box.buttons()) {
        const QFontMetrics fm(b->font());
        const int need = fm.horizontalAdvance(b->text()) + b->text().size() + 2 * fm.height();
        if (b->sizeHint().width() < need)
            b->setMinimumWidth(need);
    }
}

// Card step 160 item 5 b (2026-12-24): lead + path, the path broken after a "\" so that no line is wider than the
// width Qt wraps a box's other text to (QMessageBox's soft limit, qmessagebox.cpp updateSize: half the screen, at
// most 500 px) - Qt breaks only at spaces, and a path past its hard limit (at most 1000 px) was cut at the box's
// edge. A new line, not an invisible break character: a path copied out of the box (Ctrl+C) keeps its characters.
// Measured with the font of a QMessageBox's own label; a piece wider than the width by itself stays whole.
QString boxPath(const QString &lead, const QString &path)
{
    QMessageBox probe;
    const QLabel *label = probe.findChild<QLabel *>(QStringLiteral("qt_msgbox_label"));
    const QFontMetrics fm = label ? label->fontMetrics() : probe.fontMetrics();
    const QScreen *screen = QGuiApplication::primaryScreen();
    const int width = qMin(screen ? screen->availableGeometry().width() / 2 : 500, 500);
    const QStringList parts = QDir::toNativeSeparators(path).split(QLatin1Char('\\'));
    QString out = lead, line;
    int room = width - fm.horizontalAdvance(lead.section(QLatin1Char('\n'), -1));
    for (int i = 0; i < parts.size(); ++i) {
        const QString piece = parts[i] + (i + 1 < parts.size() ? QStringLiteral("\\") : QString());
        if (!line.isEmpty() && fm.horizontalAdvance(line + piece) > room) {
            out += line + QLatin1Char('\n');
            line.clear();
            room = width;
        }
        line += piece;
    }
    return out + line;
}

// LibreCAD's own icon with a red "DWG" band (or another word and colour).
QIcon bandIcon(const QIcon &base, const QString &word, const QColor &colour)
{
    QPixmap pm = base.pixmap(32, 32);
    if (pm.isNull()) {
        pm = QPixmap(32, 32);
        pm.fill(Qt::transparent);
    }
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    QRect band(0, 19, 32, 13);
    p.fillRect(band, colour);
    QFont f = p.font();
    f.setBold(true);
    f.setPixelSize(11);
    p.setFont(f);
    p.setPen(Qt::white);
    p.drawText(band, Qt::AlignCenter, word);
    return QIcon(pm);
}

QIcon dwgIcon(const QIcon &base)
{
    return bandIcon(base, QStringLiteral("DWG"), QColor(190, 25, 25));
}

// Put act right after `after` in w (menu or toolbar); at the end when `after` is not there.
void insertAfter(QWidget *w, QAction *after, QAction *act)
{
    const QList<QAction *> list = w->actions();
    int i = after ? list.indexOf(after) : -1;
    if (i >= 0 && i + 1 < list.size())
        w->insertAction(list.at(i + 1), act);
    else
        w->addAction(act);
}

// Where dwgtask.py puts the DXF: DWG_OUT there = DWGTASK_OUT when set (not empty), else Documents/LibreCAD/from-dwg.
// Machines with Controlled Folder Access on set DWGTASK_OUT outside Documents (INSTALL-TH 7 d, Lenovo 2026-11-01).
QString fromDwgDir()
{
    const QString env = qEnvironmentVariable("DWGTASK_OUT");
    if (!env.isEmpty())
        return QDir::cleanPath(QDir::fromNativeSeparators(env));
    return QDir::homePath() + QStringLiteral("/Documents/LibreCAD/from-dwg");
}

QString findPython()
{
    const QString env = qEnvironmentVariable("PYTHON");
    if (!env.isEmpty() && QFileInfo(env).isFile())
        return env;
    // every python.exe on PATH, not only the first: the WindowsApps stub may come first
    for (const QString &dir : qEnvironmentVariable("PATH").split(QDir::listSeparator(), Qt::SkipEmptyParts)) {
        const QFileInfo fi(QDir(dir).filePath(QStringLiteral("python.exe")));
        if (fi.isFile() && !fi.absoluteFilePath().contains(QStringLiteral("WindowsApps"), Qt::CaseInsensitive))
            return fi.absoluteFilePath();
    }
    // python.org per-user install, newest first (Python314 before Python39: by number, not by name)
    QDir progs(QDir::homePath() + QStringLiteral("/AppData/Local/Programs/Python"));
    QStringList dirs = progs.entryList({QStringLiteral("Python3*")}, QDir::Dirs);
    std::sort(dirs.begin(), dirs.end(), [](const QString &a, const QString &b) { return a.mid(6).toInt() > b.mid(6).toInt(); });
    for (const QString &d : dirs)
        if (QFileInfo::exists(progs.filePath(d + QStringLiteral("/python.exe"))))
            return progs.filePath(d + QStringLiteral("/python.exe"));
    return QString();
}

QString lastLines(const QString &text, int n)
{
    QStringList l = text.split('\n', Qt::SkipEmptyParts);
    while (l.size() > n)
        l.removeFirst();
    return l.join('\n');
}

// File name shown on the active tab ("a.dxf[*]", maybe " [Draft Mode]" after it).
QString tabFileName(QMdiSubWindow *sub)
{
    return sub->windowTitle().section(QStringLiteral("[*]"), 0, 0).trimmed();
}

} // namespace

QString LC_DwgOpen::name() const
{
    return tr8("เปิด DWG");
}

QString LC_DwgOpen::saveTitle()
{
    return tr8("บันทึกเป็น DWG");
}

QString LC_DwgOpen::diffTitle()
{
    return tr8("เทียบแบบสองรุ่น");
}

PluginCapabilities LC_DwgOpen::getCapabilities() const
{
    // No entry in the Plugins menu (see the header). Called once from QC_ApplicationWindow::loadPlugins after the
    // menus and toolbars exist; add our actions once the event loop runs.
    QTimer::singleShot(0, const_cast<LC_DwgOpen *>(this), &LC_DwgOpen::install);
    return PluginCapabilities();
}

void LC_DwgOpen::execComm(Document_Interface *, QWidget *, QString)
{
    chooseAndOpen();
}

QMainWindow *LC_DwgOpen::mainWindow() const
{
    for (QWidget *w : QApplication::topLevelWidgets())
        if (w->inherits("QC_ApplicationWindow"))
            return qobject_cast<QMainWindow *>(w);
    return nullptr;
}

void LC_DwgOpen::install()
{
    if (installed)
        return;
    QMainWindow *win = mainWindow();
    if (!win)
        return;
    installed = true;
    QMenu *file = win->menuBar()->findChild<QMenu *>(QStringLiteral("File"));
    QToolBar *tb = win->findChild<QToolBar *>(QStringLiteral("file_toolbar"));
    const QIcon fallback = win->style()->standardIcon(QStyle::SP_DialogOpenButton);

    QAction *open = win->findChild<QAction *>(QStringLiteral("FileOpen"));
    auto *actOpen = new QAction(dwgIcon(open ? open->icon() : fallback), tr8("เปิด DWG…"), this);
    actOpen->setObjectName(QStringLiteral("FileOpenDwg"));
    QString tip = tr8("เปิด DWG: แปลงเป็น DXF ด้วย LibreDWG ก่อน (ไฟล์ DWG ไม่ถูกแก้ · DXF อยู่ใน %1)")
                      .arg(QDir::toNativeSeparators(fromDwgDir()));
    actOpen->setToolTip(tip);
    actOpen->setStatusTip(tip);
    connect(actOpen, &QAction::triggered, this, &LC_DwgOpen::chooseAndOpen);

    QAction *save = win->findChild<QAction *>(QStringLiteral("FileSave"));
    QAction *saveAs = win->findChild<QAction *>(QStringLiteral("FileSaveAs"));
    auto *actSave = new QAction(dwgIcon(save ? save->icon() : fallback), tr8("บันทึกเป็น DWG…"), this);
    actSave->setObjectName(QStringLiteral("FileSaveDwg"));
    tip = tr8("บันทึกแบบที่เปิดอยู่เป็น DWG จากไฟล์ DXF ของแบบนี้ (รุ่นเท่า DWG ต้นฉบับเมื่อรู้ ไม่งั้น AutoCAD 2000 · "
              "ไฟล์ DXF ไม่ถูกแก้ · DWG เดิมเก็บเป็น .bak)");
    actSave->setToolTip(tip);
    actSave->setStatusTip(tip);
    connect(actSave, &QAction::triggered, this, [this] { saveAsDwg(QString()); });

    auto *actDiff = new QAction(bandIcon(open ? open->icon() : fallback, QStringLiteral("A|B"), QColor(20, 90, 170)),
                                diffTitle() + tr8("…"), this);
    actDiff->setObjectName(QStringLiteral("FileCompareDrawing"));
    tip = tr8("เทียบแบบที่เปิดอยู่กับรุ่นก่อน (DXF หรือ DWG): เทา = เหมือน · เขียว = เพิ่ม · แดง = หายไป · ส้ม = ย้ายเลเยอร์ "
              "· ไฟล์ทั้งสองไม่ถูกแก้");
    actDiff->setToolTip(tip);
    actDiff->setStatusTip(tip);
    connect(actDiff, &QAction::triggered, this, [this] { compare(QString()); });

    if (file) {
        insertAfter(file, open, actOpen);
        insertAfter(file, saveAs ? saveAs : save, actSave);
        insertAfter(file, actSave, actDiff);
    }
    if (tb) {
        insertAfter(tb, open, actOpen);
        insertAfter(tb, tb->actions().contains(saveAs) ? saveAs : save, actSave);
        insertAfter(tb, actSave, actDiff);
    }

    const QString autoOpen = qEnvironmentVariable("LC_DWGOPEN_FILE");
    if (!autoOpen.isEmpty())
        QTimer::singleShot(500, this, [this, autoOpen] { openDwg(autoOpen); });
    const QString autoSave = qEnvironmentVariable("LC_DWGSAVE_TARGET");
    if (!autoSave.isEmpty())
        QTimer::singleShot(3000, this, [this, autoSave] { saveAsDwg(autoSave); });
    const QString autoDiff = qEnvironmentVariable("LC_DWGDIFF_OLD");
    if (!autoDiff.isEmpty())
        QTimer::singleShot(3000, this, [this, autoDiff] { compare(autoDiff); });
}

bool LC_DwgOpen::runTask(const QStringList &args, const QString &title, const QString &busy, QString *out,
                         QString *version, QStringList *notes, QString *ask, QString *whole)
{
    QMainWindow *win = mainWindow();
    const QString python = findPython();
    const QString tools = QDir::homePath() + QStringLiteral("/dxf-tools");
    const QString script = tools + QStringLiteral("/dwgtask.py");
    if (python.isEmpty() || !QFileInfo::exists(script)) {
        if (!out)  // a check: the job itself says it
            return false;
        QMessageBox::warning(win, title,
                             boxPath(tr8("ต้องมี Python (python.org) ที่ลง ezdxf แล้ว และ "), script));
        return false;
    }

    QProcess proc;
    QProcessEnvironment pe = QProcessEnvironment::systemEnvironment();
    pe.remove(QStringLiteral("LC_DWGOPEN_FILE"));
    pe.remove(QStringLiteral("LC_DWGSAVE_TARGET"));
    pe.remove(QStringLiteral("LC_DWGSAVE_BOX"));
    pe.remove(QStringLiteral("LC_DWGDIFF_OLD"));
    proc.setProcessEnvironment(pe);
    proc.setWorkingDirectory(tools);
    proc.setProcessChannelMode(QProcess::MergedChannels);

    QProgressDialog dlg(busy, QString(), 0, 0, win);
    dlg.setWindowTitle(title);
    dlg.setWindowModality(Qt::WindowModal);
    dlg.setMinimumDuration(0);
    dlg.setCancelButton(nullptr);
    if (out)
        dlg.show();
    else  // a check: most take well under a second (a stat), the box only when it reads a DWG
        QTimer::singleShot(700, &dlg, [&dlg] { dlg.show(); });

    QEventLoop loop;
    QTimer timeout;
    timeout.setSingleShot(true);
    connect(&proc, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished), &loop, &QEventLoop::quit);
    connect(&proc, &QProcess::errorOccurred, &loop, [&loop](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart)
            loop.quit();
    });
    connect(&timeout, &QTimer::timeout, &loop, &QEventLoop::quit);
    QApplication::setOverrideCursor(Qt::WaitCursor);
    proc.start(python, QStringList{QStringLiteral("-I"), script} + args);
    timeout.start(kTimeoutMs);
    if (proc.state() != QProcess::NotRunning || proc.error() != QProcess::FailedToStart)
        loop.exec();
    const bool timedOut = proc.state() != QProcess::NotRunning;
    if (timedOut) {
        proc.kill();
        proc.waitForFinished(5000);
    }
    QApplication::restoreOverrideCursor();
    dlg.close();

    const QString log = QString::fromUtf8(proc.readAll()).replace(QStringLiteral("\r"), QString());
    // "รุ่น DWG: AutoCAD 2018 (เท่าต้นฉบับ)" - todwg's version line (dwgtask.py todwg), empty when it is not there;
    // "แจ้ง: <line>" - a line for the end box (card step 161 c), in the order printed;
    // "ถาม: <line>" - todwg asks before writing over a DWG changed since (card step 161 b, exit 3)
    const QString verTag = tr8("รุ่น DWG: ");
    const QString noteTag = tr8("แจ้ง: ");
    const QString askTag = tr8("ถาม: ");
    if (out)
        out->clear();
    if (version)
        version->clear();
    if (notes)
        notes->clear();
    if (ask)
        ask->clear();
    if (whole)
        *whole = log;
    for (const QString &line : log.split('\n')) {
        if (out && line.startsWith(QStringLiteral("OUT: ")))
            *out = line.mid(5).trimmed();
        else if (version && line.startsWith(verTag))
            *version = line.mid(verTag.size()).trimmed();
        else if (notes && line.startsWith(noteTag))
            *notes << line.mid(noteTag.size()).trimmed();
        else if (ask && line.startsWith(askTag))
            *ask = line.mid(askTag.size()).trimmed();
    }

    const bool failed = timedOut || proc.exitStatus() != QProcess::NormalExit || proc.exitCode() != 0;
    if (!out)  // a check: no box - the caller goes on as it did before there were checks
        return !failed;
    if (ask && !ask->isEmpty() && !timedOut && proc.exitStatus() == QProcess::NormalExit && proc.exitCode() == 3)
        return false;  // nothing written, the caller asks the user
    if (failed || out->isEmpty() || !QFileInfo::exists(*out)) {
        const QString why = timedOut ? tr8("ทำงานนานเกิน %1 วินาที — หยุดแล้ว").arg(kTimeoutMs / 1000)
                          : proc.error() == QProcess::FailedToStart ? tr8("เรียก %1 ไม่ได้").arg(python)
                                                                     : tr8("แปลงไม่สำเร็จ (rc %1)").arg(proc.exitCode());
        QMessageBox::warning(win, title, why + QStringLiteral("\n\n") + lastLines(log, 15));
        return false;
    }
    return true;
}

void LC_DwgOpen::chooseAndOpen()
{
    QSettings settings(QStringLiteral("LibreCAD"), QStringLiteral("dwgopen"));
    QString dir = settings.value(QStringLiteral("lastDir")).toString();
    if (dir.isEmpty() || !QFileInfo(dir).isDir())
        dir = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    const QString dwg = QFileDialog::getOpenFileName(mainWindow(), tr8("เปิด DWG"), dir, tr8("DWG (*.dwg)"));
    if (dwg.isEmpty())
        return;
    settings.setValue(QStringLiteral("lastDir"), QFileInfo(dwg).absolutePath());
    openDwg(dwg);
}

void LC_DwgOpen::openDwg(const QString &dwg)
{
    QMainWindow *win = mainWindow();
    const QFileInfo src(dwg);
    if (!src.isFile()) {
        QMessageBox::warning(win, name(), boxPath(tr8("ไม่พบไฟล์\n"), dwg));
        return;
    }

    // Same place as DWG_OUT in ~/dxf-tools/dwgtask.py: <name>.dxf there is what an older dwgtask.py makes (no --own).
    // Until 2026-11-01 this was Documents/LibreCAD/from-dwg even with DWGTASK_OUT set (Lenovo: never asked, always redid).
    const QString expected = fromDwgDir() + QLatin1Char('/') + src.completeBaseName() + QStringLiteral(".dxf");
    // card step 161 b (2026-12-16): does this DWG's DXF still go with it? "changed" / "other" = a warning, "แปลงใหม่"
    // the default; same / unknown = as before. Card step 161 g (2026-12-19): which DXF is this DWG's is dwgtask.py's
    // ("DXF: <path>" of check --own; "none" = not made yet) - asked every time, not only when <name>.dxf is there.
    // An older dwgtask.py (it ignores --own) / a failed check = <name>.dxf, as before.
    const QString stateTag = tr8("สถานะ: ");
    const QString dxfTag = QStringLiteral("DXF: ");
    QString whole, state, made;
    QStringList notes;
    if (runTask({QStringLiteral("check"), src.absoluteFilePath(), QStringLiteral("--own")}, name(),
                tr8("กำลังตรวจ %1 …").arg(src.fileName()), nullptr, nullptr, &notes, nullptr, &whole))
        for (const QString &line : whole.split('\n')) {
            if (line.startsWith(stateTag))
                state = line.mid(stateTag.size()).trimmed();
            else if (line.startsWith(dxfTag))
                made = line.mid(dxfTag.size()).trimmed();
        }
    if (state.isEmpty() || (state != QStringLiteral("none") && made.isEmpty()))
        made = expected;
    else if (state == QStringLiteral("none"))
        made.clear();
    const QFileInfo old(made);
    if (!made.isEmpty() && old.exists()) {
        const bool stale = state == QStringLiteral("changed") || state == QStringLiteral("other");
        QString text = tr8("%1 เคยแปลงไว้แล้ว (%2)")
                           .arg(old.fileName(),  // C digits: QDateTime::toString gave Thai ones here (12-16 shot)
                                QLocale::c().toString(old.lastModified(), QStringLiteral("yyyy-MM-dd HH:mm")));
        for (const QString &n : notes)
            text += tr8("\n• ") + n;
        text += tr8("\n\nแปลงใหม่ ⇒ DXF เดิมถูกเก็บเป็น .bak-<เวลา> ข้างไฟล์ ไม่หาย");
        QMessageBox box(stale ? QMessageBox::Warning : QMessageBox::Question, name(), text, QMessageBox::NoButton,
                        win);
        QPushButton *useOld = box.addButton(tr8("เปิดไฟล์ที่แปลงไว้"), QMessageBox::AcceptRole);
        QPushButton *redo = box.addButton(tr8("แปลงใหม่"), QMessageBox::DestructiveRole);
        box.addButton(QMessageBox::Cancel);
        box.setDefaultButton(stale ? redo : useOld);
        roomyButtons(box);
        box.exec();
        if (box.clickedButton() == useOld) {
            QMetaObject::invokeMethod(win, "slotFileOpen", Qt::QueuedConnection, Q_ARG(QString, made));
            return;
        }
        if (box.clickedButton() != redo)
            return;
    }

    QString out;
    QStringList openNotes;
    if (!runTask({QStringLiteral("dwg"), src.absoluteFilePath()}, name(),
                 tr8("กำลังแปลง %1 …\n(ไฟล์ใหญ่ใช้ราว 15 วินาที)").arg(src.fileName()), &out, nullptr, &openNotes))
        return;
    if (win && win->statusBar())
        win->statusBar()->showMessage(tr8("แปลงจาก DWG แล้ว: %1").arg(QDir::toNativeSeparators(out)), 10000);
    QMetaObject::invokeMethod(win, "slotFileOpen", Qt::QueuedConnection, Q_ARG(QString, out));
    // card step 162 a: dwg's "แจ้ง:" lines (ODA read the DWG, LibreDWG could not) - one bullet each, "⚠" = a
    // warning; queued after slotFileOpen, so the box comes once the drawing is open
    if (!openNotes.isEmpty())
        showNotes(name(), boxPath(tr8("เปิดแล้ว: "), out), openNotes);
}

// lead + one bullet a note ("⚠" = a warning), once the events queued before it (slotFileOpen) are done
void LC_DwgOpen::showNotes(const QString &title, const QString &lead, const QStringList &notes)
{
    QString text = lead;
    bool warn = false;
    for (const QString &n : notes) {
        text += tr8("\n• ") + n;
        warn = warn || n.startsWith(QChar(0x26A0));
    }
    QMetaObject::invokeMethod(
        this,
        [win = mainWindow(), title, text, warn] {
            if (warn)
                QMessageBox::warning(win, title, text);
            else
                QMessageBox::information(win, title, text);
        },
        Qt::QueuedConnection);
}

QString LC_DwgOpen::activeDxfPath(QMdiSubWindow *sub)
{
    QMainWindow *win = mainWindow();
    const QString shown = tabFileName(sub);
    QStringList found;
    auto consider = [&](const QString &path) {
        const QFileInfo fi(path);
        if (fi.fileName().compare(shown, Qt::CaseInsensitive) == 0 && fi.isFile()
            && !found.contains(fi.absoluteFilePath(), Qt::CaseInsensitive))
            found << fi.absoluteFilePath();
    };
    // the tab's tooltip holds the full path of a file opened in this tab
    if (QMdiArea *mdi = sub->mdiArea())
        for (QTabBar *bar : mdi->findChildren<QTabBar *>())
            if (bar->currentIndex() >= 0)
                consider(bar->tabToolTip(bar->currentIndex()));
    // Recent Files: LibreCAD's file menu has a sub menu whose actions carry the full path as data, newest first
    if (QMenu *file = win->menuBar()->findChild<QMenu *>(QStringLiteral("File")))
        for (QMenu *m : file->findChildren<QMenu *>())
            for (QAction *a : m->actions())
                if (a->isVisible() && a->data().type() == QVariant::String)
                    consider(a->data().toString());

    if (found.size() == 1)
        return found.first();
    if (found.size() > 1) {
        bool ok = false;
        const QString pick = QInputDialog::getItem(win, saveTitle(), tr8("มีไฟล์ชื่อ %1 หลายที่ — แบบที่เปิดอยู่คือไฟล์ไหน").arg(shown),
                                                   found, 0, false, &ok);
        return ok ? pick : QString();
    }
    const QString pick = QFileDialog::getOpenFileName(win, tr8("แบบที่เปิดอยู่ (%1) คือไฟล์ไหน").arg(shown),
                                                      QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation),
                                                      tr8("DXF (*.dxf)"));
    return pick;
}

// The DXF on disk of the active drawing, saved first when the user says so. Empty = none / the user stopped.
QString LC_DwgOpen::savedDxf(const QString &title, const SavedTexts &t, bool test)
{
    QMainWindow *win = mainWindow();
    QMdiArea *mdi = win ? win->findChild<QMdiArea *>() : nullptr;
    QMdiSubWindow *sub = mdi ? mdi->activeSubWindow() : nullptr;
    if (!sub) {
        QMessageBox::information(win, title, tr8("ยังไม่มีแบบเปิดอยู่"));
        return QString();
    }

    // 1. the job reads the DXF on disk: unsaved changes or a drawing never saved -> save it first
    const bool unnamed = !tabFileName(sub).endsWith(QStringLiteral(".dxf"), Qt::CaseInsensitive);
    if (!test && (unnamed || sub->isWindowModified())) {
        QAction *saveAct = win->findChild<QAction *>(unnamed ? QStringLiteral("FileSaveAs") : QStringLiteral("FileSave"));
        if (!unnamed) {
            QMessageBox box(QMessageBox::Question, title,
                            tr8("แบบนี้มีการแก้ที่ยังไม่ได้บันทึก (LibreCAD ขึ้น * ทันทีที่เปิดไฟล์ แม้ยังไม่ได้แก้)\n\n") + t.made,
                            QMessageBox::NoButton, win);
            QPushButton *saveFirst = box.addButton(t.goOn, QMessageBox::AcceptRole);
            QPushButton *asSaved = box.addButton(t.asSaved, QMessageBox::ActionRole);
            box.addButton(QMessageBox::Cancel);
            box.setDefaultButton(saveFirst);
            roomyButtons(box);
            box.exec();
            if (box.clickedButton() == saveFirst) {
                if (saveAct)
                    saveAct->trigger();
            } else if (box.clickedButton() != asSaved) {
                return QString();
            }
        } else if (saveAct) {
            QMessageBox::information(win, title, t.unnamed);
            saveAct->trigger();
        }
        if (!tabFileName(sub).endsWith(QStringLiteral(".dxf"), Qt::CaseInsensitive)) {
            QMessageBox::information(win, title, t.stopped);
            return QString();
        }
    }

    // 2. which file on disk
    return activeDxfPath(sub);
}

void LC_DwgOpen::compare(const QString &presetOld)
{
    QMainWindow *win = mainWindow();
    const bool test = !presetOld.isEmpty();
    const QString dxf = savedDxf(diffTitle(), {tr8("จะเทียบจากไฟล์ DXF ที่บันทึกไว้"), tr8("บันทึก DXF ก่อนแล้วเทียบ"),
                                               tr8("เทียบจากไฟล์ที่บันทึกไว้"),
                                               tr8("แบบนี้ยังไม่เคยบันทึก — บันทึกเป็นไฟล์ .dxf ก่อน แล้วจะเทียบต่อ"),
                                               tr8("ยังไม่ได้บันทึกเป็นไฟล์ .dxf — ยกเลิกการเทียบ")}, test);
    if (dxf.isEmpty())
        return;
    QString old = presetOld;
    if (!test) {
        QSettings settings(QStringLiteral("LibreCAD"), QStringLiteral("dwgopen"));
        QString dir = settings.value(QStringLiteral("lastDiffDir")).toString();
        if (dir.isEmpty() || !QFileInfo(dir).isDir())
            dir = QFileInfo(dxf).absolutePath();
        old = QFileDialog::getOpenFileName(win, tr8("เลือกแบบรุ่นก่อน ที่จะเทียบกับ %1").arg(QFileInfo(dxf).fileName()), dir,
                                           tr8("แบบ DXF / DWG (*.dxf *.dwg)"));
        if (old.isEmpty())
            return;
        settings.setValue(QStringLiteral("lastDiffDir"), QFileInfo(old).absolutePath());
    }
    if (QFileInfo(old) == QFileInfo(dxf)) {
        QMessageBox::information(win, diffTitle(), tr8("เลือกไฟล์เดียวกับแบบที่เปิดอยู่ — เลือกรุ่นก่อนของแบบนี้"));
        return;
    }
    QString out;
    QStringList notes;
    if (!runTask({QStringLiteral("diff"), QFileInfo(old).absoluteFilePath(), dxf}, diffTitle(),
                 tr8("กำลังเทียบ %1 กับ %2 …\n(แบบใหญ่ใช้ราวครึ่งนาที)").arg(QFileInfo(dxf).fileName(), QFileInfo(old).fileName()),
                 &out, nullptr, &notes))
        return;
    QMetaObject::invokeMethod(win, "slotFileOpen", Qt::QueuedConnection, Q_ARG(QString, out));
    if (win->statusBar())
        win->statusBar()->showMessage(tr8("เทียบแล้ว · ") + notes.value(0), 15000);
    if (!test || qEnvironmentVariable("LC_DWGSAVE_BOX") == QStringLiteral("1"))
        showNotes(diffTitle(), boxPath(tr8("แบบเทียบ: "), out), notes);
}

void LC_DwgOpen::saveAsDwg(const QString &presetTarget)
{
    QMainWindow *win = mainWindow();
    const bool test = !presetTarget.isEmpty();
    const QString dxf = savedDxf(saveTitle(), {tr8("DWG จะทำจากไฟล์ DXF ที่บันทึกไว้"), tr8("บันทึก DXF ก่อนแล้วแปลง"),
                                               tr8("แปลงจากไฟล์ที่บันทึกไว้"),
                                               tr8("แบบนี้ยังไม่เคยบันทึก — บันทึกเป็นไฟล์ .dxf ก่อน แล้วจะแปลงเป็น DWG ต่อ"),
                                               tr8("ยังไม่ได้บันทึกเป็นไฟล์ .dxf — ยกเลิกการบันทึกเป็น DWG")}, test);
    if (dxf.isEmpty())
        return;

    // 3. where to write: card step 161 g (2026-12-19) - the DWG the drawing came from (`dwgtask.py source <dxf>`, its
    //    side file's "source"; writing over it has todwg's question when it changed since). None known (a DXF from
    //    elsewhere / an older dwgtask.py) = the last folder saved to + the DXF's name, as before - which, for a DXF
    //    from B saved last to A, went over A's DWG of that name (and <name> (<folder>).dxf is not the DWG's name).
    QString target = presetTarget;
    if (!test) {
        QSettings settings(QStringLiteral("LibreCAD"), QStringLiteral("dwgopen"));
        const QString srcTag = tr8("ต้นฉบับ: ");
        QString start, whole;
        if (runTask({QStringLiteral("source"), dxf}, saveTitle(),
                    tr8("กำลังหา DWG ต้นฉบับของ %1 …").arg(QFileInfo(dxf).fileName()), nullptr, nullptr, nullptr,
                    nullptr, &whole))
            for (const QString &line : whole.split('\n'))
                if (line.startsWith(srcTag))
                    start = QDir::fromNativeSeparators(line.mid(srcTag.size()).trimmed());
        if (start.isEmpty()) {
            QString dir = settings.value(QStringLiteral("lastSaveDir")).toString();
            if (dir.isEmpty() || !QFileInfo(dir).isDir())
                dir = QFileInfo(dxf).absolutePath();
            start = dir + QStringLiteral("/") + QFileInfo(dxf).completeBaseName() + QStringLiteral(".dwg");
        }
        target = QFileDialog::getSaveFileName(win, saveTitle(), start, tr8("DWG (*.dwg)"));
        if (target.isEmpty())
            return;
        if (!target.endsWith(QStringLiteral(".dwg"), Qt::CaseInsensitive))
            target += QStringLiteral(".dwg");
        settings.setValue(QStringLiteral("lastSaveDir"), QFileInfo(target).absolutePath());
    }

    QString out, version, ask;
    QStringList notes;
    const QStringList args{QStringLiteral("todwg"), dxf, QFileInfo(target).absoluteFilePath()};
    const QString busy = tr8("กำลังบันทึก %1 เป็น DWG …").arg(QFileInfo(dxf).fileName());
    bool done = runTask(args, saveTitle(), busy, &out, &version, &notes, &ask);
    if (!done && !ask.isEmpty()) {
        // card step 161 b (2026-12-16): the DWG there changed after it was opened / last saved (edited in
        // AutoCAD?) - todwg wrote nothing; writing over it is the user's call (the old one is kept as .bak-<time>)
        if (test) {
            if (win->statusBar())
                win->statusBar()->showMessage(tr8("ถาม: ") + ask, 15000);
            return;
        }
        QMessageBox box(QMessageBox::Warning, saveTitle(), ask, QMessageBox::NoButton, win);
        QPushButton *over = box.addButton(tr8("บันทึกทับ (ของเดิมเก็บเป็น .bak)"), QMessageBox::DestructiveRole);
        QPushButton *cancel = box.addButton(QMessageBox::Cancel);
        box.setDefaultButton(cancel);
        roomyButtons(box);
        box.exec();
        if (box.clickedButton() != over)
            return;
        done = runTask(args + QStringList{QStringLiteral("--overwrite")}, saveTitle(), busy, &out, &version, &notes);
    }
    if (!done)
        return;
    if (version.isEmpty())  // an older dwgtask.py without the line: a plain phrase, not a guessed version
        version = tr8("รุ่นตามที่ dwgtask.py เลือก");
    if (win->statusBar())
        win->statusBar()->showMessage(tr8("บันทึก DWG แล้ว · %1: %2").arg(version, QDir::toNativeSeparators(out)), 15000);
    if (test && qEnvironmentVariable("LC_DWGSAVE_BOX") != QStringLiteral("1"))
        return;
    // the "แจ้ง:" lines (card step 161 c): one bullet each; one starting "⚠" (something did not come back) = a warning
    QString text = boxPath(boxPath(tr8("บันทึกแล้ว: "), out) + tr8("\n\nแบบ %1 · ทำจาก ").arg(version), dxf);
    bool lost = false;
    for (const QString &n : notes) {
        text += tr8("\n• ") + n;
        lost = lost || n.startsWith(QChar(0x26A0));
    }
    text += (notes.isEmpty() ? QStringLiteral("\n") : QStringLiteral("\n\n"))
            + tr8("ถ้ามี DWG ชื่อนี้อยู่ก่อน ไฟล์เดิมถูกเก็บเป็น .bak-<เวลา> ข้างไฟล์");
    if (lost)
        QMessageBox::warning(win, saveTitle(), text);
    else
        QMessageBox::information(win, saveTitle(), text);
}
