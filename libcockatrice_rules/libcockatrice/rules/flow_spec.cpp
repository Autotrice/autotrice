// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#include "flow_spec.h"

#include <QRegularExpression>

namespace rules
{

namespace
{
struct ApiEntry
{
    const char *name;
    FlowSpec::Kind kind;
};

const ApiEntry kApis[] = {
    {"DelayedTrigger", FlowSpec::Kind::DelayedTrigger}, {"ImmediateTrigger", FlowSpec::Kind::ImmediateTrigger},
    {"RepeatEach", FlowSpec::Kind::RepeatEach},         {"Branch", FlowSpec::Kind::Branch},
    {"GenericChoice", FlowSpec::Kind::GenericChoice},   {"FlipCoin", FlowSpec::Kind::FlipCoin},
    {"RollDice", FlowSpec::Kind::RollDice},
};

QString p(const ScriptAbility &a, const char *key)
{
    return a.param(QString::fromLatin1(key)).trimmed();
}

bool isTrue(const ScriptAbility &a, const char *key)
{
    return p(a, key).compare(QLatin1String("True"), Qt::CaseInsensitive) == 0;
}

FlowSpec::SubRef resolve(const CardFace &face, const QString &name, QStringList &reasons)
{
    FlowSpec::SubRef ref;
    ref.name = name.trimmed();
    if (ref.name.isEmpty()) {
        return ref;
    }
    const auto it = face.svars.constFind(ref.name);
    if (it == face.svars.constEnd()) {
        reasons << QStringLiteral("svar:missing:%1").arg(ref.name);
        return ref;
    }
    ref.resolved = true;
    ref.text = it.value();
    ref.ability = ScriptAbility::parse(ref.text);
    return ref;
}

/// A sub-ability that must itself be an ability line, not a count expression.
FlowSpec::SubRef resolveAbility(const CardFace &face, const QString &name, QStringList &reasons)
{
    FlowSpec::SubRef ref = resolve(face, name, reasons);
    if (ref.resolved && !ref.ability.isValid()) {
        reasons << QStringLiteral("svar:not-ability:%1").arg(ref.name);
    }
    return ref;
}

/// Reasons for parameters that change what runs and that this parser does not model.
void rejectParams(const ScriptAbility &a, const QStringList &keys, const QString &api, QStringList &reasons)
{
    for (const QString &key : keys) {
        if (a.has(key)) {
            reasons << QStringLiteral("param:%1.%2").arg(api, key);
        }
    }
}

bool parseRange(const QString &text, int &lo, int &hi)
{
    const qsizetype dash = text.indexOf(QLatin1Char('-'), 1);
    bool ok1 = false;
    bool ok2 = true;
    if (dash < 0) {
        lo = text.toInt(&ok1);
        hi = lo;
    } else {
        lo = text.left(dash).toInt(&ok1);
        hi = text.mid(dash + 1).toInt(&ok2);
    }
    return ok1 && ok2 && lo <= hi;
}

bool isPositiveInt(const QString &text)
{
    bool ok = false;
    return text.toInt(&ok) > 0 && ok;
}

const QStringList &triggerSideExclusions()
{
    // Ability-level keys that are not part of the trigger the delayed ability creates.
    static const QStringList keys = {QStringLiteral("Mode"),
                                     QStringLiteral("Execute"),
                                     QStringLiteral("Cost"),
                                     QStringLiteral("SubAbility"),
                                     QStringLiteral("SpellDescription"),
                                     QStringLiteral("StackDescription"),
                                     QStringLiteral("AILogic"),
                                     QStringLiteral("Planeswalker"),
                                     QStringLiteral("Ultimate"),
                                     QStringLiteral("TgtPrompt"),
                                     QStringLiteral("TriggerDescription")};
    return keys;
}
} // namespace

bool FlowSpec::isFlowApi(const QString &api)
{
    for (const ApiEntry &e : kApis) {
        if (api == QLatin1String(e.name)) {
            return true;
        }
    }
    return false;
}

QStringList FlowSpec::apiNames()
{
    QStringList out;
    for (const ApiEntry &e : kApis) {
        out << QString::fromLatin1(e.name);
    }
    return out;
}

bool FlowSpec::parse(const CardFace &face, const ScriptAbility &line, FlowSpec &out)
{
    if (!line.isValid() || !isFlowApi(line.api) ||
        (line.kind != QLatin1String("AB") && line.kind != QLatin1String("SP") && line.kind != QLatin1String("DB"))) {
        return false;
    }
    out = FlowSpec();
    for (const ApiEntry &e : kApis) {
        if (line.api == QLatin1String(e.name)) {
            out.kind = e.kind;
        }
    }
    out.api = line.api;
    out.line = line.kind;
    out.cost = p(line, "Cost");
    out.defined = p(line, "Defined");
    QStringList &r = out.reasons;
    out.next = resolveAbility(face, p(line, "SubAbility"), r);

    switch (out.kind) {
        case Kind::DelayedTrigger:
        case Kind::ImmediateTrigger: {
            const bool delayed = out.kind == Kind::DelayedTrigger;
            if (delayed) {
                out.triggerMode = p(line, "Mode");
                if (out.triggerMode.isEmpty()) {
                    r << QStringLiteral("param:DelayedTrigger.Mode:missing");
                }
                for (const auto &pair : line.params) {
                    if (!triggerSideExclusions().contains(pair.first)) {
                        out.triggerParams.append({pair.first, pair.second.trimmed()});
                    }
                }
                out.thisTurn = isTrue(line, "ThisTurn");
                out.nextTurn = isTrue(line, "NextTurn");
            } else {
                // The "when you do" trigger fires at once; only the remembered values travel with it.
                for (const auto &pair : line.params) {
                    if (pair.first == QLatin1String("RememberObjects") || pair.first == QLatin1String("TriggerAmount") ||
                        pair.first == QLatin1String("RememberSVarAmount") || pair.first == QLatin1String("RememberEach")) {
                        out.triggerParams.append({pair.first, pair.second.trimmed()});
                    }
                }
                rejectParams(line,
                             {QStringLiteral("UnlessCost"), QStringLiteral("Announce"), QStringLiteral("AnnounceMax"),
                              QStringLiteral("XColor"), QStringLiteral("AfterReplacement"),
                              QStringLiteral("OptionalDecider")},
                             line.api, r);
            }
            if (p(line, "Execute").isEmpty()) {
                r << QStringLiteral("param:%1.Execute:missing").arg(line.api);
            } else {
                out.execute = resolveAbility(face, p(line, "Execute"), r);
            }
            break;
        }
        case Kind::RepeatEach: {
            out.repeatPlayers = p(line, "RepeatPlayers");
            out.repeatCards = p(line, "RepeatCards");
            out.repeatDefined = p(line, "DefinedCards");
            // RepeatTargeted$ True / Targeted: one pass per chosen target card, the same loop as DefinedCards$
            // Targeted. (TargetedPlayer iterates players and stays refused below.)
            const QString targetedFlag = p(line, "RepeatTargeted");
            const bool targetedCards =
                targetedFlag == QLatin1String("True") || targetedFlag == QLatin1String("Targeted");
            if (targetedCards && out.repeatDefined.isEmpty()) {
                out.repeatDefined = QStringLiteral("Targeted");
            }
            out.repeatTypes = p(line, "RepeatTypesFrom");
            out.repeatZone = p(line, "Zone");
            const int sources = !out.repeatPlayers.isEmpty() + !out.repeatCards.isEmpty() +
                                !out.repeatDefined.isEmpty() + !out.repeatTypes.isEmpty();
            if (sources == 0) {
                r << QStringLiteral("param:RepeatEach.what:missing");
            } else if (sources > 1) {
                r << QStringLiteral("param:RepeatEach.what:ambiguous");
            }
            if (p(line, "RepeatSubAbility").isEmpty()) {
                r << QStringLiteral("param:RepeatEach.RepeatSubAbility:missing");
            } else {
                out.repeatSub = resolveAbility(face, p(line, "RepeatSubAbility"), r);
            }
            rejectParams(line,
                         {QStringLiteral("RepeatSpellAbilities"), QStringLiteral("NextTurnForEachPlayer"),
                          QStringLiteral("RepeatOptionalForEachPlayer"), QStringLiteral("ChooseOrder"),
                          QStringLiteral("ClearRememberedBeforeLoop"), QStringLiteral("XMax")},
                         line.api, r);
            // VOTE-COUNTS: AmountFromVotes$ is read only on a loop over the cards a card vote remembered
            // (`DefinedCards$ Remembered` with `UseImprinted$ True`); RepeatEachPlan checks the rest.
            if (line.has(QStringLiteral("AmountFromVotes")) &&
                (out.repeatDefined != QLatin1String("Remembered") ||
                 p(line, "UseImprinted") != QLatin1String("True"))) {
                r << QStringLiteral("param:RepeatEach.AmountFromVotes");
            }
            if (line.has(QStringLiteral("RepeatTargeted")) && !targetedCards) {
                r << QStringLiteral("param:RepeatEach.RepeatTargeted"); // TargetedPlayer: a pass per player
            }
            const QString first = p(line, "StartingWith");
            if (!first.isEmpty() && (out.repeatPlayers.isEmpty() ||
                                     (first != QLatin1String("You") && first != QLatin1String("Opponent")))) {
                r << QStringLiteral("param:RepeatEach.StartingWith:%1").arg(first);
            }
            break;
        }
        case Kind::Branch: {
            out.branchSVar = p(line, "BranchConditionSVar");
            if (out.branchSVar.isEmpty()) {
                r << QStringLiteral("param:Branch.BranchConditionSVar:missing");
            } else {
                out.branchSVarText = resolve(face, out.branchSVar, r);
            }
            out.branchOp = QStringLiteral("GE");
            out.branchOperand = QStringLiteral("1");
            const QString compare = p(line, "BranchConditionSVarCompare");
            if (!compare.isEmpty()) {
                static const QRegularExpression re(QStringLiteral("^(EQ|NE|GE|GT|LE|LT)(.+)$"));
                const QRegularExpressionMatch m = re.match(compare);
                if (m.hasMatch()) {
                    out.branchOp = m.captured(1);
                    out.branchOperand = m.captured(2);
                } else {
                    r << QStringLiteral("param:Branch.BranchConditionSVarCompare:%1").arg(compare);
                }
            }
            if (p(line, "TrueSubAbility").isEmpty()) {
                r << QStringLiteral("param:Branch.TrueSubAbility:missing");
            } else {
                out.trueSub = resolveAbility(face, p(line, "TrueSubAbility"), r);
            }
            out.falseSub = resolveAbility(face, p(line, "FalseSubAbility"), r);
            break;
        }
        case Kind::GenericChoice: {
            const QStringList names = p(line, "Choices").split(QLatin1Char(','), Qt::SkipEmptyParts);
            if (names.isEmpty()) {
                r << QStringLiteral("param:GenericChoice.Choices:missing");
            }
            for (const QString &name : names) {
                out.choices.append(resolveAbility(face, name, r));
            }
            // RANDOM-PICKS: AtRandom$ True picks one choice per chooser with the server's RNG; a named logic
            // (`AtRandom$ Urza`) and several random choices stay manual.
            const QString atRandom = p(line, "AtRandom");
            if (!atRandom.isEmpty() && atRandom != QLatin1String("True")) {
                r << QStringLiteral("param:GenericChoice.AtRandom");
            }
            QStringList rejected = {QStringLiteral("Guess"), QStringLiteral("NumRandomChoices"),
                                    QStringLiteral("Pawprint"), QStringLiteral("FallbackAbility")};
            // Secretly$ hides the choice from the other players. The server's prompt is private to the chooser, so
            // it changes nothing when the caster alone chooses; several players choosing secretly do not reveal
            // together, so they stay manual.
            const QString secretly = p(line, "Secretly");
            const QString chooser = p(line, "Defined");
            if (!secretly.isEmpty() &&
                (secretly != QLatin1String("True") || (!chooser.isEmpty() && chooser != QLatin1String("You")))) {
                rejected.append(QStringLiteral("Secretly"));
            }
            rejectParams(line, rejected, line.api, r);
            break;
        }
        case Kind::FlipCoin: {
            out.winSub = resolveAbility(face, p(line, "WinSubAbility"), r);
            out.loseSub = resolveAbility(face, p(line, "LoseSubAbility"), r);
            out.headsSub = resolveAbility(face, p(line, "HeadsSubAbility"), r);
            out.tailsSub = resolveAbility(face, p(line, "TailsSubAbility"), r);
            out.noCall = isTrue(line, "NoCall");
            const bool anyWinLose = out.winSub.isSet() || out.loseSub.isSet();
            const bool anyHeadsTails = out.headsSub.isSet() || out.tailsSub.isSet();
            if (!anyWinLose && !anyHeadsTails) {
                r << QStringLiteral("param:FlipCoin.result:missing");
            } else if (anyWinLose && anyHeadsTails) {
                r << QStringLiteral("param:FlipCoin.result:ambiguous");
            }
            rejectParams(line,
                         {QStringLiteral("FlipUntilYouLose"), QStringLiteral("Amount"), QStringLiteral("ForEachPlayer"),
                          QStringLiteral("Flipper")},
                         line.api, r);
            break;
        }
        case Kind::RollDice: {
            if (line.has(QStringLiteral("Sides"))) {
                out.sides = p(line, "Sides");
            }
            if (line.has(QStringLiteral("Amount"))) {
                out.amount = p(line, "Amount");
            }
            out.modifier = p(line, "Modifier");
            out.resultSVar = p(line, "ResultSVar");
            if (!isPositiveInt(out.sides)) {
                r << QStringLiteral("param:RollDice.Sides:%1").arg(out.sides);
            }
            if (!isPositiveInt(out.amount)) {
                r << QStringLiteral("param:RollDice.Amount:%1").arg(out.amount);
            }
            bool ok = false;
            if (!out.modifier.isEmpty() && (out.modifier.toInt(&ok), !ok)) {
                r << QStringLiteral("param:RollDice.Modifier:%1").arg(out.modifier);
            }
            for (const QString &entry : p(line, "ResultSubAbilities").split(QLatin1Char(','), Qt::SkipEmptyParts)) {
                const qsizetype colon = entry.indexOf(QLatin1Char(':'));
                if (colon <= 0) {
                    r << QStringLiteral("param:RollDice.ResultSubAbilities:%1").arg(entry.trimmed());
                    continue;
                }
                RollResult res;
                const QString range = entry.left(colon).trimmed();
                if (range == QLatin1String("Else")) {
                    res.isElse = true;
                } else if (!parseRange(range, res.min, res.max)) {
                    r << QStringLiteral("param:RollDice.ResultSubAbilities:%1").arg(range);
                    continue;
                }
                res.sub = resolveAbility(face, entry.mid(colon + 1), r);
                out.results.append(res);
            }
            rejectParams(line,
                         {QStringLiteral("UseDifferenceBetweenRolls"), QStringLiteral("EvenOddResults"),
                          QStringLiteral("DifferentResults"), QStringLiteral("NoteDoubles"),
                          QStringLiteral("MaxRollsResults"), QStringLiteral("RerollResults"),
                          QStringLiteral("IgnoreLower"), QStringLiteral("UseHighestRoll"), QStringLiteral("OtherSVar"),
                          QStringLiteral("ChosenSVar"), QStringLiteral("SubsForEach"), QStringLiteral("StoreResults"),
                          QStringLiteral("ToVisitYourAttractions"), QStringLiteral("RememberHighestPlayer")},
                         line.api, r);
            break;
        }
    }
    r.removeDuplicates();
    return true;
}

QList<FlowSpec> FlowSpec::parseFace(const CardFace &face)
{
    QList<FlowSpec> out;
    for (const ScriptAbility &a : face.abilities) {
        FlowSpec spec;
        if (parse(face, a, spec)) {
            out.append(spec);
        }
    }
    for (auto it = face.svars.constBegin(); it != face.svars.constEnd(); ++it) {
        FlowSpec spec;
        if (parse(face, ScriptAbility::parse(it.value()), spec)) {
            out.append(spec);
        }
    }
    return out;
}

} // namespace rules
