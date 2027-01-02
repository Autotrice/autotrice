// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// MustBlock: the support side. The resolve side is game/effects/must_block_handler.cpp in the network library.
//
// "Target creature blocks this creature this turn if able". The blockers are one targeted creature or
// the creatures a card-valued Defined$ names; the attackers are the ability's own permanent, the parent link's target
// (DefinedAttacker$ ParentTarget) or a card-valued DefinedAttacker$ (TriggeredAttacker, `Valid ...`). Duration$
// UntilEndOfCombat is read as this turn: the requirement only matters while blocks are declared. A chooser picking
// the blocker at resolution is read for `Choices$` with `Chooser$ TriggeredDefendingPlayer`; other choosers stay
// manual.

#include "../check_context.h"
#include "../defined_spec.h"
#include "../effect_registry.h"
#include "../target_spec.h"
#include "../valid_selector.h"
#include "effect_spec_cache.h"
#include "must_block_spec.h"

namespace rules
{

MustBlockSpec MustBlockSpec::parse(const ScriptAbility &ability)
{
    MustBlockSpec spec;
    spec.hasValidTgts = ability.has(QStringLiteral("ValidTgts"));
    if (spec.hasValidTgts) {
        spec.validTgts = TargetSpec::parse(ability.param(QStringLiteral("ValidTgts")));
    }
    spec.targetMin = ability.param(QStringLiteral("TargetMin")).trimmed();

    spec.hasDefined = ability.has(QStringLiteral("Defined"));
    if (spec.hasDefined) {
        spec.definedRaw = ability.param(QStringLiteral("Defined")).trimmed();
        spec.defined = DefinedSpec::parse(spec.definedRaw);
    }

    spec.hasDefinedAttacker = ability.has(QStringLiteral("DefinedAttacker"));
    if (spec.hasDefinedAttacker) {
        spec.definedAttackerRaw = ability.param(QStringLiteral("DefinedAttacker")).trimmed();
        if (!spec.definedAttackerRaw.isEmpty() && spec.definedAttackerRaw != QLatin1String("Self") &&
            spec.definedAttackerRaw != QLatin1String("ParentTarget")) {
            spec.definedAttacker = DefinedSpec::parse(spec.definedAttackerRaw);
        }
    }

    spec.blockAllDefined = ability.param(QStringLiteral("BlockAllDefined"))
                               .trimmed()
                               .compare(QLatin1String("True"), Qt::CaseInsensitive) == 0;

    spec.hasChoices = ability.has(QStringLiteral("Choices"));
    if (spec.hasChoices) {
        spec.choicesRaw = ability.param(QStringLiteral("Choices")).trimmed();
        spec.choicesSelector = ValidSelector::parse(spec.choicesRaw);
        spec.chooser = ability.param(QStringLiteral("Chooser")).trimmed();
        spec.chooserIsDefending = spec.chooser == QLatin1String("TriggeredDefendingPlayer") ||
                                  spec.chooser == QLatin1String("DefendingPlayer");
    }

    spec.hasDuration = ability.has(QStringLiteral("Duration"));
    spec.duration = ability.param(QStringLiteral("Duration")).trimmed();
    spec.untilEndOfCombat = spec.duration == QLatin1String("UntilEndOfCombat");
    return spec;
}

std::shared_ptr<const MustBlockSpec> MustBlockSpec::cached(const ScriptAbility &ability)
{
    return detail::cachedLinkSpec<MustBlockSpec>(ability, MustBlockSpec::parse);
}

namespace
{

QStringList checkMustBlock(const ScriptAbility &ability, bool playerChosen)
{
    static const QSet<QString> allowed = {"ValidTgts",       "TargetMin",       "TargetMax",
                                          "TargetUnique",    "DefinedAttacker", "Duration",
                                          "BlockAllDefined", "Choices",         "Chooser"};
    ScriptAbility rest = ability;
    rest.params.removeIf([](const QPair<QString, QString> &pair) { return pair.first == QLatin1String("Defined"); });
    QStringList reasons = checkLinkParams(rest, allowed, playerChosen);
    const std::shared_ptr<const MustBlockSpec> spec = MustBlockSpec::cached(ability);
    const QString api = QStringLiteral("MustBlock");
    if (spec->hasValidTgts) {
        if (spec->hasDefined) {
            reasons.append(QStringLiteral("targets:MustBlock.defined"));
        } else if (spec->validTgts.players != TargetSpec::None) {
            reasons.append(QStringLiteral("valid:Player"));
        }
    } else if (spec->hasDefined) {
        reasons.append(spec->defined.reasons(api, true));
    } else if (spec->hasChoices) {
        // "The defending player chooses an untapped creature they control": one named chooser, a selector the server
        // can judge. DefenderCtrl names the defending player, so it needs that player as the chooser.
        if (!spec->choicesSelector.isSupported()) {
            reasons.append(QStringLiteral("valid:") + spec->choicesRaw);
        }
        if (!spec->chooserIsDefending) {
            reasons.append(QStringLiteral("param:MustBlock.Chooser"));
        }
    } else {
        reasons.append(QStringLiteral("defined:MustBlock"));
    }
    if (spec->hasDefinedAttacker && spec->definedAttackerRaw != QLatin1String("ParentTarget")) {
        reasons.append(DefinedSpec::parse(spec->definedAttackerRaw).reasons(api + QStringLiteral("Attacker"), true));
    }
    if (spec->hasDuration && !spec->untilEndOfCombat) {
        reasons.append(QStringLiteral("param:MustBlock.Duration"));
    }
    return reasons;
}

} // namespace

void registerMustBlockChecks(EffectRegistry &registry)
{
    EffectCheck check;
    check.check = listCheck(checkMustBlock);
    check.changesBoard = true;
    registry.add(QStringLiteral("MustBlock"), check);
}

} // namespace rules
