// The first cycle read for the electrode it comes from. A cathode against lithium, an anode against lithium and a full
// cell lose (or gain) charge in the first cycle for different reasons.
#include "core/cycling.h"

#include <algorithm>

namespace echem {

QString cellKindName(CellKind k) {
    switch (k) {
        case CellKind::CathodeLi: return QStringLiteral("cathode against lithium");
        case CellKind::AnodeLi: return QStringLiteral("anode against lithium");
        case CellKind::FullCell: return QStringLiteral("full cell");
        default: return QStringLiteral("not known");
    }
}

CellKind cellKindFrom(const QString &word) {
    const QString w = word.trimmed().toLower();
    if (w.startsWith(QLatin1String("cat"))) return CellKind::CathodeLi;
    if (w.startsWith(QLatin1String("an"))) return CellKind::AnodeLi;
    if (w.startsWith(QLatin1String("full"))) return CellKind::FullCell;
    return CellKind::Auto;
}

double plateauVoltage(const QVector<double> &q, const QVector<double> &v) {
    if (q.size() < 10) return kNaN;
    constexpr double bin = 0.01;
    QMap<int, double> h;
    double total = 0;
    for (int k = 1; k < q.size(); ++k) {
        const double dq = q[k] - q[k - 1];
        if (!(dq > 0) || !std::isfinite(v[k])) continue;
        h[int(std::floor((v[k] + v[k - 1]) / 2 / bin))] += dq;
        total += dq;
    }
    double best = 0;
    int at = 0;
    for (auto it = h.cbegin(); it != h.cend(); ++it) {
        double sum = 0;
        for (int j = -5; j <= 5; ++j) sum += h.value(it.key() + j);
        if (sum > best) best = sum, at = it.key();
    }
    if (!(total > 0) || best < 0.4 * total) return kNaN;   // a sloping curve has no plateau
    double sum = 0, w = 0;
    for (int j = -5; j <= 5; ++j) sum += h.value(at + j) * (at + j + 0.5) * bin, w += h.value(at + j);
    return sum / w;
}

FirstCycle firstCycle(const CyclerData &d, const CyclingDetail &det, CellKind told) {
    FirstCycle f;
    const CycleRow *row = nullptr;
    for (const CycleRow &r : det.rows)
        if (r.complete) { row = &r; break; }
    if (!row) return f;
    f.cycle = row->cycle;
    f.fromStart = row == &det.rows.first() && row->cycle == 1;
    f.chargeFirst = row->chargeFirst;
    f.q1 = row->chargeFirst ? row->qCharge : row->qDischarge;
    f.q2 = row->chargeFirst ? row->qDischarge : row->qCharge;
    f.cvShare = row->cvShare;
    // the window over the whole test, and the voltage at which the cell first carries current
    double lo = 1e9, hi = -1e9;
    bool begun = false;
    for (int k = 0; k < d.size(); ++k) {
        if (!isCharge(d.kind[k]) && !isDischarge(d.kind[k])) continue;
        if (!begun) f.vStart = k > 0 && !isCharge(d.kind[k - 1]) && !isDischarge(d.kind[k - 1]) ? d.v[k - 1] : d.v[k], begun = true;
        lo = std::min(lo, d.v[k]), hi = std::max(hi, d.v[k]);
    }
    f.vLow = lo, f.vHigh = hi;
    const bool anodeWindow = hi <= 3.3 || (lo < 0.5 && hi <= 3.6);
    // a cycler that counts cycles from the charge puts the first discharge of an anode in a cycle of its own: the first
    // cycle is that discharge and the charge after it
    // (a cathode or a full cell that comes partly charged is brought down first: that is no first cycle)
    const bool anode = told == CellKind::AnodeLi || (told == CellKind::Auto && f.vStart > lo + 0.1 && anodeWindow);
    const bool split = anode && row != &det.rows.first() && row == &det.rows.first() + 1 && row->chargeFirst && det.rows.first().cycle == 1 &&
                       det.rows.first().qCharge <= 0 && det.rows.first().qDischarge > 0.1 * row->qCharge;
    if (split) {
        f.cycle = 1, f.fromStart = true, f.chargeFirst = false;
        f.q1 = det.rows.first().qDischarge, f.q2 = row->qCharge;
        f.cvShare = kNaN;
    }
    f.told = told != CellKind::Auto;
    f.kind = told;
    if (!f.told) {
        if (!f.chargeFirst && f.vStart > lo + 0.1 && anodeWindow) f.kind = CellKind::AnodeLi;
        else if (f.chargeFirst && hi > 3.0 && f.vStart < 1.5) f.kind = CellKind::FullCell;   // both electrodes empty: near 0 V
        // a formed full cell looks the same: only a coin cell's small capacity with a cathode's start voltage decides
        else if (hi >= 3.3 && lo >= 1.2 && f.vStart >= 1.5 && std::max(f.q1, f.q2) < 0.02) f.kind = CellKind::CathodeLi;
    }
    // later capacity at the first cycle's current: does the material open up?
    const auto out = [&](const CycleRow &r) { return f.chargeFirst ? r.qDischarge : r.qCharge; };
    const auto current = [&](const CycleRow &r) { return f.chargeFirst ? r.iDischarge : r.iCharge; };
    for (const CycleRow &r : det.rows)
        if (r.complete && r.cycle > row->cycle && std::abs(current(r) / current(*row) - 1) <= 0.15 && out(r) > f.laterBest)
            f.laterBest = out(r), f.laterCycle = r.cycle;
    f.activation = f.chargeFirst && ((f.cvShare >= 0.2 && f.laterBest > 1.05 * f.q2) || f.laterBest > 1.25 * f.q2);
    f.dead = std::max(f.q1, f.q2) < 0.2 * f.laterBest;
    // the first discharge below its plateau (a cathode or a full cell)
    if (f.kind != CellKind::AnodeLi && !split) {
        QVector<double> q, v;
        for (const Profile &p : voltageProfile(d, row->cycle))
            if (!p.charge) q = p.q, v = p.v;
        f.plateau = plateauVoltage(q, v);
        if (std::isfinite(f.plateau) && q.last() > 0) {
            double below = 0;
            for (int k = 1; k < q.size(); ++k)
                if ((v[k] + v[k - 1]) / 2 < f.plateau - 0.2) below += std::max(0.0, q[k] - q[k - 1]);
            f.belowPlateau = below / q.last();
        }
    }
    if (f.kind == CellKind::CathodeLi && f.fromStart && f.chargeFirst && !f.dead && f.q2 > 1.01 * f.q1) f.missing = f.q2 - f.q1;
    return f;
}

void sayFirstCycle(const FirstCycle &f, double massG, Result *r) {
    if (!f.cycle || !(f.q1 > 0) || !(f.q2 > 0)) return;
    const double sc = massG > 0 ? 1e3 / massG : 1e3;
    const QString unit = massG > 0 ? QStringLiteral("mAh/g") : QStringLiteral("mAh");
    const auto cap = [&](double q) { return QStringLiteral("%1 %2").arg(q * sc, 0, massG > 0 ? 'f' : 'g', massG > 0 ? 1 : 4).arg(unit); };
    const auto pc = [](double x, int n = 0) { return QString::number(x * 100, 'f', n); };
    const bool first = f.cycle == 1;
    const QString one = f.chargeFirst ? QStringLiteral("charge") : QStringLiteral("discharge");
    const QString two = f.chargeFirst ? QStringLiteral("discharge") : QStringLiteral("charge");
    const double ratio = f.q2 / f.q1;
    const QString cyc = first ? QString() : QStringLiteral(" (cycle %1)").arg(f.cycle);
    r->values << Quantity{QStringLiteral("First %1%2").arg(one, cyc), unit, f.q1 * sc, 0} << Quantity{QStringLiteral("First %1%2").arg(two, cyc), unit, f.q2 * sc, 0};
    if (std::isfinite(f.missing)) {
        r->values << Quantity{QStringLiteral("Lithium not in the material at the start"), unit, f.missing * sc, 0.0014 * f.q2 * sc}
                  << Quantity{QStringLiteral("Share of the lithium it can take, absent at the start"), QStringLiteral("%"), f.missing / f.q2 * 100, 0.14};
    }
    if (std::isfinite(f.cvShare)) r->values << Quantity{QStringLiteral("First charge%1, share at constant voltage").arg(cyc), QStringLiteral("%"), f.cvShare * 100, 0};
    if (std::isfinite(f.belowPlateau))
        r->values << Quantity{QStringLiteral("First discharge%1, share below the plateau (under %2 V)").arg(cyc).arg(f.plateau - 0.2, 0, 'f', 2), QStringLiteral("%"),
                              f.belowPlateau * 100, 0};

    QString text = QStringLiteral("First cycle%1: %2 %3, %4 %5, ratio %6 %.").arg(cyc, one, cap(f.q1), two, cap(f.q2), pc(ratio, 1)), advice;
    Finding::Level level = Finding::Note;
    if (f.dead) {
        level = Finding::Warning;
        text += QStringLiteral(" Almost no charge passed; the cell reaches %1 later (cycle %2). Its efficiency says nothing about the material.").arg(cap(f.laterBest)).arg(f.laterCycle);
        advice = QStringLiteral("A poor contact or slow wetting at the start: compare with a twin cell before using any number of this one.");
    } else if (std::isfinite(f.missing)) {
        text += QStringLiteral(" %1 (%2 %) of the lithium that the material can take was not in it at the start.").arg(cap(f.missing), pc(f.missing / f.q2));
        advice = QStringLiteral("An electrode that was partly charged before the test counts, too; side reactions in the first charge "
                                "hide a part. A half cell refills this lithium from the metal, a full cell cannot.");
        if (f.activation) advice += QStringLiteral(" The capacity still rises: repeat at a lower rate before using the number.");
    } else if (f.activation) {
        level = Finding::Warning;
        text += (std::isfinite(f.cvShare) && f.cvShare >= 0.05 ? QStringLiteral(" %1 % of the first charge went in at constant voltage and the").arg(pc(f.cvShare)) : QStringLiteral(" The")) +
                QStringLiteral(" capacity rises later (%1 in cycle %2): activation, the material was not reached fully.").arg(cap(f.laterBest)).arg(f.laterCycle);
        advice = QStringLiteral("Repeat at a lower rate. Until then neither the first charge nor the capacity shows how much material works.");
    } else if (f.fromStart && f.kind == CellKind::CathodeLi && f.chargeFirst && ratio < 0.99) {
        text += QStringLiteral(" %1 did not come back: side reactions at the first charge, or lithium that does not return at this rate.").arg(cap(f.q1 - f.q2));
        if (ratio < 0.9) advice = QStringLiteral("A slow discharge, or a hold at the lower voltage, shows which of the two.");
    } else if (f.fromStart && f.kind == CellKind::AnodeLi && !f.chargeFirst && ratio < 0.99) {
        text += QStringLiteral(" %1 did not come back: the surface layer (SEI) on the anode and irreversible reactions, expected for a new anode.").arg(cap(f.q1 - f.q2));
    } else if (f.fromStart && f.kind == CellKind::FullCell && ratio < 0.99) {
        text += QStringLiteral(" %1 did not come back: mostly lithium bound in the surface layer (SEI) on the anode, expected for a new full cell.").arg(cap(f.q1 - f.q2));
    } else if (ratio > 1.05) {
        level = Finding::Warning;
        text += QStringLiteral(" More charge came out than went in, so the cell was not empty (or full) when the cycle started.");
        advice = QStringLiteral("Do not report this efficiency; start the test from a defined state of charge.");
    }
    if (f.kind == CellKind::Auto && first && !f.dead && std::abs(ratio - 1) > 0.01) {
        text += QStringLiteral(" What it means depends on the cell.");
        advice = (advice.isEmpty() ? QString() : advice + QLatin1Char(' ')) + QStringLiteral("Choose the kind of cell: cathode or anode against lithium, or full cell.");
    } else if (!f.told && !f.dead && f.kind != CellKind::Auto) {
        text += QStringLiteral(" (Taken as %1: starts with a %2 at %3 V, %4–%5 V.)").arg(cellKindName(f.kind), one).arg(f.vStart, 0, 'f', 2).arg(f.vLow, 0, 'f', 1).arg(f.vHigh, 0, 'f', 1);
    }
    r->findings << Finding{level, text, advice};
}

}  // namespace echem
