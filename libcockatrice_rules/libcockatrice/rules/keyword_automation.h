// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_KEYWORD_AUTOMATION_H
#define COCKATRICE_RULES_KEYWORD_AUTOMATION_H

#include <QList>
#include <QString>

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

const QList<KeywordAutomation> &keywordAutomationTable();
/// The real still-manual table. Empty on purpose.
const QList<StillManualNote> &stillManualNotes();

/// One gap per keyword family of @p face that is not automated, then one per note for the face. @p notes is
/// a parameter so a test can pass its own table.
QList<KeywordGap> keywordGaps(const CardFace &face,
                              const FaceSupport &support,
                              const QList<StillManualNote> &notes = stillManualNotes());

} // namespace rules

#endif // COCKATRICE_RULES_KEYWORD_AUTOMATION_H
