// Numbers on the command line (cyclecheck, librecycler-cli --summary): a point or one comma as the decimal sign;
// anything else stops the command with a message naming the option. Synthetic data (the simulator).
#include "core/clinumber.h"
#include "core/cycfile.h"
#include "core/cyclesim.h"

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
    }
#endif
};

QTEST_GUILESS_MAIN(TestCliNumber)
#include "test_clinumber.moc"
