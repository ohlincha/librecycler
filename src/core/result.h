#pragma once
// What an analysis gives: quantities with their uncertainty, and findings about them. A Stop finding blocks the result.
#include <QString>
#include <QVector>
#include <cmath>
#include <limits>

namespace echem {

constexpr double kNaN = std::numeric_limits<double>::quiet_NaN();

struct Finding {
    enum Level { Note, Warning, Stop } level = Note;
    QString text;     // what is wrong
    QString advice;   // what to do
};
using Findings = QVector<Finding>;
bool blocks(const Findings &f);
QString levelName(Finding::Level l);

struct Quantity {
    QString name, unit;
    double value = kNaN, error = 0;   // error: standard uncertainty (0: none estimated)
};

struct Result {
    QVector<Quantity> values;   // the main result first
    Findings findings;
    bool reportable() const { return !blocks(findings) && !values.isEmpty() && std::isfinite(values.first().value); }
};

// the mean of a sensor's readings
struct TemperatureMean {
    double mean = kNaN, lowest = kNaN, highest = kNaN;   // °C
};
TemperatureMean temperatureMean(const QVector<double> &celsius);
// said when less than 90 % have a reading: ", readings at 3 of 10 points"; else empty
QString coverageText(qsizetype with, qsizetype of, const QString &what = QStringLiteral("points"));
QString temperatureText(double celsius);   // "54.3 °C"
QString temperatureText(const TemperatureMean &m);   // "54.3 °C (53.9 to 54.6)"
// what a sensor can have measured; a vendor file without one holds -328 °C, 0 or the format's largest number
inline bool isTemperature(double celsius) { return celsius > -200 && celsius < 2000; }
// a vendor's column that stands at 0 all the time (-0.01, ...): no sensor either
inline bool noSensor(const TemperatureMean &m) { return !(m.lowest < m.highest) && !(std::abs(m.lowest) >= 0.05); }

}  // namespace echem
