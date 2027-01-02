#include "cycler/remote.h"
#include "cycler/compareview.h"

#include "app/plot.h"
#include "app/theme.h"
#include "app/thermo.h"
#include "core/pcaplive.h"
#include "cycler/channeloverview.h"
#include "cycler/cyclerwindow.h"
#include "cycler/livedialog.h"
#include "cycler/remoteclient.h"
#include "cycler/runview.h"
#include "cycler/teststore.h"

#include <QtWidgets>
#include <QLocalServer>
#include <cmath>

using namespace echem;

namespace {
QString u(const char *t) { return QString::fromUtf8(t); }
QJsonArray list(const QStringList &l) { return QJsonArray::fromStringList(l); }
QJsonObject ok(QJsonObject o = {}) { o[u("ok")] = true; return o; }
QJsonObject no(const QString &why, const QStringList &choices = {}) {   // a question of the program is an answer with its choices
    QJsonObject o{{u("ok"), false}, {u("error"), why}};
    if (!choices.isEmpty()) o[u("choices")] = list(choices);
    return o;
}
QString plain(const QString &t) { return (Qt::mightBeRichText(t) ? QTextDocumentFragment::fromHtml(t).toPlainText() : t).trimmed(); }
int find(const QStringList &names, const QString &what) {   // the whole name first, then the only one that begins so
    int hit = -1;
    for (int i = 0; i < names.size(); ++i) if (!names[i].compare(what, Qt::CaseInsensitive)) return i;
    for (int i = 0; i < names.size(); ++i) if (!what.isEmpty() && names[i].startsWith(what, Qt::CaseInsensitive)) { if (hit >= 0) return -1; hit = i; }
    return hit;
}
bool number(QString t, double *v) {
    bool good = false;
    *v = t.replace(QLatin1Char(','), QLatin1Char('.')).toDouble(&good);
    return good && std::isfinite(*v);
}
void name(QObject *o, const char *commands) { if (o) o->setProperty("commands", QString::fromLatin1(commands)); }
bool cyclesAsked(const BtsChannelInfo &c) { return !c.hasPlan || c.left.state == TimeLeft::NoMatch || c.left.fromCycles; }   // as in the tile's menu
// a value into a box, with its range and unit said when it does not fit
template <class Box> QJsonObject put(Box *b, const QString &t) {
    double v = 0;
    if (!b->isEnabled()) return no(u("Not possible now"));
    if (!number(t, &v) || v < b->minimum() || v > b->maximum()) return no(u("A number from %1 to %2").arg(b->minimum()).arg(b->maximum()));
    if constexpr (std::is_same_v<Box, QSpinBox>) { if (v != std::floor(v)) return no(u("A whole number")); b->setValue(int(v)); }
    else b->setValue(v);
    return {};
}
QStringList texts(const QTabBar *t) { QStringList n; for (int i = 0; i < t->count(); ++i) if (t->isTabVisible(i)) n << t->tabText(i); return n; }
QJsonObject busyDialog() { return no(u("A dialog is open. Close it first.")); }
}  // namespace

QString CyclerRemote::path(const QString &p) const { return p.isEmpty() ? p : QDir::cleanPath(QDir(cwd_.isEmpty() ? QDir::currentPath() : cwd_).absoluteFilePath(p)); }
RunView *CyclerRemote::run() const { return qobject_cast<RunView *>(w_->tabs_->currentWidget()); }
QStringList CyclerRemote::pages() const { return texts(w_->tabs_->tabBar()); }
// a channel by its name, or by the end of it where exactly one fits (1-3 for 37-1-3); several fit: only those stay in names
static int findChannel(QStringList *names, const QString &text) {
    for (int k = 0; k < names->size(); ++k)
        if (!names->at(k).compare(text, Qt::CaseInsensitive)) return k;
    if (text.isEmpty()) return -1;
    QStringList fit;
    for (const QString &n : *names)
        if (n.endsWith(QLatin1Char('-') + text)) fit << n;
    if (fit.size() == 1) return int(names->indexOf(fit.first()));
    if (!fit.isEmpty()) *names = fit;
    return -1;
}

QJsonObject CyclerRemote::busy() const { return w_->running_ || w_->liveRunning() ? no(u("Busy: following BTS, a replay or the simulator. Stop it first."), {u("stop")}) : QJsonObject(); }
void CyclerRemote::add(const char *n, const char *args, const char *help, const char *example, std::function<QJsonObject(QStringList)> run) {
    commands_ << Command{u(n), u(args), u(help), u(example), std::move(run)};
}

QJsonObject CyclerRemote::state() const {
    QJsonObject o{{u("page"), w_->tabs_->tabText(w_->tabs_->currentIndex())}, {u("pages"), list(pages())}, {u("simulator"), w_->simulator()},
                  {u("following_bts"), w_->liveRunning() && w_->session_->options().source == LiveSession::Network}, {u("running"), w_->running_ || w_->liveRunning()},
                  {u("overview"), w_->overview_->listToggle_->isChecked() ? u("list") : u("tiles")}, {u("status"), list({w_->statusLeft_->text(), w_->statusRight_->text()})},
                  {u("cell"), w_->cell_->text()}, {u("dialog"), QApplication::activeModalWidget() != nullptr}};
    if (w_->session_) {
        o[u("channels")] = int(w_->session_->overviewSnapshot().channels.size());
        o[u("source")] = w_->liveSource_->text(), o[u("recording")] = w_->liveRec_->text(), o[u("bts_files")] = w_->liveBts_->text();
    }
    if (const RunView *r = run()) o[u("run")] = QJsonObject{{u("name"), r->cell()}, {u("view"), r->views_->tabText(r->views_->currentIndex())}, {u("views"), list(texts(r->views_))},
                                                            {u("summary"), plain(r->summary_)}, {u("findings"), r->findings_->toPlainText()},
                                                            {u("times"), r->timeLeft_->text()}, {u("mass_mg"), r->mass_->value()},
                                                            {u("mass_error_mg"), r->massError_->value()}, {u("cell_kind"), r->kind_->currentText()},
                                                            {u("reference"), r->refCycle_->currentText()}, {u("first"), r->first_->value()}, {u("last"), r->last_->value()}};
    return o;
}

QJsonObject CyclerRemote::channels() const {
    QJsonArray all;
    if (!w_->session_) return no(u("Not following BTS"), {u("follow INTERFACE"), u("simulate 8"), u("replay FILE")});
    const auto snap = w_->session_->overviewSnapshot();
    for (const BtsChannelInfo &c : snap.channels) {
        QJsonObject o{{u("channel"), btsChannelName(c.key)}, {u("state"), btsTileName(btsTile(c))}};
        const auto put = [&o](const char *k, double v) { if (std::isfinite(v)) o[u(k)] = v; };
        const LeftText t(c, snap.captureTime);
        if (c.testId) {
            o[u("test")] = qint64(c.testId), o[u("records_received")] = qint64(c.records);
            if (const QString n = TestStore::cellName(TestStore::id({c.key, c.testId}), c.barcode); !n.isEmpty()) o[u("name")] = n;
        }
        if (const double h = btsLastHeard(c); h > 0) put("last_message_s", std::max(0.0, snap.captureTime - h));   // ago
        if (!t.stale.isEmpty()) o[u("stale")] = t.stale;
        if (const BtsStatus *s = btsReading(c)) {
            put("voltage_V", s->v), put("current_mA", s->i * 1e3);
            put("charge_capacity_mAh", s->qCharge * 1e3), put("discharge_capacity_mAh", s->qDischarge * 1e3);
            put("charge_energy_mWh", s->eCharge * 1e3), put("discharge_energy_mWh", s->eDischarge * 1e3);
            if (s->cycle > 0) o[u("cycle")] = s->cycle;
            if (s->step > 0) o[u("step")] = s->step;
            if (!t.testElapsed.isEmpty()) put("elapsed_s", btsTestSeconds(c));
            if (!t.stepElapsed.isEmpty()) put("step_elapsed_s", s->stepTime);
        }
        // estimates: the middle, and between which two values
        if (!t.stepRemaining.isEmpty()) put("step_remaining_s", (c.stepLeft.low + c.stepLeft.high) / 2), o[u("step_remaining_range_s")] = QJsonArray{c.stepLeft.low, c.stepLeft.high};
        if (!t.testRemaining.isEmpty()) put("test_remaining_s", c.left.seconds), o[u("test_remaining_range_s")] = QJsonArray{c.left.low, c.left.high};
        if (!t.cycles.isEmpty()) o[u("cycles_remaining")] = c.left.cycles;
        if (const int n = c.testId ? TestStore::cyclesInTotal(TestStore::id({c.key, c.testId})) : 0; n && cyclesAsked(c)) o[u("cycles_in_total")] = n;
        all << o;
    }
    return ok({{u("channels"), all}});
}

// FILE [--replace] of the test shown; the kind from the name
QJsonObject CyclerRemote::write(QStringList a, const QString &cmd) {
    const bool replace = a.removeAll(u("--replace"));
    const RunView *r = run();
    if (!r || r->data_.isEmpty()) return no(u("No test is shown."), pages());
    const QString f = path(a.join(' ')), end = QFileInfo(f).suffix().toLower();
    const QStringList ends = cmd == u("save") ? QStringList{u("csv")} : QStringList{u("xlsx"), u("md")};
    if (f.isEmpty() || !ends.contains(end)) { QStringList c; for (const QString &e : ends) c << cmd + u(" FILE.") + e; return no(u("Which file?"), c); }
    if (QFileInfo(f).isDir()) return no(u("This is a folder: ") + f);
    if (!replace && QFileInfo::exists(f)) return no(u("%1 exists. Replace it?").arg(f), {cmd + ' ' + f + u(" --replace")});
    QString why;
    if (!r->writeTo(f, &why, end == u("csv") ? RunView::Record : end == u("md") ? RunView::Summary : RunView::Workbook)) return no(u("Not saved: ") + why);
    return ok({{u("file"), f}});
}

CyclerRemote::CyclerRemote(CyclerWindow *w) : QObject(w), w_(w) {
    add("help", "[COMMAND | page index|methods|references|follow | about]", "All commands; or a page of the Help menu, opened in the window", "help page methods", [this](const QStringList &a) {
        const QString t = a.value(0).toLower();
        if (t == u("about")) return ok({{u("text"), u("LibreCycler %1. Battery cycling data, and live from the cycler's network traffic: nothing is sent to the cycler.").arg(QApplication::applicationVersion())}});
        if (t == u("page")) {
            const QStringList p{u("index"), u("methods"), u("references"), u("follow")};
            const int k = a.size() > 1 ? find(p, a[1]) : 0;
            return k < 0 ? no(u("Which page?"), p) : ok({{u("text"), w_->showHelp(p[k])->toPlainText()}});
        }
        QJsonArray all;
        for (const Command &c : commands_) if (t.isEmpty() || c.name == t) all << QJsonObject{{u("command"), c.name}, {u("arguments"), c.args}, {u("help"), c.help}, {u("example"), u("librecycler-cli ") + c.example}};
        return all.isEmpty() ? no(u("No command ") + t, {u("help")}) : ok({{u("commands"), all}});
    });
    add("state", "", "Page, pages, simulator or not, whether it follows BTS, recording, and the test shown with its findings", "state", [this](const QStringList &) { return ok(state()); });
    add("page", "NAME", "Shows a page: the overview or an open test", "page Overview", [this](const QStringList &a) {
        QStringList n;   // all, also hidden: the numbers must fit
        for (int i = 0; i < w_->tabs_->count(); ++i) n << w_->tabs_->tabText(i);
        const int k = findChannel(&n, a.join(' '));
        if (k < 0 || !w_->tabs_->isTabVisible(k)) return no(u("Which page?"), pages());
        w_->tabs_->setCurrentIndex(k);
        return ok(state());
    });
    add("close", "", "Closes the test shown. Files are not changed", "close", [this](const QStringList &) {
        if (!run()) return no(u("No test is shown."), pages());
        if (run() == w_->simulation_ && w_->running_) return busy();
        w_->closeRun(w_->tabs_->currentIndex());
        return ok(state());
    });
    addSources();
    addRun();
    add("thermometer", "[SENSOR name TEXT | place cell|room | correction °C | log on|off]", "The USB thermometers; or sets one", "thermometer 1-2 place cell", [this](QStringList a) {
        const auto now = w_->thermo_->readings();
        auto kept = ThermoLabel::settings();
        QStringList keys;
        for (const ThermoReading &r : now) keys << r.info.key;
        if (!a.isEmpty()) {
            const int k = find(keys, a[0]);
            if (k < 0) return no(now.isEmpty() ? u("No USB thermometer found. Plug it in.") : u("Which sensor?"), keys);
            const QString what = a.value(1).toLower(), v = QStringList(a.mid(2)).join(' ').trimmed();
            QVariantMap m = kept.value(keys[k]);
            if (m.isEmpty()) m = {{u("sensor"), keys[k]}, {u("used"), now[k].used}, {u("offset"), 0.0}, {u("place"), now[k].atCell ? u("cell") : u("room")}};
            double c = 0;
            if (what == u("name")) m[what] = v;
            else if (what == u("place") && (v == u("cell") || v == u("room"))) {
                if (v == u("cell") && now[k].info.internal()) return no(u("This is the reader's own temperature, never the cell's."), {u("room")});
                m[what] = v;
            } else if (what == u("correction")) {
                if (!number(v, &c) || std::abs(c) > 20) return no(u("A number from -20 to 20 (°C)"));
                m[u("offset")] = c;
            } else if (what == u("log") && (v == u("on") || v == u("off"))) m[u("used")] = v == u("on");
            else return no(u("What?"), {u("name TEXT"), u("place cell"), u("place room"), u("correction 0.5"), u("log on"), u("log off")});
            kept[keys[k]] = m;
            w_->thermo_->keep(kept);
        }
        QJsonArray all;
        for (const ThermoReading &r : w_->thermo_->readings()) {
            const QVariantMap m = kept.value(r.info.key);
            QJsonObject o{{u("sensor"), r.info.key}, {u("model"), r.info.model()}, {u("name"), m.value(u("name")).toString()}, {u("place"), r.atCell ? u("cell") : u("room")},
                          {u("correction_C"), m.value(u("offset")).toDouble()}, {u("log"), r.used}, {u("port"), r.info.port()}};
            if (std::isfinite(r.celsius)) o[u("temperature_C")] = r.celsius;
            all << o;
        }
        return ok({{u("sensors"), all}});
    });
    add("theme", "light|dark|system", "Appearance of the window", "theme light", [this](const QStringList &a) {
        const QStringList n{u("light"), u("dark"), u("system")};
        const QStringList shown{u("&Light"), u("&Dark"), u("Follow the &desktop")};
        const int k = find(n, a.value(0));
        if (k < 0) return no(u("Which?"), n);
        for (const QMenu *m : w_->findChildren<QMenu *>()) for (QAction *x : m->actions()) if (x->text() == shown[k]) x->trigger();
        return ok({{u("theme"), n[k]}});
    });
    add("points", "on|off", "Shows the measured points in the plots", "points on", [this](const QStringList &a) {
        if (a.value(0) != u("on") && a.value(0) != u("off")) return no(u("Which?"), {u("on"), u("off")});
        for (const QMenu *m : w_->findChildren<QMenu *>()) for (QAction *x : m->actions()) if (x->text() == u("Show measured &points") && x->isChecked() != (a[0] == u("on"))) x->trigger();
        return ok({{u("points"), a[0]}});
    });
    add("compare", "[group NAME=TEXT | with GROUP | export FILE.csv|FILE.png]", "The open tests side by side: twins in groups, differences against their scatter", "compare", [this](const QStringList &a) {
        CompareView *c = w_->compareOpen();
        if (!c) return no(u("Open two or more tests with a complete cycle first."), {u("open FILE FILE")});
        const QString k = a.value(0).toLower(), v = a.mid(1).join(' ');
        if (k == u("group") && !(v.contains('=') && c->setGroup(v.section('=', 1), v.section('=', 0, 0)))) return no(u("Which cells?"), {u("compare group NAME=TEXT")});
        if (k == u("with") && !c->setReference(v)) return no(u("No such group: ") + v, {u("compare")});
        if (k == u("export")) {
            const QString f = path(v);
            if (f.isEmpty() || QFileInfo::exists(f)) return no(f.isEmpty() ? u("Which file?") : u("%1 exists.").arg(f), {u("compare export FILE.csv")});
            if (!c->writeTo(f)) return no(u("Not saved: ") + f, {u("compare export FILE.csv")});
        } else if (!k.isEmpty() && k != u("group") && k != u("with")) return no(u("What?"), {u("compare"), u("compare group NAME=TEXT"), u("compare with GROUP"), u("compare export FILE.csv")});
        return ok({{u("comparison"), c->text()}});
    });
    add("texts", "", "Every text in view: labels, buttons, tabs, table headings", "texts", [this](const QStringList &) {
        QJsonArray t;
        for (const QWidget *x : w_->findChildren<QWidget *>()) {
            if (!x->isVisible()) continue;
            QString s;
            if (const auto *l = qobject_cast<const QLabel *>(x)) s = l->text();
            else if (const auto *b = qobject_cast<const QAbstractButton *>(x)) s = b->text();
            else if (const auto *c = qobject_cast<const QComboBox *>(x)) s = c->currentText();
            else if (const auto *e = qobject_cast<const QTextBrowser *>(x)) s = e->toPlainText();
            if (!s.isEmpty()) t << s;
        }
        for (int i = 0; i < w_->tabs_->count(); ++i) t << w_->tabs_->tabText(i);
        return ok({{u("texts"), t}});
    });
    add("picture", "FILE.png [WIDTHxHEIGHT] [--replace]", "A picture of the window, also in another size", "picture window.png 1366x768", [this](QStringList a) {
        const bool replace = a.removeAll(u("--replace"));
        static const QRegularExpression size(u("^(\\d{3,4})x(\\d{3,4})$"));
        QSize want;
        if (const auto m = size.match(a.value(a.size() - 1)); a.size() > 1 && m.hasMatch()) want = QSize(m.captured(1).toInt(), m.captured(2).toInt()), a.removeLast();
        const QString f = path(a.join(' '));
        if (f.isEmpty()) return no(u("Which file?"), {u("picture FILE.png")});
        if (!replace && QFileInfo::exists(f)) return no(u("%1 exists. Replace it?").arg(f), {u("picture ") + f + u(" --replace")});
        const QSize before = w_->size();
        if (want.isValid()) w_->resize(want), QApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
        const QImage shot = w_->grab().toImage();
        if (want.isValid()) w_->resize(before);
        return shot.save(f) ? ok({{u("file"), f}, {u("size"), u("%1x%2").arg(shot.width()).arg(shot.height())}}) : no(u("Not saved: ") + f, {u("picture FILE.png")});
    });
    add("quit", "[--yes]", "Closes the program; --yes: also while it follows BTS, a replay or the simulator runs", "quit", [this](const QStringList &a) {
        const bool yes = a.contains(u("--yes"));
        if (!yes && !busy().isEmpty()) return no(w_->quitQuestion(), {u("quit --yes")});
        // the answer first, then the window (Help windows, too). A run started in between is not ended by this quit:
        // the quit is dropped, and the run goes on
        QTimer::singleShot(100, w_, [this, yes, runs = w_->runs_] {
            if (w_->runs_ != runs || QApplication::activeModalWidget()) return;   // a run since, or a dialog opened
            w_->quitYes_ = yes;
            const bool closed = w_->close();
            w_->quitYes_ = false;
            if (closed) QApplication::closeAllWindows();
        });
        return ok();
    });
}

void CyclerRemote::addSources() {
    const auto started = [this] {   // startSession says why not in said_
        return w_->running_ || w_->liveRunning() ? ok(state()) : no(u("Not started"));
    };
    add("simulator", "[on|off]", "Instrument menu: Simulator (on) or Neware BTS (off); simulate starts it", "simulator on", [this](const QStringList &a) {
        const int k = a.isEmpty() ? 0 : find({u("on"), u("off")}, a[0]);
        if (k < 0) return no(u("On or off?"), {u("simulator on"), u("simulator off")});
        if (const auto b = busy(); !b.isEmpty()) return b;
        w_->setSimulator(k == 0);
        return ok(state());
    });
    add("open", "[--join] FILE...", "Opens cycling data (.ndax, .nda, .xlsx, .ndc, .csv), each in its page; --join: as one test", "open test.ndax", [this](QStringList a) {
        const bool join = a.removeAll(u("--join"));
        QStringList f;
        for (const QString &p : a) if (f << path(p); !QFileInfo::exists(f.last())) return no(u("No such file: ") + f.last());
        if (f.isEmpty()) return no(u("Which files?"), {u("open FILE")});
        w_->openFiles(f, join);
        return ok(state());
    });
    add("follow", "[INTERFACE [PORT [FOLDER]]]", "Without arguments: the network interfaces. Else follows BTS live there (port 8001) and records in the folder", "follow eth0 8001", [this, started](const QStringList &a) {
        QString why;
        const auto all = LiveCapture::interfaces(&why);
        QJsonArray l;
        QStringList names;
        for (const auto &i : all) names << i.name, l << QJsonObject{{u("interface"), i.name}, {u("label"), i.label}};
        if (a.isEmpty()) return names.isEmpty() ? no(why.isEmpty() ? u("No network interfaces") : why) : ok({{u("interfaces"), l}, {u("folder"), LiveDialog::savedCaptureDir()}});
        if (const auto b = busy(); !b.isEmpty()) return b;
        const int k = find(names, a[0]);
        if (k < 0) return no(u("Which interface?"), names);
        const int port = a.size() > 1 ? a[1].toInt() : 8001;
        if (port < 1 || port > 65535) return no(u("A port from 1 to 65535"));
        LiveSession::Options o;
        o.source = LiveSession::Network, o.iface = all[k].name, o.ifaceLabel = all[k].label, o.port = quint16(port);
        o.recordDir = a.size() > 2 ? path(QStringList(a.mid(2)).join(' ')) : LiveDialog::savedCaptureDir();
        w_->startSession(o);
        return started();
    });
    add("simulate", "[cell|8|24 [60|600|3600|max]]", "Starts the simulator (simulated data): one cell with the schedule, or a cycler with 8 or 24 channels; times real time", "simulate 8 max", [this, started](const QStringList &a) {
        if (const auto b = busy(); !b.isEmpty()) return b;
        const int kind = a.isEmpty() ? w_->simKind_->currentIndex() : find({u("cell"), u("8"), u("24")}, a[0]);
        const int speed = a.size() < 2 ? w_->simSpeed_->currentIndex() : int(QStringList{u("60"), u("600"), u("3600"), u("max")}.indexOf(a[1]));
        if (kind < 0) return no(u("Simulate what: cell, 8 or 24 channels."), {u("simulate cell"), u("simulate 8 600"), u("simulate 24 max")});
        if (speed < 0) return no(u("Speed (times real time): 60, 600, 3600 or max."), {u("60"), u("600"), u("3600"), u("max")});
        w_->setSimulator(true);
        w_->simKind_->setCurrentIndex(kind), w_->simSpeed_->setCurrentIndex(speed), w_->sourceChanged();
        if (kind == 0) w_->startSimulation();
        else w_->startSimulatedCycler(w_->simKind_->currentData().toInt(), w_->simSpeed_->currentData().toDouble());
        return started();
    });
    add("schedule", "[capacity|rate|high|low|rest|cycles VALUE]", "Schedule of the simulated cell: mAh, C rate, V, V, min, number", "schedule cycles 20", [this](const QStringList &a) {
        const QStringList n{u("capacity"), u("rate"), u("high"), u("low"), u("rest"), u("cycles")};
        QDoubleSpinBox *box[] = {w_->capMah_, w_->cRate_, w_->vHigh_, w_->vLow_, w_->restMin_};
        if (!a.isEmpty()) {
            const int k = find(n, a[0]);
            if (k < 0) return no(u("Which value?"), n);
            if (const auto b = busy(); !b.isEmpty()) return b;
            if (const auto e = k < 5 ? put(box[k], a.value(1)) : put(w_->nCycles_, a.value(1)); !e.isEmpty()) return e;
        }
        return ok({{u("capacity_mAh"), box[0]->value()}, {u("rate_C"), box[1]->value()}, {u("high_V"), box[2]->value()}, {u("low_V"), box[3]->value()}, {u("rest_min"), box[4]->value()}, {u("cycles"), w_->nCycles_->value()}});
    });
    add("replay", "FILE [SPEED]", "Replays a capture (.pcapng); SPEED times real time, 0 as fast as possible", "replay capture.pcapng 60", [this, started](const QStringList &a) {
        double v = 60;
        const QString f = path(a.value(0));
        if (!QFileInfo(f).isFile()) return no(u("Which capture?"), {u("replay FILE.pcapng 60")});
        if (a.size() > 1 && (!number(a[1], &v) || v < 0)) return no(u("Which speed?"), {u("1"), u("10"), u("60"), u("600"), u("0")});
        if (const auto b = busy(); !b.isEmpty()) return b;
        w_->startReplay(f, v);
        return w_->session_ ? ok(state()) : started();
    });
    add("stop", "", "Stops following BTS, the replay or the simulator. The cycler goes on", "stop", [this](const QStringList &) {
        if (busy().isEmpty()) return no(u("Nothing runs."));
        w_->stopRun();
        return ok(state());
    });
    add("clear", "", "Clears the overview after a session", "clear", [this](const QStringList &) {
        if (const auto b = busy(); !b.isEmpty()) return b;
        w_->clearOverview();
        return ok(state());
    });
    add("folder", "[--show]", "Folder of the recordings; --show opens it", "folder", [this](const QStringList &a) {
        const QString d = w_->session_ && !w_->session_->options().recordDir.isEmpty() ? w_->session_->options().recordDir : LiveDialog::savedCaptureDir();
        if (a.contains(u("--show")) && (!QDir().mkpath(d) || !QDesktopServices::openUrl(QUrl::fromLocalFile(d)))) return no(u("Could not open ") + d);
        return ok({{u("folder"), d}});
    });
    add("channels", "", "All values of the tiles, with units; times in s; what is not known is left out", "channels", [this](const QStringList &) { return channels(); });
    add("channel", "NAME", "Opens the test of a channel; the end of the name is enough where only one fits (1-8)", "channel 37-1-8", [this](const QStringList &a) {
        if (w_->liveRunning()) w_->pollLive();   // what "channels" says is there
        QStringList n;
        for (const auto &c : w_->overview_->channels_) if (c.testId) n << btsChannelName(c.key);
        const int k = findChannel(&n, a.join(' '));
        if (k < 0 || !w_->overview_->openChannel(n[k])) return no(n.isEmpty() ? u("No channel has a test.") : u("Which channel?"), n);
        return ok(state());
    });
    for (const bool asList : {false, true})
        add(asList ? "list" : "tiles", "", asList ? "The overview as a list" : "The overview as tiles", asList ? "list" : "tiles", [this, asList](const QStringList &) {
            w_->tabs_->setCurrentWidget(w_->overview_);
            w_->overview_->listToggle_->setChecked(asList);
            return ok(state());
        });
    // the test of a channel ("page": the test shown), its key in the store
    const auto test = [this](const QString &who, QString *id, const BtsChannelInfo **info) {
        if (w_->liveRunning()) w_->pollLive();
        QStringList n{u("page")};
        if (who == u("page")) { if (run()) *id = run()->property("testStore").toString(); return id->isEmpty() ? no(u("No test is shown."), pages()) : QJsonObject(); }
        for (const auto &c : w_->overview_->channels_) if (c.testId) {
            n << btsChannelName(c.key);
        }
        QStringList names = n.mid(1);
        if (const int k = findChannel(&names, who); k >= 0)
            for (const auto &c : w_->overview_->channels_)
                if (c.testId && btsChannelName(c.key) == names[k]) return *id = TestStore::id({c.key, c.testId}), *info = &c, QJsonObject();
        if (names.size() < n.size() - 1) n = names;
        return no(u("Which channel?"), n);
    };
    add("name", "CHANNEL|page|cell TEXT", "Names the cell of a channel or of the test shown (no text: the barcode is cleared); cell: the box Cell name", "name 37-1-8 Cell A", [this, test](const QStringList &a) {
        const QString t = QStringList(a.mid(1)).join(' ').trimmed();
        if (a.value(0) == u("cell")) { if (!w_->cell_->isEnabled()) return no(u("Not possible now")); w_->cell_->setText(t); return ok(state()); }
        QString id;
        const BtsChannelInfo *c = nullptr;
        if (const auto e = test(a.value(0), &id, &c); !e.isEmpty()) return e;
        TestStore::setName(id, t, c ? c->barcode : run()->data().barcode);
        w_->labelRuns();
        if (w_->session_) { const auto s = w_->session_->overviewSnapshot(); w_->overview_->setChannels(s.channels, s.captureTime, w_->sessionEmpty_); }
        return ok({{u("name"), t}});
    });
    add("cycles", "CHANNEL|page N", "Cycles in total of a test whose schedule is not known, for the time remaining; 0: not known", "cycles 37-1-8 200", [this, test](const QStringList &a) {
        QString id;
        const BtsChannelInfo *c = nullptr;
        if (const auto e = test(a.value(0), &id, &c); !e.isEmpty()) return e;
        if (c ? !cyclesAsked(*c) : run()->total_->isHidden()) return no(u("Not needed: the schedule is known, or the test does not run."));
        bool good = false;
        const int n = a.value(1).toInt(&good);
        if (!good || n < 0 || n > 100000) return no(u("How many cycles?"), {u("cycles ") + a[0] + u(" 200")});
        TestStore::setCyclesInTotal(id, n);
        w_->pollLive();
        return ok({{u("cycles_in_total"), n}});
    });
}

void CyclerRemote::addRun() {
    const auto shown = [this](const char *n, const char *args, const char *help, const char *example, std::function<QJsonObject(RunView *, const QStringList &)> f) {
        add(n, args, help, example, [this, f](const QStringList &a) { RunView *r = run(); return r && !r->data_.isEmpty() ? f(r, a) : no(u("No test is shown."), pages()); });
    };
    shown("view", "NAME", "Shows a plot of the test", "view Fade", [this](RunView *r, const QStringList &a) {
        QStringList n;
        for (int i = 0; i < r->views_->count(); ++i) n << r->views_->tabText(i);
        const int k = find(n, a.join(' '));
        if (k < 0 || !r->views_->isTabVisible(k) || !r->views_->isTabEnabled(k)) return no(u("Which plot?"), texts(r->views_));
        r->views_->setCurrentIndex(k);
        return ok(state());
    });
    shown("cyclerange", "FIRST LAST | latest", "Cycles shown in the plot; latest: the last five", "cyclerange 1 20", [this](RunView *r, const QStringList &a) {
        if (a.value(0) == u("latest")) {
            if (!r->follow_->isEnabled()) return no(u("Not possible now"));
            r->follow_->setChecked(true);
            return ok(state());
        }
        double x = 0, y = 0;
        const int lo = r->first_->minimum(), hi = r->last_->maximum();
        if (!number(a.value(0), &x) || !number(a.value(1), &y) || x > y || x < lo || y > hi || x != std::floor(x) || y != std::floor(y)) return no(u("Which cycles? %1 to %2").arg(lo).arg(hi), {u("cyclerange FIRST LAST"), u("cyclerange latest")});
        r->first_->setValue(lo), r->last_->setValue(int(y)), r->first_->setValue(int(x));   // neither box holds the other back
        return ok(state());
    });
    shown("set", "mass MG | masserror MG | cell voltages|cathode|anode|full | reference formation|first|N | dqcycle N | dqstep MV | temperature time|cycle", "Settings of the test shown", "set reference 3", [this](RunView *r, const QStringList &a) {
        const QString k = a.value(0).toLower(), v = a.value(1).toLower();
        QJsonObject e;
        if (k == u("mass")) e = put(r->mass_, v);
        else if (k == u("masserror")) e = put(r->massError_, v);
        else if (k == u("cell") && (v == u("voltages") || cellKindFrom(v) != CellKind::Auto)) r->kind_->setCurrentIndex(int(cellKindFrom(v)));
        else if (k == u("dqcycle")) e = put(r->dqCycle_, v);
        else if (k == u("dqstep")) e = put(r->dqBin_, v);
        else if (k == u("temperature") && (v == u("time") || v == u("cycle"))) r->tempAgainst_->setCurrentIndex(v == u("cycle")), emit r->tempAgainst_->activated(v == u("cycle"));
        else if (k == u("reference") && (v == u("formation") || v == u("first"))) r->refCycle_->setCurrentIndex(v == u("first")), emit r->refCycle_->activated(v == u("first"));
        else if (k == u("reference") && v.toInt() > 0) r->refCycle_->setEditText(v), emit r->refCycle_->lineEdit()->editingFinished();
        else return no(u("What?"), {u("mass MG"), u("masserror MG"), u("cell cathode"), u("cell anode"), u("cell full"), u("cell voltages"), u("reference formation"), u("reference first"), u("reference N"), u("dqcycle N"), u("dqstep MV"), u("temperature time"), u("temperature cycle")});
        return e.isEmpty() ? ok(state()) : e;
    });
    shown("table", "[values|cycles]", "The key numbers, or the table of cycles and steps", "table cycles", [](RunView *r, const QStringList &a) {
        QJsonArray rows;
        QStringList head;
        if (a.value(0) == u("cycles")) {
            for (int c = 0; c < r->tree_->columnCount(); ++c) head << r->tree_->headerItem()->text(c);
            const std::function<void(const QTreeWidgetItem *)> row = [&](const QTreeWidgetItem *it) {
                QStringList t;
                for (int c = 0; c < head.size(); ++c) t << it->text(c);
                if (!t.join(QString()).isEmpty()) rows << list(t);
                for (int k = 0; k < it->childCount(); ++k) row(it->child(k));
            };
            for (int k = 0; k < r->tree_->topLevelItemCount(); ++k) row(r->tree_->topLevelItem(k));
        } else if (a.isEmpty() || a[0] == u("values")) {
            for (int k = 0; k < r->values_->rowCount(); ++k) {
                QStringList t;
                for (int c = 0; c < r->values_->columnCount(); ++c) t << (r->values_->item(k, c) ? r->values_->item(k, c)->text() : QString());
                rows << list(t);
            }
        } else return no(u("Which table?"), {u("values"), u("cycles")});
        return ok({{u("columns"), list(head)}, {u("rows"), rows}});
    });
    shown("zoom", "X0 X1 Y0 Y1 | all", "Part of the plot, in the units of its axes", "zoom all", [](RunView *r, const QStringList &a) {
        double v[4];
        bool good = a.size() == 4;
        for (int k = 0; good && k < 4; ++k) good = number(a[k], &v[k]);
        if (good && v[0] < v[1] && v[2] < v[3]) r->plot_->zoomTo(v[0], v[1], v[2], v[3]);
        else if (a.value(0) == u("all")) r->plot_->resetView();
        else return no(u("Which part?"), {u("zoom X0 X1 Y0 Y1"), u("zoom all")});
        return ok();
    });
    shown("copy", "", "Copies the results to the clipboard", "copy", [](RunView *r, const QStringList &) { r->copyResult(); return ok({{u("text"), QApplication::clipboard()->text()}}); });
    add("save", "FILE.csv [--replace]", "The test as a LibreCycler record", "save test.csv", [this](const QStringList &a) { return write(a, u("save")); });
    add("export", "FILE.xlsx|FILE.md [--replace]", "The test as an Excel workbook, or a summary for an AI assistant", "export test.xlsx", [this](const QStringList &a) { return write(a, u("export")); });
}

QJsonObject CyclerRemote::handle(const QJsonObject &q) {
    const QString n = q[u("cmd")].toString().toLower();
    QStringList a, names;
    for (const auto &v : q[u("args")].toArray()) a << v.toVariant().toString();
    cwd_ = q[u("cwd")].toString();
    if (QApplication::activeModalWidget() && !QStringList{u("state"), u("channels"), u("picture")}.contains(n)) return busyDialog();
    for (const Command &c : commands_) {
        names << c.name;
        if (c.name != n) continue;
        QString said;
        w_->said_ = &said;
        QJsonObject o = c.run(a);
        w_->said_ = nullptr;
        if (!said.isEmpty()) o[u("ok")] = false, o[u("error")] = said;
        return o;
    }
    return no(n.isEmpty() ? u("Which command?") : u("No command ") + n, names);
}
static constexpr qint64 kLongest = 1 << 20;   // bytes of one command
CyclerRemote::~CyclerRemote() {
    if (server_) server_->close();   // the socket goes before the lock is let go
}
bool CyclerRemote::listen(QString *why) {
    if (server_ && server_->isListening()) return true;
    const QString another = u("Commands (librecycler-cli) go to the window opened first");
    const auto refuse = [&](const QString &e) {
        *why = e;
        lock_.reset();
        return false;
    };
    QString err;
    const QString name = cyclerSocketName(&err, true);
    if (name.isEmpty()) return refuse(u("No commands from outside: ") + err);
    // one window per user: the lock first, before anything at the socket is touched. It is held as long as the window
    // lives, so a busy window is not taken for a crashed one
    if (!lock_) {
        auto lock = std::make_unique<QLockFile>(remoteLockPath(name));
        lock->setStaleLockTime(0);   // stale only when its program is gone
        if (!lock->tryLock(0))
            return refuse(lock->error() == QLockFile::LockFailedError ? another : u("No commands from outside: cannot lock ") + remoteLockPath(name));
        lock_ = std::move(lock);
    }
#ifdef Q_OS_UNIX
    // something at the socket's place while we hold the lock: removed only when it is our own socket and nobody answers
    // (left by a crash); a live one (an older version without the lock) or anything else stays, and we refuse
    {
        const QByteArray at = QFile::encodeName(name);
        struct stat st;
        if (::lstat(at.constData(), &st) == 0) {
            if (!S_ISSOCK(st.st_mode) || st.st_uid != ::getuid()) return refuse(u("No commands from outside: %1 is in the way").arg(name));
            QLocalSocket other;
            other.connectToServer(name);
            if (other.waitForConnected(1000)) return refuse(another);
            if (other.error() != QLocalSocket::ConnectionRefusedError) return refuse(u("No commands from outside: %1: %2").arg(name, other.errorString()));
            QLocalServer::removeServer(name);
        }
    }
#else
    // whoever answers at the name already (an older version without the lock, another TEMP folder) keeps it: Windows
    // lets a second listener share a pipe name, so this is the check there
    {
        QLocalSocket other;
        other.connectToServer(name);
        if (other.waitForConnected(300)) return refuse(another);
        // busy or refused: something is there all the same
        if (other.error() != QLocalSocket::ServerNotFoundError) return refuse(u("No commands from outside: %1: %2").arg(name, other.errorString()));
    }
#endif
    if (!server_) {
        server_ = new QLocalServer(this);
        connect(server_, &QLocalServer::newConnection, this, [this] {
            while (QLocalSocket *s = server_->nextPendingConnection()) {
                s->setReadBufferSize(kLongest);
                connect(s, &QLocalSocket::disconnected, s, &QObject::deleteLater);
                connect(s, &QLocalSocket::readyRead, this, [this, s] { read(s); });
                read(s);
            }
        });
    }
#ifdef Q_OS_WIN
    server_->setSocketOptions(QLocalServer::UserAccessOption);   // the pipe: this user only
#else
    // the socket's folder is this user's alone (remotename.h); no options: Qt would put a new socket over an old one
    server_->setSocketOptions(QLocalServer::NoOptions);
#endif
    if (!server_->listen(name)) return refuse(u("No commands from outside: ") + server_->errorString());
    return true;
}
static void send(QLocalSocket *s, const QJsonObject &o) { s->write(QJsonDocument(o).toJson(QJsonDocument::Compact) + '\n'), s->flush(); }
void CyclerRemote::read(QLocalSocket *s) {
    const QPointer<QLocalSocket> there = s;
    // too long: said once, the rest is read and dropped. Hanging up while the sender still writes loses the answer on macOS
    if (s->property("dropped").toBool()) { s->readAll(); return; }
    if (s->bytesAvailable() >= kLongest && !s->canReadLine()) { s->setProperty("dropped", true), s->readAll(), send(s, no(u("The command is too long."))); return; }
    while (there && s->canReadLine()) {
        QJsonParseError e;
        const auto d = QJsonDocument::fromJson(s->readLine(), &e);
        const QJsonObject o = d.isObject() ? handle(d.object()) : no(u("No JSON object: ") + e.errorString());
        if (there) send(s, o);
    }
}

void CyclerRemote::bind() {
    CyclerWindow &w = *w_;
    ChannelOverview &v = *w.overview_;
    name(w.cell_, "name"), name(w.measure_, "follow|simulate"), name(w.clear_, "clear"), name(w.stop_btn_, "stop");
    name(w.simKind_, "simulate"), name(w.simSpeed_, "simulate"), name(w.nCycles_, "schedule"), name(w.tabs_->tabBar(), "page|close|name"), name(w.thermo_, "thermometer");
    for (QWidget *b : {w.capMah_, w.cRate_, w.vHigh_, w.vLow_, w.restMin_}) name(b, "schedule");
    name(v.list_, "channels|channel"), name(v.open_, "channel"), name(v.listToggle_, "tiles|list");
    for (QAbstractButton *b : v.tiles_->findChildren<QAbstractButton *>()) name(b, "channels|channel|name|cycles");
    for (int i = 0; i < w.tabs_->count(); ++i) if (auto *r = qobject_cast<RunView *>(w.tabs_->widget(i))) {
        name(r->views_, "view"), name(r->plot_, "zoom|view"), name(r->tree_, "table"), name(r->values_, "table"), name(r->findings_, "state"), name(r->copy_, "copy"), name(r->export_, "save|export");
        for (QWidget *b : std::initializer_list<QWidget *>{r->mass_, r->dqCycle_, r->dqBin_, r->refCycle_, r->tempAgainst_}) name(b, "set");
        for (QWidget *b : std::initializer_list<QWidget *>{r->first_, r->last_, r->follow_}) name(b, "cyclerange");
        name(r->total_, "cycles");
    }
    const std::pair<const char *, const char *> entries[] = {{"Open…", "open"}, {"Open and join…", "open"}, {"Compare open tests", "compare"}, {"Replay a capture…", "replay"}, {"Open capture folder…", "folder"},
        {"USB thermometer…", "thermometer"}, {"Quit", "quit"}, {"Show measured &points", "points"}, {"&Light", "theme"}, {"&Dark", "theme"}, {"Follow the &desktop", "theme"}, {"Instructions", "help"}, {"Methods", "help"},
        {"References", "help"}, {"Following BTS live", "help"}, {"About LibreCycler", "help"}, {"Save as (LibreCycler record)…", "save"}, {"Export to Excel…", "export"}, {"Export for AI (Markdown summary)…", "export"}};
    for (const QMenu *m : w.findChildren<QMenu *>()) for (QAction *a : m->actions()) for (const auto &[text, cmd] : entries) if (a->text() == u(text)) name(a, cmd);
}

QStringList CyclerRemote::uncovered() {
    bind();
    QStringList out, names;
    for (const Command &c : commands_) names << c.name;
    const auto look = [&](const QObject *o, const QString &what) {
        const QStringList mine = o->property("commands").toString().split('|', Qt::SkipEmptyParts);
        if (mine.isEmpty()) out << what + u(" has no command");
        for (const QString &m : mine) if (!names.contains(m)) out << what + u(": no command ") + m;
    };
    for (const QMenu *m : w_->findChildren<QMenu *>()) for (const QAction *a : m->actions()) if (!a->menu() && !a->isSeparator()) look(a, u("Menu ") + a->text());
    for (const QWidget *x : w_->centralWidget()->findChildren<QWidget *>()) {
        const bool button = qobject_cast<const QAbstractButton *>(x);
        const bool other = qobject_cast<const QTextBrowser *>(x) || qobject_cast<const QComboBox *>(x) || qobject_cast<const QLineEdit *>(x) || qobject_cast<const QAbstractSpinBox *>(x) || qobject_cast<const QTabBar *>(x) || qobject_cast<const QAbstractItemView *>(x) || qobject_cast<const Plot *>(x);
        if (!button && !other) continue;
        bool inner = x->objectName().startsWith(u("qt_")) || qobject_cast<const QHeaderView *>(x);   // the parts Qt makes of a box, a row of tabs or a table
        for (const QObject *p = x->parent(); p; p = p->parent()) inner = inner || qobject_cast<const QComboBox *>(p) || (button && (qobject_cast<const QTabBar *>(p) || (qobject_cast<const QTableView *>(p) && x->parent() == p)));
        if (!inner) look(x, u(x->metaObject()->className()) + ' ' + (button ? static_cast<const QAbstractButton *>(x)->text() : x->objectName() + x->accessibleName() + x->toolTip()));
    }
    return out;
}
