// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// PutCounter forms the built-in counter effect doesn't cover: the support side. The resolve side
// is game/effects/counter_defined_handler.cpp in the network library.
//
//  - `Adapt$ N`: N +1/+1 counters, only if the permanent has none.
//  - `Monstrosity$ N`: N +1/+1 counters, only if it isn't monstrous yet, and it becomes monstrous.
//  - `CounterType$ A,B`: the controller picks one kind from the list.
//  - `Choices$ <valid>`: the controller picks the permanent that gets the counters from those that match.
//  - `Choices$ <valid>` with `ChoiceAmount$ N`: the controller picks up to N of the matching permanents, and each
//    one gets `CounterNum$` counters (`MinChoiceAmount$ 0` says the pick may be empty; `ChoiceOptional$ True`
//    makes it optional). With `DividedAsYouChoose$ D` the D counters are split among the picked permanents
//    instead, each getting at least `MinChoiceAmount$` (at least one when it is absent).
//  - `UpTo$ True` (with `MaxFromEffect$ N`): the controller picks how many counters to put, from zero up to
//    `CounterNum$` (and never past N counters of that kind in total on the permanent).
//  - `Bolster$ N` (CR 701.39): N +1/+1 counters on the creature its controller controls with the least toughness;
//    the controller picks among ties.
//  - `CounterTypes$ A,B`: CounterNum$ counters of every kind listed (a repeated kind counts again).
//  - `CounterType$ EachFromSource | EachFromSource$ <card>`: as many counters of each kind as that card has (its last
//    known counters once it has left).
//  - `CounterType$ ExistingCounter | EachExistingCounter$ True`: one counter of each kind the subject already has.
//  - `CounterNumPerDefined$ X`: each subject gets its own amount, X worked out with that subject as the source
//    (`Count$CardToughness`, `Count$CardNumColors`). One plain counter kind; no other amount or pick form.
//  - `ChoiceTitle$`: the text of the Choices$ question.
//  - `RememberCards$ True | RememberPut$ True`: the permanents the counters go on are remembered for the later links of
//    the resolve (`Defined$ Remembered`); RememberPut$ only those that actually got counters.
// The subject otherwise comes from an arrow or from Defined$ (Self when absent), as for the built-in effect.
// Anything else says why it stays manual.

#include "../chain_reads.h"
#include "../check_context.h"
#include "../count_expr.h"
#include "../defined_spec.h"
#include "../effect_registry.h"
#include "../player_spec.h"
#include "../target_spec.h"
#include "../valid_selector.h"

#include <QRegularExpression>

namespace rules
{

namespace
{

bool isListOfKinds(const ScriptAbility &ability)
{
    return ability.param(QStringLiteral("CounterType")).contains(QLatin1Char(','));
}

/// `CounterTypes$ A,ChosenFromList | TypeList$ X,Y`: one counter of A and one of a kind the caster picks from the
/// list. Read only when the list is a plain set of card counter kinds and ChosenFromList appears once.
bool chosenFromListReadable(const ScriptAbility &ability)
{
    const QStringList fixed = ability.param(QStringLiteral("CounterTypes")).split(QLatin1Char(','));
    int chosen = 0;
    for (const QString &k : fixed) {
        chosen += k.trimmed() == QLatin1String("ChosenFromList") ? 1 : 0;
    }
    if (chosen != 1 || !ability.has(QStringLiteral("TypeList"))) {
        return false;
    }
    for (const QString &k : ability.param(QStringLiteral("TypeList")).split(QLatin1Char(','))) {
        const QString t = k.trimmed();
        if (t.isEmpty() || t == QLatin1String("Any") || t == QLatin1String("All") ||
            t == QLatin1String("ExistingCounter") || t == QLatin1String("ChosenFromList") ||
            !playerCounterName(t).isEmpty()) {
            return false;
        }
    }
    return true;
}

/// `ValidTgts$ Player` (players only) with a player-counter kind: the counters go on the targeted player.
bool targetsPlayerForCounters(const ScriptAbility &ability)
{
    if (playerCounterName(ability.param(QStringLiteral("CounterType"))).isEmpty() ||
        !ability.has(QStringLiteral("ValidTgts"))) {
        return false;
    }
    const TargetSpec spec = TargetSpec::parse(ability.param(QStringLiteral("ValidTgts")));
    return spec.players != TargetSpec::None && !spec.hasCards && spec.isSupported();
}

/// `CounterType$ ExistingCounter` without `EachExistingCounter$`, on one target: the caster picks one kind the target
/// already has, and it gets more of that kind. Any other counter source or multi-subject form is not this one.
bool picksExistingKind(const ScriptAbility &ability)
{
    if (ability.param(QStringLiteral("CounterType")).trimmed() != QLatin1String("ExistingCounter") ||
        !ability.has(QStringLiteral("ValidTgts"))) {
        return false;
    }
    for (const char *other : {"EachExistingCounter", "Choices", "CounterTypes", "EachFromSource", "Defined", "Adapt",
                              "Monstrosity", "Bolster", "UpTo", "DividedAsYouChoose", "TargetMin", "TargetMax",
                              "CounterNumPerDefined", "UniqueType", "RandomType", "RememberCards", "RememberPut"}) {
        if (ability.has(QString::fromLatin1(other))) {
            return false;
        }
    }
    return true;
}

QStringList checkCounterDefined(const ScriptAbility &ability, bool playerChosen, const QMap<QString, QString> *svars)
{
    static const QSet<QString> allowed = {"CounterType",
                                          "CounterNum",
                                          "Defined",
                                          "ValidTgts",
                                          "Subtract",
                                          "TargetMin",
                                          "TargetMax",
                                          "Adapt",
                                          "Monstrosity",
                                          "Choices",
                                          "Bolster",
                                          "CounterTypes",
                                          "TypeList",
                                          "EachFromSource",
                                          "ChoiceTitle",
                                          "RememberCards",
                                          "RememberPut",
                                          "RememberCostMana",
                                          "ChoiceAmount",
                                          "MinChoiceAmount",
                                          "DividedAsYouChoose",
                                          "DividedUpTo",
                                          "UpTo",
                                          "MaxFromEffect",
                                          "ChoiceOptional",
                                          "RememberAmount",
                                          "EachExistingCounter",
                                          "Chooser",
                                          "CounterNumPerDefined",
                                          "UniqueType",
                                          "RandomType",
                                          "CounterTypePerDefined",
                                          "ForColor",
                                          "SpecifyCounter",
                                          "TriggeredCounterMap"};
    QStringList reasons = checkLinkParams(ability, allowed, playerChosen, svars);
    const bool adapt = ability.has(QStringLiteral("Adapt"));
    const bool monstrosity = ability.has(QStringLiteral("Monstrosity"));
    const bool bolster = ability.has(QStringLiteral("Bolster"));
    if (adapt && monstrosity) {
        reasons.append(QStringLiteral("param:PutCounter.Adapt-with-Monstrosity"));
    }
    if (bolster && (adapt || monstrosity || ability.has(QStringLiteral("Choices")) ||
                    ability.has(QStringLiteral("ValidTgts")) || ability.has(QStringLiteral("Defined")))) {
        reasons.append(QStringLiteral("param:PutCounter.Bolster-with-subject"));
    }
    for (const QString &key : {QStringLiteral("Adapt"), QStringLiteral("Monstrosity"), QStringLiteral("Bolster")}) {
        if (!ability.has(key)) {
            continue;
        }
        const QString amount = ability.param(key).trimmed();
        bool ok = false;
        amount.toInt(&ok);
        // Bolster's amount is a numeric param, read like CounterNum$ (an SVar must be computable).
        if (!ok && key != QLatin1String("Bolster") && !(svars && svars->contains(amount))) {
            reasons.append(QStringLiteral("expr:PutCounter.%1").arg(key));
        }
        if (ability.has(QStringLiteral("CounterType")) || ability.has(QStringLiteral("CounterNum"))) {
            reasons.append(QStringLiteral("param:PutCounter.%1-with-CounterType").arg(key));
        }
    }
    if (ability.has(QStringLiteral("CounterNumPerDefined"))) {
        // Forge reads the amount per defined object; it replaces CounterNum$ and fits only a plain single kind.
        const QString per = ability.param(QStringLiteral("CounterNumPerDefined")).trimmed();
        bool perInt = false;
        per.toInt(&perInt);
        if (!perInt && !(svars && CountExpr::parseAmount(per, *svars).isSupported())) {
            reasons.append(QStringLiteral("expr:PutCounter.CounterNumPerDefined"));
        }
        if (ability.has(QStringLiteral("CounterNum")) || adapt || monstrosity || bolster ||
            ability.has(QStringLiteral("Choices")) || ability.has(QStringLiteral("CounterTypes")) ||
            ability.has(QStringLiteral("EachFromSource")) || ability.has(QStringLiteral("EachExistingCounter")) ||
            ability.has(QStringLiteral("UpTo")) || ability.has(QStringLiteral("DividedAsYouChoose")) ||
            isListOfKinds(ability) || !playerCounterName(ability.param(QStringLiteral("CounterType"))).isEmpty()) {
            reasons.append(QStringLiteral("param:PutCounter.CounterNumPerDefined-with-form"));
        }
    }
    // `CounterTypePerDefined$ True | CounterType$ A,B,C | Defined$ ...` asks the caster for one kind
    // of the list for each token an earlier link made (Invoke the Ancients). Only a plain list of card kinds.
    if (ability.has(QStringLiteral("CounterTypePerDefined"))) {
        bool plainKinds = isListOfKinds(ability);
        for (const QString &kind : ability.param(QStringLiteral("CounterType")).split(QLatin1Char(','))) {
            const QString k = kind.trimmed();
            plainKinds = plainKinds && !k.isEmpty() && k != QLatin1String("Any") && k != QLatin1String("All") &&
                         k != QLatin1String("ExistingCounter") && playerCounterName(k).isEmpty();
        }
        bool otherForm = false;
        for (const char *other : {"ValidTgts",
                                  "Choices",
                                  "CounterTypes",
                                  "EachFromSource",
                                  "EachExistingCounter",
                                  "UpTo",
                                  "DividedAsYouChoose",
                                  "Adapt",
                                  "Monstrosity",
                                  "Bolster",
                                  "RandomType",
                                  "UniqueType",
                                  "CounterNumPerDefined",
                                  "TypeList",
                                  "RememberCards",
                                  "RememberPut",
                                  "RememberAmount",
                                  "Chooser",
                                  "Subtract",
                                  "ChoiceOptional",
                                  "ChoiceAmount",
                                  "MinChoiceAmount",
                                  "ChoiceTitle",
                                  "TargetMin",
                                  "TargetMax",
                                  "DividedUpTo",
                                  "MaxFromEffect"}) {
            otherForm = otherForm || ability.has(QString::fromLatin1(other));
        }
        if (ability.param(QStringLiteral("CounterTypePerDefined")).trimmed() != QLatin1String("True") || !plainKinds ||
            otherForm || ability.param(QStringLiteral("Defined")).trimmed() != QLatin1String("Remembered")) {
            reasons.append(QStringLiteral("param:PutCounter.CounterTypePerDefined"));
        }
    }
    // For-color and specify-counter forms (Call the Spirit Dragons, Exotic Pets): each is one exact shape, anything
    // else beside it stays manual.
    if (ability.has(QStringLiteral("ForColor")) || ability.has(QStringLiteral("SpecifyCounter"))) {
        static const QStringList otherKeys = {"ValidTgts",
                                              "Defined",
                                              "EachFromSource",
                                              "EachExistingCounter",
                                              "UpTo",
                                              "DividedAsYouChoose",
                                              "DividedUpTo",
                                              "Adapt",
                                              "Monstrosity",
                                              "Bolster",
                                              "RandomType",
                                              "UniqueType",
                                              "CounterNumPerDefined",
                                              "TypeList",
                                              "Subtract",
                                              "MaxFromEffect",
                                              "ChoiceAmount",
                                              "MinChoiceAmount",
                                              "ChoiceOptional",
                                              "Chooser",
                                              "CounterTypePerDefined",
                                              "RememberCards",
                                              "RememberAmount",
                                              "TargetMin",
                                              "TargetMax"};
        bool otherForm = false;
        for (const QString &other : otherKeys) {
            otherForm = otherForm || ability.has(other);
        }
        if (ability.has(QStringLiteral("ForColor"))) {
            // One pick per colour, `ChosenColor` in the pick standing for that colour; one plain kind of counter.
            static const QRegularExpression chosenColor(QStringLiteral("[.+]ChosenColor(?![A-Za-z])"));
            const QString pick = ability.param(QStringLiteral("Choices"));
            const QString kind = ability.param(QStringLiteral("CounterType")).trimmed();
            const bool plainKind = !kind.isEmpty() && !kind.contains(QLatin1Char(',')) &&
                                   kind != QLatin1String("Any") && kind != QLatin1String("All") &&
                                   kind != QLatin1String("ExistingCounter") && playerCounterName(kind).isEmpty();
            if (ability.param(QStringLiteral("ForColor")).trimmed() != QLatin1String("True") || otherForm ||
                ability.has(QStringLiteral("SpecifyCounter")) || ability.has(QStringLiteral("CounterTypes")) ||
                !plainKind || !ability.has(QStringLiteral("Choices")) || pick.count(chosenColor) != 1 ||
                pick.count(QStringLiteral("ChosenColor")) != 1) {
                reasons.append(QStringLiteral("param:PutCounter.ForColor"));
            }
        }
        if (ability.has(QStringLiteral("SpecifyCounter"))) {
            // The caster picks, for each kind of counter on the permanents `EachType_<valid>` names, one of the
            // tokens an earlier link remembers to put it on.
            const QString each = ability.param(QStringLiteral("CounterTypes")).trimmed();
            const QString valid = each.mid(QStringLiteral("EachType_").size());
            if (ability.param(QStringLiteral("SpecifyCounter")).trimmed() != QLatin1String("True") || otherForm ||
                ability.has(QStringLiteral("ForColor")) || ability.has(QStringLiteral("CounterType")) ||
                ability.has(QStringLiteral("RememberPut")) || ability.has(QStringLiteral("ChoiceTitle")) ||
                !each.startsWith(QLatin1String("EachType_")) || each.contains(QLatin1Char(',')) ||
                !ValidSelector::parse(valid).isSupported() ||
                ability.param(QStringLiteral("Choices")).trimmed() != QLatin1String("Creature.IsRemembered")) {
                reasons.append(QStringLiteral("param:PutCounter.SpecifyCounter"));
            }
        }
    }
    const bool kindSet = ability.has(QStringLiteral("CounterTypes"));
    if (ability.has(QStringLiteral("TypeList")) &&
        !(kindSet && ability.param(QStringLiteral("CounterTypes")).contains(QLatin1String("ChosenFromList")))) {
        reasons.append(QStringLiteral("param:PutCounter.TypeList"));
    }
    const bool fromSource = ability.has(QStringLiteral("EachFromSource"));
    // `TriggeredCounterMap$ True` puts the kind and number of counters the trigger's event saw
    // on the Defined$ Self permanent (no CounterType$ or CounterNum$ beside it; a map value or a pick is another form).
    const bool counterMap = ability.has(QStringLiteral("TriggeredCounterMap"));
    if (counterMap) {
        bool otherForm = false;
        for (const char *other : {"CounterType",
                                  "CounterNum",
                                  "CounterTypes",
                                  "EachFromSource",
                                  "EachExistingCounter",
                                  "Choices",
                                  "Adapt",
                                  "Monstrosity",
                                  "Bolster",
                                  "UpTo",
                                  "DividedAsYouChoose",
                                  "DividedUpTo",
                                  "ValidTgts",
                                  "TargetMin",
                                  "TargetMax",
                                  "RandomType",
                                  "UniqueType",
                                  "CounterNumPerDefined",
                                  "TypeList",
                                  "Subtract",
                                  "RememberCards",
                                  "RememberPut",
                                  "RememberAmount",
                                  "ForColor",
                                  "SpecifyCounter",
                                  "CounterTypePerDefined"}) {
            otherForm = otherForm || ability.has(QString::fromLatin1(other));
        }
        if (ability.param(QStringLiteral("TriggeredCounterMap")).trimmed() != QLatin1String("True") || otherForm ||
            ability.param(QStringLiteral("Defined")).trimmed() != QLatin1String("Self")) {
            reasons.append(QStringLiteral("param:PutCounter.TriggeredCounterMap"));
        }
    }
    // `CounterType$ ExistingCounter | EachExistingCounter$ True` puts one counter of every kind
    // already on the subject. The subject gives the kinds, so a fixed kind, a pick or a second counter source is
    // another form.
    const bool eachExisting = ability.has(QStringLiteral("EachExistingCounter"));
    if (kindSet) {
        if (adapt || monstrosity || bolster || fromSource || ability.has(QStringLiteral("CounterType"))) {
            reasons.append(QStringLiteral("param:PutCounter.CounterTypes"));
        }
        for (const QString &kind : ability.param(QStringLiteral("CounterTypes")).split(QLatin1Char(','))) {
            const QString k = kind.trimmed();
            if (k.isEmpty() || k == QLatin1String("Any") || k == QLatin1String("All") ||
                k == QLatin1String("ExistingCounter") ||
                (k.startsWith(QLatin1String("EachType_")) && !ability.has(QStringLiteral("SpecifyCounter"))) ||
                (k == QLatin1String("ChosenFromList") && !chosenFromListReadable(ability)) ||
                !playerCounterName(k).isEmpty()) {
                reasons.append(QStringLiteral("counter:PutCounter.type"));
                break;
            }
        }
    }
    if (fromSource) {
        const QString from = ability.param(QStringLiteral("EachFromSource")).trimmed();
        if (adapt || monstrosity || bolster || ability.has(QStringLiteral("CounterNum")) ||
            ability.param(QStringLiteral("CounterType")).trimmed() != QLatin1String("EachFromSource") ||
            (from != QLatin1String("Self") && from != QLatin1String("TriggeredCard") &&
             from != QLatin1String("TriggeredCardLKICopy"))) {
            reasons.append(QStringLiteral("param:PutCounter.EachFromSource"));
        }
    }
    if (eachExisting) {
        if (ability.param(QStringLiteral("EachExistingCounter")).trimmed() != QLatin1String("True")) {
            reasons.append(QStringLiteral("param:PutCounter.EachExistingCounter"));
        }
        // One counter of each kind the subject already has: no fixed kind, no pick, and no other counter source.
        if (ability.param(QStringLiteral("CounterType")).trimmed() != QLatin1String("ExistingCounter") ||
            isListOfKinds(ability) || adapt || monstrosity || bolster || kindSet || fromSource ||
            ability.has(QStringLiteral("Choices")) || ability.has(QStringLiteral("UpTo")) ||
            ability.has(QStringLiteral("DividedAsYouChoose"))) {
            reasons.append(QStringLiteral("param:PutCounter.EachExistingCounter-with-form"));
        }
    }
    // `UniqueType$ True | RandomType$ True | CounterType$ A,B,C` puts one counter of a kind picked
    // at random from the list that the subject does not hold yet. Only the pair, on a plain list, is read.
    if (ability.has(QStringLiteral("UniqueType")) || ability.has(QStringLiteral("RandomType"))) {
        const bool pair = ability.param(QStringLiteral("UniqueType")).trimmed() == QLatin1String("True") &&
                          ability.param(QStringLiteral("RandomType")).trimmed() == QLatin1String("True");
        if (!pair || !isListOfKinds(ability) || adapt || monstrosity || bolster || kindSet || fromSource ||
            eachExisting || ability.has(QStringLiteral("Choices")) || ability.has(QStringLiteral("UpTo")) ||
            ability.has(QStringLiteral("DividedAsYouChoose"))) {
            reasons.append(QStringLiteral("param:PutCounter.UniqueType"));
        }
    }
    if (ability.has(QStringLiteral("ChoiceTitle")) && !ability.has(QStringLiteral("Choices"))) {
        reasons.append(QStringLiteral("param:PutCounter.ChoiceTitle"));
    }
    const bool existingPick = picksExistingKind(ability);
    if (!adapt && !monstrosity && !bolster && !kindSet && !fromSource && !eachExisting && !existingPick &&
        !counterMap) {
        const QStringList kinds = ability.param(QStringLiteral("CounterType")).split(QLatin1Char(','));
        for (const QString &kind : kinds) {
            const QString k = kind.trimmed();
            if (k.isEmpty() || k == QLatin1String("Any") || k == QLatin1String("All") ||
                k == QLatin1String("ExistingCounter")) {
                reasons.append(QStringLiteral("counter:PutCounter.type"));
                break;
            }
        }
    }
    const bool onPlayers = !playerCounterName(ability.param(QStringLiteral("CounterType"))).isEmpty();
    if (onPlayers && (adapt || monstrosity || bolster || ability.has(QStringLiteral("Choices")))) {
        reasons.append(QStringLiteral("param:PutCounter.player-counter-with-permanent-form"));
    }
    for (const QString &key :
         {QStringLiteral("RememberCards"), QStringLiteral("RememberPut"), QStringLiteral("RememberAmount")}) {
        if (!ability.has(key)) {
            continue;
        }
        if (ability.param(key).trimmed() != QLatin1String("True")) {
            reasons.append(QStringLiteral("param:PutCounter.%1").arg(key));
        } else if (key != QLatin1String("RememberAmount") && (adapt || monstrosity)) {
            // The remembered list holds permanents; Adapt/Monstrosity may skip a permanent when they resolve.
            // RememberAmount is a number, which the handler records after the counters land.
            reasons.append(QStringLiteral("param:PutCounter.%1-with-form").arg(key));
        }
    }
    if (ability.has(QStringLiteral("RememberCostMana")) &&
        (ability.param(QStringLiteral("RememberCostMana")).trimmed() != QLatin1String("True") || adapt || monstrosity ||
         bolster || ability.has(QStringLiteral("ValidTgts")))) {
        reasons.append(QStringLiteral("param:PutCounter.RememberCostMana"));
    }
    const bool targeted = ability.has(QStringLiteral("ValidTgts"));
    // `ValidTgts$ <player> | Choices$ <...ControlledBy TargetedPlayer>` (Hunted Nightmare): the target is no subject,
    // it only says whose permanents the pick is made from. One player, and the pick must read them.
    bool picksForTarget = false;
    // The whole Choices$ must be that one restriction: an extra term or property would be dropped, and a Defined$
    // beside Choices$ is never read.
    if (targeted && ability.has(QStringLiteral("Choices")) && !ability.has(QStringLiteral("Defined")) &&
        ability.param(QStringLiteral("TargetMax"), QStringLiteral("1")).trimmed() == QLatin1String("1")) {
        const TargetSpec spec = TargetSpec::parse(ability.param(QStringLiteral("ValidTgts")));
        const QString pick = ability.param(QStringLiteral("Choices"));
        static const QRegularExpression theirs(
            QStringLiteral("^\\s*[A-Za-z]+\\.ControlledBy (This)?TargetedPlayer\\s*$"));
        picksForTarget =
            spec.players != TargetSpec::None && !spec.hasCards && spec.isSupported() && theirs.match(pick).hasMatch();
    }
    if (targeted && !picksForTarget) {
        const TargetSpec spec = TargetSpec::parse(ability.param(QStringLiteral("ValidTgts")));
        // A player-counter kind goes on the targeted player; a card kind or a card-or-player target stays manual.
        // `EachExistingCounter$ True` with a permanent-or-player target gives the targeted player
        // one more of each player counter kind they hold (the handler reads the player's own counters).
        const bool existingOnEither =
            eachExisting && spec.hasCards && spec.isSupported() && spec.players != TargetSpec::None &&
            ability.param(QStringLiteral("CounterType")).trimmed() == QLatin1String("ExistingCounter");
        const bool pickOnEither = existingPick && spec.isSupported();
        if (spec.players != TargetSpec::None && !existingOnEither && !pickOnEither &&
            !(onPlayers && !spec.hasCards && spec.isSupported())) {
            reasons.append(QStringLiteral("valid:Player"));
        }
    }
    const bool choices = ability.has(QStringLiteral("Choices"));
    if (choices) {
        // Defined$ ChosenCard is the set the pick chose (Haphazard Bombardment), not a second subject.
        // A chosen-player Defined$ only names who places the counters (script_support.cpp judges that an earlier link
        // chose the player), so it is not a second subject either.
        const bool namesChosenPlayer =
            ability.param(QStringLiteral("Defined")).trimmed() == QLatin1String("ChosenPlayer");
        if ((targeted && !picksForTarget) ||
            (ability.has(QStringLiteral("Defined")) &&
             ability.param(QStringLiteral("Defined")).trimmed() != QLatin1String("ChosenCard") && !namesChosenPlayer)) {
            reasons.append(QStringLiteral("param:PutCounter.Choices-with-subject"));
        }
        for (const QString &part : ValidSelector::parse(ability.param(QStringLiteral("Choices"))).unsupported) {
            reasons.append(QStringLiteral("valid:") + part);
        }
    }
    // The multi-pick form of Choices$. The pick and the counters are amounts the server works out when
    // the link resolves; DividedAsYouChoose$ splits the total among the picked permanents.
    const bool divided = ability.has(QStringLiteral("DividedAsYouChoose"));
    const bool upTo = ability.has(QStringLiteral("UpTo"));
    const auto amountReadable = [&](const QString &key) {
        const QString value = ability.param(key).trimmed();
        bool ok = false;
        value.toInt(&ok);
        return ok || (svars && CountExpr::parseAmount(value, *svars).isSupported());
    };
    for (const QString &key :
         {QStringLiteral("ChoiceAmount"), QStringLiteral("MinChoiceAmount"), QStringLiteral("DividedAsYouChoose")}) {
        if (ability.has(key) && !amountReadable(key)) {
            reasons.append(QStringLiteral("expr:PutCounter.%1").arg(key));
        }
    }
    bool minOk = false;
    bool amountOk = false;
    const int minChoice = ability.param(QStringLiteral("MinChoiceAmount")).trimmed().toInt(&minOk);
    const int choiceAmount = ability.param(QStringLiteral("ChoiceAmount")).trimmed().toInt(&amountOk);
    if (minOk && minChoice < 0) {
        reasons.append(QStringLiteral("param:PutCounter.MinChoiceAmount"));
    }
    if (amountOk && choiceAmount < 0) {
        reasons.append(QStringLiteral("param:PutCounter.ChoiceAmount"));
    }
    if (minOk && amountOk && minChoice > choiceAmount) {
        reasons.append(QStringLiteral("param:PutCounter.MinChoiceAmount"));
    }
    if ((divided || ability.has(QStringLiteral("ChoiceAmount")) || ability.has(QStringLiteral("MinChoiceAmount")) ||
         ability.has(QStringLiteral("ChoiceOptional"))) &&
        !choices) {
        reasons.append(QStringLiteral("param:PutCounter.ChoiceAmount"));
    }
    if (ability.has(QStringLiteral("DividedUpTo")) &&
        (ability.param(QStringLiteral("DividedUpTo")).trimmed() != QLatin1String("True") || !divided || choices ||
         !targeted || ability.param(QStringLiteral("CounterType")).contains(QLatin1Char(',')))) {
        // The "up to" split is read on a targeted divided put of one kind (the caster picks each target's share).
        reasons.append(QStringLiteral("param:PutCounter.DividedUpTo"));
    }
    if (divided && choices && ability.param(QStringLiteral("CounterType")).contains(QLatin1Char(','))) {
        // The split names one kind; a list would need a share for each kind.
        reasons.append(QStringLiteral("param:PutCounter.DividedAsYouChoose"));
    }
    if (ability.has(QStringLiteral("ChoiceOptional")) &&
        (ability.param(QStringLiteral("ChoiceOptional")).trimmed() != QLatin1String("True") || !choices)) {
        reasons.append(QStringLiteral("param:PutCounter.ChoiceOptional"));
    }
    if (upTo && (ability.param(QStringLiteral("UpTo")).trimmed() != QLatin1String("True") || choices)) {
        // One subject asks "how many"; a pick already chose the subjects.
        reasons.append(QStringLiteral("param:PutCounter.UpTo"));
    }
    if (ability.has(QStringLiteral("MaxFromEffect"))) {
        bool ok = false;
        const int most = ability.param(QStringLiteral("MaxFromEffect")).trimmed().toInt(&ok);
        if (!upTo || !ok || most < 1) {
            reasons.append(QStringLiteral("param:PutCounter.MaxFromEffect"));
        }
    }
    return reasons;
}

/// RemoveCounterAll: removes counters from every battlefield permanent matching ValidCards$. Either one fixed kind
/// (`CounterType$ K`) with `AllCounters$ True` or an integer `CounterNum$`, or every kind (`AllCounterTypes$ True`).
/// Nothing is targeted; ValidZone$ other than Exile, Defined$ and the remember params keep the link manual.
QStringList checkRemoveCounterAll(const ScriptAbility &ability, bool playerChosen)
{
    static const QSet<QString> allowed = {"ValidCards",  "CounterType",     "CounterNum",
                                          "AllCounters", "AllCounterTypes", "ValidZone"};
    QStringList reasons = checkLinkParams(ability, allowed, playerChosen);
    // The server scans the battlefield, or exile for `ValidZone$ Exile` (suspended cards).
    if (ability.has(QStringLiteral("ValidZone")) &&
        ability.param(QStringLiteral("ValidZone")).trimmed() != QLatin1String("Exile")) {
        reasons.append(QStringLiteral("param:RemoveCounterAll.ValidZone"));
    }
    if (!ability.has(QStringLiteral("ValidCards"))) {
        reasons.append(QStringLiteral("valid:RemoveCounterAll.nothing-valid"));
    } else {
        for (const QString &part : ValidSelector::parse(ability.param(QStringLiteral("ValidCards"))).unsupported) {
            reasons.append(QStringLiteral("valid:") + part);
        }
    }
    const auto isTrue = [&](const QString &key) { return ability.param(key).trimmed() == QLatin1String("True"); };
    const bool allKinds = isTrue(QStringLiteral("AllCounterTypes"));
    const bool allOfKind = isTrue(QStringLiteral("AllCounters"));
    for (const QString &key : {QStringLiteral("AllCounterTypes"), QStringLiteral("AllCounters")}) {
        if (ability.has(key) && !isTrue(key)) {
            reasons.append(QStringLiteral("param:RemoveCounterAll.%1").arg(key));
        }
    }
    if (ability.has(QStringLiteral("ValidTgts"))) {
        reasons.append(QStringLiteral("targets:RemoveCounterAll"));
    }
    if (allKinds) {
        if (ability.has(QStringLiteral("CounterType")) || ability.has(QStringLiteral("CounterNum")) || allOfKind) {
            reasons.append(QStringLiteral("param:RemoveCounterAll.AllCounterTypes"));
        }
        return reasons;
    }
    const QString kind = ability.param(QStringLiteral("CounterType")).trimmed();
    if (kind.isEmpty() || kind.contains(QLatin1Char(',')) || kind == QLatin1String("Any") ||
        kind == QLatin1String("All") || kind == QLatin1String("ExistingCounter") ||
        kind == QLatin1String("ChosenFromList") || kind == QLatin1String("EachFromSource") ||
        kind == QLatin1String("EachNotOn") || !playerCounterName(kind).isEmpty()) {
        reasons.append(QStringLiteral("counter:RemoveCounterAll.type"));
    }
    bool ok = false;
    const int number = ability.param(QStringLiteral("CounterNum")).trimmed().toInt(&ok);
    // CounterNum$ defaults to one (Forge: RemoveCounterAll with no amount takes one of the kind), so only the
    // contradictory AllCounters$ True with an explicit amount, or an unreadable amount, is refused.
    const bool amountOk = !ability.has(QStringLiteral("CounterNum")) || (ok && number >= 1);
    if ((allOfKind && ability.has(QStringLiteral("CounterNum"))) || (!allOfKind && !amountOk)) {
        reasons.append(QStringLiteral("param:RemoveCounterAll.CounterNum"));
    }
    return reasons;
}

} // namespace

namespace
{
/// The trigger values PutCounter reads.
void putCounterInContext(const CheckContext &context, CheckResult &out)
{
    const ScriptAbility &ability = context.ability;
    const TriggerScope triggerScope = context.trigger();
    // The triggering card, and its last-known counters, exist only where the event hands them
    // over.
    if (ability.param(QStringLiteral("EachFromSource")).trimmed().startsWith(QLatin1String("TriggeredCard")) &&
        !(triggerScope.hasTriggeredNewCard && triggerScope.hasTriggeredCardFacts)) {
        out.raise(QStringLiteral("param:PutCounter.EachFromSource"));
    }
    // The counters the event put on exist only in a counter trigger's chain.
    if (ability.has(QStringLiteral("TriggeredCounterMap")) && !triggerScope.hasCounterMap) {
        out.raise(QStringLiteral("param:PutCounter.TriggeredCounterMap"));
    }
}
bool isExtendedPutCounter(const ScriptAbility &ability)
{
    return ability.has(QStringLiteral("Adapt")) || ability.has(QStringLiteral("Monstrosity")) ||
           ability.has(QStringLiteral("Bolster")) || ability.has(QStringLiteral("Choices")) ||
           ability.has(QStringLiteral("CounterTypes")) || ability.has(QStringLiteral("EachFromSource")) ||
           ability.has(QStringLiteral("RememberCards")) || ability.has(QStringLiteral("RememberPut")) ||
           ability.has(QStringLiteral("RememberAmount")) || ability.has(QStringLiteral("RememberCostMana")) ||
           ability.has(QStringLiteral("UpTo")) || ability.has(QStringLiteral("MaxFromEffect")) ||
           isListOfKinds(ability) || ability.has(QStringLiteral("EachExistingCounter")) ||
           ability.has(QStringLiteral("CounterNumPerDefined")) || ability.has(QStringLiteral("UniqueType")) ||
           ability.has(QStringLiteral("RandomType")) || ability.has(QStringLiteral("TriggeredCounterMap")) ||
           targetsPlayerForCounters(ability) || picksExistingKind(ability);
}

void checkPutCounter(const CheckContext &context, CheckResult &out)
{
    if (!isExtendedPutCounter(context.ability)) {
        // Generic PutCounter branch: named counters on cards (Server_Card::counterIdForType); player counters are
        // handled by the extended branch. ValidCards$ is only accepted when it repeats the default subject.
        // Choices$ with Chooser$: the named player picks the permanent (Choices$ alone: the caster).
        static const QSet<QString> genericParams = {
            "CounterType", "CounterNum", "Defined", "ValidCards", "ValidTgts", "TargetMin", "TargetMax",
            "DividedAsYouChoose", "DividedUpTo", "Subtract", "Choices", "Chooser",
            // RemovePhase$ End of Turn: judged in checkParams (an end-step duty takes the counters off again).
            "RemovePhase",
            // TriggeredCounterMap$ True: the kind and number of counters a CounterAddedOnce event saw.
            "TriggeredCounterMap"};
        checkGenericLink(context, genericParams, out);
        return;
    }
    // Extended PutCounter branch: Adapt, Monstrosity, Bolster, Choices, CounterTypes, EachFromSource, etc.
    out.refuse(checkCounterDefined(context.ability, context.playerChosen, context.svars));
    if (context.scope) {
        putCounterInContext(context, out);
    }
}
} // namespace

void registerCounterDefinedChecks(EffectRegistry &registry)
{
    EffectCheck removeAll;
    removeAll.check = listCheck(checkRemoveCounterAll);
    registry.add(QStringLiteral("RemoveCounterAll"), removeAll);

    EffectCheck check;
    check.check = checkPutCounter;
    registry.add(QStringLiteral("PutCounter"), check);
}

} // namespace rules
