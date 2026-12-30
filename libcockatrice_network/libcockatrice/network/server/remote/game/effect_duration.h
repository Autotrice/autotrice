/** @file effect_duration.h
 *  @brief DURATION-RECORD: how long a temporary effect lasts, as one value.
 *  @ingroup ServerLogic
 *
 *  An EndOfTurnBuff records its lifetime in a Duration instead of a handful of flags. expiredAt() answers the
 *  clock questions (turn end, a player's turn starting, a player's upkeep starting, end of combat); "the source left /
 * untapped / changed hands" needs the live battlefields and stays in Server_Game::buffSourceHolds, which reads the
 * source fields.
 */

#ifndef COCKATRICE_EFFECT_DURATION_H
#define COCKATRICE_EFFECT_DURATION_H

#include <QObject>
#include <QPointer>
#include <QVariant>
#include <QVariantMap>
#include <QtGlobal>

namespace serverrules
{

/// A point in the game at which temporary effects are looked at.
struct DurationMoment
{
    enum Kind
    {
        TurnEnd,     ///< @ref activePlayer's turn, number @ref turn, is ending
        TurnStart,   ///< @ref activePlayer's turn is beginning
        EndOfCombat, ///< the combat phase is over
        UpkeepStart, ///< @ref activePlayer's upkeep is beginning (the untap step is over); @ref turn is the turn number
        UpkeepEnd,   ///< @ref activePlayer's upkeep is over (the draw step begins); @ref turn is the turn number
        /// A permanent was turned face down. @ref subject names that permanent (null: every face-down-bound effect is
        /// checked, as a direct sweep call asks); only a UntilFaceDown duration expires here.
        FaceDown,
        /// A temporary copy's source is checked against the live battlefield (Server_Game::recomputeStatics). The
        /// caller sets @ref sourceHolds for the subject being checked: a WhileSource duration tied to a source that
        /// no longer holds expires here.
        SourceCheck,
    };
    Kind kind = TurnEnd;
    /// TurnStart: the player whose turn begins. TurnEnd: the player whose turn ends (the OUTGOING one; the turn hooks
    /// run after the active player has already changed, so a caller passes the player it captured before that), or -1
    /// when no turn-bound duration is asked about.
    int activePlayer = -1;
    int turn = -1; ///< TurnEnd: the number of the turn that is ending
    /// TurnEnd: the seat's turn was passed over (a player who left): it would have begun but is not a turn taken, so a
    /// duration counting real turns does not count it.
    bool skippedSeat = false;
    /// FaceDown: the permanent that was turned face down (a Server_Card*); null checks every such permanent.
    const void *subject = nullptr;
    /// SourceCheck: whether the checked effect's source still holds. Set per subject by sweepDurations.
    bool sourceHolds = true;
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
        /// ends as the turn of @ref playerId that is later than @ref sinceTurn ends ("until the end of your next
        /// turn"): not when it begins (UntilPlayerTurn), and not at the end of the turn it was made in.
        UntilEndOfPlayerTurn,
        /// lasts only while the effect's source holds (stays on the battlefield; with @ref sourceController under that
        /// controller; with @ref sourceTapped tapped): `AsLongAsInPlay`, `AsLongAsControl`, `UntilUntaps`. Never
        /// expires on a clock and, unlike Permanent, makes no emblem. Server_Game::pruneEffectStatics ends it.
        WhileSource,
        /// ends as @ref playerId's upkeep begins in a turn later than @ref sinceTurn ("until your next upkeep"); at the
        /// end of that turn when the upkeep never began.
        UntilUpkeep,
        /// ends as @ref playerId's upkeep is over in a turn later than @ref sinceTurn ("until the end of your next
        /// upkeep"); at the end of that turn when the upkeep never ended.
        UntilUpkeepEnd,
        /// ends as the turn after @ref sinceTurn ends ("this turn and next turn"): whoever's turn that is.
        ThisAndNextTurn,
        /// ends when the permanent is turned face down (a temporary copy's Duration$ UntilFacedown).
        UntilFaceDown,
    };
    Kind kind = Kind::EndOfTurn;
    int playerId = -1; ///< UntilPlayerTurn, UntilEndOfPlayerTurn, UntilUpkeep
    int sinceTurn = 0; ///< UntilEndOfPlayerTurn, UntilUpkeep: the number of the turn the effect was made in
    /// UntilEndOfPlayerTurn: the effect does nothing until @ref playerId's next turn (later than @ref sinceTurn) has
    /// begun ("during that player's next turn", RepeatEach NextTurnForEachPlayer); it still ends with that turn.
    bool startsAtPlayerTurn = false;

    /// Perpetual: the card object (a Server_Card) the effect stays with.
    QPointer<QObject> card;

    /// "For as long as" a source permanent stays: its stable serial (0: not tied to one; never dereferenced, only
    /// compared with the live battlefields), its zone-change count, the controller it must keep (-1: any) and whether
    /// it must stay tapped. Orthogonal to @ref kind: the turn's end still ends it unless the kind is Permanent.
    quintptr sourceKey = 0;
    int sourceZoneChanges = 0;
    int sourceController = -1;
    bool sourceTapped = false;
    /// WhileSource: the source must also stay attached to the subject (a Clone `UntilUnattached`).
    bool sourceAttached = false;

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
    /// Until the end of @p player's next turn, made during turn number @p madeInTurn.
    static Duration untilEndOfTurnOf(int player, int madeInTurn)
    {
        Duration d;
        d.kind = Kind::UntilEndOfPlayerTurn;
        d.playerId = player;
        d.sinceTurn = madeInTurn;
        return d;
    }
    /// During @p player's next turn only: inactive until that turn begins, over as it ends.
    static Duration duringNextTurnOf(int player, int madeInTurn)
    {
        Duration d = untilEndOfTurnOf(player, madeInTurn);
        d.startsAtPlayerTurn = true;
        return d;
    }
    /// Whether the effect applies at the moment the game is in turn @p turn of @p activePlayer: always, except while
    /// it waits for its player's next turn.
    bool appliesAt(int activePlayer, int turn) const
    {
        return !startsAtPlayerTurn || (activePlayer == playerId && turn > sinceTurn);
    }
    /// Until @p player's next upkeep begins, made during turn number @p madeInTurn.
    static Duration untilUpkeepOf(int player, int madeInTurn)
    {
        Duration d;
        d.kind = Kind::UntilUpkeep;
        d.playerId = player;
        d.sinceTurn = madeInTurn;
        return d;
    }
    /// Until @p player's upkeep is over in a later turn than @p madeInTurn.
    static Duration untilUpkeepEndOf(int player, int madeInTurn)
    {
        Duration d = untilUpkeepOf(player, madeInTurn);
        d.kind = Kind::UntilUpkeepEnd;
        return d;
    }
    /// This turn (number @p madeInTurn) and the next one.
    static Duration thisAndNextTurn(int madeInTurn)
    {
        Duration d;
        d.kind = Kind::ThisAndNextTurn;
        d.sinceTurn = madeInTurn;
        return d;
    }
    /// While the source stays: on the battlefield, and (when >= 0) under @p controller, and (when @p tapped) tapped.
    static Duration whileSource(int controller, bool tapped)
    {
        Duration d;
        d.kind = Kind::WhileSource;
        d.sourceController = controller;
        d.sourceTapped = tapped;
        return d;
    }
    static Duration endOfCombat()
    {
        Duration d;
        d.kind = Kind::EndOfCombat;
        return d;
    }
    static Duration untilFaceDown()
    {
        Duration d;
        d.kind = Kind::UntilFaceDown;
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
        return kind == o.kind && playerId == o.playerId && sinceTurn == o.sinceTurn &&
               startsAtPlayerTurn == o.startsAtPlayerTurn && card == o.card && sourceKey == o.sourceKey &&
               sourceZoneChanges == o.sourceZoneChanges && sourceController == o.sourceController &&
               sourceTapped == o.sourceTapped && sourceAttached == o.sourceAttached;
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
            return duration.kind == Duration::Kind::EndOfTurn || duration.kind == Duration::Kind::EndOfCombat ||
                   ((duration.kind == Duration::Kind::UntilEndOfPlayerTurn ||
                     duration.kind == Duration::Kind::UntilUpkeep || duration.kind == Duration::Kind::UntilUpkeepEnd) &&
                    duration.playerId == moment.activePlayer && moment.turn > duration.sinceTurn) ||
                   (duration.kind == Duration::Kind::ThisAndNextTurn && !moment.skippedSeat &&
                    moment.turn > duration.sinceTurn);
        case DurationMoment::TurnStart:
            return duration.kind == Duration::Kind::UntilPlayerTurn && duration.playerId == moment.activePlayer;
        case DurationMoment::EndOfCombat:
            return duration.kind == Duration::Kind::EndOfCombat;
        case DurationMoment::UpkeepStart:
            return duration.kind == Duration::Kind::UntilUpkeep && duration.playerId == moment.activePlayer &&
                   moment.turn > duration.sinceTurn;
        case DurationMoment::UpkeepEnd:
            return duration.kind == Duration::Kind::UntilUpkeepEnd && duration.playerId == moment.activePlayer &&
                   moment.turn > duration.sinceTurn;
        case DurationMoment::FaceDown:
            return duration.kind == Duration::Kind::UntilFaceDown;
        case DurationMoment::SourceCheck:
            return duration.kind == Duration::Kind::WhileSource && duration.tiedToSource() && !moment.sourceHolds;
    }
    return false;
}

/// The duration as undo-step data. A Perpetual card is not stored (a QPointer cannot be written down): the caller that
/// records a Perpetual duration puts @ref Duration::card back itself.
inline QVariantMap toVariant(const Duration &d)
{
    return QVariantMap{
        {QStringLiteral("kind"), int(d.kind)},           {QStringLiteral("player"), d.playerId},
        {QStringLiteral("since"), d.sinceTurn},          {QStringLiteral("src"), static_cast<qulonglong>(d.sourceKey)},
        {QStringLiteral("srcZc"), d.sourceZoneChanges},  {QStringLiteral("srcCtl"), d.sourceController},
        {QStringLiteral("srcTapped"), d.sourceTapped},   {QStringLiteral("srcAttached"), d.sourceAttached},
        {QStringLiteral("starts"), d.startsAtPlayerTurn}};
}

/// Reads toVariant()'s output; anything else (a step written before durations were recorded, or none) is EndOfTurn.
inline Duration durationFrom(const QVariant &value)
{
    Duration d;
    const QVariantMap m = value.toMap();
    if (m.isEmpty()) {
        return d;
    }
    const int kind = m.value(QStringLiteral("kind")).toInt();
    if (kind < int(Duration::Kind::EndOfTurn) || kind > int(Duration::Kind::UntilFaceDown)) {
        return d;
    }
    d.kind = static_cast<Duration::Kind>(kind);
    d.playerId = m.value(QStringLiteral("player"), -1).toInt();
    d.sinceTurn = m.value(QStringLiteral("since")).toInt();
    d.sourceKey = static_cast<quintptr>(m.value(QStringLiteral("src")).toULongLong());
    d.sourceZoneChanges = m.value(QStringLiteral("srcZc")).toInt();
    d.sourceController = m.value(QStringLiteral("srcCtl"), -1).toInt();
    d.sourceTapped = m.value(QStringLiteral("srcTapped")).toBool();
    d.sourceAttached = m.value(QStringLiteral("srcAttached")).toBool();
    d.startsAtPlayerTurn = m.value(QStringLiteral("starts")).toBool();
    return d;
}

} // namespace serverrules

#endif
