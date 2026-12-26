// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_KEYWORD_AUTOMATION_H
#define COCKATRICE_RULES_KEYWORD_AUTOMATION_H

#include <QHash>
#include <QList>
#include <QSet>
#include <QString>
#include <algorithm>

namespace rules
{

struct CardFace;
struct FaceSupport;

/**
 * Truthful card status (status text only; never consulted by rules code). checkKeywords says which `K:` lines a spec
 * parser recognises, which is not the same as the server running them. This table says what a player still does by
 * hand. Nothing here changes checkSupport, faceFullyAutomated or the SBA trust decision: the server applies the gaps
 * only when it writes the status of a card to the player.
 */
enum class KeywordKind
{
    Read,    ///< The server reads and acts on it.
    Partly,  ///< Part of it runs; the hint says what is left.
    Manual,  ///< Recognised by a parser, but the server does not run it.
    Ignored, ///< Deck building only; nothing to play.
};

struct KeywordAutomation
{
    QString family; ///< The text before the first `:` of the `K:` line.
    KeywordKind kind;
    QString hint; ///< Plain clause for the player (empty for Read and Ignored).
};

/// A card the status must not call fully automated, with one plain sentence. Each entry must be checked against
/// the card script and the server code before it is added.
struct StillManualNote
{
    QString faceName;
    QString sentence;
};

/// One thing a player still does by hand.
struct KeywordGap
{
    QString code;     ///< `manual:keyword`, `manual:partly`, `manual:unread`, `manual:unknown` or `manual:note`.
    QString family;   ///< Readable family (empty for a note).
    QString sentence; ///< Plain sentence shown to the player.
};

/// A card or keyword tied to an open issue. Rows are keyed by card name (the server has no oracle_id during a game);
/// the issue number is the evidence. Exactly one of faceName and keywordFamily is set. The sentence is built from one
/// template, so only the plain action clause is free text.
struct KnownProblem
{
    QString faceName;      ///< Card face the problem applies to (empty for a keyword-wide row).
    QString keywordFamily; ///< Keyword family the problem applies to (empty for a card row).
    int issue;             ///< Open GitHub issue number.
    QString action;        ///< What the player does by hand, in our own words, no trailing full stop.
};

const QList<KeywordAutomation> &keywordAutomationTable();
/// The real still-manual table. Empty on purpose.
const QList<StillManualNote> &stillManualNotes();

/// The known-problems list. Status text only: it never changes checkSupport or faceFullyAutomated.
const QList<KnownProblem> &knownProblems();
/// "Known problem, see issue #N: action."
QString knownProblemSentence(const KnownProblem &problem);
/// One `manual:known` gap per row of @p problems matching @p face by name or by a keyword family on it.
QList<KeywordGap> knownProblemGaps(const CardFace &face,
                                   const FaceSupport &support,
                                   const QList<KnownProblem> &problems = knownProblems());

/// One gap per keyword family of @p face that is not automated, then one per note for the face. @p notes is
/// a parameter so a test can pass its own table.
QList<KeywordGap>
keywordGaps(const CardFace &face, const FaceSupport &support, const QList<StillManualNote> &notes = stillManualNotes());

/// K: families that have a keywordAutomationTable() row but no spec parser. The docs table shows the table status
/// for them.
struct TableOnlyRow
{
    QString family;      // the K: family as written in the script
    QString tableFamily; // the keywordAutomationTable() row it belongs to
    QString level;       // Read / Partly / Manual / Ignored
    int lines = 0;
};

inline QString levelName(KeywordKind kind)
{
    switch (kind) {
        case KeywordKind::Read:
            return QStringLiteral("Read");
        case KeywordKind::Partly:
            return QStringLiteral("Partly");
        case KeywordKind::Manual:
            return QStringLiteral("Manual");
        case KeywordKind::Ignored:
            return QStringLiteral("Ignored");
    }
    return QString();
}

// keywordLines: script K: family -> line count. parserFamilies: families already listed with parser columns.
// Sorted by lines (descending), then name.
inline QList<TableOnlyRow> tableOnlyRows(const QHash<QString, int> &keywordLines, const QSet<QString> &parserFamilies)
{
    QHash<QString, KeywordKind> kinds;
    for (const KeywordAutomation &row : keywordAutomationTable()) {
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

} // namespace rules

#endif // COCKATRICE_RULES_KEYWORD_AUTOMATION_H
