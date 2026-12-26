// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// Repeat: the support side. The resolve side is effectsupport::repeatPasses (game/effects/repeat_expand.cpp in
// the network library), which the resolver's expand step calls.
//
// "Do this N times" (`DB$ Repeat | RepeatSubAbility$ DBX | MaxRepeat$ N`): the RepeatSubAbility$ chain runs N times
// in a row, N worked out once when the spell resolves (a literal, X paid, or a Count$ the server computes). The
// stop forms (RepeatCheckSVar$, RepeatPresent$, RepeatDefined$) are measured at plan time (RP1): the resolver plans
// one pass, measures the stop condition against the planned state, and plans another pass or stops. They are
// supported when the condition can be read there. RepeatOptional$ (a pass, then "again?") is supported when every
// link of the pass runs straight through: the resolver runs the pass, pauses, and asks on what the pass did (#2900).
// A Repeat link's own ValidTgts$ is picked once, before the first pass, as a TargetOnly link; the passes read it as
// Targeted.

#include "../card_script.h"
#include "../count_expr.h"
#include "../effect_registry.h"
#include "../link_facts.h"
#include "../paused_pick.h"
#include "../planned_set_zones.h"
#include "../script_support.h"
#include "../static_condition.h"

#include <algorithm>

namespace rules
{

namespace
{

/// The most links one pass of the repeated chain may have.
constexpr int kMaxRepeatChain = 8;

QString lineOf(const ScriptAbility &link, const QString &next)
{
    QString line = link.kind + QStringLiteral("$ ") + link.api;
    for (const auto &pair : link.params) {
        if (pair.first != QLatin1String("SubAbility")) {
            line += QStringLiteral(" | ") + pair.first + QStringLiteral("$ ") + pair.second;
        }
    }
    if (!next.isEmpty()) {
        line += QStringLiteral(" | SubAbility$ ") + next;
    }
    return line;
}

/// The TargetOnly link that stands in for the Repeat's own targets, ahead of the first pass.
QString targetLineOf(const ScriptAbility &repeat, const QString &next)
{
    QString line = QStringLiteral("DB$ TargetOnly");
    for (const char *key : {"ValidTgts", "TargetMin", "TargetMax", "TgtPrompt"}) {
        if (repeat.has(QString::fromLatin1(key))) {
            line += QStringLiteral(" | ") + QString::fromLatin1(key) + QStringLiteral("$ ") +
                    repeat.param(QString::fromLatin1(key));
        }
    }
    return line + QStringLiteral(" | SubAbility$ ") + next;
}

/// The ways one stop condition reads the board at plan time.
enum class CheckShape
{
    Value, ///< an integer, or an SVar a pass link writes (StoreSVar)
    Set,   ///< the planned Remembered/Imprinted set
    Live,  ///< a live count of a fact no pass link writes
    Refused,
};

bool plainInt(const QString &text)
{
    bool ok = false;
    text.trimmed().toInt(&ok);
    return ok;
}

/// A pass link whose stop-condition read can't be modelled by planned splicing: the pass is spliced raw, so anything
/// that needs an answer, a roll or its own loop is left to RP2.
bool splicedPassBlocker(const ScriptAbility &link, bool lateAnswers = false)
{
    if (asksExiledCardMove(link)) {
        return false; // its handler asks it in every pass, spliced ones included
    }
    static const QSet<QString> rolls = {"Clash", "Repeat"}; // a RepeatEach is expanded late (t8-818b)
    if (rolls.contains(link.api)) {
        return true;
    }
    if (lateAnswers) {
        return false; // t8-818c: an Optional / UnlessCost link is asked when its pass is expanded at the marker
    }
    if (link.has(QStringLiteral("Optional")) || link.has(QStringLiteral("UnlessCost")) ||
        link.has(QStringLiteral("UnlessPayer")) || link.has(QStringLiteral("UnlessSwitched"))) {
        return true;
    }
    return false;
}

/// t8-818a: an API whose pass is only worked out by expanding it (a coin or die picks a branch, a choice asks), so
/// the resolver expands the later passes at the marker (`__RepeatLate`) instead of splicing the raw SVars.
bool lateExpandableApi(const ScriptAbility &link)
{
    return link.api == QLatin1String("RollDice") || link.api == QLatin1String("FlipCoin") ||
           link.api == QLatin1String("GenericChoice") || link.api == QLatin1String("RepeatEach");
}

/// Planned remembered producers: which Remember/Imprint keys a pass link may use, by API.
bool producerKnown(const ScriptAbility &link, QString &badKey)
{
    static const QHash<QString, QStringList> producers = {
        {"Dig", {"RememberChanged", "Imprint", "ForgetOtherRemembered"}},
        {"DigMultiple", {"RememberChanged", "Imprint", "ForgetOtherRemembered"}},
        {"Mill", {"RememberMilled"}},
        {"ChangeZone", {"RememberChanged", "ForgetOtherRemembered", "RememberTargets", "RememberLKI"}},
        {"ChangeZoneAll", {"RememberChanged"}},
        {"DigUntil", {"RememberFound", "ImprintFound"}},
        {"Cleanup", {"ClearRemembered", "ClearImprinted"}},
    };
    static const QStringList keys = {"RememberChanged", "Imprint",        "RememberMilled",        "RememberFound",
                                     "ImprintFound",    "Remember",       "ForgetOtherRemembered", "RememberTargets",
                                     "RememberLKI",     "RememberPlayers"};
    for (const QString &key : keys) {
        if (link.has(key) && link.param(key).trimmed() != QLatin1String("False") &&
            !producers.value(link.api).contains(key)) {
            badKey = key;
            return false;
        }
    }
    return true;
}

/// What the pass writes, as the facts table sees it.
linkfacts::Writes passWrites(const QList<ScriptAbility> &pass)
{
    linkfacts::Writes writes;
    for (const ScriptAbility &link : pass) {
        writes.add(link);
    }
    return writes;
}

/// @p text without its literal math suffixes (`/HalfUp`, `/Plus.2`, ...): the count underneath is what decides which
/// facts the value reads.
QString withoutMathSuffix(const QString &text)
{
    static const QRegularExpression suffix(
        QStringLiteral("/(?:Twice|Thrice|HalfUp|HalfDown|(?:Plus|Minus|Times|LimitMax|LimitMin|DivideEvenlyUp|"
                       "DivideEvenlyDown)\\.\\d+)$"));
    QString base = text.trimmed();
    for (QRegularExpressionMatch m = suffix.match(base); m.hasMatch(); m = suffix.match(base)) {
        base.chop(m.capturedLength());
    }
    return base;
}

/// The zone a `Valid<Zone>` count reads: `Count$Valid` counts the battlefield, `Count$ValidExile` exile, and so on.
/// Empty when the suffix names no zone.
QString countedZone(const QString &validSuffix)
{
    static const QSet<QString> zones = {"Exile", "Hand", "Graveyard", "Library", "Command", "Stack"};
    if (validSuffix.isEmpty() || validSuffix == QLatin1String("Battlefield")) {
        return QStringLiteral("Battlefield");
    }
    return zones.contains(validSuffix) ? validSuffix : QString();
}

/// What a check body is read against: the face's SVars, what the pass writes, and where it puts the planned sets.
struct CheckRead
{
    const QMap<QString, QString> &svars;
    const QSet<QString> &storeNames;
    const linkfacts::Writes &writes;
    QString rememberedZone; ///< the zone the pass leaves the planned Remembered set in (empty: not known)
    QString imprintedZone;  ///< likewise for the Imprinted set
    /// t8-988: the pass pauses before a move it asks about (asksExiledCardMove), so the resolver measures the stop
    /// on the board the pass left, after it ran: a set is counted in whatever zone its cards really reached.
    bool liveBoard = false;
};

CheckShape classifyBody(const QString &body, const CheckRead &read, QString &why, QSet<QString> &seen, int depth);

/// `SVar$A/Op.B` (Forge's wrapper for an expression over SVars, as CountExpr reads it): the shape is the strictest of
/// the terms. A term that can't be read makes the whole expression unreadable; a planned set makes it a set.
CheckShape classifySVarExpr(const QString &text, const CheckRead &read, QString &why, QSet<QString> &seen, int depth)
{
    if (depth > 4) {
        why = QStringLiteral("unreadable");
        return CheckShape::Refused;
    }
    // Each term is an SVar name (its body is classified) or something an op adds up, such as `2` or
    // `Minus.Remembered$Amount` (classified as written).
    CheckShape shape = CheckShape::Value;
    const auto merge = [&](CheckShape term) {
        if (term == CheckShape::Set) {
            shape = CheckShape::Set;
        } else if (term == CheckShape::Live && shape == CheckShape::Value) {
            shape = CheckShape::Live;
        }
    };
    const QStringList terms = text.mid(int(QStringLiteral("SVar$").size())).split(QLatin1Char('/'));
    for (qsizetype i = 0; i < terms.size(); ++i) {
        // `Op.Arg`: Arg is the second part of every term after the first (an op with no arg adds nothing)
        const QString term = i == 0 ? terms.at(i).trimmed() : terms.at(i).section(QLatin1Char('.'), 1).trimmed();
        if (term.isEmpty() || plainInt(term)) {
            continue;
        }
        QString termWhy;
        const bool isSVar = read.svars.contains(term);
        if (isSVar) {
            if (seen.contains(term)) {
                why = QStringLiteral("unreadable"); // a cycle
                return CheckShape::Refused;
            }
            seen.insert(term);
        }
        const CheckShape result = classifyBody(isSVar ? read.svars.value(term) : term, read, termWhy, seen, depth + 1);
        if (isSVar) {
            seen.remove(term);
        }
        if (result == CheckShape::Refused) {
            why = termWhy;
            return CheckShape::Refused;
        }
        merge(result);
    }
    return shape;
}

/// Classifies one SVar operand or body. @p read.storeNames: SVar names a pass link writes with StoreSVar$.
CheckShape classifyBody(const QString &body, const CheckRead &read, QString &why, QSet<QString> &seen, int depth)
{
    const QString text = body.trimmed();
    if (plainInt(text)) {
        return CheckShape::Value;
    }
    static const QRegularExpression literalNumber(QStringLiteral("^Number\\$\\s*-?\\d+$"));
    if (literalNumber.match(text).hasMatch()) {
        return CheckShape::Value; // Forge's wrapper for a literal, as a Count$ reads it
    }
    // An inline op prefix (`Minus.Remembered$Amount`) reads whatever its argument reads.
    static const QRegularExpression opPrefix(QStringLiteral(
        "^(Plus|Minus|Times|DivideEvenlyUp|DivideEvenlyDown|LimitMin|LimitMax|HalfUp|HalfDown)\\.(.+)$"));
    if (const QRegularExpressionMatch op = opPrefix.match(text); op.hasMatch()) {
        return classifyBody(op.captured(2), read, why, seen, depth);
    }
    if (text.startsWith(QLatin1String("SVar$"))) {
        return classifySVarExpr(text, read, why, seen, depth);
    }
    static const QRegularExpression chainSet(QStringLiteral("[Rr]emembered|[Ii]mprinted"));
    if (chainSet.match(text).hasMatch()) {
        static const QRegularExpression zoneSet(QStringLiteral("^Count\\$Valid(\\w*) .*Is(Remembered|Imprinted)"));
        if (const QRegularExpressionMatch zone = zoneSet.match(text); zone.hasMatch()) {
            const QString counted = countedZone(zone.captured(1));
            const QString planned =
                zone.captured(2) == QLatin1String("Imprinted") ? read.imprintedZone : read.rememberedZone;
            if (counted.isEmpty() || (!read.liveBoard && (planned.isEmpty() || planned != counted))) {
                // counted in a zone the cards haven't reached while the pass is planned
                why = QStringLiteral("zone-set");
                return CheckShape::Refused;
            }
            // the planned set reaches that zone: read it as the planned set, filtered by the rest of the selector
            QString filter = text;
            filter.remove(QRegularExpression(QStringLiteral("\\.?Is(?:Remembered|Imprinted)")));
            const QString selector = filter.mid(filter.indexOf(QLatin1Char(' ')) + 1).trimmed();
            if (!ValidSelector::parse(selector).isSupported()) {
                why = QStringLiteral("zone-set");
                return CheckShape::Refused;
            }
            return CheckShape::Set;
        }
        if (text.contains(QLatin1Char('/')) && !text.contains(QStringLiteral("/Plus.")) &&
            !text.contains(QStringLiteral("/Minus."))) {
            why = QStringLiteral("set-math");
            return CheckShape::Refused;
        }
        // only the enumerated forms read the planned set; any other mention (a selector that compares against
        // Remembered, a different Count$ shape) is not modelled
        static const QRegularExpression setForm(
            QStringLiteral("^(Remembered\\$(Valid\\s+[^\\s]*|Amount|DifferentCardNames)|Count\\$RememberedSize)"
                           "(/(Plus|Minus)\\.\\d+)?$"));
        QString selector = text;
        if (selector.startsWith(QLatin1String("Remembered$Valid"))) {
            selector = selector.mid(int(QStringLiteral("Remembered$Valid").size()));
        } else {
            selector.clear();
        }
        // `Card.nonLand+SharesColorWithOther Remembered` (Grindstone): each remembered card against the rest of the set
        static const QRegularExpression otherColor(QStringLiteral("[.+]SharesColorWithOther Remembered$"));
        if (selector.contains(otherColor)) {
            selector.remove(otherColor);
        }
        QString shape = text;
        shape.remove(otherColor);
        if (!setForm.match(shape).hasMatch() || chainSet.match(selector).hasMatch()) {
            why = QStringLiteral("set-shape");
            return CheckShape::Refused;
        }
        return CheckShape::Set;
    }
    linkfacts::Reads reads;
    // Q8a: a literal math suffix doesn't change what the count under it reads.
    if (!linkfacts::svarReads(text, reads) && !linkfacts::svarReads(withoutMathSuffix(text), reads)) {
        why = QStringLiteral("unreadable");
        return CheckShape::Refused;
    }
    // A Repeat's stop condition is measured at its marker, after the pass ran (effectsupport::repeatVerdict), so
    // reading a fact the pass writes is the loop itself, not a reason to refuse.
    return CheckShape::Live;
}

/// Checks the stop condition; adds reasons. Returns whether a stop param was given.
bool checkStop(const ScriptAbility &repeat,
               const QMap<QString, QString> &svars,
               const QList<ScriptAbility> &pass,
               QStringList &reasons)
{
    const QString svarKey = repeat.param(QStringLiteral("RepeatCheckSVar")).trimmed();
    const QString defined = repeat.param(QStringLiteral("RepeatDefined")).trimmed();
    const QString present = repeat.param(QStringLiteral("RepeatPresent")).trimmed();
    const bool hasStop = !svarKey.isEmpty() || !defined.isEmpty() || !present.isEmpty();
    if (!hasStop) {
        if (repeat.has(QStringLiteral("RepeatCompare")) || repeat.has(QStringLiteral("RepeatSVarCompare"))) {
            reasons << QStringLiteral("repeat:check:compare-only");
        }
        return false;
    }
    QSet<QString> storeNames;
    for (const ScriptAbility &link : pass) {
        if (link.has(QStringLiteral("StoreSVar"))) {
            storeNames.insert(link.param(QStringLiteral("StoreSVar")).trimmed());
        }
    }
    const linkfacts::Writes writes = passWrites(pass);
    const QPair<QString, QString> setZones = plannedSetZones(pass, svars);
    const bool liveBoard = std::any_of(pass.cbegin(), pass.cend(),
                                       [](const ScriptAbility &link) { return asksExiledCardMove(link); });
    const CheckRead read{svars, storeNames, writes, setZones.first, setZones.second, liveBoard};
    auto refuse = [&](const QString &shape) { reasons << QStringLiteral("repeat:check:") + shape; };
    for (const ScriptAbility &link : pass) {
        if (splicedPassBlocker(link, !isOptionalRepeat(repeat))) {
            reasons << QStringLiteral("repeat:until.spliced-pass");
            break;
        }
    }
    const bool lateExpanded = std::any_of(pass.cbegin(), pass.cend(), [](const ScriptAbility &link) {
        return lateExpandableApi(link) || link.has(QStringLiteral("Optional")) ||
               link.has(QStringLiteral("UnlessCost"));
    });
    if (lateExpanded) {
        // t8-818a: the later passes are expanded when the marker is reached; a pass link with targets of its own is
        // not modelled by that expansion.
        for (const ScriptAbility &link : pass) {
            QSet<QString> seenBranches;
            if (linkOrBranchTargets(link, svars, seenBranches)) {
                reasons << QStringLiteral("repeat:late-pass:ValidTgts");
                break;
            }
        }
        // #4002: the question of a pass is asked while it is planned, before the look has been shown, and a later look
        // reads the library as it was before the earlier passes (Lim-Dul's Vault).
        if (std::any_of(pass.cbegin(), pass.cend(),
                        [](const ScriptAbility &link) { return link.api == QLatin1String("PeekAndReveal"); })) {
            reasons << QStringLiteral("repeat:late-pass:PeekAndReveal");
        }
    }
    bool setCheck = false;
    // Each given check is validated on its own; the loop goes on only while every one holds.
    if (!svarKey.isEmpty()) {
        QString why;
        QSet<QString> seen{svarKey};
        CheckShape shape = CheckShape::Value;
        if (storeNames.contains(svarKey) && !svars.contains(svarKey)) {
            shape = CheckShape::Value;
        } else if (!svars.contains(svarKey)) {
            shape = CheckShape::Refused;
            why = QStringLiteral("missing");
        } else {
            shape = classifyBody(svars.value(svarKey), read, why, seen, 0);
        }
        if (shape == CheckShape::Refused) {
            refuse(why);
        }
        setCheck = shape == CheckShape::Set;
    }
    if (!defined.isEmpty() || !present.isEmpty()) {
        if (!defined.isEmpty() && defined != QLatin1String("Remembered") && defined != QLatin1String("Imprinted")) {
            refuse(QStringLiteral("defined"));
        } else if (!defined.isEmpty()) {
            setCheck = true;
        } else {
            // RepeatPresent alone counts the battlefield; like any stop check it is measured after the pass
            linkfacts::Reads reads;
            if (!linkfacts::svarReads(QStringLiteral("Count$Valid ") + present, reads)) {
                refuse(QStringLiteral("unreadable"));
            }
        }
        if (defined.isEmpty() == false && present.isEmpty()) {
            refuse(QStringLiteral("present-missing"));
        }
    }
    // the compare: RepeatCompare$ for RepeatDefined/RepeatPresent (Forge reads no other key there), RepeatSVarCompare$
    // for RepeatCheckSVar; default GE1
    QStringList compareKeys;
    if (!svarKey.isEmpty()) {
        compareKeys << QStringLiteral("RepeatSVarCompare");
    }
    if (!defined.isEmpty() || !present.isEmpty()) {
        compareKeys << QStringLiteral("RepeatCompare");
    }
    for (const QString &compareKey : compareKeys) {
        const QString compare = repeat.has(compareKey) ? repeat.param(compareKey).trimmed() : QStringLiteral("GE1");
        ConditionCompare parsed;
        if (!ConditionCompare::parse(compare, parsed)) {
            refuse(QStringLiteral("compare"));
        } else if (!parsed.operandSVar.isEmpty()) {
            // the operand is an SVar name or an inline expression; both are read at the marker, so only a shape
            // that can't be read there is refused
            QString why;
            QSet<QString> seen;
            const QString body =
                svars.contains(parsed.operandSVar) ? svars.value(parsed.operandSVar) : parsed.operandSVar;
            const CheckShape shape = classifyBody(body, read, why, seen, 0);
            if (shape == CheckShape::Refused) {
                refuse(QStringLiteral("operand"));
            }
            setCheck = setCheck || shape == CheckShape::Set;
        }
    }
    if (setCheck) {
        // the counted cards must be visible: a card the pass leaves face down in the library or hand can't be filtered
        for (const ScriptAbility &link : pass) {
            QString badKey;
            if (!producerKnown(link, badKey)) {
                reasons << QStringLiteral("repeat:Repeat.remembered-from:%1.%2").arg(link.api, badKey);
                continue;
            }
            const QString to = link.has(QStringLiteral("DestinationZone"))
                                   ? link.param(QStringLiteral("DestinationZone"))
                                   : link.param(QStringLiteral("Destination"));
            const bool remembers = link.has(QStringLiteral("RememberChanged")) || link.has(QStringLiteral("Imprint")) ||
                                   link.has(QStringLiteral("RememberMilled"));
            if (remembers && (to == QLatin1String("Hand") || to == QLatin1String("Library")) &&
                link.param(QStringLiteral("Reveal")).trimmed() != QLatin1String("True")) {
                reasons << QStringLiteral("repeat:check-hidden");
            }
        }
    }
    return true;
}

QStringList checkRepeat(const ScriptAbility &ability,
                        bool playerChosen,
                        const QMap<QString, QString> *svars,
                        const TriggerScope &triggerScope)
{
    static thread_local int nesting = 0;
    if (!svars) {
        return {QStringLiteral("param:Repeat.svars")};
    }
    static const QSet<QString> allowed = {"RepeatSubAbility", "MaxRepeat", "Mandatory", "ValidTgts", "TargetMin",
                                          "TargetMax", "TgtPrompt", "RepeatCheckSVar", "RepeatSVarCompare",
                                          "RepeatDefined", "RepeatPresent", "RepeatCompare",
                                          // T8-514: a pass, then "repeat?" between passes
                                          "RepeatOptional",
                                          // the plan loop's marker carries its pass count (RP1)
                                          "__RepeatPass", "__RepeatLinks", "__RepeatLate"};
    QStringList reasons = checkLinkParams(ability, allowed, playerChosen, svars);
    const QString head = ability.param(QStringLiteral("RepeatSubAbility")).trimmed();
    QList<ScriptAbility> pass;
    for (QString key = head; !key.isEmpty() && pass.size() <= kMaxRepeatChain;) {
        const ScriptAbility link = ScriptAbility::parse(svars->value(key));
        if (!link.isValid()) {
            reasons << QStringLiteral("param:Repeat.RepeatSubAbility:unparsed");
            break;
        }
        pass.append(link);
        key = link.param(QStringLiteral("SubAbility")).trimmed();
    }
    const QString max = ability.param(QStringLiteral("MaxRepeat")).trimmed();
    const bool stopParam = ability.has(QStringLiteral("RepeatCheckSVar")) ||
                           ability.has(QStringLiteral("RepeatDefined")) || ability.has(QStringLiteral("RepeatPresent"));
    // T8-514: RepeatOptional$ is a pass, then a yes/no question, asked at the marker the stop forms are measured at.
    const QString optional = ability.param(QStringLiteral("RepeatOptional")).trimmed();
    const bool repeatOptional = isOptionalRepeat(ability);
    if (ability.has(QStringLiteral("RepeatOptional")) && optional != QLatin1String("True")) {
        reasons << QStringLiteral("param:Repeat.RepeatOptional:%1").arg(optional);
    }
    if (repeatOptional && ability.has(QStringLiteral("RepeatOptionalDecider"))) {
        // who answers the between-passes question is not read yet
        reasons << QStringLiteral("param:Repeat.RepeatOptionalDecider");
    }
    if (repeatOptional) {
        // #2900: "again?" is asked once the pass has run, so the resolver must be able to pause right after it
        for (const ScriptAbility &link : pass) {
            if (splicedPassBlocker(link) || !(lateExpandableApi(link) || plainInOptionalPass(link.api))) {
                reasons << QStringLiteral("repeat:optional-pass:%1").arg(link.api);
            }
        }
    }
    if (max.isEmpty()) {
        if (!stopParam && !repeatOptional) {
            reasons << QStringLiteral("param:Repeat.MaxRepeat:missing");
        }
    } else if (bool literal = false; max.toInt(&literal) < 0 || !literal) { // parseAmount leaves integers to callers
        const CountExpr count = CountExpr::parseAmount(max, *svars);
        if (!count.isSupported() || count.usesTarget() || count.usesParentTarget() || count.usesTriggeredCard() ||
            count.usesTriggeredSpell() || count.usesTriggerLifeAmount() || count.usesTriggerDamageAmount() ||
            count.usesTriggerAmount() || count.usesTriggerRememberedCmc() || count.usesTriggerStormCount()) {
            reasons << QStringLiteral("expr:Repeat.MaxRepeat");
        }
    }
    if (reasons.isEmpty() || !pass.isEmpty()) {
        checkStop(ability, *svars, pass, reasons);
    }
    if (head.isEmpty()) {
        reasons << QStringLiteral("param:Repeat.RepeatSubAbility:missing");
    } else if (pass.size() > kMaxRepeatChain) {
        reasons << QStringLiteral("repeat:chain-too-long");
    }
    if (!reasons.isEmpty() || nesting > 2) {
        if (nesting > 2) {
            reasons << QStringLiteral("repeat:nested");
        }
        reasons.removeDuplicates();
        return reasons;
    }
    // Two passes back to back, checked as one chain: a later pass's picks are asked when the spell is planned, before
    // the earlier pass has run, so the ordinary "pick after an effect that changes it" rules apply across passes.
    // A pass that asks an optional discard (rules::passAsks) is planned alone: the resolver runs it and pauses before
    // planning the next one, so a later pass's pick is asked against the hands the earlier pass left.
    const bool lazyPasses = passAsks(ability, *svars);
    const int rounds = lazyPasses ? 1 : 2;
    CardFace twice;
    twice.svars = *svars;
    QStringList keys;
    if (ability.has(QStringLiteral("ValidTgts"))) {
        // the Repeat's own targets are picked once, before the first pass (effectsupport::repeatPasses)
        keys << QStringLiteral("__RepeatTargets");
    }
    for (int round = 0; round < rounds; ++round) {
        for (int i = 0; i < pass.size(); ++i) {
            keys << QStringLiteral("__Repeat%1_%2").arg(round).arg(i);
        }
    }
    // A remembered draw may follow another in one chain, but a later pass's remember isn't vetted: stays manual.
    for (const ScriptAbility &link : pass) {
        if (link.has(QStringLiteral("RememberDrawn"))) {
            reasons << QStringLiteral("param:Draw.RememberDrawn");
        }
    }
    const int lead = ability.has(QStringLiteral("ValidTgts")) ? 1 : 0;
    if (lead) {
        twice.svars.insert(keys.first(), targetLineOf(ability, QStringLiteral("__Repeat0_0")));
    }
    for (int i = lead; i < keys.size(); ++i) {
        const ScriptAbility &link = pass[(i - lead) % pass.size()];
        if (link.has(QStringLiteral("ValidTgts"))) {
            reasons << QStringLiteral("repeat:%1.ValidTgts").arg(link.api); // one arrow set per link, not per pass
        }
        twice.svars.insert(keys[i], lineOf(link, i + 1 < keys.size() ? keys[i + 1] : QString()));
    }
    ++nesting;
    reasons.append(checkAbilityChain(twice, ScriptAbility::parse(twice.svars.value(keys.first())), triggerScope));
    --nesting;
    reasons.removeDuplicates();
    return reasons;
}

} // namespace

void registerRepeatChecks(EffectRegistry &registry)
{
    EffectCheck check;
    check.check = [](const ScriptAbility &ability, bool playerChosen) {
        Q_UNUSED(ability)
        Q_UNUSED(playerChosen)
        return QStringList{QStringLiteral("param:Repeat.svars")};
    };
    check.checkWithSvars = [](const ScriptAbility &ability, bool playerChosen, const QMap<QString, QString> *svars) {
        return checkRepeat(ability, playerChosen, svars, TriggerScope());
    };
    // The repeated pass is a sub-chain: judged in the offered trigger's context, it reads the trigger's objects.
    check.checkWithScope = [](const ScriptAbility &ability, bool playerChosen, const QMap<QString, QString> *svars,
                              const TriggerScope &triggerScope) {
        return checkRepeat(ability, playerChosen, svars, triggerScope);
    };
    check.changesBoard = true;
    check.changesHand = true;
    registry.add(QStringLiteral("Repeat"), check);
}

} // namespace rules
