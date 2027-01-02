// LibreCycler's own record as written from 0.8.8 (weighing error, cell kind, reference cycle, record numbers, record
// clock, UTC offset) read by the reader of 0.8.6/0.8.7, kept here unchanged: the new lines must change nothing there.
// Also the new lines read back by the current reader. Made-up values only.
#include "core/cycfile.h"
#include "core/cycling.h"

#include <QTemporaryDir>
#include <QTimeZone>
#include <QtTest>
#include <cmath>
#include <ctime>
#include <limits>

using namespace echem;

// ---- FROZEN REFERENCE: readCyclerCsv of v0.8.6 (git show v0.8.6:src/core/cycfile.cpp), copied unchanged apart from
// ---- the names old::. Do not edit: it stands for the versions already installed.
namespace old {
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
}  // namespace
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
    QStringList cols;
    int humidity = -1, unreadable = 0;
    while (!in.atEnd()) {
        line = in.readLine();
        if (line.startsWith(QLatin1String("# "))) {
            const QString k = line.mid(2).section(QStringLiteral(": "), 0, 0), v = line.section(QStringLiteral(": "), 1);
            if (k == QLatin1String("cell")) d.barcode = v;
            else if (k == QLatin1String("instrument")) d.instrument = v;
            else if (k == QLatin1String("channel")) d.channel = v;
            else if (k == QLatin1String("test")) d.testId = v.toLongLong();
            else if (k == QLatin1String("started")) d.started = QDateTime::fromString(v, Qt::ISODate);
            else if (k == QLatin1String("active mass (g)")) d.activeMassG = v.toDouble();
            else if (k == QLatin1String("nominal capacity (Ah)")) d.nominalAh = v.toDouble();
            else if (k == QLatin1String("temperature measured")) d.tempPlace = v == QLatin1String("at the cell") ? QStringLiteral("cell") : v;
            else if (k == QLatin1String("thermometer")) d.tempSensor = v;
            else if (k == QLatin1String("humidity measured")) d.humidityFrom = v;
            else if (k == QLatin1String("remarks")) d.remarks = v;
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

}  // namespace old
// ---- END OF FROZEN REFERENCE

class TestOldReader : public QObject {
    Q_OBJECT
    QTemporaryDir dir_;

    // two cycles; record numbers with a gap, the clock with a pause; temperature optional
    static CyclerData sample(bool temp) {
        CyclerData d;
        d.barcode = QStringLiteral("Cell B-7");
        d.instrument = QStringLiteral("Simulated cycler");
        d.started = QDateTime(QDate(2026, 7, 1), QTime(8, 0, 5), QTimeZone(7200));
        d.activeMassG = 0.0081;
        d.saved.massErrorG = 0.00025;
        d.saved.cell = QStringLiteral("cathode");
        d.saved.reference = 2;
        int count = 0;
        double t = 0;
        qint64 seq = 41, clock = d.started.toMSecsSinceEpoch();
        for (int c = 1; c <= 3; ++c)
            for (int s = 0; s < 3; ++s) {
                const CycStep kinds[] = {CycStep::Rest, CycStep::CcCharge, CycStep::CcDischarge};
                ++count;
                for (int k = 0; k < 6; ++k) {
                    const double f = k / 5.0;
                    const bool chg = s == 1, dis = s == 2;
                    d.cycle << c, d.step << s + 1, d.stepCount << count, d.kind << kinds[s];
                    d.t << t, d.stepT << 60.0 * k;
                    d.v << (dis ? 4.0 - 1.0 * f : chg ? 3.0 + 1.0 * f : 3.5);
                    d.i << (dis ? -1e-3 : chg ? 1e-3 : 0);
                    d.qCharge << (chg ? 8e-4 * f : 0), d.qDischarge << (dis ? 7.5e-4 * f : 0);
                    d.eCharge << (chg ? 3e-3 * f : 0), d.eDischarge << (dis ? 2.8e-3 * f : 0);
                    if (temp) d.temp << 25.0 + 0.1 * k;
                    d.seq << seq;
                    d.atMs << clock;
                    seq += (c == 2 && s == 0 && k == 2) ? 5 : 1;   // records not exported
                    clock += (c == 3 && s == 0 && k == 0) ? 3600000 : 60000;   // a pause of an hour
                    t += 60;
                }
            }
        return d;
    }
    static QByteArray bytes(const QString &p) {
        QFile f(p);
        return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
    }
    QString put(const QString &name, const QByteArray &b) {
        const QString p = dir_.filePath(name);
        QFile f(p);
        if (f.open(QIODevice::WriteOnly)) f.write(b);
        return p;
    }
    static bool same(const QVector<double> &a, const QVector<double> &b) {
        if (a.size() != b.size()) return false;
        for (int k = 0; k < a.size(); ++k)
            if (!(a[k] == b[k] || (std::isnan(a[k]) && std::isnan(b[k])))) return false;
        return true;
    }

private slots:
    // for a check with a 0.8.6 build: the sample record, written where LIBRECYCLER_SAMPLE_OUT says
    void writeSample() {
        const QString out = qEnvironmentVariable("LIBRECYCLER_SAMPLE_OUT");
        if (out.isEmpty()) QSKIP("LIBRECYCLER_SAMPLE_OUT not set");
        QString e;
        QVERIFY2(writeCyclerCsv(out, sample(true), &e), qPrintable(e));
    }
    // the 0.8.6 reader gives the same for the new file as for the new file without its new lines, and that is what
    // a file of 0.8.6 holds (no column added)
    void oldReaderIgnoresNewLines() {
        for (const bool temp : {false, true}) {
            const CyclerData d = sample(temp);
            QString e;
            const QString p = dir_.filePath(QStringLiteral("new.csv"));
            QVERIFY2(writeCyclerCsv(p, d, &e), qPrintable(e));
            const QByteArray all = bytes(p);
            for (const char *k : {"# mass error (g): ", "# cell kind: ", "# reference cycle: ", "# record numbers: ",
                                  "# record clock (ms since 1970, UTC): ", "# UTC offset: "})
                QVERIFY2(all.contains(k), k);
            QByteArray stripped;
            for (const QByteArray &line : all.split('\n')) {
                static const QList<QByteArray> added{"# mass error (g): ", "# cell kind: ", "# reference cycle: ", "# record numbers: ",
                                                     "# record clock (ms since 1970, UTC): ", "# UTC offset: "};
                if (std::none_of(added.cbegin(), added.cend(), [&](const QByteArray &a) { return line.startsWith(a); })) stripped += line + '\n';
            }
            stripped.chop(1);
            QVERIFY(stripped.size() < all.size());
            const QList<QByteArray> head = stripped.left(stripped.indexOf("Cycle,")).split('\n');
            QVERIFY2(stripped.contains("# started: 2026-07-01T08:00:05+02:00\n"), stripped.left(300).constData());   // as 0.8.6 writes it
            CyclerData a, b;
            QVERIFY2(old::readCyclerCsv(p, &a, &e), qPrintable(e));
            QVERIFY2(old::readCyclerCsv(put(QStringLiteral("stripped.csv"), stripped), &b, &e), qPrintable(e));
            QCOMPARE(a.barcode, b.barcode);
            QCOMPARE(a.instrument, b.instrument);
            QCOMPARE(a.started, b.started);
            QCOMPARE(a.activeMassG, b.activeMassG);
            QCOMPARE(a.assumptions, b.assumptions);
            QVERIFY(a.assumptions.isEmpty());
            QCOMPARE(a.cycle, b.cycle);
            QCOMPARE(a.step, b.step);
            QCOMPARE(a.stepCount, b.stepCount);
            QCOMPARE(a.kind, b.kind);
            for (auto m : {&CyclerData::t, &CyclerData::stepT, &CyclerData::v, &CyclerData::i, &CyclerData::qCharge, &CyclerData::qDischarge,
                           &CyclerData::eCharge, &CyclerData::eDischarge, &CyclerData::temp, &CyclerData::humidity})
                QVERIFY(same(a.*m, b.*m));
            QCOMPARE(a.size(), d.size());
            QCOMPARE(a.hasTemperatures(), temp);   // no column read as a temperature
            Q_UNUSED(head)
        }
    }
    // the current reader gets every new value back
    void newLinesReadBack() {
        const CyclerData d = sample(true);
        QString e;
        const QString p = dir_.filePath(QStringLiteral("back.csv"));
        QVERIFY2(writeCyclerCsv(p, d, &e), qPrintable(e));
        CyclerData b;
        QVERIFY2(readCyclerCsv(p, &b, &e), qPrintable(e));
        QVERIFY2(b.assumptions.isEmpty(), qPrintable(b.assumptions.join('\n')));
        QCOMPARE(b.saved.massErrorG, d.saved.massErrorG);
        QCOMPARE(b.saved.cell, d.saved.cell);
        QCOMPARE(b.saved.reference, d.saved.reference);
        QCOMPARE(b.seq, d.seq);
        QCOMPARE(b.atMs, d.atMs);
        QCOMPARE(b.started, d.started);
        QCOMPARE(b.started.offsetFromUtc(), 7200);
        QCOMPARE(b.started.toString(QStringLiteral("HH:mm")), QStringLiteral("08:00"));   // the wall clock where it ran
        // the first cycle: reference "first" comes back as -1
        CyclerData f = d;
        f.saved = {};
        f.saved.reference = -1;
        QVERIFY(writeCyclerCsv(p, f, &e) && readCyclerCsv(p, &b, &e));
        QCOMPARE(b.saved.reference, -1);
        QCOMPARE(b.saved.cell, QString());
        QCOMPARE(b.saved.massErrorG, 0.0);
        const QByteArray text = bytes(p);
        QVERIFY(!text.contains("# cell kind") && !text.contains("# mass error"));
    }
    // compact: a steady clock and steady record numbers are one run each
    void runsAreShort() {
        CyclerData d = sample(false);
        for (int k = 0; k < d.size(); ++k) d.seq[k] = k + 1, d.atMs[k] = 1700000000000LL + 10000LL * k;
        const QString p = dir_.filePath(QStringLiteral("runs.csv"));
        QString e;
        QVERIFY(writeCyclerCsv(p, d, &e));
        const QByteArray text = bytes(p);
        QVERIFY2(text.contains(QStringLiteral("# record numbers: 1 +1*%1\n").arg(d.size() - 1).toUtf8()), text.left(600).constData());
        QVERIFY(text.contains(QStringLiteral("# record clock (ms since 1970, UTC): 1700000000000 +10000*%1\n").arg(d.size() - 1).toUtf8()));
    }
    // run lengths: never more values than rows are made, nothing leaves qint64 (reading or writing); left out with the note
    void runsBounded() {
        CyclerData d = sample(false);
        d.seq.clear(), d.atMs.clear();
        const QString p = dir_.filePath(QStringLiteral("plain.csv"));
        QString e;
        QVERIFY(writeCyclerCsv(p, d, &e));
        const QByteArray text = bytes(p);
        const qsizetype at = text.indexOf("Cycle,");
        const QString n = QString::number(d.size() - 1);
        for (const QByteArray &runs : {QByteArray("1 +1*99999999"), QByteArray("1 +1*9223372036854775807"), QByteArray("1 +1*-5"),
                                       QByteArray("9223372036854775807 +1*") + n.toUtf8(), QByteArray("-9223372036854775808 -1*") + n.toUtf8(),
                                       QByteArray("0 +9223372036854775807 +9223372036854775807*") + QByteArray::number(d.size() - 2),
                                       QByteArray("1 +1*") + QByteArray::number(d.size()), QByteArray("1 +1*")}) {
            QByteArray bad = text;
            bad.insert(at, "# record numbers: " + runs + "\n");
            CyclerData b;
            QVERIFY2(readCyclerCsv(put(QStringLiteral("runs.csv"), bad), &b, &e), runs.constData());
            QVERIFY2(b.seq.isEmpty(), runs.constData());
            QCOMPARE(b.size(), d.size());
            QVERIFY2(b.assumptions.join(' ').contains(QStringLiteral("Record numbers")), runs.constData());
        }
        // the largest values that fit still read
        QByteArray edge = text;
        edge.insert(at, "# record numbers: 9223372036854775806 +1 +0*" + QByteArray::number(d.size() - 2) + "\n");
        CyclerData b;
        QVERIFY(readCyclerCsv(put(QStringLiteral("edge.csv"), edge), &b, &e));
        QCOMPARE(b.seq.size(), d.size());
        QCOMPARE(b.seq.last(), std::numeric_limits<qint64>::max());
        // writing: neighbours at both ends of qint64 are not written (their difference does not fit), the file is good
        d.seq = QVector<qint64>(d.size(), 1);
        d.seq[0] = std::numeric_limits<qint64>::min(), d.seq[1] = std::numeric_limits<qint64>::max();
        QVERIFY(writeCyclerCsv(p, d, &e));
        QVERIFY(!bytes(p).contains("# record numbers"));
        QVERIFY(readCyclerCsv(p, &b, &e));
        QVERIFY(b.seq.isEmpty());
        d.seq[0] = std::numeric_limits<qint64>::min(), d.seq[1] = -1;   // this difference fits
        QVERIFY(writeCyclerCsv(p, d, &e) && readCyclerCsv(p, &b, &e));
        QCOMPARE(b.seq, d.seq);
    }
    // a bare start with its offset is that wall clock at that offset, whatever the reader's zone and its summer time
    void startedIndependentOfLocalZone() {
#ifdef Q_OS_UNIX
        const QByteArray tz = qgetenv("TZ");
        qputenv("TZ", "Europe/Stockholm");
        tzset();
        CyclerData d = sample(false);
        d.started = {};
        const QString p = dir_.filePath(QStringLiteral("gap.csv"));
        QString e;
        QVERIFY(writeCyclerCsv(p, d, &e));
        QByteArray text = bytes(p);
        text.insert(text.indexOf("Cycle,"), "# started: 2026-03-29T02:30:00\n# UTC offset: +05:30\n");   // not a Stockholm hour
        CyclerData b;
        QVERIFY(readCyclerCsv(put(QStringLiteral("gap2.csv"), text), &b, &e));
        QVERIFY(b.started.isValid());
        QCOMPARE(b.started.toUTC(), QDateTime(QDate(2026, 3, 28), QTime(21, 0), QTimeZone::utc()));
        QCOMPARE(b.started.toString(QStringLiteral("HH:mm")), QStringLiteral("02:30"));
        if (tz.isNull()) qunsetenv("TZ");
        else qputenv("TZ", tz);
        tzset();
#else
        QSKIP("sets TZ");
#endif
    }
    // a start with its own "Z" or offset (older records) is written again exactly so: 0.8.6 reads the same instant
    void startedSuffixKept() {
        for (const QByteArray &started : {QByteArray("2026-01-15T12:00:00Z"), QByteArray("2026-01-15T12:00:00+05:30"),
                                          QByteArray("2026-01-15T12:00:00-03:00"), QByteArray("2026-01-15T12:00:00")}) {
            CyclerData d = sample(false);
            d.started = {};
            const QString p = dir_.filePath(QStringLiteral("older.csv"));
            QString e;
            QVERIFY(writeCyclerCsv(p, d, &e));
            QByteArray text = bytes(p);
            text.insert(text.indexOf("Cycle,"), "# started: " + started + "\n");
            const QString first = put(QStringLiteral("older2.csv"), text);
            CyclerData b, o1, o2;
            QVERIFY(readCyclerCsv(first, &b, &e));
            const QString again = dir_.filePath(QStringLiteral("again.csv"));
            QVERIFY(writeCyclerCsv(again, b, &e));
            QVERIFY2(bytes(again).contains("# started: " + started + "\n"), bytes(again).left(300).constData());
            QVERIFY(old::readCyclerCsv(first, &o1, &e) && old::readCyclerCsv(again, &o2, &e));
            QVERIFY(o1.started.isValid());
            QCOMPARE(o2.started, o1.started);
            QCOMPARE(o2.started.toString(Qt::ISODate), o1.started.toString(Qt::ISODate));
            CyclerData c;   // and the current reader, too
            QVERIFY(readCyclerCsv(again, &c, &e));
            QCOMPARE(c.started, b.started);
        }
    }
    // every weighing error the window takes (up to the shared bound) comes back; beyond it: left out with the note
    void massErrorBounds() {
        for (const double g : {1e-7, 0.00025, 0.5, kMaxMassErrorG}) {
            CyclerData d = sample(false);
            d.saved.massErrorG = g;
            const QString p = dir_.filePath(QStringLiteral("err.csv"));
            QString e;
            CyclerData b;
            QVERIFY(writeCyclerCsv(p, d, &e) && readCyclerCsv(p, &b, &e));
            QCOMPARE(b.saved.massErrorG, g);
            QVERIFY2(b.assumptions.isEmpty(), qPrintable(b.assumptions.join('\n')));
        }
        CyclerData d = sample(false);
        d.saved.massErrorG = 2 * kMaxMassErrorG;
        const QString p = dir_.filePath(QStringLiteral("err.csv"));
        QString e;
        CyclerData b;
        QVERIFY(writeCyclerCsv(p, d, &e) && readCyclerCsv(p, &b, &e));
        QCOMPARE(b.saved.massErrorG, 0.0);
        QVERIFY(b.assumptions.join(' ').contains(QStringLiteral("saved setting")));
    }
    // a file without an offset is local time, as before; record lines that do not fit the rows are left out with a note
    void olderAndDamaged() {
        const CyclerData d = sample(false);
        const QString p = dir_.filePath(QStringLiteral("d.csv"));
        QString e;
        QVERIFY(writeCyclerCsv(p, d, &e));
        QByteArray text = bytes(p);
        QByteArray noOffset = text;
        noOffset.replace("# UTC offset: +02:00\n", "");
        noOffset.replace("# started: 2026-07-01T08:00:05+02:00\n", "# started: 2026-07-01T08:00:05\n");   // as a local time is written
        CyclerData b;
        QVERIFY(readCyclerCsv(put(QStringLiteral("local.csv"), noOffset), &b, &e));
        QCOMPARE(b.started, QDateTime(QDate(2026, 7, 1), QTime(8, 0, 5)));
        QCOMPARE(b.started.timeSpec(), Qt::LocalTime);
        QByteArray shortRuns = text;
        const qsizetype a = shortRuns.indexOf("# record numbers: "), z = shortRuns.indexOf('\n', a);
        shortRuns.replace(a, z - a, "# record numbers: 1 +1*3");
        QVERIFY(readCyclerCsv(put(QStringLiteral("short.csv"), shortRuns), &b, &e));
        QVERIFY(b.seq.isEmpty());
        QCOMPARE(b.atMs, d.atMs);
        QVERIFY(b.assumptions.join(' ').contains(QStringLiteral("Record numbers")));
        QByteArray badKind = text;
        badKind.replace("# cell kind: cathode", "# cell kind: something");
        QVERIFY(readCyclerCsv(put(QStringLiteral("kind.csv"), badKind), &b, &e));
        QCOMPARE(b.saved.cell, QString());
        QVERIFY(b.assumptions.join(' ').contains(QStringLiteral("saved setting")));
        // a row left out (not readable) keeps the others' record numbers in place
        QByteArray gap = text;
        const qsizetype h = gap.indexOf("Cycle,"), r1 = gap.indexOf('\n', h) + 1, r2 = gap.indexOf('\n', r1) + 1;
        gap.replace(r1, r2 - r1, "x,1,1,Rest,0,0,3.5,0,0,0,0,0\n");
        QVERIFY(readCyclerCsv(put(QStringLiteral("gap.csv"), gap), &b, &e));
        QCOMPARE(b.size(), d.size() - 1);
        QCOMPARE(b.seq, d.seq.mid(1));
        QCOMPARE(b.atMs, d.atMs.mid(1));
    }
};

QTEST_GUILESS_MAIN(TestOldReader)
#include "test_oldreader.moc"
