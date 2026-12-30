#ifndef COCKATRICE_SERVER_PLAY_PERMISSIONS_H
#define COCKATRICE_SERVER_PLAY_PERMISSIONS_H

#include <QByteArray>
#include <QHash>
#include <QList>
#include <QMap>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QString>
#include <memory>

namespace gamestate
{
struct RulesAccess;
}

class Server_Game;
class Server_Card;
class GameEventStorage;
class GameCommand;
class ServerInfo_PlayState;
class ServerInfo_PlayerProperties;

namespace rules
{
class CardScriptLibrary;
struct ManaConversion;
struct StaticCondition;
} // namespace rules

/**
 * PLAY-PERMISSION: "this player may play this card from zone Z" and the per-turn land-play count.
 *
 * Advisory only. Manual play from any zone works exactly as before; the permission list is shown to clients and
 * consulted when a land is played from a zone other than the hand. Nothing here runs with automation off.
 *
 * Two sources feed one list. Statics (`Mode$ Continuous | MayPlay$ True`, read by rules::PlayPermissionStatic) are
 * recomputed from the board on every call, so they cannot go stale. Grants are stored: an Effect that says "you may
 * play those cards this turn" calls PlayPermissionBook::add() and nothing else needs wiring.
 */
namespace serverrules
{

/// How long a permission lasts. Clients are told with ServerInfo_PlayPermission.Duration: a new value needs one there.
enum class PlayDuration
{
    ThisTurn = 1,               ///< ends when the turn it was granted in ends
    UntilYourNextTurn = 2,      ///< ends when the permitted player's next turn begins
    WhileSource = 3,            ///< lasts while the source card stays where it was
    UntilEndOfYourNextTurn = 4, ///< ends when the permitted player's next turn ends (IMPULSE)
    UntilYourNextEndStep = 5,   ///< ends as the permitted player's next end step begins (PlayPermission::lapseEpoch)
    /// ends at the end of combat in the permitted player's next turn (Brazen Cannonade); the turn is
    /// PlayPermission::lapseEpoch, corrected by pruneExpired like UntilYourNextEndStep.
    UntilEndOfCombatOfYourNextTurn = 6,
};

/// Why a card may be cast or played from where it is; the values match ServerInfo_PlayPermission::Reason.
enum class PlayReason
{
    MayPlayEffect = 1, ///< a MayPlay static of a permanent or of an effect in force
    Impulse = 2,       ///< a stored grant ("you may play that card this turn")
    Flashback = 3,
    Escape = 4,
    Retrace = 5,
    JumpStart = 6,
    Disturb = 7, ///< reserved: not cast from the graveyard by the server yet
    Foretell = 8,
    Warp = 9, ///< reserved: the server does not track warp
    Adventure = 10,
    Plot = 11,
    Suspend = 12, ///< reserved: a suspended card is cast by a trigger
    Harmonize = 13,
    Mayhem = 14,
    Other = 15,
};

/// What a stored grant's static asks of the table each time the permissions are listed ("if you control a Wizard"). The
/// grant itself stays stored while the gate fails.
struct PlayGate
{
    std::shared_ptr<const rules::StaticCondition> condition;
    QMap<QString, QString> svars; ///< of the face the static is written on
    /// A gate is immutable once built: the condition by address, the svars by value.
    bool operator==(const PlayGate &) const = default;
};

/// One permission, derived or stored.
struct PlayPermission
{
    int playerId = -1;     ///< who may play the card
    int cardPlayerId = -1; ///< owner of the zone the card is in
    QString zone;          ///< zone name (ZoneNames::GRAVE, EXILE, DECK)
    int cardId = -1;
    int sourcePlayerId = -1;
    int sourceCardId = -1; ///< -1: no source card
    QString sourceZone;    ///< zone the source must stay in for WhileSource (ZoneNames::TABLE for a static)
    PlayDuration duration = PlayDuration::WhileSource;
    PlayReason reason = PlayReason::MayPlayEffect; ///< sent to clients; stored grants set their own
    int epoch = 0;                                 ///< Server_Game::getTurnHistoryEpoch() when granted (stored grants)
    bool started = false;         ///< UntilEndOfYourNextTurn: the permitted player's next turn has begun
    int limitGroup = 0;           ///< MayPlayLimit$ N: grants sharing a group allow N plays between them; 0: unlimited
    QPointer<QObject> card;       ///< the granted Server_Card, set with limitGroup to see where it went
    bool withoutManaCost = false; ///< MayPlayWithoutManaCost$ True: the play is free of its mana cost
    bool ignoreColor = false;     ///< MayPlayIgnoreColor$ True: mana is spent on it as though it were of any color
    bool ignoreType = false;      ///< MayPlayIgnoreType$ True: ... of any type
    /// MAYPLAY-ALT: a stored grant's alternative mana cost ({2} for an airbent card). It prices the cast while the
    /// card is cast through this grant; empty: the card's own cost.
    QString altManaCost;
    int lapseEpoch = 0; ///< UntilYourNextEndStep: the turn (history epoch) whose end step ends it, see endStepEpochFor
    /// FLASHBACK-GRANT: a spell cast with it is exiled instead of going to the graveyard.
    bool exileAfter = false;
    /// `ValidSA$ Spell.<mode>`: the permission is only for that cast mode (Blitz, Surge, ...). Empty: any cast. A
    /// cast through it is priced by the mode's alternative cost, never the normal cost.
    QString castMode;
    bool withFlash = false; ///< MayPlayWithFlash$ True: a spell cast with it may be cast at instant speed
    /// MayPlayLaterTurn$ True: listed only once the turn it was granted in (epoch) is over (Warp)
    bool laterTurnOnly = false;
    int cardZoneChanges =
        -1; ///< with card: its Server_Card::getZoneChanges() when granted; a later visit doesn't count
    QPointer<QObject> source; ///< WhileSource grants: the source itself, so one that came back doesn't keep them
    int sourceZoneChanges = -1;
    std::shared_ptr<const PlayGate> gate; ///< null: not gated
    /// A resolved Effect's grant: the card whose ability made it. It never ends the grant (see sourceCardId); it
    /// tells that Effect's own cost statics the spell was cast through their permission.
    QPointer<QObject> effectHost = {};
    /// An Effect's grant made for a card lying face down in exile: the only kind that lets another player's face-down
    /// card be cast.
    bool faceDownCard = false;
    /// `ImprintOnHost$ True`: the permanent whose ability made this grant, and its zone-change count then. The grant
    /// is that host's imprint: its next `Defined$ Imprinted | Origin$ Command | Destination$ Exile` ends it, and a host
    /// that left (and so cleared its imprint) no longer reaches it. Null: not imprinted.
    QPointer<QObject> imprintHost = {};
    int imprintHostChanges = -1;
    /// Every field, for undo snapshots (the gate by address).
    bool operator==(const PlayPermission &) const = default;
};

/// The fields that identify a grant: who may play which card from which zone, and its source.
bool samePlayPermission(const PlayPermission &a, const PlayPermission &b);

/// Serializes a grant's identity for an undo step ("player,cardPlayer,zone,card,srcPlayer,srcCard").
QString playPermissionKey(const PlayPermission &g);

/// Reads back the identity serialized by playPermissionKey; fields stay at their defaults when malformed.
PlayPermission playPermissionFromKey(const QString &key);

/// CAST-AFFINITY: a keyword @ref card has while it is the spell @ref playerId cast through a permission from @ref zone
/// this turn. Kept apart from the grants: those end as soon as the card leaves the zone, which is when this starts.
struct CastKeyword
{
    int id = 0;
    int playerId = -1;
    QString zone;
    QPointer<QObject> card;
    int zoneChanges = 0; ///< the card's count while it sat in @ref zone; the spell is exactly one change later
    int epoch = 0;       ///< Server_Game::getTurnHistoryEpoch() when granted
    QString keyword;
};

/// MANA-CONVERT: how mana may be spent on a card a player may play (MayPlayIgnoreColor$/MayPlayIgnoreType$). Noted
/// while the permission is in force, because the permission ends when the card leaves its zone, and kept for the spell
/// cast with it: what its source does after the cast no longer matters.
struct SpendAllowance
{
    int playerId = -1;
    QString zone; ///< where the card may be played from
    QPointer<QObject> card;
    int zoneChanges = 0;  ///< the card's count while it sat in @ref zone; the spell is exactly one change later
    bool anyType = false; ///< else any color
    bool convert = true;  ///< false: the permission only grants flash timing, no mana conversion
    bool flash = false;   ///< MayPlayWithFlash$: the spell may be cast as though it had flash
    QString altManaCost;  ///< MAYPLAY-ALT: a stored grant's alternative mana cost, kept for the spell it cast
    QString castMode;     ///< `ValidSA$ Spell.<mode>`: the cast mode the permission is for, kept for the spell it cast
};

/// Stored grants. One per game, owned by Server_Game. Not serialized itself: clients get the derived list.
class PlayPermissionBook
{
    friend struct gamestate::RulesAccess; // game_state_rules.cpp: undo snapshots copy and compare the book
public:
    /// Adds a grant (the caller sets epoch from the game). Duplicates of the same player+card+source are replaced.
    void add(const PlayPermission &grant);
    /// A fresh id for the grants of one limited permission, which may be used @p limit times this turn.
    int newLimitGroup(int limit = 1)
    {
        const int id = ++lastLimitGroup;
        limitBudget.insert(id, qMax(1, limit));
        return id;
    }
    /// Notes a cast keyword (dropping those of earlier turns) and returns its id, for the effect's undo.
    int addCastKeyword(CastKeyword grant)
    {
        castKeywords.removeIf([&](const CastKeyword &k) { return k.epoch != grant.epoch; });
        grant.id = ++lastCastKeyword;
        castKeywords.append(grant);
        return grant.id;
    }
    void removeCastKeyword(int id)
    {
        castKeywords.removeIf([id](const CastKeyword &k) { return k.id == id; });
    }
    [[nodiscard]] const QList<CastKeyword> &allCastKeywords() const
    {
        return castKeywords;
    }
    /// Removes the grants equal to @p grant by player, card and source (an effect's undo takes back what it added).
    void remove(const PlayPermission &grant);
    /// Snapshot and restore, for an effect's undo: restore() puts back exactly what snapshot() returned.
    [[nodiscard]] QList<PlayPermission> snapshot() const
    {
        return grants;
    }
    void restore(const QList<PlayPermission> &saved)
    {
        grants = saved;
    }
    [[nodiscard]] const QList<PlayPermission> &all() const
    {
        return grants;
    }
    /// Drops expired grants (duration elapsed, their card or source left) and, at the start of a new turn, resets
    /// every live limit group (see liveLimitGroup()). Call once per query, before reading or adding anything else.
    void pruneExpired(Server_Game *game);
    /// LIVE-LIMIT: a stable group id for one permanent static's `MayPlayLimit$ N` line, shared by every call this
    /// turn that passes the same @p key (so the cards it offers share one group, and N plays is the group's budget);
    /// the id is the same even once the budget is spent, so the caller can clear the group's list. @p key should
    /// name the host card and which static line this is, so two statics never share a group. Call only after
    /// pruneExpired() has run this turn.
    int liveLimitGroup(const QString &key, int limit);
    /// LIVE-LIMIT: whether @p group has used up its N plays this turn (nothing more is offered for it).
    [[nodiscard]] bool liveLimitSpent(int group) const;
    /// LIVE-LIMIT: gives the slot of @p card back (a cast that was actually taken back), so it may be played again
    /// this turn.
    void giveBackLimit(const Server_Card *card);
    /// LIVE-LIMIT: records the live static's current @p fresh offers as the members of @p group (so a play, or its
    /// undo, is seen) and returns the ones not already spent. The offers are not stored in grants: they are derived
    /// from the board on every read, so a source that left, or a resolve that was undone, leaves nothing behind.
    [[nodiscard]] QList<PlayPermission> liveLimitOffers(int group, const QList<PlayPermission> &fresh);
    /// MANA-CONVERT: what the permission @p spell was cast with lets @p playerId do with mana for it. Call after
    /// pruneExpired().
    [[nodiscard]] rules::ManaConversion castSpendOf(int playerId, const Server_Card *spell) const;
    /// MAYPLAY-FLASH: whether @p spell was cast by @p playerId through a permission that lets it be cast as though it
    /// had flash. Call after pruneExpired().
    [[nodiscard]] bool castFlashOf(int playerId, const Server_Card *spell) const;
    /// MAYPLAY-ALT: the alternative mana cost of the stored grant @p spell was cast by @p playerId through, or empty.
    /// Reads the cast's noted spend first, then the offers still pending (nothing pruned since the cast).
    [[nodiscard]] QString castAltManaOf(int playerId, const Server_Card *spell) const;
    /// The cast mode (`ValidSA$ Spell.<mode>`) of the grant @p spell was cast by @p playerId through, or empty. Read
    /// like castAltManaOf.
    [[nodiscard]] QString castModeOf(int playerId, const Server_Card *spell) const;
    /// Whether @p spell was cast by @p playerId through a play permission from its origin zone (or is currently
    /// offered one while still in that zone, for a cost preview). Read like castAltManaOf.
    [[nodiscard]] bool castPermittedOf(int playerId, const Server_Card *spell) const;
    /// M1-4: the permanents whose play permission let a card be put on a stack (judged before it moved, when a
    /// once-per-turn or exiled-with-source permission can still be read). Replaces an earlier note for @p card, which
    /// must be the card as it sat in its zone: the spell is exactly one zone change later.
    void noteCastSources(const Server_Card *card,
                         const QList<QPointer<QObject>> &sources,
                         const QList<QPointer<QObject>> &effectHosts = {});
    /// The sources noted for @p spell, empty unless it is the card noted, still one change after the move. Valid
    /// until the spell leaves its stack.
    [[nodiscard]] QList<const Server_Card *> castSourcesOf(const Server_Card *spell) const;
    /// Whether @p spell, noted as above, was cast through a permission an Effect of @p host granted.
    [[nodiscard]] bool castThroughEffectOf(const Server_Card *spell, const Server_Card *host) const;

private:
    struct CastSources
    {
        QPointer<QObject> card;
        int zoneChanges = -1; ///< before the move
        QList<QPointer<QObject>> sources;
        QList<QPointer<QObject>> effectHosts;
        bool operator==(const CastSources &) const = default;
    };
    QList<CastSources> castSources;
    friend QList<PlayPermission> playPermissionsOf(Server_Game *, const rules::CardScriptLibrary &, int);
    friend void flushPlayState(Server_Game *, GameEventStorage &);
    QList<PlayPermission> grants;
    int lastEpoch = 0;
    int lastLimitGroup = 0;
    /// Replaces what @p playerId may play now with mana of any color or type (the list just computed).
    void setSpendOffers(Server_Game *game, int playerId, const QList<PlayPermission> &permissions);
    /// Moves the offers whose card has just been cast to castSpends and drops the spells that are gone.
    void noteSpendCasts();
    QList<SpendAllowance> spendOffers; ///< cards still in the zone they may be played from
    QList<SpendAllowance> castSpends;  ///< spells cast with such a permission
    /// FLASHBACK-GRANT: cards every permission of which exiles the spell afterwards (anyType is unused).
    QList<SpendAllowance> exileOffers;
    QList<CastKeyword> castKeywords;
    int lastCastKeyword = 0;
    QHash<int, QByteArray> sent;    ///< last state broadcast per player; delivery dedupe only
    QHash<QString, int> liveGroups; ///< LIVE-LIMIT: key -> group id, for this turn only
    /// LIVE-LIMIT: how many plays each group allows this turn, and every card it has offered (spent or not, so a
    /// cast taken back can give its slot back).
    QHash<int, int> limitBudget;
    struct LimitMember
    {
        QPointer<QObject> card;
        QString zone;         ///< the zone it was offered from
        int zoneChanges = -1; ///< the card's count when it was offered; a later visit is a played card
        bool spent = false;
        bool operator==(const LimitMember &) const = default;
    };
    QHash<int, QList<LimitMember>> limitMembers;
    [[nodiscard]] int spentInLimitGroup(int group) const;
    [[nodiscard]] bool limitMemberSpent(int group, const Server_Card *card) const;
};

/// Lands a player may play with an "any number of lands" static in play (sent as -1 in max_land_plays).
constexpr int kUnlimitedLandPlays = -1;
/// Most lands @p playerId may play this turn: 1 plus the AdjustLandPlays statics that affect them, read from the
/// board (nothing is stored, so there is nothing to clear, undo or serialize). kUnlimitedLandPlays when a static
/// lifts the limit. @p fromZone is the Forge zone word of the zone the land is played from ("Hand", "Graveyard", ...,
/// see affectedZoneWordOf) for a `CantPlayLand | Origin$` static: one is counted only when the zone is known and
/// matches (the notice after a play passes it; the zone-less play state does not). Always 1 with automation off,
/// where nothing is enforced anyway. @p played is the land being played, for an Effect's `CantPlayLand | ValidCard$
/// Card.NamedCard` static: it forbids only the land with the name the Effect's spell chose, and is not counted
/// without a card.
int maxLandPlays(Server_Game *game,
                 int playerId,
                 const QString &fromZone = QString(),
                 const Server_Card *played = nullptr);

/// FLASHBACK-GRANT: true when @p card has a payable mana cost for a bare granted Flashback (CR 118.6; for a split
/// card away from the stack, either half having a payable mana cost suffices per CR 709.4).
bool canFlashbackForManaCost(const rules::CardScriptLibrary &library, const Server_Card *card);

/// Everything @p playerId may play from another zone right now: statics read from the board plus stored grants that
/// are still valid (card still in its zone, source still in place, duration not over). Expired grants are dropped.
QList<PlayPermission> playPermissionsOf(Server_Game *game, const rules::CardScriptLibrary &library, int playerId);

/// UntilYourNextEndStep: the turn (Server_Game::getTurnHistoryEpoch) whose end step ends a permission @p playerId is
/// given now. The current turn when it is theirs and its end step has not begun; else the turn of their next
/// turn as the seat order, queued extra turns and skipped turns predict it (pruneExpired corrects a wrong guess).
int endStepEpochFor(Server_Game *game, int playerId);

/// UntilEndOfCombatYourNextTurn: the turn (Server_Game::getTurnHistoryEpoch) whose end of combat step ends a permission
/// @p playerId is given now. The current turn when it is theirs and combat has not ended; else the turn of their next
/// turn as the seat order, queued extra turns and skipped turns predict it (pruneExpired corrects a wrong guess).
int endOfCombatEpochFor(Server_Game *game, int playerId);

/// MAYPLAY-FREE: true when @p spell, now on the stack after being cast from its @ref Server_Card::getCastFromZone,
/// was playable by @p casterId through a permanent static with `MayPlayWithoutManaCost$ True` (the card is read as
/// the caster's own; an unlimited, unconditional-or-holding static only). Always false with automation off.
bool castFreeThroughStatic(Server_Game *game,
                           const rules::CardScriptLibrary &library,
                           int casterId,
                           const Server_Card *spell);

/// MAYPLAY-ALT: what a static permission does to the mana cost of a spell cast from a zone. `free` is
/// MayPlayWithoutManaCost$ True; `altMana` is the MayPlayAltManaCost$ mana that replaces the cost (empty: none).
struct CastPrice
{
    bool free = false;
    QString altMana;
};

/// Like @ref castFreeThroughStatic, but also reports an alternative mana cost; `free` wins over `altMana`.
CastPrice castPriceThroughStatic(Server_Game *game,
                                 const rules::CardScriptLibrary &library,
                                 int casterId,
                                 const Server_Card *spell);

/// MANA-CONVERT: how @p casterId may spend mana on @p spell because of the permission it was cast with. Nothing with
/// automation off.
rules::ManaConversion castSpendConversion(Server_Game *game, int casterId, const Server_Card *spell);

/// MAYPLAY-FLASH: true when @p spell, now on the stack, was cast by @p casterId through a permission with
/// `MayPlayWithFlash$ True`. Always false with automation off.
bool castFlashThroughPermission(Server_Game *game, int casterId, const Server_Card *spell);

/// A price-only MayPlay line (`MayPlayDontGrantZonePermissions$ True | MayPlayWithFlash$ True`: Aluren, Primal Prayers,
/// Qasali Ambusher) lists no permission, so it is read straight from the lines of the battlefield and of @p spell
/// itself: true when one names @p spell for @p casterId and its gate holds. Derived each time, nothing is stored.
bool castFlashThroughPriceOnlyStatic(Server_Game *game,
                                     const rules::CardScriptLibrary &library,
                                     int casterId,
                                     const Server_Card *spell);

/// Fills ServerInfo_PlayerProperties.play_state for @p playerId (nothing with automation off).
void fillPlayState(Server_Game *game, int playerId, ServerInfo_PlayerProperties &props);

/// What a manual Command_MoveCard may be consulted about, captured before it runs (the permission ends once the card
/// has left its zone).
struct PlayCheck
{
    bool relevant = false; ///< a move to the player's own battlefield (lands are counted afterwards)
    QSet<int> permittedCardIds;
    QString startZone;
};
PlayCheck beginManualPlay(Server_Game *game, int playerId, const GameCommand &command);
/// After a successful Command_MoveCard: counts lands the player put onto their battlefield from the hand, or from a
/// zone they had a permission for, and posts LAND_PLAY_LIMIT when that is more than they may play.
void finishManualPlay(Server_Game *game, int playerId, const PlayCheck &check, GameEventStorage &ges);

/// After every command: sends Event_PlayerPropertiesChanged with the new play_state for each player whose state
/// changed.
void flushPlayState(Server_Game *game, GameEventStorage &ges);

} // namespace serverrules

#endif
