#ifndef COCKATRICE_SERVER_LOST_ABILITIES_H
#define COCKATRICE_SERVER_LOST_ABILITIES_H

#include <QtGlobal>

class Server_Card;
class Server_Game;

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

/// The graveyard removal (Yixlid Jailer) that applied to @p card as it was cast from a graveyard: a spell on the stack
/// cast from there is read as the graveyard card it was (CR 113.6 LKI), so Flashback/Escape/etc. stay lost. None for
/// anything else.
AbilityLoss graveyardCastLossOf(Server_Game *game, const rules::CardScriptLibrary &library, const Server_Card *card);

/// Evaluates whether a grant with timestamp @p grantStamp survives @p loss. @p sameLineAsRemoval: the grant sits on a
/// `RemoveAllAbilities$` line, which applies the removal first and the grant after it ("loses all abilities and has
/// ..."), so it outlives that line's own removal when no other removal shares the stamp.
GrantedSurvival grantedSurvives(const AbilityLoss &loss, quint64 grantStamp, bool sameLineAsRemoval = false);

#endif
