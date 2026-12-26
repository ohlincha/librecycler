#include "core/result.h"

#include <algorithm>
#include <cmath>

namespace echem {

bool blocks(const Findings &f) {
    return std::any_of(f.begin(), f.end(), [](const Finding &x) { return x.level == Finding::Stop; });
}

QString levelName(Finding::Level l) {
    switch (l) {
    case Finding::Note: return QStringLiteral("Note");
    case Finding::Warning: return QStringLiteral("Warning");
    case Finding::Stop: return QStringLiteral("Not reportable");
    }
    return {};
}

TemperatureMean temperatureMean(const QVector<double> &celsius) {
    TemperatureMean r;
    double sum = 0;
    int n = 0;
    for (double v : celsius) {
        if (!std::isfinite(v)) continue;
        v = std::round(v * 100) / 100;
        sum += v, ++n;
        r.lowest = n == 1 ? v : std::min(r.lowest, v);
        r.highest = n == 1 ? v : std::max(r.highest, v);
    }
    if (n) r.mean = std::round(sum / n * 1000) / 1000;   // (the same number again after writing and reading)
    return r;
}
QString temperatureText(const TemperatureMean &m) {
    return QStringLiteral("%1 (%2 to %3)").arg(temperatureText(m.mean)).arg(m.lowest, 0, 'f', 1).arg(m.highest, 0, 'f', 1);
}
QString coverageText(qsizetype with, qsizetype of, const QString &what) {
    return with * 10 >= of * 9 ? QString() : QStringLiteral(", readings at %1 of %2 %3").arg(with).arg(of).arg(what);
}
QString temperatureText(double celsius) { return QStringLiteral("%1 °C").arg(celsius, 0, 'f', 1); }

}  // namespace echem
