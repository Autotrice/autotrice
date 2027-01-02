// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#include "../check_context.h"
#include "../effect_registry.h"
#include "../paused_pick.h"
#include "../valid_selector.h"

namespace rules
{

namespace
{

/// Single check for Discard: plain links go straight to checkGenericLink(); `UnlessType$` ("discard N cards unless
/// you discard a [type] card") and `AnyNumber$` validate everything else through the same generic branch and then
/// check their own parameters (both require Mode$ TgtChoose).
void checkDiscard(const CheckContext &context, CheckResult &out)
{
    // The affected player picks the cards to discard from their hand (Mode$ TgtChoose only).
    // Mode$ Defined discards exactly the cards Defined / DefinedCards names, nobody picks.
    static const QSet<QString> genericParams = {
        "Mode",         "NumCards",  "Defined",      "DefinedCards",      "ValidTgts",
        "TargetMin",    "TargetMax", "DiscardValid", "RememberDiscarded", "RememberDiscardingPlayers",
        "RevealNumber", "PayerIsYou"};
    const ScriptAbility &ability = context.ability;
    const bool hasUnless = ability.has(QStringLiteral("UnlessType"));
    const bool hasAnyNumber = ability.has(QStringLiteral("AnyNumber"));
    if (!hasUnless && !hasAnyNumber) {
        // Generic Discard branch.
        checkGenericLink(context, genericParams, out);
        return;
    }
    // UnlessType$ / AnyNumber$ branch: judge all other keys through the generic Discard branch.
    ScriptAbility plain = ability;
    plain.params.removeIf([](const QPair<QString, QString> &p) {
        return p.first == QLatin1String("UnlessType") || p.first == QLatin1String("AnyNumber");
    });
    checkGenericLink(
        {plain, context.svars, context.scope, context.playerChosen, context.hasTarget, context.loneParentTarget},
        genericParams, out);
    QStringList reasons;
    const bool tgtChoose = discardModeIs(ability, "TgtChoose");
    if (hasUnless && !tgtChoose) {
        reasons.append(QStringLiteral("param:Discard.UnlessType"));
    }
    // AnyNumber$ True: the player picks none up to all of the matching cards (TgtChoose only). It replaces NumCards$,
    // so it can't combine with it, an UnlessType$ alternative or RevealNumber$.
    if (hasAnyNumber) {
        if (ability.param(QStringLiteral("AnyNumber")).trimmed() != QLatin1String("True") || !tgtChoose ||
            ability.has(QStringLiteral("NumCards")) || hasUnless || ability.has(QStringLiteral("RevealNumber"))) {
            reasons.append(QStringLiteral("param:Discard.AnyNumber"));
        }
    }
    if (hasUnless) {
        for (const QString &part :
             ValidSelector::parse(ability.param(QStringLiteral("UnlessType")).trimmed()).unsupported) {
            reasons.append(QStringLiteral("valid:") + part);
        }
    }
    out.refuse(reasons);
}

} // namespace

void registerDiscardUnlessChecks(EffectRegistry &registry)
{
    EffectCheck check;
    check.check = checkDiscard;
    check.definedNamesPlayers = true; // Defined$ names players; a damaged permanent is no player
    registry.add(QStringLiteral("Discard"), check);
}

} // namespace rules
