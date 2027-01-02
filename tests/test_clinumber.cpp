// Numbers on the command line (cyclecheck, librecycler-cli --summary): a point or one comma as the decimal sign;
// anything else stops the command with a message naming the option. Synthetic data (the simulator).
#include "core/clinumber.h"
#include "core/cycfile.h"
#include "core/cyclesim.h"
#include "core/cycling.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QTemporaryDir>
#include <QtTest>

using namespace echem;

class TestCliNumber : public QObject {
    Q_OBJECT
    struct Run {
        int code;
        QString out, err;
    };
    Run run(const QString &program, const QStringList &a) {
        QProcess p;
        p.start(program, a);
        p.waitForFinished(60000);
        return {p.exitCode(), QString::fromUtf8(p.readAllStandardOutput()), QString::fromUtf8(p.readAllStandardError())};
    }
    // cycles 5 to 8, each rest, charge, discharge at 1 mA; the first at 70 % efficiency, the others at 99 %; "first" saved
    static CyclerData fromCycleFive() {
        CyclerData d;
        d.instrument = QStringLiteral("Simulated cycler");
        d.saved.reference = -1;
        int count = 0;
        double t = 0;
        for (int c = 5; c <= 8; ++c) {
            const double ce = c == 5 ? 0.70 : 0.99;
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
                    d.qCharge << (chg ? 1e-3 * f : 0), d.qDischarge << (dis ? ce * 1e-3 * f : 0);
                    d.eCharge << (chg ? 3.5e-3 * f : 0), d.eDischarge << (dis ? ce * 3.4e-3 * f : 0);
                    t += 60;
                }
            }
        }
        return d;
    }
private slots:
    void parse_data() {
        QTest::addColumn<QString>("text");
        QTest::addColumn<bool>("ok");
        QTest::addColumn<double>("value");
        QTest::newRow("point") << "0.05" << true << 0.05;
        QTest::newRow("comma") << "0,05" << true << 0.05;
        QTest::newRow("negative comma") << "-1,5" << true << -1.5;
        QTest::newRow("spaces") << " 2,5 " << true << 2.5;
        QTest::newRow("exponent") << "1e-3" << true << 1e-3;
        QTest::newRow("whole") << "7" << true << 7.0;
        QTest::newRow("empty") << "" << false << 0.0;
        QTest::newRow("both signs") << "1,234.5" << false << 0.0;
        QTest::newRow("two commas") << "1,2,3" << false << 0.0;
        QTest::newRow("comma first") << ",5" << false << 0.0;
        QTest::newRow("comma last") << "5," << false << 0.0;
        QTest::newRow("comma exponent") << "1,5e3" << false << 0.0;
        QTest::newRow("word") << "abc" << false << 0.0;
        QTest::newRow("unit") << "0.1g" << false << 0.0;
        QTest::newRow("nan") << "nan" << false << 0.0;
        QTest::newRow("inf") << "inf" << false << 0.0;
    }
    void parse() {
        QFETCH(QString, text);
        QFETCH(bool, ok);
        QFETCH(double, value);
        double v = -99;
        QCOMPARE(clinum::parseNumber(text, &v), ok);
        if (ok) QCOMPARE(v, value);
        else QCOMPARE(v, -99.0);
    }
    void ranges() {
        double v = 0;
        int n = 0;
        QString why;
        QVERIFY(clinum::number("--bet", "0,3", &v, &why, 0, 1));
        QCOMPARE(v, 0.3);
        QVERIFY(!clinum::number("--bet", "1,3", &v, &why, 0, 1));
        QVERIFY2(why.contains("--bet") && why.contains("1,3"), qPrintable(why));
        QVERIFY(!clinum::positive("--mass", "0", &v, &why));
        QVERIFY2(why.contains("--mass"), qPrintable(why));
        QVERIFY(!clinum::positive("--mass", "0.1.2", &v, &why));
        QVERIFY(clinum::integer("--station", "6", &n, &why, 1, 6));
        QCOMPARE(n, 6);
        QVERIFY(!clinum::integer("--station", "7", &n, &why, 1, 6));
        QVERIFY(!clinum::integer("--station", "1,5", &n, &why, 1, 6));
        QVERIFY2(why.contains("--station") && why.contains("1,5"), qPrintable(why));
    }
    QString simulated(const QTemporaryDir &dir) {
        SimCycler s(0.002);
        CyclerData d;
        std::atomic_bool stop{false};
        s.run(CycleSchedule::standard(0.002, 0.5, 3), &d, stop);
        const QString path = dir.filePath(QStringLiteral("sim.csv"));
        QString err;
        return writeCyclerCsv(path, d, &err) ? path : QString();
    }
    void cyclecheckMass() {   // the same result with a decimal comma; a value that is not a number stops it
        QTemporaryDir dir;
        const QString f = simulated(dir);
        QVERIFY(!f.isEmpty());
        const Run point = run(CYCLECHECK, {"--mass", "0.005", f});
        const Run comma = run(CYCLECHECK, {"--mass", "0,005", f});
        QCOMPARE(point.code, 0);
        QCOMPARE(comma.code, 0);
        QCOMPARE(comma.out, point.out);
        QVERIFY(point.out.contains("mass used: 0.005 g"));
        for (const QString &v : {"0,0,5", "0.5,1", "abc", "0", ""}) {
            const Run bad = run(CYCLECHECK, {"--mass", v, f});
            QCOMPARE(bad.code, 2);
            QVERIFY2(bad.err.contains("--mass"), qPrintable(v + ": " + bad.err));
            QVERIFY(bad.out.isEmpty());
        }
        // a missing value, a second --mass: stop before any file is read, nothing on stdout
        for (const QStringList &a : {QStringList{"--mass", "0.005", "--mass", "abc", f}, QStringList{"--mass", "--cycles", "5", f},
                                     QStringList{f, "--mass"}, QStringList{"--mass", "-0,5", f}}) {
            const Run bad = run(CYCLECHECK, a);
            QVERIFY2(bad.code == 2 && bad.err.contains("--mass") && bad.out.isEmpty(), qPrintable(a.join(' ') + ": " + bad.err));
        }
        const Run flags = run(CYCLECHECK, {"--cycles", "--mass", "0,005", f});   // flags still work beside --mass
        QCOMPARE(flags.code, 0);
    }
#ifdef CYCLER_CLI
    void summaryMass() {
        QTemporaryDir dir;
        const QString f = simulated(dir);
        const Run point = run(CYCLER_CLI, {"--summary", "--json", "--mass", "5", "--mass-error", "0.1", f});
        const Run comma = run(CYCLER_CLI, {"--summary", "--json", "--mass", "5", "--mass-error", "0,1", f});
        QCOMPARE(point.code, 0);
        QCOMPARE(comma.out, point.out);
        const Run bad = run(CYCLER_CLI, {"--summary", "--mass", "1,2,3", f});
        QCOMPARE(bad.code, 2);
        QVERIFY2(bad.err.contains("--mass") && bad.err.contains("1,2,3"), qPrintable(bad.err));
        // 0 after mg -> g would be "the file's mass"; missing values; given twice
        const QVector<QPair<QString, QStringList>> refused{
            {"--mass", {"--summary", "--mass", "1e-321", f}}, {"--mass-error", {"--summary", "--mass-error", "1e-321", f}},
            {"--mass", {"--summary", "--mass", "--json", f}}, {"--mass-error", {"--summary", f, "--mass-error"}},
            {"--mass", {"--summary", "--mass", "5", "--mass", "6", f}}, {"--cell", {"--summary", "--cell", "full", "--cell", "anode", f}}};
        for (const auto &c : refused) {
            const Run r = run(CYCLER_CLI, c.second);
            QVERIFY2(r.code == 2 && r.out.isEmpty() && r.err.contains(c.first), qPrintable(c.second.join(' ') + ": " + r.err));
        }
        const Run groups = run(CYCLER_CLI, {"--summary", "--group", "A=sim", "--group", "B=x", f});   // --group is a list
        QCOMPARE(groups.code, 0);
    }
    // "--reference first" (or "first" saved with the record) takes the first complete cycle, 5 here, as the window does
    void summaryFirstCycle() {
        QTemporaryDir dir;
        const QString g = dir.filePath(QStringLiteral("first5.csv"));
        QString err;
        QVERIFY(writeCyclerCsv(g, fromCycleFive(), &err));
        const auto ref = [&](const QStringList &a) {
            const Run r = run(CYCLER_CLI, QStringList{"--summary", "--json"} + a + QStringList{g});
            return QJsonDocument::fromJson(r.out.toUtf8()).object().value("files").toArray().at(0).toObject().value("reference_cycle").toInt();
        };
        QCOMPARE(ref({}), 5);
        QCOMPARE(ref({"--reference", "first"}), 5);
    }
    // the settings saved with a record are used unless given; --reference like "set reference" in the window
    void summarySavedSettings() {
        QTemporaryDir dir;
        const QString f = simulated(dir);
        CyclerData d;
        QString err;
        QVERIFY(readCyclerCsv(f, &d, &err));
        d.saved.massErrorG = 0.0004, d.saved.cell = QStringLiteral("anode"), d.saved.reference = 3;
        const QString g = dir.filePath(QStringLiteral("saved.csv"));
        QVERIFY(writeCyclerCsv(g, d, &err));
        const auto json = [](const Run &r) { return QJsonDocument::fromJson(r.out.toUtf8()).object().value("files").toArray().at(0).toObject(); };
        const QJsonObject saved = json(run(CYCLER_CLI, {"--summary", "--json", "--mass", "5", g}));
        QCOMPARE(saved.value("mass_error_mg").toDouble(), 0.4);
        QCOMPARE(saved.value("cell").toString(), cellKindName(CellKind::AnodeLi));
        QCOMPARE(saved.value("reference_cycle").toInt(), 3);
        const QJsonObject given = json(run(CYCLER_CLI, {"--summary", "--json", "--mass", "5", "--mass-error", "0.2", "--cell", "full", "--reference", "2", g}));
        QCOMPARE(given.value("mass_error_mg").toDouble(), 0.2);
        QCOMPARE(given.value("cell").toString(), cellKindName(CellKind::FullCell));
        QCOMPARE(given.value("reference_cycle").toInt(), 2);
        QVERIFY(json(run(CYCLER_CLI, {"--summary", "--json", "--reference", "first", g})).value("reference_cycle").toInt() >= 1);
        for (const QString &v : {"0", "x", "-1"}) QCOMPARE(run(CYCLER_CLI, {"--summary", "--reference", v, g}).code, 2);
    }
#endif
};

QTEST_GUILESS_MAIN(TestCliNumber)
#include "test_clinumber.moc"
