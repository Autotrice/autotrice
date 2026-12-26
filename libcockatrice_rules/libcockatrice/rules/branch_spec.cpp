// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#include "branch_spec.h"

#include "count_expr.h"
#include "defined_spec.h"
#include "effect_registry.h"
#include "player_spec.h"
#include "script_support.h"
#include "static_condition.h"
#include "target_spec.h"

#include <QSet>

namespace rules
{

QString BranchPlan::inverted(const QString &compare)
{
    static const QList<QPair<QString, QString>> opposite = {{"GE", "LT"}, {"LT", "GE"}, {"GT", "LE"},
                                                            {"LE", "GT"}, {"EQ", "NE"}, {"NE", "EQ"}};
    const QString text = compare.trimmed();
    for (const auto &[from, to] : opposite) {
        if (text.startsWith(from) && text.size() > 2) {
            return to + text.mid(2);
        }
    }
    return {};
}

bool BranchPlan::hasArmGate(const ScriptAbility &link)
{
    for (const QString &key : armGateKeys()) {
        if (link.has(key)) {
            return true;
        }
    }
    return false;
}

ScriptAbility BranchPlan::withoutArmGate(const ScriptAbility &link)
{
    const QStringList hidden = armGateKeys();
    ScriptAbility out = link;
    out.params.removeIf([&](const QPair<QString, QString> &pair) { return hidden.contains(pair.first); });
    return out;
}

ScriptAbility BranchPlan::armGateAsPlain(const ScriptAbility &link)
{
    static const QStringList plain = {QStringLiteral("ConditionCheckSVar"), QStringLiteral("ConditionSVarCompare"),
                                      QStringLiteral("OrOtherConditionSVarCompare")};
    const QStringList hidden = armGateKeys();
    ScriptAbility out = link;
    out.params.clear();
    for (const auto &pair : link.params) {
        if (plain.contains(pair.first)) {
            continue;
        }
        const int at = int(hidden.indexOf(pair.first));
        out.params.append(at >= 0 ? QPair<QString, QString>{plain.at(at), pair.second} : pair);
    }
    return out;
}

namespace
{

/// The links of the chain starting at SVar @p name, flattened and tagged with the condition.
void addSide(const QString &name,
             const QMap<QString, QString> &svars,
             const QString &check,
             const QString &compare,
             const QString &side,
             BranchPlan &plan)
{
    QString next = name.trimmed();
    QSet<QString> seen;
    while (!next.isEmpty()) {
        if (seen.contains(next) || seen.size() >= 8) {
            plan.reasons << QStringLiteral("chain:too-deep");
            return;
        }
        seen.insert(next);
        if (!svars.contains(next)) {
            plan.reasons << QStringLiteral("svar-missing:") + next;
            return;
        }
        ScriptAbility sub = ScriptAbility::parse(svars.value(next));
        if (!sub.isValid()) {
            plan.reasons << QStringLiteral("unparsed");
            return;
        }
        if (sub.api == QLatin1String("Branch")) {
            plan.reasons << QStringLiteral("param:Branch.nested");
            return;
        }
        if (sub.has(QStringLiteral("ValidTgts"))) {
            plan.reasons << QStringLiteral("param:Branch.ValidTgts"); // arrows are read once for the whole chain
            return;
        }
        next = sub.param(QStringLiteral("SubAbility")).trimmed();
        // The link's own gate moves under hidden keys so the Branch's can be appended as the plain one.
        static const QStringList plainGate = {QStringLiteral("ConditionCheckSVar"),
                                              QStringLiteral("ConditionSVarCompare"),
                                              QStringLiteral("OrOtherConditionSVarCompare")};
        const QStringList hiddenGate = BranchPlan::armGateKeys();
        QList<QPair<QString, QString>> params;
        for (const auto &pair : sub.params) {
            if (pair.first == QLatin1String("SubAbility")) {
                continue;
            }
            const int at = int(plainGate.indexOf(pair.first));
            params.append(at >= 0 ? QPair<QString, QString>{hiddenGate.at(at), pair.second} : pair);
        }
        params.append({QStringLiteral("ConditionCheckSVar"), check});
        params.append({QStringLiteral("ConditionSVarCompare"), compare});
        params.append({BranchPlan::sideKey(), side});
        sub.params = params;
        plan.links.append(sub);
    }
}

QStringList checkBranch(const ScriptAbility &ability, bool playerChosen, const QMap<QString, QString> *svars)
{
    return BranchPlan::check(ability, playerChosen, svars, {}, false);
}

} // namespace

QStringList BranchPlan::check(const ScriptAbility &ability,
                              bool playerChosen,
                              const QMap<QString, QString> *svars,
                              const TriggerScope &scope,
                              bool hasTarget)
{
    if (!svars) {
        return {QStringLiteral("param:Branch.svars")};
    }
    const BranchPlan plan = BranchPlan::parse(ability, *svars, &scope, hasTarget);
    QStringList reasons = plan.reasons;
    if (reasons.isEmpty()) {
        const bool targeted = hasTarget || ability.has(QStringLiteral("ValidTgts"));
        // P1c: a ChoosePlayer inside an arm names the player for the arm's later links (as in a plain chain).
        bool chosen = playerChosen;
        QString chosenSide;
        for (const ScriptAbility &link : plan.links) {
            const QString side = link.param(sideKey());
            if (side != chosenSide) {
                chosen = playerChosen;
                chosenSide = side;
            }
            reasons.append(checkAbilityLink(link, chosen, svars, scope, targeted));
            if (link.api == QLatin1String("ChoosePlayer")) {
                chosen = true;
            }
        }
    }
    reasons.removeDuplicates();
    return reasons;
}

BranchPlan BranchPlan::parse(const ScriptAbility &branch,
                             const QMap<QString, QString> &svars,
                             const TriggerScope *scope,
                             bool hasTarget)
{
    BranchPlan plan;
    QStringList &r = plan.reasons;
    if (!branch.isValid() || branch.api != QLatin1String("Branch")) {
        r << QStringLiteral("api:Branch");
        return plan;
    }
    static const QSet<QString> allowed = {"BranchConditionSVar", "BranchConditionSVarCompare",
                                          "TrueSubAbility",      "FalseSubAbility",
                                          "SubAbility",          "Cost",
                                          "ValidTgts",           "TargetMin",
                                          "TargetMax",           "TgtZone",
                                          "TargetType",          "Defined"};
    for (const auto &[key, value] : branch.params) {
        if (key.endsWith(QLatin1String("Description")) || key.startsWith(QLatin1String("AI")) ||
            key == QLatin1String("TgtPrompt")) {
            continue;
        }
        if (!allowed.contains(key)) {
            r << QStringLiteral("param:Branch.%1").arg(key);
        }
    }
    // T6-DEFINED-KEY: a Branch is pure flow control. The link acts on nothing itself, and each arm is checked as its
    // own chain in the same scope, so a Defined$ the shared readers understand is a restatement for the arms, never a
    // subject this link uses. A form neither reader knows stays manual.
    if (branch.has(QStringLiteral("Defined"))) {
        const QString defined = branch.param(QStringLiteral("Defined")).trimmed();
        const bool cardForm = DefinedSpec::parse(defined).isSupported();
        const bool playerForm = PlayerSpec::parse(defined).kind != PlayerSpec::Kind::Unsupported;
        if (!cardForm && !playerForm) {
            r << QStringLiteral("param:Branch.Defined");
        }
    }
    // The target is picked by the carrier link below; a zone outside the shared routing stays manual.
    if (branch.has(QStringLiteral("TgtZone")) && !targetZonesSupported(branch)) {
        r << QStringLiteral("param:Branch.TgtZone");
    }
    // One arrow at most: both sides act on the Branch's one target, and a side effect that takes a single
    // target would ignore the rest.
    for (const char *key : {"TargetMin", "TargetMax"}) {
        const QString k = QString::fromLatin1(key);
        const QString value = branch.param(k).trimmed();
        if (!value.isEmpty() &&
            ((k == QLatin1String("TargetMax") && value != QLatin1String("1")) ||
             (k == QLatin1String("TargetMin") && value != QLatin1String("0") && value != QLatin1String("1")))) {
            r << QStringLiteral("param:Branch.%1").arg(k);
        }
    }
    QString check = branch.param(QStringLiteral("BranchConditionSVar")).trimmed();
    if (check.isEmpty()) {
        r << QStringLiteral("param:Branch.BranchConditionSVar:missing");
    }
    const QString compare = branch.param(QStringLiteral("BranchConditionSVarCompare"), QStringLiteral("GE1")).trimmed();
    ConditionCompare parsed;
    if (!ConditionCompare::parse(compare, parsed) || inverted(compare).isEmpty()) {
        r << QStringLiteral("param:Branch.BranchConditionSVarCompare:%1").arg(compare);
    }
    if (!branch.has(QStringLiteral("TrueSubAbility")) && !branch.has(QStringLiteral("FalseSubAbility"))) {
        r << QStringLiteral("param:Branch.TrueSubAbility:missing");
    }
    if (!r.isEmpty()) {
        return plan;
    }
    // `TriggeredAttacker$Valid <selector>`: in an attack trigger the attacking creature is the triggering card, whose
    // last-known facts the resolver can match. A Blocks trigger's card is the blocker, so it keeps the refusal.
    const QString attackerValid = QStringLiteral("TriggeredAttacker$Valid ");
    if (const QString body = svars.value(check).trimmed(); body.startsWith(attackerValid)) {
        if (!scope || (scope->hasTriggeredAttacker && scope->hasTriggeredDefendingPlayer)) {
            check = QStringLiteral("TriggeredCard$Valid ") + body.mid(attackerValid.size());
        }
    }
    // The count must be one the resolver can work out before the chain runs.
    const CountExpr expr = CountExpr::parseAmount(check, svars);
    // The condition is read once, before any link runs: an earlier link's target and the trigger event's values are
    // there to read, and so is the Branch's own target, which the carrier link below hands over.
    const bool ownTarget = branch.has(QStringLiteral("ValidTgts"));
    hasTarget = hasTarget || ownTarget;
    if (!expr.isSupported() || (scope && (!triggerValuesReadable(expr, *scope) || (expr.usesTarget() && !hasTarget)))) {
        r << QStringLiteral("param:Branch.BranchConditionSVar");
        return plan;
    }
    if (ownTarget) {
        // Both sides act on the Branch's one target (`Defined$ Targeted`), so the target is chosen once, by a link of
        // its own that does nothing else and carries no condition.
        ScriptAbility carrier = ScriptAbility::parse(QStringLiteral("DB$ TargetOnly"));
        for (const auto &pair : branch.params) {
            if (pair.first == QLatin1String("ValidTgts") || pair.first == QLatin1String("TgtPrompt") ||
                pair.first == QLatin1String("TargetMin") || pair.first == QLatin1String("TargetMax") ||
                pair.first == QLatin1String("TgtZone") || pair.first == QLatin1String("TargetType")) {
                // The count rides with the target: "up to one" stays optional on the carrier.
                carrier.params.append(pair);
            }
        }
        plan.links.append(carrier);
    }
    addSide(branch.param(QStringLiteral("TrueSubAbility")), svars, check, compare, QStringLiteral("true ") + check,
            plan);
    addSide(branch.param(QStringLiteral("FalseSubAbility")), svars, check, inverted(compare),
            QStringLiteral("false ") + check, plan);
    r.removeDuplicates();
    return plan;
}

void registerBranchChecks(EffectRegistry &registry)
{
    EffectCheck check;
    check.check = [](const ScriptAbility &, bool) { return QStringList{QStringLiteral("param:Branch.svars")}; };
    check.checkWithSvars = checkBranch;
    registry.add(QStringLiteral("Branch"), check);
}

} // namespace rules
