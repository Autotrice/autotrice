// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_TRIGGER_CHAPTER_H
#define COCKATRICE_RULES_TRIGGER_CHAPTER_H

#include "../card_script.h"
#include "../saga_spec.h"

#include <QList>
#include <QString>

namespace rules
{

/// Saga chapter offers (SAGA-S2). A Saga has no `T:` lines: its chapters come from `K:Chapter`, and an offered token
/// names what it runs by an index no `T:` line can have. Indexes below `kChapterOfferBase` are real trigger indexes.
constexpr int kReadAheadOffer = 998;    ///< "choose a chapter to start on" (a Read ahead Saga as it enters)
constexpr int kLoreOffer = 999;         ///< "add a lore counter" (as the Saga enters, after its controller's draw step)
constexpr int kChapterOfferBase = 1000; ///< chapter I is `kChapterOfferBase`, chapter II the next, ...

[[nodiscard]] inline bool isSagaOffer(int offeredIndex)
{
    return offeredIndex == kReadAheadOffer || offeredIndex == kLoreOffer || offeredIndex >= kChapterOfferBase;
}

/// The chapters a lore counter total moving from @p oldLore to @p newLore reaches, as 0-based chapter indexes in
/// order. Nothing when the total did not go up or the Saga has no chapters; chapters past the last are never reached.
[[nodiscard]] QList<int> chaptersReached(int oldLore, int newLore, int chapterCount);

/// The ability an offered token of @p offeredIndex runs, read from the Saga's own face. Returns an empty string and
/// fills @p out, or why the offer can't run (the chapter is no longer on the card).
[[nodiscard]] QString sagaOfferLink(const CardFace &face, int offeredIndex, ScriptAbility *out);

/// True when @p offeredIndex is the offer of @p face's last chapter.
[[nodiscard]] bool isFinalChapterOffer(const CardFace &face, int offeredIndex);

/// The text a chapter's token carries: `Chapter II: <description>`, or just the roman numeral when the script has
/// none. @p chapter is 0-based; @p name replaces CARDNAME.
[[nodiscard]] QString chapterText(const CardFace &face, const SagaSpec &spec, int chapter, const QString &name);

} // namespace rules

#endif
