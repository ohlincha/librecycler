// The first cycle read by the kind of cell, conflicts between a file's name and its test, and cells compared with each
// other, on synthetic cells. SYNTH_DIR=folder keeps the files (for pictures).
#include "core/comparison.h"
#include "core/cycfile.h"
#include "core/neware.h"

#include <QTemporaryDir>
#include <QtTest>
#include <cmath>

using namespace echem;

struct Cell {
    double massMg = 2, first = 150, last = 140;   // mAh/g: first charge, and the capacity at the slowest rate
    double cv = 0.05, firstOut = 140;             // constant-voltage share of the first charge; first discharge
    double fade = 0.93;                           // capacity from one rate to the next
    double vStart = 3.2, vTop = 4.0;
    bool stopInCharge = false, rests = false;
};

static CyclerData make(const Cell &c) {
    CyclerData d;
    d.activeMassG = c.massMg / 1e3, d.nominalAh = 0.17 * d.activeMassG;
    double t = 0;
    int step = 0;
    const auto record = [&](int cyc, CycStep k, double st, double v, double i, double q) {
        const bool ch = isCharge(k);
        d.cycle << cyc, d.step << step, d.stepCount << step, d.kind << k, d.t << t + st, d.stepT << st, d.v << v, d.i << i;
        d.qCharge << (ch ? q : 0), d.qDischarge << (isDischarge(k) ? q : 0), d.eCharge << (ch ? q * v : 0), d.eDischarge << (isDischarge(k) ? q * v : 0);
    };
    ++step, record(1, CycStep::Rest, 0, c.vStart, 0, 0), record(1, CycStep::Rest, 600, c.vStart, 0, 0), t += 601;
    const double rate[] = {0.1, 0.2, 0.5, 1, 2, 0.1};
    int cyc = 0;
    for (int b = 0; b < 6; ++b)
        for (int k = 0; k < 5; ++k) {
            ++cyc;
            const double level = c.last * (b == 5 ? 1 : std::pow(c.fade, b)) * d.activeMassG / 1e3, i = rate[b] * d.nominalAh;
            const double qc = cyc == 1 ? c.first * d.activeMassG / 1e3 : level * 1.002, qd = cyc == 1 ? c.firstOut * d.activeMassG / 1e3 : level;
            const double cv = cyc == 1 ? c.cv : 0.03;
            ++step;
            const int n = 60;
            for (int j = 0; j <= n; ++j) {
                const double x = double(j) / n, q = qc * x;
                if (c.stopInCharge && cyc == 30 && x > 0.4) return d;
                const bool hold = x > 1 - cv;
                record(cyc, CycStep::CccvCharge, qc * x / i * 3600, hold ? c.vTop : 3.45 + 0.02 * x + (c.vTop - 3.5) * std::pow(x / (1 - cv), 30), hold ? i * std::max(0.1, (1 - x) / cv) : i, q);
            }
            t += qc / i * 3600 + 1, ++step;
            for (int j = 0; j <= n; ++j) {
                const double x = double(j) / n;
                record(cyc, CycStep::CcDischarge, qd * x / i * 3600, x < 0.8 ? 3.38 - 0.03 * x : 3.356 - 1.356 * std::pow((x - 0.8) / 0.2, 1.5), -i, qd * x);
            }
            t += qd / i * 3600 + 1;
            if (c.rests && k == 4) ++step, record(cyc, CycStep::Rest, 0, 2.6 + 0.1 * b, 0, 0), record(cyc, CycStep::Rest, 600, 2.6 + 0.1 * b, 0, 0), t += 601;
        }
    return d;
}
static CyclerData anode(double firstIn = 7e-4) {   // cycles counted from the charge: the first discharge stands alone in cycle 1
    CyclerData d;
    d.activeMassG = 0.002;
    double t = 0;
    int step = 0;
    const auto half = [&](int cyc, bool ch, double q) {
        ++step;
        for (int j = 0; j <= 50; ++j) {
            const double x = j / 50.0, v = ch ? 0.1 + 0.1 * x + 1.3 * std::pow(x, 20) : 0.05 + (cyc == 1 ? 2.7 : 1.4) * std::pow(1 - x, 20);
            d.cycle << cyc, d.step << step, d.stepCount << step, d.kind << (ch ? CycStep::CcCharge : CycStep::CcDischarge), d.t << t + 720 * j, d.stepT << 720 * j, d.v << v;
            d.i << (ch ? 1 : -1) * 7e-5, d.qCharge << (ch ? q * x : 0), d.qDischarge << (ch ? 0 : q * x), d.eCharge << 0, d.eDischarge << 0;
        }
        t += 36001;
    };
    half(1, false, firstIn);
    for (int c = 2; c < 8; ++c) half(c, true, 5.6e-4), half(c, false, 5.65e-4);
    return d;
}
// a rest before each charge and each discharge; the resistance of each in every cycle, ohm
static CyclerData rested(bool chargeFirst, const QVector<double> &iOut, const QVector<double> &iIn, const QVector<double> &rOut, const QVector<double> &rIn) {
    CyclerData d;
    double t = 0;
    int step = 0;
    const auto record = [&](int cyc, CycStep k, double st, double v, double i, double q) {
        d.cycle << cyc, d.step << step, d.stepCount << step, d.kind << k, d.t << t + st, d.stepT << st, d.v << v, d.i << i;
        d.qCharge << (isCharge(k) ? q : 0), d.qDischarge << (isDischarge(k) ? q : 0), d.eCharge << 0, d.eDischarge << 0;
    };
    for (int c = 0; c < iOut.size(); ++c)
        for (bool charge : {chargeFirst, !chargeFirst}) {
            const double v0 = charge ? 3.1 : 3.9, i = charge ? iIn[c] : iOut[c], r = charge ? rIn[c] : rOut[c], s = charge ? 1 : -1;
            ++step, record(c + 1, CycStep::Rest, 0, v0, 0, 0), record(c + 1, CycStep::Rest, 600, v0, 0, 0), t += 600, ++step;
            for (int j = 0; j <= 40; ++j)
                record(c + 1, charge ? CycStep::CcCharge : CycStep::CcDischarge, 1e-3 / i * 90 * j, v0 + s * (i * r + 0.02 * j), s * i, 1e-3 * j / 40);
            t += 1e-3 / i * 3600 + 1, ++step;
            for (int j = 0; j <= 5; ++j)   // the rest of it slowly: the current before every rest is the same
                record(c + 1, charge ? CycStep::CcCharge : CycStep::CcDischarge, 100 * j, v0 + s * 0.8, s * 1e-5, 1e-5 * 100 * j / 3600);
            t += 501;
        }
    return d;
}
static CyclerData broughtDown(const CyclerData &full, double q) {   // a discharge alone in cycle 1, then the test
    CyclerData d;
    d.activeMassG = full.activeMassG, d.nominalAh = full.nominalAh;
    for (int j = 0; j <= 50; ++j) {
        const double x = j / 50.0;
        d.cycle << 1, d.step << 1, d.stepCount << 1, d.kind << CycStep::CcDischarge, d.t << 72 * j, d.stepT << 72 * j, d.v << 3.35 - 1.35 * std::pow(x, 20);
        d.i << -q, d.qCharge << 0, d.qDischarge << q * x, d.eCharge << 0, d.eDischarge << 3.3 * q * x;
    }
    for (int k = 0; k < full.size(); ++k) {
        d.cycle << full.cycle[k] + 1, d.step << full.step[k] + 1, d.stepCount << full.stepCount[k] + 1, d.kind << full.kind[k];
        d.t << full.t[k] + 3601, d.stepT << full.stepT[k], d.v << full.v[k], d.i << full.i[k];
        d.qCharge << full.qCharge[k], d.qDischarge << full.qDischarge[k], d.eCharge << full.eCharge[k], d.eDischarge << full.eDischarge[k];
    }
    return d;
}
static QString all(const Result &r) {
    QString s;
    for (const Finding &f : r.findings) s += f.text + QLatin1Char(' ') + f.advice + QLatin1Char('\n');
    return s;
}
static double value(const Result &r, const char *name, double *error = nullptr) {
    for (const Quantity &q : r.values)
        if (q.name.startsWith(QLatin1String(name))) { if (error) *error = q.error; return q.value; }
    return kNaN;
}
static Result run(const CyclerData &d, CyclingDetail *det = nullptr, double massError = 0) {
    CyclingInput in;
    in.data = d, in.massErrorG = massError;
    return cycling(in, det);
}

class TestComparison : public QObject {
    Q_OBJECT
private slots:
    // Student's t, two-sided 95 %: the printed table (e.g. NIST/SEMATECH e-Handbook 1.3.6.7.2) at 11, 20, 30, 60, 120
    void studentT() {
        QVERIFY(std::isnan(t95(0)));
        QCOMPARE(t95(1), 12.706);
        QCOMPARE(t95(10), 2.228);
        const QList<QPair<int, double>> table{{11, 2.201}, {15, 2.131}, {20, 2.086}, {30, 2.042}, {60, 2.000}, {120, 1.980}};
        for (const auto &[df, t] : table) QVERIFY2(std::abs(t95(df) - t) < 0.0015, qPrintable(QString::number(df)));
    }
    void lithiumAtTheStart() {
        CyclingDetail det;
        double e = 0;
        const Result r = run(make({2, 110, 150, 0.05, 145}), &det);
        QVERIFY(det.first.kind == CellKind::CathodeLi);
        QVERIFY(std::abs(value(r, "Lithium not in the material") - 35) < 0.1);
        QVERIFY(std::abs(value(r, "Share of the lithium") - 24.1) < 0.1);
        QVERIFY(all(r).contains("of the lithium that the material can take was not in it at the start"));
        QVERIFY(!all(r).contains("SEI") && !all(r).contains("Do not report"));
        for (const Finding &f : r.findings) if (f.text.startsWith("First cycle")) QVERIFY(f.level == Finding::Note);
        QVERIFY(r.values.first().name.startsWith("Capacity at"));   // a rate test: its capacities lead
        QVERIFY(std::isnan(value(r, "Retention at")));
        value(r, "First charge", &e);
        QVERIFY(std::abs(e - 5.5) < 0.05);   // 0.1 mg in 2 mg
        run(make({2, 110, 150, 0.05, 145}), nullptr, 2e-5);
        value(run(make({2, 110, 150, 0.05, 145}), nullptr, 2e-5), "First charge", &e);
        QVERIFY(std::abs(e - 1.1) < 0.02);
        QVERIFY(det.first.belowPlateau > 0.05 && det.first.belowPlateau < 0.2);
    }
    void activation() {
        CyclingDetail det;
        const Result r = run(make({2, 95, 100, 0.4, 75}), &det);
        QVERIFY(det.first.activation && std::abs(det.first.cvShare - 0.4) < 0.05);
        QVERIFY(all(r).contains("activation, the material was not reached fully") && all(r).contains("Repeat at a lower rate"));
        QVERIFY(!all(r).contains("SEI"));
    }
    void almostDeadFirstCycle() {
        CyclingDetail det;
        const Result r = run(make({2, 1, 140, 0.05, 3}), &det);
        QVERIFY(det.first.dead && std::isnan(det.first.missing) && all(r).contains("Almost no charge passed"));
    }
    void otherCells() {
        CyclingDetail det;
        Result r = run(anode(), &det);
        QVERIFY(det.first.kind == CellKind::AnodeLi && det.first.cycle == 1);
        QVERIFY(std::abs(value(r, "First-cycle coulombic efficiency") - 80) < 0.1 && all(r).contains("SEI"));
        Cell full;
        full.vStart = 0.2;
        r = run(make(full), &det);
        QVERIFY(det.first.kind == CellKind::FullCell && all(r).contains("SEI"));
        full.vStart = 3.3, full.massMg = 20000;
        r = run(make(full), &det);
        QVERIFY(det.first.kind == CellKind::Auto && all(r).contains("Choose the kind of cell"));
    }
    void conflicts() {
        CyclerData d = make({2, 150, 140, 0.05, 140, 0.93, 3.2, 4.5, true});
        d.path = QStringLiteral("Cell A 2.5-4.3 V 3 mg.csv");
        const Result r = run(d);
        QCOMPARE(all(r).count("The name says 2.5–4.3 V, the cell was charged to 4.50 V."), 1);
        QCOMPARE(all(r).count("3 mg, but"), 1);
        QCOMPARE(all(r).count("The records stop within the charge of cycle 30"), 1);
        QTemporaryDir tmp;
        QFile f(tmp.filePath("empty.ndax"));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.close();
        QString why;
        QVERIFY(!readNeware(f.fileName(), &d, &why) && why.contains("empty"));
    }
    void resistanceComparesLikeWithLike() {
        // a rest before each new current only, at another voltage each time: nothing to compare
        Cell c;
        c.rests = true;
        QVERIFY(!all(run(make(c))).contains("resistance grows"));
    }
    void groups() {
        QCOMPARE(twinGroups({"Electrolyte A-1", "Electrolyte A-2", "Electrolyte B-1"}),
                 QStringList({"Electrolyte A", "Electrolyte A", "Electrolyte B"}));
        QCOMPARE(twinGroups({"Mix (7-2-1)-1", "Mix (7-2-1)-2"}), QStringList({"Mix (7-2-1)", "Mix (7-2-1)"}));
        QCOMPARE(twinGroups({"Cell 1 slow 01-02-26", "Cell 2 slow 01-02-26"}), QStringList({"Cell slow", "Cell slow"}));
    }
    void twins() {
        QTemporaryDir tmp;
        const QString dir = qEnvironmentVariable("SYNTH_DIR", tmp.path());
        const QVector<QPair<QString, Cell>> made{{"Electrolyte A-1", {5.1, 126, 119, 0.05, 119}}, {"Electrolyte A-2", {5.6, 124, 117, 0.05, 117}},
                                                 {"Electrolyte B-1", {4.9, 152, 119, 0.06, 120}}, {"Electrolyte B-2", {5.4, 149, 117, 0.06, 118}},
                                                 {"Electrolyte C-1", {5.2, 121, 92, 0.2, 90, 0.9}}, {"Electrolyte C-2", {5.2, 119, 90, 0.2, 88, 0.9}}};
        QVector<CompareCell> cells;
        QStringList names;
        for (const auto &m : made) {
            QString why;
            const QString f = dir + '/' + m.first + ".csv";
            QVERIFY2(writeCyclerCsv(f, make(m.second), &why), qPrintable(why));
            CompareCell c;
            CyclingInput in;
            QVERIFY2(readCyclerFile(f, &in.data, &why), qPrintable(why));
            cycling(in, &c.det);
            c.name = m.first, c.massG = c.det.massG, c.nominalAh = in.data.nominalAh;
            cells << c, names << m.first;
        }
        for (int k = 0; k < 6; ++k) cells[k].group = twinGroups(names)[k];
        const Comparison c = compareCells(cells);
        QCOMPARE(c.groups.size(), 3);
        const auto row = [&](const char *n) { for (const CompareRow &r : c.rows) if (r.name.startsWith(QLatin1String(n))) return r; return CompareRow(); };
        const CompareRow slow = row("Capacity at 17 mA/g");
        QCOMPARE(slow.groups.size(), 3);
        QCOMPARE(slow.groups[0].n, 2);
        QVERIFY(std::abs(slow.groups[0].mean - 118) < 0.3);
        QVERIFY(slow.differences[0].verdict.startsWith("within") && slow.differences[1].verdict.startsWith("beyond"));
        QVERIFY(row("First charge / first").differences[0].verdict.startsWith("beyond"));
        QVERIFY(row("Capacity again at 17").groups[2].n == 2);
        QVERIFY(c.findings.size() == 1 && c.findings[0].text.contains("same mass"));
        QCOMPARE(comparisonCsv(c, cells).count('\n'), c.rows.size() + 1);
        cells.removeAt(3), cells.removeAt(1), cells.removeAt(3);   // one cell in each group
        QVERIFY(compareCells(cells).rows[0].differences[0].verdict.startsWith("no twins"));
    }
    void resistanceOfOneDirection() {
        // a rate test that starts with the discharge, the charge always the same: every discharge at a current of its own
        const QVector<double> rising{1e-4, 2e-4, 5e-4, 1e-3, 2e-3}, same(5, 2e-4), flat(5, 10), grows{10, 12, 14, 16, 18};
        QVERIFY(!all(run(rested(false, rising, same, grows, flat))).contains("resistance grows"));
        QVERIFY(!all(run(rested(true, rising, same, grows, flat))).contains("resistance grows"));
        // the discharge always the same, the charge not: the growth is real
        QVERIFY(all(run(rested(true, same, rising, grows, flat))).contains("resistance grows by 80 % from cycle 1 to 5"));
        QVERIFY(all(run(rested(false, same, rising, grows, flat))).contains("resistance grows by 50 % from cycle 2 to 5"));   // no current before the first
        CyclingDetail det;
        run(rested(false, rising, same, grows, flat), &det);
        QVERIFY(std::abs(det.rows[3].rCurrent + 1e-3) < 1e-9 && std::abs(det.rows[3].rFrom - 3.9) < 1e-9 && std::abs(det.rows[3].rCharge - 10) < 1e-6);
    }
    void partlyChargedAtTheStart() {
        // a cell that comes partly charged is brought down first: that discharge is not half of a first cycle
        Cell c;
        c.vStart = 3.35;
        for (CellKind told : {CellKind::Auto, CellKind::FullCell, CellKind::CathodeLi})
            for (double mass : {2.0, 20000.0}) {
                c.massMg = mass;
                CyclingInput in;
                in.data = broughtDown(make(c), 0.4 * 0.17 * mass / 1e3), in.kind = told;
                CyclingDetail det;
                const Result r = cycling(in, &det);
                QVERIFY(std::isnan(value(r, "First-cycle coulombic efficiency")));
                QCOMPARE(det.first.cycle, 2);
                QVERIFY(det.first.chargeFirst && !det.first.fromStart && std::isfinite(det.first.cvShare));
                QVERIFY(!all(r).contains("More charge came out"));
            }
        // an anode that already held lithium: the first cycle is said, its efficiency is no result
        CyclingDetail det;
        Result r = run(anode(2e-4), &det);
        QVERIFY(det.first.cycle == 1 && det.first.kind == CellKind::AnodeLi);
        QVERIFY(std::isnan(value(r, "First-cycle coulombic efficiency")) && all(r).contains("Do not report this efficiency"));
        CyclingInput in;
        in.data = anode(), in.kind = CellKind::AnodeLi;
        QVERIFY(std::abs(value(cycling(in), "First-cycle coulombic efficiency") - 80) < 0.1);
    }
    void windowInTheName() {
        CyclerData d = make({2, 150, 140, 0.05, 140, 0.93, 3.2, 4.2});
        const auto said = [&](const char *name) {
            d.path = QString::fromUtf8(name) + QStringLiteral(".csv");
            for (const Finding &f : run(d).findings) if (f.text.startsWith("The name says")) return f.text.section(", the cell", 0, 0).mid(14);
            return QString();
        };
        // as run, however it is written
        for (const char *n : {"Mix_4.2-2.0V", "Mix 4.2V-2.0V", "Cell1-2.0V-4.2V", "Cell 1-2.0V-4.2V", "Cell_1-2.0V_to_4.2V", "Mix1-2.0-4.2V_A", "A 2-4.2 V", "A 2.0V-4.2V-1",
                              "A 4.2V-2.0V-4.2V", "A 3.0-4.1V then 3.0-4.2V", "Cell 5-4.2V", "A#5-4.2V", "A C/5-4.2V", "A 0.1C-4.2V", "Mix (7-2-1) 4.2V", "Mix 7-2-1 4.2V", "A 25 °C-4.2V",
                              "A 2 mg-4.2V", "A 50 cycles-4.2V", "A 01-02-26-4.2V", "A 2026-12-05-4.2V", "A 5-50 mV"})
            QVERIFY2(said(n).isEmpty(), qPrintable(QString::fromUtf8(n) + " -> " + said(n)));
        // not as run
        QCOMPARE(said("Mix_4.4-3.0V"), QString::fromUtf8("3.0–4.4 V"));
        QCOMPARE(said("Cell1-3.0V-4.4V"), QString::fromUtf8("3.0–4.4 V"));
        QCOMPARE(said("Cell 1-3.0V_to_4.4V_A"), QString::fromUtf8("3.0–4.4 V"));
        QCOMPARE(said("Anode 1.5-0,01V"), QString::fromUtf8("0,01–1.5 V"));
        QCOMPARE(said("A 3-4.4V 0.1C"), QString::fromUtf8("3–4.4 V"));
    }
    void groupsKeepConditionsApart() {
        const auto apart = [](const QStringList &n) { const QStringList g = twinGroups(n); return QSet<QString>(g.cbegin(), g.cend()).size() == n.size(); };
        for (const QStringList &n : {QStringList{"Mix C/10", "Mix C/2"}, {"Mix C/2", "Mix C/3"}, {"Mix C-10", "Mix C-2"}, {"Mix C10", "Mix C2"}, {"Mix C/10 A", "Mix C/2 A"}, {"Mix 0.1C", "Mix 0.2C"},
                                     {"Mix 1C", "Mix 2C"}, {"Mix 1 C", "Mix 2 C"}, {"Mix 25C", "Mix 45C"}, {"Mix 25 °C", "Mix 45 °C"}, {"Mix 25°C A", "Mix 45°C A"}, {"Mix 25_degC", "Mix 45_degC"},
                                     {"Mix 50 cycles", "Mix 80 cycles"}, {"Mix 1 M", "Mix 2 M"}, {"Mix 3 wt% A", "Mix 5 wt% A"}, {"Mix 4V", "Mix 3V"},
                                     {"Mix (7-2-1)", "Mix (7-1-2)"}, {"Mix (7-2-1)", "Mix (7-2-0)"}, {"Mix (80-10-10)-1", "Mix (70-20-10)-1"}})
            QVERIFY2(apart(n), qPrintable(n.join(" | ") + " -> " + twinGroups(n).join(" | ")));
        QCOMPARE(twinGroups({"Mix (7-2-1)"}), QStringList({"Mix (7-2-1)"}));
        QCOMPARE(twinGroups({"Mix C/10-1", "Mix C/10-2", "Mix C/2-1"}), QStringList({"Mix C/10", "Mix C/10", "Mix C/2"}));
        QCOMPARE(twinGroups({"Mix 25C-1", "Mix 25C-2", "Mix 45C 1"}), QStringList({"Mix 25C", "Mix 25C", "Mix 45C"}));
        QCOMPARE(twinGroups({"Mix 1 0.1C", "Mix 2 0.1C"}), QStringList({"Mix 0.1C", "Mix 0.1C"}));
        // still twins: a cell's number, also after a group called C, with masses and dates
        QCOMPARE(twinGroups({"Electrolyte C-1", "Electrolyte C-2", "Electrolyte C-3"}), QStringList(3, "Electrolyte C"));
        QCOMPARE(twinGroups({"Electrolyte B-1", "Electrolyte C-1", "Electrolyte C-5"}), QStringList({"Electrolyte B", "Electrolyte C", "Electrolyte C"}));
        QCOMPARE(twinGroups({"A/1", "A/2"}), QStringList(2, "A"));
        QCOMPARE(twinGroups({"A (1)", "A (2)"}), QStringList(2, "A"));
        QCOMPARE(twinGroups({"A 2 mg-1", "A 3 mg-2"}), QStringList(2, "A"));
        QCOMPARE(twinGroups({"A-1 26-12-01", "A-2 2026-12-05", "A-3 05-12-2026", "A-4 5.12.26"}), QStringList(4, "A"));
    }
    void noLithiumMissingIsZero() {
        // (capacity at first charge, first discharge, share at constant voltage)
        const auto missing = [](const QVector<QPair<QString, Cell>> &made, const char *name) {
            QVector<CompareCell> cells;
            for (const auto &m : made) {
                CompareCell c;
                CyclingInput in;
                in.data = make(m.second);
                cycling(in, &c.det);
                c.name = m.first, c.group = m.first.left(1), c.massG = c.det.massG, c.nominalAh = in.data.nominalAh;
                cells << c;
            }
            for (const CompareRow &r : compareCells(cells).rows) if (r.name.startsWith(QLatin1String(name))) return r;
            return CompareRow();
        };
        const char *lithium = "Lithium not in it";
        const Cell a1{2, 110, 150, 0.05, 140}, a2{2, 111, 150, 0.05, 140}, b1{2, 145, 150, 0.05, 140}, b2{2, 140, 150, 0.05, 141};
        CompareRow r = missing({{"A1", a1}, {"A2", a2}, {"B1", b1}, {"B2", b1}}, lithium);
        QVERIFY(r.groups.size() == 2 && r.groups[1].n == 2 && r.groups[1].mean == 0);
        QVERIFY(std::abs(r.differences[0].value + 29.5) < 0.01 && r.differences[0].verdict.startsWith("beyond"));
        r = missing({{"A1", a1}, {"A2", a2}, {"B1", b1}, {"B2", b2}, {"B3", {2, 137, 150, 0.05, 140}}}, lithium);   // 0, 1 and 3 mAh/g
        QVERIFY(r.groups[1].n == 3 && std::abs(r.groups[1].mean - 4.0 / 3) < 0.01);
        QVERIFY(missing({{"A1", b1}, {"B1", b2}}, lithium).name.isEmpty());   // nothing missing in any: no row
        Cell other = b1;   // not a cathode, or almost dead: not known, not zero
        other.vStart = 0.2;
        QCOMPARE(missing({{"A1", a1}, {"B1", other}}, lithium).groups[1].n, 0);
        QCOMPARE(missing({{"A1", a1}, {"B1", {2, 1, 140, 0.05, 3}}}, lithium).groups[1].n, 0);
        // a first charge that ends without its constant-voltage part: 0 % of it, not unknown
        r = missing({{"A1", {2, 150, 140, 0.2}}, {"B1", {2, 150, 140, 0}}}, "First charge, share");
        QVERIFY(r.groups.size() == 2 && r.groups[1].n == 1 && r.groups[1].mean == 0);
    }
};
QTEST_MAIN(TestComparison)
#include "test_comparison.moc"
