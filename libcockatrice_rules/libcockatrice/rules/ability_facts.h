// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_ABILITY_FACTS_H
#define COCKATRICE_RULES_ABILITY_FACTS_H

#include "card_script.h"

#include <QString>
#include <QStringList>

namespace rules
{

/// What activated ability a keyword stands for.
enum class KeywordAbility
{
    None,         ///< none: evasion, a triggered or static ability, an alternative cost, a special action (Morph)
    Activated,    ///< an activated ability whose cost has no {T} of the permanent (Equip, Crew, Cycling, Level up)
    ActivatedTap, ///< an activated ability whose cost has {T} (Outlast)
    Unknown,      ///< a keyword not listed here: it may be any of the above
};

/// @p keyword as a `K:` line or an `AddKeyword$` entry writes it (`Equip:2`, `Outlast:1 W`, `Flying`).
KeywordAbility keywordAbility(const QString &keyword);

/// CR 605.1a: whether @p line, whose SVars are on @p face, is a mana ability: `Mana` / `ManaReflected`, not a loyalty
/// ability, and no part of it targets.
bool isManaAbility(const CardFace &face, const ScriptAbility &line);

/**
 * MANA-ABILITY-PROPS: the activated and mana abilities a card has, for `hasManaAbility`, `canProduceManaColor` and
 * `hasAbility Activated[.hasTapCost]`. One-sided: what is listed is certain, and a No needs the matching Known flag.
 * A default-constructed value knows nothing; none() is a card known to have no such ability.
 */
struct AbilityFacts
{
    bool hasMana = false;
    bool manaKnown = false;
    QStringList produced; ///< letters of WUBRGC
    bool producedKnown = false;
    bool hasActivated = false;
    /// `Activated.otherAbility`: one besides a line whose own gate asks that (Tazri, Stalwart Survivor's granted {T}).
    bool hasOther = false;
    int askingLines = 0; ///< lines with such a gate: to each of two, the other one counts
    bool hasTap = false;
    bool hasNonTap = false;
    bool hasExhaust = false; ///< an `Exhaust$ True` activated ability
    bool activatedKnown = false;

    static AbilityFacts none();
    /// What @p face prints: its `A:` lines, `K:` lines and triggered mana abilities. The intrinsic abilities of its
    /// land types are not included: the types can change (addLandTypes).
    static AbilityFacts ofFace(const CardFace &face);

    /// The intrinsic mana ability of each basic land type in @p types (CR 305.6), when they include Land.
    void addLandTypes(const QStringList &types);
    /// An `AB$` line whose SVars are on @p face. Not @p certain: the card may or may not have it, so nothing is
    /// listed and the answers it could change become unknown.
    void addLine(const CardFace &face, const ScriptAbility &line, bool certain = true);
    void addKeyword(const QString &keyword, bool certain = true);
    /// The activated abilities that make no mana are gone (RemoveNonManaAbilities$); which ones those are is not kept,
    /// so none is listed any more. The mana abilities stay.
    void dropActivated();
    /// An ability that can't be read may be there: no answer is complete any more.
    void addUnread();

    bool operator==(const AbilityFacts &other) const = default;
};

/// Whether a static @p line of @p face can add an activated or mana ability to a card or take one away: AddAbility$,
/// GainsAbilitiesOf$, an AddKeyword$ that is (or may be) an activated ability, a change of land types,
/// RemoveNonManaAbilities$, or an
/// AddStaticAbility$ naming such a line. RemoveAllAbilities$ is not included (abilityLossOf reads it).
bool changesAbilityFacts(const CardFace &face, const ScriptAbility &line);
/// The AddStaticAbility$ half of the above: a static the line grants can itself change these facts.
bool grantsAbilityChangingStatic(const CardFace &face, const ScriptAbility &line);
/// Whether static @p line of @p face has the parameter @p key, or grants (AddStaticAbility$, also through a granted
/// line's own AddStaticAbility$) a static that has it. A granted name that can't be read counts as one that has it, so
/// a No is certain.
bool staticMayCarry(const CardFace &face, const ScriptAbility &line, const QString &key);
/// The type half: the line may add or remove a basic land type or the Land type.
bool changesLandTypes(const ScriptAbility &line);
/// Whether such a line takes types away, rather than only adding some.
bool takesLandTypes(const ScriptAbility &line);
/// Whether @p types has Land or a basic land type.
bool namesLandType(const QStringList &types);

} // namespace rules

#endif
