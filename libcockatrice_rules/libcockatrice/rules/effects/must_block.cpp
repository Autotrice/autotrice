// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// MustBlock: the support side. The resolve side is game/effects/must_block_handler.cpp in the network library.
//
// "Target creature blocks this creature this turn if able" (COMBAT-REQS). The blockers are one targeted creature or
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

namespace rules
{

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
    const QString api = QStringLiteral("MustBlock");
    if (ability.has(QStringLiteral("ValidTgts"))) {
        if (ability.has(QStringLiteral("Defined"))) {
            reasons.append(QStringLiteral("targets:MustBlock.defined"));
        } else if (TargetSpec::parse(ability.param(QStringLiteral("ValidTgts"))).players != TargetSpec::None) {
            reasons.append(QStringLiteral("valid:Player"));
        }
    } else if (ability.has(QStringLiteral("Defined"))) {
        reasons.append(DefinedSpec::parse(ability.param(QStringLiteral("Defined")).trimmed()).reasons(api, true));
    } else if (ability.has(QStringLiteral("Choices"))) {
        // "The defending player chooses an untapped creature they control": one named chooser, a selector the server
        // can judge. DefenderCtrl names the defending player, so it needs that player as the chooser.
        const QString chooser = ability.param(QStringLiteral("Chooser")).trimmed();
        const bool defending =
            chooser == QLatin1String("TriggeredDefendingPlayer") || chooser == QLatin1String("DefendingPlayer");
        const ValidSelector selector = ValidSelector::parse(ability.param(QStringLiteral("Choices")).trimmed());
        if (!selector.isSupported()) {
            reasons.append(QStringLiteral("valid:") + ability.param(QStringLiteral("Choices")).trimmed());
        }
        if (!defending) {
            reasons.append(QStringLiteral("param:MustBlock.Chooser"));
        }
    } else {
        reasons.append(QStringLiteral("defined:MustBlock"));
    }
    if (ability.has(QStringLiteral("DefinedAttacker"))) {
        const QString attacker = ability.param(QStringLiteral("DefinedAttacker")).trimmed();
        if (attacker != QLatin1String("ParentTarget")) {
            reasons.append(DefinedSpec::parse(attacker).reasons(api + QStringLiteral("Attacker"), true));
        }
    }
    if (ability.has(QStringLiteral("Duration")) &&
        ability.param(QStringLiteral("Duration")).trimmed() != QLatin1String("UntilEndOfCombat")) {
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
