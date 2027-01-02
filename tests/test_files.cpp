// LibreCycler's own files read back: the record (.csv) and the Excel export. Made-up values only.
#include "core/cycfile.h"
#include "core/cycling.h"
#include "core/inflate.h"
#include "core/xlsxcycler.h"

#include <QStringDecoder>
#include <QStringEncoder>
#include <QTemporaryDir>
#include <QtTest>
#include <cmath>

using namespace echem;

class TestFiles : public QObject {
    Q_OBJECT
    QTemporaryDir dir_;

    // three cycles of rest, CC charge, CCCV charge and CC discharge; temperature with one gap, humidity
    static CyclerData sample(bool temp = true, bool humidity = true) {
        CyclerData d;
        d.barcode = QStringLiteral("Cell: A-3, 2 µm");
        d.instrument = QStringLiteral("Simulated cycler");
        d.channel = QStringLiteral("Unit 24 · channel 1-6");
        d.testId = 123;
        d.started = QDateTime(QDate(2026, 3, 4), QTime(9, 15, 30));
        d.activeMassG = 0.0112345;
        d.nominalAh = 0.0025;
        d.remarks = QStringLiteral("ratio: 1:2: å, \"quoted\"; semicolon");
        if (temp) d.tempPlace = QStringLiteral("cell"), d.tempSensor = QStringLiteral("TEMPer 1-2");
        if (humidity) d.humidityFrom = QStringLiteral("TEMPerHUM, room");
        double t = 0;
        int count = 0;
        for (int c = 1; c <= 3; ++c) {
            const CycStep kinds[] = {CycStep::Rest, CycStep::CcCharge, CycStep::CccvCharge, CycStep::CcDischarge};
            for (int s = 0; s < 4; ++s) {
                ++count;
                for (int k = 0; k <= 7; ++k) {
                    const double st = 123.456789 * k, f = k / 7.0;
                    const bool chg = isCharge(kinds[s]), dis = isDischarge(kinds[s]);
                    d.cycle << c, d.step << s + 1, d.stepCount << count, d.kind << kinds[s];
                    d.t << t + st, d.stepT << st;
                    d.v << (dis ? 4.1 - 1.0123456 * f : chg ? 3.4 + 0.7654321 * f : 3.0 + 0.001 * c);
                    d.i << (dis ? -1.234567e-3 : chg ? 1.234567e-3 * (kinds[s] == CycStep::CccvCharge ? 1 - 0.5 * f : 1) : 0);
                    d.qCharge << (chg ? 3.3333333e-4 * f : 0), d.qDischarge << (dis ? 3.1234567e-4 * f : 0);
                    d.eCharge << (chg ? 1.2345678e-3 * f : 0), d.eDischarge << (dis ? 1.1234567e-3 * f : 0);
                    if (temp) d.temp << (c == 2 && s == 1 && k == 3 ? NAN : 25.0 + 0.01 * k);
                    if (humidity) d.humidity << 40.0 + 0.1 * k;
                }
                t += 123.456789 * 7;
            }
        }
        return d;
    }
    static bool near(double a, double b) { return (std::isnan(a) && std::isnan(b)) || std::abs(a - b) <= 1e-9 * std::max(1.0, std::abs(b)); }
    static void same(const QVector<double> &a, const QVector<double> &b, const char *what) {
        QVERIFY2(a.size() == b.size(), what);
        for (int k = 0; k < a.size(); ++k)
            QVERIFY2(near(a[k], b[k]), qPrintable(QStringLiteral("%1 [%2]: %3 against %4").arg(what).arg(k).arg(a[k], 0, 'g', 17).arg(b[k], 0, 'g', 17)));
    }
    static void sameRecords(const CyclerData &a, const CyclerData &b, bool temp, bool humidity) {
        QCOMPARE(a.size(), b.size());
        QCOMPARE(a.cycle, b.cycle);
        QCOMPARE(a.step, b.step);
        QCOMPARE(a.stepCount, b.stepCount);
        QCOMPARE(a.kind, b.kind);
        same(a.t, b.t, "t");
        same(a.stepT, b.stepT, "step time");
        same(a.v, b.v, "v");
        same(a.i, b.i, "i");
        same(a.qCharge, b.qCharge, "charge");
        same(a.qDischarge, b.qDischarge, "discharge");
        same(a.eCharge, b.eCharge, "charge energy");
        same(a.eDischarge, b.eDischarge, "discharge energy");
        if (temp) same(a.temp, b.temp, "temperature");
        if (humidity) same(a.humidity, b.humidity, "humidity");
    }
    QString write(const QString &name, const CyclerData &d) {
        const QString p = dir_.filePath(name);
        QString e;
        if (!writeCyclerCsv(p, d, &e)) qWarning("%s", qPrintable(e));
        return p;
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

private slots:
    // everything written comes back: the cell's details (also with ": " in them), every column, empty temperatures
    void ownCsvRoundTrip() {
        for (const bool temp : {false, true})
            for (const bool humidity : {false, true}) {
                const CyclerData d = sample(temp, humidity);
                CyclerData back;
                QString e;
                QVERIFY2(readCyclerCsv(write("round.csv", d), &back, &e), qPrintable(e));
                QCOMPARE(back.barcode, d.barcode);
                QCOMPARE(back.instrument, d.instrument);
                QCOMPARE(back.channel, d.channel);
                QCOMPARE(back.testId, d.testId);
                QCOMPARE(back.started, d.started);
                QVERIFY(near(back.activeMassG, d.activeMassG));
                QVERIFY(near(back.nominalAh, d.nominalAh));
                QCOMPARE(back.remarks, d.remarks);
                QCOMPARE(back.tempPlace, d.tempPlace);
                QCOMPARE(back.tempSensor, d.tempSensor);
                QCOMPARE(back.humidityFrom, d.humidityFrom);
                QCOMPARE(back.hasTemperatures(), temp);
                QCOMPARE(back.humidity.size() == back.size(), humidity);
                sameRecords(back, d, temp, humidity);
                QVERIFY2(back.assumptions.isEmpty(), qPrintable(back.assumptions.join('\n')));
            }
    }
    // saved again by an editor: BOM, CRLF, UTF-16 with BOM, blank lines at the end: the same records
    void ownCsvEncodingsAndLineEnds() {
        const CyclerData d = sample();
        const QByteArray utf8 = bytes(write("enc.csv", d));
        QByteArray crlf = utf8;
        crlf.replace("\n", "\r\n");
        const QString text = QString::fromUtf8(utf8);
        QStringEncoder le(QStringEncoder::Utf16LE, QStringEncoder::Flag::WriteBom), be(QStringEncoder::Utf16BE, QStringEncoder::Flag::WriteBom);
        const QList<QPair<const char *, QByteArray>> forms{{"BOM + CRLF", "\xEF\xBB\xBF" + crlf}, {"UTF-16 LE", le.encode(text)},
                                                           {"UTF-16 BE", be.encode(text)}, {"blank lines", utf8 + "\n\n\r\n"}};
        for (const auto &f : forms) {
            CyclerData back;
            QString e;
            QVERIFY2(readCyclerCsv(put("form.csv", f.second), &back, &e), qPrintable(f.first + (": " + e)));
            QCOMPARE(back.barcode, d.barcode);
            QCOMPARE(back.remarks, d.remarks);
            sameRecords(back, d, true, true);
        }
    }
    // the file ends inside a row (copied while written, a full disk): the cut row is left out, with a note
    void ownCsvCutShort() {
        const CyclerData d = sample(true, false);
        QByteArray b = bytes(write("cut.csv", d));
        QVERIFY(b.endsWith(",25.07\n"));
        b.chop(4);   // the last temperature "25.07" becomes "25", without a line end
        CyclerData back;
        QString e;
        QVERIFY2(readCyclerCsv(put("cut.csv", b), &back, &e), qPrintable(e));
        QCOMPARE(back.size(), d.size() - 1);
        QVERIFY2(back.assumptions.join(' ').contains("cut short"), qPrintable(back.assumptions.join('\n')));
        // a value cut in the middle of the row, too
        b = bytes(write("cut2.csv", d));
        b.truncate(b.lastIndexOf(",3.") + 2);
        QVERIFY2(readCyclerCsv(put("cut2.csv", b), &back, &e), qPrintable(e));
        QCOMPARE(back.size(), d.size() - 1);
        same(back.v, d.v.mid(0, d.size() - 1), "v");
    }
    // columns moved, taken out or the rows changed by another program: refused, not read in the wrong columns
    void ownCsvChangedColumns() {
        const CyclerData d = sample(true, false);
        const QByteArray b = bytes(write("cols.csv", d));
        QList<QByteArray> lines = b.split('\n');
        // the column "Step count" taken out: the temperature would fill the twelfth place
        QList<QByteArray> less = lines;
        for (QByteArray &l : less) {
            if (l.startsWith('#') || l.isEmpty()) continue;
            QList<QByteArray> p = l.split(',');
            p.removeAt(2);
            l = p.join(',');
        }
        CyclerData back;
        QString e;
        QVERIFY(!readCyclerCsv(put("less.csv", less.join('\n')), &back, &e));
        QVERIFY2(e.contains("Step count"), qPrintable(e));
        // every line of the table in quotes (a spreadsheet that took each line as one text)
        QList<QByteArray> quoted = lines;
        for (QByteArray &l : quoted)
            if (!l.startsWith('#') && !l.isEmpty()) l = '"' + l + '"';
        QVERIFY(!readCyclerCsv(put("quoted.csv", quoted.join('\n')), &back, &e));
        QVERIFY2(!e.isEmpty(), "no reason");
        // one row whose numbers cannot be read: left out, with a note
        QList<QByteArray> one = lines;
        int at = 0;
        for (int k = 0; k < one.size(); ++k)
            if (one[k].startsWith("2,2,")) { at = k; break; }
        QVERIFY(at > 0);
        one[at].replace(0, 1, "x");
        QVERIFY2(readCyclerCsv(put("one.csv", one.join('\n')), &back, &e), qPrintable(e));
        QCOMPARE(back.size(), d.size() - 1);
        QVERIFY2(back.assumptions.join(' ').contains("1 row"), qPrintable(back.assumptions.join('\n')));
    }
    // the Excel export opens again with the same records, mass, cell, start and temperatures
    void ownExcelExportOpensAgain() {
        CyclerData d = sample(true, true);
        d.tempPlace.clear();   // (the workbook does not say where the thermometer was)
        CyclingInput in;
        in.data = d;
        in.massG = d.activeMassG;
        CyclingDetail det;
        cycling(in, &det);
        const QString p = dir_.filePath("export.xlsx");
        QString e;
        QVERIFY2(writeCyclerXlsx(p, d, det, &e), qPrintable(e));
        CyclerData back;
        QVERIFY2(readCyclerXlsx(p, &back, &e), qPrintable(e));
        QCOMPARE(back.barcode, d.barcode);
        QCOMPARE(back.instrument, d.instrument);
        QCOMPARE(back.channel, d.channel);
        QCOMPARE(back.testId, d.testId);
        QCOMPARE(back.started, d.started);
        QCOMPARE(back.remarks, d.remarks);
        QVERIFY(near(back.activeMassG, d.activeMassG));
        sameRecords(back, d, true, true);
        for (const QString &a : back.assumptions) QVERIFY2(!a.contains("rounded") && !a.contains("Sign"), qPrintable(a));
        // the workbook names the program that wrote it
        ZipReader z;
        QByteArray app;
        QVERIFY(z.open(p, &e) && z.read(QStringLiteral("docProps/app.xml"), &app, &e));
        QVERIFY2(app.contains("<Application>LibreCycler "), app.constData());
    }
    void codexCases() {   // review 01-02
        // a pulse record with both counters: both come back as written
        CyclerData d = sample(true, true);
        d.tempPlace.clear();
        const int k = d.size() / 2;
        d.kind[k] = CycStep::Pulse;
        d.i[k] = -0.01;
        d.qCharge[k] = 2e-3;
        d.qDischarge[k] = 1e-3;
        CyclingInput in;
        in.data = d;
        in.massG = d.activeMassG;
        CyclingDetail det;
        cycling(in, &det);
        const QString p = dir_.filePath("pulse.xlsx");
        QString e;
        QVERIFY2(writeCyclerXlsx(p, d, det, &e), qPrintable(e));
        CyclerData back;
        QVERIFY2(readCyclerXlsx(p, &back, &e), qPrintable(e));
        QVERIFY(near(back.qCharge[k], 2e-3) && near(back.qDischarge[k], 1e-3));
        // a negative cycle number: the row is left out
        QByteArray b = bytes(write("neg.csv", sample(false, false)));
        const qsizetype at = b.indexOf("\n1,", b.indexOf("Cycle,Step"));
        QVERIFY(at > 0);
        b.insert(at + 1, "-");
        QVERIFY2(readCyclerCsv(put("neg.csv", b), &back, &e), qPrintable(e));
        QCOMPARE(back.size(), sample(false, false).size() - 1);
    }
};

QTEST_GUILESS_MAIN(TestFiles)
#include "test_files.moc"
