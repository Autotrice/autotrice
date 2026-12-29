// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_TRIGGER_MODE_H
#define COCKATRICE_RULES_TRIGGER_MODE_H

#include "card_script.h"
#include "trigger_spec.h"

#include <QHash>
#include <QList>
#include <QString>
#include <QStringList>

namespace rules
{

/// What the server knows about one occurrence of an event when it asks whether a parsed trigger waits for it.
struct TriggerContext
{
    int phase = -1;                      ///< Phase events: Cockatrice phase number that began
    int phaseCount = -1;                 ///< Phase events: this is the Nth time this phase began this turn; -1 unknown
    int mainPhaseCount = -1;             ///< Phase events: the Nth main phase (either one) this turn; -1 unknown
    bool controllerIsTurnPlayer = false; ///< Phase events: the watcher's controller is the turn player
    /// Drawn / LifeGained / LifeLost events: the player it happened to is the turn player (`Player.Active`).
    bool subjectIsTurnPlayer = false;
    /// Phase events: this is the first upkeep of the game (`FirstUpkeepThisGame$`), from the turn number and the
    /// per-turn phase tally.
    bool firstUpkeepThisGame = false;
    bool turnPlayerIsMonarch = false;         ///< Phase events: the turn player holds the monarch designation
    bool turnPlayerIsEnchanted = false;       ///< Phase events: the watcher enchants the turn player
    bool turnPlayerControlsEnchanted = false; ///< Phase events: the turn player controls what the watcher enchants
    bool turnPlayerIsChosen = false;          ///< Phase events: the turn player is the one the watcher chose
    bool turnPlayerIsRemembered = false;      ///< Phase events: the turn player is a player the effect remembered
    /// Phase events: the turn player owns the card the trigger is about (`Player.CardOwner`): the source itself or
    /// a card a delayed trigger carries.
    bool turnPlayerIsCardOwner = false;
    /// Phase events: the turn player controls a card the effect remembered (`Player.controlsCard.IsRemembered`),
    /// read only for an Effect's own trigger, which alone knows its remembered set.
    bool turnPlayerControlsRemembered = false;
    /// As above, for `Player.controlsCreature.IsRemembered_GE1`: the remembered card is a creature on the battlefield.
    bool turnPlayerControlsRememberedCreature = false;
    CardFacts facts;          ///< Entered / Dies / Attacks events: the card as the watcher sees it
    CardFacts attachedTarget; ///< Attached events: the permanent the source became attached to, as the watcher sees it
    /// Crewed events: the creature that crewed the Vehicle, as the watcher sees it (ValidCrew$). The Vehicle is
    /// `facts` (the event's subject).
    CardFacts crew;
    /// Crewed / BecomesCrewed events: how many creatures crewed the Vehicle.
    int crewCount = 0;
    bool firstTimeCrewed = false;  ///< BecomesCrewed events: the first crew of the turn (FirstTimeCrewed$)
    bool firstTimeSaddled = false; ///< BecomesSaddled events: the first saddle of the turn (FirstTimeSaddled$)
    /// Explores events: the card the exploring creature revealed (ValidExplored$), and whether one was revealed.
    CardFacts explored;
    bool exploredKnown = false;
    SpellFacts spell;                     ///< SpellCast events: the spell, with youControl set for the watcher
    bool casterIsController = false;      ///< SpellCast events: the watcher's controller cast the spell
    bool casterIsTurnPlayer = false;      ///< SpellCast events: the caster is the player whose turn it is
    bool casterIsEnchantedPlayer = false; ///< SpellCast events: the caster is the player the watcher (an Aura) enchants
    bool casterIsRemembered = false;      ///< SpellCast events: the watcher remembered the caster (`+!IsRemembered`)
    bool casterIsChosen = false;          ///< SpellCast events: the caster is the player the watcher chose
    bool turnPlayerKnown = false;  ///< SpellCast events: whose turn it is is known (casterIsTurnPlayer is meaningful)
    QList<SpellFacts> castHistory; ///< SpellCast events: spells the caster cast this turn up to this one
    bool spellTargetEvent =
        false; ///< SpellCast or AbilityActivated events: a target of the spell or ability was just chosen
    bool spellPaidEvent =
        false; ///< SpellCast events: the spell's cost was just paid (`ManaSpent` / `Kicked` ValidSA$ triggers only)
    SpellTargetFacts spellTarget;         ///< Target events: that target, as the watcher sees it
    bool spellOnlyTarget = false;         ///< Target events: the spell or ability has this target and can have no other
    QList<SpellTargetFacts> priorTargets; ///< Target events: the spell's or ability's earlier targets
    /// AbilityActivated events: the activator controlled the card the ability is on (`ValidSAonCard$ YouCtrl`).
    bool activatorIsSourceController = false;
    /// AbilityActivated events: the activation's mana provenance (`ValidSA$ ...ManaFromTreasure`), read from the
    /// paid ability token; unpaid or manual activations leave it unknown.
    bool activationPaidKnown = false;
    SpentProvenance activationSpentFrom;
    bool activationHostKnown = false;
    int activationHostId = -1;
    int activationHostZoneChanges = 0;
    /// BecomeMonarch events: the watcher's controller held the monarch designation as the turn began.
    bool watcherWasMonarchAtTurnStart = false;
    bool subjectIsController =
        false; ///< Drawn / LifeGained events: the player it happened to is the watcher's controller
    /// Drawn events: the player it happened to is the one the watcher (an Aura) enchants (`Card.OwnedBy
    /// Player.EnchantedBy`).
    bool subjectIsEnchantedPlayer = false;
    /// Drawn / LifeGained / LosesGame events: the player it happened to holds the monarch designation
    /// (`Player.isMonarch`).
    bool subjectIsMonarch = false;
    /// ... is a player an Effect remembered (`Player.IsRemembered`), read for an effect's own watcher.
    bool subjectIsRemembered = false;
    /// ... controls a card the Effect remembered (`Player.controlsCard.IsRemembered`).
    bool subjectControlsRemembered = false;
    /// ... controls a permanent matching the trigger's `controls<Type>...` qualifier, as facts. Left empty unless a
    /// spec of that watcher asks for it (the scan is the board walk).
    QList<CardFacts> subjectControlled;
    int drawNumber = -1; ///< Drawn events: this card is the Nth its drawer drew this turn; -1 unknown
    /// Drawn events: 1 for the first card its drawer drew in the current draw step, 0 for another card of that step,
    /// -1 outside a draw step (or unknown).
    int firstCardInDrawStep = -1;
    int priorLifeGained = -1; ///< LifeGained events: life the player gained earlier this turn (FirstTime$); -1 unknown
    bool sourceKnown = false; ///< BecomesTarget events: the targeting spell or ability's controller is known
    bool sourceIsController = false; ///< BecomesTarget events: the watcher's controller controls that source
    /// Taps / TapsForMana events: the player who tapped is known to be the turn player (`Player.Active`) or not
    /// (`Player.!Active`), when the offer could settle it.
    bool sourceTurnKnown = false;
    bool sourceIsTurnPlayer = false;
    /// Taps events: the tap came from declaring the permanent an attacker (`Attacker$ True` / `False`).
    bool tappedAsAttacker = false;
    /// Taps events: the tap paid a teamwork additional cost (`Teamwork$ True` / `False`).
    bool tappedForTeamwork = false;
    /// Scry events: `ToBottom$ True/False` judged from whether any card went to the bottom; -1 unknown.
    bool scryBottomKnown = false;
    int scryBottom = -1;
    /// FacesDilemma events: the modes were chosen at random (`AtRandom$`), for `Random$ True`.
    bool randomChoice = false;
    bool sourceIsSpell = false; ///< BecomesTarget events: that source is a spell on the stack, not an ability
    /// BecomesTarget events: the targeting spell's own card (types, subtypes), when the server could read it.
    bool sourceCardKnown = false;
    CardFacts sourceCard;
    /// BecomesTarget events: the source is an activated ability (not a triggered one) of its host card, whose facts
    /// sourceCard then carries when known. sourceIsWatcher: that host is the watcher itself (`Other` reads it).
    bool sourceIsActivated = false;
    bool sourceIsWatcher = false;
    bool targetIsPlayer = false;    ///< BecomesTarget events: the thing targeted is a player, not a permanent
    bool targetPlayerIsYou = false; ///< BecomesTarget events: that targeted player is the watcher's controller
    // ChangesZoneAll events: one batch of cards moved together from one zone to another.
    QString originZone;      ///< zone name the batch left ("table", "grave", ...)
    QString destinationZone; ///< zone name it arrived in
    /// ChangesZone (ZoneChanged): the spell resolved off the stack (`SpellResolved$ True`), rather than being countered
    /// or fizzling.
    bool spellResolved = false;
    QList<CardFacts> batch;  ///< each card as the watcher sees it (youControl, youOwn, isSource set)
    // Attacks events: what the attacker attacked, as the watcher's controller sees it.
    bool attackedKnown = false;          ///< the attacked player or planeswalker is known (a battle is not)
    bool attackedIsPlaneswalker = false; ///< a planeswalker, otherwise a player
    bool attackedIsBattle = false;       ///< a battle, which is neither a player nor a planeswalker
    bool attackedYours = false;       ///< the attacked player is the watcher's controller, or controls the planeswalker
    bool attackedIsMonarch = false;   ///< the attacked player holds the monarch designation
    bool attackedHasMostLife = false; ///< no other player has more life than the attacked player
    bool attackedHasMoreLifeThanYou = false; ///< the attacked player has more life than the watcher's controller
    bool attackedEnchantedByYou = false;     ///< the watcher (an Aura) enchants the attacked player
    bool attackedIsEffectSource = false;     ///< the attacked permanent is the watcher itself (`Card.EffectSource`)
    bool attackedIsPoisoned = false;         ///< the attacked player has poison counters (`Player.IsPoisoned`)
    bool attackedHasInitiative = false;      ///< the attacked player holds the initiative (`Player.hasInitiative`)
    QStringList attackedLifeHolds;           ///< the `life<op><X>` properties that hold for the attacked player
    bool attackAlone = false;                ///< the attacker is the only creature declared
    bool firstAttack = false;                ///< this is the attacker's first attack this turn (FirstAttack$)
    bool attackDifferentPlayers = false;     ///< another attacker hit a different player (AttackDifferentPlayers$)
    bool defendingPlayerPoisoned = false;    ///< the defending player has poison counters (DefendingPlayerPoisoned$)
    /// `AttackingPlayer$ Player.EnchantedBy`: the attacker's controller is the player the watcher (an Aura) enchants.
    bool attackerControllerIsEnchantedPlayer = false;
    /// AttackerUnblocked / AttackerBlocked events: the watcher's controller controls the attacker
    /// (`ValidAttackingPlayer$ You/Opponent`).
    bool attackerIsController = false;
    /// Attack events: the attacking player (-1 when the event names none).
    int attackerPlayerId = -1;
    /// AttackersDeclared / AttackersDeclaredOneTarget: every attacker of the same declaration (OneTarget: of the same
    /// attacked target), as the watcher sees them. ValidAttackersAmount$ counts the ones passing ValidAttackers$.
    QList<CardFacts> declared;
    /// What each of `declared` attacks, as the watcher sees it (same order). AttackedTarget$ keeps only the attackers
    /// whose target it accepts (#1995).
    QList<AttackTargets::Facts> declaredAttacked;
    /// AttackersDeclared / AttackersDeclaredOneTarget: the distinct players `declared` attacks (OneTarget: the one
    /// target). `PlayerCountDefinedTriggeredAttackedTargetAndYou$` names them, plus you. attackedPlayersKnown says
    /// the list is the declaration's (empty or not), not merely unread.
    QList<int> attackedPlayerIds;
    bool attackedPlayersKnown = false;
    /// AttackersDeclared events: the player who declared the attackers (`ControlledBy TriggeredAttackingPlayer`);
    /// -1 when the event does not say.
    int attackerControllerId = -1;
    // AttackerBlocked / AttackerBlockedByCreature events: `facts` is the attacker; this is the blocker.
    CardFacts blocker; ///< the blocker, with youControl / isSource set for the watcher
    /// AttackerBlocked events: every blocker of the attacker, with youControl / isSource set for the watcher
    /// (`ValidBlockerAmount$` counts the ones ValidBlocker$ passes).
    QList<CardFacts> blockers;
    // Blocks events: `facts` is the blocker and `blocker` holds the attacker it blocks (the other party of the pair).
    QString produced; ///< TapsForMana events: the mana letters the tap added
    /// TapsForMana events: the colour the watcher (the trigger's source) chose, for `Produced$ Chosen`.
    QString sourceChosenColor;
    bool sourceChosenKnown = false;
    // DamageDone events: `facts` is the damage source; these describe what it hit.
    bool damageToPlayer = false;    ///< the damaged thing is a player (otherwise a card, `damageTarget`)
    bool damageTargetYours = false; ///< damaged player is the watcher's controller
    /// DamageDone events: the damaged player owns the damage source (`TargetRelativeToSource$ Player.CardOwner`).
    bool damageTargetIsSourceOwner = false;
    /// DamageDone events: the damaged player is the one the watcher (an Aura) enchants (`Player.EnchantedBy`).
    bool damageTargetEnchantedBy = false;
    /// DamageDone events: the damaged player is one the watcher or its Effect remembered (`Player.IsRemembered`).
    bool damageTargetIsRemembered = false;
    /// DamageDone events: the damaged player is one the card that granted the trigger remembered
    /// (`Player.OriginalHostRemembered`).
    bool damageTargetIsOriginalHostRemembered = false;
    /// DamageDone events: the damaged player controls more lands than the watcher's controller
    /// (`Player.withMoreLandsThanYou`), read only when the land counts are known.
    bool damageTargetMoreLandsThanYou = false;
    /// DamageDone events: the damaged player's counters by kind (`Player.counters_<compare>_<type>`), known only
    /// when the player's counter list was read.
    bool damageTargetCountersKnown = false;
    QHash<QString, int> damageTargetCounters;
    /// DamageDone events: the damaged player attacked the watcher's controller during their own last turn
    /// (`Player.attackedYouTheirLastTurn`).
    bool damageTargetAttackedYouLastTurn = false;
    CardFacts damageTarget;    ///< damaged card, youControl / isSource set for the watcher
    bool damageCombat = false; ///< combat damage
    /// the damage event is the excess part of one hit (CR 120.4a): what an `ExcessDamage` trigger watches
    bool damageExcess = false;
    int damageAmount = 0;      ///< how much was dealt (DamageAmount$)
    bool destroyed = false;    ///< Dies events: the card was destroyed (CR 701.8), not sacrificed or put there
    bool causerKnown = false;  ///< Dies events: the player whose spell or ability destroyed it is known
    bool causerIsYou = false;  ///< Dies events: that player is the watcher's controller
    int counterTotal = 0;      ///< CounterAdded events: counters of that kind on the permanent with this one on
    QString counterType; ///< CounterAddedOnce / CounterAdded events: the kind of counter put on, as the server names it
    QStringList activationKinds; ///< AbilityActivated events: what the ability is ("Loyalty", "Boast", "PowerUp")
    int rolledResult = -1;       ///< RolledDie events: the number rolled; FlippedCoin: 1 won, 2 lost, 0 uncalled
    int rolledSides = 0;         ///< RolledDie events: sides of the die rolled
    int rollNumber = -1;         ///< RolledDie events: this is the Nth die the player rolled this turn; -1 unknown
    int lifeLostAmount = 0;      ///< LifeLost events: the life the player lost (LifeAmount$)
    bool clashWon = false;       ///< Clashed events: whether the player this event is about won the clash
    /// PayCumulativeUpkeep events: whether the expanded cumulative upkeep cost was paid (Paid$ True/False).
    bool upkeepPaid = false;
    bool firstTokenBatch = false; ///< TokenCreatedOnce: true for the creating player's first token batch this turn
    int expendBefore = 0;         ///< ManaExpend: mana spent casting spells this turn before paying this cost
    int expendAfter = 0;          ///< ManaExpend: mana spent casting spells this turn after paying this cost
    bool firstCombat = false;     ///< Phase events: this is the turn's first combat phase (FirstCombat$)
    bool originalControllerKnown = false; ///< ChangesController events: the controller before the change is known
    bool originalControllerIsYou = false; ///< ChangesController events: that controller is the watcher's controller
    int dayTime = 0;                      ///< DayTimeChanges events: the new state (1 day, 2 night)
    bool dayTimeKnown = false;            ///< DayTimeChanges events: dayTime is meaningful
};

/// The attacked-target facts of an Attacks / AttackersDeclared event, as @p context carries them.
[[nodiscard]] AttackTargets::Facts attackedFactsOf(const TriggerContext &context);
/// Whether the declaration's attacker at @p index attacks something @p attacks' AttackedTarget$ accepts (always, with
/// no AttackedTarget$). An attacker whose target the server did not describe is left out.
[[nodiscard]] bool declaredAttackerCounts(const AttacksSpec &attacks, const TriggerContext &context, int index);

/// How one server event kind is matched against a parsed TriggerSpec of that kind, and how the server gathers the
/// watchers and subject for it.
struct TriggerEventRule
{
    TriggerSpec::Event event = TriggerSpec::Event::None;
    /// True when the spec, which already matches `event` and is otherwise supported, also accepts this occurrence.
    bool (*matches)(const TriggerSpec &spec, const TriggerContext &context) = nullptr;
    bool subjectless = false; ///< no card moved (a phase began): only the context's phase fields are set
    /// How often one watcher's trigger is offered within one command's events.
    enum class Once
    {
        Never,        ///< once per event
        PerWatcher,   ///< once however many events match (one declaration, many attackers)
        PerSubject,   ///< once per subject card (an attacker blocked by several creatures)
        PerDefender,  ///< once per (attacking player, attacked player or planeswalker) however many attackers match
        PerTokenBatch ///< once per (watcher, trigger, token-creation batch, creator) for TokenCreatedOnce
    };
    Once once = Once::Never;
    bool subjectIsBlocker =
        false; ///< the subject is a declared blocker (live); the event's blocker slot holds the attacker it blocks
    bool subjectHasBlocker =
        false; ///< the event carries a blocker (TriggerEvent blocker fields) judged as TriggerContext::blocker
    bool subjectIsAttacker =
        false;                   ///< the subject is a declared attacker (live) and the context carries what it attacked
    bool subjectIsSpell = false; ///< the subject is a spell just put on a stack: the context carries its SpellFacts
    bool subjectIsBatch = false; ///< the subject is a batch of cards moved together: the context carries the batch
    bool subjectIsPlayer =
        false; ///< the subject is a player (drew, gained life): the context carries subjectIsController
    bool subjectIsLive = false; ///< the subject is a card still on a battlefield, read when the offer is made
    bool subjectIsDamage =
        false; ///< the subject is the source of damage; the event carries what it hit (TriggerEvent damage fields)
    bool subjectOwnedByController = false; ///< the subject card was in its controller's hand or library: its owner is
                                           ///< its controller (a cycled card)
    bool watchesLeavers = false;           ///< cards that left in the same command are watchers too
    QString defaultText;                   ///< offer annotation when the T: line has no TriggerDescription$
};

/// One `Mode$` of a Forge `T:` line: how TriggerSpec::parse reads it and which events it listens for. Each lives in
/// its own file under triggers/ and is registered with one line in TriggerModeRegistry's constructor.
struct TriggerMode
{
    QString name;     ///< stable id, normally the Mode$ value
    QStringList apis; ///< every Mode$ value this entry parses
    /// Fills @p spec from @p trigger. TriggerSpec::parse has already set `spec.mode`.
    void (*parse)(const ScriptAbility &trigger, TriggerSpec &spec) = nullptr;
    /// checkSupport also walks the Execute$ chain (the server can run it) rather than leaving it to the mode.
    bool checksChain = false;
    QList<TriggerEventRule> events; ///< server events this mode is offered for; empty for parse-only modes
};

class TriggerModeRegistry
{
public:
    static TriggerModeRegistry &instance();

    void add(TriggerMode mode);
    [[nodiscard]] const QList<TriggerMode> &modes() const
    {
        return entries;
    }
    /// The mode parsing Mode$ @p api, or nullptr (the trigger stays manual behind `trigger:<api>`).
    [[nodiscard]] const TriggerMode *find(const QString &api) const;
    /// The rule for server event @p event, or nullptr when no mode listens for it.
    [[nodiscard]] const TriggerEventRule *ruleFor(TriggerSpec::Event event) const;

private:
    TriggerModeRegistry();
    QList<TriggerMode> entries;
};

// One per mode file under triggers/.
void registerChangesZoneTrigger(TriggerModeRegistry &registry);
void registerPhaseTrigger(TriggerModeRegistry &registry);
void registerAttacksTrigger(TriggerModeRegistry &registry);
void registerAttackersDeclaredTrigger(TriggerModeRegistry &registry);
void registerAttackerBlockedTrigger(TriggerModeRegistry &registry);
void registerAttackerBlockedByCreatureTrigger(TriggerModeRegistry &registry);
void registerAttackerUnblockedTrigger(TriggerModeRegistry &registry);
void registerSpellCastTrigger(TriggerModeRegistry &registry);
void registerDamageDoneTrigger(TriggerModeRegistry &registry);
void registerDrawnTrigger(TriggerModeRegistry &registry);
void registerTapsTrigger(TriggerModeRegistry &registry);
void registerUntapsTrigger(TriggerModeRegistry &registry);
void registerLifeGainedTrigger(TriggerModeRegistry &registry);
void registerLifeLostTrigger(TriggerModeRegistry &registry);
void registerBecomesTargetTrigger(TriggerModeRegistry &registry);
void registerFinalChapterTrigger(TriggerModeRegistry &registry);
void registerChangesZoneAllTrigger(TriggerModeRegistry &registry);
void registerDiscardedTrigger(TriggerModeRegistry &registry);
void registerCycledTrigger(TriggerModeRegistry &registry);
void registerAbilityCastTrigger(TriggerModeRegistry &registry);
void registerBlocksTrigger(TriggerModeRegistry &registry);
void registerSacrificedTrigger(TriggerModeRegistry &registry);
void registerExploitedTrigger(TriggerModeRegistry &registry);
void registerTapsForManaTrigger(TriggerModeRegistry &registry);
void registerTurnFaceUpTrigger(TriggerModeRegistry &registry);
void registerUnlockDoorTrigger(TriggerModeRegistry &registry);
void registerCommitCrimeTrigger(TriggerModeRegistry &registry);
void registerFullyUnlockTrigger(TriggerModeRegistry &registry);
void registerBecomeMonstrousTrigger(TriggerModeRegistry &registry);
void registerAlwaysTrigger(TriggerModeRegistry &registry);
void registerLibraryLookTriggers(TriggerModeRegistry &registry);
void registerLandPlayedTrigger(TriggerModeRegistry &registry);
void registerCounterAddedOnceTrigger(TriggerModeRegistry &registry);
void registerRingTemptsTrigger(TriggerModeRegistry &registry);
void registerTransformedTrigger(TriggerModeRegistry &registry);
void registerCounterAddedTrigger(TriggerModeRegistry &registry);
void registerClashedTrigger(TriggerModeRegistry &registry);
void registerRolledDieTrigger(TriggerModeRegistry &registry);
void registerFlippedCoinTrigger(TriggerModeRegistry &registry);
void registerTokenCreatedTriggers(TriggerModeRegistry &registry);
void registerManaExpendTrigger(TriggerModeRegistry &registry);

} // namespace rules

#endif
