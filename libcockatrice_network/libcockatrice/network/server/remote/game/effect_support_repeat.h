#ifndef SERVER_EFFECT_SUPPORT_REPEAT_H
#define SERVER_EFFECT_SUPPORT_REPEAT_H

#include "effect_handler.h"

#include <QList>
#include <QString>
#include <functional>
#include <libcockatrice/rules/card_script.h>

class Server_Card;
class Server_Game;
class Server_Player;

/**
 * Repeat and RepeatEach planning (defined in effects/repeat_expand.cpp): passes, stop verdicts and blockers.
 * Part of effect_support.h (#4657); include this header for these helpers alone.
 */
namespace effectsupport
{

/// ALTER-REPEAT (effects/repeat_expand.cpp): runs @p pass on a `Repeat` link's RepeatSubAbility$ head once per pass,
/// MaxRepeat$ (worked out through @p ctx and the live @p players) times in a row. Sets @p halted and @p refusal when
/// the count can't be read or is too big to plan.
void repeatPasses(const rules::ScriptAbility &link,
                  EffectPlanContext ctx,
                  const QList<Server_Player *> &players,
                  bool *halted,
                  QString *refusal,
                  const std::function<void(const rules::ScriptAbility &pass)> &pass,
                  bool *lazy = nullptr);

/// RP1: a Repeat with a stop param (RepeatCheckSVar$, RepeatDefined$, RepeatPresent$). repeatPasses plans its first
/// pass and the resolver keeps the link as a marker; at the marker repeatVerdict measures the planned state.
bool hasRepeatStop(const rules::ScriptAbility &link);

/// The most passes an optional Repeat runs, one more than a Commander library has cards. The passes made stay.
constexpr int kMaxOptionalPasses = 100;
/// The most links a RepeatEach expansion may splice. Large enough for a board-wide loop (Ezuri's Predation is
/// three links per opposing creature), while still bounding a runaway script.
constexpr int kMaxRepeatLinks = 1024;

enum class RepeatVerdict
{
    Stop,
    Again,
    Refuse, ///< @p why is the gap key
};

/// RP1: whether the marker's loop plans another pass, after @p passes passes, with @p ctx reading the planned state.
/// t8-988: @p live says the pass has run and nothing is planned ahead of the marker (a resumed segment opens on it), so
/// a set is counted in the zones its cards really are in, not the ones the pass is planned to leave them in.
RepeatVerdict
repeatVerdict(const rules::ScriptAbility &marker, EffectPlanContext ctx, int passes, QString *why, bool live = false);

/// REPEAT-REMEMBERED (effects/repeat_expand.cpp): why a RepeatEach at @p marker in @p links can't iterate over @p
/// cards, the cards the planner has remembered so far; empty when it can. Only the producers the planner tracks
/// (Destroy and DestroyAll `RememberDestroyed`, Discard `RememberDiscarded`, Sacrifice `RememberSacrificed`) may come
/// earlier; any other link that remembers or forgets would make the list wrong, and one with no producer reads another
/// resolve. A card that left the battlefield after a Destroy/Sacrifice has no controller to read. The result is a gap
/// key.
QString
rememberedRepeatBlocker(const QList<rules::ScriptAbility> &links, int marker, const QList<Server_Card *> &cards);

/// `RepeatCards$ Card.IsImprinted` (effects/repeat_expand.cpp): why a RepeatEach at @p marker in @p links can't loop
/// over @p cards, the cards this resolve imprinted; empty when it can. Only a `DigUntil | ImprintFound` may produce
/// them (rules::imprintedPoolSplicable), and each card must be in a zone with an owner (the resolver pauses first, so
/// they are where they landed). The result is a gap key.
QString imprintedRepeatBlocker(const QList<rules::ScriptAbility> &links,
                               int marker,
                               const QList<Server_Card *> &cards,
                               bool typesLoop = false);

/// RepeatEach `StartingWith$` (effects/repeat_expand.cpp): @p each in turn order (seat order, honouring a reversed
/// turn order), starting with @p caster, or with the player after them when @p afterCaster (`Opponent`).
QList<Server_Player *> inTurnOrderFrom(const Server_Game *game,
                                       const QList<Server_Player *> &each,
                                       const Server_Player *caster,
                                       bool afterCaster);

} // namespace effectsupport

#endif // SERVER_EFFECT_SUPPORT_REPEAT_H
