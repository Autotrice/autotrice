/** @file effect_duration.h
 *  @brief DURATION-RECORD: how long a temporary effect lasts, as one value.
 *  @ingroup ServerLogic
 *
 *  An EndOfTurnBuff records its lifetime in a Duration instead of a handful of flags. expiredAt() answers the three
 *  clock questions (turn end, a player's turn starting, end of combat); "the source left / untapped / changed hands"
 *  needs the live battlefields and stays in Server_Game::buffSourceHolds, which reads the source fields.
 */

#ifndef COCKATRICE_EFFECT_DURATION_H
#define COCKATRICE_EFFECT_DURATION_H

#include <QObject>
#include <QPointer>
#include <QtGlobal>

namespace serverrules
{

/// A point in the game at which temporary effects are looked at.
struct DurationMoment
{
    enum Kind
    {
        TurnEnd,     ///< the turn is ending
        TurnStart,   ///< @ref activePlayer's turn is beginning
        EndOfCombat, ///< the combat phase is over
    };
    Kind kind = TurnEnd;
    int activePlayer = -1; ///< TurnStart only
};

struct Duration
{
    enum class Kind
    {
        EndOfTurn,       ///< until the turn ends (the default)
        Permanent,       ///< kept past the turn's end; lasts until the permanent leaves the battlefield
        Perpetual,       ///< like Permanent, and follows @ref card through every zone
        UntilPlayerTurn, ///< ends when @ref playerId's next turn begins
        EndOfCombat,     ///< ends with the combat phase (and at the turn's end if combat never ended it)
    };
    Kind kind = Kind::EndOfTurn;
    int playerId = -1; ///< UntilPlayerTurn

    /// Perpetual: the card object (a Server_Card) the effect stays with.
    QPointer<QObject> card;

    /// "For as long as" a source permanent stays: its address (0: not tied to one; never dereferenced, only compared
    /// with the live battlefields), its zone-change count, the controller it must keep (-1: any) and whether it must
    /// stay tapped. Orthogonal to @ref kind: the turn's end still ends it unless the kind is Permanent.
    quintptr sourceKey = 0;
    int sourceZoneChanges = 0;
    int sourceController = -1;
    bool sourceTapped = false;

    static Duration permanent()
    {
        Duration d;
        d.kind = Kind::Permanent;
        return d;
    }
    /// Until @p player's next turn begins; a negative player is no player: the effect ends with the turn.
    static Duration untilTurnOf(int player)
    {
        Duration d;
        if (player >= 0) {
            d.kind = Kind::UntilPlayerTurn;
            d.playerId = player;
        }
        return d;
    }
    static Duration endOfCombat()
    {
        Duration d;
        d.kind = Kind::EndOfCombat;
        return d;
    }
    static Duration perpetualOn(QObject *subject)
    {
        Duration d;
        d.kind = Kind::Perpetual;
        d.card = subject;
        return d;
    }

    bool tiedToSource() const
    {
        return sourceKey != 0;
    }

    bool operator==(const Duration &o) const
    {
        return kind == o.kind && playerId == o.playerId && card == o.card && sourceKey == o.sourceKey &&
               sourceZoneChanges == o.sourceZoneChanges && sourceController == o.sourceController &&
               sourceTapped == o.sourceTapped;
    }
    bool operator!=(const Duration &o) const
    {
        return !(*this == o);
    }
};

/// Whether an effect lasting @p duration is over at @p moment.
inline bool expiredAt(const Duration &duration, const DurationMoment &moment)
{
    switch (moment.kind) {
        case DurationMoment::TurnEnd:
            return duration.kind == Duration::Kind::EndOfTurn || duration.kind == Duration::Kind::EndOfCombat;
        case DurationMoment::TurnStart:
            return duration.kind == Duration::Kind::UntilPlayerTurn && duration.playerId == moment.activePlayer;
        case DurationMoment::EndOfCombat:
            return duration.kind == Duration::Kind::EndOfCombat;
    }
    return false;
}

} // namespace serverrules

#endif
