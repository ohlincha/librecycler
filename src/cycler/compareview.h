#pragma once
// The open tests side by side: twins in groups, the capacity at each current, and whether groups differ by more than twins do.
#include "core/comparison.h"
#include <QWidget>

class Plot;
class QComboBox;
class QLabel;
class QTableWidget;

class CompareView : public QWidget {
    Q_OBJECT
public:
    explicit CompareView(QWidget *parent = nullptr);
    void setCells(const QVector<echem::CompareCell> &cells);   // groups from the names; a group typed before is kept
    bool setGroup(const QString &cellPart, const QString &group);
    bool setReference(const QString &group);
    bool writeTo(const QString &path) const;   // .csv: the table; .png: the view
    QString text() const { return echem::comparisonText(result_, cells_); }

protected:
    void resizeEvent(QResizeEvent *e) override;

private:
    void compare();
    void fitTables();
    QVector<echem::CompareCell> cells_;
    QMap<QString, QString> typed_;
    QString reference_;
    echem::Comparison result_;
    Plot *plot_;
    QTableWidget *list_, *table_;
    QComboBox *against_;
    QLabel *notes_;
};
