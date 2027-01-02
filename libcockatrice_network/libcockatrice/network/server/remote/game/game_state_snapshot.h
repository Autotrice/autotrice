#ifndef GAME_STATE_SNAPSHOT_H
#define GAME_STATE_SNAPSHOT_H

/// Whole-game state capture, diff and restore for undo (docs: undo-redesign, sections 4.2, 4.4 and 10).
///
/// A GameStateSnapshot is a value copy of every card, zone and player of a game. Restoring it writes the values back
/// into the SAME objects (a Server_Card keeps its address), so the pointer-keyed rules state stays valid. A
/// GameStateDelta is the difference of two snapshots, computed by comparing the captured values (no setter is hooked):
/// it keeps the "before" value of only what changed, and apply() turns the "after" state back into the "before" one.
/// Cards destroyed while a snapshot that names them is held are parked in the game's SnapshotRegistry, not deleted.
/// The game-level values (turn, phase, pending trigger events) and the game-wide rules state (stack order, prompts,
/// effects, turn structure, turn history) ride in the same snapshot and delta, see game_state_rules.h.
/// Not wired into command processing yet.
/// Not wired into command processing yet; the game-level RulesState does not exist yet.

#include "server_abstract_player.h"
#include "server_arrow.h"
#include "server_card_state.h"
#include "server_mana.h"
#include "server_player.h"
#include "server_trigger_offers.h"

#include <QHash>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <libcockatrice/protocol/pb/color.pb.h>
#include <libcockatrice/rules/cost_payment.h>
#include <libcockatrice/rules/restricted_mana.h>
#include <memory>
#include <optional>

class Server_Game;
class Server_Card;
class SnapshotRegistry;

namespace gamestate
{

/// Friend of the state-holding classes: the only code that reads and writes their private fields wholesale.
struct CardZoneState;
struct ArrowValue;
struct CounterValue;
struct AbstractPlayerScalars;
struct PlayerScalars;
struct ManaState;
struct PlayerDelta;
struct PlayerState;
struct Access
{
    using MiracleCasts = decltype(Server_Player::miracleCasts);

    static CardZoneState captureZone(const Server_CardZone &zone);
    static void restoreZone(Server_CardZone &zone, const CardZoneState &state);
    /// Sets only the card list of a zone (per-item restore; the metadata and grid are handled separately).
    static void setZoneCards(Server_CardZone &zone, const QList<Server_Card *> &cards);
    /// Gives a card kept on a coords zone its place in the grid, or a free one, and updates its coordinates.
    static void placeKeptGridCard(Server_CardZone &zone, Server_Card *card);
    static void removeFromCoordMap(Server_CardZone &zone, Server_Card *card, int oldX, int oldY);
    static PlayerState capturePlayer(const Server_AbstractPlayer &player);
    static void restoreScalars(Server_AbstractPlayer &player, const AbstractPlayerScalars &state);
    static void restoreArrows(Server_AbstractPlayer &player, const QList<ArrowValue> &arrows);
    static void dropArrowsOf(Server_AbstractPlayer &player, const QList<Server_Card *> &cards);
    static void restoreScalars(Server_Player &player, const PlayerScalars &state);
    static void restoreCounters(Server_Player &player, const PlayerDelta &delta);
    static void restoreMana(Server_Player &player, const ManaState &state, const ManaState *afterState = nullptr);
    static QList<ManaRecord> newerManaAfter(const Server_Player &player, int serial);
    static Server_Card *stashOf(const Server_Card *card);
    /// Cuts @p card's own links; with @p neighboursLive also the neighbours' links to it (what its destructor does).
    static void unlink(Server_Card *card, bool neighboursLive);
};

/// Every field of two captured cards equal (a type with no comparison counts as different).
bool sameCard(const Server_CardState &a, const Server_CardState &b);

using ZoneKey = QPair<int, QString>; ///< owner player id, zone name
inline const ZoneKey NO_PLACE{-1, QString()};

/// One zone: the order of its cards and the grid bookkeeping, as value.
struct CardZoneState
{
    CardPtrList cards;
    QMap<int, QMap<int, Server_Card *>> coordinateMap;
    QMap<int, QMultiMap<QString, int>> freePilesMap;
    QMap<int, int> freeSpaceMap;
    int cardsBeingLookedAt = 0;
    QSet<int> playersWithWritePermission;
    bool alwaysRevealTopCard = false;
    bool alwaysLookAtTopCard = false;
    bool staticRevealTopCard = false;
    bool staticLookAtTopCard = false;
    bool operator==(const CardZoneState &other) const;
};

struct ArrowValue
{
    int id = -1;
    Server_Card *startCard = nullptr;
    Server_ArrowTarget *targetItem = nullptr;
    /// targetItem when it is a card. A concession deletes cards that a saved arrow names, so never cast or read either.
    Server_Card *targetCard = nullptr;
    color arrowColor;
    int phaseCreated = 0;
    int phaseDeleted = 0;
    Server_Arrow::DrawnLegality legality = Server_Arrow::DrawnLegality::Unknown;
    quint64 legalLinks = 0;
    bool operator==(const ArrowValue &other) const;
};

struct CounterValue
{
    int id = -1;
    QString name;
    color counterColor;
    int radius = 0;
    int count = 0;
    bool operator==(const CounterValue &other) const;
};

/// The id counters and flags every player has (Server_AbstractPlayer).
struct AbstractPlayerScalars
{
    int nextCardId = 0;
    AbilityTokenMark nextTokenMark;
    int nextTokenId = -1;
    QList<int> releasedTokenIds;
    bool freeformBattlefield = false;
    bool crossOwnerMoves = false;
    bool restoringSpell = false;
    QList<QSharedPointer<BorrowedCast>> borrowedCasts; ///< the casts themselves are shared, not copied
    bool operator==(const AbstractPlayerScalars &other) const;
};

/// What only a Server_Player has, apart from counters and mana: commander bookkeeping, draws, speed, madness, miracle.
struct PlayerScalars
{
    QList<int> lastDrawList;
    QList<quintptr> commanders; // by Server_Card::getSerial()
    QMap<quintptr, int> commanderTaxCounters;
    QMap<quintptr, int> commanderDamageCounters;
    QMap<QPair<int, QString>, int> detachedCommanderDamage;
    int poisonCounterId = -1;
    QStringList completedDungeons;
    int speedCounterId = -1;
    int speedRaisedTurn = -1;
    int speedRaisedTo = 0;
    QList<int> madnessQueue;
    bool madnessHold = false;
    Access::MiracleCasts miracleCasts;
    bool operator==(const PlayerScalars &other) const;
};

/// The mana pool's history and lots (the pool counters themselves are in the counters group).
struct ManaState
{
    QList<ManaRecord> history;
    int actionsRecorded = 0;
    rules::RestrictedMana restricted;
    rules::ManaPool persistent;
    /// The CombatMana$ True part of @p persistent, which ends with the combat phase.
    rules::ManaPool combat;
    /// Server_Player::companionActionUsed. Here, not with the scalars: its payment is in the history, makes no entry
    /// and must come and go with the flag.
    bool companionActionUsed = false;
    /// The history is compared record by record: records are edited in place after they are pushed, so its length and
    /// the count of actions ever recorded are not enough.
    bool operator==(const ManaState &other) const;
};

/// One player, in groups so a delta can keep just the group that changed.
struct PlayerState
{
    bool isPlayer = false; ///< a Server_Player (counters, mana and commander state exist), not a bare abstract player
    AbstractPlayerScalars ap;
    QList<ArrowValue> arrows;
    PlayerScalars ps;
    QList<CounterValue> counters;
    ManaState mana;
};

/// The groups of one player that differ between two snapshots, each as its "before" value.
struct PlayerDelta
{
    std::optional<AbstractPlayerScalars> ap;
    std::optional<QList<ArrowValue>> arrows;
    std::optional<PlayerScalars> ps;
    /// Only the counters that changed or went away: the mana pool is made of counters too, and mana makes no entry, so
    /// the others can have moved on since. All of them when the mana history comes back too, which fits only
    /// the old values, and for a whole player (GameStateSnapshot::restore).
    std::optional<QList<CounterValue>> counters;
    /// What the changed and new counters were in the after state, by id. The new ones go; the changed ones move by the
    /// difference, so what a mana action did since (life paid, mana made) stays. Unset when counters has them all.
    std::optional<QMap<int, int>> countersAfter;
    /// Every counter's count in the after state, by id, whenever the entry changed any counter (with or without the
    /// mana group). Reconcile measures what is left from these after-values, also after a hand-written step already
    /// took its part back.
    std::optional<QMap<int, int>> countersAfterAll;
    std::optional<ManaState> mana;
    /// The mana group in the after state, when @p mana changed: apply and reconcile keep what a mana action did since.
    std::optional<ManaState> manaAfter;
    [[nodiscard]] bool isEmpty() const
    {
        return !ap && !arrows && !ps && !counters && !mana;
    }
};

/// The values Server_Game itself holds about the turn: active player, phase, turn number and the like.
struct GameScalars
{
    int activePlayer = -1;
    int activePhase = -1;
    int serverUntapTurn = -1;
    QSet<int> serverUntapKeptTapped;
    int turnNumber = 0;
    int dayTime = 0;                   ///< Server_Game::DayTime
    QSet<int> enduringStory;           ///< Storied latch
    bool enduringStoryTracked = false; ///< whether the game tracks the latch
    int startingPlayerId = -1;
    int pregameStartingPlayerId = -1;
    QHash<int, int> turnsTaken;
    int rolledFirstPlayer = -1;
    bool turnOrderReversed = false;
    QList<TriggerEvent> pendingTriggerEvents; ///< the command's trigger events, offered once it ends
    QList<QPair<int, int>> staticOfferQueue;  ///< offers of Static$ triggers the command made
    /// Every field equal. The trigger events compare as equal only while both lists are empty.
    bool operator==(const GameScalars &other) const;
};

/// The game-wide rules state (Server_Game::RulesState) in seven groups, defined in game_state_rules.h. A snapshot holds
/// every group, a delta only the groups that changed. Opaque here so this header stays light.
struct RulesCapture;
[[nodiscard]] GameScalars captureGameScalars(const Server_Game *game);
void restoreGameScalars(Server_Game *game, const GameScalars &state);
[[nodiscard]] std::shared_ptr<const RulesCapture> captureRules(const Server_Game *game);
/// Every group of both equal.
[[nodiscard]] bool sameRules(const RulesCapture &a, const RulesCapture &b);
/// The groups of @p before that differ from @p after (null when none does). With @p turnMoved also the effects and the
/// passed moments, for when the turn went on from @p after without an entry (see RulesCapture::TurnBack).
[[nodiscard]] std::shared_ptr<const RulesCapture>
diffRules(const RulesCapture &before, const RulesCapture &after, bool turnMoved);
/// Puts back the groups @p state holds, in place: no events, no triggers.
void restoreRules(Server_Game *game, const RulesCapture &state);
/// Names of the groups that differ, for test messages ("stack, effects").
[[nodiscard]] QStringList differingRuleGroups(const RulesCapture &a, const RulesCapture &b);
/// The groups of @p before that still differ from @p now, as a capture to restore; null when every recorded group
/// already matches @p now.
[[nodiscard]] std::shared_ptr<const RulesCapture> remainingRuleGroups(const RulesCapture &before,
                                                                      const GameStateSnapshot &now);
/// The rule fields to put back after steps ran: @p before holds the changed groups' before-values, @p after the
/// whole rules state after the record, @p base the rules before the steps ran and @p now the rules after them. Fields
/// the steps changed, or that changed after the record, are kept as @p now has them; buffs, effects and duties that
/// lapsed or came due after the record are left out. Null when nothing is left to put back.
[[nodiscard]] std::shared_ptr<const RulesCapture> reconcileRuleGroups(const RulesCapture &before,
                                                                      const RulesCapture &after,
                                                                      const RulesCapture &base,
                                                                      const RulesCapture &now);
/// The groups of @p first, plus those of @p second that @p first lacks, for two reverse deltas applied one after the
/// other (the first keeps its before-values).
[[nodiscard]] std::shared_ptr<const RulesCapture> mergedRules(const RulesCapture &first, const RulesCapture &second);

struct GameStateSnapshot
{
    QHash<Server_Card *, Server_CardState> cards; ///< every card in a zone, plus the cards stashed behind them
    QMap<ZoneKey, CardZoneState> zones;
    QMap<int, PlayerState> players;
    GameScalars game;                          ///< turn, phase, active player ...
    std::shared_ptr<const RulesCapture> rules; ///< the rules state; never null in a captured snapshot

    /// A value copy of the whole game's cards, zones and players.
    [[nodiscard]] static GameStateSnapshot capture(const Server_Game *game);
    /// A copy without the zones, cards and player entries that @p game no longer has (a player who left or conceded
    /// while a resolve waited). Everything else, including the turn history, stays as captured.
    [[nodiscard]] GameStateSnapshot withoutGone(const Server_Game *game) const;
    /// The cards this snapshot needs alive to be restored (hand them to SnapshotRegistry::hold).
    [[nodiscard]] QSet<const Server_Card *> referencedCards() const;
    /// Every captured value equal to the other's (see game_state_same.h: a type with no comparison counts as
    /// different).
    [[nodiscard]] bool sameAs(const GameStateSnapshot &other) const;
    /// Restores EVERYTHING in place: every captured card, zone and player, and parks or deletes the cards that did not
    /// exist at capture. False, changing nothing, when a card it needs is neither in play nor parked.
    bool restore(Server_Game *game) const;
};

/// The reverse delta between two snapshots: only what changed, as its before-value.
struct GameStateDelta
{
    QHash<Server_Card *, Server_CardState> cards; ///< cards that changed, or that exist only in the before state
    /// The after-state of each card in @ref cards that still existed after the change, for reconcile's field-by-field
    /// merge (a card that only exists in the before state has no entry).
    QHash<const Server_Card *, Server_CardState> cardsAfter;
    /// Cards that exist only in the after state (apply retires them). Weak: a record's added token is not kept alive
    /// by the undo history, so the game's own token lifetime is unchanged; a token that left is simply gone.
    QList<QPointer<Server_Card>> added;
    /// Serials of destroy-on-zone-change tokens in @ref added. Lets reconcile() retire a token recreated by a later
    /// undo (via Server_Card::adoptSerial) even though @ref added is weak and does not park the original pointer.
    QSet<quintptr> addedSerials;
    QMap<ZoneKey, CardZoneState> zones; ///< zones whose order or grid changed
    /// The cards each changed zone held after the entry; apply restores only the entry's own cards, keeping newer ones.
    QMap<ZoneKey, QList<Server_Card *>> zoneCardsAfter;
    QMap<int, PlayerDelta> players;
    /// Every player's mana action count after the entry (by player id), to tell newer mana actions from the entry's.
    QHash<int, int> manaActionsAfter;
    QHash<const Server_Card *, ZoneKey> places;      ///< where the attached cards and arrow ends named above were
    QHash<const Server_Card *, ZoneKey> placesAfter; ///< where the changed and added cards were in the after state
    std::optional<GameScalars> game;                 ///< the before-values when they changed
    std::optional<GameScalars> gameAfter;      ///< the after-values when game changed (reconcile keeps later changes)
    std::shared_ptr<const RulesCapture> rules; ///< only the rule groups that changed (null: none did)
    std::shared_ptr<const RulesCapture>
        rulesAfter;       ///< the full rule state after the change (reconcile keeps later changes)
    int payerId = -1;     ///< undoentries::keepEntry: the player whose payment this takes back
    int payerSerial = -1; ///< and the number of that mana action (ManaRecord::serial)

    /// What went from @p before to @p after, as the values to put back. Compares captured values only.
    [[nodiscard]] static GameStateDelta diff(const GameStateSnapshot &before, const GameStateSnapshot &after);
    [[nodiscard]] bool isEmpty() const;
    [[nodiscard]] QSet<const Server_Card *> referencedCards() const;
    /// For a resolve record's delta: the cards whose state changed in it (and their links), but not cards only named
    /// by its zones or arrows or that it added, so a token the record merely touched keeps the game's own lifetime.
    [[nodiscard]] QSet<const Server_Card *> recordReferencedCards() const;
    /// Turns the "after" state back into the "before" state in place. Only valid while the game is in the "after"
    /// state this delta was diffed against. False, changing nothing, when a card it names is gone or has moved since.
    /// On false, @p why (when given) says what blocked and which later action to undo first, when one does.
    bool apply(Server_Game *game, QString *why = nullptr) const;
    /// After hand-written undo steps ran, puts back only what this delta changed and no step took back. @p beforeSteps
    /// is the game right before the steps ran: counters and the mana group are measured from it against the
    /// after-values, so a mana action made after the record stays and a step that already took its part back is not
    /// applied twice. Validates everything before changing anything; false with @p reason naming what could not be
    /// put back, and nothing changed, when it can't. @p changed is set when anything was written back.
    bool reconcile(Server_Game *game,
                   QString *reason = nullptr,
                   const GameStateSnapshot *beforeSteps = nullptr,
                   bool *changed = nullptr) const;
    /// This reverse delta followed by @p later: what was changed first keeps its before-value, the rest comes from
    /// @p later. Used when a later command's work joins an earlier record.
    [[nodiscard]] GameStateDelta mergedWith(const GameStateDelta &later) const;
    /// A copy without the entries naming cards, zones or players that @p game no longer has (a player who left or
    /// conceded while a resolve waited).
    [[nodiscard]] GameStateDelta withoutGone(const Server_Game *game) const;
    /// Cards in this delta that changed zoneChanges (CR 400.7) or vanished between before and after (a controller
    /// change on the battlefield keeps the same object).
    [[nodiscard]] QSet<const Server_Card *> movedCards() const;
    /// A copy without entries, arrows, or link references naming any card in @p moved.
    [[nodiscard]] GameStateDelta withoutMoved(const QSet<const Server_Card *> &moved) const;
    /// Cards in this delta whose zone pointer changed (e.g. a battlefield controller change) while keeping the same
    /// zoneChanges (CR 400.7), mapped to their new ZoneKey.
    [[nodiscard]] QHash<const Server_Card *, ZoneKey> relocatedCards() const;
    /// A copy with entries in @ref places updated to their new ZoneKey from @p relocated.
    [[nodiscard]] GameStateDelta withRelocatedPlaces(const QHash<const Server_Card *, ZoneKey> &relocated) const;
};

} // namespace gamestate

/// Keeps cards alive that a held snapshot or delta names, even after the game destroyed them.
/// The delete sites call SnapshotRegistry::retire(game, card) instead of card->deleteLater().
class SnapshotRegistry : public QObject
{
public:
    explicit SnapshotRegistry(QObject *parent = nullptr);
    ~SnapshotRegistry() override;

    /// @p owner (any stable address, such as the snapshot) needs @p cards alive until release(@p owner).
    void hold(const void *owner, const QSet<const Server_Card *> &cards);
    /// Drops @p owner's claim; parked cards nothing else names are deleted.
    void release(const void *owner);
    [[nodiscard]] bool isReferenced(const Server_Card *card) const;
    [[nodiscard]] bool isParked(const Server_Card *card) const
    {
        return parkedCards.contains(const_cast<Server_Card *>(card));
    }
    [[nodiscard]] int parkedCount() const
    {
        return int(parkedCards.size());
    }
    /// A card the game destroyed: parked if a held snapshot names it, else deleted as before (deleteLater).
    /// @p neighboursLive is true for a destroy during play (its attachments are detached here, as its destructor
    /// would) and false when a restore already put the neighbours' own state back.
    void retire(Server_Card *card, bool neighboursLive = true);
    /// What the delete sites call: the game's registry if it has one, else plain deleteLater.
    static void retire(Server_Game *game, Server_Card *card);
    /// A parked card back in play (its state is being restored).
    void unpark(Server_Card *card);

private:
    QHash<const void *, QSet<const Server_Card *>> holds;
    QSet<Server_Card *> parkedCards;
};

#endif
