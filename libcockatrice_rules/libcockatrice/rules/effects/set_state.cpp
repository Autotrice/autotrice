// SetState (Transform, Flip, TurnFaceDown and TurnFaceUp): the support side. The resolve side is
// game/effects/set_state_handler.cpp in the network library. The parsing is rules::SetStateSpec (XFORM-S1a); only
// `Mode$ Transform`, `Mode$ Flip` and `Mode$ TurnFaceDown` (without FaceDownPower$ and the like) and `Mode$ TurnFaceUp`
// on the source itself or one targeted permanent are resolved. Unspecialize and Meld stay manual.

#include "../effect_registry.h"
#include "../set_state_spec.h"
#include "../target_spec.h"

namespace rules
{

namespace
{

QStringList checkSetState(const ScriptAbility &ability, const QMap<QString, QString> *svars)
{
    CardFace face;
    if (svars) {
        face.svars = *svars;
    }
    SetStateSpec spec;
    if (!SetStateSpec::parseAbility(svars ? &face : nullptr, ability, spec)) {
        return {QStringLiteral("unparsed")};
    }
    // ConditionCheckSVar$ is the resolver's generic gate (script_support judges its expression and its timing).
    QStringList reasons = spec.reasons;
    // An activation condition whose SVar can't be looked at is not known to be measurable.
    if (!svars && ability.has(QStringLiteral("CheckSVar"))) {
        reasons.append(QStringLiteral("param:SetState.CheckSVar"));
    }
    reasons.removeAll(QStringLiteral("condition:CheckSVar"));
    if (spec.mode != SetStateSpec::Transform && spec.mode != SetStateSpec::Flip &&
        spec.mode != SetStateSpec::TurnFaceDown && spec.mode != SetStateSpec::TurnFaceUp &&
        spec.mode != SetStateSpec::UnknownMode) {
        reasons.append(QStringLiteral("mode:") + SetStateSpec::modeName(spec.mode));
    }
    if (spec.mode == SetStateSpec::TurnFaceDown && spec.target == SetStateSpec::Other) {
        reasons.append(QStringLiteral("defined:") + spec.defined); // only the source or a target is turned face down
    }
    SetStateSpec::Condition condition = spec.condition;
    condition.checkSVar.clear();
    if (!condition.isEmpty()) {
        reasons.append(QStringLiteral("condition:SetState"));
    }
    if (spec.target == SetStateSpec::Targeted) {
        // No ValidTgts$ means `Defined$ Targeted`: the target of an earlier link (TARGETS-NONE-2).
        if (!spec.validTgts.isEmpty() && TargetSpec::parse(spec.validTgts).players != TargetSpec::None) {
            reasons.append(QStringLiteral("valid:Player"));
        }
    }
    reasons.removeDuplicates();
    return reasons;
}

} // namespace

void registerSetStateChecks(EffectRegistry &registry)
{
    EffectCheck check;
    check.check = [](const ScriptAbility &ability, bool) { return checkSetState(ability, nullptr); };
    check.checkWithSvars = [](const ScriptAbility &ability, bool, const QMap<QString, QString> *svars) {
        return checkSetState(ability, svars);
    };
    registry.add(QStringLiteral("SetState"), check);
}

} // namespace rules
