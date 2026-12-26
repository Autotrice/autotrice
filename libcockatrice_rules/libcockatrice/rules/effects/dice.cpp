// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// RollDice and FlipCoin: the support side. The resolve side is game/effects/dice_handler.cpp in the network library.

#include "../cost.h"
#include "../count_expr.h"
#include "../dice_spec.h"
#include "../effect_registry.h"
#include "../target_spec.h"

#include <QRegularExpression>
#include <QSet>

namespace rules
{

namespace
{

bool parseInt(const QString &text, int &value)
{
    bool ok = false;
    value = text.trimmed().toInt(&ok);
    return ok;
}

/// The server rolls before any later link runs, so a count that reads the cards an earlier link remembered (Danse
/// Macabre's `RememberedLKI$...`) has nothing to read yet: those stay manual.
bool readsRemembered(const QString &text, const QMap<QString, QString> &svars)
{
    const QString body = svars.contains(text) ? svars.value(text) : text;
    return body.contains(QLatin1String("Remembered"));
}

} // namespace

static bool branchesRead(const DiceSpec &spec, const QMap<QString, QString> &svars, const QString &name);

DiceSpec DiceSpec::parse(const ScriptAbility &ability, const QMap<QString, QString> *svars)
{
    DiceSpec spec;
    spec.isCoin = ability.api == QLatin1String("FlipCoin");
    const QString api = ability.api;
    auto veto = [&](const QString &key) { spec.reasons.append(QStringLiteral("param:%1.%2").arg(api, key)); };
    for (const auto &[key, value] : ability.params) {
        Q_UNUSED(value);
        static const QSet<QString> shared = {"SubAbility",   "Cost",        "SpellDescription", "StackDescription",
                                             "AILogic",      "PrecostDesc", "Planeswalker",     "Ultimate",
                                             "InstantSpeed", "LockInText"};
        static const QSet<QString> dice = {"Sides",
                                           "ResultSubAbilities",
                                           "Defined",
                                           "Amount",
                                           "Modifier",
                                           rolledParam(),
                                           rolledDiceParam(),
                                           rolledStoreParam(),
                                           "ResultSVar",
                                           "ChosenSVar",
                                           "OtherSVar",
                                           "EvenOddResults",
                                           "DifferentResults",
                                           "IgnoreLower",
                                           "MaxRollsResults",
                                           "NoteDoubles",
                                           "SubsForEach",
                                           "UseHighestRoll",
                                           "StoreResults",
                                           "RerollResults",
                                           rolledRerollParam(),
                                           rolledHostParam(),
                                           rolledKeptParam(),
                                           rolledHighestParam(),
                                           rolledBasePtParam()};
        static const QSet<QString> coin = {
            "WinSubAbility", "LoseSubAbility",  "HeadsSubAbility",  "TailsSubAbility",    "NoCall",
            "Defined",       "Amount",          "FlipUntilYouLose", "ValidTgts",          "TgtPrompt",
            rolledParam(),   rolledDiceParam(), rolledStoreParam(), "SaveNumFlipsToSVar", "RememberNumber",
            "ForEachPlayer"};
        if (shared.contains(key) || (spec.isCoin ? coin : dice).contains(key)) {
            continue;
        }
        // PER-API routing: a coin's target (read by its win/lose branches) is picked in the zones the shared reader
        // routes for FlipCoin; anything else stays manual.
        if (spec.isCoin && key == QLatin1String("TgtZone") && targetZonesSupported(ability)) {
            continue;
        }
        // Everything else (Flipper, ValidTgts, Remember*, ...) is manual.
        veto(key);
    }
    if (spec.isCoin && ability.has(QStringLiteral("ValidTgts"))) {
        // L6a: the flip's own target, read by the win/lose sub-abilities (Defined$ Targeted). A target the server
        // can't evaluate stays manual.
        // COMBAT-REFS: the arrow is checked with the same legality test as any target, which fills the combat
        // relations ("creature blocking equipped creature").
        const TargetSpec target = TargetSpec::parse(ability.param(QStringLiteral("ValidTgts")), false, true);
        if (!target.isSupported()) {
            veto(QStringLiteral("ValidTgts"));
        }
    }
    if (ability.has(QStringLiteral("Defined")) &&
        ability.param(QStringLiteral("Defined")).trimmed() != QLatin1String("You")) {
        veto(QStringLiteral("Defined"));
    }
    // An amount that is not a literal (`X`, `Count$...`) is counted by the server when it rolls or flips: only when
    // the caller gave the face's SVars and the count is one the server reads, and never a count of the target.
    const auto computable = [&](const QString &text) {
        if (!svars || text.isEmpty()) {
            return false;
        }
        const CountExpr expr = CountExpr::parseAmount(text, *svars);
        return expr.isSupported() && !expr.usesTarget() && !expr.usesParentTarget() && !readsRemembered(text, *svars);
    };
    // A Modifier$ may also be spelled with Forge's `/Negative` suffix ("subtract the cards in your hand"). Returns the
    // count as inline text the server evaluates when it rolls, or empty when it can't be read. A count of the chain's
    // target stays manual: the roll happens before the spell's targets are checked (CR 608.2b).
    const auto modifierCount = [&](const QString &text) -> QString {
        if (!svars || !svars->contains(text)) {
            return {};
        }
        QString body = svars->value(text).trimmed();
        if (!body.endsWith(QLatin1String("/Negative"))) {
            return {};
        }
        body.chop(9);
        if (body.isEmpty() || body.contains(QLatin1Char('/'))) {
            return {}; // the order of chained operations isn't modelled
        }
        const QString inlineText = QStringLiteral("-") + body;
        const CountExpr expr = CountExpr::parseAmount(inlineText, *svars);
        if (!expr.isSupported() || expr.usesTarget() || expr.usesParentTarget() || readsRemembered(body, *svars)) {
            return {};
        }
        return inlineText;
    };
    if (ability.has(QStringLiteral("Amount"))) {
        // A literal count (1..20) of dice or coin flips is automated; so is a dice count the server can work out.
        int amount = 1;
        const QString text = ability.param(QStringLiteral("Amount")).trimmed();
        if (parseInt(text, amount)) {
            if (amount < 1 || amount > 20) {
                veto(QStringLiteral("Amount"));
            } else {
                spec.amount = amount;
            }
        } else if (computable(text)) {
            spec.amountText = text;
        } else {
            veto(QStringLiteral("Amount"));
        }
    }
    if (spec.isCoin) {
        spec.sides = 2;
        if (ability.has(QStringLiteral("FlipUntilYouLose"))) {
            const QString flag = ability.param(QStringLiteral("FlipUntilYouLose")).trimmed();
            if (flag == QLatin1String("True") && !ability.has(QStringLiteral("Amount"))) {
                spec.untilLose = true;
            } else if (flag != QLatin1String("False")) {
                veto(QStringLiteral("FlipUntilYouLose")); // not with a fixed Amount$ either
            }
        }
        const bool noCall = ability.param(QStringLiteral("NoCall")).trimmed() == QLatin1String("True");
        const bool hasWinLose =
            ability.has(QStringLiteral("WinSubAbility")) || ability.has(QStringLiteral("LoseSubAbility"));
        const bool hasHeadsTails =
            ability.has(QStringLiteral("HeadsSubAbility")) || ability.has(QStringLiteral("TailsSubAbility"));
        if (ability.has(QStringLiteral("NoCall")) && !noCall) {
            veto(QStringLiteral("NoCall"));
        }
        if (hasWinLose && hasHeadsTails) {
            veto(QStringLiteral("HeadsSubAbility"));
        }
        if (hasHeadsTails && !noCall) {
            veto(QStringLiteral("HeadsSubAbility")); // heads and tails branches without NoCall depend on a call
        }
        const QString first = hasHeadsTails ? QStringLiteral("HeadsSubAbility") : QStringLiteral("WinSubAbility");
        const QString second = hasHeadsTails ? QStringLiteral("TailsSubAbility") : QStringLiteral("LoseSubAbility");
        if (ability.has(first)) {
            spec.ranges.append({1, 1, ability.param(first).trimmed()});
        }
        if (ability.has(second)) {
            spec.ranges.append({2, 2, ability.param(second).trimmed()});
        }
        if (svars && hasHeadsTails && noCall && !spec.untilLose && ability.has(QStringLiteral("Amount"))) {
            // COIN-COUNT-X: a branch that reads the count by name runs once with the count bound (Forge's
            // FlipCoinEffect). A branch that never reads it keeps running once per flip (Urza's Academy Headmaster).
            QString name = QStringLiteral("X");
            if (ability.has(QStringLiteral("SaveNumFlipsToSVar"))) {
                name = ability.param(QStringLiteral("SaveNumFlipsToSVar")).trimmed();
            }
            static const QRegularExpression nameRe(QStringLiteral("^[A-Za-z_][A-Za-z0-9_]*$"));
            if (!nameRe.match(name).hasMatch()) {
                veto(QStringLiteral("SaveNumFlipsToSVar"));
            } else if (!svars->contains(name) && branchesRead(spec, *svars, name)) {
                spec.headsCountOnce = true;
                spec.countSVar = name;
            }
        }
        if (svars && !hasHeadsTails && hasWinLose && !spec.untilLose && ability.has(QStringLiteral("Amount")) &&
            !svars->contains(QStringLiteral("Wins")) && !svars->contains(QStringLiteral("Losses"))) {
            // COIN-WINS: a Win/Lose branch that reads `Wins` / `Losses` runs once after every flip with the count of
            // flips won / lost (each branch only above zero). Every branch that exists must read its own count,
            // otherwise the branches keep running once per flip.
            bool allRead = true;
            for (const DiceSpec::Range &range : std::as_const(spec.ranges)) {
                DiceSpec one;
                one.ranges.append(range);
                allRead = allRead &&
                          branchesRead(one, *svars, range.low == 1 ? QStringLiteral("Wins") : QStringLiteral("Losses"));
            }
            if (allRead && !spec.ranges.isEmpty()) {
                spec.headsCountOnce = true;
                spec.countSVar = QStringLiteral("Wins");
                spec.loseCountSVar = QStringLiteral("Losses");
            }
        }
        if (ability.has(QStringLiteral("ForEachPlayer"))) {
            // FOREACH-OPPONENT: one flip per opponent, the branches run once after every flip. Only the plain
            // Win/Lose shape is read: the Win branch reads `Wins`, the Lose branch the opponents who lost
            // (`Remembered`) or `Losses`; anything else keeps the per-flip meaning unknown.
            bool ok = ability.param(QStringLiteral("ForEachPlayer")).trimmed() == QLatin1String("Opponent") &&
                      !hasHeadsTails && hasWinLose && !ability.has(QStringLiteral("Amount")) && !spec.untilLose &&
                      !ability.has(QStringLiteral("RememberNumber")) && !ability.has(QStringLiteral("ValidTgts"));
            if (ok && svars) {
                // A real SVar of that name is a clash; the support check's own declared roll result is not.
                const auto clashes = [&](const QString &name) {
                    return svars->contains(name) && !svars->contains(rollResultKey(name));
                };
                ok = !clashes(QStringLiteral("Wins")) && !clashes(QStringLiteral("Losses"));
                for (const DiceSpec::Range &range : std::as_const(spec.ranges)) {
                    DiceSpec one;
                    one.ranges.append(range);
                    if (range.low == 1) {
                        ok = ok && branchesRead(one, *svars, QStringLiteral("Wins")) &&
                             !branchesRead(one, *svars, QStringLiteral("Remembered"));
                    } else {
                        spec.loseRemembers = branchesRead(one, *svars, QStringLiteral("Remembered"));
                        ok = ok && (spec.loseRemembers || branchesRead(one, *svars, QStringLiteral("Losses")));
                    }
                }
            } // without SVars (the chain check) only the shape is judged; the check with them reads the branches
            if (ok) {
                spec.forEachOpponent = true;
                spec.headsCountOnce = svars != nullptr;
                spec.countSVar = QStringLiteral("Wins");
                spec.loseCountSVar = QStringLiteral("Losses");
            } else {
                veto(QStringLiteral("ForEachPlayer"));
            }
        }
        if (ability.has(QStringLiteral("RememberNumber"))) {
            // `RememberNumber$ Wins` also fills the remembered number, which no link here reads; one that does
            // (Yusri's `Count$RememberedNumber`) stays manual.
            bool read = false;
            if (svars) {
                for (const QString &value : std::as_const(*svars)) {
                    read = read || value.contains(QLatin1String("RememberedNumber"));
                }
            }
            if (!svars || read || ability.param(QStringLiteral("RememberNumber")).trimmed() != QLatin1String("Wins")) {
                veto(QStringLiteral("RememberNumber"));
            }
        }
        if (svars && spec.untilLose && !hasHeadsTails && ability.has(QStringLiteral("WinSubAbility")) &&
            !ability.has(QStringLiteral("LoseSubAbility")) && !svars->contains(QStringLiteral("Wins")) &&
            branchesRead(spec, *svars, QStringLiteral("Wins"))) {
            spec.winsOnce = true;
            spec.countSVar = QStringLiteral("Wins");
        }
        return spec;
    }
    if (ability.has(QStringLiteral("ResultSVar"))) {
        spec.resultSVar = ability.param(QStringLiteral("ResultSVar")).trimmed();
        if (spec.resultSVar.isEmpty()) {
            veto(QStringLiteral("ResultSVar"));
        }
    }
    if (ability.has(QStringLiteral("Modifier"))) {
        const QString text = ability.param(QStringLiteral("Modifier")).trimmed();
        if (parseInt(text, spec.modifier)) {
            if (spec.modifier < -1000 || spec.modifier > 1000) {
                veto(QStringLiteral("Modifier"));
                spec.modifier = 0;
            }
        } else if (computable(text)) {
            spec.modifierText = text;
        } else if (const QString inlineText = modifierCount(text); !inlineText.isEmpty()) {
            spec.modifierText = inlineText;
        } else {
            veto(QStringLiteral("Modifier"));
            spec.modifier = 0;
        }
    }
    if (ability.has(QStringLiteral("ChosenSVar")) || ability.has(QStringLiteral("OtherSVar"))) {
        // "Roll two dice and choose one result": X is the die kept, Y what the others add up to.
        spec.chosenSVar = ability.param(QStringLiteral("ChosenSVar")).trimmed();
        spec.otherSVar = ability.param(QStringLiteral("OtherSVar")).trimmed();
        if (spec.chosenSVar.isEmpty() || spec.amount < 2 || !spec.amountText.isEmpty() ||
            spec.chosenSVar == spec.otherSVar || ability.has(QStringLiteral("ResultSubAbilities")) ||
            ability.has(QStringLiteral("EvenOddResults"))) {
            veto(ability.has(QStringLiteral("ChosenSVar")) ? QStringLiteral("ChosenSVar")
                                                           : QStringLiteral("OtherSVar"));
            spec.chosenSVar.clear();
            spec.otherSVar.clear();
        }
    }
    if (ability.has(QStringLiteral("EvenOddResults"))) {
        const QString flag = ability.param(QStringLiteral("EvenOddResults")).trimmed();
        if (flag == QLatin1String("True")) {
            spec.evenOdd = true;
        } else if (flag != QLatin1String("False")) {
            veto(QStringLiteral("EvenOddResults"));
        }
    }
    // The result counts a roll can store for the links after it (see the name helpers in dice_spec.h).
    const auto flagOf = [&](const QString &key, bool &on) {
        if (!ability.has(key)) {
            return;
        }
        const QString flag = ability.param(key).trimmed();
        if (flag == QLatin1String("True")) {
            on = true;
        } else if (flag != QLatin1String("False")) {
            veto(key);
        }
    };
    flagOf(QStringLiteral("DifferentResults"), spec.different);
    flagOf(QStringLiteral("MaxRollsResults"), spec.maxRolls);
    flagOf(QStringLiteral("NoteDoubles"), spec.noteDoubles);
    flagOf(QStringLiteral("SubsForEach"), spec.subsForEach);
    flagOf(QStringLiteral("UseHighestRoll"), spec.useHighestRoll);
    flagOf(QStringLiteral("StoreResults"), spec.storeResults);
    flagOf(QStringLiteral("RerollResults"), spec.rerollResults);
    if (spec.rerollResults && (spec.storeResults || ability.has(QStringLiteral("Amount")) ||
                               ability.has(QStringLiteral("ResultSubAbilities")) || spec.subsForEach ||
                               spec.useHighestRoll || ability.has(QStringLiteral("ChosenSVar")) ||
                               ability.has(QStringLiteral("ResultSVar")) || ability.has(QStringLiteral("Modifier")) ||
                               ability.has(QStringLiteral("IgnoreLower")))) {
        // A reroll only replaces stored dice: it has no dice of its own to count, sum or branch on.
        veto(QStringLiteral("RerollResults"));
        spec.rerollResults = false;
    }
    if (spec.subsForEach && spec.useHighestRoll) {
        // One runs a branch per die, the other picks one die's result: they can't both pick a branch.
        veto(QStringLiteral("SubsForEach"));
        spec.subsForEach = false;
        spec.useHighestRoll = false;
    }
    if (ability.has(QStringLiteral("IgnoreLower"))) {
        // "Roll two d20 and ignore the lower roll": the N lowest dice don't count (they are still rolled and shown).
        if (!parseInt(ability.param(QStringLiteral("IgnoreLower")), spec.ignoreLower) || spec.ignoreLower < 1 ||
            spec.ignoreLower > 19) {
            veto(QStringLiteral("IgnoreLower"));
            spec.ignoreLower = 0;
        }
    }
    if (ability.has(QStringLiteral("Sides"))) {
        if (!parseInt(ability.param(QStringLiteral("Sides")), spec.sides) || spec.sides < 2 || spec.sides > 1000) {
            veto(QStringLiteral("Sides"));
            spec.sides = 6;
        }
    }
    const QString results = ability.param(QStringLiteral("ResultSubAbilities")).trimmed();
    for (const QString &part : results.split(',', Qt::SkipEmptyParts)) {
        const int colon = part.indexOf(':');
        const QString range = part.left(colon).trimmed();
        const QString name = part.mid(colon + 1).trimmed();
        if (colon < 0 || name.isEmpty()) {
            veto(QStringLiteral("ResultSubAbilities"));
            continue;
        }
        if (range == QLatin1String("Else")) {
            spec.elseName = name;
            continue;
        }
        const int dash = range.indexOf('-', 1);
        int low = 0;
        int high = 0;
        const bool ok = dash < 0 ? (parseInt(range, low) && (high = low, true))
                                 : (parseInt(range.left(dash), low) && parseInt(range.mid(dash + 1), high));
        if (!ok || low > high || low < 1) {
            veto(QStringLiteral("ResultSubAbilities"));
            continue;
        }
        spec.ranges.append({low, high, name});
    }
    return spec;
}

/// Whether a branch of @p spec (or a sub-ability it chains to) names @p name as a value.
static bool branchesRead(const DiceSpec &spec, const QMap<QString, QString> &svars, const QString &name)
{
    const QRegularExpression word(
        QStringLiteral("(^|[^A-Za-z0-9_])%1([^A-Za-z0-9_]|$)").arg(QRegularExpression::escape(name)));
    for (const DiceSpec::Range &range : spec.ranges) {
        QString current = range.name;
        QSet<QString> seen;
        while (!current.isEmpty() && !seen.contains(current) && svars.contains(current)) {
            seen.insert(current);
            const ScriptAbility link = ScriptAbility::parse(svars.value(current));
            QString next;
            for (const auto &[key, value] : link.params) {
                if (key == QLatin1String("SubAbility")) {
                    next = value.trimmed();
                } else if (word.match(value).hasMatch() ||
                           (svars.contains(value.trimmed()) && word.match(svars.value(value.trimmed())).hasMatch())) {
                    return true;
                }
            }
            current = next;
        }
    }
    return false;
}

EtbRollPt EtbRollPt::parse(const CardFace &face)
{
    EtbRollPt out;
    for (const QString &keyword : face.keywords) {
        const QStringList parts = keyword.split(QLatin1Char(':'));
        if (parts.value(0).trimmed() != QLatin1String("ETBReplacement")) {
            continue;
        }
        const auto link = [&](const QString &name) { return ScriptAbility::parse(face.svars.value(name.trimmed())); };
        const ScriptAbility first = link(parts.value(2));
        if (first.api != QLatin1String("RollDice")) {
            continue;
        }
        out.present = true;
        if (parts.size() != 3 || parts.value(1).trimmed() != QLatin1String("Other")) {
            return out;
        }
        const auto plainRoll = [](const ScriptAbility &roll, QString &result, QString &next) {
            const DiceSpec dice = DiceSpec::parse(roll);
            if (roll.api != QLatin1String("RollDice") || !dice.reasons.isEmpty() || dice.sides != 6 ||
                dice.amount != 1 || dice.modifier != 0 || dice.resultSVar.isEmpty() || !dice.ranges.isEmpty() ||
                !dice.elseName.isEmpty() || roll.has(QStringLiteral("Defined")) ||
                roll.has(QStringLiteral("ResultSubAbilities")) || roll.has(QStringLiteral("StackDescription")) ||
                roll.has(QStringLiteral("UseHighestRoll")) || roll.has(QStringLiteral("ChosenSVar"))) {
                return false;
            }
            result = dice.resultSVar;
            next = roll.param(QStringLiteral("SubAbility")).trimmed();
            return !next.isEmpty();
        };
        QString power;
        QString toughness;
        QString next;
        QString animateName;
        if (!plainRoll(first, power, next)) {
            return out;
        }
        const ScriptAbility second = link(next);
        if (!plainRoll(second, toughness, animateName) || power == toughness) {
            return out;
        }
        const ScriptAbility animate = link(animateName);
        if (animate.api != QLatin1String("Animate") || animate.param(QStringLiteral("Defined")).trimmed() != "Self" ||
            animate.param(QStringLiteral("Power")).trimmed() != power ||
            animate.param(QStringLiteral("Toughness")).trimmed() != toughness ||
            animate.param(QStringLiteral("Duration")).trimmed() != QLatin1String("Permanent") ||
            animate.has(QStringLiteral("SubAbility")) || animate.has(QStringLiteral("Types")) ||
            animate.has(QStringLiteral("Keywords")) || animate.has(QStringLiteral("Colors")) ||
            animate.has(QStringLiteral("RemoveAllAbilities"))) {
            return out;
        }
        out.powerSvar = power;
        out.toughnessSvar = toughness;
        return out;
    }
    return out;
}

void declareRollResults(CardFace &face)
{
    // `Cost$ RollDice<1/SIDES/NAME>`: the paid cost stores the roll as NAME. A real SVar of that name wins (a clash is
    // left undeclared, so the amount that reads it stays manual).
    for (const ScriptAbility &ability : std::as_const(face.abilities)) {
        if (!ability.has(QStringLiteral("Cost"))) {
            continue;
        }
        for (const CostPart &part : Cost::parse(ability.param(QStringLiteral("Cost"))).parts) {
            if (part.isRollDice() && !face.svars.contains(part.description.trimmed())) {
                face.svars.insert(rollResultKey(part.description.trimmed()), part.description.trimmed());
            }
        }
    }
    QList<ScriptAbility> links = face.abilities;
    for (const QString &value : std::as_const(face.svars)) {
        links.append(ScriptAbility::parse(value));
    }
    for (const ScriptAbility &link : std::as_const(links)) {
        if (link.api == QLatin1String("FlipCoin")) {
            const DiceSpec coin = DiceSpec::parse(link, &face.svars);
            if (coin.headsCountOnce || coin.winsOnce) {
                face.svars.insert(rollResultKey(coin.countSVar), coin.countSVar);
                if (!coin.loseCountSVar.isEmpty()) {
                    face.svars.insert(rollResultKey(coin.loseCountSVar), coin.loseCountSVar);
                }
            }
            continue;
        }
        if (link.api != QLatin1String("RollDice")) {
            continue;
        }
        QStringList names = {link.param(QStringLiteral("ResultSVar")).trimmed(),
                             link.param(QStringLiteral("ChosenSVar")).trimmed(),
                             link.param(QStringLiteral("OtherSVar")).trimmed()};
        if (link.param(QStringLiteral("EvenOddResults")).trimmed() == QLatin1String("True")) {
            names << evenResultsName() << oddResultsName();
        }
        if (link.param(QStringLiteral("DifferentResults")).trimmed() == QLatin1String("True")) {
            names << differentResultsName();
        }
        if (link.param(QStringLiteral("MaxRollsResults")).trimmed() == QLatin1String("True")) {
            names << maxRollsName();
        }
        if (link.param(QStringLiteral("NoteDoubles")).trimmed() == QLatin1String("True")) {
            names << doublesName();
        }
        for (const QString &name : std::as_const(names)) {
            if (!name.isEmpty()) {
                face.svars.insert(rollResultKey(name), name);
            }
        }
    }
}

QMap<QString, QString> withRollResults(const QMap<QString, QString> &svars)
{
    QMap<QString, QString> result = svars;
    const QString prefix = rollResultKey(QString());
    for (auto it = svars.lowerBound(prefix); it != svars.cend() && it.key().startsWith(prefix); ++it) {
        if (!result.contains(it.value())) {
            result.insert(it.value(), QStringLiteral("Number$0"));
        }
    }
    return result;
}

QString DiceSpec::branchFor(int result) const
{
    for (const Range &r : ranges) {
        if (result >= r.low && result <= r.high) {
            return r.name;
        }
    }
    return elseName;
}

QStringList DiceSpec::branchNames() const
{
    QStringList names;
    for (const Range &r : ranges) {
        names.append(r.name);
    }
    if (!elseName.isEmpty()) {
        names.append(elseName);
    }
    return names;
}

namespace
{

QStringList checkDice(const ScriptAbility &ability, bool)
{
    return DiceSpec::parse(ability).reasons;
}

QStringList checkDiceWithSvars(const ScriptAbility &ability, bool, const QMap<QString, QString> *svars)
{
    return DiceSpec::parse(ability, svars).reasons;
}

/// RollPlanarDice is a logged no-op in Commander: only the shared ability keys (and SorcerySpeed) are read.
QStringList checkPlanarDice(const ScriptAbility &ability, bool)
{
    static const QSet<QString> allowed = {"SubAbility", "Cost",         "SpellDescription", "StackDescription",
                                          "AILogic",    "PrecostDesc",  "SorcerySpeed",     "InstantSpeed",
                                          "LockInText", "Planeswalker", "Ultimate"};
    QStringList reasons;
    for (const auto &[key, value] : ability.params) {
        Q_UNUSED(value);
        if (!allowed.contains(key)) {
            reasons.append(QStringLiteral("param:RollPlanarDice.%1").arg(key));
        }
    }
    return reasons;
}

/// Planeswalk and ChaosEnsues are logged no-ops (CR 901: no planar deck outside Planechase). Optional$ and
/// Defined$ are ignored; any other key stays manual.
QStringList checkPlanarNoop(const ScriptAbility &ability, bool)
{
    static const QSet<QString> allowed = {"SubAbility", "Cost",        "SpellDescription", "StackDescription",
                                          "AILogic",    "PrecostDesc", "SorcerySpeed",     "InstantSpeed",
                                          "LockInText", "Optional",    "Defined"};
    QStringList reasons;
    for (const auto &[key, value] : ability.params) {
        Q_UNUSED(value);
        if (!allowed.contains(key)) {
            reasons.append(QStringLiteral("param:%1.%2").arg(ability.api, key));
        }
    }
    return reasons;
}

/// BlankLine is a spacer in a spell's text (Path of the Animist): no effect, only its SubAbility chain runs.
/// The keys beyond the chain and text ones (Cost, AILogic, the speed keys) are accepted as inert, like
/// checkPlanarNoop does; BlankLine never reads them, so a Cost$ here would go unpaid (no Forge card has one).
QStringList checkBlankLine(const ScriptAbility &ability, bool)
{
    static const QSet<QString> allowed = {"SubAbility",       "Cost",         "SpellDescription",
                                          "StackDescription", "AILogic",      "PrecostDesc",
                                          "SorcerySpeed",     "InstantSpeed", "LockInText"};
    QStringList reasons;
    for (const auto &[key, value] : ability.params) {
        Q_UNUSED(value);
        if (!allowed.contains(key)) {
            reasons.append(QStringLiteral("param:BlankLine.%1").arg(key));
        }
    }
    return reasons;
}

} // namespace

void registerDiceChecks(EffectRegistry &registry)
{
    EffectCheck check;
    check.check = checkDice;
    check.checkWithSvars = checkDiceWithSvars;
    registry.add(QStringLiteral("RollDice"), check);
    registry.add(QStringLiteral("FlipCoin"), check);
    EffectCheck planar;
    planar.check = checkPlanarDice;
    registry.add(QStringLiteral("RollPlanarDice"), planar);
    EffectCheck noop;
    noop.check = checkPlanarNoop;
    registry.add(QStringLiteral("Planeswalk"), noop);
    registry.add(QStringLiteral("ChaosEnsues"), noop);
    EffectCheck blank;
    blank.check = checkBlankLine;
    registry.add(QStringLiteral("BlankLine"), blank);
}

} // namespace rules
