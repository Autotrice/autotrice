// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#include "../check_context.h"
#include "../effect_registry.h"
#include "../paused_pick.h"
#include "../script_support.h"
#include "../valid_selector.h"

namespace rules
{

namespace
{

/// DISCARD-UNLESS: "discard N cards unless you discard a [type] card". Everything but UnlessType$ is judged as the
/// plain Discard link would be; the alternative needs a player who picks (Mode$ TgtChoose).
QStringList checkDiscardUnless(const ScriptAbility &ability, bool playerChosen, const QMap<QString, QString> *svars)
{
    ScriptAbility plain = ability;
    plain.params.removeIf([](const QPair<QString, QString> &p) {
        return p.first == QLatin1String("UnlessType") || p.first == QLatin1String("AnyNumber");
    });
    QStringList reasons = checkAbilityLink(plain, playerChosen, svars);
    const bool tgtChoose = discardModeIs(ability, "TgtChoose");
    if (ability.has(QStringLiteral("UnlessType")) && !tgtChoose) {
        reasons.append(QStringLiteral("param:Discard.UnlessType"));
    }
    // AnyNumber$ True: the player picks none up to all of the matching cards (TgtChoose only). It replaces NumCards$,
    // so it can't combine with it, an UnlessType$ alternative or RevealNumber$.
    if (ability.has(QStringLiteral("AnyNumber"))) {
        if (ability.param(QStringLiteral("AnyNumber")).trimmed() != QLatin1String("True") || !tgtChoose ||
            ability.has(QStringLiteral("NumCards")) || ability.has(QStringLiteral("UnlessType")) ||
            ability.has(QStringLiteral("RevealNumber"))) {
            reasons.append(QStringLiteral("param:Discard.AnyNumber"));
        }
    }
    if (ability.has(QStringLiteral("UnlessType"))) {
        for (const QString &part :
             ValidSelector::parse(ability.param(QStringLiteral("UnlessType")).trimmed()).unsupported) {
            reasons.append(QStringLiteral("valid:") + part);
        }
    }
    return reasons;
}

} // namespace

void registerDiscardUnlessChecks(EffectRegistry &registry)
{
    EffectCheck check;
    check.coversLink = [](const ScriptAbility &ability) {
        return ability.has(QStringLiteral("UnlessType")) || ability.has(QStringLiteral("AnyNumber"));
    };
    check.check = listCheck(checkDiscardUnless);
    check.definedNamesPlayers = true; // #2283: Defined$ names players; a damaged permanent is no player
    // Prompts, slice S2: the affected player picks the cards to discard from their hand (Mode$ TgtChoose
    // only) or the permanents to sacrifice. Sacrifice needs an explicit SacValid$ (Forge's default is Self).
    // DISCARD-DEFINED: Mode$ Defined discards exactly the cards Defined / DefinedCards names, nobody picks.
    check.linkParams =
        QSet<QString>{"Mode",         "NumCards",  "Defined",      "DefinedCards",      "ValidTgts",
                      "TargetMin",    "TargetMax", "DiscardValid", "RememberDiscarded", "RememberDiscardingPlayers",
                      "RevealNumber", "PayerIsYou"};
    registry.add(QStringLiteral("Discard"), check);
}

} // namespace rules
