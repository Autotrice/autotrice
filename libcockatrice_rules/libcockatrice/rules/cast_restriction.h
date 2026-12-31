// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_CAST_RESTRICTION_H
#define COCKATRICE_RULES_CAST_RESTRICTION_H

#include "card_script.h"
#include "refusal_reason.h"
#include "spell_ability_selector.h"
#include "static_condition.h"
#include "valid_selector.h"

#include <QStringList>

namespace rules
{

/**
 * CAST-RESTRICT: the statics that limit when spells are cast and abilities activated:
 *   `Mode$ CantBeCast | ValidCard$ <sel> | Caster$ You|Player|Opponent | NumLimitEachTurn$ N | Origin$ <zones> |
 * <condition>` `Mode$ CantBeActivated | ValidCard$ <sel> | ValidSA$ Activated[.!ManaAbility] | Activator$ <who> |
 * AffectedZone$ <zone>` `Mode$ CastWithFlash | ValidCard$ <sel> | ValidSA$ Activated.Equip|Activated.Loyalty | Caster$
 * <who>` and a combined `Mode$ CantAttack,CantBlock,CantBeActivated` (its CantBeActivated part). Pure parse; the server
 * reads the board each time, so nothing is stored. Anything it can't read (a named card, any other Phases$, a
 * spell-timing flash line, `You.attackedWithCreaturesThisTurn`, `Player.EnchantedBy`) is a reason and the static stays
 * manual.
 */
struct CastRestrictionStatic
{
    enum Kind
    {
        None,
        CantBeCast,
        CantBeActivated,
        CastWithFlash,
        NumLoyaltyAct, ///< W23-1: `Mode$ NumLoyaltyAct | ValidCard$ Planeswalker.YouCtrl | Twice$ True | Additional$ N`
        /// `Mode$ ActivateAbilityAsIfHaste | ValidCard$ <sel>`: the matching creatures' abilities may be activated as
        /// though they had haste (CR 302.6). The server enforces summoning sickness only on a mana ability's own
        /// `{T}` (server_mana.cpp, left refusing: the player taps by hand); every other activation is already free.
        ActivateAsIfHaste,
    };
    enum class SaKind
    {
        Any, ///< no ValidSA$
        Spell,
        Activated,       ///< every activated ability, mana abilities included
        ActivatedNoMana, ///< `Activated.!ManaAbility`
        Equip,
        Loyalty,
        ActivatedTapCost, ///< `Activated.hasTapCost` (CantBeActivated): only abilities with {T} in the cost
    };

    Kind kind = None;
    ValidSelector card; ///< ValidCard$ (the spell, or the source of the ability)
    bool hasCard = false;
    SaKind sa = SaKind::Any;
    /// The `ValidSA$` as the shared spell/ability selector, for the forms SaKind does not name
    /// (`Spell.IsTargeting ...`, `Spell.XCostLE3`, ...). Empty when the line has none, or when the form is not read.
    SpellAbilitySelector saSelector;
    ValidSelector::PlayerWord who = ValidSelector::PlayerWord::Player; ///< Caster$ or Activator$
    /// A `.Active` / `.!Active` suffix on Caster$ (`Player.Active`, `You.!Active`): the caster must (not) be the active
    /// player.
    enum class ActiveFilter
    {
        Any,
        Active,
        NotActive,
    };
    ActiveFilter activeFilter = ActiveFilter::Any;
    /// W23-1: `Caster$ Opponent.withMoreCreaturesThanYou` (and Artifacts, Enchantments): the caster must control more
    /// permanents of that type than the static's controller does.
    enum class CasterQualifier
    {
        None,
        MoreCreatures,
        MoreArtifacts,
        MoreEnchantments,
    };
    CasterQualifier qualifier = CasterQualifier::None;
    /// `Caster$ Player.withMostPermanentInPlay` (CantBeCast): the caster must control more permanents than each
    /// other player (a tie names nobody).
    bool casterMostPermanents = false;
    /// I1: `Caster$ Opponent.attackedWithCreaturesThisTurn` / `You.attackedWithCreaturesThisTurn` (CantBeCast): only a
    /// caster who has declared an attack with a creature this turn is restricted.
    bool casterAttackedThisTurn = false;
    /// A `Caster$` suffix that names a player relative to the static's source (CantBeCast): the server works out
    /// which player that is when it checks the cast.
    enum class CasterSuffix
    {
        None,
        EnchantedBy,               ///< `Player.EnchantedBy`: the player the source Aura enchants
        EnchantedController,       ///< `Player.EnchantedController`: who controls the permanent the source enchants
        AttackedBySourceThisCombat ///< `Player.attackedBySourceThisCombat`: the player the source attacks
    };
    CasterSuffix casterSuffix = CasterSuffix::None;
    /// W23-1: NumLoyaltyAct. `Twice$ True` lets a matching planeswalker activate loyalty abilities twice a turn;
    /// `Additional$ N` adds N more activations. Both are 0 for any other kind.
    bool loyaltyTwice = false;
    int loyaltyAdditional = 0;
    /// NumLoyaltyAct `ValidCard$ Card.EffectSource`: the card the hosting Effect came from (Comet, Kaito). The rest
    /// of the selector is matched against it, and the server only counts the line for that card.
    bool effectSource = false;
    /// NumLoyaltyAct `OnlySourceAbs$ True`: the extra activations belong to the source card alone, never to another
    /// planeswalker a broader ValidCard$ would match.
    bool onlySourceAbs = false;
    /// W23-1: `cmcGT$ Land` (CantBeCast): the spell's mana value may not exceed the caster's land count; `cmcGT$ N`
    /// a fixed number. `Turns` (turns begun) is not read.
    enum class CmcGreater
    {
        None,
        Fixed,
        CasterLands,
    };
    CmcGreater cmcGreater = CmcGreater::None;
    int cmcFixed = 0;
    int numLimit = 0;          ///< NumLimitEachTurn$: the most spells a player may cast each turn (matching card, when
                               ///< ValidCard$ is a selector); 0 for none
    QStringList origins;       ///< Origin$ zone words, lower case (`hand`, `graveyard`, `library`, `exile`, `command`)
    QStringList affectedZones; ///< AffectedZone$ zone words, lower case; battlefield when absent
    /// `Phases$ End of Turn` (CastWithFlash on a spell): the one phase the permission holds in (Cockatrice phase
    /// number, 10 is the end step); -1 for any phase.
    int flashPhase = -1;
    /// `PlayerTurn$ You|Opponent` (CastWithFlash on a spell): whose turn the permission needs, relative to the static's
    /// controller.
    enum class TurnOwner
    {
        Any,
        You,
        Opponent
    };
    TurnOwner turnOwner = TurnOwner::Any;
    bool combatOnly = false; ///< Phases$ BeginCombat->EndCombat (CantBeCast, CantBeActivated): the restriction holds
                             ///< only during combat
    bool sorcerySpeedOnly =
        false; ///< OnlySorcerySpeed$ True (CantBeCast): spells only at sorcery timing for the caster
    /// `ValidCard$ Card.!wasCastFromTheirHand` (CantBeCast): only a spell cast from somewhere other than the caster's
    /// hand is refused.
    bool notFromCasterHand = false;
    /// `Caster$ Player.IsRemembered` (CantBeCast) or `Activator$ Player.IsRemembered` (CantBeActivated): the players
    /// the hosting Effect remembered. Carries the reason `param:Caster.IsRemembered` until @ref forEffect clears it, so
    /// a printed static never reads it.
    bool rememberedCaster = false;
    bool everyZone = false; ///< EffectZone$ All: the static works from any zone (applies to its own card)
    /// `EffectZone$ Command` on a CastWithFlash: only meaningful inside a `DB$ Effect` (the Effect lives in the command
    /// zone); a card's own static line with it stays manual.
    bool commandZone = false;
    /// `EffectZone$ Stack` (CantBeCast, CantBeActivated; Split second): active only while its card is on the stack.
    bool stackZone = false;
    StaticCondition condition;
    QStringList reasons;

    [[nodiscard]] bool present() const
    {
        return kind != None;
    }
    [[nodiscard]] bool isSupported() const
    {
        return kind != None && reasons.isEmpty();
    }
    /// Whether the static affects @p player (the caster or activator) given who controls the static.
    [[nodiscard]] bool affects(bool playerIsController) const
    {
        using W = ValidSelector::PlayerWord;
        return who == W::Player || (who == W::You && playerIsController) || (who == W::Opponent && !playerIsController);
    }

    /// Whether the static affects a caster, also checking a `.Active` / `.!Active` qualifier.
    [[nodiscard]] bool affectsCaster(bool playerIsController, bool playerIsActive) const
    {
        if (activeFilter == ActiveFilter::Active && !playerIsActive) {
            return false;
        }
        if (activeFilter == ActiveFilter::NotActive && playerIsActive) {
            return false;
        }
        return affects(playerIsController);
    }

    /// The static as an Effect hosts it: the remembered-caster reason is dropped (the Effect supplies the players).
    [[nodiscard]] static CastRestrictionStatic forEffect(const ScriptAbility &ability)
    {
        CastRestrictionStatic out = parse(ability);
        settle(out.reasons, RefusalReason::param(QStringLiteral("Caster"), QStringLiteral("IsRemembered")));
        return out;
    }

    /// The `Mode$` words of @p ability (a combined mode lists several); Kind None when it is none of ours.
    static CastRestrictionStatic parse(const ScriptAbility &ability);
};

} // namespace rules

#endif
