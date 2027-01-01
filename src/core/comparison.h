#pragma once
// Several cells side by side: twins (cells made alike) in groups, the capacity at each current with mean and range,
// and whether two groups differ by more than their twins do.
#include "core/cycling.h"

namespace echem {

struct CompareCell {
    QString name, group;        // group: from the name (twinGroups), or as the user sets it
    CyclingDetail det;
    double nominalAh = 0;
    double massG = 0;
};

// one group name per cell: a number at the end tells twins apart ("Cathode A-1", "Cathode A-2"), else one number inside
// the name; dates and masses in the name do not count
QStringList twinGroups(const QStringList &names);
// the two-sided 95 % quantile of Student's t with df degrees of freedom (NaN below 1)
double t95(int df);

struct CompareRow {
    QString name, unit;
    QVector<double> q;                                  // per cell, NaN: none
    struct Group { int n = 0; double mean = kNaN, low = kNaN, high = kNaN; };
    QVector<Group> groups;                              // as Comparison::groups
    struct Difference { int group = 0; double value = kNaN, needed = kNaN; QString verdict; };   // against the first group
    QVector<Difference> differences;
};

struct Comparison {
    QStringList groups;
    QVector<int> groupOf;                               // per cell
    QVector<CompareRow> rows;
    Findings findings;
};
// reference: the group the others are compared with (empty: the first cell's)
Comparison compareCells(const QVector<CompareCell> &cells, const QString &reference = {});
QString comparisonText(const Comparison &c, const QVector<CompareCell> &cells);
QString comparisonCsv(const Comparison &c, const QVector<CompareCell> &cells);

}  // namespace echem
