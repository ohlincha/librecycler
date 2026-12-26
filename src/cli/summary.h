#pragma once
// The answers for whole files on the command line: shared by librecycler-cli and LibreCycler.
#include <QStringList>
bool isSummaryCommand(const QStringList &args);   // --help, -h, --version, --summary, --compare
int summaryCommand(QStringList args);
