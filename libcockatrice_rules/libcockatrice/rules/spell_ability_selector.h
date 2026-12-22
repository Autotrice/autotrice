// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_SPELL_ABILITY_SELECTOR_H
#define COCKATRICE_RULES_SPELL_ABILITY_SELECTOR_H

#include "valid_selector.h"

#include <QList>
#include <QString>
#include <QStringList>

namespace rules
{

/**
 * What one `Spell.<prop>` / `Activated.<prop>` term is judged against: the spell or ability being cast or
 * activated, and the facts the server has read about it.
 *
 * A caller fills only what its check can read. A property whose fact was not read answers Unknown, never a guessed
 * No, so an unreadable situation never silently satisfies or refuses a restriction.
 */
struct SpellAbilityFacts
{
    /// The object being judged. A spell is cast; an activated ability is activated (a mana ability is one kind).
    bool isSpell = false;
    bool isActivatedAbility = false;
    bool isManaAbility = false;
    bool isLoyaltyAbility = false;
    bool isTapCost = false;
    bool isEquipAbility = false;
    bool isCyclingAbility = false;
    /// The spell's card facts, for the ordinary `Spell.<prop>` words (the Spell base is already known to hold).
    CardFacts spell;
    /// `Spell.IsTargeting <sel>`: the spell's chosen targets. targetsKnown is false before they are chosen (the
    /// property then answers Unknown).
    bool targetsKnown = false;
    QList<CardFacts> targets;
    /// `Spell.XCost<op><n>`: the X the spell is being cast with. xKnown is false before X is announced (Unknown).
    bool xKnown = false;
    int x = 0;
};

/**
 * The shared reader for Forge's spell/ability property terms: `Spell`, `Spell.<prop>`, `Activated`,
 * `Activated.<prop>`, comma-separated alternatives (and `+` conjunctions inside one term). It is what the cost
 * modifiers, the cast restrictions and the play permissions judge instead of each keeping its own word list.
 *
 * Part 1 of this mechanism reads the plain bases, `Spell.IsTargeting <selector>`, `Spell.XCost<op><n>` and the
 * activated-ability kinds `ManaAbility`, `!ManaAbility`, `Loyalty`, `hasTapCost`, `Equip`, `Cycling`. Any other word
 * is reported in @ref unsupported, so a caller keeps its reason and the card stays manual; later parts add forms here.
 */
class SpellAbilitySelector
{
public:
    static SpellAbilitySelector parse(const QString &text);

    [[nodiscard]] bool isSupported() const
    {
        return unsupported.isEmpty();
    }
    /// Whether a term names a spell, an activated ability, or both.
    [[nodiscard]] bool namesSpell() const;
    [[nodiscard]] bool namesActivated() const;

    [[nodiscard]] Match matches(const SpellAbilityFacts &facts) const;

    QString source;          ///< the text as parsed
    QStringList unsupported; ///< the words this reader does not know (one entry per word)

private:
    enum class XTest
    {
        None,
        LE,
        LT,
        GE,
        GT,
        EQ,
    };
    enum class Tri
    {
        Unset,
        Yes,
        No,
    };
    struct Term
    {
        QString base;             ///< `Spell` or `Activated`
        ValidSelector spellProps; ///< the ordinary `Spell.<prop>` words, read as card properties
        bool hasSpellProps = false;
        ValidSelector targetSelector; ///< `IsTargeting <selector>`
        bool isTargeting = false;
        XTest xTest = XTest::None;
        int xValue = 0;
        Tri manaAbility = Tri::Unset;
        Tri loyalty = Tri::Unset;
        Tri tapCost = Tri::Unset;
        Tri equip = Tri::Unset;
        Tri cycling = Tri::Unset;
    };
    QList<Term> terms;
};

} // namespace rules

#endif
