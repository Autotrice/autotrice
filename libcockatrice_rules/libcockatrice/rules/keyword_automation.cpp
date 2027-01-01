// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#include "keyword_automation.h"

#include "card_script.h"
#include "keyword_registry.h"
#include "script_support.h"

#include <QHash>
#include <QSet>

namespace rules
{

namespace
{

using K = KeywordKind;

QString readableName(const QString &family, const QString &faceName)
{
    static const QHash<QString, QString> internal = {
        {QStringLiteral("AlternateAdditionalCost"), QStringLiteral("An alternative additional cost")},
        {QStringLiteral("MayEffectFromOpeningHand"), QStringLiteral("The opening-hand effect")},
        {QStringLiteral("MayEffectFromOpeningDeck"), QStringLiteral("The opening-deck effect")},
        {QStringLiteral("StickerSheet"), QStringLiteral("Stickers")},
        {QStringLiteral("MayFlashCost"), QStringLiteral("Flash for a cost")},
        {QStringLiteral("MayFlashSac"), QStringLiteral("Flash with a sacrifice")},
    };
    const auto it = internal.constFind(family);
    if (it != internal.constEnd()) {
        return *it;
    }
    QString name = family;
    name.replace(QStringLiteral("CARDNAME"), faceName);
    return name;
}

const KeywordAutomation *findRow(const QString &family)
{
    static const QHash<QString, KeywordAutomation> index = [] {
        QHash<QString, KeywordAutomation> h;
        for (const KeywordAutomation &row : keywordAutomationTable()) {
            h.insert(row.family, row);
        }
        return h;
    }();
    auto it = index.constFind(family);
    if (it == index.constEnd()) {
        // A line without a colon carries its argument after a space: `MustBeBlockedBy Creature.Dalek`.
        const qsizetype space = family.indexOf(QLatin1Char(' '));
        if (space > 0) {
            it = index.constFind(family.left(space));
        }
    }
    return it == index.constEnd() ? nullptr : &*it;
}

} // namespace

const QList<KeywordAutomation> &keywordAutomationTable()
{
    static const QList<KeywordAutomation> table = [] {
        QList<KeywordAutomation> rows;
        for (const KeywordEntry &entry : KeywordRegistry::instance().entries()) {
            if (entry.listed) {
                rows.append(entry.automation);
            }
        }
        return rows;
    }();
    return table;
}

const QList<StillManualNote> &stillManualNotes()
{
    // Empty on purpose. Each entry must be checked against the card script and the server code first: a note that
    // is wrong tells a player to do by hand what the server already does.
    static const QList<StillManualNote> notes;
    return notes;
}

const QList<KnownProblem> &knownProblems()
{
    // Empty while no such issue is open. Each row is verified by its issue, and goes when the issue is closed: a stale
    // one tells a player to do by hand what the server does. Card rows are keyed by name;
    // tests/rules/corpus/known_problems_test.cpp checks the names against the card data where it is present.
    static const QList<KnownProblem> problems;
    return problems;
}

QString knownProblemSentence(const KnownProblem &problem)
{
    return QStringLiteral("Known problem, see issue #%1: %2.").arg(problem.issue).arg(problem.action);
}

QList<KeywordGap>
knownProblemGaps(const CardFace &face, const FaceSupport &support, const QList<KnownProblem> &problems)
{
    QList<KeywordGap> gaps;
    QSet<QString> seen;
    for (const KnownProblem &problem : problems) {
        bool match = !problem.faceName.isEmpty() && problem.faceName == face.name;
        if (!match && !problem.keywordFamily.isEmpty()) {
            for (const KeywordSupport &line : support.keywordLines) {
                if (line.family == problem.keywordFamily) {
                    match = true;
                    break;
                }
            }
        }
        const QString sentence = knownProblemSentence(problem);
        if (match && !seen.contains(sentence)) {
            seen.insert(sentence);
            gaps.append({QStringLiteral("manual:known"), problem.keywordFamily, sentence});
        }
    }
    return gaps;
}

QList<KeywordGap> keywordGaps(const CardFace &face, const FaceSupport &support, const QList<StillManualNote> &notes)
{
    QList<KeywordGap> gaps;
    QSet<QString> seen;
    for (const KeywordSupport &line : support.keywordLines) {
        if (seen.contains(line.family)) {
            continue;
        }
        const KeywordAutomation *row = findRow(line.family);
        const QString name = readableName(line.family, face.name);
        QString code;
        QString sentence;
        if (row && row->kind == K::Manual) {
            code = QStringLiteral("manual:keyword");
            sentence = QStringLiteral("%1 is not automated: %2.").arg(name, row->hint);
        } else if (row && row->kind == K::Partly) {
            code = QStringLiteral("manual:partly");
            sentence = QStringLiteral("%1 is partly automated: %2.").arg(name, row->hint);
        } else if (row && row->kind == K::Ignored) {
            continue;
        } else if (line.recognised) {
            if (line.parsed) {
                continue;
            }
            code = QStringLiteral("manual:unread");
            sentence = QStringLiteral("%1 on this card can't be read by the server; play it by hand.").arg(name);
        } else if (row && row->kind == K::Read) {
            continue;
        } else {
            code = QStringLiteral("manual:unknown");
            sentence = QStringLiteral("%1 is not automated; play it by hand.").arg(name);
        }
        seen.insert(line.family);
        gaps.append({code, name, sentence});
    }
    for (const StillManualNote &note : notes) {
        if (note.faceName == face.name && !note.sentence.isEmpty()) {
            gaps.append({QStringLiteral("manual:note"), QString(), note.sentence});
        }
    }
    return gaps;
}

} // namespace rules
