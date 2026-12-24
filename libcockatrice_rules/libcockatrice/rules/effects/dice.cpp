// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// RollDice and FlipCoin: the support side. The resolve side is game/effects/dice_handler.cpp in the network library.

#include "../count_expr.h"
#include "../dice_spec.h"
#include "../effect_registry.h"
#include "../target_spec.h"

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

/// `Targeted$CardManaCost` (and Power / Toughness): a plain sum over the cards the chain targeted, the one target count
/// the server's roll reads. Keep in step with the RollDice branch of server_card_effects.cpp.
bool isTargetedCardSum(const QString &text)
{
    static const QSet<QString> sums = {"Targeted$CardManaCost", "Targeted$CardManaCostLKI", "Targeted$CardPower",
                                       "Targeted$CardToughness"};
    return sums.contains(text.trimmed());
}

} // namespace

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
        static const QSet<QString> dice = {
            "Sides",       "ResultSubAbilities", "Defined",          "Amount",         "Modifier",
            rolledParam(), rolledDiceParam(),    rolledStoreParam(), "ResultSVar",     "ChosenSVar",
            "OtherSVar",   "EvenOddResults",     "DifferentResults", "IgnoreLower",    "MaxRollsResults",
            "NoteDoubles", "SubsForEach",        "UseHighestRoll",   rolledKeptParam()};
        static const QSet<QString> coin = {"WinSubAbility",   "LoseSubAbility", "HeadsSubAbility", "TailsSubAbility",
                                           "NoCall",          "Defined",        "Amount",          "FlipUntilYouLose",
                                           "ValidTgts",       "TgtPrompt",      rolledParam(),     rolledDiceParam(),
                                           rolledStoreParam()};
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
        const TargetSpec target = TargetSpec::parse(ability.param(QStringLiteral("ValidTgts")));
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
        return expr.isSupported() && !expr.usesTarget() && !expr.usesParentTarget();
    };
    // A Modifier$ may also name an SVar whose count reads the target the chain chose ("add that spell's mana value")
    // or is spelled with Forge's `/Negative` suffix ("subtract the cards in your hand"). Returns the count as inline
    // text the server evaluates when it rolls (reading the chain's target itself), or empty when it can't be read.
    const auto modifierCount = [&](const QString &text) -> QString {
        if (!svars || !svars->contains(text)) {
            return {};
        }
        QString body = svars->value(text).trimmed();
        bool negate = false;
        if (body.endsWith(QLatin1String("/Negative"))) {
            negate = true;
            body.chop(9);
        }
        if (body.startsWith(QLatin1String("SpellTargeted$"))) {
            body = QStringLiteral("Targeted$") + body.mid(14); // a targeted spell reads like a targeted card
        }
        if (body.isEmpty() || (body.contains(QLatin1Char('/')) && negate)) {
            return {}; // the order of chained operations isn't modelled
        }
        const QString inlineText = negate ? QStringLiteral("-") + body : body;
        const CountExpr expr = CountExpr::parseAmount(inlineText, *svars);
        if (!expr.isSupported() || expr.usesParentTarget()) {
            return {};
        }
        if (expr.usesTarget() && !isTargetedCardSum(body)) {
            return {}; // only the sum over the chain's targets is worked out by the server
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

void declareRollResults(CardFace &face)
{
    QList<ScriptAbility> links = face.abilities;
    for (const QString &value : std::as_const(face.svars)) {
        links.append(ScriptAbility::parse(value));
    }
    for (const ScriptAbility &link : std::as_const(links)) {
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

} // namespace

void registerDiceChecks(EffectRegistry &registry)
{
    EffectCheck check;
    check.check = checkDice;
    check.checkWithSvars = checkDiceWithSvars;
    registry.add(QStringLiteral("RollDice"), check);
    registry.add(QStringLiteral("FlipCoin"), check);
}

} // namespace rules
