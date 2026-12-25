// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#include "effect_registry.h"

#include "count_expr.h"
#include "effects/seek_make_card.h"
#include "script_support.h"
#include "static_condition.h"
#include "target_spec.h"

#include <QRegularExpression>
#include <QSet>

namespace rules
{

namespace
{

// StoreSVar: the support side of the plan-time SVar write (resolve side: game/effects/dice_handler.cpp, which already
// carries ResultSVar$). Supported: `Type$ Number | Expression$ <integer>` and `Type$ CountSVar | Expression$
// <Name>/Plus.N|Minus.N|Times.N` (N an integer; <Name> an SVar, worked out when the link is planned). Also `Type$
// Count|Targeted` (an amount text) and `Type$ Calculate` (`A/Plus|Minus|Times.B`, A and B amounts). Everything else
// (Unless*, Condition*) is refused with its own reason.
QStringList checkStoreSvar(const ScriptAbility &ability, bool, const QMap<QString, QString> *svars)
{
    QStringList reasons;
    // T5A-VALIDTGTS-CARRIED: a `Type$ Targeted` store reads the link's target (the resolve handler refuses one
    // that is not chosen), so ValidTgts$ and its count are the link's own and judged by the shared target reader.
    const QString type = ability.param(QStringLiteral("Type")).trimmed();
    const bool targetedStore = type == QLatin1String("Targeted") && ability.has(QStringLiteral("ValidTgts"));
    static const QSet<QString> allowed = {"SVar", "Type", "Expression", "SubAbility", "Cost", "ActivationZone"};
    for (const auto &pair : ability.params) {
        if (pair.first == QLatin1String("ConditionCheckSVar") || pair.first == QLatin1String("ConditionSVarCompare")) {
            continue; // judged below; the resolver's generic gate runs it when the link is planned
        }
        const bool targetKey = pair.first == QLatin1String("ValidTgts") || pair.first == QLatin1String("TgtPrompt") ||
                               pair.first == QLatin1String("TargetMin") || pair.first == QLatin1String("TargetMax");
        if (!allowed.contains(pair.first) && !isIgnoredParam(pair.first) && !(targetedStore && targetKey)) {
            reasons.append(QStringLiteral("param:StoreSVar.%1").arg(pair.first));
        }
    }
    if (targetedStore) {
        // COMBAT-REFS: the target is chosen with the same legality check as any other, which fills the combat
        // relations; a cost that sacrifices the source is still refused by the ValidTgts branch.
        for (const QString &part :
             TargetSpec::parse(ability.param(QStringLiteral("ValidTgts")), false, true).unsupported) {
            reasons.append(QStringLiteral("valid:") + part);
        }
    }
    // ConditionCheckSVar$ / ConditionSVarCompare$: the store happens only when the amount tests true. The compare
    // needs the check, and a right-hand SVar must be an amount the server can work out.
    const auto conditionOk = [&](const QString &amountText) {
        bool isInt = false;
        amountText.toInt(&isInt);
        if (isInt) {
            return true;
        }
        if (amountText.isEmpty()) {
            return false;
        }
        if (!svars) {
            return true;
        }
        const CountExpr e = CountExpr::parseAmount(amountText, *svars);
        return e.isSupported() && !e.usesTarget();
    };
    if (ability.has(QStringLiteral("ConditionCheckSVar")) &&
        !conditionOk(ability.param(QStringLiteral("ConditionCheckSVar")).trimmed())) {
        reasons.append(QStringLiteral("param:StoreSVar.ConditionCheckSVar"));
    }
    if (ability.has(QStringLiteral("ConditionSVarCompare"))) {
        ConditionCompare cmp;
        bool cmpOk = ability.has(QStringLiteral("ConditionCheckSVar")) &&
                     ConditionCompare::parse(ability.param(QStringLiteral("ConditionSVarCompare")), cmp);
        if (cmpOk && !cmp.operandSVar.isEmpty()) {
            cmpOk = conditionOk(cmp.operandSVar);
        }
        if (!cmpOk) {
            reasons.append(QStringLiteral("param:StoreSVar.ConditionSVarCompare"));
        }
    }
    const QString name = ability.param(QStringLiteral("SVar")).trimmed();
    const QString expr = ability.param(QStringLiteral("Expression")).trimmed();
    // CR 603.4: a gated note whose Effect further down the chain is not gated itself would still make that Effect, with
    // nothing noted, when the gate fails (the resolver, as Forge, skips only the gated link). Left to the players.
    if (svars && ability.has(QStringLiteral("ConditionCheckSVar"))) {
        QSet<QString> seen;
        QString next = ability.param(QStringLiteral("SubAbility")).trimmed();
        while (!next.isEmpty() && !seen.contains(next)) {
            seen.insert(next);
            const ScriptAbility link = ScriptAbility::parse(svars->value(next));
            if (link.param(QStringLiteral("SetChosenNumber")).trimmed() == name &&
                !link.has(QStringLiteral("ConditionCheckSVar"))) {
                reasons.append(QStringLiteral("param:StoreSVar.ConditionCheckSVar.reader"));
                break;
            }
            next = link.param(QStringLiteral("SubAbility")).trimmed();
        }
    }
    static const QRegularExpression nameRe(QStringLiteral("^[A-Za-z_][A-Za-z0-9_]*$"));
    static const QRegularExpression opRe(QStringLiteral("^([A-Za-z_][A-Za-z0-9_]*)/(Plus|Minus|Times)\\.(\\d+)$"));
    bool ok = false;
    if (!nameRe.match(name).hasMatch()) {
        reasons.append(QStringLiteral("param:StoreSVar.SVar"));
    }
    if (type == QLatin1String("Number")) {
        expr.toInt(&ok);
    } else if (type == QLatin1String("CountSVar")) {
        const QRegularExpressionMatch m = opRe.match(expr);
        if (m.hasMatch()) {
            m.captured(3).toInt(&ok);
            if (ok && svars) {
                const CountExpr base = CountExpr::parseAmount(m.captured(1), *svars);
                ok = base.isSupported() && !base.usesTarget();
            }
        }
    }
    // An amount text: integer, SVar name, or `Count$...` / `Targeted$...`; with the face's SVars it must parse.
    const auto amountOk = [svars](const QString &text, bool allowTarget) {
        bool isInt = false;
        text.toInt(&isInt);
        if (isInt) {
            return true;
        }
        if (text.isEmpty()) {
            return false;
        }
        if (!svars) {
            return true;
        }
        const CountExpr e = CountExpr::parseAmount(text, *svars);
        return e.isSupported() && (allowTarget || !e.usesTarget());
    };
    if (type == QLatin1String("Count") || type == QLatin1String("Targeted")) {
        ok = amountOk(expr, type == QLatin1String("Targeted"));
    } else if (type == QLatin1String("Calculate")) {
        static const QRegularExpression calcRe(QStringLiteral("^([^/]+)/(Plus|Minus|Times)\\.([^/]+)$"));
        const QRegularExpressionMatch m = calcRe.match(expr);
        ok = m.hasMatch() && amountOk(m.captured(1), false) && amountOk(m.captured(3), false);
    }
    if (!ok) {
        reasons.append(QStringLiteral("expr:StoreSVar.%1").arg(type.isEmpty() ? QStringLiteral("Type") : type));
    }
    return reasons;
}

} // namespace

void registerStoreSvarChecks(EffectRegistry &registry)
{
    EffectCheck check;
    check.check = [](const ScriptAbility &ability, bool playerChosen) {
        return checkStoreSvar(ability, playerChosen, nullptr);
    };
    check.checkWithSvars = checkStoreSvar;
    check.changesBoard = false;
    registry.add(QStringLiteral("StoreSVar"), check);
}

// API-SMALL-1: declared here, not in effect_registry.h, which an open PR owns (move them next to their siblings later).
void registerDebuffChecks(EffectRegistry &registry);
void registerFlashbackGrantChecks(EffectRegistry &registry);
void registerFogChecks(EffectRegistry &registry);
void registerGoadChecks(EffectRegistry &registry);
void registerSoulbondChecks(EffectRegistry &registry);
void registerCharmMemoryChecks(EffectRegistry &registry);    // CHARM-CHOICE-TAIL
void registerAlterAttributeChecks(EffectRegistry &registry); // ALTER-ATTRIBUTE
void registerMustBlockChecks(EffectRegistry &registry);
void registerLearnChecks(EffectRegistry &registry);
void registerConniveChecks(EffectRegistry &registry);       // API-SMALL-3
void registerDetainChecks(EffectRegistry &registry);        // API-SMALL-4
void registerEndureChecks(EffectRegistry &registry);        // API-SMALL-3
void registerProtectionAllChecks(EffectRegistry &registry); // API-SMALL-3
void registerEachDamageChecks(EffectRegistry &registry);
void registerRemoveFromCombatChecks(EffectRegistry &registry);
void registerRepeatChecks(EffectRegistry &registry);   // ALTER-REPEAT
void registerAddPhaseChecks(EffectRegistry &registry); // API-ADD-PHASE
void registerStoreSvarChecks(EffectRegistry &registry);
void registerCombatBlockChecks(EffectRegistry &registry); // t5b-api-combat-small

EffectRegistry::EffectRegistry()
{
    // One line per built-in family; each family's checks live in its own file under effects/.
    registerTapUntapChecks(*this);
    registerTapUntapAllChecks(*this);
    registerPhasesChecks(*this);
    registerManaChecks(*this);
    registerProliferateChecks(*this);
    registerDiceChecks(*this);
    registerAmassChecks(*this);
    registerAssimilateChecks(*this);
    registerManifestChecks(*this);
    registerTimeTravelChecks(*this);
    registerProtectionChecks(*this);
    registerZoneAllChecks(*this);
    registerBalanceChecks(*this);
    registerAttachChecks(*this);
    registerExploreChecks(*this);
    registerChooseChecks(*this);
    registerLibraryLookChecks(*this);
    registerDigUntilChecks(*this);
    registerDiscoverChecks(*this);
    registerSeekChecks(*this);
    registerMakeCardChecks(*this);
    registerCascadeChecks(*this);
    registerSetStateChecks(*this);
    registerZoneChecks(*this);
    registerAirbendChecks(*this);
    registerFixedTokensChecks(*this);
    registerGainControlChecks(*this);
    registerFightChecks(*this);
    registerTargetOnlyChecks(*this);
    registerEffectStaticChecks(*this);
    registerFlashbackGrantChecks(*this);
    registerDelayedTriggerChecks(*this);
    registerRegenerateChecks(*this);
    registerPreventDamageChecks(*this);
    registerAnimateChecks(*this);
    registerCounterPickChecks(*this);
    registerCounterDefinedChecks(*this);
    registerMultiplyCounterChecks(*this);
    registerCopyPermanentChecks(*this);
    registerCopySpellChecks(*this);
    registerChangeTargetsChecks(*this);
    registerChangeTextChecks(*this);
    registerImmediateTriggerChecks(*this);
    registerAttackExertChecks(*this);
    registerAttackEnlistChecks(*this);
    registerPlayChecks(*this);
    registerRepeatEachChecks(*this);
    registerRepeatChecks(*this);
    registerBranchChecks(*this);
    registerShuffleChecks(*this);
    registerDiscardUnlessChecks(*this);
    registerPeekAndRevealChecks(*this);
    registerRearrangeTopChecks(*this);
    registerLifeEndChecks(*this);
    registerVentureChecks(*this);
    registerDebuffChecks(*this);
    registerFogChecks(*this);
    registerGoadChecks(*this);
    registerSoulbondChecks(*this);
    registerCharmMemoryChecks(*this);
    registerExtraTurnChecks(*this);
    registerAlterAttributeChecks(*this); // ALTER-ATTRIBUTE
    registerMustBlockChecks(*this);
    registerConniveChecks(*this);       // API-SMALL-3
    registerDetainChecks(*this);        // API-SMALL-4
    registerEndureChecks(*this);        // API-SMALL-3
    registerProtectionAllChecks(*this); // API-SMALL-3
    registerLearnChecks(*this);
    registerEachDamageChecks(*this);
    registerRemoveFromCombatChecks(*this);
    registerAddPhaseChecks(*this); // API-ADD-PHASE
    registerStoreSvarChecks(*this);
    registerDayTimeChecks(*this);
    registerCombatBlockChecks(*this); // t5b-api-combat-small
}

EffectRegistry &EffectRegistry::instance()
{
    static EffectRegistry registry;
    return registry;
}

void EffectRegistry::add(const QString &api, EffectCheck check)
{
    checks.insert(api, std::move(check));
    generationCount.fetch_add(1, std::memory_order_release);
}

void EffectRegistry::remove(const QString &api)
{
    checks.remove(api);
    generationCount.fetch_add(1, std::memory_order_release);
}

const EffectCheck *EffectRegistry::find(const QString &api) const
{
    const auto it = checks.constFind(api);
    return it == checks.constEnd() ? nullptr : &it.value();
}

QStringList EffectRegistry::apis() const
{
    return checks.keys();
}

} // namespace rules
