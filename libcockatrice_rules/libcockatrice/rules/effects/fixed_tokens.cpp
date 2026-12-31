// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// Investigate and other fixed-token APIs: the support side. The resolve side is
// game/effects/fixed_tokens_handler.cpp in the network library, which runs them through the Token planner.

#include "fixed_tokens.h"

#include "../check_context.h"
#include "../effect_registry.h"
#include "../player_spec.h"
#include "../target_spec.h"

namespace rules
{

namespace
{

const FixedTokenMaker kMakers[] = {
    {"Investigate", "c_a_clue_draw", "Num"},
};

/// The caster's own tokens, or one player's when `ValidTgts$` names that player ("target player investigates"),
/// in a plain integer amount. Anything else the script says keeps the link manual.
/// `Player.withMostType<Type>`: each player who controls the most permanents of the type makes the tokens (a tie
/// names every tied player). The `Only` spelling and the fewest forms stay manual.
bool namesPlayersWithMost(const QString &form)
{
    const PlayerSpec spec = PlayerSpec::parse(form);
    return spec.kind == PlayerSpec::Kind::MostOfType && !spec.uniqueOnly && !spec.fewest &&
           spec.base == PlayerSpec::Kind::Each && spec.selector.isSupported();
}

QStringList checkFixedTokens(const ScriptAbility &ability, bool playerChosen)
{
    const FixedTokenMaker *maker = fixedTokenMaker(ability.api);
    // A player target is the token maker (the resolve side hands the tokens to that player).
    const TargetSpec target = TargetSpec::parse(ability.param(QStringLiteral("ValidTgts")));
    const bool playerTarget = ability.has(QStringLiteral("ValidTgts")) && target.players != TargetSpec::None &&
                              !target.hasCards && target.isSupported() && !ability.has(QStringLiteral("Defined"));
    QSet<QString> allowed = {QString::fromLatin1(maker ? maker->amountParam : "Num"), "Defined",
                             "RememberInvestigatingPlayers"};
    if (playerTarget) {
        allowed.insert(QStringLiteral("ValidTgts"));
    }
    QStringList reasons = checkLinkParams(ability, allowed, playerChosen);
    // RememberInvestigatingPlayers$ True: the investigating player joins this resolve's remembered players, so a
    // later link reads them as `Defined$ Remembered`. Any other value is not a flag.
    if (ability.has(QStringLiteral("RememberInvestigatingPlayers"))) {
        const QString flag = ability.param(QStringLiteral("RememberInvestigatingPlayers")).trimmed();
        if (flag != QLatin1String("True") && flag != QLatin1String("False")) {
            reasons.append(QStringLiteral("param:%1.RememberInvestigatingPlayers").arg(ability.api));
        }
    }
    const QString defined = ability.param(QStringLiteral("Defined")).trimmed();
    // RememberedController: the controller of the cards an earlier link remembered (definedresolver reads it; the
    // handler hands the tokens to that one player and leaves the resolve to the player when there are several).
    if (!defined.isEmpty() && defined != QLatin1String("You") && defined != QLatin1String("RememberedController") &&
        !namesPlayersWithMost(defined)) {
        const QString reason = QStringLiteral("defined:%1.%2").arg(ability.api, defined);
        if (!reasons.contains(reason)) {
            reasons.append(reason);
        }
    }
    if (ability.has(QStringLiteral("ValidTgts")) && !playerTarget) {
        reasons.append(QStringLiteral("targets:%1").arg(ability.api));
    }
    if (maker && ability.has(QString::fromLatin1(maker->amountParam))) {
        bool ok = false;
        const int amount = ability.param(QString::fromLatin1(maker->amountParam)).trimmed().toInt(&ok);
        if (!ok || amount < 1) {
            const QString reason =
                QStringLiteral("expr:%1.%2").arg(ability.api, QString::fromLatin1(maker->amountParam));
            if (!reasons.contains(reason)) {
                reasons.append(reason);
            }
        }
    }
    return reasons;
}

} // namespace

const FixedTokenMaker *fixedTokenMaker(const QString &api)
{
    for (const FixedTokenMaker &maker : kMakers) {
        if (api == QLatin1String(maker.api)) {
            return &maker;
        }
    }
    return nullptr;
}

void registerFixedTokensChecks(EffectRegistry &registry)
{
    for (const FixedTokenMaker &maker : kMakers) {
        EffectCheck check;
        check.check = listCheck(checkFixedTokens);
        // #2283: the forms fixed_tokens_handler reads; any other names no single token maker it can find.
        check.readsDefined = [](const ScriptAbility &, const QString &form) {
            return namesPlayersWithMost(form) || form == QLatin1String("You") || form == QLatin1String("Targeted") ||
                   form == QLatin1String("ParentTarget") || form == QLatin1String("TargetedController");
        };
        check.changesBoard = true;
        registry.add(QString::fromLatin1(maker.api), check);
    }
}

} // namespace rules
