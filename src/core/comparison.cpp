#include "core/comparison.h"

#include <QRegularExpression>
#include <QSet>
#include <algorithm>
#include <cmath>

namespace echem {
namespace {
// two-sided 95 % of Student's t
QString digits(double x, const QString &unit) {
    return std::isfinite(x) ? QString::number(x, 'f', unit == QLatin1String("mAh") ? 3 : 1) : QStringLiteral("–");
}
}  // namespace

double t95(int df) {
    static const double t[] = {12.706, 4.303, 3.182, 2.776, 2.571, 2.447, 2.365, 2.306, 2.262, 2.228};
    if (df < 1) return kNaN;
    if (df <= 10) return t[df - 1];
    // above: the expansion in 1/df about the normal quantile (Abramowitz & Stegun 26.7.5), within 0.001 of the table
    const double z = 1.959963984540054, z2 = z * z, v = df;
    return z + (z2 * z + z) / (4 * v) + (5 * z2 * z2 * z + 16 * z2 * z + 3 * z) / (96 * v * v) +
           (3 * z2 * z2 * z2 * z + 19 * z2 * z2 * z + 17 * z2 * z - 15 * z) / (384 * v * v * v);
}

QStringList twinGroups(const QStringList &names) {
    static const QRegularExpression drop(QStringLiteral("\\b(?:\\d{4}([-./])\\d{1,2}\\1\\d{1,2}|(?:[0-2]?\\d|3[01])([-./ ])(?:[0-2]?\\d|3[01])\\2(?:20\\d{2}|[1-3]\\d)|[1-3]\\d([-./ ])[01]?\\d\\3(?:[0-2]?\\d|3[01]))\\b|\\b\\d{1,2}[- ]?(?:Jan|Feb|Mar|Apr|May|Jun|Jul|Aug|Sep|Oct|Nov|Dec)[a-z]*[- ]?\\d{2,4}\\b|\\b\\d+(?:[.,]\\d+)?\\s*mg\\b"),
                                         QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression tail(QStringLiteral("^(.*\\S)\\s*(?:\\(\\s*#?(\\d{1,2})\\)|[-_#/ ]\\s*#?(\\d{1,2}))$"));
    // a cell's number, not a condition of the test: "25C", "25 °C", "50 cycles", "1 M"
    static const QRegularExpression number(QStringLiteral("(?<![\\d.,])\\d{1,2}(?![\\d.,%A-Za-z°µ]|[ _](?:[°µ%]|(?:C|K|M|mM|deg|degC|V|mV|mA|cycles?|cyc|h|min|days?|wt|vol|mol|bar|MPa|um|nm|mm|uL|mL|ppm)(?![A-Za-z])))"));
    // "C/10", also "C-10" as file names must write it. "C-1", "C-2" may be cells of a group called C: rates jump, and no
    // group A or B stands beside them
    static const QRegularExpression perHour(QStringLiteral("(?<![A-Za-z0-9])C([-_/ ]*)$"));
    static const QRegularExpression edge(QStringLiteral("[-_, ]+$"));
    QStringList clean, out;
    for (QString n : names) {
        n.replace(drop, QString());
        clean << n.simplified().remove(edge);
    }
    const auto isRate = [&](const QString &before) {
        const auto m = perHour.match(before);
        if (!m.hasMatch()) return false;
        if (m.captured(1).contains(QLatin1Char('/'))) return true;
        const QString stem = before.left(m.capturedStart());
        QSet<int> numbers;
        for (const QString &n : clean) {
            static const QRegularExpression letter(QStringLiteral("^[A-BD-Z](?![A-Za-z])")), leading(QStringLiteral("^\\d{1,2}(?!\\d)"));
            if (n.startsWith(stem) && letter.match(n.mid(stem.size())).hasMatch()) return false;
            if (n.startsWith(before) && leading.match(n.mid(before.size())).hasMatch()) numbers << leading.match(n.mid(before.size())).captured().toInt();
        }
        return std::any_of(numbers.cbegin(), numbers.cend(), [&](int x) { return x >= 5 && !numbers.contains(x - 1); });
    };
    for (const QString &n : clean) {
        const auto m = tail.match(n);
        out << (m.hasMatch() && !isRate(n.left(std::max(m.capturedStart(2), m.capturedStart(3)))) ? m.captured(1).remove(edge) : n);
    }
    // a number inside the name ("Cell 1 slow", "Cell 2 slow"): only where the names without it are alone otherwise
    for (int k = 0; k < clean.size(); ++k) {
        if (out[k] != clean[k] || out.count(out[k]) > 1) continue;
        auto it = number.globalMatch(clean[k]);
        while (it.hasNext()) {
            const auto m = it.next();
            const QString before = clean[k].left(m.capturedStart()), after = clean[k].mid(m.capturedEnd());
            static const QRegularExpression ratio(QStringLiteral("^[^()]*[-:/][^()]*\\)"));   // "(7-2-1)": a composition
            const auto open = before.lastIndexOf(QLatin1Char('('));
            if (isRate(before) || (open > before.lastIndexOf(QLatin1Char(')')) && ratio.match(clean[k].mid(open + 1)).hasMatch())) continue;
            const QString key = (before + after).simplified();
            QVector<int> same;
            for (int j = 0; j < clean.size(); ++j)
                if (j != k && out[j] == clean[j] && clean[j] != clean[k] && clean[j].startsWith(before) && clean[j].endsWith(after) &&
                    clean[j].size() > before.size() + after.size()) {
                    bool ok = false;
                    clean[j].mid(before.size(), clean[j].size() - before.size() - after.size()).toInt(&ok);
                    if (ok) same << j;
                }
            if (same.isEmpty()) continue;
            for (int j : same) out[j] = key;
            out[k] = key;
            break;
        }
    }
    return out;
}

Comparison compareCells(const QVector<CompareCell> &cells, const QString &reference) {
    Comparison c;
    if (!reference.isEmpty() && std::any_of(cells.cbegin(), cells.cend(), [&](const auto &x) { return x.group == reference; })) c.groups << reference;
    for (const CompareCell &x : cells) if (!c.groups.contains(x.group)) c.groups << x.group;
    for (const CompareCell &x : cells) c.groupOf << int(c.groups.indexOf(x.group));
    const bool mass = !cells.isEmpty() && std::all_of(cells.cbegin(), cells.cend(), [](const auto &x) { return x.massG > 0; });
    const QString unit = mass ? QStringLiteral("mAh/g") : QStringLiteral("mAh");
    const auto scale = [&](const CompareCell &x) { return mass ? 1e3 / x.massG : 1e3; };
    const QVector<double> none(cells.size(), kNaN);

    // the currents: those within 15 % (per gram where all masses are known) are one row; a return is a row of its own
    struct Level { double i; bool again; QVector<double> q; QVector<double> c; };
    QVector<Level> levels;
    for (int k = 0; k < cells.size(); ++k) {
        const CompareCell &x = cells[k];
        QVector<CyclingDetail::RateLevel> ls = x.det.rateLevels;
        if (ls.isEmpty())   // one current all through: the capacity at the reference cycle
            for (const CycleRow &r : x.det.rows)
                if (r.complete && r.cycle == x.det.referenceCycle) {
                    CyclingDetail::RateLevel l;
                    l.i = x.det.chargeFirst ? r.iDischarge : r.iCharge, l.mean = x.det.chargeFirst ? r.qDischarge : r.qCharge;
                    ls << l;
                }
        for (const auto &l : ls) {
            if (l.longRun || !(l.i > 0)) continue;
            const double i = mass ? l.i / x.massG : l.i;
            auto at = std::find_if(levels.begin(), levels.end(), [&](const Level &o) { return o.again == l.again && std::abs(i / o.i - 1) <= 0.15; });
            if (at == levels.end()) levels << Level{i, l.again, none, {}}, at = levels.end() - 1;
            if (std::isfinite(at->q[k])) continue;
            at->q[k] = l.mean * scale(x);
            if (x.nominalAh > 0) at->c << l.i / x.nominalAh;
        }
    }
    std::stable_sort(levels.begin(), levels.end(), [](const Level &a, const Level &b) { return a.again != b.again ? b.again : a.i < b.i; });
    for (const Level &l : levels) {
        QString name = QStringLiteral("Capacity %1at %2 %3").arg(l.again ? QStringLiteral("again ") : QString()).arg(l.i * 1e3, 0, 'g', 3)
                           .arg(mass ? QStringLiteral("mA/g") : QStringLiteral("mA"));
        const auto [lo, hi] = std::minmax_element(l.c.cbegin(), l.c.cend());
        if (!l.c.isEmpty() && *hi < 1.15 * *lo) name += QStringLiteral(" (%1 C)").arg(*lo, 0, 'g', 2);
        c.rows << CompareRow{name, unit, l.q, {}, {}};
    }
    const auto add = [&](const QString &name, const QString &u, auto f) {
        CompareRow row{name, u, {}, {}, {}};
        for (const CompareCell &x : cells) row.q << (x.det.first.cycle && !x.det.first.dead ? f(x) : kNaN);
        if (std::any_of(row.q.cbegin(), row.q.cend(), [](double q) { return std::isfinite(q); })) c.rows << row;
    };
    const QString pc = QStringLiteral("%");
    const bool charge = std::all_of(cells.cbegin(), cells.cend(), [](const auto &x) { return x.det.first.chargeFirst; });
    add(charge ? QStringLiteral("First charge") : QStringLiteral("First half cycle"), unit, [&](const CompareCell &x) { return x.det.first.q1 * scale(x); });
    add(charge ? QStringLiteral("First discharge") : QStringLiteral("Second half cycle"), unit, [&](const CompareCell &x) { return x.det.first.q2 * scale(x); });
    add(charge ? QStringLiteral("First charge / first discharge") : QStringLiteral("First efficiency"), pc,
        [&](const CompareCell &x) { return charge ? x.det.first.q1 / x.det.first.q2 * 100 : x.det.first.q2 / x.det.first.q1 * 100; });
    // none missing is 0, not unknown; a row only where some cell misses some
    const auto anyCell = [&](auto f) { return std::any_of(cells.cbegin(), cells.cend(), [&](const auto &x) { return x.det.first.cycle && !x.det.first.dead && std::isfinite(f(x.det.first)); }); };
    if (anyCell([](const FirstCycle &f) { return f.missing; }))
        add(QStringLiteral("Lithium not in it at the start"), unit, [&](const CompareCell &x) {
            const FirstCycle &f = x.det.first;
            return f.kind == CellKind::CathodeLi && f.fromStart && f.chargeFirst ? std::max(0.0, f.q2 - f.q1) * scale(x) : kNaN; });
    if (anyCell([](const FirstCycle &f) { return f.cvShare; }))
        add(QStringLiteral("First charge, share at constant voltage"), pc, [](const CompareCell &x) {
            const FirstCycle &f = x.det.first;
            return std::isfinite(f.cvShare) ? f.cvShare * 100 : f.chargeFirst ? 0 : kNaN; });
    add(QStringLiteral("First discharge, share below the plateau"), pc, [](const CompareCell &x) { return x.det.first.belowPlateau * 100; });

    for (CompareRow &row : c.rows) {
        double ss = 0, weigh = 0;
        int df = 0, used = 0;
        for (int g = 0; g < c.groups.size(); ++g) {
            CompareRow::Group s;
            double sum = 0;
            for (int k = 0; k < cells.size(); ++k) {
                if (c.groupOf[k] != g || !std::isfinite(row.q[k])) continue;
                sum += row.q[k], ++s.n;
                s.low = s.n == 1 ? row.q[k] : std::min(s.low, row.q[k]);
                s.high = s.n == 1 ? row.q[k] : std::max(s.high, row.q[k]);
                if (row.unit == QLatin1String("mAh/g")) weigh += std::pow(row.q[k] * cells[k].det.massErrorG / cells[k].massG, 2);
                ++used;
            }
            if (s.n) {
                s.mean = sum / s.n, df += s.n - 1;
                for (int k = 0; k < cells.size(); ++k)
                    if (c.groupOf[k] == g && std::isfinite(row.q[k])) ss += std::pow(row.q[k] - s.mean, 2);
            }
            row.groups << s;
        }
        // twins that happen to agree better than their weighing: the weighing counts
        const double scatter = df > 0 ? std::sqrt(std::max(ss / df, used ? weigh / used : 0)) : kNaN;
        for (int g = 1; g < c.groups.size(); ++g) {
            const auto &a = row.groups[0], &b = row.groups[g];
            CompareRow::Difference d;
            d.group = g;
            if (a.n && b.n) {
                d.value = b.mean - a.mean;
                if (std::abs(d.value) < (row.unit == QLatin1String("mAh") ? 0.0005 : 0.05)) d.value = 0;   // (no "-0.0")
                d.needed = t95(df) * scatter * std::sqrt(1.0 / a.n + 1.0 / b.n);
                d.verdict = !(df > 0) ? QStringLiteral("no twins, scatter not known")
                            : std::abs(d.value) > d.needed ? QStringLiteral("beyond the scatter of the twins") : QStringLiteral("within the scatter of the twins");
                if (df > 0 && (a.n == 1 || b.n == 1)) d.verdict += QStringLiteral(" (one group has one cell)");
            } else d.verdict = QStringLiteral("not measured in both");
            row.differences << d;
        }
    }
    // the same mass in several cells
    QStringList same;
    QVector<bool> done(cells.size(), false);
    for (int k = 0; k < cells.size(); ++k) {
        if (done[k] || !(cells[k].massG > 0)) continue;
        QStringList who{cells[k].name};
        for (int j = k + 1; j < cells.size(); ++j)
            if (std::abs(cells[j].massG / cells[k].massG - 1) < 1e-6) who << cells[j].name, done[j] = true;
        if (who.size() > 1) same << QStringLiteral("%1 mg in %2").arg(cells[k].massG * 1e3, 0, 'g', 4).arg(who.join(QStringLiteral(", ")));
    }
    if (!same.isEmpty())
        c.findings << Finding{Finding::Warning, QStringLiteral("The same mass is entered for several cells: %1.").arg(same.join(QStringLiteral("; "))),
                              QStringLiteral("If they were not weighed one by one, the scatter between them holds their difference in mass.")};
    if (!mass) c.findings << Finding{Finding::Note, QStringLiteral("Not every cell has a mass: capacities are compared in mAh."), QStringLiteral("Enter the active mass of each cell.")};
    return c;
}

QString comparisonText(const Comparison &c, const QVector<CompareCell> &cells) {
    QString s = QStringLiteral("Comparison of %1 cells\n").arg(cells.size());
    for (int g = 0; g < c.groups.size(); ++g) {
        QStringList who;
        for (int k = 0; k < cells.size(); ++k) if (c.groupOf[k] == g) who << cells[k].name;
        s += QStringLiteral("  %1 (n = %2): %3\n").arg(c.groups[g]).arg(who.size()).arg(who.join(QStringLiteral("; ")));
    }
    for (const CompareRow &row : c.rows) {
        s += QStringLiteral("%1, %2\n").arg(row.name, row.unit);
        for (int g = 0; g < c.groups.size(); ++g) {
            const auto &x = row.groups[g];
            if (!x.n) continue;
            s += QStringLiteral("  %1: %2").arg(c.groups[g], digits(x.mean, row.unit));
            if (x.n > 1) s += QStringLiteral(" (%1 to %2)").arg(digits(x.low, row.unit), digits(x.high, row.unit));
            s += QStringLiteral(", n = %1").arg(x.n);
            if (g > 0 && std::isfinite(row.differences[g - 1].value))
                s += QStringLiteral("; %1%2 against %3: %4").arg(row.differences[g - 1].value > 0 ? QStringLiteral("+") : QString(), digits(row.differences[g - 1].value, row.unit),
                                                                 c.groups[0], row.differences[g - 1].verdict);
            s += QLatin1Char('\n');
        }
    }
    for (const Finding &f : c.findings) s += QStringLiteral("%1: %2 %3\n").arg(levelName(f.level), f.text, f.advice);
    return s;
}

QString comparisonCsv(const Comparison &c, const QVector<CompareCell> &cells) {
    const auto quoted = [](QString t) { return QStringLiteral("\"%1\"").arg(t.replace(QLatin1Char('"'), QStringLiteral("\"\""))); };
    const auto num = [](double x) { return std::isfinite(x) ? QString::number(x, 'g', 6) : QString(); };
    QStringList head{QStringLiteral("Quantity"), QStringLiteral("Unit")};
    for (int k = 0; k < cells.size(); ++k) head << quoted(cells[k].name);
    for (int g = 0; g < c.groups.size(); ++g) {
        for (const QString &w : {QStringLiteral("n"), QStringLiteral("mean"), QStringLiteral("lowest"), QStringLiteral("highest")}) head << quoted(c.groups[g] + QStringLiteral(": ") + w);
        if (g) head << quoted(QStringLiteral("%1 - %2").arg(c.groups[g], c.groups[0])) << quoted(c.groups[g] + QStringLiteral(": against the twins' scatter"));
    }
    QString s = head.join(QLatin1Char(',')) + QLatin1Char('\n');
    for (const CompareRow &row : c.rows) {
        QStringList l{quoted(row.name), quoted(row.unit)};
        for (double q : row.q) l << num(q);
        for (int g = 0; g < c.groups.size(); ++g) {
            const auto &x = row.groups[g];
            l << QString::number(x.n) << num(x.mean) << num(x.low) << num(x.high);
            if (g) l << num(row.differences[g - 1].value) << quoted(row.differences[g - 1].verdict);
        }
        s += l.join(QLatin1Char(',')) + QLatin1Char('\n');
    }
    return s;
}

}  // namespace echem
