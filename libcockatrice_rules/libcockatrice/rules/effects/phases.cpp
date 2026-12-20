// Phases: the support side (PHASING), and EndTurn (exile the stack, end the turn). The resolve side is
// game/effects/phases_handler.cpp in the network library.
//
// Supported: phasing out the targets (ValidTgts$, one or several), a Defined$ subject (Self, Targeted, Enchanted,
// Equipped, Valid <selector>...), the creatures of the target player (`ValidTgts$ Player` with `AllValid$
// Creature.TargetedPlayerCtrl`), any number of a Defined$ subject's cards (`AnyNumber$ True`: the caster picks), and
// the swap "phased-out creatures phase in, creatures with phasing phase out"
// (AllValid$ + PhaseInOrOut$). Everything else on the link is refused with its own reason: other AllValid$ and
// PhaseInOrOut$ forms, WontPhaseInNormal$, RememberAffected$, UnlessCost$, Tapped$, Condition*.

#include "../effect_registry.h"
#include "../target_spec.h"

namespace rules
{

namespace
{

/// `AllValid$ Creature.hasKeywordPhasing,Card.phasedOutCreature | PhaseInOrOut$ True` (Time and Tide).
bool isPhasingSwap(const ScriptAbility &ability)
{
    QStringList parts;
    for (const QString &part : ability.param(QStringLiteral("AllValid")).split(QLatin1Char(','))) {
        parts.append(part.trimmed());
    }
    parts.sort();
    return parts == QStringList{"Card.phasedOutCreature", "Creature.hasKeywordPhasing"} &&
           ability.param(QStringLiteral("PhaseInOrOut")).trimmed() == QLatin1String("True") &&
           !ability.has(QStringLiteral("ValidTgts")) && !ability.has(QStringLiteral("Defined"));
}

QStringList checkPhases(const ScriptAbility &ability, bool playerChosen, const QMap<QString, QString> *svars)
{
    static const QSet<QString> allowed = {"ValidTgts", "TargetMin",    "TargetMax", "Defined",
                                          "AllValid",  "PhaseInOrOut", "AnyNumber"};
    // TargetMax$ / TargetMin$ may be an amount the server counts ("any number of target permanents you control" is
    // `TargetMax$ MaxTgts`, `Count$Valid Permanent.nonLand+YouCtrl`); with the face's SVars at hand it is judged as
    // one, and a count the server can't read stays `expr:Phases.TargetMax`.
    QStringList reasons = checkLinkParams(ability, allowed, playerChosen, svars);
    // "Any number of them phase out": a choice among the cards Defined$ names, so one has to name them.
    if (ability.has(QStringLiteral("AnyNumber")) &&
        (ability.param(QStringLiteral("AnyNumber")).trimmed() != QLatin1String("True") ||
         !ability.has(QStringLiteral("Defined")) || ability.has(QStringLiteral("ValidTgts")) ||
         ability.has(QStringLiteral("AllValid")))) {
        reasons.append(QStringLiteral("param:Phases.AnyNumber"));
    }
    const bool all = ability.has(QStringLiteral("AllValid"));
    const bool inOrOut = ability.has(QStringLiteral("PhaseInOrOut"));
    if (all || inOrOut) {
        const QString valid = ability.param(QStringLiteral("AllValid")).trimmed();
        if (isPhasingSwap(ability)) {
            return reasons;
        }
        if (all && !inOrOut && valid == QLatin1String("Creature.TargetedPlayerCtrl") &&
            !ability.has(QStringLiteral("Defined"))) {
            const TargetSpec target = TargetSpec::parse(ability.param(QStringLiteral("ValidTgts")));
            if (target.players != TargetSpec::None && !target.hasCards) {
                return reasons;
            }
        }
        if (all) {
            reasons.append(QStringLiteral("param:Phases.AllValid"));
        }
        if (inOrOut) {
            reasons.append(QStringLiteral("param:Phases.PhaseInOrOut"));
        }
    }
    if (ability.has(QStringLiteral("ValidTgts")) &&
        TargetSpec::parse(ability.param(QStringLiteral("ValidTgts"))).players != TargetSpec::None) {
        reasons.append(QStringLiteral("valid:Player"));
    }
    return reasons;
}

/// `DB$ EndTurn` (Day's Undoing, Discontinuity): exile the stack and end the turn. `Defined$ ActivePlayer` is the
/// player whose turn it ends (the only turn there is to end); any other parameter (a different player, Time Stop's
/// combat handling...) is refused with its own reason.
QStringList checkEndTurn(const ScriptAbility &ability, bool playerChosen, const QMap<QString, QString> *svars)
{
    static const QSet<QString> allowed = {"Defined"};
    QStringList reasons = checkLinkParams(ability, allowed, playerChosen, svars);
    if (ability.has(QStringLiteral("Defined"))) {
        const QString who = ability.param(QStringLiteral("Defined")).trimmed();
        reasons.removeAll(QStringLiteral("defined:EndTurn.") + who);
        if (who != QLatin1String("ActivePlayer")) {
            reasons.append(QStringLiteral("param:EndTurn.Defined"));
        }
    }
    return reasons;
}

} // namespace

void registerPhasesChecks(EffectRegistry &registry)
{
    EffectCheck check;
    check.check = [](const ScriptAbility &ability, bool playerChosen) {
        return checkPhases(ability, playerChosen, nullptr);
    };
    check.checkWithSvars = checkPhases;
    registry.add(QStringLiteral("Phases"), check);

    EffectCheck endTurn;
    endTurn.check = [](const ScriptAbility &ability, bool playerChosen) {
        return checkEndTurn(ability, playerChosen, nullptr);
    };
    endTurn.checkWithSvars = checkEndTurn;
    registry.add(QStringLiteral("EndTurn"), endTurn);
}

} // namespace rules
