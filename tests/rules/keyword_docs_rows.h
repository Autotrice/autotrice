// K: families that have a keywordAutomationTable() row but no spec parser: the docs table shows the table status for
// them. Shared by forge_coverage_test (writes docs/forge-coverage.md) and keyword_status_test.
#pragma once

#include <QHash>
#include <QList>
#include <QSet>
#include <QString>
#include <libcockatrice/rules/keyword_automation.h>

namespace keyword_docs
{

struct TableOnlyRow
{
    QString family;       // the K: family as written in the script
    QString tableFamily;  // the keywordAutomationTable() row it belongs to
    QString level;        // Read / Partly / Manual / Ignored
    int lines = 0;
};

inline QString levelName(rules::KeywordKind kind)
{
    switch (kind) {
        case rules::KeywordKind::Read:
            return QStringLiteral("Read");
        case rules::KeywordKind::Partly:
            return QStringLiteral("Partly");
        case rules::KeywordKind::Manual:
            return QStringLiteral("Manual");
        case rules::KeywordKind::Ignored:
            return QStringLiteral("Ignored");
    }
    return QString();
}

// keywordLines: script K: family -> line count. parserFamilies: families already listed with parser columns.
// Sorted by lines (descending), then name.
inline QList<TableOnlyRow> tableOnlyRows(const QHash<QString, int> &keywordLines, const QSet<QString> &parserFamilies)
{
    QHash<QString, rules::KeywordKind> kinds;
    for (const rules::KeywordAutomation &row : rules::keywordAutomationTable()) {
        kinds.insert(row.family, row.kind);
    }
    QList<TableOnlyRow> out;
    for (auto it = keywordLines.cbegin(); it != keywordLines.cend(); ++it) {
        if (parserFamilies.contains(it.key())) {
            continue;
        }
        QString row;
        if (kinds.contains(it.key())) {
            row = it.key();
        } else {
            const qsizetype space = it.key().indexOf(QLatin1Char(' '));
            if (space > 0 && kinds.contains(it.key().left(space))) {
                row = it.key().left(space);
            }
        }
        if (!row.isEmpty()) {
            out.append({it.key(), row, levelName(kinds.value(row)), it.value()});
        }
    }
    std::sort(out.begin(), out.end(), [](const TableOnlyRow &a, const TableOnlyRow &b) {
        return a.lines != b.lines ? a.lines > b.lines : a.family < b.family;
    });
    return out;
}

} // namespace keyword_docs
