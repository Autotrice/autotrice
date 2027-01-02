// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_COMBAT_RESTRICTION_H
#define COCKATRICE_RULES_COMBAT_RESTRICTION_H

#include "card_script.h"
#include "cost.h"
#include "static_condition.h"
#include "valid_selector.h"

#include <QString>
#include <QStringList>

namespace rules
{

/**
 * `Mode$ Continuous | Affected$ Player... | DeclaresAttackers$ You|AttackingPlayer [| DeclaresBlockers$ ...]`: who
 * chooses the affected players' attackers and blockers (a controller override, e.g. "you choose which creatures
 * attack and block this turn"). Only player selectors the server can judge (Player, You, Opponent, Other) and the
 * declarers `You` (the static's controller) and `AttackingPlayer` are read; anything else is a reason.
 */
struct DeclaresCombat
{
    enum Declarer
    {
        Controller,      ///< `You`: the static's controller declares
        AttackingPlayer, ///< `AttackingPlayer`: the player who is attacking declares
    };

    bool present = false; ///< a Continuous static with DeclaresAttackers$ or DeclaresBlockers$
    bool attackers = false;
    bool blockers = false;
    Declarer attackerDeclarer = Controller;
    Declarer blockerDeclarer = Controller;
    QString affected; ///< the Affected$ player selector as written
    StaticCondition condition;
    QStringList reasons;

    [[nodiscard]] bool isSupported() const
    {
        return present && reasons.isEmpty();
    }

    /// Parses one static line; present is false for any other line (or one that also grants a hidden keyword,
    /// which the hidden-keyword reader owns).
    static DeclaresCombat parse(const ScriptAbility &ability);
};

/**
 * `Mode$ AttackRequirement | ValidCard$ <creature whose attack triggers> | ValidAttacker$ <creature that must
 * attack if able>`: when a ValidCard creature attacks, every ValidAttacker creature attacks if able (Ekundu
 * Cyclops, Magnetic Web, Viashino Bey). The server reports what is missing when attackers are declared, and a
 * condition gate is judged then too. Only selectors and condition forms it can judge are supported.
 */
struct AttackRequirement
{
    ValidSelector ifAttacks;  ///< ValidCard$: the creature whose attack makes the requirement apply
    ValidSelector mustAttack; ///< ValidAttacker$: the creature that then attacks if able
    StaticCondition condition;
    QStringList reasons;

    [[nodiscard]] bool isSupported() const
    {
        return reasons.isEmpty();
    }

    static AttackRequirement parse(const ScriptAbility &ability);
};

/**
 * What one combat `S:` line restricts (Mode$ CantBlockBy, CantAttack, CantBlock, MustAttack,
 * CantAttackUnless, CantBlockUnless, MinMaxBlocker, CanAttackDefender, CombatDamageToughness). Parser only: the server
 * reports these as advisory combat issues.
 *
 * Statics with a condition (IsPresent$, CheckSVar$, Condition$ ...), a defender filter the server can't
 * evaluate (Target$, UnlessDefender$), or any parameter this parser doesn't know keep their kind but are
 * not supported: the reasons say why and the restriction must not be enforced.
 */
struct CombatRestriction
{
    enum Kind
    {
        None,            ///< not a combat restriction static
        CantBeBlocked,   ///< CantBlockBy: `attacker` can't be blocked by `blocker`
        CantAttack,      ///< CantAttack: `attacker` can't attack
        CantBlock,       ///< CantBlock: `blocker` can't block
        MustAttack,      ///< MustAttack: `attacker` attacks each combat if able
        AttackCost,      ///< CantAttackUnless: `attacker` can't attack unless `cost` is paid
        BlockerCount,    ///< MinMaxBlocker: `attacker` needs minBlockers..maxBlockers blockers
        IgnoreDefender,  ///< CanAttackDefender: `attacker` can attack despite defender
        MustBlock,       ///< MustBlock: `blocker` blocks each combat if able
        ToughnessDamage, ///< CombatDamageToughness: `attacker` (attacking or blocking) assigns by toughness
        /// CombatDamageNegatePower: `attacker` with negative power assigns combat damage as though its power were
        /// positive
        NegativePowerDamage,
        NoCombatDamage,  ///< AssignNoCombatDamage: `attacker` (attacking or blocking) assigns no combat damage
        AssignUnblocked, ///< AssignCombatDamageAsUnblocked: blocked `attacker` assigns its damage as though unblocked
        BlockCost,       ///< CantBlockUnless: `blocker` can't block `attacker` unless `cost` is paid
        MustBeBlocked,   ///< hidden keyword: `attacker` must be blocked if able
        AllMustBlock,    ///< hidden keyword: every creature able to block `attacker` does so
        OnlyAttackAlone, ///< hidden keyword: `attacker` can attack only when no other creature attacks
        Declares,        ///< DeclaresAttackers$ / DeclaresBlockers$: whose declarations the static's controller makes
        /// hidden keyword: `attacker` / `blocker` can't attack / block unless enough other creatures do (`can't attack
        /// alone`, `unless at least two other creatures attack`, `unless a creature with greater power also attacks`)
        NeedsCompanions,
        HasteAttack,     ///< CanAttackIfHaste: `attacker` can attack as though it had haste (summoning sick or not)
        BlockTapped,     ///< BlockTapped: tapped `attacker` (the subject; ValidCard$) can block as though untapped
        ReachBlock,      ///< CanBlockIfReach: `blocker` can block `attacker` as though it had reach
        PlayerMustAttack ///< PlayerMustAttack: the players `attacker` names must attack with a creature if able
    };

    enum DefenderBit
    {
        AnyDefender = 0,           ///< no Target$ filter: applies regardless of what is attacked
        ControllerPlayer = 1 << 0, ///< `You`: attacking the static's controller
        // MustAttack$ only:
        OtherPlayer = 1 << 1,         ///< `Player.Other`: a player other than the static's controller
        SourcePermanent = 1 << 2,     ///< `EffectSource`: the planeswalker or battle that made the effect
        EnchantedController = 1 << 3, ///< `EnchantedController`: who controls the permanent the source is attached to
        /// `Target$/MustAttack$ Player.IsRemembered` (or `MustAttack$ Remembered`): a player the Effect remembered.
        RememberedPlayer = 1 << 4,
        /// `MustAttack$ ChosenPlayer`: the player an earlier ChoosePlayer link picked (the Effect stores it).
        ChosenPlayer = 1 << 5,
        // CantAttack$ only:
        CardOwner = 1 << 6, ///< `Player.CardOwner`: the player who owns the card the static is on
        /// `Planeswalker.ControlledBy Player.CardOwner`: a planeswalker its controller (the one attacked) is the
        /// static's card's owner
        CardOwnerWalkers = 1 << 7,
    };

    /// One test of `UnlessDefender$` on the player (or planeswalker controller) being attacked.
    struct DefenderTest
    {
        enum Test
        {
            Controls,         ///< `controls<Valid>`: the defender controls a permanent matching `selector`
            Monarch,          ///< `isMonarch`
            Poisoned,         ///< `IsPoisoned`: at least one poison counter
            FewerCreatures,   ///< `hasFewerCreaturesInPlayThanYou`: fewer creatures than the static's controller
            FewerLands,       ///< `hasFewerLandsInPlayThanYou`
            GraveyardAtLeast, ///< `HasCardsInGraveyard_Card_GE<N>`: at least `count` cards in their graveyard
        };
        Test test = Controls;
        bool negate = false; ///< a leading `!`
        ValidSelector selector;
        int count = 0;
    };

    /// A ValidCard$ property of CantAttack / CantBlock that ValidSelector doesn't read; the server judges it on the
    /// creature in addition to the (stripped) selector.
    struct CardTest
    {
        enum Test
        {
            Named,               ///< `named<Name>` / `!named<Name>`
            Keyword,             ///< `hasKeyword<K:V>` / `!...`, granted keywords included
            EnchantedByYourAura, ///< `EnchantedBy Aura.YouCtrl`
            ToughnessAbovePower, ///< `powerLTtoughness`
            ManaValueEven,       ///< `cmcEven`: the creature's mana value is even (and known)
            IsGoaded,            ///< `IsGoaded`: the creature is goaded now (a goad buff or a live `Goad$ True` static)
            /// `ControlledBy Opponent.castSpellThisTurn` / `ControlledBy You.castSpellThisTurn` (value "Opponent" or
            /// "You"): the creature's controller is an opponent of the static's controller (or the controller) and
            /// has cast a spell this turn.
            ControllerCastSpell,
            // ValidBlocker$ only:
            NoName,                     ///< `noName`
            ControllerIsMonarch,        ///< `ControlledBy Player.isMonarch`
            ControlledByEnchantedOwner, ///< `ControlledBy EnchantedOwner`: owner of what the source is attached to
        };
        Test test = Named;
        bool negate = false;
        QString value;
    };

    /// `IsPresent$ Card[.YouOwn] | PresentZone$ Hand|Exile | PresentCompare$`: a count of cards in those zones.
    struct ZoneGate
    {
        QString zone; ///< "Hand" or "Exile"; empty when there is no gate
        bool ownOnly = false;
        QString op;
        int value = 0;
        [[nodiscard]] bool holds(int count) const;
    };

    /// The SVar text that makes X in a CantAttack / CantBlock selector the controller's hand size.
    static constexpr const char *HandSizeX = "Count$ValidHand Card.YouOwn";

    Kind kind = None;
    /// CanAttackIfHaste `ValidTarget$ Opponent,Planeswalker.OppCtrl`: the haste holds only against what the static's
    /// controller's opponents own (the attacked player is not the controller).
    bool hasteOpponentsOnly = false;
    /// CanAttackDefender `ValidAttacked$ Player.attackedYouTheirLastTurn`: applies only against a player who attacked
    /// the static's controller during their own last turn.
    bool defenderAttackedYouLastTurn = false;
    /// Who declares the affected players' attackers / blockers (kind Declares).
    DeclaresCombat declares;
    /// The gate (IsPresent$/PresentCompare$/PresentZone$, CheckSVar$/SVarCompare$, Condition$): the restriction
    /// applies only while it holds. The server evaluates it at declare time; unsupported ones are in `reasons`.
    StaticCondition condition;
    /// CantAttack `UnlessDefender$`: the creature may attack when ANY test holds for the defender (comma = or).
    QList<DefenderTest> unlessDefender;
    /// CantAttack `DefenderNotNearestToYouInChosenDirection$ True`: the attacker may attack only the nearest opponent
    /// in the direction the source chose (or a planeswalker that opponent controls; battles are never barred). Only the
    /// face-aware parse (with SVars) reads it as supported: it needs a permanent that kept the choice, which an Effect
    /// doesn't.
    bool defenderNotNearestChosen = false;
    QList<CardTest> cardTests;
    /// CantBlockBy: the same kind of test for ValidBlocker$ properties, judged on the blocker.
    QList<CardTest> blockerTests;
    /// CantBlockBy `ValidAttackerRelative$ Creature.powerGE<SVar>`: the attacker's stat compared with a value of the
    /// blocker (`Count$CardPower` / `Count$CardToughness`). relativeVar is empty when absent.
    QString relativeStat;
    QString relativeOp;
    QString relativeVar;
    bool whileMonarch = false; ///< `Condition$ Monarch`: the static's controller is the monarch
    ZoneGate zoneGate;
    /// The creature that attacks (ValidAttacker$, ValidCard$ or ValidCreature$ by mode). Card when absent
    /// on CantBlockBy.
    ValidSelector attacker;
    /// CantBlock and CantBlockBy: the creature that blocks (ValidCard$ / ValidBlocker$).
    ValidSelector blocker;
    /// AllMustBlock `MustBeBlockedByAll:<valid>`: only the creatures `blocker` selects must block the attacker.
    bool hasBlockerFilter = false;
    /// CantAttackUnless / CantBlockUnless: the cost to pay for each attacker / blocker.
    Cost cost;
    bool hasCost = false;
    /// `Cost$ X|Y|Z` whose SVar counts something on the board: the generic mana to pay is that SVar's value. Only set
    /// by the parse that is given the card's SVars.
    QString costVar;
    /// CantAttackUnless `RememberingAttacker$ True`: the cost is priced from each attacking creature (its own
    /// counters), not once from the source.
    bool rememberingAttacker = false;
    /// `costVar` is a `Remembered$CardCounters.<KIND|ALL>` SVar: price it from the attacker's counters.
    bool costFromAttacker = false;
    /// `Mode$ CantAttack,CantBlock`: the same ValidCard$ can't attack and can't block (`blocker` equals `attacker`).
    bool alsoCantBlock = false;
    /// Other modes in a combined `Mode$` (CantBeActivated, CantCrew, CantTransform): not enforced by the server,
    /// they stay manual and the combat part is applied on its own.
    QStringList manualModes;
    /// NeedsCompanions: which side needs the companions, how many other creatures declared in the same declaration, the
    /// selector they must match (`Creature` unless a color is named) and whether one must have greater power.
    bool needsAttackCompanions = false;
    bool needsBlockCompanions = false;
    int companionCount = 1;
    ValidSelector companionSelector;
    bool greaterPower = false;
    int minBlockers = 0;
    int maxBlockers = 0;
    bool hasMin = false; ///< Min$ present
    bool hasMax = false; ///< Max$ present
    /// BlockerCount from a printed sentence (`must be blocked by two or more / exactly one creature if able`): the
    /// count only binds when enough creatures are able to block.
    bool ifAble = false;
    bool minAll = false; ///< `Min$ All`: every creature able to block does so (Tromokratis)
    /// Target$ as written (who or what may be attacked), and the parsed DefenderBit mask when supported.
    QString defender;
    int defenderMask = AnyDefender;
    /// Target$ alternatives other than `You` (a permanent/planeswalker/battle ValidCard$-style selector, e.g.
    /// `Planeswalker.YouCtrl`, `Jace.YouCtrl`, `Card.Self`, `Permanent.OppCtrl`): matched against the attacked
    /// permanent's facts in defenderMatches(). Empty when Target$ is absent or only names `You`.
    QList<ValidSelector> defenderSelectors;
    /// CantAttack `Target$ Player.attackedBySourceThisTurn`: the attacker can't attack a player it (the source) has
    /// already declared an attack against this turn.
    bool targetAttackedBySourceThisTurn = false;
    /// AssignUnblocked `Optional$ True`: the attacker's controller may choose to assign as though unblocked.
    bool optional = false;
    /// Why the server can't use it (`param:IsPresent`, `selector:powerGE7`, `cost:...`), for the coverage report.
    QStringList reasons;

    [[nodiscard]] bool isSupported() const
    {
        return kind != None && reasons.isEmpty();
    }

    /// Reasons for a `powerLTX` style selector (or a ValidAttackerRelative$ variable) whose SVar in
    /// @p svars the server can't read: `Count$CardPower` (the source's own power), the hand size on CantAttack /
    /// CantBlock, any supported `Count$Valid` on CantBlockBy. Empty when there is none or it is fine.
    [[nodiscard]] QStringList unreadableX(const QMap<QString, QString> &svars) const;

    /// Parses a `Mode$` static; None for any other line. A `Mode$ Continuous` static whose only effect is
    /// `AddHiddenKeyword$ CARDNAME can't block.` (also `can't attack.` / `can't attack or block.`) reads as the
    /// matching CantBlock / CantAttack restriction on its `Affected$` creatures.
    static CombatRestriction parse(const ScriptAbility &ability);

    /// The same for a static printed on a card with @p svars, which also reads a counted cost (see costVar). An
    /// Effect's static has no such SVars to count from (its X was announced), so it uses the parse above.
    static CombatRestriction parse(const ScriptAbility &ability, const QMap<QString, QString> &svars);

    /// The restriction a hidden keyword text implies for the cards @p affected selects: `CARDNAME can't
    /// block.` is CantBlock, `CARDNAME can't attack.` CantAttack, `CARDNAME can't attack or block.` CantAttack with
    /// alsoCantBlock, `CARDNAME must be blocked if able.` MustBeBlocked and `All creatures able to block
    /// CARDNAME do so.` AllMustBlock and `CARDNAME can only attack alone.` OnlyAttackAlone. None for any other text
    /// (several keywords, `can't be blocked`, ...). Reusable by the Pump path (`KW.HIDDEN CARDNAME can't block.`).
    /// True for a hidden keyword text beyond the plain sentences: the NeedsCompanions forms and
    /// `MustBeBlockedByAll:<valid>[:text]` (printed `K:` lines that CardScript::parse writes as statics).
    static bool isCompanionOrFilteredKeyword(const QString &keywordText);

    static CombatRestriction fromHiddenKeyword(const QString &keywordText, const ValidSelector &affected);

private:
    static CombatRestriction parseImpl(const ScriptAbility &ability, const QMap<QString, QString> *svars);
};

/// The land selector of a `Landwalk:<ValidLand>[:reminder text]` keyword (`Landwalk:Forest`,
/// `Landwalk:Land.Snow`, `Landwalk:Land.nonBasic:Nonbasic land`) or of a basic `<Type>walk` keyword; empty when
/// @p keyword is neither (or names no land), and for `Landwalk:ChosenType` / `Landwalk:YourBasic`, which are
/// resolved from the board (the chosen type, the basics of the controller).
QString landwalkSelectorText(const QString &keyword);

} // namespace rules

#endif
