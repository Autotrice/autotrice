// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// RemoveCounter and MoveCounter where the player picks the kind of counter: the support side. The resolve
// side is game/effects/counter_pick_handler.cpp in the network library.
//
// RemoveCounter | UpTo$ True with a fixed CounterNum$ N (any kind or one fixed kind) is ours too: zero to N counters.
// RemoveCounter takes the family over for `CounterType$ Any` and for `CounterNum$ All` or `Any` (a fixed kind with an
// amount stays with the generic branch inside checkCounterPickEntry()). `All` takes every counter of the kind (kind
// `All`: every counter); `Any` lets the player say how many. MoveCounter is new: a fixed kind or Any, a fixed or
// computed amount, from the effect's own permanent onto a target permanent, from a target permanent onto it, or between
// two targets (`TargetMin$ 2 | TargetMax$ 2`, the first gives and the second gets, optionally with
// `TargetsWithSameController$ True`), or from the earlier link's target onto this link's target (`Source$
// ParentTarget`). `CounterNum$ All` moves every counter of the fixed kind, or of every kind with `CounterType$ All`.
// Anything else says why it stays manual.

#include "../chain_reads.h"
#include "../check_context.h"
#include "../defined_spec.h"
#include "../effect_registry.h"
#include "../player_spec.h"
#include "../refusal_reason.h"
#include "../target_spec.h"
#include "../valid_selector.h"

namespace rules
{

/// `RemoveCounter | ValidTgts$ Player` takes a player counter (or every counter, `CounterType$ All`) off the
/// targeted player. The support check and the resolve handler both read this.
bool removesPlayerCounters(const ScriptAbility &ability)
{
    if (ability.api != QLatin1String("RemoveCounter")) {
        return false;
    }
    const QString type = ability.param(QStringLiteral("CounterType")).trimmed();
    if (type != QLatin1String("All") && playerCounterName(type).isEmpty()) {
        return false;
    }
    if (ability.has(QStringLiteral("Defined")) && !ability.has(QStringLiteral("ValidTgts"))) {
        // Final Act: "each opponent loses all counters" names the players, no target.
        return PlayerSpec::parse(ability.param(QStringLiteral("Defined"))).isOpponentsOnly();
    }
    if (!ability.has(QStringLiteral("ValidTgts"))) {
        return false;
    }
    const TargetSpec spec = TargetSpec::parse(ability.param(QStringLiteral("ValidTgts")));
    return spec.players != TargetSpec::None && !spec.hasCards && spec.isSupported();
}

bool removesAllFromPermanentOrOpponent(const ScriptAbility &ability)
{
    const auto is = [&](const char *key, const char *value) {
        return ability.param(QLatin1String(key)).trimmed() == QLatin1String(value);
    };
    if (ability.api != QLatin1String("RemoveCounter") || !ability.has(QStringLiteral("ValidTgts")) ||
        !is("Defined", "Targeted") || !is("CounterType", "All") || !is("CounterNum", "All") ||
        !is("RememberAmount", "True") || !is("TargetMin", "0") || !is("TargetMax", "1") ||
        ability.has(QStringLiteral("RememberRemoved")) || ability.has(QStringLiteral("UpTo")) ||
        ability.has(QStringLiteral("Choices")) || ability.has(QStringLiteral("Optional"))) {
        return false;
    }
    const TargetSpec spec = TargetSpec::parse(ability.param(QStringLiteral("ValidTgts")));
    return spec.players == TargetSpec::OpponentsOnly && spec.hasCards && spec.isSupported();
}

namespace
{

bool isAnyKind(const ScriptAbility &ability)
{
    return ability.param(QStringLiteral("CounterType")).trimmed() == QLatin1String("Any");
}

/// RemoveCounter whose CounterNum$ is a word (`All`, `Any`) and not an amount.
bool isWordNum(const ScriptAbility &ability)
{
    const QString num = ability.param(QStringLiteral("CounterNum")).trimmed();
    return num == QLatin1String("All") || num == QLatin1String("Any");
}

/// RemoveCounter | UpTo$ True: the player takes zero to CounterNum$ counters (a fixed number) off one permanent.
bool upToTrue(const ScriptAbility &ability)
{
    return ability.api == QLatin1String("RemoveCounter") &&
           ability.param(QStringLiteral("UpTo")).trimmed() == QLatin1String("True");
}

/// RemoveCounter | RememberRemoved$ True (the only form of RememberRemoved this family takes over).
bool rememberRemovedTrue(const ScriptAbility &ability)
{
    return ability.api == QLatin1String("RemoveCounter") &&
           ability.param(QStringLiteral("RememberRemoved")).trimmed() == QLatin1String("True");
}

/// `RemoveCounter | CounterType$ Any | CounterNum$ N` (optionally `UpTo$ True`) aimed at a
/// permanent-or-player target ("remove up to five counters from target artifact, creature, planeswalker, or
/// opponent"). A permanent target takes the card path; a player target loses counters of the player counter kinds it
/// holds, the kind(s) picked by the caster. One target, a fixed positive number, nothing remembered.
bool removesFromPermanentOrPlayer(const ScriptAbility &ability)
{
    if (ability.api != QLatin1String("RemoveCounter") || !ability.has(QStringLiteral("ValidTgts")) ||
        !isAnyKind(ability)) {
        return false;
    }
    bool ok = false;
    const int fixed = ability.param(QStringLiteral("CounterNum")).trimmed().toInt(&ok);
    if (!ok || fixed < 1 || ability.has(QStringLiteral("Choices")) || ability.has(QStringLiteral("Defined")) ||
        ability.param(QStringLiteral("TargetMax"), QStringLiteral("1")).trimmed() != QLatin1String("1") ||
        ability.param(QStringLiteral("TargetMin"), QStringLiteral("1")).trimmed() != QLatin1String("1") ||
        ability.has(QStringLiteral("RememberRemoved")) || ability.has(QStringLiteral("RememberAmount"))) {
        return false;
    }
    const TargetSpec spec = TargetSpec::parse(ability.param(QStringLiteral("ValidTgts")));
    return spec.players != TargetSpec::None && spec.hasCards && spec.isSupported();
}

/// The player-counter removal (removesPlayerCounters). `CounterNum$ N` is a positive number; `All` (or no
/// number) with a kind takes all of that kind, and with `CounterType$ All` every counter.
QStringList
checkRemoveCounterFromPlayer(const ScriptAbility &ability, bool playerChosen, const QMap<QString, QString> *svars)
{
    static const QSet<QString> allowed = {"CounterType", "CounterNum", "ValidTgts",
                                          "TargetMin",   "TargetMax",  "Defined"};
    QStringList reasons = checkLinkParams(ability, allowed, playerChosen, svars);
    const QString type = ability.param(QStringLiteral("CounterType")).trimmed();
    const bool allKinds = type == QLatin1String("All");
    if (type.contains(QLatin1Char(',')) || (!allKinds && playerCounterName(type).isEmpty())) {
        reasons.append(QStringLiteral("counter:RemoveCounter.type"));
    }
    const QString number = ability.param(QStringLiteral("CounterNum")).trimmed();
    bool ok = false;
    const int count = number.toInt(&ok);
    const bool allOfKind = number.isEmpty() || number == QLatin1String("All");
    if (allKinds ? !allOfKind : (!allOfKind && (!ok || count < 1))) {
        reasons.append(QStringLiteral("param:RemoveCounter.CounterNum"));
    }
    if (allOfKind) {
        // The generic amount check doesn't know `All`; the resolve reads it as "every counter of the kind".
        settle(reasons, RefusalReason::expr(QStringLiteral("RemoveCounter"), QStringLiteral("CounterNum")));
    }
    return reasons;
}

QStringList
checkCounterPick(const ScriptAbility &ability, bool playerChosen, const QMap<QString, QString> *svars = nullptr)
{
    if (removesPlayerCounters(ability)) {
        return checkRemoveCounterFromPlayer(ability, playerChosen, svars);
    }
    if (ability.api == QLatin1String("AddOrRemoveCounter")) {
        // The player chooses to put counters on or take them off one permanent: a fixed kind, or (no CounterType$ /
        // Any) one of the kinds already there. One targeted permanent (ValidTgts$).
        static const QSet<QString> addOrRemoveAllowed = {
            "CounterType", "CounterNum",           "ValidTgts",     "TargetMin",          "TargetMax",
            "Defined",     "RememberRemovedCards", "DefinedPlayer", "EachExistingCounter"};
        QStringList out = checkLinkParams(ability, addOrRemoveAllowed, playerChosen, svars);
        // DefinedPlayer$ names who decides add-or-remove (and the kind): the trigger's player, or you.
        if (ability.has(QStringLiteral("DefinedPlayer"))) {
            const QString who = ability.param(QStringLiteral("DefinedPlayer")).trimmed();
            if (who != QLatin1String("TriggeredPlayer") && who != QLatin1String("You")) {
                out.append(QStringLiteral("param:AddOrRemoveCounter.DefinedPlayer"));
            }
        }
        const QString type = ability.param(QStringLiteral("CounterType")).trimmed();
        // `EachExistingCounter$ True` makes the add-or-remove choice once for every kind the
        // permanent holds. No fixed kind goes with it (the kinds are the ones already there).
        if (ability.has(QStringLiteral("EachExistingCounter")) &&
            (ability.param(QStringLiteral("EachExistingCounter")).trimmed() != QLatin1String("True") ||
             (ability.has(QStringLiteral("CounterType")) && type != QLatin1String("ExistingCounter")))) {
            out.append(QStringLiteral("param:AddOrRemoveCounter.EachExistingCounter"));
        }
        if (type == QLatin1String("All") || type == QLatin1String("EachNotOn") ||
            (type == QLatin1String("ExistingCounter") && !ability.has(QStringLiteral("EachExistingCounter"))) ||
            type == QLatin1String("ChosenFromList") || type == QLatin1String("EachFromSource") ||
            type.contains(QLatin1Char(',')) || !playerCounterName(type).isEmpty() ||
            (ability.has(QStringLiteral("CounterType")) && type.isEmpty())) {
            out.append(QStringLiteral("counter:AddOrRemoveCounter.type"));
        }
        if (ability.has(QStringLiteral("TargetMax")) &&
            ability.param(QStringLiteral("TargetMax")).trimmed() != QLatin1String("1")) {
            out.append(QStringLiteral("param:AddOrRemoveCounter.TargetMax"));
        }
        if (ability.has(QStringLiteral("RememberRemovedCards")) &&
            ability.param(QStringLiteral("RememberRemovedCards")).trimmed() != QLatin1String("True") &&
            ability.param(QStringLiteral("RememberRemovedCards")).trimmed() != QLatin1String("False")) {
            out.append(QStringLiteral("param:AddOrRemoveCounter.RememberRemovedCards"));
        }
        const bool targeted = ability.has(QStringLiteral("ValidTgts"));
        if (targeted) {
            if (TargetSpec::parse(ability.param(QStringLiteral("ValidTgts"))).players != TargetSpec::None) {
                out.append(QStringLiteral("valid:Player"));
            }
        } else if (!ability.has(QStringLiteral("Defined"))) {
            // Defined$ names the one permanent (Self is still the effect's own); the shared Defined$ check
            // judges the form.
            out.append(QStringLiteral("targets:AddOrRemoveCounter"));
        }
        return out;
    }
    const bool move = ability.api == QLatin1String("MoveCounter");
    static const QSet<QString> removeAllowed = {"CounterType",    "CounterNum", "Defined",         "ValidTgts",
                                                "TargetMin",      "TargetMax",  "RememberRemoved", "RememberAmount",
                                                "UpTo",           "Choices",    "ChoiceAmount",    "MinChoiceAmount",
                                                "ChoiceOptional", "ChoiceZone"};
    static const QSet<QString> moveAllowed = {
        "CounterType",  "CounterNum", "Defined",     "Source",         "ValidTgts",    "TargetMin",
        "TargetMax",    "NonZero",    "RememberPut", "RememberAmount", "TargetUnique", "TargetsWithSameController",
        "ValidDefined", "ValidSource"};
    QStringList reasons = checkLinkParams(ability, move ? moveAllowed : removeAllowed, playerChosen, svars);
    const QString counterType = ability.param(QStringLiteral("CounterType")).trimmed();
    const QString num = ability.param(QStringLiteral("CounterNum")).trimmed();
    const bool anyNum = num == QLatin1String("Any");
    const bool allNum = num == QLatin1String("All");
    if (anyNum || allNum) {
        settle(reasons, RefusalReason::expr(ability.api, QStringLiteral("CounterNum")));
    }
    // A Choices$ pool of permanents to take counters off (the resolve side picks them and takes
    // CounterNum$ of one fixed kind off each). The pool is the battlefield, where the counters are.
    const bool choices = !move && ability.has(QStringLiteral("Choices"));
    if (choices) {
        for (const QString &part : ValidSelector::parse(ability.param(QStringLiteral("Choices"))).unsupported) {
            reasons.append(QStringLiteral("valid:") + part);
        }
        // One kind per picked permanent: a fixed kind, or Any (the kind is picked from what the permanent holds).
        if (counterType.isEmpty() || counterType == QLatin1String("All") || counterType == QLatin1String("EachNotOn") ||
            counterType.contains(QLatin1Char(','))) {
            reasons.append(QStringLiteral("param:RemoveCounter.Choices"));
        }
        bool fixedNumber = false;
        num.toInt(&fixedNumber);
        const bool exileCountIsFixed = num.isEmpty() || fixedNumber;
        if (ability.has(QStringLiteral("ChoiceZone")) &&
            ability.param(QStringLiteral("ChoiceZone")).trimmed() != QLatin1String("Battlefield") &&
            // The server reads exiled cards too (a fixed kind and number, see planChoicesRemoval).
            !(ability.param(QStringLiteral("ChoiceZone")).trimmed() == QLatin1String("Exile") &&
              counterType != QLatin1String("Any") && exileCountIsFixed)) {
            reasons.append(QStringLiteral("param:RemoveCounter.ChoiceZone"));
        }
        if (ability.has(QStringLiteral("ChoiceOptional")) &&
            ability.param(QStringLiteral("ChoiceOptional")).trimmed() != QLatin1String("True")) {
            reasons.append(QStringLiteral("param:RemoveCounter.ChoiceOptional"));
        }
        for (const QString &key : {QStringLiteral("ChoiceAmount"), QStringLiteral("MinChoiceAmount")}) {
            bool ok = false;
            const int amount = ability.param(key).trimmed().toInt(&ok);
            if (ability.has(key) && (!ok || amount < 0)) {
                reasons.append(QStringLiteral("param:RemoveCounter.%1").arg(key));
            }
        }
        // A fixed number per picked permanent, Any (the player says how many), or a computed amount the server
        // reads at resolve: not All, not UpTo.
        bool fixedOk = false;
        num.toInt(&fixedOk);
        const bool computedOk = !fixedOk && !num.isEmpty() && num != QLatin1String("Any") &&
                                num != QLatin1String("All") &&
                                !reasons.contains(QStringLiteral("expr:RemoveCounter.CounterNum"));
        if ((!num.isEmpty() && num != QLatin1String("Any") && !fixedOk && !computedOk) ||
            (fixedOk && num.toInt() < 1) || ability.has(QStringLiteral("UpTo"))) {
            reasons.append(QStringLiteral("param:RemoveCounter.Choices"));
        }
    }
    // One permanent at a time: the word amounts, and a remembered removal (one remembered count).
    if (!move && ability.has(QStringLiteral("UpTo")) && !upToTrue(ability)) {
        reasons.append(QStringLiteral("param:RemoveCounter.UpTo")); // only UpTo$ True is understood
    }
    if (!move && upToTrue(ability)) {
        // A fixed number only (the prompt's top is min(counters there, N)); no word amount, no remembered count.
        bool ok = false;
        const int fixed = num.toInt(&ok);
        if (!ok || fixed <= 0 || anyNum || allNum || rememberRemovedTrue(ability)) {
            settle(reasons, RefusalReason::expr(ability.api, QStringLiteral("CounterNum")));
            reasons.append(QStringLiteral("param:RemoveCounter.UpTo"));
        }
    }
    if (!move && (anyNum || allNum || upToTrue(ability) || rememberRemovedTrue(ability)) &&
        ability.param(QStringLiteral("TargetMax"), QStringLiteral("1")).trimmed() != QLatin1String("1")) {
        reasons.append(QStringLiteral("param:RemoveCounter.TargetMax"));
    }
    if (!ability.has(QStringLiteral("CounterType")) || counterType.isEmpty() ||
        (counterType == QLatin1String("All") && !allNum) ||
        (move && allNum && counterType == QLatin1String("Any")) || // which kind is "all"? the player would have to say

        (counterType == QLatin1String("EachNotOn") && (!move || anyNum))) {
        reasons.append(QStringLiteral("counter:%1.type").arg(ability.api));
    }
    if (move && ability.has(QStringLiteral("NonZero"))) {
        const QString v = ability.param(QStringLiteral("NonZero")).trimmed();
        if ((v != QLatin1String("True") && v != QLatin1String("False")) || !anyNum) {
            reasons.append(QStringLiteral("param:MoveCounter.NonZero"));
        }
    }
    if (move) {
        for (const QString &key : {QStringLiteral("RememberPut"), QStringLiteral("RememberAmount")}) {
            if (ability.has(key)) {
                const QString v = ability.param(key).trimmed();
                if (v != QLatin1String("True") && v != QLatin1String("False")) {
                    reasons.append(QStringLiteral("param:MoveCounter.%1").arg(key));
                }
            }
        }
    }
    if (!move && ability.has(QStringLiteral("RememberRemoved"))) {
        // The count of counters taken off is remembered (`Remembered$Amount`); a declined optional link would never
        // become the producer.
        const QString v = ability.param(QStringLiteral("RememberRemoved")).trimmed();
        if (v != QLatin1String("True") && v != QLatin1String("False")) {
            reasons.append(QStringLiteral("param:RemoveCounter.RememberRemoved"));
        } else if (v == QLatin1String("True") &&
                   ability.param(QStringLiteral("Optional")).trimmed() == QLatin1String("True")) {
            reasons.append(QStringLiteral("param:RemoveCounter.RememberRemoved-with-Optional"));
        }
    }
    if (!move && ability.has(QStringLiteral("RememberAmount"))) {
        // Forge's generic "remember how much this did" on a removal: the count taken off, like RememberRemoved.
        const QString v = ability.param(QStringLiteral("RememberAmount")).trimmed();
        if (v != QLatin1String("True") && v != QLatin1String("False")) {
            reasons.append(QStringLiteral("param:RemoveCounter.RememberAmount"));
        } else if (v == QLatin1String("True") &&
                   ability.param(QStringLiteral("RememberRemoved")).trimmed() == QLatin1String("True")) {
            // One remembered number: two producers would overwrite each other instead of adding up.
            reasons.append(QStringLiteral("param:RemoveCounter.RememberAmount"));
        }
    }
    const bool targeted = ability.has(QStringLiteral("ValidTgts"));
    if (targeted && TargetSpec::parse(ability.param(QStringLiteral("ValidTgts"))).players != TargetSpec::None &&
        !removesFromPermanentOrPlayer(ability) && !removesAllFromPermanentOrOpponent(ability)) {
        reasons.append(QStringLiteral("valid:Player"));
    }
    if (!move) {
        // Remove from the one targeted permanent, else from the effect's own permanent (Defined$ Self, the default).
        return reasons;
    }
    // Move: one end is the effect's own permanent (Source$ Self or Defined$ Self), the other the one target,
    // or two targets, or ParentTarget -> target, or non-targeted Source$ Self -> Defined$ <permanent>.
    const QString source = ability.param(QStringLiteral("Source")).trimmed();
    const QString defined = ability.param(QStringLiteral("Defined")).trimmed();
    const bool sourceSelf = source == QLatin1String("Self");
    const bool definedSelf = defined == QLatin1String("Self");
    // Two targets and no Source$/Defined$: the first target gives, the second gets.
    const bool twoTargets = targeted && !ability.has(QStringLiteral("Source")) &&
                            !ability.has(QStringLiteral("Defined")) &&
                            ability.param(QStringLiteral("TargetMin")).trimmed() == QLatin1String("2") &&
                            ability.param(QStringLiteral("TargetMax")).trimmed() == QLatin1String("2");
    // Source$ ParentTarget with a target of its own: the earlier link's target gives, this link's target gets.
    const bool parentTarget =
        targeted && source == QLatin1String("ParentTarget") && !ability.has(QStringLiteral("Defined")) &&
        ability.param(QStringLiteral("TargetMax"), QStringLiteral("1")).trimmed() == QLatin1String("1") &&
        ability.param(QStringLiteral("TargetMin"), QStringLiteral("1")).trimmed() == QLatin1String("1");
    if (ability.has(QStringLiteral("TargetsWithSameController")) &&
        (!twoTargets ||
         ability.param(QStringLiteral("TargetsWithSameController")).trimmed() != QLatin1String("True"))) {
        reasons.append(QStringLiteral("param:MoveCounter.TargetsWithSameController"));
    }
    if (ability.has(QStringLiteral("TargetUnique")) &&
        !((twoTargets || parentTarget) &&
          ability.param(QStringLiteral("TargetUnique")).trimmed() == QLatin1String("True")) &&
        !reasons.contains(QStringLiteral("param:MoveCounter.TargetUnique"))) {
        reasons.append(QStringLiteral("param:MoveCounter.TargetUnique"));
    }
    if (twoTargets || parentTarget) {
        return reasons;
    }
    if (ability.has(QStringLiteral("ValidSource"))) {
        // No target: ValidSource$ <selector> + Defined$ Self, one fixed kind and CounterNum$ All. Every matching
        // permanent gives all its counters of the kind to the effect's own permanent, with no prompt.
        const bool fixedKind = !counterType.isEmpty() && counterType != QLatin1String("Any") &&
                               counterType != QLatin1String("All") && counterType != QLatin1String("EachNotOn") &&
                               !counterType.contains(QLatin1Char(','));
        const bool validSourceRead =
            !targeted && definedSelf && !ability.has(QStringLiteral("Source")) && allNum && fixedKind &&
            !ability.has(QStringLiteral("NonZero")) && !ability.has(QStringLiteral("RememberPut")) &&
            !ability.has(QStringLiteral("RememberAmount")) && !ability.has(QStringLiteral("ValidDefined")) &&
            ValidSelector::parse(ability.param(QStringLiteral("ValidSource"))).isSupported();
        if (!validSourceRead) {
            reasons.append(QStringLiteral("targets:MoveCounter"));
        }
        return reasons;
    }
    if (ability.has(QStringLiteral("ValidDefined"))) {
        // Source$ Self, CounterNum$ Any of one fixed kind, spread over the permanents ValidDefined$ names: the player
        // says how many go to each.
        const bool fixedKind = !counterType.isEmpty() && counterType != QLatin1String("Any") &&
                               counterType != QLatin1String("All") && counterType != QLatin1String("EachNotOn");
        if (targeted || !sourceSelf || ability.has(QStringLiteral("Defined")) || !anyNum || !fixedKind ||
            ability.has(QStringLiteral("NonZero")) || ability.has(QStringLiteral("RememberPut")) ||
            ability.has(QStringLiteral("RememberAmount")) ||
            !DefinedSpec::parse(QStringLiteral("Valid ") + ability.param(QStringLiteral("ValidDefined")).trimmed())
                 .isSupported()) {
            reasons.append(QStringLiteral("targets:MoveCounter"));
        }
        return reasons;
    }
    if (ability.has(QStringLiteral("Source")) && !sourceSelf) {
        reasons.append(QStringLiteral("defined:MoveCounter.Source.%1").arg(source));
    }
    if (!targeted && sourceSelf && ability.has(QStringLiteral("Defined")) && !definedSelf) {
        return reasons;
    }
    const bool oneTargetSelf = targeted && ((sourceSelf && !ability.has(QStringLiteral("Defined"))) ||
                                            (!ability.has(QStringLiteral("Source")) && definedSelf));
    if (!oneTargetSelf && !reasons.contains(QStringLiteral("defined:MoveCounter.with-ValidTgts"))) {
        // Needs a target plus exactly one of Source$ Self (target gets) and Defined$ Self (target gives).
        reasons.append(QStringLiteral("targets:MoveCounter"));
    }
    return reasons;
}

} // namespace

namespace
{
/// The trigger form AddOrRemoveCounter reads.
void counterPickInContext(const CheckContext &context, CheckResult &out)
{
    const ScriptAbility &ability = context.ability;
    // `DefinedPlayer$ TriggeredPlayer` on an AddOrRemoveCounter is read from the offered trigger's record,
    // so it is refused where this trigger's event does not name a player (a spell or activated ability).
    if (ability.api == QLatin1String("AddOrRemoveCounter") &&
        ability.param(QStringLiteral("DefinedPlayer")).trimmed() == QLatin1String("TriggeredPlayer") &&
        !detail::definedPlayerSupported(QStringLiteral("TriggeredPlayer"), context.trigger())) {
        out.raise(QStringLiteral("param:AddOrRemoveCounter.DefinedPlayer"));
    }
}
bool isExtendedRemoveCounter(const ScriptAbility &ability)
{
    return removesPlayerCounters(ability) || isAnyKind(ability) || isWordNum(ability) || upToTrue(ability) ||
           ability.has(QStringLiteral("Choices")) ||
           // True is ours; `False` stays with the generic branch; any other value is refused here with a reason.
           (ability.has(QStringLiteral("RememberRemoved")) &&
            ability.param(QStringLiteral("RememberRemoved")).trimmed() != QLatin1String("False")) ||
           (ability.has(QStringLiteral("RememberAmount")) &&
            ability.param(QStringLiteral("RememberAmount")).trimmed() != QLatin1String("False"));
}

void checkCounterPickEntry(const CheckContext &context, CheckResult &out)
{
    if (context.ability.api == QLatin1String("RemoveCounter") && !isExtendedRemoveCounter(context.ability)) {
        // Generic RemoveCounter branch: fixed counter kind and amount, with RememberRemoved$/RememberAmount$ absent
        // or False.
        static const QSet<QString> genericParams = {"CounterType", "CounterNum", "Defined",
                                                    "ValidTgts",   "TargetMin",  "TargetMax"};
        checkGenericLink(context, genericParams, out);
        return;
    }
    // Extended RemoveCounter branch plus all MoveCounter and AddOrRemoveCounter links.
    out.refuse(checkCounterPick(context.ability, context.playerChosen, context.svars));
    if (context.scope) {
        counterPickInContext(context, out);
    }
}
} // namespace

void registerCounterPickChecks(EffectRegistry &registry)
{
    EffectCheck check;
    check.check = checkCounterPickEntry;
    // The handler reads card-valued Defined$ forms only (definedresolver::resolveCards); counters on a
    // Defined$ player stay manual.
    check.readsDefined = [](const ScriptAbility &, const QString &form) {
        return DefinedSpec::parse(form).isSupported();
    };
    registry.add(QStringLiteral("MoveCounter"), check);
    registry.add(QStringLiteral("AddOrRemoveCounter"), check);
    registry.add(QStringLiteral("RemoveCounter"), check);
}

} // namespace rules
