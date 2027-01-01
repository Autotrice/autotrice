// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_TRIGGER_SPEC_H
#define COCKATRICE_RULES_TRIGGER_SPEC_H

#include "card_script.h"
#include "static_condition.h"
#include "trigger_attacks.h"
#include "trigger_self_state.h"
#include "trigger_spellcast.h"
#include "triggers/damage_done.h"
#include "valid_selector.h"
#include "zone_words.h"

#include <QStringList>

namespace rules
{

/// What a Forge `T:` line waits for, as far as the server understands it. Parsed once per line; `unsupported`
/// holds the stable reasons (`trigger:<Mode>`, `trigger-zone:...`, `trigger-valid:...`, `trigger-param:...`) that
/// keep the trigger manual. The Execute$ chain is checked separately.
/// The Forge zone names a `T:` line watches from: its `TriggerZones$` list, or, when it writes none, the single
/// `EffectZone$` zone. Empty when the line names neither (the battlefield). Every place that decides where a trigger is
/// active reads it, so a watcher is looked for where its line's zone check will accept it.
QStringList triggerZoneNames(const ScriptAbility &trigger);

struct TriggerSpec
{
    enum class Event
    {
        None,        ///< not an event the server can see
        Entered,     ///< a card entered the battlefield
        Dies,        ///< a card went from the battlefield to a graveyard
        ZoneChanged, ///< a card changed zones (other Origin$ / Destination$ combinations; triggers/changes_zone.cpp)
        Phase,       ///< a turn phase or step began
        Attacks,     ///< a creature was declared as an attacker (Mode$ Attacks)
        AttackersDeclared, ///< the attackers were confirmed (once per declaration; triggers/attackers_declared.cpp)
        DoorUnlocked,      ///< a Room's door was unlocked: it entered cast as that half, or was switched to it
                           ///< (triggers/unlock_door.cpp)
        AttackersDeclaredOneTarget, ///< the attackers were confirmed, once per attacked player or planeswalker
                                    ///< (triggers/attackers_declared.cpp)
        AttackerBlocked,            ///< an attacker became blocked (once per attacker; triggers/attacker_blocked.cpp)
        AttackerBlockedByCreature,  ///< one blocker was declared for an attacker
                                    ///< (triggers/attacker_blocked_by_creature.cpp)
        AttackerUnblocked,          ///< an attacker was left unblocked (triggers/attacker_unblocked.cpp)
        SpellCast,                  ///< a card was cast from a hand or command zone (trigger_spellcast.h)
        DamageDone,                 ///< a card dealt damage to a player or a permanent (triggers/damage_done.h)
        Drawn,                      ///< a player drew a card (the card is never named; triggers/drawn.cpp)
        Taps,                       ///< a permanent became tapped (triggers/taps.cpp)
        Untaps,                     ///< a permanent became untapped (triggers/untaps.cpp)
        LifeGained,                 ///< a player's life total went up (triggers/life_gained.cpp)
        LifeLost,                   ///< a player's life total went down (triggers/life_lost.cpp)
        PayLife,                    ///< a player paid life as a cost (trigger_mode.cpp; the amount is LifeAmount)
        Foretell,                   ///< a player foretold a card: exiled it face down from hand (trigger_mode.cpp)
        CollectEvidence, ///< a player collected evidence: exiled graveyard cards for a cost (trigger_mode.cpp)
        BecomesTarget, ///< a permanent became the target of a spell or ability on a stack (triggers/becomes_target.cpp)
        ChapterResolved,  ///< a Saga's final chapter ability resolved (Mode$ AbilityResolves;
                          ///< triggers/final_chapter.cpp)
        ChapterTriggered, ///< a Saga's final chapter was offered (Mode$ AbilityTriggered; triggers/final_chapter.cpp)
        Discarded,        ///< a card was discarded from a hand by an effect or cycling (triggers/discarded.cpp)
        DiscardedAll,     ///< one or more cards discarded together by one player (triggers/discarded.cpp)
        ChangesZoneAll,   ///< one or more cards moved together between zones (triggers/changes_zone_all.cpp)
        Cycled,           ///< a card was cycled: discarded from a hand for its Cycling cost (triggers/cycled.cpp)
        Blocks,      ///< a creature was declared as a blocker, once per (blocker, attacker) pair (triggers/blocks.cpp)
        Sacrificed,  ///< a permanent was sacrificed by an effect or a mana ability's cost (triggers/sacrificed.cpp)
        TapsForMana, ///< a permanent was tapped for mana through the server's mana path (triggers/taps_for_mana.cpp)
        BecomeMonstrous,  ///< a permanent became monstrous (triggers/become_monstrous.cpp)
        Mutates,          ///< a permanent was merged with another card through mutate (trigger_mode.cpp)
        TurnFaceUp,       ///< a face-down permanent on a battlefield was turned face up (triggers/turn_face_up.cpp)
        Scry,             ///< a player scried (triggers/library_look.cpp)
        Surveil,          ///< a player surveilled (triggers/library_look.cpp)
        LandPlayed,       ///< a land was played as a land drop (triggers/land_played.cpp)
        CounterAddedOnce, ///< counters of one kind were put on a permanent (triggers/counter_added_once.cpp)
        RingTempts,       ///< the Ring tempted a player; the subject is the creature chosen as Ring-bearer
                          ///< (triggers/ring_tempts.cpp)
        RingTemptsPlayer, ///< the Ring tempted a player, whether or not they chose a Ring-bearer (no ValidCard$;
                          ///< triggers/ring_tempts.cpp)
        Transformed,  ///< a double-faced permanent on a battlefield turned to its other face (triggers/transformed.cpp)
        CounterAdded, ///< one counter was put on a permanent, noted once per counter (triggers/counter_added.cpp)
        CounterRemovedOnce, ///< counters of one kind were removed from a permanent (triggers/counter_added_once.cpp)
        CounterRemoved,     ///< one counter was removed from a permanent, noted once per counter (same file)
        ExhaustActivated,   ///< a player activated an exhaust ability (Mode$ AbilityCast; triggers/ability_cast.cpp)
        AbilityActivated,   ///< a player put an activated ability (not a mana ability) on a stack (Mode$ AbilityCast;
                            ///< same file); the subject is the ability's source
        AbilityTriggered,   ///< a permanent's own triggered ability was put on a stack by an attack or an entering
                            ///< (Mode$ AbilityTriggered, general form; triggers/final_chapter.cpp); the subject is
                            ///< the permanent the ability is on
        Clashed,            ///< a player clashed and the outcome is known (CR 701.30; triggers/clashed.cpp)
        Exploited,          ///< a creature was sacrificed to an exploit ability (CR 702.110; triggers/exploited.cpp)
        RolledDie,          ///< a player rolled a die (Mode$ RolledDie; triggers/rolled_die.cpp)
        RolledDieOnce,      ///< a player rolled one or more dice together, one event per roll (same file)
        FlippedCoin,        ///< a player flipped a coin (Mode$ FlippedCoin; triggers/flipped_coin.cpp)
        CommitCrime,  ///< a player committed a crime: targeted an opponent or their things (triggers/commit_crime.cpp)
        FullyUnlock,  ///< a Room had its second door unlocked (triggers/fully_unlock.cpp)
        TokenCreated, ///< a token permanent was created on a battlefield (triggers/token_created.cpp)
        TokenCreatedOnce, ///< one or more matching tokens were created together on a battlefield (same file)
        ManaExpend,       ///< a player's mana spent casting spells this turn reached N (triggers/mana_expend.cpp)
        DungeonCompleted, ///< a player completed a dungeon: the dungeon left and its name is on the player
                          ///< (designation_handler.cpp notes it; the mode is in trigger_mode.cpp)
        Attached,         ///< a card became attached to a permanent (Aura/Equipment/Fortification; the mode is in
                          ///< trigger_mode.cpp, noted by Server_AbstractPlayer::cmdAttachCard)
        Crewed,           ///< a creature crewed a Vehicle (the Vehicle is the subject; trigger_mode.cpp)
        BecomesCrewed,    ///< a Vehicle became crewed (trigger_mode.cpp)
        /// A creature saddled a Mount or crewed a Vehicle (the Mount or Vehicle is the subject, ValidCrew$ the
        /// creature; trigger_mode.cpp).
        Saddled,
        /// A Mount became saddled (trigger_mode.cpp).
        BecomesSaddled,
        /// A creature stationed a Spacecraft (the Spacecraft is the subject, ValidCrew$ the creature;
        /// trigger_mode.cpp).
        Stationed,
        /// A creature was devoured (the devoured card is the subject; trigger_mode.cpp).
        Devoured,
        /// A player gave a gift promised as a spell was cast (CR 702.174; trigger_mode.cpp).
        GiveGift,
        Exerted, ///< a permanent became exerted (attack exert or an exert cost; trigger_mode.cpp)
        /// A cumulative upkeep was paid or not paid (the expanded `K:Cumulative upkeep` link; trigger_mode.cpp).
        PayCumulativeUpkeep,
        Explores,       ///< a creature explored (trigger_mode.cpp; the revealed card is ValidExplored$)
        Proliferate,    ///< a player proliferated (trigger_mode.cpp)
        SpellCopy,      ///< a spell was copied (trigger_mode.cpp)
        BecomeMonarch,  ///< a player became the monarch (trigger_mode.cpp)
        Adapt,          ///< a permanent adapted (a PutCounter with Adapt$; trigger_mode.cpp)
        BecomeRenowned, ///< a creature became renowned (K:Renown; trigger_mode.cpp)
        /// A permanent championed a card (CR 702.72): the champion is the subject, the exiled card is `explored`
        /// (ValidCard$); the server derives it from the champion's own exile resolve (server_trigger_offers.cpp).
        Championed,
        LosesGame,         ///< a player lost (conceded) the game (trigger_mode.cpp)
        FacesDilemma,      ///< a player faced a dilemma: chose modes for a spell or ability (trigger_mode.cpp)
        ChangesController, ///< a permanent on a battlefield changed controller (trigger_mode.cpp)
        TurnBegin,         ///< a turn began (trigger_mode.cpp)
        Shuffled,          ///< a player shuffled their library (trigger_mode.cpp)
        DayTimeChanges,    ///< day became night or night became day (trigger_mode.cpp)
        Vote,              ///< the players finished a vote; the offer records who voted with whom (trigger_mode.cpp)
        PhaseIn,           ///< a phased-out permanent phased in (server_phasing.cpp)
        PhaseOut,          ///< a permanent phased out (server_phasing.cpp)
        PhaseOutAll,       ///< one or more permanents phased out together, once per watcher (server_phasing.cpp)
        Unattached,        ///< a card became unattached from a permanent (Server_Card::setParentCard)
        Fight,             ///< a creature fought (fight_handler.cpp)
        FightOnce,         ///< one or more creatures fought, once per watcher (fight_handler.cpp)
        Investigated,      ///< a player investigated (fixed_tokens_handler.cpp)
        ManifestDread,     ///< a player manifested dread (manifest_handler.cpp)
        SearchedLibrary,   ///< a player searched a library (library_search_handler.cpp)
        Connives,          ///< a creature connived (connive_handler.cpp)
        Discover,          ///< a player discovered (discover_handler.cpp)
        Countered,         ///< a spell or ability was countered (server_card_effects.cpp Step::Counter)
        State,             ///< a state trigger's condition may hold (CR 603.8; triggers/always.cpp)
        BecomesPlotted,    ///< a card became plotted (CR 702.170; trigger_mode.cpp; the plotted card is the subject)
        DamagePrevented,   ///< damage that would be dealt to a player was prevented (Mode$ DamagePreventedOnce;
                           ///< trigger_mode.cpp; the amount is what was prevented)
    };
    enum class PlayerFilter
    {
        Any,
        You,
        Opponent,
        Monarch, ///< Phase triggers: `Player.isMonarch`, the player whose phase it is holds the monarch designation
        EnchantedPlayer,     ///< Phase triggers: `Player.EnchantedBy`, the player the source enchants
        EnchantedOpponent,   ///< Phase triggers: `Opponent.EnchantedBy`, that player when an opponent of the controller
        EnchantedController, ///< Phase triggers: `Player.EnchantedController`, who controls the enchanted permanent
        Remembered, ///< Phase triggers of an Effect: `Player.IsRemembered`, a player the effect remembered (F3-10)
        ControlsRememberedCard, ///< Phase triggers of an Effect: `Player.controlsCard.IsRemembered`, the turn player
                                ///< controls a card the effect remembered
        ControlsRememberedCreature, ///< `Player.controlsCreature.IsRemembered_GE1`: controls a remembered creature
        Chosen,                     ///< Phase triggers: `Player.Chosen`, the player the source chose as it entered
        CardOwner ///< `Player.CardOwner`: the owner of the card the event or the delayed trigger is about
    };

    /// A player a trigger-level key names (`OptionalDecider$`, `TriggerController$`).
    enum class TriggerPlayer
    {
        Watcher,                   ///< the watcher's controller (the default, and `You`)
        TriggeredCardController,   ///< the controller of the card the event is about
        TriggeredSourceController, ///< the controller of the object that dealt the damage (`TriggeredSourceController`)
        TriggeredPlayer,           ///< the player the event happened to (Phase: the turn player)
        TriggeredActivator,        ///< the player who cast the spell or tapped the permanent (`TriggeredActivator`)
        TriggeredOriginalController ///< ChangesController: the controller the permanent had before the change
    };

    /// Once/All batch variants (AttackerBlockedOnce, TapAll, MilledAll, ...): several events of one command are one
    /// offer, either per watcher or per player the events happened to.
    enum class BatchScope
    {
        None,
        Watcher,
        Player
    };

    Event event = Event::None;
    BatchScope batchScope = BatchScope::None; ///< None: one offer per event, as the event rule says
    int phase = -1; ///< Phase triggers: Cockatrice phase number (Upkeep 1, Draw 2, Main1 3, BeginCombat 4, EndCombat 8,
                    ///< Main2 9, End 10)
    int secondPhase = -1; ///< Phase triggers: Main2 when `Phase$ Main` names both main phases (`phase` is Main1)
    PlayerFilter player = PlayerFilter::Any; ///< Phase triggers: `ValidPlayer$`, whose phase it is
    /// Event triggers: a `+Active` / `+!Active` qualifier on `ValidPlayer$` (1: only the turn player, -1: only
    /// someone else, 0: either), which the event's context answers beside the base filter.
    int playerActive = 0;
    /// Every mode: a `controls<Type>...` qualifier on `ValidPlayer$` (controlsArtifact.namedWedding Ring): a
    /// permanent the event player must control, judged against the board facts the event lists.
    ValidSelector playerControls;
    /// Phase triggers: a `!IsRemembered` qualifier on `ValidPlayer$` (Hold the Perimeter's "each other player's
    /// first upkeep"): the event player must not be one the source remembers.
    bool playerNotRemembered = false;
    /// FacesDilemma: `Random$ True`, only a dilemma whose modes were chosen at random.
    bool randomOnly = false;
    /// Taps triggers: `Attacker$ True` only when the tap came from declaring the permanent an attacker, `False` only
    /// when it did not (1 / -1); 0 for either.
    int tapAttacker = 0;
    /// Taps triggers: `Teamwork$ True` only when the tap paid a teamwork cost, `False` only when it did not (1 / -1).
    int tapTeamwork = 0;
    /// Scry triggers: `ToBottom$ True` only when at least one card went to the bottom, `False` only when none did
    /// (1 / -1); 0 for either.
    int lookToBottom = 0;
    int phaseCount = 0; ///< Phase triggers: `PhaseCount$ N`, only the Nth such phase of the turn; 0 for every one
    /// Phase triggers: `FirstUpkeepThisGame$ True`, only the game's first upkeep (the server keeps the count).
    bool firstUpkeepThisGame = false;
    /// Phase triggers: every parameter is one the server can judge (the Execute$ chain is checked separately).
    bool phaseReady = false;
    /// LifeGained triggers: `FirstTime$ True`, only the first time its player gains life each turn.
    bool firstTime = false;
    /// Phase triggers: `FirstCombat$ True`, only the first combat phase of the turn.
    bool firstCombat = false;
    /// ChangesController triggers: `ValidOriginalController$` against the controller the permanent had before the
    /// change (`You` is the watcher's controller).
    PlayerFilter originalController = PlayerFilter::Any;
    /// DayTimeChanges triggers: `NewDayTime$` as Server_Game::DayTime (1 day, 2 night); 0 for either.
    int newDayTime = 0;
    /// Discarded: `ValidCause$ SpellAbility[.YouCtrl|.OppCtrl]`, the spell or ability that made the discard. The
    /// server knows its controller when an effect discards (false: the cause is not read).
    bool validCauseSpellAbility = false;
    PlayerFilter validCausePlayer = PlayerFilter::Any; ///< ... and whose it must be, against the watcher's controller
    bool notFirstLand = false; ///< LandPlayed triggers: only a land that was not its player's first land play this turn
    int drawNumber = 0; ///< Drawn triggers: only the Nth card its drawer drew this turn (`Number$ N`); 0 for every draw
    /// Drawn triggers: `FirstCardInDrawStep$ True` (only the first card its drawer draws in a draw step) or `False`
    /// (every card but that one). The server knows the ordinal within the draw step from the turn history.
    enum class DrawStepFilter
    {
        Any,
        First,
        NotFirst
    };
    DrawStepFilter drawStep = DrawStepFilter::Any;
    /// Every mode: the intervening-if gate (CR 603.4), parsed once in TriggerSpec::parse from `CheckSVar$` /
    /// `SVarCompare$`, `IsPresent$` / `PresentCompare$` / `PresentZone$` and `Condition$`. `gate.conditional` is false
    /// for an ungated trigger. The server tests it when the offer is made; an unsupported gate adds
    /// `trigger-param:<Mode>.<Key>` reasons. Whether the face's SVars can be read is judged where they are known
    /// (checkSupport).
    StaticCondition gate;
    /// Every mode: `ResolvingCheck$ <key>` named one gate expression to judge again as the trigger resolves (the
    /// intervening "if"), rather than the whole gate. Empty when it named no single expression (`True` rechecks the
    /// whole gate, `False` nothing).
    QString resolvingCheckKey;
    /// That one expression, taken from `gate`: the resolver judges only it. Conditional only when
    /// resolvingCheckKey is set and the gate holds that expression.
    StaticCondition resolvingGate;
    /// ChangesZone (Entered / Dies / ZoneChanged): `Phase$` as Cockatrice phase numbers, the phases the game may be in
    /// when the card moves (a comma list, an `A->B` range or one step; triggers/changes_zone.cpp). Empty: any phase.
    QList<int> eventPhases;
    /// Every mode: `TriggerZones$` as the server's zone names ("table", "grave", "command"); empty when absent, which
    /// means the battlefield only. A card in one of these zones is a watcher for this trigger.
    QStringList watchZones;
    /// Every mode: `NoResolvingCheck$ True`, the intervening-if is judged when the trigger is put on the stack only
    /// and not again as it resolves.
    bool noResolvingCheck = false;
    /// Every mode but a Saga chapter: `ActivationLimit$ N`, the trigger is offered at most N times in a turn (0: no
    /// limit). The server counts the offers on the watcher per turn (see activationKey).
    int activationLimit = 0;
    /// Every mode: `GameActivationLimit$ N`, the trigger is offered at most N times in the whole game (0: no limit),
    /// counted on the watcher under the same activationKey but an epoch no turn change clears
    /// (Server_Card::kGameEpoch).
    int gameActivationLimit = 0;
    /// Every mode: `BoonAmount$ N` on a trigger a boon Effect carries: the boon offers N times before it is spent
    /// (0: absent or not a count). Read by EffectStaticSpec as the boon's count; the trigger itself runs normally.
    int boonAmount = 0;
    /// The key under which a watcher counts offers of its @p triggerIndex-th trigger (Server_Card::addActivation); it
    /// sits above every activated-ability index, so the two never share a count.
    static constexpr int kActivationKeyBase = 100000;
    static int activationKey(int triggerIndex)
    {
        return kActivationKeyBase + triggerIndex;
    }
    /// Every mode: `ResolvedLimit$ N`, "do this only once each turn" (N times): the trigger may be offered and
    /// resolved while fewer than N of its resolutions have happened this turn. The server counts resolutions only (a
    /// declined offer is not one) on the watcher under resolvedKey, which is disjoint from activationKey.
    int resolvedLimit = 0;
    static constexpr int kResolvedKeyBase = 200000;
    /// Count$ResolvedThisTurn: the same count for the source's @p abilityIndex-th activated ability.
    static int resolvedAbilityKey(int abilityIndex)
    {
        return 300000 + abilityIndex;
    }
    static int resolvedKey(int triggerIndex)
    {
        return kResolvedKeyBase + triggerIndex;
    }
    /// Count$ResolvedThisTurn: the trigger whose count @p triggerIndex shares. A `Secondary$ True` line is the other
    /// half of one printed ability (Sahir's damage and life-loss halves), so it counts under the first earlier line
    /// that runs the same Execute$ SVar; every other line counts under its own index.
    static int resolvedCountIndex(const QList<ScriptAbility> &triggers, int triggerIndex)
    {
        const auto isSecondary = [](const ScriptAbility &line) {
            return line.param(QStringLiteral("Secondary")).trimmed() == QLatin1String("True");
        };
        if (triggerIndex < 0 || triggerIndex >= triggers.size() || !isSecondary(triggers.at(triggerIndex))) {
            return triggerIndex;
        }
        const QString execute = triggers.at(triggerIndex).param(QStringLiteral("Execute")).trimmed();
        for (int i = 0; i < triggerIndex; ++i) {
            if (!isSecondary(triggers.at(i)) && triggers.at(i).param(QStringLiteral("Execute")).trimmed() == execute) {
                return i;
            }
        }
        return triggerIndex;
    }
    /// Phase: the werewolf transform conditions (`WerewolfTransformCondition$` / `WerewolfUntransformCondition$`),
    /// judged by the server from the previous turn's spells.
    enum class WerewolfCondition
    {
        None,
        NoSpellsLastTurn,
        TwoSpellsLastTurn
    };
    WerewolfCondition werewolf = WerewolfCondition::None;
    /// Phase: `CheckDefinedPlayer$`, an intervening "if" about who holds a designation.
    enum class DesignationCondition
    {
        None,
        YouAreMonarch,
        OpponentIsMonarch,
        YouHaveInitiative,
        YouHaveMostLife, ///< `You.withMostLife`: no other player has more life
        /// `You.committedCrimeThisTurn`: the watcher's controller committed a crime this turn (CR 700.13), the turn
        /// history's per-player count the CommitCrime trigger also reads.
        YouCommittedCrimeThisTurn,
        /// `Player.withMostType<Type>Only`: one player controls strictly more permanents of `designationType` than
        /// each other player (the type is in TriggerSpec::designationType).
        PlayerWithMostType,
        /// `TriggeredDefender.withMostLife`: no other player has more life than the attacked player.
        DefenderHasMostLife,
        /// `Player.OpponentOf TriggeredAttackingPlayer+!Defending` (AttackersDeclared): the attacking player has an
        /// opponent this declaration does not attack.
        AttackerHasUnattackedOpponent,
        /// `Player.IsRemembered+counters_<compare>_<type>` (an Effect's Always line): a player the Effect remembers
        /// has that many `designationType` counters (designationCompare).
        RememberedPlayerCounters
    };
    DesignationCondition designation = DesignationCondition::None;
    /// PlayerWithMostType: the type (or selector word) counted, as Forge writes it after `withMostType`.
    QString designationType;
    /// RememberedPlayerCounters: how many counters the remembered player must have.
    ConditionCompare designationCompare;
    /// Phase: `Revolt$ True`, an intervening "if" that a permanent you controlled left the battlefield this turn;
    /// the server judges it from the turn history when the phase begins. (`Delirium$ True` rides the central gate.)
    bool revolt = false;
    /// Every mode: `IsPresent$ Card.Self` / `Card.StrictlySelf` with `PresentZone$ Command` or `Exile`, as the server's
    /// zone name ("command", "rfg"): the source must be in that zone, when offered and again when it resolves.
    QString selfZone;
    /// True when a card sitting in @p zone (a server zone name) can set this trigger off.
    bool watchesFrom(const QString &zone) const
    {
        return watchZones.isEmpty() ? zone == QLatin1String(ZoneNames::TABLE) : watchZones.contains(zone);
    }
    /// SpellAbilityCast: the trigger is also set off by an activated ability (`event` stays SpellCast for the spell).
    Event alsoEvent = Event::None;
    bool requiresXCost = false; ///< `HasXManaCost$ True`: only a spell or ability with {X} in its cost counts
    bool selfOnly = false;      ///< `ValidCard$ Card.Self` exactly: only the card itself can set it off
    ValidSelector validCard;    ///< `ValidCard$`, judged against the card that entered or died
    /// Attached: `ValidSource$` (the card that became attached) and `ValidTarget$` (the permanent it attached to, read
    /// as validCard above). anyAttachedSource / anyAttachedTarget are true when the selector is absent: every card
    /// matches then (an empty ValidSelector matches nothing).
    ValidSelector validSource;
    bool anyAttachedSource = true;
    bool anyAttachedTarget = true;
    /// Unattached: `ValidAttachment$` (the subject, judged like ValidCard$) and `ValidObject$` (the permanent it
    /// became unattached from, read as the Attached modes read the host). any* is true when the selector is absent.
    ValidSelector validAttachment;
    bool anyAttachment = true;
    ValidSelector validObject;
    bool anyObject = true;
    /// Explores: `ValidExplored$`, judged against the card the exploring creature revealed. anyExplored is true when
    /// the trigger names none (every reveal matches, and an explore that revealed nothing still counts).
    ValidSelector validExplored;
    bool anyExplored = true;
    /// BecomesCrewed: `FirstTimeCrewed$ True` (only the first crew of the turn) and `ValidCrewAmount$` (how many
    /// creatures crewed it: a bare number is EQ, a `GE2`-style text is that compare).
    bool firstTimeCrewed = false;
    bool hasCrewAmount = false;
    ConditionCompare crewAmount;
    /// Saddled / Stationed: `ValidCrew$`, judged against the creature that saddled, crewed or stationed (the same
    /// crew facts Crewed reads). anyCrew is true when the trigger names none: every creature matches.
    ValidSelector validCrew;
    bool anyCrew = true;
    /// BecomesSaddled: `FirstTimeSaddled$ True`, only the first time the Mount became saddled this turn.
    bool firstTimeSaddled = false;
    TriggerSelfState selfState; ///< ChangesZone: `IsSaddled` / `wasCastByYou` lifted out of `ValidCard$`
    /// Destroyed: only a Dies event whose card was destroyed (a Destroy effect, lethal damage or deathtouch) offers it,
    /// not a sacrifice, zero toughness or the legend rule (#2269, CR 701.8).
    bool destroyedOnly = false;
    /// Destroyed: `ValidCauser$ Player.Opponent` / `Player.You`, whose spell or ability destroyed it. 0 any.
    enum class Causer
    {
        Any,
        Opponent,
        You
    };
    Causer causer = Causer::Any;
    /// ChangesZone: `NotThisAbility$ True`, the card did not change zone because of this trigger's own ability
    /// (Kodama of the East Tree: the permanent its effect put onto the battlefield does not set it off again).
    bool notThisAbility = false;
    bool staticCleanup = false; ///< Any chain-checked mode: `Static$ True` bookkeeping (a Cleanup-only chain, checked
                                ///< by checkTrigger); never offered
    bool staticRuns = false;    ///< M1-2: a `Static$ True` line of an event the server runs at the end of the command
                                ///< (Phase, SpellCast, LandPlayed, zone changes, damage, counters). Whether this line's
                                ///< chain asks nothing is staticTriggerRuns; the server then lifts staticCleanup.
    ValidSelector
        validBlocker; ///< AttackerBlocked / AttackerBlockedByCreature: `ValidBlocker$`, judged against the blocker
    ValidSelector validBlocked; ///< Blocks / AttackerBlockedByCreature: `ValidBlocked$`, judged against the blocked
                                ///< attacker
    /// AttackerBlocked: `ValidBlockerAmount$` (a literal `GE2`-style compare) against how many of the attacker's
    /// blockers pass `ValidBlocker$`.
    bool hasBlockerAmount = false;
    ConditionCompare blockerAmount;
    /// AttackerUnblocked: `ValidDefender$`, the attacked player or planeswalker, with the words `Attacked$` uses.
    AttackTargets validDefender;
    bool staticMana =
        false; ///< TapsForMana: `Static$ True`, a triggered mana ability the mana path resolves at once (never offered)
    QString produced; ///< TapsForMana: `Produced$` mana letters (WUBRGC) the tap must have added; empty for any
    /// TapsForMana: `Produced$ Chosen` / `ChosenColor`: the tap must have added the colour the trigger's source chose.
    bool producedChosen = false;
    /// ManaAdded: `ValidSA$` names the ability that added the mana: 1 a mana ability, -1 `!ManaAbility` (a
    /// stack-resolved Mana effect), 0 either. TapsForMana is always a mana ability.
    int manaAbilityFilter = 0;
    /// SpellCast / AbilityActivated triggers: `TargetsValid$`, judged against each target as it is chosen.
    TargetsFilter targetsValid;
    bool hasTargetsValid = false;
    /// SpellCast / AbilityActivated triggers: `IsSingleTarget$ True`: offered only when the spell or ability has
    /// exactly one target and can have no other (with TargetsValid$ or on its own, as Forge reads it).
    bool singleTarget = false;
    QString
        activationKind; ///< AbilityActivated: `ValidSA$ Activated.<kind>` ("Loyalty", "Boast", "PowerUp"); empty: any
    bool activationFromBattlefield = false; ///< AbilityActivated: only an ability of a permanent counts
    /// AbilityActivated: mana abilities count too (CS10: no `ValidSA$`, or `Activated` without `!ManaAbility`); the
    /// server raises the event for them from the tap, with the kind "ManaAbility".
    bool activationIncludesMana = false;
    int activationTapCost = 0; ///< AbilityActivated: 1 `hasTapCost`, -1 `!hasTapCost`, 0 either
    /// AbilityActivated: further kinds the ability must have ("Exhaust", "SacrificedToPay", "CountersRemovedToPay2").
    QStringList activationAlsoKinds;
    /// AbilityActivated / SpellAbilityCast ValidSA$ : mana provenance props the payment must satisfy
    /// (`ManaFromTreasure`, `ManaFromArtifact`, `ManaFromCreature_N`, `ManaFromCard.StrictlySelf`).
    QStringList activationManaFrom;
    /// AbilityActivated: `ValidSAonCard$ Activated.YouCtrl/OppCtrl`, judged against the card the ability is on: 1 when
    /// the activator controls that card, -1 when it does not, 0 when the trigger names none. Forge matches `You` there
    /// against the card's controller, not the watcher's.
    int activationSourceController = 0;
    /// AbilityTriggered: the `ValidMode$` events ("Attacks", "ChangesZone") the ability's trigger may be one of.
    QStringList abilityTriggerModes;
    SpellFilter spellFilter; ///< SpellCast triggers: `ValidCard$`, judged against the spell (colours included)
    /// SpellCast triggers: `ValidSA$ Spell` / `Spell.<props>`, the props judged against the spell like `ValidCard$`.
    SpellFilter spellAbilityFilter;
    bool hasSpellAbilityFilter = false;
    /// SpellAbilityCast: the ValidSA$ named a spell alternative (false: a cast never matches this trigger).
    bool saNamesSpell = true;
    /// SpellAbilityCast: the ValidSA$ named an activated-ability alternative (false: an activation never matches).
    bool saNamesAbility = true;
    /// SpellCast triggers: `ValidSA$ Spell.ManaSpent <op><N>` / `Spell.Kicked` read what the caster paid, which the
    /// server only knows once the cost is paid. Such a trigger is judged on that event (TriggerContext::spellPaidEvent)
    /// and never on the cast itself.
    bool needsCostFacts = false;
    /// A spell's own cast trigger gated on `CheckSVar$ CastSA>Count$xPaid` ("if you do"): judged on the paid event
    /// (needsCostFacts), offered only when the server recorded an X that passes, and the offer carries that X.
    bool paidXGate = false;
    /// ChangesZone `ManaSpent$ <colour>` (CS3): the colour index (`WUBRG` = 0..4) of mana that must have been spent to
    /// cast the moved card; -1 when the trigger has none.
    int movedManaSpentColor = -1;
    /// ChangesZone `ManaNotSpent$ <colour>`: the colour index that must not have been spent to cast the moved card
    /// (Court Hussar: "sacrifice it unless W was spent"); -1 when the trigger has none.
    int movedManaNotSpentColor = -1;
    PlayerFilter activator = PlayerFilter::Any; ///< SpellCast triggers: `ValidActivatingPlayer$`, who cast it
    /// AttackerUnblockedOnce: `ValidAttackingPlayer$`, whose creature attacked (You, Opponent or any player).
    PlayerFilter attackingPlayer = PlayerFilter::Any;
    /// SpellCast triggers: `ValidActivatingPlayer$ Player.!Active` / `Opponent.!Active`, the caster is not the player
    /// whose turn it is (TriggerContext::casterIsTurnPlayer); no offer when the turn player is unknown.
    bool activatorNotActive = false;
    /// SpellCast triggers: `ValidActivatingPlayer$ ...+!IsRemembered`: the caster is not a player the watcher
    /// remembered.
    bool activatorNotRemembered = false;
    /// SpellCast triggers: `ValidActivatingPlayer$ Player.Active`, the caster is the player whose turn it is.
    bool activatorActive = false;
    /// SpellCast / Drawn triggers: `ValidActivatingPlayer$ Player.EnchantedBy` (or a Drawn `ValidCard$`
    /// `Card.OwnedBy Player.EnchantedBy`), the player is the one the watcher (an Aura) enchants.
    bool activatorEnchantedBy = false;
    /// BecomeMonarch triggers: `BeginTurn$ You`, the watcher's controller held the monarchy as the turn began.
    bool beginTurnMonarchYou = false;
    /// BecomesTarget triggers: `ValidSource$ Spell[.YouCtrl|.OppCtrl]`, the source must be a spell, not an ability
    /// (TriggerContext::sourceIsSpell).
    bool sourceSpellOnly = false;
    /// BecomesTarget triggers: `ValidTarget$` names players too (`You`, `Opponent`, `Player`); which ones. A player
    /// that is targeted (TriggerContext::targetIsPlayer) is judged by this filter alone.
    bool targetsPlayers = false;
    PlayerFilter targetPlayerFilter = PlayerFilter::Any;
    /// BecomesTarget triggers: `ValidTarget$` names cards (false for `You` alone, so a targeted permanent never
    /// matches).
    bool targetsCards = true;
    /// SpellCast triggers: `PlayerTurn$ True` (only on your turn) or `OpponentTurn$ True`; the server compares with
    /// activePlayer.
    enum class TurnFilter
    {
        Any,
        YourTurn,
        OpponentTurn
    };
    TurnFilter turn = TurnFilter::Any;
    /// SpellCast triggers: `ActivatorThisTurnCast$` (`EQ2`, `EQ1`, `GT1`, ...), tested against how many spells
    /// matching `spellFilter` the activator has cast this turn (including the spell being cast).
    bool hasCastCount = false;
    /// `ActivatorThisTurnCastEach$`: each comma alternative of `ValidCard$` is counted on its own and the compare
    /// must hold for one of them (Alania: "the first instant, the first sorcery or the first Otter").
    bool castCountEach = false;
    ConditionCompare castCountCompare;
    /// SpellCast triggers: `NoColoredMana$ True`, judged once the cost is paid (SpellFacts::coloredManaSpent).
    bool noColoredMana = false;
    /// SpellCast triggers: `SnowSpentForCardsColor$ True`, snow mana of one of the spell's colours was spent.
    bool snowSpentForCardsColor = false;
    bool optional = false; ///< SpellCast triggers: `OptionalDecider$ You`
    /// Every mode: who decides an optional trigger (`OptionalDecider$`): the watcher's controller (the default) or
    /// the controller of the card the event is about (`TriggeredCardController`). Read by
    /// eventparams::readOptionalDecider; a mode that does not read the key keeps its reason.
    TriggerPlayer optionalDecider = TriggerPlayer::Watcher;
    /// Every mode: who controls the trigger (`TriggerController$`): the watcher's controller (the default) or the
    /// controller of the card the event is about (`TriggeredCardController`), whose stack the offer belongs on.
    TriggerPlayer triggerController = TriggerPlayer::Watcher;
    QString execute;              ///< SpellCast triggers: the `Execute$` SVar name
    ScriptAbility executeAbility; ///< SpellCast triggers: that SVar parsed, set by parseSpellCastTrigger
    QString mode;                 ///< the Mode$ value, or "(unparsed)"
    QStringList unsupported;
    /// Attacks / AttackersDeclared triggers: the parsed shape. Its own `unsupported` reasons are folded into
    /// `unsupported` next to the `trigger:<Mode>` gate, which keeps the trigger manual.
    AttacksSpec attacks;
    /// DamageDone / DamageDoneOnce triggers: the parsed shape (triggers/damage_done.h); the server offers it from the
    /// combat damage deal and the Damage effect.
    DamageDoneSpec damageDone;
    /// ChangesZone (ZoneChanged) / ChangesZoneAll triggers: `Origin$` and `Destination$` as zone names ("table",
    /// "grave", ...); empty means any.
    QStringList originZones;
    QStringList destinationZones;
    /// ChangesZoneAll: `ValidCause$ LandAbility`, the cards moved because a land was played (false: no cause
    /// parameter was read).
    bool validCauseLandAbility = false;
    /// ChangesZoneAll: `InvertValidCause$ True`, the trigger wants the moves that were NOT for the cause.
    bool invertValidCause = false;
    /// ChangesZone: `ExcludedDestinations$` as zone names; a card that moves to one of these does not trigger it.
    QStringList excludedDestinations;
    /// ChangesZone: `ExcludedOrigins$` as zone names; a card that moves from one of these does not trigger it.
    QStringList excludedOrigins;
    /// ChangesZone (ZoneChanged): `SpellResolved$ True`, only a spell that resolved (not countered or fizzled) moving
    /// off the stack (CR 702.99a Cipher's encode trigger).
    bool requiresResolvedSpell = false;
    /// ChangesZone (Static$ True): `TriggerController$ TriggeredCardController` on a card the watcher does not
    /// control, so the stackless run belongs to that card's controller rather than the watcher's.
    bool triggerControllerIsCard = false;
    /// CounterAddedOnce: `CounterType$` as the server names it ("+1/+1", "loyalty"); empty for any kind.
    QString counterType;
    /// CounterAdded: `CounterAmount$`, tested against the counters of that kind on the permanent once this one is on.
    /// CounterRemoved: `NewCounterAmount$`, tested against the counters of that kind left once this one is gone.
    bool hasCounterAmount = false;
    ConditionCompare counterAmount;
    /// Clashed: `Won$ True` or `Won$ False`, narrowing to a win or a loss; `Any` (the default) matches either.
    enum class WonFilter
    {
        Any,
        Won,
        Lost
    };
    WonFilter won = WonFilter::Any;
    /// PayCumulativeUpkeep: `Paid$ True` / `False`, narrowing to a paid or a declined upkeep; `Any` matches either.
    enum class PaidFilter
    {
        Any,
        Paid,
        NotPaid
    };
    PaidFilter paid = PaidFilter::Any;
    /// RolledDie: one `ValidResult$` test ("4", "GE4", "LE3", ...); the roll passes when any listed test holds.
    struct RollTest
    {
        enum class Op
        {
            Eq,
            Ge,
            Le,
            Gt,
            Lt
        };
        Op op = Op::Eq;
        int value = 0;
    };
    QList<RollTest> rolledResults; ///< empty: any result
    int rolledSides = 0;           ///< RolledDie: `ValidSides$ N`, only a die with N sides; 0 for any die
    /// RolledDie: `Number$ N`, only the Nth die that player rolled this turn (TriggerContext::rollNumber); 0 any.
    int rolledNumber = 0;
    /// RolledDie: `ValidResult$ Highest`, only a die's highest face (the result equals its sides).
    bool rolledHighest = false;
    /// LifeLost: `LifeAmount$ <compare>` on the life lost, the literal compare the event settles (TriggerContext::
    /// lifeLostAmount); hasLifeAmount is false when the key is absent or names an SVar operand.
    bool hasLifeAmount = false;
    ConditionCompare lifeAmount;
    /// FlippedCoin: `ValidResult$ Win` / `Lose`, narrowing to a won or lost called flip; Any matches every flip.
    enum class CoinResult
    {
        Any,
        Win,
        Lose
    };
    CoinResult coinResult = CoinResult::Any;
    /// TokenCreatedOnce: `OnlyFirst$ You / Opponent`, only the first token-creation batch that player performs this
    /// turn.
    bool onlyFirstToken = false;
    /// ManaExpend: `Amount$ N` (CR 700.14), the cumulative spell-cast mana threshold crossed this turn.
    int expendAmount = 0;

    [[nodiscard]] bool supported() const
    {
        return unsupported.isEmpty() && event != Event::None;
    }
    /// True when this trigger waits for @p what and nothing else about it keeps it manual.
    [[nodiscard]] bool matches(Event what) const
    {
        return supported() && !staticCleanup && (event == what || (alsoEvent != Event::None && alsoEvent == what));
    }

    static TriggerSpec parse(const ScriptAbility &trigger);
};

/// A Phase trigger's `LifeTotal$ You | LifeAmount$ <op><number>`: true when the pair is that shape (a literal compare
/// on your own life). @p compare receives the `GE5` text. The shared gate judges it as `Count$YourLifeTotal`.
bool lifeGateCompare(const ScriptAbility &trigger, QString *compare = nullptr);

/// M1-2: a `Static$ True` line (spec.staticRuns) whose chain the server can run at the end of the command with no
/// stack and no question: not a no-op or Cleanup-only line, no target, choice, optional or cost-to-pay link, and every
/// link a supported effect. The server lifts the refusal for exactly these lines.
bool staticTriggerRuns(const CardFace &face, const ScriptAbility &trigger);

/// Whether the Execute$ chain of @p trigger remembers the cards the triggering ability's cost tapped
/// (`RememberObjects$ TriggeredSpellAbility>TappedCards`). They are chosen after the activation, so the server runs
/// such a static line once they are known.
bool triggerReadsTappedCards(const CardFace &face, const ScriptAbility &trigger);

} // namespace rules

#endif
