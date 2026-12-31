#ifndef SERVER_EFFECT_SUPPORT_INTERNAL_H
#define SERVER_EFFECT_SUPPORT_INTERNAL_H

// Helpers shared by the effect_support*.cpp files, which were file-local to effect_support.cpp before #4657
// split it. Only those files include this header; everyone else includes effect_support.h.

#include "effect_support_replacement_gates.h"

#include <libcockatrice/rules/replacement_spec.h>

namespace effectsupport
{

/// Which result the player who owns the counters wants (CR 616.1: the affected player orders the lines).
enum class CounterWish
{
    Most,   ///< a counter that helps (+1/+1, loyalty, energy, experience)
    Fewest, ///< a counter that hurts (-1/-1, stun, poison)
    Unknown ///< no clear wish: the fixed order (plus one, doubling, minus one) stays
};

const QMap<QString, QString> *svarsOf(const EffectPlanContext &ctx);
bool isPrintedTriggerOffer(int trigger);
rules::BoardView boardFor(const EffectPlanContext &ctx,
                          bool listLibrary,
                          bool listExiledWith = false,
                          int *unsure = nullptr,
                          bool placeUnsure = false,
                          const Server_Player *readableHand = nullptr);
bool preventsIntoCounters(const rules::ReplacementSpec &spec, const rules::ScriptAbility &line);
bool countersEvenIfUnpreventable(const rules::ScriptAbility &line);
rules::Match yesOrNo(bool value);
const Server_Card *firstBlocker(const rules::CardScriptLibrary &library,
                                const QList<Server_Player *> &players,
                                int events,
                                const Server_Card *affected,
                                const QString &origin,
                                const QString &destination,
                                bool redirectsBlock,
                                bool appliesPrevention = false,
                                bool appliesDamageAmount = false,
                                const Server_Card *cause = nullptr,
                                const EventSubject &subject = {});
EventGateResult gateResult(Server_Game *game,
                           const Server_Card *replacer,
                           const QString &gapSource,
                           const QString &gapApi,
                           const QString &gapSite);
CounterWish counterWish(const QString &normalizedType);

} // namespace effectsupport

#endif // SERVER_EFFECT_SUPPORT_INTERNAL_H
