// Mode$ Attacks: a creature declared as an attacker when the attackers are confirmed (trigger_attacks.h).
// Mode$ AttackersDeclared (once per declaration) is triggers/attackers_declared.cpp.

#include "../trigger_mode.h"

namespace rules
{

namespace
{

void parseAttacks(const ScriptAbility &trigger, TriggerSpec &spec)
{
    spec.event = TriggerSpec::Event::Attacks;
    spec.attacks = AttacksSpec::parse(trigger);
    spec.selfOnly = spec.attacks.selfOnly;
    spec.validCard = spec.attacks.attackers;
    spec.unsupported.append(spec.attacks.unsupported);
}

/// The attacker passes ValidCard$ (a clear yes only), `Alone$ True` and `Attacked$`. A battle is accepted only when the
/// trigger names no target or lists `Battle`.
bool attackMatches(const TriggerSpec &spec, const TriggerContext &context)
{
    const AttacksSpec &attacks = spec.attacks;
    if (attacks.alone && !context.attackAlone) {
        return false;
    }
    if (!attacks.attacked.any) {
        // A battle is the only target the server leaves unknown.
        const auto kind = !context.attackedKnown            ? AttackTargets::Kind::Battle
                          : context.attackedIsPlaneswalker ? AttackTargets::Kind::Planeswalker
                                                           : AttackTargets::Kind::Player;
        if (!attacks.attacked.accepts(kind, context.attackedYours)) {
            return false;
        }
    }
    return spec.validCard.matches(context.facts) == Match::Yes && attacks.selfState.matches(context.facts);
}

} // namespace

void registerAttacksTrigger(TriggerModeRegistry &registry)
{
    TriggerMode mode;
    mode.name = QStringLiteral("Attacks");
    mode.apis = {QStringLiteral("Attacks")};
    mode.parse = parseAttacks;
    mode.checksChain = true;

    TriggerEventRule attacks;
    attacks.event = TriggerSpec::Event::Attacks;
    attacks.matches = attackMatches;
    attacks.subjectIsAttacker = true;
    attacks.subjectIsLive = true;
    attacks.defaultText = QStringLiteral("When a creature attacks.");
    mode.events.append(attacks);

    registry.add(mode);
}

} // namespace rules
