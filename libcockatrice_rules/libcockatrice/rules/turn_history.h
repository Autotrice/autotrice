// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_TURN_HISTORY_H
#define COCKATRICE_RULES_TURN_HISTORY_H

#include "trigger_spellcast.h"
#include "valid_selector.h"

#include <QHash>
#include <QList>
#include <QPair>
#include <QSet>
#include <QString>
#include <optional>

namespace rules
{

/// A card that changed zones this turn, as it was when it left (last-known facts).
struct TurnMove
{
    QString from;          ///< the zone name left (`table`, `grave`, `hand`, ...)
    QString to;            ///< the zone name entered
    int controllerId = -1; ///< who controlled it on the battlefield side of the move, or the owner otherwise
    int ownerId = -1;      ///< -1 when not known
    CardFacts facts;       ///< typesKnown is false when the card was hidden (a face-down card, a hand or library move)
    /// The moved card's identity (only compared, never followed), for the Triggered* selector overlay. 0: unknown.
    quintptr card = 0;
    /// A created token's identity and zone-change count ({0, 0}: not a created token). It is noted before its script is
    /// set, so its facts are filled in again when its enters replacements apply.
    QPair<quintptr, int> token = {0, 0};
    bool operator==(const TurnMove &) const = default;
};

/// An attacking creature this turn, as it was when it was declared (`Count$CreaturesAttackedThisTurn <sel>`).
struct TurnAttacker
{
    int controllerId = -1;              ///< who attacked with it
    int defenderId = -1;                ///< the attacked player, or the controller of the attacked planeswalker/battle
    QPair<quintptr, int> card = {0, 0}; ///< identity and zone-change count
    CardFacts facts;                    ///< the attacker as declared
    int combat = 0;                     ///< the combat it was declared in (TurnHistory::combatsBegun)
    bool attackedBattle = false;        ///< it was declared as attacking a battle
    bool operator==(const TurnAttacker &) const = default;
};

/// A spell cast this turn.
struct TurnCast
{
    int casterId = -1;
    SpellFacts spell;
    /// The cast card's identity (only compared, never followed), for `CastSaSource`; 0 when not recorded.
    quintptr card = 0;
    /// That card's zone-change count while it was this spell, so a later cast of the same card is told apart.
    int cardZoneChanges = -1;
    bool operator==(const TurnCast &) const = default;
};

/// One activated ability this turn, as its source was when it was activated (`Count$ThisTurnActivated_<sel>`, and the
/// `inZone<Zone>` words read `fromZone`). The kinds are the ability's own words (`Loyalty`, `Cycling`, `TapCost`,
/// `SacrificedToPay`, ...), matched as ability words by the selector.
struct TurnActivation
{
    int playerId = -1; ///< who activated it
    QString fromZone;  ///< the zone the source was in (ZoneNames; empty when unknown)
    QStringList kinds;
    CardFacts facts;    ///< the source as it was then
    quintptr token = 0; ///< the ability on the stack (identity only; 0 when none), so a take-back can drop it
    bool operator==(const TurnActivation &) const = default;
};

/// One land played this turn, as it was in the zone it came from (`PlayerCountPropertyYou$LandsPlayed <sel>`).
struct TurnLandPlay
{
    int playerId = -1;
    int ownerId = -1; ///< -1 when not known
    QString fromZone;
    CardFacts facts;
    bool operator==(const TurnLandPlay &) const = default;
};

/// The spells cast, by anyone, since one player's own last turn began (`Count$CastSinceBeginningOfYourLastTurn_`).
/// Kept per player: during their own turn, a player's last turn is the one before it, so the window spans both.
struct TurnCastWindow
{
    QList<TurnCast> casts;
    bool truncated = false;
    bool operator==(const TurnCastWindow &) const = default;
};

/// A permanent sacrificed this turn, as it was when sacrificed (last-known facts).
struct TurnSacrifice
{
    int playerId = -1;                ///< the player who sacrificed it
    int ownerId = -1;                 ///< -1 when not known
    CardFacts facts;                  ///< typesKnown is false when hidden (face-down)
    QPair<quintptr, int> card{0, -1}; ///< the object sacrificed (card, zone changes then); only compared
    bool operator==(const TurnSacrifice &) const = default;
};

/// Noncombat damage one source dealt this turn, with the source as it was when it dealt it (last-known facts).
struct TurnDamage
{
    int controllerId = -1; ///< who controlled the source then
    int amount = 0;        ///< damage actually dealt (prevented damage is not recorded)
    CardFacts facts;
    bool operator==(const TurnDamage &) const = default;
};

/// One source's combat damage to a player this turn (PROWL, FREERUNNING): who controlled the source, whether it was a
/// commander, and its creature type words as they were when it dealt the damage (`*` for a Changeling, `?` for a
/// source whose types were unreadable).
struct TurnCombatHit
{
    int controllerId = -1;
    int playerId = -1; ///< the damaged player
    bool isCommander = false;
    bool commanderKnown = false;
    QSet<QString> types;
    bool operator==(const TurnCombatHit &) const = default;
};

/// One damage event this turn, with both sides as they were when it happened: the source (identity, controller and
/// facts at that moment) and what it damaged (a player, or a card with its identity, controller and facts). The
/// server notes one for every DamageDone event, so the counts that look back over damage (`DamageThisTurn`,
/// `NumDamageThisTurn`, `TotalDamageThisTurn`, ...) all read this one list. A card that later died or changed
/// controller still reads as it was here.
struct TurnDamageEvent
{
    QPair<quintptr, int> source; ///< identity and zone-change count of the source
    int sourceControllerId = -1;
    CardFacts sourceFacts;          ///< the source's facts when it dealt the damage (an emblem included)
    int recipientPlayerId = -1;     ///< the damaged player, or -1 when a card was damaged
    QPair<quintptr, int> recipient; ///< identity and zone-change count of the damaged card
    int recipientControllerId = -1; ///< the controller of the damaged card then
    CardFacts recipientFacts;
    bool combat = false;
    int amount = 0;
    /// Damage beyond lethal, and whether the server could tell. A count that needs it answers unknown, never 0,
    /// when excessKnown is false.
    int excess = 0;
    bool excessKnown = false;
    bool operator==(const TurnDamageEvent &) const = default;
};

/// Counters put on a permanent this turn, with the permanent as it was then.
struct TurnCounters
{
    int putterId = -1;     ///< who put them
    int controllerId = -1; ///< who controlled the permanent
    QString kind;          ///< the Forge counter name (`P1P1`, `LORE`, ...)
    int amount = 0;
    QPair<quintptr, int> card; ///< identity and zone-change count
    CardFacts facts;
    bool operator==(const TurnCounters &) const = default;
};

/// The trigger objects a resolving ability is about, as identities (card addresses, only compared), for the
/// `TriggeredCard` / `TriggeredAttacker` / `TriggeredNewCard` / `TriggeredTarget` selector properties when a
/// selector matches this turn's stored snapshots. 0 is not that object; targetKnown says the event supplied a
/// target at all (a damage trigger that hit a player has none, so `!TriggeredTarget` holds for every card).
struct TriggeredObjectIds
{
    quintptr card = 0;
    quintptr attacker = 0;
    quintptr newCard = 0;
    quintptr target = 0;
    bool targetKnown = false;
    bool operator==(const TriggeredObjectIds &) const = default;
};

/**
 * What happened this turn, for the Forge counts that look back (`Count$LifeYouGainedThisTurn`, `Count$Morbid`,
 * `Count$ThisTurnEntered_...`, `Count$ThisTurnCast_...`, `Count$YouDrewThisTurn`, `Count$AttackersDeclared`,
 * `Count$LifeOppsLostThisTurn`). The server keeps one per game, clears it when a turn begins, and restores it when a
 * resolve is undone. Plain data, so a copy is a snapshot. Anything it could not keep (more moves than kMaxEntries)
 * makes the move and cast counts unknown rather than wrong.
 */
struct TurnHistory
{
    static constexpr int kMaxEntries = 400;

    enum class SacrificeScope
    {
        AnyPlayer,
        You,
        Opponents,
    };

    /// The trigger objects matched selectors should see (`Count$ThisTurnEntered_... +!TriggeredCard`). The server
    /// sets it on the shallow copy a BoardView holds while a trigger resolves, never on the game's own history.
    TriggeredObjectIds triggeredObjects;

    QHash<int, int> lifeGained; ///< by player id
    QHash<int, int> lifeLost;
    QHash<int, int> explored; ///< by player id: times a permanent that player controlled explored this turn
    /// Each player's life total as this turn began, for `TriggeredPlayer$LifeStartedThisTurnWith` (kept even after a
    /// player leaves the game, so a "when another player loses" trigger can still read it).
    QHash<int, int> lifeStarted;
    /// Untapped lands the active player controlled as the turn began (before the untap step, which is what Power
    /// Surge counts), for `TriggeredPlayer$NumPowerSurgeLands`; no other player has an entry.
    QHash<int, int> untappedLandsAtTurnStart;
    /// Every player's hand size as this turn began (`Player.CardsInHandAtBeginningOfTurn`, Mindstorm Crown).
    QHash<int, int> handStarted;
    QHash<int, int> diceRolled; ///< dice each player rolled this turn (RolledDie Number$: the Nth one)
    QHash<int, int> drawn;
    /// Each player's `drawn` count as the current draw step began: the first card drawn in the step is the next one
    /// (`FirstCardInDrawStep$`). Empty outside a draw step.
    QHash<int, int> drawnAtDrawStepStart;
    QHash<int, int> landPlays; ///< lands each player has played this turn (PLAY-PERMISSION); advisory, see Server_Game
    QHash<int, int> attackersDeclared; ///< creatures declared as attackers by each player
    QHash<int, int> discarded;         ///< cards each player discarded this turn
    /// MAYHEM: the identities (only compared, like `entered`) of the cards discarded this turn, whoever discarded
    /// them. Cleared when a turn begins, restored with the rest of the history when a resolve is undone.
    QSet<quintptr> discardedCards;
    QHash<int, int> crimes;     ///< crimes each player committed this turn (CR 700.13, `CommittedCrimeThisTurn`)
    QHash<int, int> surveilled; ///< cards each player surveilled this turn (`Count$YouSurveilThisTurn`)
    QHash<int, int> scried;     ///< cards each player scried this turn (`Count$YouScryThisTurn`)
    /// Libraries each player searched this turn (`Count$SearchedLibrary[.Opponent]`), noted by the search effect.
    QHash<int, int> searchedLibrary;
    /// TokenCreatedOnce (OnlyFirst$): each player's first token-creation batch id this turn (absent if none yet).
    QHash<int, int> firstTokenBatch;
    /// ManaExpend (CR 700.14): total mana each player has spent this turn to cast spells.
    QHash<int, int> manaSpentCastingSpells;
    /// The previous turn's lifeLost and drawn, carried over when a turn begins.
    QHash<int, int> lifeLostLastTurn;
    QHash<int, int> drawnLastTurn;
    QList<TurnMove> moves;
    /// Who held the monarch designation as this turn began (-1: nobody). `BeginTurn$ You` on a BecomeMonarch trigger.
    int monarchAtTurnStart = -1;
    /// The previous turn's moves, carried over when a turn begins (`Count$LastTurnEntered_...`).
    QList<TurnMove> movesLastTurn;
    /// For each player, the players they attacked during their own last turn (`attackedYouTheirLastTurn`); refreshed
    /// when that player's turn ends.
    QHash<int, QSet<int>> attackedPlayersLastTurn;
    /// ATTACKED-LAST-TURN: for each player, the creatures (identity and zone-change count) they attacked with during
    /// their own last turn (`attackedLastTurn`); refreshed when that player's turn ends.
    QHash<int, QSet<QPair<quintptr, int>>> attackersLastTurnByController;
    /// The attackers of some player's last turn were dropped, so `attackedLastTurn` answers nothing.
    bool attackersLastTurnTruncated = false;
    QList<TurnCast> casts;
    /// CASTS-SINCE-LAST-TURN: for each player, the spells cast since their own last turn began, kept across turns
    /// (as a player's turn ends, their window is cut down to that turn). Plain data, restored with the rest on undo.
    QHash<int, TurnCastWindow> castsSinceLastTurn;
    /// THIS-TURN-ACTIVATED: activated abilities this turn, with the source facts, controller, origin zone and kinds.
    QList<TurnActivation> activations;
    bool activationsTruncated = false;
    /// LANDS-PLAYED-LIST: lands played this turn with the facts and origin zone they had before the move (the count in
    /// `landPlays` is kept for the play permissions).
    QList<TurnLandPlay> landPlayList;
    bool landPlaysTruncated = false;
    /// TAPPED-LAND-FOR-MANA: the players who tapped a land for mana this turn (`Player.TappedLandForManaThisTurn`).
    QSet<int> tappedLandForMana;
    QList<TurnSacrifice> sacrifices;
    QList<TurnDamage> nonCombatDamage;
    /// Every damage event this turn (combat and noncombat), in order; the counts that look back over damage read it.
    QList<TurnDamageEvent> damageEvents;
    QList<TurnCounters> countersAdded;
    /// Counters removed from players this turn, by player id then counter kind (uppercase, as the script names it):
    /// `Count$CountersRemovedThisTurn ENERGY You` (energy paid or lost). A tally, not a list: only the total is
    /// read, and an undo of a payment puts the amount back.
    QHash<int, QHash<QString, int>> countersRemoved;
    /// Attacking creatures this turn, as declared (`Count$CreaturesAttackedThisTurn <sel>`).
    QList<TurnAttacker> attackers;
    /// Damage dealt to each player this turn, and the combat part of it.
    QHash<int, int> damageTaken;
    QHash<int, int> combatDamageTaken;
    /// The previous turn's damageTaken and combatDamageTaken, carried over when a turn begins.
    QHash<int, int> damageTakenLastTurn;
    QHash<int, int> combatDamageTakenLastTurn;
    /// PROWL / FREERUNNING: each source's combat damage to a player this turn, with its controller and commander flag.
    QList<TurnCombatHit> combatDamageSources;
    /// Damage each object dealt and was dealt this turn, keyed by card identity and zone-change count.
    QHash<QPair<quintptr, int>, int> damageDoneBy;
    QHash<QPair<quintptr, int>, int> damageReceived;
    /// COMPAT-DAMAGE: the combat part of damageDoneBy, and the objects that dealt combat damage to a creature
    /// (`dealtCombatDamageThisTurn` / `dealtCombatDamageThisTurn Creature`).
    QHash<QPair<quintptr, int>, int> combatDamageDoneBy;
    /// The objects that dealt damage, or combat damage, in an earlier turn: `dealtDamagetoAny` and
    /// `dealtCombatDamagetoAny` last as long as the object does. The flag says an earlier turn's record was cut short.
    QSet<QPair<quintptr, int>> damageDoneEarlierBy;
    QSet<QPair<quintptr, int>> combatDamageDoneEarlierBy;
    bool damageEarlierTruncated = false;
    /// Takes over what @p previous, the turn before, knew about the objects that ever dealt damage.
    void carryDamageDealers(const TurnHistory &previous);
    QSet<QPair<quintptr, int>> combatDamageToCreatureBy;
    /// A combat damage recipient's type could not be read, so the to-a-creature record answers nothing.
    bool combatDamageRecipientUnknown = false;
    /// THIS-TURN-ENTERED: the zone each object that changed zone this turn came from (ZoneNames; empty: no zone, as a
    /// token), keyed by the card's identity (its address, which is only compared, never followed). A card absent here
    /// did not enter its zone this turn. Being part of the history it is cleared when a turn begins and put back with
    /// it when a resolve is undone.
    QHash<quintptr, QString> entered;
    /// J5d (`DrawnThisTurn`): cards drawn this turn that have not changed zone since, keyed by card identity (only
    /// compared). A card leaving the hand is dropped (noteCardEntered), so one that comes back is a new object.
    QSet<quintptr> drawnCards;
    /// DAMAGED-BY: for each creature damaged this turn, the sources that damaged it (`Creature.DamagedBy`). Both are
    /// keyed by card identity and zone-change count, so a card that left and came back is a new object.
    QHash<QPair<quintptr, int>, QList<QPair<quintptr, int>>> damagedBy;
    /// ATTACKED-BY-SOURCE: the players each attacking source (keyed by identity and zone-change count, as above) has
    /// declared an attack against this turn (`Player.attackedBySourceThisTurn`), whether the attack targeted the
    /// player directly or a planeswalker/battle of theirs.
    QHash<QPair<quintptr, int>, QSet<int>> attackedPlayersBySource;
    /// How many attacks each source (identity and zone-change count) has declared this turn, raised when one is
    /// declared and lowered when it is taken back (`FirstAttack$`).
    QHash<QPair<quintptr, int>, int> attacksDeclaredBySource;
    /// How many times each source (identity and zone-change count) has regenerated this turn, raised when a
    /// regeneration shield is used on it (`Count$RegeneratedThisTurn`).
    QHash<QPair<quintptr, int>, int> regeneratedThisTurn;
    /// Distinct opponent player ids each player declared an attack against this turn (persists if attackers die or
    /// change controllers, cleared if undeclared; `PlayerCountPropertyYou$OpponentsAttackedThisTurn`).
    QHash<int, QHash<int, QSet<QPair<quintptr, int>>>> attackedOpponentsByPlayer;
    /// The part of attackedOpponentsByPlayer aimed at the player, not at a planeswalker or battle of theirs: what
    /// "attacked you" reads (attackedPlayersLastTurn).
    QHash<int, QHash<int, QSet<QPair<quintptr, int>>>> attackedDirectlyByPlayer;
    /// Combat phases begun this turn (a beginning of combat step, or a jump into the combat steps), so a second combat
    /// can be told from the first (ActivationFirstCombat$).
    int combatsBegun = 0;
    /// End steps finished this turn: raised as an extra end step is entered after the first
    /// (`Count$FinishedEndOfTurnsThisTurn`).
    int endStepsFinished = 0;
    /// Each player's two newest combats as (turn epoch, combat number this turn), oldest first, recorded as a combat
    /// begins (the active player's). Carried into the next turn's history, so "your last combat" counts a combat in
    /// which nothing was picked; an undo that restores this turn's history takes it back too (Charm ChoiceRestriction$
    /// YourLastCombat).
    QHash<int, QList<QPair<int, int>>> combatLog;
    /// ATTACKED-THIS-COMBAT: creatures declared as attackers in each combat this turn, keyed by `combatsBegun`
    /// (`attackedThisCombat <op><n>`). Only confirmed declarations are counted (the Attacks event is offered once the
    /// attackers are confirmed), so a take-back before that never raises it.
    QHash<int, int> attackersByCombat;
    /// BLOCKED-SINCE-UPKEEP: for each player, the cards that blocked or were blocked since the end of that player's
    /// last upkeep (both parties of a block, keyed by identity and zone-change count). Carried across turns; one
    /// player's set is dropped when their upkeep ends (`blockedOrBeenBlockedSinceYourLastUpkeep`).
    QHash<int, QSet<QPair<quintptr, int>>> blockedSinceUpkeep;
    /// COMBAT-DAMAGE-SINCE-LAST-TURN: the players dealt combat damage since the end of their own last turn
    /// (`PlayerCountPropertyYou$BeenDealtCombatDamageSinceLastTurn`). Carried across turns; a player's mark is
    /// dropped as their own turn ends.
    QSet<int> playersDealtCombatDamageSinceLastTurn;
    /// BLOCKED-THIS-TURN: the blockers of each combat this turn, keyed by `combatsBegun` and holding the blocker's
    /// identity and zone-change count. A set only grows while its combat is locked (a blocker that leaves combat
    /// still blocked this turn); it is dropped when the blocks are unconfirmed.
    QHash<int, QSet<QPair<quintptr, int>>> blockersByCombat;
    /// BLOCK-PARTNERS: who blocked whom, per combat, as (attacker, blocker) by identity and zone-change count. Kept
    /// like blockersByCombat (`blockedValidThisTurn`, `blockedByValidThisTurn`).
    QHash<int, QSet<QPair<QPair<quintptr, int>, QPair<quintptr, int>>>> blockPairsByCombat;
    /// TURNED-FACE-UP-THIS-TURN: the permanents turned face up this turn, by identity and zone-change count
    /// (`turnedFaceUpThisTurn`, Kaust, Eyes of the Glade).
    QSet<QPair<quintptr, int>> turnedFaceUp;
    /// Whether @p key blocked in any combat this turn.
    [[nodiscard]] bool blocked(QPair<quintptr, int> key) const
    {
        for (const QSet<QPair<quintptr, int>> &blockers : blockersByCombat) {
            if (blockers.contains(key)) {
                return true;
            }
        }
        return false;
    }
    bool movesTruncated = false;
    bool movesTruncatedLastTurn = false;
    bool castsTruncated = false;
    bool sacrificesTruncated = false;
    bool damageTruncated = false;
    bool countersTruncated = false;
    bool attackersTruncated = false;
    bool operator==(const TurnHistory &) const = default;

    void addMove(const TurnMove &move);
    void addAttacker(const TurnAttacker &attacker);
    /// Takes the declared attackers and blockers from @p now: undoing a resolve or a payment brings an earlier history
    /// back, but doesn't declare or take back either.
    void keepDeclarationsOf(const TurnHistory &now);
    /// The block records (blockersByCombat, blockPairsByCombat, blockedSinceUpkeep) this history has that @p before
    /// lacks, in an otherwise empty history.
    [[nodiscard]] TurnHistory blocksAddedSince(const TurnHistory &before) const;
    /// Takes @p added back out of the block records: undoing an effect that made a block.
    void forgetBlocks(const TurnHistory &added);
    void addCast(const TurnCast &cast);
    void addActivation(const TurnActivation &activation);
    void addLandPlay(const TurnLandPlay &play);
    /// Drops the newest land play of @p playerId (a land play taken back), like the count in `landPlays`.
    void forgetLandPlay(int playerId);
    /// Activated abilities this turn matching @p selector as seen by @p viewerId; nullopt when one could not be
    /// judged or entries were dropped.
    [[nodiscard]] std::optional<int> countActivations(const ValidSelector &selector, int viewerId) const;
    /// Land plays this turn matching @p selector as seen by @p viewerId, kept to @p scope relative to them (the
    /// `PlayerCountPropertyYou$` form is viewer-scoped, like countSacrifices); nullopt when one could not be judged
    /// or entries were dropped.
    [[nodiscard]] std::optional<int>
    countLandPlays(const ValidSelector &selector, int viewerId, SacrificeScope scope = SacrificeScope::You) const;
    /// Drops the newest cast by @p playerId from `casts` and from every per-player window that kept it (a cast
    /// taken back). The caller has already checked it is the newest.
    void forgetLastCast(int playerId);
    /// Records how often @p playerId's cast @p card was kicked, known once it is paid (-1: not known any more).
    void setCastKicks(int playerId, quintptr card, int timesKicked);
    /// Spells @p viewerId cast since their own last turn began that match @p filter; nullopt when a matching spell's
    /// facts could not be judged or entries were dropped.
    [[nodiscard]] std::optional<int> countCastsSinceLastTurn(const SpellFilter &filter, int viewerId) const;
    void addSacrifice(const TurnSacrifice &sac);
    void addNonCombatDamage(const TurnDamage &damage);
    void addDamageEvent(const TurnDamageEvent &event);
    void addCounters(const TurnCounters &counters);
    /// Notes @p change counters of @p kind removed from player @p playerId this turn: positive for a removal, negative
    /// as an undo puts them back (never below zero).
    void noteCountersRemoved(int playerId, const QString &kind, int change);
    /// Counters of @p kind removed from player @p playerId this turn.
    [[nodiscard]] int countersRemovedOf(int playerId, const QString &kind) const;
    /// Counters of @p kind removed from every player this turn.
    [[nodiscard]] int countersRemovedOfAll(const QString &kind) const;
    /// Counters of @p kind (`Any`: every kind) put this turn, by @p viewerId only when @p byViewer, on permanents
    /// matching @p selector (@p source is `Self`); nullopt when one could not be judged or entries were dropped.
    [[nodiscard]] std::optional<int> countCounters(const QString &kind,
                                                   bool byViewer,
                                                   const ValidSelector &selector,
                                                   int viewerId,
                                                   const std::optional<QPair<quintptr, int>> &source) const;

    /// Total noncombat damage dealt this turn by sources matching @p source as seen by @p viewerId; nullopt when a
    /// source could not be judged or entries were dropped.
    [[nodiscard]] std::optional<int> countNonCombatDamage(const ValidSelector &source, int viewerId) const;

    /// Moves into zone @p to (and out of @p from unless it is empty) whose card matches @p selector, as seen by
    /// @p viewerId; nullopt when a move's card could not be judged or entries were dropped. @p targetedPlayerId
    /// answers `OwnedBy Targeted` in the selector (-1 when the effect has no player target).
    [[nodiscard]] std::optional<int> countMoves(const QString &to,
                                                const QString &from,
                                                const ValidSelector &selector,
                                                int viewerId,
                                                int targetedPlayerId = -1) const;
    /// The same for the previous turn's moves (`Count$LastTurnEntered_...`); nullopt when a move could not be judged
    /// or last turn's entries were dropped.
    [[nodiscard]] std::optional<int> countMovesLastTurn(const QString &to,
                                                        const QString &from,
                                                        const ValidSelector &selector,
                                                        int viewerId,
                                                        int targetedPlayerId = -1) const;
    /// Attacking creatures this turn matching @p selector as seen by @p viewerId; nullopt when one could not be judged
    /// or entries were dropped.
    [[nodiscard]] std::optional<int> countAttackers(const ValidSelector &selector, int viewerId) const;
    /// Whether @p attackerId attacked @p viewerId during @p attackerId's own last turn (false when it has none).
    [[nodiscard]] bool attackedYouLastTurn(int attackerId, int viewerId) const
    {
        return attackedPlayersLastTurn.value(attackerId).contains(viewerId);
    }
    /// MAYHEM: whether the card with identity @p card was discarded this turn, so it may be cast from a graveyard for
    /// its Mayhem cost.
    [[nodiscard]] bool wasDiscarded(quintptr card) const
    {
        return card != 0 && discardedCards.contains(card);
    }
    /// Whether any such move happened: true as soon as one matches, nullopt when none did but one could not be judged.
    [[nodiscard]] std::optional<bool>
    anyMove(const QString &to, const QString &from, const ValidSelector &selector, int viewerId) const;
    /// Spells cast by anyone this turn that match @p filter as seen by @p viewerId. @p sourceCard, the resolving
    /// source's identity, answers `CastSaSource` for each cast entry (its mana cost is read from the source's own
    /// entry for the `$CardManaCost` form). @p distinctTypes counts how many of those type words the matching spells
    /// have between them instead of counting the spells (`Count$ThisTurnCast_...$CardTypes`); nullopt when a matching
    /// spell's type line is not known.
    [[nodiscard]] std::optional<int> countCasts(const SpellFilter &filter,
                                                int viewerId,
                                                std::optional<quintptr> sourceCard = std::nullopt,
                                                const QStringList &distinctTypes = {},
                                                bool greatestManaValue = false) const;
    /// True when no spell cast this turn could have been warped: every cast card's printed keywords are known and none
    /// is Warp, and no cast was dropped. False when one may have been (the server does not record the cost a spell was
    /// cast with).
    [[nodiscard]] bool noWarpCast() const;
    /// Permanents sacrificed this turn (filtered by @p scope relative to @p viewerId) matching @p selector;
    /// nullopt when an in-scope sacrifice could not be judged or entries were dropped.
    [[nodiscard]] std::optional<int> countSacrifices(const ValidSelector &selector,
                                                     int viewerId,
                                                     SacrificeScope scope = SacrificeScope::AnyPlayer,
                                                     std::optional<QPair<quintptr, int>> self = std::nullopt) const;
    /// `PlayerCountPropertyYou$SacrificedPermanentTypesThisTurn`: how many distinct card types are among the permanents
    /// @p viewerId sacrificed this turn; nullopt when a sacrifice's types are unknown or entries were dropped.
    [[nodiscard]] std::optional<int> countSacrificedTypes(int viewerId) const;
};

} // namespace rules

#endif
