// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// SetState (Transform, Flip, TurnFaceDown and TurnFaceUp) and Meld: the support side. The resolve side is
// game/effects/set_state_handler.cpp in the network library. The parsing is rules::SetStateSpec (XFORM-S1a); only
// `Mode$ Transform`, `Mode$ Flip` and `Mode$ TurnFaceDown` (with `FaceDownSetType$` and the face-down default
// `FaceDownPower$ 2` / `FaceDownToughness$ 2`) and `Mode$ TurnFaceUp`
// on the source itself or one targeted permanent are resolved, and a well-formed `Meld` link (the server exiles the
// pair and returns the melded permanent, #2067). Unspecialize stays manual.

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
    const bool meldApi = ability.api == QLatin1String("Meld");
    const bool knownMode = meldApi ? spec.mode == SetStateSpec::Meld
                                   : (spec.mode == SetStateSpec::Transform || spec.mode == SetStateSpec::Flip ||
                                      spec.mode == SetStateSpec::TurnFaceDown ||
                                      spec.mode == SetStateSpec::TurnFaceUp || spec.mode == SetStateSpec::Specialize ||
                                      spec.mode == SetStateSpec::UnknownMode);
    if (!knownMode) {
        reasons.append(QStringLiteral("mode:") + SetStateSpec::modeName(spec.mode));
    }
    if (spec.mode == SetStateSpec::Specialize && spec.target != SetStateSpec::Self) {
        reasons.append(QStringLiteral("defined:") + spec.defined); // only the source specializes
    }
    if (spec.mode == SetStateSpec::TurnFaceDown && spec.target == SetStateSpec::Other) {
        reasons.append(QStringLiteral("defined:") + spec.defined); // only the source or a target is turned face down
    }
    SetStateSpec::Condition condition = spec.condition;
    condition.checkSVar.clear();
    if (!condition.isEmpty()) {
        reasons.append(meldApi ? QStringLiteral("condition:Meld") : QStringLiteral("condition:SetState"));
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

/// UnlockDoor: unlocks or locks one door of a target Room (CR 709.5), or of the Room a `Choices$` selector lists
/// (Ghostly Dancers). The door state is on the permanent, so only these two forms are read.
QStringList checkUnlockDoor(const ScriptAbility &ability, bool playerChosen)
{
    static const QSet<QString> allowed = {"ValidTgts", "TgtPrompt",    "TargetMin", "TargetMax",
                                          "Mode",      "SorcerySpeed", "Choices",   "ChoiceTitle"};
    QStringList reasons = checkLinkParams(ability, allowed, playerChosen);
    const QString mode = ability.param(QStringLiteral("Mode")).trimmed();
    if (mode != QLatin1String("Unlock") && mode != QLatin1String("Lock") && mode != QLatin1String("LockOrUnlock")) {
        reasons.append(QStringLiteral("param:UnlockDoor.Mode"));
    }
    const bool choices = ability.has(QStringLiteral("Choices"));
    if (ability.has(QStringLiteral("ValidTgts"))) {
        const TargetSpec spec = TargetSpec::parse(ability.param(QStringLiteral("ValidTgts")));
        if (spec.players != TargetSpec::None || spec.cardTerms.isEmpty() || !spec.isSupported()) {
            reasons.append(QStringLiteral("targets:UnlockDoor"));
        }
        if (choices) {
            reasons.append(QStringLiteral("param:UnlockDoor.Choices")); // one subject, not both
        }
    } else if (choices) {
        // The controller picks a Room the selector lists; the server asks and runs the same door change.
        const QString valid = ability.param(QStringLiteral("Choices")).trimmed();
        if (valid.isEmpty()) {
            reasons.append(QStringLiteral("param:UnlockDoor.Choices"));
        }
        for (const QString &part : ValidSelector::parse(valid).unsupported) {
            reasons.append(QStringLiteral("valid:") + part);
        }
    } else {
        reasons.append(QStringLiteral("param:UnlockDoor.ValidTgts")); // nothing names the Room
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
    // MELD: the pair (Name/Primary/Secondary) is read by SetStateSpec; the server resolves it (set_state_handler.cpp).
    registry.add(QStringLiteral("Meld"), check);
    EffectCheck unlock;
    unlock.check = checkUnlockDoor;
    registry.add(QStringLiteral("UnlockDoor"), unlock);
}

} // namespace rules
