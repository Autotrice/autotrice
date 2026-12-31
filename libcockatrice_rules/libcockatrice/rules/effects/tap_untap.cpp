// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// Tap and Untap: the support side. The resolve side is game/effects/tap_untap_handler.cpp in the network library.

#include "../check_context.h"
#include "../effect_registry.h"
#include "../link_condition.h"
#include "../refusal_reason.h"
#include "../repeat_each.h"
#include "../target_spec.h"
#include "../valid_selector.h"

namespace rules
{

namespace
{

/// RAMP-SEARCH: untap the cards an earlier link remembered ("then if you control four or more lands, untap that
/// land"), optionally gated by `ConditionPresent$` / `ConditionCompare$` counted when the link runs.
QStringList checkUntapRemembered(const ScriptAbility &ability, bool playerChosen)
{
    static const QSet<QString> allowed = {"Defined", "ConditionPresent", "ConditionCompare", "ConditionDefined",
                                          "ConditionZone"};
    QStringList reasons = checkLinkParams(ability, allowed, playerChosen);
    settle(reasons, RefusalReason::defined(QStringLiteral("Untap"), QStringLiteral("Remembered"))); // read here
    reasons.append(LinkCondition::parse(ability).reasons);
    return reasons;
}

/// W11-UNTAP-PARAMS: "untap up to N lands": `UntapType$` / `Amount$` with `UntapUpTo$` (or `UntapExactly$`) names no
/// permanent; the `Defined$` player (default You) picks them when the link resolves. A computed Amount$ and
/// `Defined$ TriggeredPlayer` are reported here and cleared by script_support where the trigger and SVars are known.
QStringList checkUntapChosen(const ScriptAbility &ability, bool playerChosen, const QMap<QString, QString> *svars)
{
    static const QSet<QString> read = {"UntapType", "UntapUpTo", "UntapExactly", "Amount", "Defined"};
    ScriptAbility rest = ability;
    rest.params.removeIf([](const QPair<QString, QString> &p) { return read.contains(p.first); });
    QStringList reasons = checkLinkParams(rest, {}, playerChosen, svars);

    const bool upTo = ability.param(QStringLiteral("UntapUpTo")).trimmed() == QLatin1String("True");
    const bool exactly = ability.param(QStringLiteral("UntapExactly")).trimmed() == QLatin1String("True");
    if (upTo == exactly) {
        reasons.append(QStringLiteral("param:Untap.UntapType"));
    }
    bool numeric = false;
    ability.param(QStringLiteral("Amount")).trimmed().toInt(&numeric);
    if (!numeric) {
        reasons.append(QStringLiteral("expr:Untap.Amount"));
    }
    const QString who = ability.param(QStringLiteral("Defined")).trimmed();
    const QString type = ability.param(QStringLiteral("UntapType")).trimmed();
    if (who == QLatin1String("TriggeredPlayer")) {
        reasons.append(QStringLiteral("defined:Untap.TriggeredPlayer"));
    } else if (!who.isEmpty() && who != QLatin1String("You")) {
        reasons.append(QStringLiteral("defined:Untap.") + who);
    }
    if (type.isEmpty() || !ValidSelector::parse(type).isSupported()) {
        reasons.append(QStringLiteral("valid:Untap.UntapType"));
    }
    return reasons;
}

/// W23-TAP-ANYNUMBER: "tap any number of untapped creatures you control" (`CardChoices$` selector, `AnyNumber$ True`,
/// `ChoiceAmount$` the whole pool or a number). The controller picks none up to all when the link resolves; a `Tapper$`
/// other than the controller, or any other parameter, stays manual. `RememberTapped$ True` is read like a plain Tap.
/// `Defined$` is an unless cost's payment link (UnlessSpec::paymentLinks) naming the one player who picks and taps:
/// here it is a player (`You` or `RepeatEachPlayer:<id>`), not the card a plain Tap names. Any other form stays manual.
QStringList checkTapAnyNumber(const ScriptAbility &ability, bool playerChosen, const QMap<QString, QString> *svars)
{
    static const QSet<QString> read = {"CardChoices",  "AnyNumber",      "ChoiceAmount", "ChoiceExactly",
                                       "ChoicePrompt", "RememberTapped", "Defined",      "Tapper"};
    ScriptAbility rest = ability;
    rest.params.removeIf([](const QPair<QString, QString> &p) { return read.contains(p.first); });
    QStringList reasons = checkLinkParams(rest, {}, playerChosen, svars);
    if (ability.param(QStringLiteral("AnyNumber")).trimmed() != QLatin1String("True")) {
        reasons.append(QStringLiteral("param:Tap.AnyNumber"));
    }
    const QString who = ability.param(QStringLiteral("Defined"), QStringLiteral("You")).trimmed();
    if (who != QLatin1String("You") && !isRememberedPlayer(who)) {
        reasons.append(QStringLiteral("param:Tap.Defined"));
    }
    // Tapper$ names the same one player who picks and taps (a RepeatEach pass's player), and agrees with Defined$.
    if (ability.has(QStringLiteral("Tapper"))) {
        const QString tapper = ability.param(QStringLiteral("Tapper")).trimmed();
        if ((tapper != QLatin1String("You") && !isRememberedPlayer(tapper)) ||
            (ability.has(QStringLiteral("Defined")) && tapper != who)) {
            reasons.append(QStringLiteral("param:Tap.Tapper"));
        }
    }
    const QString choices = ability.param(QStringLiteral("CardChoices")).trimmed();
    const ValidSelector selector = ValidSelector::parse(choices);
    if (choices.isEmpty() || !selector.isSupported()) {
        reasons.append(QStringLiteral("valid:Tap.CardChoices"));
    }
    if (ability.has(QStringLiteral("ChoiceAmount"))) {
        const QString amount = ability.param(QStringLiteral("ChoiceAmount")).trimmed();
        bool numeric = false;
        amount.toInt(&numeric);
        if (!numeric && amount != QLatin1String("Count$Valid ") + choices) {
            reasons.append(QStringLiteral("param:Tap.ChoiceAmount"));
        }
    }
    // ChoiceExactly$ True: the pick is exactly ChoiceAmount$ cards (a cost), not up to it.
    if (ability.has(QStringLiteral("ChoiceExactly"))) {
        const QString exactly = ability.param(QStringLiteral("ChoiceExactly")).trimmed();
        if ((exactly != QLatin1String("True") && exactly != QLatin1String("False")) ||
            (exactly == QLatin1String("True") && !ability.has(QStringLiteral("ChoiceAmount")))) {
            reasons.append(QStringLiteral("param:Tap.ChoiceExactly"));
        }
    }
    if (ability.has(QStringLiteral("RememberTapped")) &&
        ability.param(QStringLiteral("RememberTapped")).trimmed() != QLatin1String("True")) {
        reasons.append(QStringLiteral("param:Tap.RememberTapped"));
    }
    return reasons;
}

/// Taps or untaps the one targeted permanent (or, for Untap, the remembered cards); players can't be targeted.
/// TAP-DEFINED: with no ValidTgts the subject is `Defined$` (Self, Targeted, Enchanted, Equipped, Remembered...), and
/// Forge reads a missing `Defined$` as Self ("untap this artifact").
/// W12-EXPR-PUMP-AND-TAP: `TargetMin$ X | TargetMax$ X` ("tap X target lands") is read through the SVars, as the other
/// several-target effects read theirs, so a bound the server can count (`Count$xPaid`) no longer refuses the link.
QStringList
checkTapUntap(const ScriptAbility &ability, bool playerChosen, const QMap<QString, QString> *svars = nullptr)
{
    if (ability.api == QLatin1String("Untap") && !ability.has(QStringLiteral("ValidTgts")) &&
        ability.has(QStringLiteral("UntapType"))) {
        return checkUntapChosen(ability, playerChosen, nullptr);
    }
    if (ability.api == QLatin1String("Tap") && !ability.has(QStringLiteral("ValidTgts")) &&
        ability.has(QStringLiteral("CardChoices"))) {
        return checkTapAnyNumber(ability, playerChosen, svars);
    }
    if (ability.api == QLatin1String("Untap") && !ability.has(QStringLiteral("ValidTgts")) &&
        ability.param(QStringLiteral("Defined")).trimmed() == QLatin1String("Remembered")) {
        return checkUntapRemembered(ability, playerChosen);
    }
    // TAP-REMEMBER-TAPPED: `RememberTapped$ True` on a Tap remembers the permanents this link tapped (not those that
    // were already tapped). The pick-any-number form (`CardChoices$` / `AnyNumber$`) and TapAll stay manual.
    static const QSet<QString> allowed = {"ValidTgts", "TargetMin", "TargetMax", "Defined", "RememberTapped"};
    QStringList reasons = checkLinkParams(ability, allowed, playerChosen, svars);
    if (ability.has(QStringLiteral("RememberTapped")) &&
        (ability.api != QLatin1String("Tap") ||
         ability.param(QStringLiteral("RememberTapped")).trimmed() != QLatin1String("True"))) {
        reasons.append(QStringLiteral("param:%1.RememberTapped").arg(ability.api));
    }
    // A missing Defined$ is Self, which needs nothing more; a named one was read by checkLinkParams.
    if (ability.has(QStringLiteral("ValidTgts")) &&
        TargetSpec::parse(ability.param(QStringLiteral("ValidTgts"))).players != TargetSpec::None) {
        reasons.append(QStringLiteral("valid:Player"));
    }
    return reasons;
}

/// KW-CREW: the synthetic `AB$ Crew | CrewPower$ N` a `K:Crew:N` keyword expands to. Nothing else is read.
QStringList checkCrew(const ScriptAbility &ability, bool)
{
    static const QSet<QString> allowed = {"CrewPower", "Cost", "SpellDescription", "ActivationLimit"};
    QStringList reasons;
    bool numeric = false;
    ability.param(QStringLiteral("CrewPower")).trimmed().toInt(&numeric);
    if (!numeric) {
        reasons.append(QStringLiteral("crew:power"));
    }
    for (const auto &[key, value] : ability.params) {
        if (!allowed.contains(key)) {
            reasons.append(QStringLiteral("param:Crew.%1").arg(key));
        }
    }
    return reasons;
}

/// KW-STATION: the synthetic `AB$ Station` a `K:Station` keyword expands to. Nothing else is read.
QStringList checkStation(const ScriptAbility &ability, bool)
{
    static const QSet<QString> allowed = {"Cost", "SorcerySpeed", "SpellDescription"};
    QStringList reasons;
    for (const auto &[key, value] : ability.params) {
        if (!allowed.contains(key)) {
            reasons.append(QStringLiteral("param:Station.%1").arg(key));
        }
    }
    return reasons;
}

/// KW-SADDLE: the synthetic `AB$ Saddle | CrewPower$ N | SorcerySpeed$ True` a `K:Saddle:N` keyword expands to.
QStringList checkSaddle(const ScriptAbility &ability, bool)
{
    static const QSet<QString> allowed = {"CrewPower", "Cost", "SorcerySpeed", "SpellDescription"};
    QStringList reasons;
    bool numeric = false;
    ability.param(QStringLiteral("CrewPower")).trimmed().toInt(&numeric);
    if (!numeric) {
        reasons.append(QStringLiteral("saddle:power"));
    }
    for (const auto &[key, value] : ability.params) {
        if (!allowed.contains(key)) {
            reasons.append(QStringLiteral("param:Saddle.%1").arg(key));
        }
    }
    return reasons;
}

} // namespace

void registerTapUntapChecks(EffectRegistry &registry)
{
    EffectCheck check;
    check.check =
        listCheck([](const ScriptAbility &ability, bool playerChosen) { return checkTapUntap(ability, playerChosen); });
    EffectCheck tap = check;
    tap.check = listCheck([](const ScriptAbility &ability, bool playerChosen, const QMap<QString, QString> *svars) {
        return checkTapUntap(ability, playerChosen, svars);
    });
    registry.add(QStringLiteral("Tap"), tap);
    EffectCheck untap = check;
    untap.check = listCheck([](const ScriptAbility &ability, bool playerChosen, const QMap<QString, QString> *svars) {
        if (!ability.has(QStringLiteral("ValidTgts")) && ability.has(QStringLiteral("UntapType"))) {
            return checkUntapChosen(ability, playerChosen, svars);
        }
        return checkTapUntap(ability, playerChosen, svars);
    });
    registry.add(QStringLiteral("Untap"), untap);
    registry.add(QStringLiteral("TapOrUntap"), check); // TAP-OR-UNTAP: the caster picks the direction when it resolves
    EffectCheck crew;
    crew.check = listCheck(checkCrew);
    crew.changesBoard = true;
    registry.add(QStringLiteral("Crew"), crew);
    EffectCheck station;
    station.check = listCheck(checkStation);
    station.changesBoard = true;
    registry.add(QStringLiteral("Station"), station);
    EffectCheck saddle;
    saddle.check = listCheck(checkSaddle);
    saddle.changesBoard = true;
    registry.add(QStringLiteral("Saddle"), saddle);
}

} // namespace rules
