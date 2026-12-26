#include "cycler/compareview.h"

#include "app/plot.h"
#include "app/theme.h"

#include <QComboBox>
#include <QFile>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QScrollBar>
#include <QTableWidget>
#include <QTimer>
#include <QVBoxLayout>

using namespace echem;

CompareView::CompareView(QWidget *parent) : QWidget(parent) {
    auto *all = new QVBoxLayout(this);
    auto *bar = new QHBoxLayout;
    bar->addWidget(new QLabel(QStringLiteral("Compared with"), this));
    against_ = new QComboBox(this);
    against_->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    bar->addWidget(against_);
    bar->addStretch();
    auto *save = new QPushButton(QStringLiteral("Export comparison…"), this);
    bar->addWidget(save);
    all->addLayout(bar);
    plot_ = new Plot(this);
    auto *top = new QHBoxLayout;
    top->addWidget(plot_, 2);
    list_ = new QTableWidget(0, 2, this);
    list_->setHorizontalHeaderLabels({QStringLiteral("Cell"), QStringLiteral("Group")});
    table_ = new QTableWidget(this);
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    for (QTableWidget *t : {list_, table_}) t->verticalHeader()->hide(), t->verticalHeader()->setDefaultSectionSize(t->fontMetrics().height() + 8), t->setAlternatingRowColors(true);
    list_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    list_->setToolTip(QStringLiteral("Type another group name to regroup a cell."));
    list_->setTextElideMode(Qt::ElideLeft);   // twins differ at the end of their names
    list_->setWordWrap(false), table_->setWordWrap(false);
    auto *right = new QVBoxLayout;
    right->setSpacing(0), right->addWidget(list_, 1), right->addStretch(0);
    top->addLayout(right, 1);
    all->addLayout(top, 1);
    all->addWidget(table_, 1000);   // as high as fitTables() allows; the plot has the rest
    notes_ = new QLabel(this);
    notes_->setWordWrap(true);
    all->addWidget(notes_);
    for (QWidget *w : {static_cast<QWidget *>(against_), static_cast<QWidget *>(save), static_cast<QWidget *>(list_), static_cast<QWidget *>(table_)}) w->setProperty("commands", "compare");
    connect(list_, &QTableWidget::cellChanged, this, [this](int row, int column) {
        if (column != 1 || row >= cells_.size()) return;
        const QString g = list_->item(row, 1)->text().trimmed();
        if (g.isEmpty()) typed_.remove(cells_[row].name); else typed_[cells_[row].name] = g;
        QTimer::singleShot(0, this, [this] { compare(); });   // the editor closes first
    });
    connect(against_, &QComboBox::textActivated, this, [this](const QString &g) { reference_ = g; compare(); });
    connect(save, &QPushButton::clicked, this, [this] {
        const QString f = QFileDialog::getSaveFileName(this, QStringLiteral("Export comparison"), QStringLiteral("comparison.csv"), QStringLiteral("Table (*.csv);;Picture (*.png)"));
        if (!f.isEmpty() && !writeTo(f)) QMessageBox::warning(this, QStringLiteral("Export comparison"), QStringLiteral("Could not write %1.").arg(f));
    });
}

void CompareView::setCells(const QVector<CompareCell> &cells) { cells_ = cells; compare(); }

void CompareView::resizeEvent(QResizeEvent *e) { QWidget::resizeEvent(e); fitTables(); }

// Both tables end with a whole row: the lower one shows all its rows where 180 pixels stay for the plot.
void CompareView::fitTables() {
    const auto whole = [](QTableWidget *t, int room) {
        const int row = t->verticalHeader()->defaultSectionSize();
        int rest = 2 * t->frameWidth() + t->horizontalHeader()->sizeHint().height();
        if (t->horizontalHeader()->length() > t->viewport()->width()) rest += t->horizontalScrollBar()->sizeHint().height();
        t->setMaximumHeight(rest + row * std::max(1, std::min(t->rowCount(), (room - rest) / row)));
    };
    layout()->activate();
    const int room = table_->geometry().bottom() + 1 - plot_->geometry().top() - layout()->spacing();
    whole(table_, room - std::max({180, plot_->minimumHeight(), plot_->minimumSizeHint().height()}));
    layout()->activate();
    whole(list_, plot_->height());
    layout()->activate();
}

bool CompareView::setGroup(const QString &part, const QString &group) {
    bool any = false;
    for (const CompareCell &c : cells_) if (c.name.contains(part, Qt::CaseInsensitive)) typed_[c.name] = group, any = true;
    if (any) compare();
    return any;
}

bool CompareView::setReference(const QString &group) {
    if (!result_.groups.contains(group)) return false;
    reference_ = group;
    compare();
    return true;
}

bool CompareView::writeTo(const QString &path) const {
    if (path.endsWith(QLatin1String(".png"), Qt::CaseInsensitive)) return const_cast<CompareView *>(this)->grab().save(path);
    QFile f(path);
    return f.open(QIODevice::WriteOnly | QIODevice::Truncate) && f.write("\xEF\xBB\xBF" + comparisonCsv(result_, cells_).toUtf8()) > 0;
}

void CompareView::compare() {
    QStringList names;
    for (const CompareCell &c : cells_) names << c.name;
    const QStringList twins = twinGroups(names);
    for (int k = 0; k < cells_.size(); ++k) cells_[k].group = typed_.value(cells_[k].name, twins[k]);
    result_ = compareCells(cells_, reference_);
    const QSignalBlocker b1(list_), b2(against_);
    against_->clear();
    against_->addItems(result_.groups);
    against_->setCurrentIndex(0);
    const Theme &t = Theme::current();
    list_->setRowCount(int(cells_.size()));
    for (int k = 0; k < cells_.size(); ++k) {
        auto *name = new QTableWidgetItem(cells_[k].name);
        name->setFlags(name->flags() & ~Qt::ItemIsEditable);
        name->setToolTip(cells_[k].name);
        auto *group = new QTableWidgetItem(cells_[k].group);
        group->setForeground(t.series(result_.groupOf[k]));
        list_->setItem(k, 0, name), list_->setItem(k, 1, group);
    }
    const bool mass = !cells_.isEmpty() && std::all_of(cells_.cbegin(), cells_.cend(), [](const auto &c) { return c.massG > 0; });
    QVector<Plot::Series> series;
    QVector<bool> named(result_.groups.size(), false);
    for (int k = 0; k < cells_.size(); ++k) {
        Plot::Series s;
        const int g = result_.groupOf[k];
        s.color = t.series(g), s.line = false, s.size = 3, s.ring = named[g];   // a twin: open rings in its group's colour
        if (!named[g]) s.label = result_.groups[g], named[g] = true;
        const auto &det = cells_[k].det;
        for (const CycleRow &r : det.rows)
            if (r.complete) s.pts << QPointF(r.cycle, (det.chargeFirst ? r.qDischarge : r.qCharge) * 1e3 / (mass ? cells_[k].massG : 1));
        series << s;
    }
    plot_->setLabels(QStringLiteral("Cycle"), QStringLiteral("Capacity / %1").arg(mass ? QStringLiteral("mAh g⁻¹") : QStringLiteral("mAh")));
    double lo = 1e9, hi = -1e9, x0 = 1;   // room under the lowest points for the legend
    for (const auto &s : series) for (const QPointF &p : s.pts) lo = std::min(lo, p.y()), hi = std::max(hi, p.y()), x0 = p.x();
    if (hi > lo) {
        Plot::Series room;
        room.color = Qt::transparent, room.size = 0.1, room.pts << QPointF(x0, std::max(0.0, lo - 0.2 * (hi - lo)));
        series << room;
    }
    plot_->setSeries(series);
    QStringList head{QStringLiteral("Quantity")};
    for (int g = 0; g < result_.groups.size(); ++g) {
        head << QStringLiteral("%1 (n = %2)").arg(result_.groups[g]).arg(result_.groupOf.count(g));
        if (g) head << QStringLiteral("Difference");
    }
    table_->clear();
    table_->setColumnCount(int(head.size()));
    table_->setHorizontalHeaderLabels(head);
    table_->setRowCount(int(result_.rows.size()));
    for (int i = 0; i < result_.rows.size(); ++i) {
        const CompareRow &row = result_.rows[i];
        const int dec = row.unit == QLatin1String("mAh") ? 3 : 1;
        int col = 0;
        const auto put = [&](const QString &x, const QString &tip = {}) {
            auto *item = new QTableWidgetItem(x);
            item->setToolTip(tip.isEmpty() ? x : tip);
            table_->setItem(i, col++, item);
            return item;
        };
        put(QStringLiteral("%1, %2").arg(row.name, row.unit));
        for (int g = 0; g < result_.groups.size(); ++g) {
            const auto &x = row.groups[g];
            put(!x.n ? QStringLiteral("–")
                    : (x.n == 1 ? QString::number(x.mean, 'f', dec)
                                : QStringLiteral("%1 (%2–%3)").arg(x.mean, 0, 'f', dec).arg(x.low, 0, 'f', dec).arg(x.high, 0, 'f', dec)) +
                          (x.n < result_.groupOf.count(g) ? QStringLiteral(", n = %1").arg(x.n) : QString()));   // fewer cells than the heading says
            if (!g) continue;
            const auto &d = row.differences[g - 1];
            if (!std::isfinite(d.value)) { put(QStringLiteral("–"), d.verdict); continue; }
            const bool beyond = d.verdict.startsWith(QLatin1String("beyond"));
            auto *item = put(QStringLiteral("%1%2, %3").arg(d.value > 0 ? QStringLiteral("+") : QString()).arg(d.value, 0, 'f', dec)
                                 .arg(!std::isfinite(d.needed) ? QStringLiteral("no twins") : beyond ? QStringLiteral("beyond") : QStringLiteral("within")),
                             std::isfinite(d.needed) ? QStringLiteral("%1: differences above %2 count (95 %)").arg(d.verdict).arg(d.needed, 0, 'f', dec) : d.verdict);
            if (beyond) { QFont f = item->font(); f.setBold(true); item->setFont(f); }
        }
    }
    table_->resizeColumnsToContents();
    QStringList notes{QStringLiteral("Mean (lowest–highest). Difference beyond the scatter: more than the twins and the weighing explain (95 %, t-test); within: not shown to differ.")};
    for (const Finding &f : result_.findings) notes << f.text + QLatin1Char(' ') + f.advice;
    notes_->setText(notes.join(QLatin1Char('\n')));
    fitTables();
}
