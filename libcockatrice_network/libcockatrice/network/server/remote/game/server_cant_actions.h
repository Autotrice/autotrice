#ifndef SERVER_CANT_ACTIONS_H
#define SERVER_CANT_ACTIONS_H

#include <QString>

namespace rules
{
class CardScriptLibrary;
}
class Server_Card;
class Server_Player;

/**
 * CANT-ACTION: the `CantDraw`, `CantSacrifice`, `CantPutCounter`, `IgnoreLegendRule` and `DrawFromBottom` statics
 * (rules::CantDrawStatic and kin) read from the live board on every call. Nothing is stored, so there is nothing to
 * clear on a zone change, undo or reconnect, and a restriction ends when its source leaves. Every answer is permissive
 * with automation off, and a static whose selector or condition can't be answered restricts nothing.
 */
namespace serverrules
{

/// The most cards @p player may draw this turn, or -1 when no static limits them. A CantDraw without DrawLimit$ is 0.
int drawLimit(const Server_Player *player);

/// True while @p player draws from the bottom of their library (a DrawFromBottom static names them).
bool drawsFromBottom(const Server_Player *player);

/// The ways a permanent leaves the battlefield that a `Mode$ CantSacrifice` / `Mode$ CantExile` static can stop.
enum class CantLeaveAction
{
    Sacrifice, ///< `Mode$ CantSacrifice` (and an Animate's granted line of it)
    Exile,     ///< `Mode$ CantExile`
};

/// True while @p card may be moved by @p action: for a cost (@p forCost) or by an effect, caused by @p causePlayer's
/// spell or ability (a triggered one when @p causeTriggered). The one check canSacrifice and canExile wrap.
bool canLeave(const Server_Card *card,
              CantLeaveAction action,
              bool forCost,
              Server_Player *causePlayer = nullptr,
              bool causeTriggered = false);

/// True while @p card can't be sacrificed: for a cost (@p forCost) or by an effect. @p causePlayer is the player
/// whose spell or ability causes the sacrifice (null when unknown); a `ValidCause$ SpellAbility.OppCtrl` static only
/// stops one they control as an opponent of the static's controller, and an unknown cause is never allowed.
bool canSacrifice(const Server_Card *card,
                  bool forCost,
                  Server_Player *causePlayer = nullptr,
                  bool causeTriggered = false);

/// True while @p card can't be exiled by a spell or ability. @p causeTriggered is true when a triggered ability
/// causes the exile; a `Mode$ CantExile | ValidCause$ Triggered.YouCtrl` static only stops one its controller controls
/// (@p causePlayer). Costs are never stopped.
bool canExile(const Server_Card *card, Server_Player *causePlayer, bool causeTriggered);

/// True while @p card may crew or saddle: no `Mode$ ...CantCrew...` static covers it.
bool canCrew(const Server_Card *card);

/// True while @p card may phase out: no `Mode$ CantPhaseOut` static covers it.
bool canPhaseOut(const Server_Card *card);

/// True while @p card may phase in: no `Mode$ CantPhaseIn` static covers it.
bool canPhaseIn(const Server_Card *card);

/// True while @p player may become the monarch: no `Mode$ CantBecomeMonarch` static names them.
bool canBecomeMonarch(const Server_Player *player);

/// True while the spell @p card on the stack may be copied: its own `Mode$ CantBeCopied | EffectZone$ Stack` line
/// ("this spell can't be copied") is absent.
bool canBeCopied(const Server_Card *card);

/// Latches `CantCopy$ True` of the line the offered ability/trigger token @p token stands for (read from its live
/// source's printed face) on the token, so canBeCopied still answers once the source has left (CR 113.7a). Call it
/// right after the token's source is set.
void latchOfferedCantCopy(const rules::CardScriptLibrary &library, Server_Card *token);

/// True while an effect @p causePlayer controls may make @p player discard: no `Mode$ CantDiscard` static names them
/// against that cause. A cause nobody recorded (null) is refused when the static names an opposing cause.
bool canDiscard(const Server_Player *player, const Server_Player *causePlayer);

/// True while @p card may transform: no `Mode$ ...CantTransform...` static covers it.
bool canTransform(const Server_Card *card);

/// True while a counter of @p counterType (any server spelling) may be put on @p card.
bool canPutCounter(const Server_Card *card, const QString &counterType);

/// True while @p player may get a counter named @p counterName (poison, energy, ...).
bool canPutPlayerCounter(const Server_Player *player, const QString &counterName);

/// True while the legend rule applies to @p card: no IgnoreLegendRule static covers it.
bool legendRuleApplies(const Server_Card *card);

} // namespace serverrules

#endif
