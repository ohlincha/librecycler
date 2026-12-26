#pragma once
// Excel workbooks: a sheet with the settings, then one sheet per table, units in the column titles.
#include <QSet>
#include <QString>
#include <QStringList>
#include <QVector>
#include <stdexcept>

namespace echem {

constexpr qsizetype kMaxRows = 1048576;   // Excel's rows per sheet
constexpr qsizetype kMaxText = 32767;     // Excel's characters per cell

// A number or a text. Whole numbers below 1e15 count (and print) as integers.
struct Value {
    bool isNum = false;
    double num = 0;
    QString text;

    Value() = default;
    Value(double v) : isNum(true), num(v) {}               // NOLINT (implicit on purpose)
    Value(const QString &t) : text(t) {}                   // NOLINT
    Value(const char *t) : text(QString::fromUtf8(t)) {}   // NOLINT

    bool isWhole() const;          // a number that prints as an integer
    bool isFraction() const { return isNum && !isWhole(); }
    bool isEmptyText() const { return !isNum && text.isEmpty(); }
    QString toString() const;      // as Python's str(): 5, 0.5, 7.80498e-09, nan, inf
    bool operator==(const Value &o) const;
};

using Row = QVector<Value>;

struct Setting {
    QString name;    // e.g. CELL
    Value value;
    QString label;   // e.g. "Cell"
};

struct Table {
    QString name;          // e.g. ZCURVE, CURVE3
    QStringList columns;   // e.g. Pt, Time, Freq, ...
    QStringList units;     // e.g. #, s, Hz, ... (may be shorter or empty)
    QVector<Row> rows;
    QStringList header() const;   // "Freq (Hz)"; "#" and empty units left out
};

struct Workbook {
    QVector<Setting> settings;
    QVector<Table> tables;
};

class WriteError : public std::runtime_error {
public:
    explicit WriteError(const QString &msg) : std::runtime_error(msg.toStdString()) {}
    QString message() const { return QString::fromStdString(what()); }
};
QString writeXlsx(const Workbook &d, const QString &path);   // throws WriteError

// (for the tests)
QString sheetName(const QString &name, QSet<QString> &used);
QString xmlText(const QString &text);

}  // namespace echem
