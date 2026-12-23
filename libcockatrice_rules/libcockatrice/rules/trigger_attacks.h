// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_TRIGGER_ATTACKS_H
#define COCKATRICE_RULES_TRIGGER_ATTACKS_H

#include "card_script.h"
#include "trigger_self_state.h"
#include "valid_selector.h"

#include <QStringList>

namespace rules
{

/// Who or what an attack was declared against, as a trigger's `Attacked$` / `AttackedTarget$` lists it:
/// comma-separated alternatives of `You`, `Opponent` (or `Player.Opponent` / `Player.Other`), `Player`, `Planeswalker`,
/// `Planeswalker.YouCtrl` / `Planeswalker.OppCtrl`, `Battle`, `Battle.ProtectedBy You` and the property forms
/// `Player.isMonarch`, `Player.withMostLife`, `Player.hasMoreLifeThanYou` and `Player.EnchantedBy`; `Card.EffectSource`
/// names the trigger's own source. An empty list accepts any target.
struct AttackTargets
{
    enum class Kind
    {
        Player,
        Planeswalker,
        Battle,
        EffectSource ///< the attacked permanent is the trigger's own source (`Card.EffectSource`)
    };
    /// What the server knows about the attacked thing when it judges an alternative.
    struct Facts
    {
        Kind kind = Kind::Player;
        bool controlledByYou = false;    ///< the attacked player, or the controller of the planeswalker/battle
        bool isMonarch = false;          ///< the attacked player holds the monarch designation
        bool hasMostLife = false;        ///< no other player has more life
        bool hasMoreLifeThanYou = false; ///< the attacked player has more life than the watcher's controller
        bool enchantedByYou = false;     ///< the watcher (an Aura) enchants the attacked player
        bool isEffectSource = false;     ///< the attacked permanent is the trigger's own source
        bool isPoisoned = false;         ///< the attacked player has poison counters (`Player.IsPoisoned`)
        bool hasInitiative = false;      ///< the attacked player holds the initiative (`Player.hasInitiative`)
        int landsControlled = -1;        ///< lands the attacked player controls (`controlsLand_<op><n>`); -1 unknown
        /// `lifeGTX`: the attacked player has more life than another opponent of the watcher's controller (Forge's
        /// X is an opponent's life total, e.g. `PlayerCountOpponents$LowestLifeTotal`).
        bool hasMoreLifeThanAnotherOpponent = false;
    };
    /// One comma-separated alternative: a kind, whose it must be, and the properties written after `.` / `+`.
    struct Alternative
    {
        Kind kind = Kind::Player;
        enum class Who
        {
            Any,
            You,
            Opponent,
            EnchantedBy ///< the player the watcher (an Aura) enchants
        };
        Who who = Who::Any;
        QStringList props; ///< "isMonarch", "withMostLife", "hasMoreLifeThanYou", "EnchantedBy", "IsPoisoned",
                           ///< "hasInitiative", "lifeGTX"
        /// `controlsLand_<op><n>`: the attacked player controls that many lands.
        bool hasLandCount = false;
        QString landCountOp; ///< the comparison written, "GE"
        int landCountN = 0;  ///< ...and the number it compares to
    };

    bool any = true; ///< no restriction written
    QList<Alternative> alternatives;

    /// Whether anything attacked passes one alternative with every fact it names.
    [[nodiscard]] bool accepts(const Facts &facts) const;
    /// Parses a comma-separated list of the same alternatives; false when one is not a shape the server can answer.
    /// `Attacked$` / `AttackedTarget$` and an AttackerUnblocked's `ValidDefender$` share it.
    static bool parse(const QString &text, AttackTargets &out);
    /// The bare kind and whose it is, with no property facts.
    [[nodiscard]] bool accepts(Kind kind, bool controlledByYou) const
    {
        Facts facts;
        facts.kind = kind;
        facts.controlledByYou = controlledByYou;
        return accepts(facts);
    }
};

/// The Attacks / AttackersDeclared part of a `T:` line. Parsed by TriggerSpec::parse; the server half
/// consults it once attackers are noted.
struct AttacksSpec
{
    enum class Who
    {
        Any,
        You,
        Opponent,
        EnchantedBy ///< `Player.EnchantedBy`: the player the watcher (an Aura) enchants
    };

    bool declaredBatch = false; ///< Mode$ AttackersDeclared (once per declaration) or AttackersDeclaredOneTarget (once
                                ///< per attacked target) instead of Mode$ Attacks (per attacker)
    ValidSelector attackers; ///< `ValidCard$` (Attacks) or `ValidAttackers$` (AttackersDeclared; absent means any card)
    bool selfOnly = false;   ///< `ValidCard$ Card.Self` exactly
    TriggerSelfState selfState; ///< Attacks: `IsSaddled` / `wasCastByYou` lifted out of `ValidCard$`
    AttackTargets attacked;     ///< `Attacked$` / `AttackedTarget$`
    /// AttackersDeclared: `.EnchantedBy Aura.YouCtrl` lifted out of `ValidAttackers$`; the attacker also has an Aura
    /// the watcher's controller controls attached.
    bool enchantedByYourAura = false;
    Who attackingPlayer = Who::Any; ///< `AttackingPlayer$` (AttackersDeclared)
    bool alone = false;             ///< `Alone$ True`: the attacker is the only creature declared
    bool firstAttack = false;       ///< Attacks: `FirstAttack$ True`: this attacker's first attack this turn
    bool attackDifferentPlayers =
        false; ///< Attacks: `AttackDifferentPlayers$ True`: another attacker hit another player
    bool defendingPlayerPoisoned =
        false;                ///< Attacks: `DefendingPlayerPoisoned$ True`: the defending player is poisoned
    bool firstCombat = false; ///< `FirstCombat$ True`: only the turn's first combat phase
    bool hasAmount =
        false;        ///< `ValidAttackersAmount$`: how many attackers pass `ValidAttackers$` (EQ/NE/GE/GT/LE/LT + N)
    QString amountOp; ///< the comparison written, "GE"
    int amountN = 0;  ///< ...and the number it compares to
    [[nodiscard]] bool amountHolds(int count) const;
    bool optional = false; ///< `OptionalDecider$ You`
    QString execute;       ///< the `Execute$` SVar name

    /// Stable reasons (`trigger-valid:...`, `trigger-param:<Mode>.<Key>`, `trigger-zone:...`); empty when
    /// every parameter is understood. Does not include the `trigger:<Mode>` gate TriggerSpec adds.
    QStringList unsupported;

    static AttacksSpec parse(const ScriptAbility &trigger);
};

} // namespace rules

#endif
