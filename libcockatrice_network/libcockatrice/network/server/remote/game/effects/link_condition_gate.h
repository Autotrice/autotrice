#ifndef COCKATRICE_SERVER_LINK_CONDITION_GATE_H
#define COCKATRICE_SERVER_LINK_CONDITION_GATE_H

#include "../effect_handler.h"

#include <QList>
#include <QString>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/link_condition.h>

/**
 * CONDITION-GATE: measures a chain link's `ConditionPresent$` / `ConditionDefined$` / `ConditionCompare$` gate
 * (rules::LinkGate) when the resolver plans the link. Planning only: it changes nothing.
 */
namespace linkgate
{

/// The value check() returns when the link's condition fails: the link does nothing.
const QString &skip();

/// The server's zone name (ZoneNames) for a Forge `ConditionZone$` word other than Battlefield: the server keys its
/// zones `grave`, `hand` and so on, so the Forge word itself finds no zone.
const char *conditionZoneName(const QString &forgeZone);

/// Measures the gate of @p links[@p index] (the resolve's supported links as written, before
/// rules::LinkGate::without) when the resolver plans it. Returns an empty string when the link runs (or has no gate
/// the generic reader owns), skip() when the condition fails, or the refusal reason (the resolve stays manual). A
/// battlefield count behind an earlier link that may change the battlefield, or a state-dependent selector behind any
/// earlier effect, is refused: the gate is measured before the earlier links run.
QString check(const QList<rules::ScriptAbility> &links, int index, const EffectPlanContext &ctx);

} // namespace linkgate

#endif
