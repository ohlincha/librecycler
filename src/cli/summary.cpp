#include "cli/summary.h"

#include "core/clinumber.h"
#include "core/comparison.h"
#include "core/cycfile.h"
#include "core/neware.h"

#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTextStream>

#include <algorithm>
#include <cmath>
#include <cstdio>

using namespace echem;

namespace {
const char *kHelp =
    "LibreCycler " LIBRECYCLER_VERSION ": battery cycler files\n"
    "  LibreCycler [FILE...]                 opens the window, each file in a tab\n"
    "  librecycler-cli --summary FILE...     capacities, first cycle and findings of each file, without a window\n"
    "      --compare              also compares the cells: twins in groups, difference against their scatter\n"
    "      --group \"NAME=TEXT\"    cells with TEXT in their name belong to group NAME (repeat; the first one is the reference)\n"
    "      --cell cathode|anode|full   what the cells are (cathode or anode: against lithium); else the file's, or from the voltages\n"
    "      --mass MG              active mass, mg (one file); else the file's\n"
    "      --mass-error MG        error of the weighing, mg; else the file's (0.1 assumed)\n"
    "      --reference formation|first|N   retention against this cycle; else the file's (after formation)\n"
    "      (a LibreCycler record keeps the weighing error, the kind of cell and the reference cycle set when it was saved)\n"
    "      --json | --csv         the answer as JSON; the comparison as a table\n"
    "  librecycler-cli COMMAND               drives the open window (help lists the commands)\n"
    "Numbers: a point or one comma as the decimal sign (0.5 or 0,5).\n"
    "Exit status: 0 done, 1 a file could not be read, 2 wrong use\n";

QString amount(const Quantity &q) {
    if (!std::isfinite(q.value)) return QStringLiteral("–");
    const double e = q.error;
    int dec = q.unit == QLatin1String("%") || std::abs(q.value) >= 10 ? 1 : 3;
    if (e > 0) dec = std::clamp(int(std::ceil(-std::log10(e))) + (e * std::pow(10, std::ceil(-std::log10(e))) < 3 ? 1 : 0), 0, 6);
    else if (q.unit.isEmpty()) dec = 0;
    QString s = QString::number(q.value, 'f', dec);
    if (e > 0) s += QStringLiteral(" ± %1").arg(e, 0, 'f', dec);
    return q.unit.isEmpty() ? s : s + QLatin1Char(' ') + q.unit;
}
QJsonValue number(double x) { return std::isfinite(x) ? QJsonValue(x) : QJsonValue(); }
QJsonArray findingsJson(const Findings &f) {
    QJsonArray a;
    for (const Finding &x : f) a << QJsonObject{{"level", levelName(x.level)}, {"text", x.text}, {"advice", x.advice}};
    return a;
}
}  // namespace

bool isSummaryCommand(const QStringList &args) {
    static const QStringList own{QStringLiteral("--help"), QStringLiteral("-h"), QStringLiteral("--version"), QStringLiteral("--summary"), QStringLiteral("--compare")};
    return own.contains(args.value(0));
}

int summaryCommand(QStringList args) {
    QTextStream out(stdout), err(stderr);
    out.setEncoding(QStringConverter::Utf8);
    if (args.contains(QStringLiteral("--help")) || args.contains(QStringLiteral("-h"))) { out << kHelp; return 0; }
    if (args.contains(QStringLiteral("--version"))) { out << "LibreCycler " LIBRECYCLER_VERSION "\n"; return 0; }
    CyclingInput common;
    int reference = 0;   // as the window's choice: 0 after formation, -1 the first cycle, > 0 this cycle
    bool compare = false, json = false, csv = false;
    QVector<QPair<QString, QString>> groups;
    QStringList files, once;
    for (int k = 0; k < args.size(); ++k) {
        const QString a = args[k];
        const auto wrong = [&](const QString &why) { err << why << "\n" << "librecycler-cli --help lists the options.\n"; return 2; };
        if (a == QLatin1String("--summary")) continue;
        if (a == QLatin1String("--compare")) compare = true;
        else if (a == QLatin1String("--json")) json = true;
        else if (a == QLatin1String("--csv")) csv = true;
        else if (a == QLatin1String("--group") || a == QLatin1String("--cell") || a == QLatin1String("--mass") || a == QLatin1String("--mass-error") ||
                 a == QLatin1String("--reference")) {
            // a value that is another option is none; --cell, --mass, --mass-error once only (--group: a list)
            if (k + 1 >= args.size() || args[k + 1].startsWith(QLatin1String("--"))) return wrong(a + QStringLiteral(" needs a value."));
            if (a != QLatin1String("--group") && !once.contains(a)) once << a;
            else if (a != QLatin1String("--group")) return wrong(a + QStringLiteral(" is given twice."));
            const QString v = args[++k];
            bool ok = true;
            if (a == QLatin1String("--cell")) ok = (common.kind = cellKindFrom(v)) != CellKind::Auto;
            else if (a == QLatin1String("--reference")) {   // formation: 0, first: -1, else a cycle from 1
                const int c = v.toInt(&ok);
                reference = v == QLatin1String("formation") ? 0 : v == QLatin1String("first") ? -1 : c;
                ok = v == QLatin1String("formation") || v == QLatin1String("first") || (ok && c > 0);
            }
            else if (a == QLatin1String("--mass") || a == QLatin1String("--mass-error")) {   // mg; 0.5 or 0,5
                double mg = 0;
                QString why;
                if (!clinum::positive(a, v, &mg, &why)) return wrong(why);
                const double g = mg / 1e3;   // a value so small that it is 0 in grams would mean "the file's mass"
                if (!(g > 0) || !std::isnormal(g)) return wrong(QStringLiteral("%1: %2 mg is too small").arg(a, v));
                (a == QLatin1String("--mass") ? common.massG : common.massErrorG) = g;
            }
            else if ((ok = v.contains(QLatin1Char('=')))) groups << qMakePair(v.section(QLatin1Char('='), 0, 0), v.section(QLatin1Char('='), 1));
            if (!ok) return wrong(QStringLiteral("%1 does not take \"%2\".").arg(a, v));
        } else if (a.startsWith(QLatin1String("--"))) return wrong(QStringLiteral("Unknown option %1.").arg(a));
        else files << a;
    }
    if (files.isEmpty()) { err << "No file given.\n" << kHelp; return 2; }
    if (common.massG > 0 && files.size() > 1) { err << "--mass is for one file.\n"; return 2; }
    int status = 0;
    QVector<CompareCell> cells;
    QStringList names;
    QJsonArray all;
    for (const QString &path : files) {
        CyclingInput in = common;
        QString why;
        const QString name = QFileInfo(path).completeBaseName();
        if (!(isCyclerFile(path) ? readCyclerFile(path, &in.data, &why) : readNeware(path, &in.data, &why))) {
            if (QFileInfo(path).isFile() && QFileInfo(path).size() == 0) why = QStringLiteral("the file is empty (0 bytes): export the test again");
            if (json) all << QJsonObject{{"file", path}, {"error", why}};
            else if (!csv) out << name << "\n  Not read: " << why << "\n\n";
            else err << name << ": " << why << "\n";
            status = 1;
            continue;
        }
        // what was not given here comes from the record's saved settings
        const CyclerData::Saved &saved = in.data.saved;
        if (!once.contains(QStringLiteral("--mass-error")) && saved.massErrorG > 0) in.massErrorG = saved.massErrorG;
        if (!once.contains(QStringLiteral("--cell")) && !saved.cell.isEmpty()) in.kind = cellKindFrom(saved.cell);
        const int ref = once.contains(QStringLiteral("--reference")) ? reference : saved.reference;
        CompareCell cell;
        in.referenceCycle = std::max(ref, 0);
        Result r = cycling(in, &cell.det);
        if (ref < 0) {   // the first complete cycle, as in the window
            for (const CycleRow &row : cell.det.rows)
                if (row.complete) { in.referenceCycle = row.cycle; break; }
            if (in.referenceCycle > 0) cell.det = {}, r = cycling(in, &cell.det);
        }
        cell.name = name, cell.massG = cell.det.massG, cell.nominalAh = in.data.nominalAh;
        if (cell.det.first.cycle) cells << cell, names << name;
        if (json) {
            QJsonArray values, cycles;
            for (const Quantity &q : r.values) values << QJsonObject{{"name", q.name}, {"value", number(q.value)}, {"error", q.error > 0 ? QJsonValue(q.error) : QJsonValue()}, {"unit", q.unit}};
            for (const CycleRow &c : cell.det.rows)
                cycles << QJsonObject{{"cycle", c.cycle}, {"complete", c.complete}, {"charge_mAh", c.qCharge * 1e3}, {"discharge_mAh", c.qDischarge * 1e3}, {"efficiency", number(c.ce)},
                                      {"charge_mA", number(c.iCharge * 1e3)}, {"discharge_mA", number(c.iDischarge * 1e3)}, {"constant_voltage_share", number(c.cvShare)}};
            all << QJsonObject{{"file", path}, {"mass_mg", cell.massG * 1e3}, {"mass_error_mg", cell.det.massErrorG * 1e3}, {"mass_error_assumed", cell.det.massErrorAssumed},
                               {"cell", cellKindName(cell.det.first.kind)}, {"reference_cycle", cell.det.referenceCycle}, {"usable", r.reportable()}, {"values", values}, {"findings", findingsJson(r.findings)}, {"cycles", cycles}};
        } else if (!csv) {
            out << name << "\n";
            if (r.reportable()) for (const Quantity &q : r.values) out << "  " << q.name << ": " << amount(q) << "\n";
            for (auto level : {Finding::Stop, Finding::Warning, Finding::Note})
                for (const Finding &f : r.findings)
                    if (f.level == level) out << "  [" << levelName(level) << "] " << f.text << (f.advice.isEmpty() ? QString() : QStringLiteral(" ") + f.advice) << "\n";
            out << "\n";
        }
    }
    QJsonObject root{{"files", all}};
    if ((compare || csv) && cells.size() < 2) {
        err << "A comparison needs two or more files with a complete cycle.\n";
        status = std::max(status, 2);
    } else if (compare || csv) {
        const QStringList twins = twinGroups(names);
        for (int k = 0; k < cells.size(); ++k) {
            cells[k].group = twins[k];
            for (const auto &g : groups) if (cells[k].name.contains(g.second, Qt::CaseInsensitive)) { cells[k].group = g.first; break; }
        }
        const Comparison c = compareCells(cells, groups.isEmpty() ? QString() : groups.first().first);
        if (json) {
            QJsonArray rows, who;
            for (const CompareCell &x : cells) who << QJsonObject{{"name", x.name}, {"group", x.group}};
            for (const CompareRow &row : c.rows) {
                QJsonArray gs, q;
                for (double v : row.q) q << number(v);
                for (int g = 0; g < c.groups.size(); ++g) {
                    QJsonObject o{{"group", c.groups[g]}, {"n", row.groups[g].n}, {"mean", number(row.groups[g].mean)}, {"lowest", number(row.groups[g].low)}, {"highest", number(row.groups[g].high)}};
                    if (g) o["difference"] = number(row.differences[g - 1].value), o["verdict"] = row.differences[g - 1].verdict;
                    gs << o;
                }
                rows << QJsonObject{{"name", row.name}, {"unit", row.unit}, {"cells", q}, {"groups", gs}};
            }
            root["comparison"] = QJsonObject{{"reference", c.groups.value(0)}, {"cells", who}, {"rows", rows}, {"findings", findingsJson(c.findings)}};
        } else out << (csv ? comparisonCsv(c, cells) : comparisonText(c, cells));
    }
    if (json) out << QJsonDocument(root).toJson();
    return status;
}
