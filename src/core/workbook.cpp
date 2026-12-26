#include "core/workbook.h"
#include "core/zipwriter.h"

#include <QLocale>
#include <QDir>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSaveFile>
#include <algorithm>
#include <cmath>

#ifndef LIBRECYCLER_VERSION
#define LIBRECYCLER_VERSION "0"
#endif

namespace echem {

bool Value::isWhole() const {
    return isNum && std::isfinite(num) && num == std::floor(num) && std::fabs(num) < 1e15;
}

QString Value::toString() const {
    if (!isNum) return text;
    if (std::isnan(num)) return QStringLiteral("nan");
    if (std::isinf(num)) return num > 0 ? QStringLiteral("inf") : QStringLiteral("-inf");
    if (isWhole()) return QString::number(static_cast<qlonglong>(num));
    // the shortest digits that read back the same, laid out as Python's repr: plain from 1e-4 to 1e16, else 1.5e-05
    const QString e = QString::number(num, 'e', QLocale::FloatingPointShortest);   // e.g. -2.5e-04
    const qsizetype k = e.indexOf('e');
    const bool neg = e.startsWith('-');
    const QString digits = e.mid(neg ? 1 : 0, k - (neg ? 1 : 0)).remove('.');
    const int exp = e.mid(k + 1).toInt();
    QString out;
    if (exp >= -4 && exp < 16) {
        if (exp < 0) {
            out = QStringLiteral("0.") + QString(-exp - 1, '0') + digits;
        } else if (digits.size() > exp + 1) {
            out = digits.left(exp + 1) + '.' + digits.mid(exp + 1);
        } else {
            out = digits + QString(exp + 1 - digits.size(), '0') + QStringLiteral(".0");
        }
    } else {
        out = digits.left(1) + (digits.size() > 1 ? '.' + digits.mid(1) : QString()) + 'e' + (exp < 0 ? '-' : '+') +
              QString::number(std::abs(exp)).rightJustified(2, '0');
    }
    return neg ? '-' + out : out;
}

bool Value::operator==(const Value &o) const {
    if (isNum != o.isNum) return false;
    return isNum ? (num == o.num || (std::isnan(num) && std::isnan(o.num))) : text == o.text;
}

QStringList Table::header() const {
    QStringList out;
    for (qsizetype i = 0; i < columns.size(); ++i) {
        const QString u = i < units.size() ? units[i] : QString();
        out << (!u.isEmpty() && u != QLatin1String("#") ? QStringLiteral("%1 (%2)").arg(columns[i], u) : columns[i]);
    }
    return out;
}

static QVector<Row> settingsRows(const Workbook &d) {
    QVector<Row> rows{{"Setting", "Value", "Description"}};
    for (const Setting &s : d.settings) rows.append({Value(s.name), s.value, Value(s.label)});
    return rows;
}


// ------------------------------------------------------------------ Excel

QString sheetName(const QString &name, QSet<QString> &used) {
    static const QRegularExpression bad(QStringLiteral("[\\[\\]:*?/\\\\\\x00-\\x1f\\x{fffe}\\x{ffff}]"));
    QString s = QString(name).replace(bad, QStringLiteral("_"));
    s = s.left(s.size() > 31 && s[30].isHighSurrogate() ? 30 : 31);   // (31 characters, no half character)
    qsizetype a = 0, b = s.size();
    while (a < b && s[a] == '\'') ++a;
    while (b > a && s[b - 1] == '\'') --b;
    s = s.mid(a, b - a);
    if (s.isEmpty()) s = QStringLiteral("Data");
    if (s.toLower() == QLatin1String("history")) s += '_';   // reserved by Excel
    const QString base = s;
    for (int k = 2; used.contains(s.toLower()); ++k) {
        const QString suffix = QStringLiteral(" (%1)").arg(k);
        s = base.left(31 - suffix.size()) + suffix;
    }
    used.insert(s.toLower());
    return s;
}

static QString escapeXml(const QString &t, bool quotes = false) {
    QString out;
    out.reserve(t.size() + 8);
    for (QChar c : t) {
        if (c == '&') out += QStringLiteral("&amp;");
        else if (c == '<') out += QStringLiteral("&lt;");
        else if (c == '>') out += QStringLiteral("&gt;");
        else if (quotes && c == '"') out += QStringLiteral("&quot;");
        else out += c;
    }
    return out;
}

// Cell text for OOXML: literal _xHHHH_ protected, characters XML cannot hold written as _xHHHH_.
QString xmlText(const QString &text) {
    static const QRegularExpression literal(QStringLiteral("_(x[0-9A-Fa-f]{4}_)"));
    QString t = QString(text).replace(literal, QStringLiteral("_x005F_\\1"));
    QString out;
    out.reserve(t.size());
    for (QChar c : t) {
        const ushort u = c.unicode();
        if ((u < 0x20 && u != 0x09 && u != 0x0A && u != 0x0D) || u == 0xFFFE || u == 0xFFFF)
            out += QStringLiteral("_x%1_").arg(QString::number(u, 16).rightJustified(4, '0').toUpper());
        else
            out += c;
    }
    return escapeXml(out);
}

static QString col(qsizetype i) {
    QString s;
    ++i;
    while (i) {
        const qsizetype r = (i - 1) % 26;
        i = (i - 1) / 26;
        s.prepend(QChar(char16_t('A' + r)));
    }
    return s;
}

static void cell(QString &out, const QString &ref, const Value &v, bool bold) {
    const QString style = bold ? QStringLiteral(" s=\"1\"") : QString();
    if (v.isNum) {
        if (!std::isfinite(v.num)) {   // NaN, inf: as text
            out += QStringLiteral("<c r=\"%1\" t=\"inlineStr\"%2><is><t>%3</t></is></c>").arg(ref, style, v.toString());
            return;
        }
        out += QStringLiteral("<c r=\"%1\"%2><v>%3</v></c>").arg(ref, style, v.toString());
        return;
    }
    QString text = v.text;
    if (text.isEmpty()) return;
    if (text.size() > kMaxText) {
        qsizetype n = kMaxText - 20;
        if (text[n - 1].isHighSurrogate()) --n;   // no half character
        text = text.left(n) + QStringLiteral(" … (cut: too long)");
    }
    const bool keep = text != text.trimmed() || text.contains('\n');
    out += QStringLiteral("<c r=\"%1\" t=\"inlineStr\"%2><is><t%3>%4</t></is></c>")
               .arg(ref, style, keep ? QStringLiteral(" xml:space=\"preserve\"") : QString(), xmlText(text));
}

struct Sheet {
    QString name;
    Row header;
    const QVector<Row> *rows;   // the rows [from, to) of this, after the header (if any)
    qsizetype from, to;
    bool headerBold;
};

static QByteArray sheetXml(const Sheet &sh) {
    auto rowAt = [&sh](qsizetype i) -> const Row & {   // i counts the header as row 0 when there is one
        if (!sh.header.isEmpty()) return i == 0 ? sh.header : (*sh.rows)[sh.from + i - 1];
        return (*sh.rows)[sh.from + i];
    };
    const qsizetype count = (sh.header.isEmpty() ? 0 : 1) + (sh.to - sh.from);
    QByteArray out("<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n"
                   "<worksheet xmlns=\"http://schemas.openxmlformats.org/spreadsheetml/2006/main\">");
    if (sh.headerBold && count)   // keep the column titles in view
        out += "<sheetViews><sheetView workbookViewId=\"0\"><pane ySplit=\"1\" topLeftCell=\"A2\" activePane=\"bottomLeft\" "
               "state=\"frozen\"/></sheetView></sheetViews>";
    QVector<int> widths;
    for (qsizetype i = 0; i < std::min<qsizetype>(count, 200); ++i) {
        const Row &r = rowAt(i);
        for (qsizetype j = 0; j < r.size(); ++j) {
            if (widths.size() <= j) widths.resize(j + 1, -1);
            const int w = r[j].isFraction() || (r[j].isNum && !std::isfinite(r[j].num))
                              ? 12 : int(std::min<qsizetype>(60, r[j].toString().size()));
            widths[j] = std::max(widths[j], w);
        }
    }
    if (!widths.isEmpty()) {
        QString c = QStringLiteral("<cols>");
        for (qsizetype j = 0; j < widths.size(); ++j)
            c += QStringLiteral("<col min=\"%1\" max=\"%1\" width=\"%2\" customWidth=\"1\"/>").arg(j + 1).arg(std::max(8, widths[j] + 2));
        out += (c + QStringLiteral("</cols>")).toUtf8();
    }
    out += "<sheetData>";
    QString buf;
    for (qsizetype i = 0; i < count; ++i) {
        const Row &r = rowAt(i);
        const bool boldRow = (sh.headerBold && i == 0) ||
                             (!sh.headerBold && !r.isEmpty() && r[0] == Value(QStringLiteral("Setting")));
        buf += QStringLiteral("<row r=\"%1\">").arg(i + 1);
        for (qsizetype j = 0; j < r.size(); ++j)
            cell(buf, col(j) + QString::number(i + 1), r[j],
                 boldRow || (!sh.headerBold && j == 0 && !r[j].isEmptyText()));
        buf += QStringLiteral("</row>");
        if (buf.size() > (1 << 20)) {
            out += buf.toUtf8();
            buf.clear();
        }
    }
    out += buf.toUtf8();
    out += "</sheetData></worksheet>";
    return out;
}

QString writeXlsx(const Workbook &d, const QString &path) {
    const QVector<Row> settings = settingsRows(d);
        QVector<Sheet> sheets{{QStringLiteral("Settings"), {}, &settings, 0, settings.size(), false}};
    QSet<QString> used{QStringLiteral("settings")};
    for (const Table &g : d.tables) {
        Row head;
        for (const QString &h : g.header()) head << Value(h);
        const qsizetype per = kMaxRows - 1, n = g.rows.size();
        for (qsizetype k = 0; k == 0 || k < n; k += per)
            sheets.append({sheetName(g.name, used), head, &g.rows, k, std::min(n, k + per), true});
    }
    const qsizetype n = sheets.size();
    QString ct = QStringLiteral(
        "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n"
        "<Types xmlns=\"http://schemas.openxmlformats.org/package/2006/content-types\">"
        "<Default Extension=\"rels\" ContentType=\"application/vnd.openxmlformats-package.relationships+xml\"/>"
        "<Default Extension=\"xml\" ContentType=\"application/xml\"/>"
        "<Override PartName=\"/xl/workbook.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.spreadsheetml.sheet.main+xml\"/>"
        "<Override PartName=\"/xl/styles.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.spreadsheetml.styles+xml\"/>"
        "<Override PartName=\"/docProps/app.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.extended-properties+xml\"/>");
    for (qsizetype i = 0; i < n; ++i)
        ct += QStringLiteral("<Override PartName=\"/xl/worksheets/sheet%1.xml\" "
                             "ContentType=\"application/vnd.openxmlformats-officedocument.spreadsheetml.worksheet+xml\"/>").arg(i + 1);
    ct += QStringLiteral("</Types>");
    const QString rels = QStringLiteral(
        "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n"
        "<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">"
        "<Relationship Id=\"rId1\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/officeDocument\" Target=\"xl/workbook.xml\"/>"
        "<Relationship Id=\"rId2\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/extended-properties\" Target=\"docProps/app.xml\"/>"
        "</Relationships>");
    const QString app = QStringLiteral(
        "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n"
        "<Properties xmlns=\"http://schemas.openxmlformats.org/officeDocument/2006/extended-properties\">"
        "<Application>DTA Converter %1</Application></Properties>").arg(QStringLiteral(LIBRECYCLER_VERSION));
    QString wb = QStringLiteral(
        "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n"
        "<workbook xmlns=\"http://schemas.openxmlformats.org/spreadsheetml/2006/main\" "
        "xmlns:r=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships\">"
        "<bookViews><workbookView/></bookViews><sheets>");
    for (qsizetype i = 0; i < n; ++i)
        wb += QStringLiteral("<sheet name=\"%1\" sheetId=\"%2\" r:id=\"rId%2\"/>").arg(escapeXml(sheets[i].name, true)).arg(i + 1);
    wb += QStringLiteral("</sheets></workbook>");
    QString wbrels = QStringLiteral("<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n"
                                    "<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">");
    for (qsizetype i = 0; i < n; ++i)
        wbrels += QStringLiteral("<Relationship Id=\"rId%1\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/worksheet\" "
                                 "Target=\"worksheets/sheet%1.xml\"/>").arg(i + 1);
    wbrels += QStringLiteral("<Relationship Id=\"rId%1\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/styles\" "
                             "Target=\"styles.xml\"/></Relationships>").arg(n + 1);
    const QString styles = QStringLiteral(
        "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n"
        "<styleSheet xmlns=\"http://schemas.openxmlformats.org/spreadsheetml/2006/main\">"
        "<fonts count=\"2\"><font><sz val=\"11\"/><name val=\"Calibri\"/></font>"
        "<font><b/><sz val=\"11\"/><name val=\"Calibri\"/></font></fonts>"
        "<fills count=\"2\"><fill><patternFill patternType=\"none\"/></fill><fill><patternFill patternType=\"gray125\"/></fill></fills>"
        "<borders count=\"1\"><border><left/><right/><top/><bottom/><diagonal/></border></borders>"
        "<cellStyleXfs count=\"1\"><xf numFmtId=\"0\" fontId=\"0\" fillId=\"0\" borderId=\"0\"/></cellStyleXfs>"
        "<cellXfs count=\"2\"><xf numFmtId=\"0\" fontId=\"0\" fillId=\"0\" borderId=\"0\" xfId=\"0\"/>"
        "<xf numFmtId=\"0\" fontId=\"1\" fillId=\"0\" borderId=\"0\" xfId=\"0\" applyFont=\"1\"/></cellXfs>"
        "<cellStyles count=\"1\"><cellStyle name=\"Normal\" xfId=\"0\" builtinId=\"0\"/></cellStyles>"
        "</styleSheet>");

    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly)) throw WriteError(f.errorString());
    ZipWriter z(&f);
    bool ok = z.add(QStringLiteral("[Content_Types].xml"), ct.toUtf8()) && z.add(QStringLiteral("_rels/.rels"), rels.toUtf8()) &&
              z.add(QStringLiteral("docProps/app.xml"), app.toUtf8()) && z.add(QStringLiteral("xl/workbook.xml"), wb.toUtf8()) &&
              z.add(QStringLiteral("xl/_rels/workbook.xml.rels"), wbrels.toUtf8()) &&
              z.add(QStringLiteral("xl/styles.xml"), styles.toUtf8());
    for (qsizetype i = 0; ok && i < n; ++i)
        ok = z.add(QStringLiteral("xl/worksheets/sheet%1.xml").arg(i + 1), sheetXml(sheets[i]));
    ok = ok && z.finish();
    if (!ok) {
        f.cancelWriting();
        throw WriteError(z.error());
    }
    if (!f.commit()) throw WriteError(f.errorString());
    return path;
}

}  // namespace echem
