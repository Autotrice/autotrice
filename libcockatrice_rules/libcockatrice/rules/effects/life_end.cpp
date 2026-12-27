// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// LosesGame, WinsGame, GameDrawn (a notice only, like the two before it), SetLife, Poison and ExchangeLife: the support
// side. The resolve side is game/effects/game_end_handler.cpp (game end, Poison) and game/effects/life_handler.cpp
// (SetLife, ExchangeLife) in the network library.
//
// All four act on players: `Defined$` (You when absent) or a player `ValidTgts$`. LosesGame and WinsGame never end the
// game themselves; the handler only posts a notice and offers a concede. SetLife needs `LifeAmount$` and Poison `Num$`,
// each an integer or an amount the server works out when the effect resolves. SetLife with `Redistribute$ True` has no
// amount: the caster picks the players and how their totals are dealt back among them.

#include "../count_expr.h"
#include "../effect_registry.h"
#include "../target_spec.h"

namespace rules
{

namespace
{

/// SetLife with `Redistribute$ True`: the caster picks any number of players and their life totals are dealt back among
/// them. Only the one written form is read: no `Defined$`, targets or `LifeAmount$`.
bool isRedistribute(const ScriptAbility &ability)
{
    return ability.api == QLatin1String("SetLife") && ability.has(QStringLiteral("Redistribute"));
}

QStringList checkRedistribute(const ScriptAbility &ability, bool playerChosen, const QMap<QString, QString> *svars)
{
    const QSet<QString> allowed = {"Redistribute", "PlayerChoices", "ChoiceAmount", "ChoicePrompt"};
    QStringList reasons = checkLinkParams(ability, allowed, playerChosen, svars);
    auto is = [&](const char *key, const char *value) {
        return ability.param(QLatin1String(key)).trimmed() == QLatin1String(value);
    };
    if (!is("Redistribute", "True")) {
        reasons.append(QStringLiteral("param:SetLife.Redistribute"));
    }
    if (!is("PlayerChoices", "Player")) {
        reasons.append(QStringLiteral("param:SetLife.PlayerChoices"));
    }
    if (!is("ChoiceAmount", "Any")) {
        reasons.append(QStringLiteral("param:SetLife.ChoiceAmount"));
    }
    return reasons;
}

/// ExchangeLifeVariant: one player's life total and the source permanent's power (Mode$ Power) or toughness (Mode$
/// Toughness) are exchanged. The server reads one player and one permanent, so only `Defined$ You` (no target) or one
/// player target is read.
QStringList checkExchangeVariant(const ScriptAbility &ability, bool playerChosen, const QMap<QString, QString> *svars)
{
    const QSet<QString> allowed = {"Defined", "ValidTgts", "TargetMin", "TargetMax", "Mode"};
    QStringList reasons = checkLinkParams(ability, allowed, playerChosen, svars);
    const QString mode = ability.param(QStringLiteral("Mode")).trimmed();
    if (mode != QLatin1String("Power") && mode != QLatin1String("Toughness")) {
        reasons.append(QStringLiteral("param:ExchangeLifeVariant.Mode"));
    }
    const QString defined = ability.param(QStringLiteral("Defined")).trimmed();
    if (ability.has(QStringLiteral("ValidTgts"))) {
        if (!defined.isEmpty()) {
            // The generic settling drops a `defined:<api>.<v>` reason for any player form the shared reader
            // supports, but the resolve reads the target's player and ignores Defined$ here, so name the clash.
            reasons.append(QStringLiteral("defined:ExchangeLifeVariant.with-ValidTgts"));
        }
        const TargetSpec spec = TargetSpec::parse(ability.param(QStringLiteral("ValidTgts")));
        if (spec.players == TargetSpec::None || !spec.cardTerms.isEmpty()) {
            reasons.append(QStringLiteral("valid:%1").arg(ability.param(QStringLiteral("ValidTgts"))));
        }
        const QString min = ability.param(QStringLiteral("TargetMin")).trimmed();
        const QString max = ability.param(QStringLiteral("TargetMax")).trimmed();
        if ((!min.isEmpty() && min != QLatin1String("1")) || (!max.isEmpty() && max != QLatin1String("1"))) {
            reasons.append(QStringLiteral("targets:ExchangeLifeVariant"));
        }
    } else if (defined != QLatin1String("You")) {
        // Not a `defined:` reason: the generic settling drops those for player forms the shared reader supports,
        // and the resolve exchanges with the caster's life whatever Defined$ names.
        reasons.append(QStringLiteral("param:ExchangeLifeVariant.Defined"));
    }
    return reasons;
}

QStringList checkLifeEnd(const ScriptAbility &ability, bool playerChosen, const QMap<QString, QString> *svars)
{
    if (isRedistribute(ability)) {
        return checkRedistribute(ability, playerChosen, svars);
    }
    if (ability.api == QLatin1String("ExchangeLifeVariant")) {
        return checkExchangeVariant(ability, playerChosen, svars);
    }
    QSet<QString> allowed = {"Defined", "ValidTgts", "TargetMin", "TargetMax"};
    if (ability.api == QLatin1String("GameDrawn")) {
        // The whole game is drawn: no player is named, so nothing is read besides the shared gate parameters.
        allowed.clear();
    }
    if (ability.api == QLatin1String("ExchangeLife")) {
        allowed.remove(QStringLiteral("Defined"));
        // REMEMBER-LIFE: the difference the exchange made, or how much the caster lost, for
        // `Count$RememberedNumber` in the next link. Both are flags the handler fills.
        allowed.insert(QStringLiteral("RememberDifference"));
        allowed.insert(QStringLiteral("RememberOwnLoss"));
    }
    QString amountKey;
    if (ability.api == QLatin1String("SetLife")) {
        amountKey = QStringLiteral("LifeAmount");
        allowed.insert(amountKey);
    } else if (ability.api == QLatin1String("Poison")) {
        amountKey = QStringLiteral("Num");
        allowed.insert(amountKey);
    }
    QStringList reasons = checkLinkParams(ability, allowed, playerChosen, svars);
    if (ability.api == QLatin1String("ExchangeLife")) {
        // You and one target player, or exactly two target players: the server can't resolve any other count.
        const QString min = ability.param(QStringLiteral("TargetMin")).trimmed();
        const QString max = ability.param(QStringLiteral("TargetMax")).trimmed();
        const bool pair = min == QLatin1String("2") && max == QLatin1String("2");
        const bool single =
            (min.isEmpty() || min == QLatin1String("1")) && (max.isEmpty() || max == QLatin1String("1"));
        if (!ability.has(QStringLiteral("ValidTgts")) || ability.has(QStringLiteral("Defined")) || !(pair || single)) {
            reasons.append(QStringLiteral("targets:many"));
        }
        // REMEMBER-LIFE: both flags are plain True/False, and one remembered number can't be two values.
        const bool difference = ability.param(QStringLiteral("RememberDifference")).trimmed() == QLatin1String("True");
        const bool ownLoss = ability.param(QStringLiteral("RememberOwnLoss")).trimmed() == QLatin1String("True");
        const QString differenceText = ability.param(QStringLiteral("RememberDifference")).trimmed();
        const QString ownLossText = ability.param(QStringLiteral("RememberOwnLoss")).trimmed();
        if (ability.has(QStringLiteral("RememberDifference")) && differenceText != QLatin1String("True") &&
            differenceText != QLatin1String("False")) {
            reasons.append(QStringLiteral("param:ExchangeLife.RememberDifference"));
        }
        if (ability.has(QStringLiteral("RememberOwnLoss")) && ownLossText != QLatin1String("True") &&
            ownLossText != QLatin1String("False")) {
            reasons.append(QStringLiteral("param:ExchangeLife.RememberOwnLoss"));
        }
        if (difference && ownLoss) {
            reasons.append(QStringLiteral("param:ExchangeLife.RememberOwnLoss"));
        }
    }
    if (ability.has(QStringLiteral("ValidTgts"))) {
        const TargetSpec spec = TargetSpec::parse(ability.param(QStringLiteral("ValidTgts")));
        if (spec.players == TargetSpec::None || !spec.cardTerms.isEmpty()) {
            reasons.append(QStringLiteral("valid:%1").arg(ability.param(QStringLiteral("ValidTgts"))));
        }
    }
    if (!amountKey.isEmpty()) {
        const QString text = ability.param(amountKey).trimmed();
        bool integer = false;
        text.toInt(&integer);
        // LifeAmount$ is judged by checkLinkParams; Num$ is not a built-in amount key, so it is judged here.
        if (amountKey == QLatin1String("Num")) {
            if (text.isEmpty() || (!integer && !(svars && CountExpr::parseAmount(text, *svars).isSupported() &&
                                                 !CountExpr::parseAmount(text, *svars).usesTarget()))) {
                reasons.append(QStringLiteral("expr:%1.%2").arg(ability.api, amountKey));
            }
        } else if (text.isEmpty()) {
            reasons.append(QStringLiteral("expr:%1.%2").arg(ability.api, amountKey));
        }
    }
    return reasons;
}

} // namespace

void registerLifeEndChecks(EffectRegistry &registry)
{
    EffectCheck check;
    check.check = [](const ScriptAbility &ability, bool playerChosen) {
        return checkLifeEnd(ability, playerChosen, nullptr);
    };
    check.checkWithSvars = checkLifeEnd;
    check.changesBoard = false;
    check.definedNamesPlayers = true; // #2283: Defined$ is the player; a damaged permanent names nobody
    for (const char *api :
         {"LosesGame", "WinsGame", "GameDrawn", "SetLife", "Poison", "ExchangeLife", "ExchangeLifeVariant"}) {
        registry.add(QString::fromLatin1(api), check);
    }
}

} // namespace rules
