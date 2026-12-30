#ifndef COCKATRICE_SERVER_LOST_ABILITIES_H
#define COCKATRICE_SERVER_LOST_ABILITIES_H

#include <QList>
#include <QStringList>
#include <QtGlobal>

class Server_Card;
class Server_Game;
struct EndOfTurnBuff;

namespace rules
{
class CardScriptLibrary;
}

/// What `RemoveAllAbilities$ True` statics on the battlefield say about a permanent right now.
enum class AbilityLossKind
{
    None,    ///< no removal applies
    Lost,    ///< at least one trusted removal definitely applies
    Unknown, ///< a removal might apply, or a remover itself could lose its abilities
};

struct AbilityLoss
{
    AbilityLossKind kind = AbilityLossKind::None;
    /// Highest timestamp among removals that definitely apply (0 when none or missing).
    quint64 maxRemovalStamp = 0;
    /// How many removals that definitely apply carry `maxRemovalStamp`.
    int removalsAtMaxStamp = 0;
    /// Highest timestamp among removals whose applicability is Unknown (0 when none or missing).
    quint64 maxUnknownStamp = 0;
    /// True when any removal affecting (or potentially affecting) the card has a missing (0) timestamp.
    bool missingStamp = false;
};

/// Whether a granted keyword/ability with timestamp @p grantStamp survives @p loss (CR 613.7).
enum class GrantedSurvival
{
    Survives,
    Lost,
    Unknown,
};

/// True while `abilityLossOf` is walking the board's statics on this thread (prevents recursion into `faceOf`).
bool abilityLossWalkActive();

/// Works out whether @p card (a face-up or face-down permanent on the battlefield) has lost its abilities
/// right now, using `printedFaceOf` and Layer 4/5 facts (CR 613.6).
AbilityLoss abilityLossOf(Server_Game *game, const rules::CardScriptLibrary &library, const Server_Card *card);

/// Whether @p card has no abilities as a card in a graveyard (Yixlid Jailer). Also answers for a spell cast out of a
/// graveyard, which the graveyard's removals still judged when it was cast (its Flashback, Escape, ...).
AbilityLoss
abilityLossInGraveyardOf(Server_Game *game, const rules::CardScriptLibrary &library, const Server_Card *card);

/// Evaluates whether a grant with timestamp @p grantStamp survives @p loss. @p sameLineAsRemoval: the grant sits on a
/// `RemoveAllAbilities$` line, which applies the removal first and the grant after it ("loses all abilities and has
/// ..."), so it outlives that line's own removal when no other removal shares the stamp.
GrantedSurvival grantedSurvives(const AbilityLoss &loss, quint64 grantStamp, bool sameLineAsRemoval = false);

/// Which granted script lines an `EndOfTurnBuff` carries. Each line is named by its SVar on the granting face.
enum class GrantedLineKind
{
    Triggers,   ///< `EndOfTurnBuff::addTriggers`
    Abilities,  ///< `EndOfTurnBuff::addAbilities`
    Statics,    ///< `EndOfTurnBuff::addStatics`
    DamageLines ///< `EndOfTurnBuff::addDamageLines`
};

/// One buff's granted lines of the asked kind that are still live on a permanent. Only lines that survive the
/// permanent's ability loss (CR 613.1f, 613.7) are returned; when the loss order can't be told (same timestamp or an
/// unclear layer) the entry is returned with @ref certain false so the caller leaves the choice to the players.
struct LiveGrantedLine
{
    const EndOfTurnBuff *buff = nullptr;
    QStringList lines;
    bool certain = true;
};

/// The granted lines of @p kind @p card has from end-of-turn buffs, only those that survive its ability loss.
/// @p card may be on the battlefield (including a spell on the stack or a card kept in exile) or the object a
/// perpetual buff follows.
QList<LiveGrantedLine> liveGrantedLines(Server_Game *game, const Server_Card *card, GrantedLineKind kind);

/// The granted lines @p buff gives @p card, if @p buff sits on @p card and survives its ability loss.
QList<LiveGrantedLine>
liveGrantedLines(Server_Game *game, const EndOfTurnBuff &buff, const Server_Card *card, GrantedLineKind kind);

/// The raw granted line names @p buff carries, without judging the receiver (LKI snapshots and board pre-scans).
QStringList grantedLinesOf(const EndOfTurnBuff &buff, GrantedLineKind kind);

/// Whether any end-of-turn buff carries granted lines of @p kind (cheap board pre-scan; no ability-loss filtering).
bool hasAnyGrantedLines(const Server_Game *game, GrantedLineKind kind);

#endif
