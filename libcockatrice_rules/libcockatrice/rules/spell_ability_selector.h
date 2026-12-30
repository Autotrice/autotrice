// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_SPELL_ABILITY_SELECTOR_H
#define COCKATRICE_RULES_SPELL_ABILITY_SELECTOR_H

#include "valid_selector.h"

#include <QList>
#include <QSet>
#include <QString>
#include <QStringList>

namespace rules
{

/// Whether the server offers @p mode as a cast mode (`Spell.<mode>`): its alternative cost is priced and the cast
/// records the mode on the spell. A mode it does not run keeps a reason and the card stays manual.
[[nodiscard]] bool castModeIsRun(const QString &mode);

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
    bool isPowerUpAbility = false;
    /// The spell's card facts, for the ordinary `Spell.<prop>` words (the Spell base is already known to hold).
    CardFacts spell;
    /// `Spell.IsTargeting <sel>`: the spell's chosen targets. targetsKnown is false before they are chosen (the
    /// property then answers Unknown).
    bool targetsKnown = false;
    QList<CardFacts> targets;
    /// `Spell.XCost<op><n>`: the X the spell is being cast with. xKnown is false before X is announced (Unknown).
    bool xKnown = false;
    int x = 0;
    /// `Spell.<cast mode>` (`Flashback`, `Bargain`, `Buyback`, `MayPlaySource`): how the spell is being cast. A mode
    /// in castModes is running; one in castModesUnclear may or may not be (Unknown); with castModesKnown false
    /// every mode is Unknown. Never a guessed No for a mode the server did not read.
    bool castModesKnown = false;
    QSet<QString> castModes;
    QSet<QString> castModesUnclear;
    /// `Static.<word>`: a special action (CR 116) rather than a spell or an ability. Which one is being judged:
    /// turning a permanent face up (turnUpKeyword is "Morph", "Disguise", ... exactly as the payment says) or
    /// foretelling a card from hand (CR 702.143a).
    enum class SpecialAction
    {
        None,
        TurnFaceUp,
        Foretell,
        Plot,
        Unlock,
    };
    bool isSpecialAction = false;
    SpecialAction specialAction = SpecialAction::None;
    bool isTurnFaceUp = false;
    QString turnUpKeyword;
};

/**
 * The shared reader for Forge's spell/ability property terms: `Spell`, `Spell.<prop>`, `Activated`,
 * `Activated.<prop>`, comma-separated alternatives (and `+` conjunctions inside one term). It is what the cost
 * modifiers, the cast restrictions and the play permissions judge instead of each keeping its own word list.
 *
 * Part 1 of this mechanism reads the plain bases, `Spell.IsTargeting <selector>`, `Spell.XCost<op><n>` and the
 * activated-ability kinds `ManaAbility`, `!ManaAbility`, `Loyalty`, `hasTapCost`, `Equip`, `Cycling`. Part 2 adds
 * the cast modes a cost can run (`Spell.Flashback`, `Spell.Bargain`, `Spell.Buyback`) and the special action
 * `Static.MorphUp`. Part 3 adds the foretell special action (`Static.Foretelling`). A mode the server never offers
 * (`Spell.Dash`, `Spell.Blitz`, ...) and any other word are reported in @ref unsupported, so a caller keeps its
 * reason and the card stays manual; later parts add forms here.
 */
class SpellAbilitySelector
{
public:
    /// `allowFaceDownCast` accepts `Spell.isCastFaceDown`: only the pricing seam sets the face-down cast fact.
    static SpellAbilitySelector parse(const QString &text, bool allowFaceDownCast = false);

    [[nodiscard]] bool isSupported() const
    {
        return unsupported.isEmpty();
    }
    /// Whether a term names a spell, an activated ability, or both.
    [[nodiscard]] bool namesSpell() const;
    [[nodiscard]] bool namesActivated() const;
    /// Whether a term names a special action (`Static.<word>`).
    [[nodiscard]] bool namesSpecialAction() const;
    /// Whether a term reads the cast mode `mode` (`Spell.isCastFaceDown`), asked for or ruled out.
    [[nodiscard]] bool namesCastMode(const QString &mode) const;
    /// The activated-ability kinds a term names, without a leading `!` (`ManaAbility`, `Loyalty`, `hasTapCost`,
    /// `Equip`, `Cycling`). A caller that can read only some of them keeps its reason for the rest instead of
    /// accepting a filter it could not judge.
    [[nodiscard]] QSet<QString> namedActivatedKinds() const;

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
        QString base;             ///< `Spell`, `Activated` or `Static`
        ValidSelector spellProps; ///< the ordinary `Spell.<prop>` words, read as card properties
        bool hasSpellProps = false;
        QList<QPair<QString, bool>> castModes; ///< `Spell.<mode>` and `Spell.!<mode>`: (mode, wanted)
        ValidSelector targetSelector;          ///< `IsTargeting <selector>`
        bool isTargeting = false;
        XTest xTest = XTest::None;
        int xValue = 0;
        QSet<QString> activatedKinds; ///< the `Activated.<kind>` words read, without `!`
        Tri manaAbility = Tri::Unset;
        Tri loyalty = Tri::Unset;
        Tri tapCost = Tri::Unset;
        Tri equip = Tri::Unset;
        Tri cycling = Tri::Unset;
        Tri powerUp = Tri::Unset;
        bool morphUp = false;    ///< `Static.MorphUp`
        bool foretell = false;   ///< `Static.Foretelling`
        bool plotting = false;   ///< `Static.Plotting`
        bool unlock = false;     ///< `Static.Unlock`
        bool turnFaceUp = false; ///< `Static.isTurnFaceUp`
    };
    QList<Term> terms;
};

} // namespace rules

#endif
