#ifndef SERVER_EFFECT_SUPPORT_IDENTITY_H
#define SERVER_EFFECT_SUPPORT_IDENTITY_H

#include "effect_handler.h"

#include <QMap>
#include <QString>

class Server_Card;
struct EffectStatic;

/**
 * CR 400.7 object identity: whether a recorded card is still the same object, and the source an offered trigger or
 * ability came from.
 * Part of effect_support.h (#4657); include this header for these helpers alone.
 */
namespace effectsupport
{

/// CR 400.7 / 608.2b: whether a recorded object (a card and the zone-change count it had when recorded) is still the
/// same object, is gone or is a new object, or the server has no record to judge it by (Unknown).
enum class ObjectState
{
    Same,
    Gone,
    Unknown
};

/// The state of @p card compared with the zone-change count @p recordedZoneChanges it had when recorded. A negative
/// record is Unknown (nothing to compare with).
[[nodiscard]] ObjectState objectState(const Server_Card *card, int recordedZoneChanges);

/// The state of the source an offered trigger or activated ability came from, from its recorded source and
/// getOfferedSourceZoneChanges(). An offer with no recorded source zone count is Unknown.
[[nodiscard]] ObjectState offeredSourceState(const Server_Card *spell);

/// The state of the source of @p ctx's spell (same as offeredSourceState(ctx.spell)).
[[nodiscard]] inline ObjectState offeredSourceState(const EffectPlanContext &ctx)
{
    return offeredSourceState(ctx.spell);
}

/// CR 400.7, 607.2a: the zone-change count of the object that @p host was when it made the resolving @p spell: the
/// count recorded on its trigger or ability token, so a host that left and came back since is not that object. A spell
/// (its own source), or a token that recorded no count, gives the count @p host has now. @p host must not be null.
[[nodiscard]] int zoneChangesAsSource(const Server_Card *spell, const Server_Card *host);

/// Whether the permanent the resolving ability came from is still on the battlefield as the same object (CR 400.7).
/// `Duration$ UntilHostLeavesPlay` does nothing when it is not (CR 610.3c).
[[nodiscard]] bool sourceStaysOnBattlefield(const EffectPlanContext &ctx);

/// The source card of an offered trigger as the same object (or, for a battlefield source that left, the object it
/// became one zone change later). Null when the token has no recorded source, it ceased to exist, or it moved again
/// (CR 400.7: a new object, unknown). Never guessed from the event card.
[[nodiscard]] Server_Card *triggerSourceFor(const Server_Card *spell);

/// CR 113.7a / 608.2h: the card an offered trigger came from when it has left its battlefield or stack and is now in
/// another zone, so its last-known information is read from the card in that zone. Null when the source is not gone,
/// has ceased to exist (a token), or is a new object on a battlefield or the stack (CR 400.7).
[[nodiscard]] Server_Card *departedOfferedSource(const Server_Card *spell);

/// CR 113.7a: the card whose script the resolving ability's lines come from: the spell itself, the ability's source
/// permanent, that source where it went when it left, or the card the source's own leaves event became. Null when no
/// such object is left (a token that ceased to exist, a new object by CR 400.7): the ability on the stack still names
/// it.
[[nodiscard]] Server_Card *scriptSourceOf(const EffectPlanContext &ctx);

/// CR 603.7: fills in where the delayed trigger @p entry, made by the resolving ability, reads its line @p svar from.
/// With a script source (scriptSourceOf) the entry follows that object; without one it is detached and keeps the name
/// and face of the ability on the stack. False when the face that holds @p svar as @p svars does isn't found.
[[nodiscard]] bool bindDelayedTriggerSource(const EffectPlanContext &ctx,
                                            const QMap<QString, QString> &svars,
                                            const QString &svar,
                                            EffectStatic &entry);

} // namespace effectsupport

#endif // SERVER_EFFECT_SUPPORT_IDENTITY_H
