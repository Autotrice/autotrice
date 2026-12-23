// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_ABILITY_CHANGE_H
#define COCKATRICE_RULES_ABILITY_CHANGE_H

#include "card_script.h"
#include "pt_static.h"
#include "static_condition.h"
#include "valid_selector.h"

#include <QStringList>
#include <memory>

namespace rules
{

/// MANA-ABILITY-PROPS: a Continuous static that can give or take an activated or mana ability, as far as its text
/// says. Served parsed once per face by cachedAbilityChange (parsed_specs.h).
struct AbilityChangeSpec
{
    /// The one permanent a line is about, when its text pins it down: checked before any facts are built.
    enum Pointer
    {
        AnyCard,
        Source, ///< the permanent with the line
        Host,   ///< what that permanent is attached to
    };
    Pointer pointer = AnyCard;
    /// The card types `Affected$` starts its parts with (Land, Creature), when each part names one: a card with none
    /// of them is out before any facts are built. Empty: no such shortcut.
    QStringList cardTypes;
    AffectedZones zones;
    ValidSelector affected;
    StaticCondition condition;
    bool readable = true; ///< the selector, the gate and every other key that could narrow the line are read
    bool needKeywords = false;
    QStringList abilities;       ///< AddAbility$
    QStringList keywords;        ///< the AddKeyword$ entries that are (or may be) activated abilities
    bool gains = false;          ///< GainsAbilitiesOf$
    bool dropsNonMana = false;   ///< RemoveNonManaAbilities$
    bool landTypes = false;      ///< changes land types: the server's type walk applies the ones it can decide
    bool chosenLandType = false; ///< the land type is the one chosen for the source
    bool nested = false;         ///< grants a static that itself changes abilities, for cards this line doesn't name

    static AbilityChangeSpec parse(const CardFace &face, const ScriptAbility &ability);
    /// parse(), or null when @p ability is no Continuous line that changes abilities (changesAbilityFacts).
    static std::shared_ptr<const AbilityChangeSpec> of(const CardFace &face, const ScriptAbility &ability);
};

} // namespace rules

#endif
