#include "core/cycfile.h"
#include "core/xlsxcycler.h"

#include "core/workbook.h"
#include "core/btsfiles.h"
#include "core/neware.h"

#include <QFile>
#include <QDir>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSaveFile>
#include <QTextStream>
#include <QTimeZone>
#include <algorithm>
#include <cmath>
#include <limits>

namespace echem {

namespace {
// the step kinds as written in our files
const struct { CycStep k; const char *name; } kKinds[] = {
    {CycStep::Rest, "Rest"},           {CycStep::CcCharge, "CC_Chg"},     {CycStep::CcDischarge, "CC_DChg"},
    {CycStep::CvCharge, "CV_Chg"},     {CycStep::CvDischarge, "CV_DChg"}, {CycStep::CccvCharge, "CCCV_Chg"},
    {CycStep::CccvDischarge, "CCCV_DChg"}, {CycStep::CpCharge, "CP_Chg"}, {CycStep::CpDischarge, "CP_DChg"},
    {CycStep::CrDischarge, "CR_DChg"}, {CycStep::Pulse, "Pulse"},         {CycStep::Ocv, "OCV"},
    {CycStep::Pause, "Pause"},         {CycStep::Other, "Other"}};
QString kindCode(CycStep k) {
    for (const auto &x : kKinds)
        if (x.k == k) return QString::fromLatin1(x.name);
    return QStringLiteral("Other");
}
CycStep kindFrom(const QString &s) {
    for (const auto &x : kKinds)
        if (s == QLatin1String(x.name)) return x.k;
    return CycStep::Other;
}
QString num(double v) { return std::isfinite(v) ? QString::number(v, 'g', 10) : QString(); }
const char *kMagic = "# LibreCycler record";
// the first twelve columns, always in this order; temperature and humidity may follow
const QStringList kColumns{QStringLiteral("Cycle"), QStringLiteral("Step"), QStringLiteral("Step count"), QStringLiteral("Step type"),
                           QStringLiteral("Time (s)"), QStringLiteral("Step time (s)"), QStringLiteral("Voltage (V)"), QStringLiteral("Current (A)"),
                           QStringLiteral("Charge capacity (Ah)"), QStringLiteral("Discharge capacity (Ah)"), QStringLiteral("Charge energy (Wh)"),
                           QStringLiteral("Discharge energy (Wh)")};

// Added in 0.8.8, in "# " lines only: 0.8.6 and 0.8.7 skip every "# " line whose key they do not know, anywhere in the
// file, and take a 13th column as the temperature, so nothing new may stand in a column.
const char *kSeqKey = "record numbers";                       // the instrument's record number of each row
const char *kClockKey = "record clock (ms since 1970, UTC)";  // each row's time by the instrument's clock
const char *kOffsetKey = "UTC offset";                        // of "started" (none: local time)
constexpr int kPerLine = 200;                                 // runs per line

// a + b and a - b, false where they leave qint64 (no undefined overflow, in either direction)
bool addChecked(qint64 a, qint64 b, qint64 *r) {
    if ((b > 0 && a > std::numeric_limits<qint64>::max() - b) || (b < 0 && a < std::numeric_limits<qint64>::min() - b)) return false;
    *r = a + b;
    return true;
}
bool subChecked(qint64 a, qint64 b, qint64 *r) {
    if ((b < 0 && a > std::numeric_limits<qint64>::max() + b) || (b > 0 && a < std::numeric_limits<qint64>::min() + b)) return false;
    *r = a - b;
    return true;
}
// a whole-number series as runs: the first value, then each difference with how often it repeats ("1 +1*499"); empty
// where a difference leaves qint64 (the series is then not written)
QStringList runsOf(const QVector<qint64> &x) {
    QStringList t;
    if (x.isEmpty()) return t;
    QVector<qint64> diff(x.size());
    for (qsizetype k = 1; k < x.size(); ++k)
        if (!subChecked(x[k], x[k - 1], &diff[k])) return {};
    t << QString::number(x[0]);
    for (qsizetype k = 1; k < x.size();) {
        const qint64 d = diff[k];
        qsizetype n = 1;
        while (k + n < x.size() && diff[k + n] == d) ++n;
        t << (d >= 0 ? QStringLiteral("+") : QString()) + QString::number(d) + (n > 1 ? QStringLiteral("*%1").arg(n) : QString());
        k += n;
    }
    return t;
}
// the runs back to exactly `rows` values; false (and nothing kept) for runs that are damaged, do not come to `rows`, or
// leave qint64. Nothing beyond `rows` values is ever made.
bool fromRuns(const QStringList &t, qsizetype rows, QVector<qint64> *x) {
    x->clear();
    if (t.isEmpty() || rows <= 0) return false;
    bool ok = false;
    qint64 v = t[0].toLongLong(&ok);
    if (!ok) return false;
    x->reserve(rows);
    *x << v;
    for (qsizetype k = 1; ok && k < t.size(); ++k) {
        const QString d = t[k].section(QLatin1Char('*'), 0, 0), n = t[k].section(QLatin1Char('*'), 1);
        const qint64 step = d.toLongLong(&ok);
        qint64 times = 1;
        if (ok && t[k].contains(QLatin1Char('*'))) times = n.toLongLong(&ok);   // "+1*" (no count) is damaged
        ok = ok && times >= 1 && times <= rows - x->size() && (d.startsWith(QLatin1Char('+')) || d.startsWith(QLatin1Char('-')));
        for (qint64 j = 0; ok && j < times; ++j) {
            ok = addChecked(v, step, &v);
            if (ok) *x << v;
        }
    }
    ok = ok && x->size() == rows;
    if (!ok) x->clear();
    return ok;
}
QString offsetText(int s) {
    const int a = std::abs(s);
    return QStringLiteral("%1%2:%3").arg(s < 0 ? '-' : '+').arg(a / 3600, 2, 10, QLatin1Char('0')).arg(a / 60 % 60, 2, 10, QLatin1Char('0'));
}
bool offsetFrom(const QString &v, int *s) {
    static const QRegularExpression re(QStringLiteral("^([+-])(\\d{2}):(\\d{2})$"));
    const auto m = re.match(v.trimmed());
    if (!m.hasMatch() || m.captured(2).toInt() > 14 || m.captured(3).toInt() > 59) return false;
    *s = (m.captured(1) == QLatin1String("-") ? -1 : 1) * (m.captured(2).toInt() * 3600 + m.captured(3).toInt() * 60);
    return true;
}
// "started" with the "UTC offset" line: a time with its own "Z" or offset is that instant (as 0.8.6 reads it), shown
// at the saved offset; a bare time is the wall clock at the saved offset (read as such, whatever the reader's own zone
// and its summer time), or without one local time, as before
QDateTime startedFrom(const QString &v, const int *offset) {
    if (v.isEmpty()) return {};
    const QString time = v.section(QLatin1Char('T'), 1);
    const bool zoned = time.contains(QLatin1Char('Z')) || time.contains(QLatin1Char('+')) || time.contains(QLatin1Char('-'));
    if (!offset || time.isEmpty()) return QDateTime::fromString(v, Qt::ISODate);
    if (!zoned) return QDateTime::fromString(v + offsetText(*offset), Qt::ISODate);
    QDateTime t = QDateTime::fromString(v, Qt::ISODate);
    if (t.isValid() && t.offsetFromUtc() != *offset) t = t.toOffsetFromUtc(*offset);
    return t;
}
}  // namespace

bool writeCyclerCsv(const QString &path, const CyclerData &d, QString *error) {
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly)) {
        if (error) *error = QStringLiteral("Cannot write %1: %2").arg(path, f.errorString());
        return false;
    }
    QTextStream o(&f);
    o.setEncoding(QStringConverter::Utf8);
    o << kMagic << " 1\n";
    auto meta = [&](const char *k, const QString &v) {
        if (!v.isEmpty()) o << "# " << k << ": " << QString(v).replace(QLatin1Char('\n'), QLatin1Char(' ')) << "\n";
    };
    meta("cell", d.barcode);
    meta("instrument", d.instrument);
    meta("channel", d.channel);
    meta("test", d.testId > 0 ? QString::number(d.testId) : QString());
    // exactly as 0.8.6 wrote it (a "Z" or "+hh:mm" kept where the time has one), so older versions read the same instant;
    // the offset apart, for a local time
    meta("started", d.started.isValid() ? d.started.toString(Qt::ISODate) : QString());
    meta(kOffsetKey, d.started.isValid() ? offsetText(d.started.offsetFromUtc()) : QString());
    meta("active mass (g)", d.activeMassG > 0 ? num(d.activeMassG) : QString());
    meta("nominal capacity (Ah)", d.nominalAh > 0 ? num(d.nominalAh) : QString());
    meta("remarks", d.remarks);
    meta("mass error (g)", d.saved.massErrorG > 0 ? num(d.saved.massErrorG) : QString());
    meta("cell kind", d.saved.cell);
    meta("reference cycle", d.saved.reference < 0 ? QStringLiteral("first") : d.saved.reference > 0 ? QString::number(d.saved.reference) : QString());
    if (d.temp.size() == d.size()) meta("temperature measured", d.tempPlace == QLatin1String("cell") ? QStringLiteral("at the cell") : d.tempPlace);
    if (d.temp.size() == d.size()) meta("thermometer", d.tempSensor);
    const bool temp = d.temp.size() == d.size();
    const bool humidity = d.humidity.size() == d.size();
    if (humidity) meta("humidity measured", d.humidityFrom);
    auto series = [&](const char *key, const QVector<qint64> &x) {   // one per row, in lines of kPerLine runs
        if (x.size() != d.size() || std::all_of(x.cbegin(), x.cend(), [](qint64 v) { return v == 0; })) return;
        const QStringList t = runsOf(x);
        for (qsizetype k = 0; k < t.size(); k += kPerLine) meta(key, t.mid(k, kPerLine).join(QLatin1Char(' ')));
    };
    series(kSeqKey, d.seq);
    series(kClockKey, d.atMs);
    o << kColumns.join(QLatin1Char(','))
      << (temp ? ",Temperature (°C)" : "") << (humidity ? ",Humidity (%RH)" : "") << "\n";
    for (int k = 0; k < d.size(); ++k) {
        o << d.cycle.value(k) << ',' << d.step.value(k) << ',' << d.stepCount.value(k) << ',' << kindCode(d.kind.value(k)) << ','
          << num(d.t.value(k)) << ',' << num(d.stepT.value(k)) << ',' << num(d.v[k]) << ',' << num(d.i.value(k)) << ','
          << num(d.qCharge.value(k)) << ',' << num(d.qDischarge.value(k)) << ',' << num(d.eCharge.value(k)) << ','
          << num(d.eDischarge.value(k));
        if (temp) o << ',' << num(d.temp[k]);
        if (humidity) o << ',' << num(d.humidity[k]);
        o << '\n';
    }
    o.flush();
    if (!f.commit()) {
        if (error) *error = QStringLiteral("Cannot write %1: %2").arg(path, f.errorString());
        return false;
    }
    return true;
}

bool readCyclerCsv(const QString &path, CyclerData *out, QString *error) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        if (error) *error = QStringLiteral("Cannot open %1: %2").arg(path, f.errorString());
        return false;
    }
    // a file that does not end with a line end was cut short (ours always ends with one): its last row is left out
    // (UTF-16 LE, as an editor may save it: "\n\0")
    bool cut = false;
    if (f.size() >= 2 && f.seek(f.size() - 2)) {
        const QByteArray end = f.read(2);
        cut = end.size() == 2 && end[1] != '\n' && end[1] != '\r' && !(end[1] == 0 && (end[0] == '\n' || end[0] == '\r'));
        if (!f.seek(0)) cut = false;
    }
    QTextStream in(&f);
    in.setEncoding(QStringConverter::Utf8);
    CyclerData d;
    d.path = path;
    QString line = in.readLine();
    if (!line.startsWith(QLatin1String(kMagic))) {
        if (error) *error = QStringLiteral("%1 is not a LibreCycler record.").arg(QFileInfo(path).fileName());
        return false;
    }
    QStringList cols, seqRuns, clockRuns;
    QString started;
    int humidity = -1, unreadable = 0, offset = 0;
    bool hasOffset = false, badSaved = false;
    QVector<int> rowOf;   // of each record kept: its row among the file's rows (for the record numbers and clock)
    int rows = 0;
    while (!in.atEnd()) {
        line = in.readLine();
        if (line.startsWith(QLatin1String("# "))) {
            const QString k = line.mid(2).section(QStringLiteral(": "), 0, 0), v = line.section(QStringLiteral(": "), 1);
            if (k == QLatin1String("cell")) d.barcode = v;
            else if (k == QLatin1String("instrument")) d.instrument = v;
            else if (k == QLatin1String("channel")) d.channel = v;
            else if (k == QLatin1String("test")) d.testId = v.toLongLong();
            else if (k == QLatin1String("started")) started = v.trimmed();
            else if (k == QLatin1String("active mass (g)")) d.activeMassG = v.toDouble();
            else if (k == QLatin1String("nominal capacity (Ah)")) d.nominalAh = v.toDouble();
            else if (k == QLatin1String("temperature measured")) d.tempPlace = v == QLatin1String("at the cell") ? QStringLiteral("cell") : v;
            else if (k == QLatin1String("thermometer")) d.tempSensor = v;
            else if (k == QLatin1String("humidity measured")) d.humidityFrom = v;
            else if (k == QLatin1String("remarks")) d.remarks = v;
            else if (k == QLatin1String(kOffsetKey)) badSaved |= !(hasOffset = offsetFrom(v, &offset));
            else if (k == QLatin1String(kSeqKey)) seqRuns << v.split(QLatin1Char(' '), Qt::SkipEmptyParts);
            else if (k == QLatin1String(kClockKey)) clockRuns << v.split(QLatin1Char(' '), Qt::SkipEmptyParts);
            else if (k == QLatin1String("mass error (g)")) {
                bool ok = false;
                const double g = v.toDouble(&ok);
                if (ok && g > 0 && g <= kMaxMassErrorG) d.saved.massErrorG = g;
                else badSaved = true;
            } else if (k == QLatin1String("cell kind")) {
                const QString w = v.trimmed().toLower();
                if (w == QLatin1String("cathode") || w == QLatin1String("anode") || w == QLatin1String("full")) d.saved.cell = w;
                else badSaved = true;
            } else if (k == QLatin1String("reference cycle")) {
                bool ok = false;
                const int c = v.trimmed().toInt(&ok);
                if (v.trimmed() == QLatin1String("first")) d.saved.reference = -1;
                else if (ok && c > 0) d.saved.reference = c;
                else badSaved = true;
            }
            continue;
        }
        if (cols.isEmpty()) {
            cols = line.split(QLatin1Char(','));
            // the columns in the places they were written in; another program may have moved, removed or joined them
            for (int c = 0; c < kColumns.size(); ++c)
                if (cols.value(c) != kColumns[c]) {
                    if (error) *error = QStringLiteral("%1: column %2 is \"%3\", not \"%4\" as LibreCycler writes it. Open the file "
                                                       "LibreCycler saved, not a copy changed by another program.")
                                            .arg(QFileInfo(path).fileName()).arg(c + 1).arg(cols.value(c).left(40), kColumns[c]);
                    return false;
                }
            humidity = int(cols.indexOf(QStringLiteral("Humidity (%RH)")));
            continue;
        }
        if (line.isEmpty()) continue;
        const int row = rows++;
        if (cut && in.atEnd()) {
            d.assumptions << QStringLiteral("The file is cut short: its last row is left out.");
            break;
        }
        const QStringList p = line.split(QLatin1Char(','));
        bool whole[3] = {};
        const int cycle = p.value(0).toInt(&whole[0]), step = p.value(1).toInt(&whole[1]), count = p.value(2).toInt(&whole[2]);
        if (p.size() < 12 || !whole[0] || !whole[1] || !whole[2] || cycle < 0 || step < 0 || count < 0 || p[3] != kindCode(kindFrom(p[3]))) {
            ++unreadable;
            continue;
        }
        auto dbl = [&](int c) {
            bool ok = false;
            const double x = p[c].toDouble(&ok);
            return ok ? x : kNaN;
        };
        rowOf << row;
        d.cycle << cycle;
        d.step << step;
        d.stepCount << count;
        d.kind << kindFrom(p[3]);
        d.t << dbl(4);
        d.stepT << dbl(5);
        d.v << dbl(6);
        d.i << dbl(7);
        d.qCharge << dbl(8);
        d.qDischarge << dbl(9);
        d.eCharge << dbl(10);
        d.eDischarge << dbl(11);
        if (cols.size() > 12 && p.size() > 12 && humidity != 12) d.temp << dbl(12);
        if (humidity >= 12 && p.size() > humidity) d.humidity << dbl(humidity);
    }
    if (unreadable) d.assumptions << QStringLiteral("%1 rows could not be read: left out.").arg(unreadable);
    // record numbers and clock: one per row of the file, kept for the rows read
    auto perRow = [&](const QStringList &runs, QVector<qint64> *to, const QString &what) {
        if (runs.isEmpty()) return;
        QVector<qint64> all;
        if (!fromRuns(runs, rows, &all)) {
            d.assumptions << QStringLiteral("%1 do not fit the rows: left out.").arg(what);
            return;
        }
        for (int r : rowOf) *to << all[r];
    };
    perRow(seqRuns, &d.seq, QStringLiteral("Record numbers"));
    perRow(clockRuns, &d.atMs, QStringLiteral("Record clock times"));
    d.started = startedFrom(started, hasOffset ? &offset : nullptr);
    if (badSaved) d.assumptions << QStringLiteral("A saved setting could not be read: left out.");
    if (d.temp.size() != d.size()) d.temp.clear();
    if (d.humidity.size() != d.size()) d.humidity.clear();
    d.checkTemperatures();
    if (d.isEmpty()) {
        if (error) *error = QStringLiteral("%1 has no records.").arg(QFileInfo(path).fileName());
        return false;
    }
    *out = d;
    return true;
}

bool isCyclerFile(const QString &path) {
    const QString s = QFileInfo(path).suffix().toLower();
    return s == QLatin1String("nda") || s == QLatin1String("ndax") || s == QLatin1String("csv") || s == QLatin1String("ndc") ||
           s == QLatin1String("xlsx");
}

// A data .ndc from BTS's own folder (file type 1), read with the same shared snapshot reader as Listen; versions 11-17
// take their runInfo (type 18) and step (type 7) parts from beside it (<name>_runInfo.ndc, <name>_step.ndc). Errors name the
// file's type and version, so a format not read yet shows what it is.
static bool readNdcFile(const QString &path, CyclerData *out, QString *error) {
    const QFileInfo fi(path);
    const bool bts = insideBtsFolder(path);
    QByteArray data;
    if (!readFileShared(path, &data, error, -1, bts)) return false;
    int type = 0, version = 0;
    if (!ndcFileInfo(data, &type, &version)) {
        if (error) *error = QStringLiteral("%1 is empty or not an .ndc file.").arg(fi.fileName());
        return false;
    }
    if (type != 1) {
        if (error) *error = QStringLiteral("%1 is an .ndc part without records (file type %2, version %3); open the "
                                           "data file beside it.").arg(fi.fileName()).arg(type).arg(version);
        return false;
    }
    QByteArray runInfo, step;
    if (newareNdcNeedsParts(version)) {
        QString runPath, stepPath, why;
        for (const QFileInfo &o : fi.dir().entryInfoList({QStringLiteral("*.ndc")}, QDir::Files, QDir::Name)) {
            const QString b = o.completeBaseName(), stem = fi.completeBaseName();   // exactly <stem>_runInfo / <stem>_step
            if (b.compare(stem + QLatin1String("_runInfo"), Qt::CaseInsensitive) &&
                b.compare(stem + QLatin1String("_step"), Qt::CaseInsensitive)) continue;
            QByteArray h;
            int t = 0;
            if (!readFileShared(o.absoluteFilePath(), &h, &why, 4, bts) || !ndcFileInfo(h, &t, nullptr)) continue;
            if (t == 18 && runPath.isEmpty()) runPath = o.absoluteFilePath();
            if (t == 7 && stepPath.isEmpty()) stepPath = o.absoluteFilePath();
        }
        if (runPath.isEmpty() || stepPath.isEmpty()) {
            if (error) *error = QStringLiteral("%1 (ndc version %2) needs its runInfo and step parts beside it; they are "
                                               "not there.").arg(fi.fileName()).arg(version);
            return false;
        }
        if (!readFileShared(runPath, &runInfo, error, -1, bts) || !readFileShared(stepPath, &step, error, -1, bts)) return false;
    }
    QString why;
    if (!readNdcData(data, runInfo.isEmpty() ? nullptr : &runInfo, step.isEmpty() ? nullptr : &step, out, &why)) {
        if (error) *error = QStringLiteral("%1 (ndc version %2) could not be read: %3.").arg(fi.fileName()).arg(version).arg(why);
        return false;
    }
    out->path = path;
    return true;
}

bool readCyclerFile(const QString &path, CyclerData *out, QString *error) {
    const QString s = QFileInfo(path).suffix().toLower();
    if (s == QLatin1String("nda") || s == QLatin1String("ndax")) return readNeware(path, out, error);
    if (s == QLatin1String("xlsx")) return readCyclerXlsx(path, out, error);
    if (s == QLatin1String("csv")) {   // ours, or the CSV export of Neware BTS
        QFile f(path);
        if (f.open(QIODevice::ReadOnly) && !f.peek(64).startsWith(kMagic) && !f.peek(64).startsWith(QByteArray("\xef\xbb\xbf") + kMagic) &&
            !f.peek(64).startsWith("\xff\xfe"))   // (UTF-16: an editor's copy of ours)
            return readNewareCsv(path, out, error);
        return readCyclerCsv(path, out, error);
    }
    if (s == QLatin1String("ndc")) return readNdcFile(path, out, error);
    if (error) *error = QStringLiteral("%1: not a cycler file this program reads (.nda, .ndax, .xlsx, .ndc, .csv of LibreCycler or Neware BTS).").arg(QFileInfo(path).fileName());
    return false;
}

bool writeCyclerXlsx(const QString &path, const CyclerData &d, const CyclingDetail &det, QString *error) {
    Workbook f;
    auto set = [&](const QString &name, const QString &label, const Value &v) {
        Setting s;
        s.name = name;
        s.value = v;
        s.label = label;
        f.settings << s;
    };
    set(QStringLiteral("CELL"), QStringLiteral("Cell"), d.barcode);
    set(QStringLiteral("SOURCE"), QStringLiteral("File"), QFileInfo(d.path).fileName());
    set(QStringLiteral("INSTRUMENT"), QStringLiteral("Instrument"), d.instrument);
    if (!d.channel.isEmpty()) set(QStringLiteral("CHANNEL"), QStringLiteral("Channel"), d.channel);
    if (d.testId > 0) set(QStringLiteral("TEST"), QStringLiteral("Test"), QString::number(d.testId));
    if (d.started.isValid()) set(QStringLiteral("STARTED"), QStringLiteral("Started"), d.started.toString(QStringLiteral("yyyy-MM-dd HH:mm:ss")));
    if (det.massG > 0) set(QStringLiteral("MASS"), QStringLiteral("Active mass (g)"), det.massG);
    set(QStringLiteral("REFCYCLE"), QStringLiteral("Retention relative to cycle"), double(det.referenceCycle));
    if (!d.remarks.isEmpty()) set(QStringLiteral("REMARKS"), QStringLiteral("Remarks"), d.remarks);

    const bool mass = det.massG > 0;
    Table c;
    c.name = QStringLiteral("Cycles");
    c.columns = {QStringLiteral("Cycle"), QStringLiteral("Charge capacity"), QStringLiteral("Discharge capacity")};
    c.units = {QStringLiteral("#"), QStringLiteral("mAh"), QStringLiteral("mAh")};
    if (mass) {
        c.columns << QStringLiteral("Specific charge capacity") << QStringLiteral("Specific discharge capacity");
        c.units << QStringLiteral("mAh/g") << QStringLiteral("mAh/g");
    }
    c.columns << QStringLiteral("Coulombic efficiency") << QStringLiteral("Energy efficiency") << QStringLiteral("Retention")
              << QStringLiteral("Charge energy") << QStringLiteral("Discharge energy") << QStringLiteral("Mean charge voltage")
              << QStringLiteral("Mean discharge voltage") << QStringLiteral("Charge current") << QStringLiteral("Discharge current")
              << QStringLiteral("Charge at constant voltage") << QStringLiteral("Start") << QStringLiteral("End");
    c.units << QStringLiteral("%") << QStringLiteral("%") << QStringLiteral("%") << QStringLiteral("mWh") << QStringLiteral("mWh")
            << QStringLiteral("V") << QStringLiteral("V") << QStringLiteral("mA") << QStringLiteral("mA") << QStringLiteral("%")
            << QStringLiteral("h") << QStringLiteral("h");
    auto opt = [](double v, double s = 1) { return std::isfinite(v) ? Value(v * s) : Value(QString()); };
    for (const CycleRow &r : det.rows) {
        Row row{double(r.cycle), r.qCharge * 1e3, r.qDischarge * 1e3};
        if (mass) row << r.qCharge * 1e3 / det.massG << r.qDischarge * 1e3 / det.massG;
        row << opt(r.ce, 100) << opt(r.ee, 100) << opt(r.retention, 100) << r.eCharge * 1e3 << r.eDischarge * 1e3 << opt(r.vCharge)
            << opt(r.vDischarge) << opt(r.iCharge, 1e3) << opt(r.iDischarge, 1e3) << opt(r.cvShare, 100) << r.tStart / 3600 << r.tEnd / 3600;
        c.rows << row;
    }
    Table t;
    t.name = QStringLiteral("Records");
    t.columns = {QStringLiteral("Cycle"), QStringLiteral("Step"), QStringLiteral("Step type"), QStringLiteral("Time"),
                 QStringLiteral("Step time"), QStringLiteral("Voltage"), QStringLiteral("Current"), QStringLiteral("Charge capacity"),
                 QStringLiteral("Discharge capacity"), QStringLiteral("Charge energy"), QStringLiteral("Discharge energy")};
    t.units = {QStringLiteral("#"), QStringLiteral("#"), QString(), QStringLiteral("s"), QStringLiteral("s"), QStringLiteral("V"),
               QStringLiteral("mA"), QStringLiteral("mAh"), QStringLiteral("mAh"), QStringLiteral("mWh"), QStringLiteral("mWh")};
    const bool temp = d.temp.size() == d.size();
    if (temp) t.columns << QStringLiteral("Temperature"), t.units << QStringLiteral("°C");
    const bool humidity = d.humidity.size() == d.size();
    if (humidity) t.columns << QStringLiteral("Humidity"), t.units << QStringLiteral("%RH");
    for (int k = 0; k < d.size(); ++k) {
        Row row{double(d.cycle.value(k)), double(d.step.value(k)), stepName(d.kind.value(k)), opt(d.t.value(k)), opt(d.stepT.value(k)),
                opt(d.v[k]), opt(d.i.value(k), 1e3), opt(d.qCharge.value(k), 1e3), opt(d.qDischarge.value(k), 1e3),
                opt(d.eCharge.value(k), 1e3), opt(d.eDischarge.value(k), 1e3)};
        if (temp) row << opt(d.temp[k]);
        if (humidity) row << opt(d.humidity[k]);
        t.rows << row;
    }
    f.tables << c << t;
    try {
        writeXlsx(f, path);
    } catch (const WriteError &e) {
        if (error) *error = e.message();
        return false;
    }
    return true;
}

}  // namespace echem
