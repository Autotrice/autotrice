// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// BecomesBlocked, Block and SwitchBlock: the support side. The resolve side is
// game/effects/combat_block_handler.cpp in the network library.
//
// BecomesBlocked ("target attacking creature becomes blocked", works on a creature that can't be blocked): the
// attackers are the link's targets (`ValidTgts$ Creature.attacking`, one or several) or a card-valued `Defined$`
// (`Valid Creature.attacking`). `RememberTargets$ True` keeps them for the later links.
//
// Block ("it blocks an attacking creature of your choice", Balduvian Warlord / False Orders / Noble Ox): both
// `DefinedAttacker$` and `DefinedBlocker$` name the pairing, each a card-valued DefinedSpec form
// (ChosenCard, ParentTarget, Self, `Valid ...`).
//
// SwitchBlock (Sorrow's Path): two targeted blocking creatures whose blocked attackers are exchanged, after
// both are removed from combat (`RemoveFromCombat$ True`). The DefinedAttacker / DefinedBlocker values name the
// attacked creatures and the blockers; General Jarkeld's attacker-targeting shape stays manual.

#include "../check_context.h"
#include "../defined_spec.h"
#include "../effect_registry.h"
#include "../target_spec.h"

namespace rules
{

namespace
{

/// The card-valued `Defined$` forms a link names its own subjects with.
QStringList definedSubjectReasons(const ScriptAbility &ability,
                                  const QString &key,
                                  const QString &api,
                                  bool allowValid,
                                  bool required)
{
    if (!ability.has(key)) {
        return required ? QStringList{QStringLiteral("defined:%1.%2").arg(api, key)} : QStringList();
    }
    QStringList reasons = DefinedSpec::parse(ability.param(key).trimmed()).reasons(api, allowValid);
    reasons.removeDuplicates();
    return reasons;
}

QStringList checkBecomesBlocked(const ScriptAbility &ability, bool playerChosen)
{
    static const QSet<QString> allowed = {"ValidTgts", "TargetMin", "TargetMax", "RememberTargets"};
    ScriptAbility rest = ability;
    rest.params.removeIf([](const QPair<QString, QString> &pair) { return pair.first == QLatin1String("Defined"); });
    QStringList reasons = checkLinkParams(rest, allowed, playerChosen);
    const QString api = QStringLiteral("BecomesBlocked");
    if (ability.has(QStringLiteral("ValidTgts"))) {
        if (TargetSpec::parse(ability.param(QStringLiteral("ValidTgts"))).players != TargetSpec::None) {
            reasons.append(QStringLiteral("valid:Player"));
        }
        const QString defined = ability.param(QStringLiteral("Defined")).trimmed();
        if (ability.has(QStringLiteral("Defined")) && defined != QLatin1String("Targeted")) {
            reasons.append(QStringLiteral("targets:BecomesBlocked.defined"));
        }
    } else if (ability.has(QStringLiteral("Defined"))) {
        reasons.append(definedSubjectReasons(ability, QStringLiteral("Defined"), api, true, true));
    }
    reasons.removeDuplicates();
    return reasons;
}

QStringList checkBlock(const ScriptAbility &ability, bool playerChosen)
{
    ScriptAbility rest = ability;
    rest.params.removeIf([](const QPair<QString, QString> &pair) {
        return pair.first == QLatin1String("DefinedAttacker") || pair.first == QLatin1String("DefinedBlocker");
    });
    QStringList reasons = checkLinkParams(rest, {}, playerChosen);
    const QString api = QStringLiteral("Block");
    reasons.append(definedSubjectReasons(ability, QStringLiteral("DefinedAttacker"), api, true, true));
    reasons.append(definedSubjectReasons(ability, QStringLiteral("DefinedBlocker"), api, true, true));
    reasons.removeDuplicates();
    return reasons;
}

QStringList checkSwitchBlock(const ScriptAbility &ability, bool playerChosen)
{
    static const QSet<QString> allowed = {"ValidTgts", "TargetMin", "TargetMax", "RemoveFromCombat"};
    ScriptAbility rest = ability;
    rest.params.removeIf([](const QPair<QString, QString> &pair) {
        return pair.first == QLatin1String("DefinedAttacker") || pair.first == QLatin1String("DefinedBlocker");
    });
    QStringList reasons = checkLinkParams(rest, allowed, playerChosen);
    const QString api = QStringLiteral("SwitchBlock");
    if (!ability.has(QStringLiteral("ValidTgts"))) {
        reasons.append(QStringLiteral("targets:none"));
    } else if (TargetSpec::parse(ability.param(QStringLiteral("ValidTgts"))).players != TargetSpec::None) {
        reasons.append(QStringLiteral("valid:Player"));
    }
    // Two blockers are exchanged: one target each is not enough.
    if (ability.param(QStringLiteral("TargetMax"), QStringLiteral("1")).trimmed() != QLatin1String("2") ||
        ability.param(QStringLiteral("TargetMin"), QStringLiteral("1")).trimmed() != QLatin1String("2")) {
        reasons.append(QStringLiteral("targets:SwitchBlock.two"));
    }
    // The handler finds the targeted blockers' attackers itself, so Sorrow's Path's spelling of them needs no reader.
    if (ability.param(QStringLiteral("DefinedAttacker")).trimmed() !=
        QLatin1String("Valid Creature.blockedByValidThisTurn Targeted")) {
        reasons.append(definedSubjectReasons(ability, QStringLiteral("DefinedAttacker"), api, true, true));
    }
    reasons.append(definedSubjectReasons(ability, QStringLiteral("DefinedBlocker"), api, true, true));
    // Only the shape that takes both blockers out of combat first is read.
    if (ability.param(QStringLiteral("RemoveFromCombat")).trimmed() != QLatin1String("True")) {
        reasons.append(QStringLiteral("param:SwitchBlock.RemoveFromCombat"));
    }
    reasons.removeDuplicates();
    return reasons;
}

} // namespace

void registerCombatBlockChecks(EffectRegistry &registry)
{
    for (const auto &[api, check] : {std::pair{QStringLiteral("BecomesBlocked"), &checkBecomesBlocked},
                                     std::pair{QStringLiteral("Block"), &checkBlock},
                                     std::pair{QStringLiteral("SwitchBlock"), &checkSwitchBlock}}) {
        EffectCheck entry;
        entry.check = listCheck(check);
        entry.changesBoard = true;
        registry.add(api, entry);
    }
}

} // namespace rules
