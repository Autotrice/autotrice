// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#include "replacement_spec.h"

#include "animate_spec.h"
#include "choose_spec.h"
#include "count_expr.h"
#include "effect_registry.h"
#include "paused_pick.h"
#include "player_spec.h"
#include "refusal_reason.h"
#include "rules_primitives.h"
#include "script_support.h"
#include "set_state_spec.h"
#include "target_spec.h"

#include <QHash>
#include <QRegularExpression>
#include <algorithm>
#include <functional>
#include <optional>

namespace rules
{

const QSet<QString> &ReplacementSpec::inertEvents()
{
    static const QSet<QString> events = {"GameLoss", "GameWin"};
    return events;
}

namespace
{
/// S2a2: `Count$StartingPlayer.<a>.<b>` (a for the starting player, b for anyone else), alone or added to the
/// controller's own turn count (`Count$YourTurns/Plus.<expr or n>`): Captivating Crossroads, Desert Cenote.
bool parseStartingPlayerTurns(const CardFace &face,
                              const QString &expr,
                              bool &usesYourTurns,
                              int &startingValue,
                              int &otherwiseValue)
{
    usesYourTurns = false;
    QString inner = expr.trimmed();
    static const QRegularExpression turnsForm(QStringLiteral("^Count\\$YourTurns/Plus\\.(.+)$"));
    const QRegularExpressionMatch turns = turnsForm.match(inner);
    if (turns.hasMatch()) {
        usesYourTurns = true;
        const QString plus = turns.captured(1).trimmed();
        bool ok = false;
        const int literal = plus.toInt(&ok);
        if (ok) {
            startingValue = literal;
            otherwiseValue = literal;
            return true;
        }
        inner = face.svars.value(plus).trimmed();
    }
    static const QRegularExpression startForm(QStringLiteral("^Count\\$StartingPlayer\\.(-?\\d+)\\.(-?\\d+)$"));
    const QRegularExpressionMatch start = startForm.match(inner);
    if (!start.hasMatch()) {
        return false;
    }
    startingValue = start.captured(1).toInt();
    otherwiseValue = start.captured(2).toInt();
    return true;
}

/// `DB$ PutCounter | Defined$ Self | ETB$ True | CounterType$ <type> | CounterNum$ <n>`: the counters a permanent that
/// enters tapped also enters with (vivid and depletion lands, "enters tapped with three stun counters"). The server
/// applies the stun untap rule (CR 122.1d) in Server_Game::holdUntapRestricted.
bool parseEntryCounters(const CardFace &face, const QString &svar, ReplacementSpec::EnterTapped &out)
{
    const ScriptAbility put = ScriptAbility::parse(face.svars.value(svar.trimmed()));
    static const QSet<QString> keys = {"Defined", "ETB", "CounterType", "CounterNum"};
    if (!put.isValid() || put.kind != QLatin1String("DB") || put.api != QLatin1String("PutCounter") ||
        !detail::onlyKeys(put, keys) || put.param(QStringLiteral("ETB")).trimmed() != QLatin1String("True") ||
        put.param(QStringLiteral("Defined"), QStringLiteral("Self")).trimmed() != QLatin1String("Self")) {
        return false;
    }
    const QString type = put.param(QStringLiteral("CounterType")).trimmed();
    bool ok = false;
    const int count = put.param(QStringLiteral("CounterNum"), QStringLiteral("1")).trimmed().toInt(&ok);
    if (type.isEmpty() || type.startsWith(QLatin1String("EACH")) || type.contains(QLatin1Char(',')) || !ok ||
        count <= 0) {
        return false;
    }
    out.counterType = type;
    out.counterCount = count;
    return true;
}

/// Whether the entry board can evaluate @p expr: no library cards, target or trigger objects, individual hand cards or
/// chosen numbers (the same filter the enters-tapped SVar condition uses).
bool readableAtEntryExpr(const CountExpr &expr, const QString &svarExpr)
{
    return expr.isSupported() && !expr.usesLibraryCards() && !expr.usesTarget() && !expr.usesTriggeredCard() &&
           !expr.usesTriggeredAttacker() && !expr.usesTriggeredSpell() && !expr.usesTriggeredPlayer() &&
           !expr.usesTriggeredTargetPlayer() && expr.usesTriggeredPlayerCounts().isEmpty() &&
           expr.usesTriggeredObjects().isEmpty() && !expr.usesChosenColor() && !expr.usesParentTarget() &&
           !svarExpr.contains(QLatin1String("ValidHand")) && !svarExpr.contains(QLatin1String("ChosenNumber"));
}

/// What an entering body's reflexive trigger @p link may not carry beyond what checkAbilityLink judges. The enter batch
/// seeds only the entering card as Remembered: there is no earlier link of this resolve whose number, announced count
/// or target a reflexive trigger could carry, so the keys that read one (`TriggerAmount$`, `RememberSVarAmount$`,
/// `RememberEach$`, `Announce$`/`AnnounceMax$`, `RememberDiscarded$`) and a `RememberObjects$` other than the
/// remembered card are refused. The trigger resolves apart from the enter batch and keeps no remembered cards of its
/// own, so an `Execute$` chain that reads the carried objects needs `RememberObjects$ Remembered`, and one that reads
/// the trigger's event amount (`TriggerCount$`) has none to read. The conditions (`ConditionDefined$`/`Present$`/
/// `Compare$`/`Zone$`) read the entering card and stay read. Returns a reason, empty when the link is fine.
QString enterImmediateTriggerReason(const ScriptAbility &link, const QMap<QString, QString> &svars)
{
    const ImmediateTriggerCheck check =
        checkImmediateTriggerInContext(link, false, &svars, immediateTriggerEnterContext());
    const auto refused = [&check](const char *key) {
        return check.contextReasons.contains(QStringLiteral("param:ImmediateTrigger.") + QLatin1String(key));
    };
    for (const char *key :
         {"TriggerAmount", "RememberSVarAmount", "RememberEach", "Announce", "AnnounceMax", "RememberDiscarded"}) {
        if (refused(key)) {
            return QStringLiteral("enterFollowUp.ImmediateTrigger.") + QLatin1String(key);
        }
    }
    if (refused("RememberObjects")) {
        return QStringLiteral("enterFollowUp.ImmediateTrigger.RememberObjects");
    }
    if (refused("TriggerCount")) {
        return QStringLiteral("enterFollowUp.ImmediateTrigger.TriggerCount");
    }
    if (refused("Remembered")) {
        return QStringLiteral("enterFollowUp.ImmediateTrigger.Remembered");
    }
    return {};
}

/// The links of a replacement body's follow-up chain from @p first, read from @p svars (already rewritten by
/// replacementBodySvars). Each link must be a `DB$` of an API in @p apis (the planner plans each one), with no target
/// of its own and no last-known-information controller, and pass checkAbilityLink. Returns a reason when one cannot
/// run there, empty when the whole chain can. The Moved follow-ups and the entering follow-ups differ in @p apis and
/// @p entering: an entering body's reflexive triggers are judged by enterImmediateTriggerReason too, and their
/// `Execute$` chains are walked for a second reflexive trigger (the planner's order for two offers on enter is not
/// pinned, so the chain stays manual). An `Execute$` link is the reflexive trigger's own resolve, not a body link: it
/// is not held to @p apis, but every link of that chain (over SubAbility$ too) passes checkAbilityLink, so a link
/// the trigger's resolve could not run refuses the enter here, before the card enters with its counters
/// (`enterFollowUp.ImmediateTrigger.Execute.<api>(<link reasons>)`, the shape of a body link's `followUp.<api>(...)`),
/// and a link SVar missing anywhere in that chain refuses it as a missing body link does (`followUp.<SVar>`).
/// The last-known-information controller check (`RememberedLKIController`, `ReplacedCardLKIController`) is for body
/// links only. A body link runs while the replacement is applying, before the card is on the battlefield, so the
/// controller it would read is the replaced event's; an `Execute$` link runs when the reflexive trigger resolves,
/// after the card has entered, so there is no last-known state of the replacement to read. An `Execute$` link naming
/// either form is still refused, by checkAbilityLink, because no resolver reads it
/// (`enterFollowUp.ImmediateTrigger.Execute.<api>(defined:<api>.RememberedLKIController)`).
/// The `Execute$` links are judged with no trigger objects in scope, as the reflexive trigger's resolve has none: the
/// offer the enter makes carries only its players (no event card), so `TriggeredCard` and its LKI copy refuse.
QString bodyFollowUpReason(const QMap<QString, QString> &svars,
                           const QString &first,
                           const QSet<QString> &apis,
                           bool entering = false)
{
    TriggerScope scope;
    scope.replacementBody = true;
    QSet<QString> seen;     // the body's own links (over SubAbility$)
    QSet<QString> executed; // links reached over an Execute$
    int triggers = 0;
    // Each entry is a link's SVar and whether it was reached over an Execute$ (only walked when @p entering).
    QList<QPair<QString, bool>> queue = {{first.trimmed(), false}};
    while (!queue.isEmpty()) {
        const auto [next, inExecute] = queue.takeFirst();
        if (next.isEmpty()) {
            continue;
        }
        if (inExecute) {
            if (executed.contains(next)) {
                continue;
            }
            executed.insert(next);
        } else {
            if (seen.contains(next) || seen.size() >= 8) {
                return QStringLiteral("followUp.loop");
            }
            seen.insert(next);
        }
        const ScriptAbility link = ScriptAbility::parse(svars.value(next));
        if (!link.isValid()) {
            // A missing or unparsable SVar, in the body or anywhere in an Execute$ chain (a SubAbility$ there too).
            return QStringLiteral("followUp.") + next;
        }
        const bool reflexive = entering && link.api == QLatin1String("ImmediateTrigger");
        if (reflexive && ++triggers > 1) {
            return QStringLiteral("enterFollowUp.ImmediateTrigger.twice");
        }
        if (inExecute) {
            // The reflexive trigger's resolve runs this link. It is judged with no trigger objects in scope: the
            // objects the trigger carries (RememberObjects$) are judged by checkImmediateTrigger.
            const QStringList why = checkAbilityLink(link, false, &svars);
            if (!why.isEmpty()) {
                return QStringLiteral("enterFollowUp.ImmediateTrigger.Execute.") + link.api + QLatin1Char('(') +
                       why.join(QLatin1Char(';')) + QLatin1Char(')');
            }
        } else {
            if (link.kind != QLatin1String("DB") || !apis.contains(link.api) || link.has(QStringLiteral("ValidTgts"))) {
                return QStringLiteral("followUp.") + link.api;
            }
            if (reflexive) {
                const QString why = enterImmediateTriggerReason(link, svars);
                if (!why.isEmpty()) {
                    return why;
                }
            }
            for (const auto &param : link.params) {
                // The last-known-information controller is not read by a replacement body.
                if (param.second.contains(QLatin1String("RememberedLKIController")) ||
                    param.second.contains(QLatin1String("ReplacedCardLKIController"))) {
                    return QStringLiteral("followUp.LKIController");
                }
            }
            const QStringList why =
                link.api == QLatin1String("ImmediateTrigger") && !entering
                    ? checkImmediateTriggerInContext(link, false, &svars, immediateTriggerMovedContext()).reasons
                    : checkAbilityLink(link, false, &svars, scope);
            if (!why.isEmpty()) {
                return QStringLiteral("followUp.") + link.api + QLatin1Char('(') + why.join(QLatin1Char(';')) +
                       QLatin1Char(')');
            }
        }
        if (reflexive) {
            queue.append({link.param(QStringLiteral("Execute")).trimmed(), true});
        }
        queue.append({link.param(QStringLiteral("SubAbility")).trimmed(), inExecute});
    }
    return {};
}

/// The follow-up APIs an entering body may chain after the links the enter batch applies itself: their planned
/// effects run once the card is on the battlefield with its counters. A reflexive trigger only, for now.
const QSet<QString> &enterFollowUpApis()
{
    static const QSet<QString> apis = {"ImmediateTrigger"};
    return apis;
}

/// Reads the follow-up links an entering body's `SubAbility$` names, the ones the enter batch can apply itself: a
/// `DB$ Tap | ETB$ True` (optionally gated by `ConditionCheckSVar$`/`ConditionSVarCompare$`), a `DB$ Animate |
/// Defined$ Self | Duration$ Permanent` that only grants keywords or `staticAbilities$`, and the self-exile tail of a
/// once-only Effect. On the card's own line, the first other link starts the rest of the chain (`followUpSvar`), which
/// bodyFollowUpReason checks with enterFollowUpApis. Anything else (an imprint, a type or P/T animation, a link on an
/// Effect's line) is not read, so the line stays manual instead of dropping part of what it does. Returns why the chain
/// is not read (RememberedCounters::followUpReason), empty when it is.
QString parseEnterFollowUp(const CardFace &face,
                           const QString &svar,
                           ReplacementSpec::RememberedCounters &out,
                           bool selfIsCard,
                           int depth = 0)
{
    if (svar.trimmed().isEmpty()) {
        return {};
    }
    if (depth >= 4) {
        return QStringLiteral("enterFollowUp.depth");
    }
    const ScriptAbility link = ScriptAbility::parse(face.svars.value(svar.trimmed()));
    if (!link.isValid() || link.kind != QLatin1String("DB")) {
        return QStringLiteral("enterFollowUp.") + svar.trimmed();
    }
    if (link.api == QLatin1String("Tap")) {
        static const QSet<QString> keys = {"Defined", "ETB", "ConditionCheckSVar", "ConditionSVarCompare",
                                           "SubAbility"};
        if (!detail::onlyKeys(link, keys) || link.param(QStringLiteral("ETB")).trimmed() != QLatin1String("True")) {
            return QStringLiteral("enterFollowUp.Tap.keys");
        }
        const QString defined = link.param(QStringLiteral("Defined"), QStringLiteral("Self")).trimmed();
        // In an Effect's body `Self` is the Effect, not the entering card.
        if ((defined != QLatin1String("Self") || !selfIsCard) && defined != QLatin1String("ReplacedCard")) {
            return QStringLiteral("enterFollowUp.Tap.Defined");
        }
        out.tapAfter = true;
        if (link.has(QStringLiteral("ConditionCheckSVar"))) {
            const QString check = link.param(QStringLiteral("ConditionCheckSVar")).trimmed();
            ConditionCompare compare;
            const QString checkExpr = face.svars.value(check).trimmed();
            if (!parseLiteralCompare(link.param(QStringLiteral("ConditionSVarCompare")), compare) ||
                !CountExpr::parseAmount(checkExpr, face.svars).isSupported() ||
                (selfIsCard && !readableAtEntryExpr(CountExpr::parseAmount(checkExpr, face.svars), checkExpr))) {
                return QStringLiteral("enterFollowUp.Tap.condition");
            }
            out.tapCheckSvar = check;
            out.tapCompare = compare;
        } else if (link.has(QStringLiteral("ConditionSVarCompare"))) {
            return QStringLiteral("enterFollowUp.Tap.condition");
        }
        return parseEnterFollowUp(face, link.param(QStringLiteral("SubAbility")), out, selfIsCard, depth + 1);
    }
    if (link.api == QLatin1String("Animate")) {
        if (!selfIsCard) {
            // the Animate's SVars would be looked up on the Effect's face, not the card's
            return QStringLiteral("enterFollowUp.Animate.effectLine");
        }
        const AnimateSpec spec = AnimateSpec::parse(link, face.svars);
        const bool onlyGrants =
            spec.isSupported() && spec.defineSelf && spec.duration == AnimateSpec::Permanent &&
            spec.hasPower == false && spec.hasToughness == false && spec.types.isEmpty() && spec.subTypes.isEmpty() &&
            !spec.removeCardTypes && !spec.removeSubTypes && !spec.removeCreatureTypes && !spec.removeLandTypes &&
            spec.removeTypes.isEmpty() && !spec.addAllCreatureTypes && !spec.chosenType && !spec.chosenColor &&
            spec.colors.isEmpty() && !spec.overwriteColors && spec.removeKeywords.isEmpty() &&
            !spec.removeAllAbilities && !spec.removeThisAbility && spec.revertCost.isEmpty() &&
            !spec.removeEnchantmentTypes && spec.enchantKeywords.isEmpty() && spec.triggers.isEmpty() &&
            spec.abilities.isEmpty() && spec.atEot == TokenEffect::EndStep::None && !spec.exileIfLeaves &&
            (!spec.keywords.isEmpty() || !spec.statics.isEmpty());
        if (!onlyGrants) {
            return QStringLiteral("enterFollowUp.Animate.notGrantsOnly");
        }
        out.animateKeywords.append(spec.keywords);
        out.animateStatics.append(spec.statics);
        return parseEnterFollowUp(face, link.param(QStringLiteral("SubAbility")), out, selfIsCard, depth + 1);
    }
    if (link.api == QLatin1String("ChangeZone")) {
        static const QSet<QString> keys = {"Defined", "Origin", "Destination"};
        if (detail::onlyKeys(link, keys) && link.param(QStringLiteral("Defined")).trimmed() == QLatin1String("Self") &&
            link.param(QStringLiteral("Origin")).trimmed() == QLatin1String("Command") &&
            link.param(QStringLiteral("Destination")).trimmed() == QLatin1String("Exile")) {
            out.afterSelfExile = true;
            return {};
        }
        return QStringLiteral("enterFollowUp.ChangeZone");
    }
    if (link.api == QLatin1String("Cleanup")) {
        static const QSet<QString> keys = {"ClearRemembered"};
        if (detail::onlyKeys(link, keys) &&
            link.param(QStringLiteral("ClearRemembered")).trimmed() == QLatin1String("True")) {
            return {};
        }
        return QStringLiteral("enterFollowUp.Cleanup");
    }
    // The rest of the chain: the server plans it through planReplacementBody as the card enters, and refuses when it
    // cannot. An Effect's line would read the links on the Effect's face, so only the card's own line has one.
    if (!selfIsCard) {
        return QStringLiteral("enterFollowUp.notOwnLine");
    }
    const QString why = bodyFollowUpReason(replacementBodySvars(face.svars), svar, enterFollowUpApis(), true);
    if (!why.isEmpty()) {
        return why;
    }
    out.followUpSvar = svar.trimmed();
    return {};
}

/// The `DB$ PutCounter` first link of an entering body: the counter types and amount, plus the follow-up links
/// parseEnterFollowUp reads. @p definedSelf says which `Defined$` values the caller accepts.
bool parseEnterCounterBody(const CardFace &face,
                           const ScriptAbility &put,
                           bool definedSelf,
                           ReplacementSpec::RememberedCounters &out)
{
    static const QSet<QString> bodyKeys = {"Defined", "ETB", "CounterType", "CounterTypes", "CounterNum", "SubAbility"};
    const QString defined = put.param(QStringLiteral("Defined"), QStringLiteral("ReplacedCard")).trimmed();
    const QString etb = put.param(QStringLiteral("ETB")).trimmed();
    if (!put.isValid() || put.kind != QLatin1String("DB") || put.api != QLatin1String("PutCounter") ||
        !detail::onlyKeys(put, bodyKeys) || (!etb.isEmpty() && etb != QLatin1String("True")) ||
        put.has(QStringLiteral("CounterType")) == put.has(QStringLiteral("CounterTypes"))) {
        return false;
    }
    if (defined != QLatin1String("ReplacedCard") && !(definedSelf && defined == QLatin1String("Self"))) {
        return false;
    }
    const QString types = put.param(put.has(QStringLiteral("CounterType")) ? QStringLiteral("CounterType")
                                                                           : QStringLiteral("CounterTypes"))
                              .trimmed();
    if (types.isEmpty()) {
        return false;
    }
    for (const QString &type : types.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
        const QString name = type.trimmed();
        if (name.isEmpty() || name.startsWith(QLatin1String("EACH"), Qt::CaseInsensitive)) {
            return false;
        }
        out.counterTypes.append(name);
    }
    const QString amount = put.param(QStringLiteral("CounterNum"), QStringLiteral("1")).trimmed();
    bool ok = false;
    const int literal = amount.toInt(&ok);
    if (ok) {
        if (literal <= 0) {
            return false;
        }
        out.counterNum = literal;
    } else if (face.svars.value(amount).trimmed() == QLatin1String("CastSA>Returned$CardManaCost") ||
               amount == QLatin1String("CastSA>Returned$CardManaCost")) {
        // WEB-SLINGING: the mana value of the creature returned as the cast's cost, recorded by the server on the
        // card that was cast. Only the card's own line (@p definedSelf) reads its own cast: on an Effect's line
        // about a remembered card, `CastSA` is the Effect host's cast, which the server does not record.
        if (!definedSelf) {
            return false;
        }
        out.counterReturnedMv = true;
    } else {
        // A computed amount is read at apply time by the count expressions (the entering card's X and the
        // Effect's remembered cards and chosen number are the values they see).
        if (!CountExpr::parseAmount(amount, face.svars).isSupported()) {
            return false;
        }
        out.counterExpr = amount;
    }
    out.followUpReason = parseEnterFollowUp(face, put.param(QStringLiteral("SubAbility")), out, definedSelf);
    return out.followUpReason.isEmpty();
}

/// C1-2: the body of a `ReplaceWith$ <DB$>` line, when the body is a plain effect link. The event-keyed allowlist in
/// bodySupported says which events may run which body APIs: this reader is shared by every event instead of one per
/// SVar name. The draw gate's line-level keys are read only on a Draw / DrawCards line.
std::optional<ReplacementSpec::RunChain> parseRunChain(const CardFace &face, const ScriptAbility &line)
{
    if (line.kind != QLatin1String("Event") || !line.has(QStringLiteral("ReplaceWith"))) {
        return std::nullopt;
    }
    const bool draw = line.api == QLatin1String("Draw") || line.api == QLatin1String("DrawCards");
    static const QSet<QString> keys = {
        "ReplaceWith",    "ActiveZones", "ValidPlayer",     "Number",      "ValidCause",
        "ActivePhases",   "PlayerTurn",  "Hellbent",        "IsPresent",   "PresentZone",
        "PresentCompare", "Optional",    "OptionalDecider", "Description", "NotFirstCardInDrawStep",
        "CheckSVar",      "SVarCompare", "Secondary"};
    if (draw && !detail::onlyKeys(line, keys)) {
        return std::nullopt;
    }
    // C1-9: the first card of the draw step, and "one or fewer cards in hand" (the only count the server reads).
    const bool notFirst = draw && line.has(QStringLiteral("NotFirstCardInDrawStep"));
    int handMax = -1;
    StaticCondition condition;
    if (draw) {
        if (notFirst && line.param(QStringLiteral("NotFirstCardInDrawStep")).trimmed() != QLatin1String("True")) {
            return std::nullopt;
        }
        // The empty-library check is all three keys with exactly the values the draw gate reads, or none of them.
        const bool anyPresent = line.has(QStringLiteral("IsPresent")) || line.has(QStringLiteral("PresentZone")) ||
                                line.has(QStringLiteral("PresentCompare"));
        const bool emptyLibraryCheck =
            line.has(QStringLiteral("IsPresent")) && line.has(QStringLiteral("PresentZone")) &&
            line.has(QStringLiteral("PresentCompare")) &&
            line.param(QStringLiteral("PresentZone")).trimmed() == QLatin1String("Library") &&
            line.param(QStringLiteral("PresentCompare")).trimmed() == QLatin1String("EQ0") &&
            line.param(QStringLiteral("IsPresent")).trimmed() == QLatin1String("Card.YouOwn");
        if (anyPresent && !emptyLibraryCheck) {
            // T6: another board gate (Archmage Ascension: "as long as CARDNAME has six or more quest counters"). It
            // is read as a static condition the draw gate measures; a zone/compare pair without IsPresent says
            // nothing. A bare `Card.YouOwn` stays the empty-library idiom's business: without its zone and compare
            // it is either a malformed empty-library check or a battlefield check, and the draw gate cannot tell
            // them apart.
            if (!line.has(QStringLiteral("IsPresent")) || line.has(QStringLiteral("PresentZone")) ||
                line.has(QStringLiteral("PresentCompare")) || line.has(QStringLiteral("CheckSVar")) ||
                line.has(QStringLiteral("SVarCompare")) ||
                line.param(QStringLiteral("IsPresent")).trimmed() == QLatin1String("Card.YouOwn")) {
                return std::nullopt;
            }
            condition = StaticCondition::parseParams(line);
            if (!condition.conditional || !condition.measurable(face.svars)) {
                return std::nullopt;
            }
        } else if (line.has(QStringLiteral("CheckSVar")) || line.has(QStringLiteral("SVarCompare"))) {
            static const QRegularExpression compare(QStringLiteral("^LE(\\d{1,3})$"));
            const QRegularExpressionMatch m = compare.match(line.param(QStringLiteral("SVarCompare")).trimmed());
            if (!m.hasMatch() || face.svars.value(line.param(QStringLiteral("CheckSVar")).trimmed()).trimmed() !=
                                     QLatin1String("Count$ValidHand Card.YouOwn")) {
                return std::nullopt;
            }
            handMax = m.captured(1).toInt();
        }
    }
    const QString svar = line.param(QStringLiteral("ReplaceWith")).trimmed();
    const ScriptAbility body = ScriptAbility::parse(face.svars.value(svar));
    if (svar.isEmpty() || !body.isValid() || body.kind != QLatin1String("DB")) {
        return std::nullopt;
    }
    ReplacementSpec::RunChain out;
    out.svar = svar;
    out.body = body;
    if (draw || line.api == QLatin1String("GameLoss")) {
        // D3: "the next time you would draw a card this turn ...", then the self-exile tail. The tail only ends the
        // Effect, so the body is read without it and the holder is used up once the body ran.
        const QString tail = body.param(QStringLiteral("SubAbility")).trimmed();
        if (!tail.isEmpty() && detail::isSelfExileTail(face.svars.value(tail))) {
            out.retiresEffect = true;
            out.body.params.removeIf(
                [](const QPair<QString, QString> &pair) { return pair.first == QLatin1String("SubAbility"); });
        } else if (!tail.isEmpty()) {
            // t8-438d: the tail may close a longer chain (Dig, Draw, then the tail): the Effect is still used up once
            // the body ran. The body keeps its links; the tail link itself is not part of what runs.
            QSet<QString> walked{tail};
            ScriptAbility next = ScriptAbility::parse(face.svars.value(tail));
            while (next.isValid() && out.retiresEffect == false) {
                const QString step = next.param(QStringLiteral("SubAbility")).trimmed();
                if (step.isEmpty() || walked.contains(step)) {
                    break;
                }
                walked.insert(step);
                if (detail::isSelfExileTail(face.svars.value(step))) {
                    out.retiresEffect = true;
                    break;
                }
                next = ScriptAbility::parse(face.svars.value(step));
            }
        }
    }
    out.optional = line.param(QStringLiteral("Optional")).trimmed() == QLatin1String("True");
    out.optionalDecider = line.param(QStringLiteral("OptionalDecider")).trimmed();
    out.notFirstInDrawStep = notFirst;
    out.handMax = handMax;
    out.number = draw ? line.param(QStringLiteral("Number")).trimmed() : QString();
    out.condition = condition;
    return out;
}

/// C2a: see ReplacementSpec::EnterRedirect. Every key on the line and the body must be understood.
ReplacementSpec::EnterRedirect parseEnterRedirect(const CardFace &face, const ScriptAbility &line)
{
    ReplacementSpec::EnterRedirect out;
    static const QSet<QString> keys = {"ActiveZones", "Destination", "Origin", "ValidCard", "ReplaceWith"};
    static const QSet<QString> bodyKeys = {"Defined", "Destination", "Origin", "Hidden", "Reveal", "Shuffle"};
    if (line.kind != QLatin1String("Event") || line.api != QLatin1String("Moved") || !detail::onlyKeys(line, keys) ||
        line.param(QStringLiteral("Destination")).trimmed() != QLatin1String("Battlefield") ||
        line.param(QStringLiteral("ActiveZones")).trimmed() != QLatin1String("Battlefield") ||
        !line.param(QStringLiteral("Origin")).trimmed().isEmpty()) {
        return out;
    }
    const ScriptAbility body =
        ScriptAbility::parse(face.svars.value(line.param(QStringLiteral("ReplaceWith")).trimmed()));
    const QString dest = body.param(QStringLiteral("Destination")).trimmed();
    const QString origin = body.param(QStringLiteral("Origin")).trimmed();
    const bool shuffle = body.param(QStringLiteral("Shuffle")).trimmed() == QLatin1String("True");
    if (!body.isValid() || body.kind != QLatin1String("DB") || body.api != QLatin1String("ChangeZone") ||
        !detail::onlyKeys(body, bodyKeys) ||
        body.param(QStringLiteral("Defined")).trimmed() != QLatin1String("ReplacedCard") ||
        (dest != QLatin1String("Exile") && dest != QLatin1String("Library")) ||
        (!origin.isEmpty() && origin != QLatin1String("All")) || (dest == QLatin1String("Library") && !shuffle) ||
        (dest == QLatin1String("Exile") && shuffle) || (body.has(QStringLiteral("Shuffle")) && !shuffle)) {
        return out;
    }
    const QString subject = line.param(QStringLiteral("ValidCard")).trimmed();
    const ValidSelector selector = ValidSelector::parse(subject);
    if (subject.isEmpty() || subject.contains(QLatin1String("Self")) || subject.contains(QLatin1String("Other")) ||
        !selector.isSupported()) {
        return out;
    }
    out.present = true;
    out.validCard = selector;
    out.newDestination = dest;
    out.shuffle = shuffle;
    return out;
}

/// "As it enters, you may reveal a <type> card; it enters tapped unless you revealed one or control a <type>"
/// (Fortified Beachhead, Temple of the Dragon Queen): `DB$ Reveal | RevealValid$ <sel> | Optional$ True |
/// RememberRevealed$ True | SubAbility$ <DB$ Tap | ETB$ True | Defined$ Self | ConditionCheckSVar$ S |
/// ConditionSVarCompare$ EQ0 | SubAbility$ <cleanup>>>` where S is `Count$RememberedSize/Plus.<U>` and U counts
/// `Count$Valid <sel>.inZoneBattlefield+YouCtrl`.
bool parseRevealOrTapped(const CardFace &face, const ScriptAbility &r, ReplacementSpec::EnterTapped &out)
{
    if (r.kind != QLatin1String("Event") || r.api != QLatin1String("Moved") ||
        r.param(QStringLiteral("ValidCard")).trimmed() != QLatin1String("Card.Self") ||
        r.param(QStringLiteral("Destination")).trimmed() != QLatin1String("Battlefield") ||
        r.param(QStringLiteral("ReplacementResult"), QStringLiteral("Updated")).trimmed() != QLatin1String("Updated")) {
        return false;
    }
    static const QSet<QString> lineKeys = {"ValidCard", "Destination", "ReplacementResult", "ReplaceWith",
                                           "ActiveZones"};
    if (!detail::onlyKeys(r, lineKeys)) {
        return false;
    }
    const QString zones = r.param(QStringLiteral("ActiveZones")).trimmed();
    if (!zones.isEmpty() && zones != QLatin1String("Battlefield")) {
        return false;
    }
    const ScriptAbility reveal =
        ScriptAbility::parse(face.svars.value(r.param(QStringLiteral("ReplaceWith")).trimmed()));
    static const QSet<QString> revealKeys = {"RevealValid", "Optional", "RememberRevealed", "SubAbility"};
    if (!reveal.isValid() || reveal.kind != QLatin1String("DB") || reveal.api != QLatin1String("Reveal") ||
        !detail::onlyKeys(reveal, revealKeys) ||
        reveal.param(QStringLiteral("Optional")).trimmed() != QLatin1String("True") ||
        reveal.param(QStringLiteral("RememberRevealed")).trimmed() != QLatin1String("True") ||
        !reveal.has(QStringLiteral("SubAbility"))) {
        return false;
    }
    const ScriptAbility tap =
        ScriptAbility::parse(face.svars.value(reveal.param(QStringLiteral("SubAbility")).trimmed()));
    static const QSet<QString> tapKeys = {"Defined", "ETB", "ConditionCheckSVar", "ConditionSVarCompare", "SubAbility"};
    if (!tap.isValid() || tap.kind != QLatin1String("DB") || tap.api != QLatin1String("Tap") ||
        !detail::onlyKeys(tap, tapKeys) || tap.param(QStringLiteral("ETB")).trimmed() != QLatin1String("True") ||
        tap.param(QStringLiteral("Defined")).trimmed() != QLatin1String("Self") ||
        tap.param(QStringLiteral("ConditionSVarCompare")).trimmed() != QLatin1String("EQ0") ||
        !tap.has(QStringLiteral("ConditionCheckSVar"))) {
        return false;
    }
    // The condition counts the revealed card plus the matching permanents: both zero means it enters tapped.
    static const QString remembered = QStringLiteral("Count$RememberedSize/Plus.");
    const QString check = face.svars.value(tap.param(QStringLiteral("ConditionCheckSVar")).trimmed()).trimmed();
    if (!check.startsWith(remembered)) {
        return false;
    }
    const QString controlled = face.svars.value(check.mid(remembered.size()).trimmed()).trimmed();
    if (!controlled.startsWith(QLatin1String("Count$Valid ")) || !controlled.endsWith(QLatin1String("+YouCtrl"))) {
        return false;
    }
    QString counted = controlled.mid(QStringLiteral("Count$Valid ").size());
    counted.chop(QStringLiteral("+YouCtrl").size());
    const int inZone = counted.indexOf(QLatin1String(".inZone"));
    if (inZone >= 0) {
        counted = counted.left(inZone);
    }
    const QString revealWord = reveal.param(QStringLiteral("RevealValid")).trimmed();
    if (counted.compare(revealWord, Qt::CaseInsensitive) != 0) {
        return false;
    }
    if (tap.has(QStringLiteral("SubAbility"))) {
        // The tail only clears the remembered card, which the decision above already made.
        const ScriptAbility cleanup =
            ScriptAbility::parse(face.svars.value(tap.param(QStringLiteral("SubAbility")).trimmed()));
        static const QSet<QString> cleanupKeys = {"ClearRemembered"};
        if (!cleanup.isValid() || cleanup.kind != QLatin1String("DB") || cleanup.api != QLatin1String("Cleanup") ||
            !detail::onlyKeys(cleanup, cleanupKeys)) {
            return false;
        }
    }
    const ValidSelector selector = ValidSelector::parse(revealWord);
    if (!selector.isSupported()) {
        return false;
    }
    out.mode = ReplacementSpec::EnterTapped::UnlessRevealOrControl;
    out.selector = selector;
    return true;
}

/// T6: "If CARDNAME would enter, sacrifice <N> <permanent> instead. If you do, put it onto the battlefield; if you
/// don't, put it into its owner's graveyard" (Lotus Vale, Kjeldoran Outpost, Scorched Ruins). The sacrifice remembers
/// what it took, and the two ChangeZone links below send the replaced card to the graveyard or back to the battlefield
/// by the remembered size. Returns false for another sacrifice body (devour, ...).
bool parsePayBefore(const CardFace &face,
                    const ScriptAbility &line,
                    const ScriptAbility &body,
                    ReplacementSpec::EnterPrompt &out)
{
    const bool discard = body.api == QLatin1String("Discard");
    if (body.kind != QLatin1String("DB") || (body.api != QLatin1String("Sacrifice") && !discard) ||
        body.param(QString::fromLatin1(discard ? "RememberDiscarded" : "RememberSacrificed")).trimmed() !=
            QLatin1String("True") ||
        body.param(QStringLiteral("SubAbility")).trimmed().isEmpty()) {
        return false;
    }
    // A discard is a question only when the player may decline ("you may discard"): the move links below read the
    // remembered amount, so a mandatory or any-number discard is another shape.
    if (discard && (body.param(QStringLiteral("Optional")).trimmed() != QLatin1String("True") ||
                    body.param(QStringLiteral("AnyNumber")).trimmed() == QLatin1String("True"))) {
        return false;
    }
    const ScriptAbility toGrave =
        ScriptAbility::parse(face.svars.value(body.param(QStringLiteral("SubAbility")).trimmed()));
    if (toGrave.api != QLatin1String("ChangeZone") ||
        toGrave.param(QStringLiteral("Destination")).trimmed() != QLatin1String("Graveyard")) {
        return false;
    }
    out.kind = ReplacementSpec::EnterPrompt::Kind::PayBefore;
    out.payDiscard = discard;
    out.svar = line.param(QStringLiteral("ReplaceWith")).trimmed();

    static const QSet<QString> lineKeys = {"ValidCard",         "Destination", "ReplaceWith",
                                           "ReplacementResult", "Description", "ActiveZones"};
    static const QSet<QString> sacKeys = {
        "Defined",      "Amount",     "SacValid",         "SacMessage",      "RememberSacrificed",
        "StrictAmount", "SubAbility", "SpellDescription", "StackDescription"};
    if (!detail::onlyKeys(line, lineKeys) ||
        line.param(QStringLiteral("ValidCard")).trimmed() != QLatin1String("Card.Self")) {
        out.reasons.append(QStringLiteral("etbpaybefore:line"));
        return true;
    }
    static const QSet<QString> discardKeys = {"DiscardValid", "Mode",       "RememberDiscarded", "Optional",
                                              "AILogic",      "SubAbility", "SpellDescription",  "StackDescription",
                                              "NumCards",     "Defined"};
    const QString definedWho = body.param(QStringLiteral("Defined")).trimmed();
    if (!detail::onlyKeys(body, discard ? discardKeys : sacKeys) ||
        (discard ? (!definedWho.isEmpty() && definedWho != QLatin1String("You") &&
                    definedWho != QLatin1String("Player.You")) ||
                       (!discardModeIs(body, "TgtChoose") ||
                        (body.has(QStringLiteral("NumCards")) &&
                         body.param(QStringLiteral("NumCards")).trimmed() != QLatin1String("1")))
                 : definedWho != QLatin1String("You"))) {
        out.reasons.append(QStringLiteral("etbpaybefore:sacrifice"));
        return true;
    }
    const QString selector = body.param(QString::fromLatin1(discard ? "DiscardValid" : "SacValid")).trimmed();
    if (selector.isEmpty() || !ValidSelector::parse(selector).isSupported()) {
        out.reasons.append(QStringLiteral("etbpaybefore:sacvalid"));
        return true;
    }
    out.paySelector = selector;
    const QString amountText = discard ? QString() : body.param(QStringLiteral("Amount")).trimmed();
    bool amountOk = false;
    const int amount = amountText.isEmpty() ? 1 : amountText.toInt(&amountOk);
    if (!amountText.isEmpty() && (!amountOk || amount < 1 || amount > 20)) {
        out.reasons.append(QStringLiteral("etbpaybefore:amount"));
        return true;
    }
    out.payAmount = amount;

    static const QSet<QString> moveKeys = {
        "Origin", "Destination", "Defined", "ConditionCheckSVar", "ConditionSVarCompare", "SubAbility"};
    const QString xName = toGrave.param(QStringLiteral("ConditionCheckSVar")).trimmed();
    const ScriptAbility toField =
        ScriptAbility::parse(face.svars.value(toGrave.param(QStringLiteral("SubAbility")).trimmed()));
    if (!detail::onlyKeys(toGrave, moveKeys) ||
        toGrave.param(QStringLiteral("Origin")).trimmed() != QLatin1String("All") ||
        toGrave.param(QStringLiteral("Defined")).trimmed() != QLatin1String("ReplacedCard") || xName.isEmpty() ||
        face.svars.value(xName).trimmed() != QLatin1String("Remembered$Amount") || !toField.isValid() ||
        toField.kind != QLatin1String("DB") || toField.api != QLatin1String("ChangeZone") ||
        !detail::onlyKeys(toField, moveKeys) ||
        toField.param(QStringLiteral("Origin")).trimmed() != QLatin1String("All") ||
        toField.param(QStringLiteral("Destination")).trimmed() != QLatin1String("Battlefield") ||
        toField.param(QStringLiteral("Defined")).trimmed() != QLatin1String("ReplacedCard") ||
        toField.param(QStringLiteral("ConditionCheckSVar")).trimmed() != xName) {
        out.reasons.append(QStringLiteral("etbpaybefore:move"));
        return true;
    }
    static const QRegularExpression lt(QStringLiteral("^LT(\\d{1,2})$"));
    static const QRegularExpression ge(QStringLiteral("^GE(\\d{1,2})$"));
    const QString graveCompare = toGrave.param(QStringLiteral("ConditionSVarCompare")).trimmed();
    const QString fieldCompare = toField.param(QStringLiteral("ConditionSVarCompare")).trimmed();
    const QRegularExpressionMatch ltMatch = lt.match(graveCompare);
    const QRegularExpressionMatch geMatch = ge.match(fieldCompare);
    const bool graveOk =
        (ltMatch.hasMatch() && ltMatch.captured(1).toInt() == amount) || graveCompare == QLatin1String("EQ0");
    const bool fieldOk =
        (geMatch.hasMatch() && geMatch.captured(1).toInt() == amount) || fieldCompare == QLatin1String("EQ1");
    if (!graveOk || !fieldOk) {
        out.reasons.append(QStringLiteral("etbpaybefore:compare"));
        return true;
    }
    const QString cleanupName = toField.param(QStringLiteral("SubAbility")).trimmed();
    if (!cleanupName.isEmpty()) {
        const ScriptAbility cleanup = ScriptAbility::parse(face.svars.value(cleanupName));
        static const QSet<QString> cleanupKeys = {"ClearRemembered", "SpellDescription", "StackDescription"};
        if (!cleanup.isValid() || cleanup.api != QLatin1String("Cleanup") || !detail::onlyKeys(cleanup, cleanupKeys) ||
            cleanup.param(QStringLiteral("ClearRemembered")).trimmed() != QLatin1String("True")) {
            out.reasons.append(QStringLiteral("etbpaybefore:cleanup"));
        }
    }
    return true;
}

/// A Choice branch that gives the entering card a counter or haste: `DB$ PutCounter | Defined$ Self | ETB$ True |
/// CounterType$ <type> | CounterNum$ <n>` or `DB$ Animate | Defined$ Self | Keywords$ Haste | Duration$ Permanent`.
bool parseEnterGrantBranch(const ScriptAbility &branch)
{
    if (!branch.isValid() || branch.kind != QLatin1String("DB") ||
        branch.param(QStringLiteral("Defined")).trimmed() != QLatin1String("Self")) {
        return false;
    }
    if (branch.api == QLatin1String("PutCounter")) {
        static const QSet<QString> keys = {"Defined",         "ETB", "CounterType", "CounterNum", "SpellDescription",
                                           "StackDescription"};
        bool numOk = false;
        const int n = branch.param(QStringLiteral("CounterNum")).trimmed().toInt(&numOk);
        return detail::onlyKeys(branch, keys) &&
               branch.param(QStringLiteral("ETB")).trimmed() == QLatin1String("True") &&
               !branch.param(QStringLiteral("CounterType")).trimmed().isEmpty() && numOk && n >= 1;
    }
    if (branch.api == QLatin1String("Pump")) {
        // Unleash's "no counter" branch: it changes nothing.
        static const QSet<QString> keys = {"Defined", "SpellDescription", "StackDescription"};
        return detail::onlyKeys(branch, keys);
    }
    if (branch.api == QLatin1String("Animate")) {
        static const QSet<QString> keys = {"Defined", "Keywords", "Duration", "SpellDescription", "StackDescription"};
        return detail::onlyKeys(branch, keys) &&
               branch.param(QStringLiteral("Keywords")).trimmed() == QLatin1String("Haste") &&
               branch.param(QStringLiteral("Duration")).trimmed() == QLatin1String("Permanent");
    }
    return false;
}

/// t8-638: `ReplaceWith$ <AB$ StoreSVar | Cost$ Mandatory PayLife<X> | ... >` (Minion of the Wastes, Nameless Race,
/// Phyrexian Processor). CardScript::parse has pointed the stored SVar at the permanent's chosen number; any other
/// shape isn't claimed.
bool parsePayLife(const CardFace &face,
                  const ScriptAbility &line,
                  const ScriptAbility &body,
                  ReplacementSpec::EnterPrompt &out)
{
    static const QSet<QString> lineKeys = {"ValidCard",         "Destination", "ReplaceWith",
                                           "ReplacementResult", "Description", "ActiveZones"};
    static const QSet<QString> bodyKeys = {"Cost", "SVar", "Type", "Expression", "XMax"};
    const auto is = [](const ScriptAbility &a, const char *key, const char *value) {
        return a.param(QLatin1String(key)).trimmed() == QLatin1String(value);
    };
    const QString stored = body.param(QStringLiteral("SVar")).trimmed();
    if (body.kind != QLatin1String("AB") || !detail::onlyKeys(line, lineKeys) || !detail::onlyKeys(body, bodyKeys) ||
        !is(line, "ValidCard", "Card.Self") || !is(line, "ReplacementResult", "Updated") ||
        !is(body, "Cost", "Mandatory PayLife<X>") || !is(body, "Type", "Calculate") || !is(body, "Expression", "X") ||
        face.svars.value(QStringLiteral("X")).trimmed() != QLatin1String("Count$xPaid") ||
        face.svars.value(stored).trimmed() != QLatin1String("Count$ChosenNumber")) {
        return false;
    }
    out.kind = ReplacementSpec::EnterPrompt::Kind::PayLife;
    out.svar = line.param(QStringLiteral("ReplaceWith")).trimmed();
    out.payLifeMax = body.param(QStringLiteral("XMax")).trimmed();
    if (body.has(QStringLiteral("XMax")) && !CountExpr::parseAmount(out.payLifeMax, face.svars).isSupported()) {
        out.reasons.append(QStringLiteral("etbpaylife:xmax"));
    }
    return true;
}

/// T5B: the "as this enters, ask first" bodies. Each family is recognized by the line's event and the body's first
/// link; every key of the line and of the body chain must be understood. Returns true when the line belongs to one of
/// the families (out.reasons then says whether the server can ask and apply it).
/// An enters-as-a-form branch: `DB$ Clone | Defined$ Self` with only P/T, keyword, type and colour changes.
bool isSelfCloneForm(const ScriptAbility &branch)
{
    static const QSet<QString> keys = {"Defined",        "SetPower",         "SetToughness",     "AddKeywords",
                                       "AddTypes",       "SetColor",         "SetCreatureTypes", "RemoveCardTypes",
                                       "RemoveSubTypes", "SpellDescription", "StackDescription"};
    if (!branch.isValid() || branch.kind != QLatin1String("DB") || branch.api != QLatin1String("Clone") ||
        branch.param(QStringLiteral("Defined")).trimmed() != QLatin1String("Self") || !detail::onlyKeys(branch, keys)) {
        return false;
    }
    bool powerOk = false;
    bool toughOk = false;
    branch.param(QStringLiteral("SetPower"), QStringLiteral("0")).toInt(&powerOk);
    branch.param(QStringLiteral("SetToughness"), QStringLiteral("0")).toInt(&toughOk);
    return powerOk && toughOk;
}

/// t8-958: the Effect-held enter-as-a-copy line effect_static.cpp has already checked against its SVars (it drops
/// `ReplaceWith$` and marks the line). Only the exact key set is read; a Card.Self subject is the card's own Clone.
bool parseEffectEnterCopy(const ScriptAbility &line, ReplacementSpec::EffectEnterCopy &out)
{
    static const QSet<QString> keys = {"Event",         "Destination",     "ValidCard",         "Layer",
                                       "RetiresEffect", "EffectEnterCopy", "ReplacementResult", "Description"};
    if (line.kind != QLatin1String("Event") || line.api != QLatin1String("Moved") ||
        line.param(QStringLiteral("Destination")).trimmed() != QLatin1String("Battlefield") ||
        line.param(QStringLiteral("Layer")).trimmed() != QLatin1String("Copy") ||
        line.param(QStringLiteral("EffectEnterCopy")).trimmed() != QLatin1String("True") ||
        line.param(QStringLiteral("RetiresEffect")).trimmed() != QLatin1String("True") ||
        line.has(QStringLiteral("ReplaceWith")) || !detail::onlyKeys(line, keys)) {
        return false;
    }
    const QString subject = line.param(QStringLiteral("ValidCard")).trimmed();
    const ValidSelector selector = ValidSelector::parse(subject);
    if (subject.isEmpty() || subject.startsWith(QLatin1String("Card.Self")) || !selector.isSupported()) {
        return false;
    }
    out.present = true;
    out.validCard = selector;
    out.retiresEffect = true;
    return true;
}

bool parseEnterPrompt(const CardFace &face, const ScriptAbility &line, ReplacementSpec::EnterPrompt &out)
{
    if (line.kind != QLatin1String("Event") || line.api != QLatin1String("Moved") ||
        line.param(QStringLiteral("Destination")).trimmed() != QLatin1String("Battlefield")) {
        return false;
    }
    const QString svar = line.param(QStringLiteral("ReplaceWith")).trimmed();
    const ScriptAbility body = ScriptAbility::parse(face.svars.value(svar));
    if (!svar.isEmpty() && body.isValid() && body.api == QLatin1String("StoreSVar") &&
        !line.has(QStringLiteral("Layer"))) {
        return parsePayLife(face, line, body, out);
    }
    if (svar.isEmpty() || !body.isValid() || body.kind != QLatin1String("DB")) {
        return false;
    }
    static const QSet<QString> commonKeys = {"ValidCard",         "Destination", "ReplaceWith",
                                             "ReplacementResult", "Description", "ActiveZones"};
    const QString layer = line.param(QStringLiteral("Layer")).trimmed();
    const QString subject = line.param(QStringLiteral("ValidCard")).trimmed();

    if ((body.api == QLatin1String("Sacrifice") || body.api == QLatin1String("Discard")) && layer.isEmpty() &&
        parsePayBefore(face, line, body, out)) {
        return true;
    }

    // "As this enters, sacrifice all <matching permanents>" (Sheltered Valley); the body then lets the card enter.
    if (body.api == QLatin1String("SacrificeAll") && layer.isEmpty()) {
        static const QSet<QString> sacAllKeys = {"ValidCards", "SubAbility", "SpellDescription", "StackDescription"};
        static const QSet<QString> moveKeys = {"Origin", "Destination", "Defined"};
        const ScriptAbility enter =
            ScriptAbility::parse(face.svars.value(body.param(QStringLiteral("SubAbility")).trimmed()));
        const QString selector = body.param(QStringLiteral("ValidCards")).trimmed();
        if (!detail::onlyKeys(line, commonKeys) || subject != QLatin1String("Card.Self") ||
            !detail::onlyKeys(body, sacAllKeys) || enter.api != QLatin1String("ChangeZone") ||
            !detail::onlyKeys(enter, moveKeys) ||
            enter.param(QStringLiteral("Origin")).trimmed() != QLatin1String("All") ||
            enter.param(QStringLiteral("Destination")).trimmed() != QLatin1String("Battlefield") ||
            enter.param(QStringLiteral("Defined")).trimmed() != QLatin1String("ReplacedCard") || selector.isEmpty() ||
            !selector.contains(QLatin1String("YouCtrl")) || !ValidSelector::parse(selector).isSupported()) {
            return false; // other shapes keep their `replacement:Moved.SacrificeAll` reason
        }
        out.kind = ReplacementSpec::EnterPrompt::Kind::Choice;
        out.svar = svar;
        out.sacrificeAll = selector;
        return true;
    }

    // Devour-like: the controller sacrifices any number of matching permanents and the card enters with counters
    // for each (Devouring Hellion, Shimatsu the Bloodcloaked).
    if (body.api == QLatin1String("Sacrifice") && layer.isEmpty()) {
        if (!detail::onlyKeys(line, commonKeys) || subject != QLatin1String("Card.Self")) {
            return false;
        }
        // Lands like Lotus Vale sacrifice on enter without being devour: no Optional$ / PutCounter follow-up, no claim.
        const ScriptAbility followUp =
            ScriptAbility::parse(face.svars.value(body.param(QStringLiteral("SubAbility")).trimmed()));
        if (body.param(QStringLiteral("Optional")).trimmed() != QLatin1String("True") ||
            followUp.api != QLatin1String("PutCounter")) {
            return false;
        }
        out.kind = ReplacementSpec::EnterPrompt::Kind::Devour;
        out.svar = svar;
        static const QSet<QString> sacKeys = {
            "Defined",  "Amount",     "SacValid",         "SacMessage",      "RememberSacrificed",
            "Optional", "SubAbility", "SpellDescription", "StackDescription"};
        if (!detail::onlyKeys(body, sacKeys) ||
            body.param(QStringLiteral("Defined")).trimmed() != QLatin1String("You") ||
            body.param(QStringLiteral("Optional")).trimmed() != QLatin1String("True") ||
            body.param(QStringLiteral("RememberSacrificed")).trimmed() != QLatin1String("True") ||
            body.param(QStringLiteral("SubAbility")).trimmed().isEmpty()) {
            out.reasons.append(QStringLiteral("etbdevour:shape"));
            return true;
        }
        const QString sacValid = body.param(QStringLiteral("SacValid")).trimmed();
        if (sacValid.isEmpty() || !ValidSelector::parse(sacValid).isSupported()) {
            out.reasons.append(QStringLiteral("etbdevour:sacvalid"));
            return true;
        }
        out.sacrificeSelector = sacValid;
        // Amount$ must be "any number of your permanents": an SVar of Count$Valid ...YouCtrl, never a fixed `Amount$
        // 1`.
        const QString amountVar = body.param(QStringLiteral("Amount")).trimmed();
        const QString amountExpr = face.svars.value(amountVar).trimmed();
        if (amountVar.isEmpty() || !amountExpr.startsWith(QLatin1String("Count$Valid")) ||
            !amountExpr.contains(QLatin1String("YouCtrl"))) {
            out.reasons.append(QStringLiteral("etbdevour:amount"));
            return true;
        }
        const ScriptAbility put =
            ScriptAbility::parse(face.svars.value(body.param(QStringLiteral("SubAbility")).trimmed()));
        static const QSet<QString> putKeys = {
            "Defined", "ETB", "CounterType", "CounterNum", "SubAbility", "SpellDescription", "StackDescription"};
        if (!put.isValid() || put.kind != QLatin1String("DB") || put.api != QLatin1String("PutCounter") ||
            !detail::onlyKeys(put, putKeys) ||
            put.param(QStringLiteral("Defined")).trimmed() != QLatin1String("Self") ||
            put.param(QStringLiteral("ETB")).trimmed() != QLatin1String("True") ||
            put.param(QStringLiteral("CounterType")).trimmed() != QLatin1String("P1P1")) {
            out.reasons.append(QStringLiteral("etbdevour:counters"));
            return true;
        }
        const QString num = face.svars.value(put.param(QStringLiteral("CounterNum")).trimmed()).trimmed();
        static const QRegularExpression times(QStringLiteral("^Count\\$RememberedSize/Times\\.(\\d{1,2})$"));
        const QRegularExpressionMatch m = times.match(num);
        if (num == QLatin1String("Remembered$Amount") || num == QLatin1String("Count$RememberedSize")) {
            out.perSacrifice = 1;
        } else if (m.hasMatch()) {
            out.perSacrifice = m.captured(1).toInt();
        } else {
            out.reasons.append(QStringLiteral("etbdevour:amount"));
            return true;
        }
        if (out.perSacrifice <= 0) {
            out.reasons.append(QStringLiteral("etbdevour:amount"));
            return true;
        }
        const QString cleanupName = put.param(QStringLiteral("SubAbility")).trimmed();
        if (!cleanupName.isEmpty()) {
            const ScriptAbility cleanup = ScriptAbility::parse(face.svars.value(cleanupName));
            static const QSet<QString> cleanupKeys = {"ClearRemembered", "SpellDescription", "StackDescription"};
            if (!cleanup.isValid() || cleanup.api != QLatin1String("Cleanup") ||
                !detail::onlyKeys(cleanup, cleanupKeys) ||
                cleanup.param(QStringLiteral("ClearRemembered")).trimmed() != QLatin1String("True")) {
                out.reasons.append(QStringLiteral("etbdevour:cleanup"));
            }
        }
        return true;
    }

    // Amplify-like: the controller reveals any number of matching cards from their hand and the card enters with
    // counters for each (`DB$ Reveal | AnyNumber$ True | RevealValid$ ... | RememberRevealed$ True` then PutCounter).
    if (body.api == QLatin1String("Reveal") && layer.isEmpty()) {
        if (!detail::onlyKeys(line, commonKeys) || subject != QLatin1String("Card.Self")) {
            return false;
        }
        const ScriptAbility followUp =
            ScriptAbility::parse(face.svars.value(body.param(QStringLiteral("SubAbility")).trimmed()));
        if (body.param(QStringLiteral("AnyNumber")).trimmed() != QLatin1String("True") ||
            followUp.api != QLatin1String("PutCounter")) {
            return false;
        }
        out.kind = ReplacementSpec::EnterPrompt::Kind::Reveal;
        out.svar = svar;
        static const QSet<QString> revealKeys = {"AnyNumber",  "RevealValid",      "RememberRevealed",
                                                 "SubAbility", "SpellDescription", "StackDescription"};
        const QString valid = body.param(QStringLiteral("RevealValid")).trimmed();
        if (!detail::onlyKeys(body, revealKeys) ||
            body.param(QStringLiteral("RememberRevealed")).trimmed() != QLatin1String("True") ||
            valid != QLatin1String("Card.sharesCreatureTypeWith") || !ValidSelector::parse(valid).isSupported()) {
            out.reasons.append(QStringLiteral("etbreveal:shape"));
            return true;
        }
        out.sacrificeSelector = valid;
        static const QSet<QString> putKeys = {
            "Defined", "ETB", "CounterType", "CounterNum", "SubAbility", "SpellDescription", "StackDescription"};
        if (!followUp.isValid() || followUp.kind != QLatin1String("DB") || !detail::onlyKeys(followUp, putKeys) ||
            followUp.param(QStringLiteral("Defined"), QStringLiteral("Self")).trimmed() != QLatin1String("Self") ||
            followUp.param(QStringLiteral("ETB")).trimmed() != QLatin1String("True") ||
            followUp.param(QStringLiteral("CounterType")).trimmed() != QLatin1String("P1P1") ||
            !followUp.param(QStringLiteral("SubAbility")).trimmed().isEmpty()) {
            out.reasons.append(QStringLiteral("etbreveal:counters"));
            return true;
        }
        const QString num = face.svars.value(followUp.param(QStringLiteral("CounterNum")).trimmed()).trimmed();
        static const QRegularExpression times(QStringLiteral("^Count\\$RememberedSize(?:/Times\\.(\\d{1,2}))?$"));
        const QRegularExpressionMatch m = times.match(num);
        if (!m.hasMatch()) {
            out.reasons.append(QStringLiteral("etbreveal:amount"));
            return true;
        }
        out.perSacrifice = m.captured(1).isEmpty() ? 1 : m.captured(1).toInt();
        if (out.perSacrifice <= 0) {
            out.reasons.append(QStringLiteral("etbreveal:amount"));
        }
        return true;
    }

    // "As this enters, choose a creature type" (Banner of Kinship): the same prompt `K:ETBReplacement:Other` asks, with
    // an optional `PutCounter | ETB$ True` that counts what the choice names. Any other follow-up stays manual.
    if (body.api == QLatin1String("ChooseType") && layer.isEmpty()) {
        if (!detail::onlyKeys(line, commonKeys) || subject != QLatin1String("Card.Self")) {
            return false;
        }
        static const QSet<QString> chooseKeys = {"Defined", "ETB", "Type", "AILogic", "SubAbility", "SpellDescription"};
        out.kind = ReplacementSpec::EnterPrompt::Kind::Choice;
        out.svar = svar;
        if (!detail::onlyKeys(body, chooseKeys)) {
            out.reasons.append(QStringLiteral("etbchoose:param"));
            return true;
        }
        if (body.param(QStringLiteral("Defined"), QStringLiteral("You")).trimmed() != QLatin1String("You") ||
            !ChooseSpec::parse(body, nullptr, &face.svars).reasons.isEmpty()) {
            out.reasons.append(QStringLiteral("etbchoose:choice"));
            return true;
        }
        const QString next = body.param(QStringLiteral("SubAbility")).trimmed();
        if (next.isEmpty()) {
            return true;
        }
        // "Then you may pay N life. If you don't, it enters tapped" (Multiversal Passage): the self-Tap follow-up the
        // enters-tapped path already asks, here after the choice. Any other Tap form (no cost, another cost or payer)
        // is refused with etbchoose:subability.
        const ScriptAbility tap = ScriptAbility::parse(face.svars.value(next));
        if (tap.isValid() && tap.kind == QLatin1String("DB") && tap.api == QLatin1String("Tap")) {
            static const QSet<QString> tapKeys = {"Defined", "ETB", "UnlessCost", "UnlessPayer"};
            static const QRegularExpression payLife(QStringLiteral("^PayLife<(\\d+)>$"));
            const QRegularExpressionMatch m = payLife.match(tap.param(QStringLiteral("UnlessCost")).trimmed());
            bool ok = false;
            const int amount = m.hasMatch() ? m.captured(1).toInt(&ok) : 0;
            // Defined and UnlessPayer must be written out; a missing one is not read as Self / You.
            if (!detail::onlyKeys(tap, tapKeys) || !ok || amount <= 0 || !tap.has(QStringLiteral("Defined")) ||
                !tap.has(QStringLiteral("UnlessPayer")) ||
                tap.param(QStringLiteral("Defined")).trimmed() != QLatin1String("Self") ||
                tap.param(QStringLiteral("ETB")).trimmed() != QLatin1String("True") ||
                tap.param(QStringLiteral("UnlessPayer")).trimmed() != QLatin1String("You")) {
                out.reasons.append(QStringLiteral("etbchoose:subability"));
                return true;
            }
            out.tapUnlessPayLife = amount;
            return true;
        }
        static const QSet<QString> putKeys = {"Defined", "ETB", "CounterType", "CounterNum"};
        const ScriptAbility put = ScriptAbility::parse(face.svars.value(next));
        const QString amount = face.svars.value(put.param(QStringLiteral("CounterNum")).trimmed()).trimmed();
        if (!put.isValid() || put.kind != QLatin1String("DB") || put.api != QLatin1String("PutCounter") ||
            !detail::onlyKeys(put, putKeys) ||
            put.param(QStringLiteral("Defined")).trimmed() != QLatin1String("Self") ||
            put.param(QStringLiteral("ETB")).trimmed() != QLatin1String("True") ||
            put.param(QStringLiteral("CounterType")).trimmed().isEmpty() ||
            !amount.startsWith(QLatin1String("Count$Valid ")) ||
            !ValidSelector::parse(amount.mid(QStringLiteral("Count$Valid ").size())).isSupported()) {
            out.reasons.append(QStringLiteral("etbchoose:subability"));
            return true;
        }
        out.chooseCounterType = put.param(QStringLiteral("CounterType")).trimmed();
        out.chooseCounterAmount = amount;
        return true;
    }

    // "As this enters, choose an opponent" (Canker Abomination): the controller picks a player the permanent keeps,
    // then `PutCounter | ETB$ True` counts what that player controls. Any other follow-up stays manual.
    if (body.api == QLatin1String("ChoosePlayer") && layer.isEmpty()) {
        if (!detail::onlyKeys(line, commonKeys) || subject != QLatin1String("Card.Self")) {
            return false;
        }
        static const QSet<QString> playerKeys = {"Defined", "Choices", "AILogic", "SubAbility", "SpellDescription"};
        out.kind = ReplacementSpec::EnterPrompt::Kind::Choice;
        out.svar = svar;
        if (!detail::onlyKeys(body, playerKeys) ||
            body.param(QStringLiteral("Defined"), QStringLiteral("You")).trimmed() != QLatin1String("You") ||
            !PlayerSpec::parse(body.param(QStringLiteral("Choices"))).isOpponentsOnly()) {
            out.reasons.append(QStringLiteral("etbchoose:player"));
            return true;
        }
        out.choosePlayer = true;
        const QString next = body.param(QStringLiteral("SubAbility")).trimmed();
        if (next.isEmpty()) {
            return true;
        }
        static const QSet<QString> putKeys = {"Defined", "ETB", "CounterType", "CounterNum"};
        const ScriptAbility put = ScriptAbility::parse(face.svars.value(next));
        const QString amount = face.svars.value(put.param(QStringLiteral("CounterNum")).trimmed()).trimmed();
        if (!put.isValid() || put.kind != QLatin1String("DB") || put.api != QLatin1String("PutCounter") ||
            !detail::onlyKeys(put, putKeys) ||
            put.param(QStringLiteral("Defined")).trimmed() != QLatin1String("Self") ||
            put.param(QStringLiteral("ETB")).trimmed() != QLatin1String("True") ||
            put.param(QStringLiteral("CounterType")).trimmed().isEmpty() ||
            !amount.startsWith(QLatin1String("Count$Valid ")) ||
            !ValidSelector::parse(amount.mid(QStringLiteral("Count$Valid ").size())).isSupported()) {
            out.reasons.append(QStringLiteral("etbchoose:subability"));
            return true;
        }
        out.chooseCounterType = put.param(QStringLiteral("CounterType")).trimmed();
        out.chooseCounterAmount = amount;
        return true;
    }

    // Enters as a copy: a plain `Clone | Choices$ <selector>` on a Layer Copy Moved line (Protean Raider).
    if (body.api == QLatin1String("Clone") && layer == QLatin1String("Copy")) {
        QSet<QString> keys = commonKeys;
        keys.insert(QStringLiteral("Layer"));
        keys.insert(QStringLiteral("Optional"));
        keys.insert(QStringLiteral("CheckSVar"));
        if (!detail::onlyKeys(line, keys) || subject != QLatin1String("Card.Self")) {
            return false;
        }
        out.kind = ReplacementSpec::EnterPrompt::Kind::Copy;
        out.svar = svar;
        out.optional = line.param(QStringLiteral("Optional")).trimmed() == QLatin1String("True") ||
                       body.param(QStringLiteral("Optional")).trimmed() == QLatin1String("True");
        static const QSet<QString> cloneKeys = {
            "Choices",    "Optional",         "SpellDescription", "StackDescription", "ChoiceTitle",
            "AddTypes",   "AddKeywords",      "SetPower",         "SetToughness",     "NonLegendary",
            "SetColor",   "SetCreatureTypes", "RemoveCardTypes",  "RemoveSubTypes",   "IntoPlayTapped",
            "ChoiceZone", "NewName",          "AddSVars"};
        if (!detail::onlyKeys(body, cloneKeys)) {
            out.reasons.append(QStringLiteral("etbcopy:param"));
        }
        const QString choices = body.param(QStringLiteral("Choices")).trimmed();
        if (choices.isEmpty() || !ValidSelector::parse(choices).isSupported()) {
            out.reasons.append(QStringLiteral("etbcopy:choices"));
        }
        if (!body.param(QStringLiteral("Defined")).trimmed().isEmpty() ||
            !body.param(QStringLiteral("CloneTarget")).trimmed().isEmpty() ||
            !body.param(QStringLiteral("ValidTgts")).trimmed().isEmpty() ||
            !body.param(QStringLiteral("Duration")).trimmed().isEmpty()) {
            out.reasons.append(QStringLiteral("etbcopy:shape"));
        }
        const QString check = line.param(QStringLiteral("CheckSVar")).trimmed();
        if (!check.isEmpty()) {
            out.checkSvar = check;
            const QString expr = face.svars.value(check).trimmed();
            if (expr.isEmpty() || !CountExpr::parse(expr, face.svars).isSupported()) {
                out.reasons.append(QStringLiteral("etbcopy:checksvar"));
            }
        }
        return true;
    }

    // Enters as one of two forms picked by an uncalled coin flip (Molten Sentry): heads and tails each a self-Clone.
    if (body.api == QLatin1String("FlipCoin") && layer == QLatin1String("Copy")) {
        QSet<QString> keys = commonKeys;
        keys.insert(QStringLiteral("Layer"));
        static const QSet<QString> flipKeys = {"NoCall", "HeadsSubAbility", "TailsSubAbility", "SpellDescription",
                                               "StackDescription"};
        if (!detail::onlyKeys(line, keys) || subject != QLatin1String("Card.Self") ||
            !detail::onlyKeys(body, flipKeys) ||
            body.param(QStringLiteral("NoCall")).trimmed() != QLatin1String("True")) {
            return false;
        }
        out.kind = ReplacementSpec::EnterPrompt::Kind::Choice;
        out.svar = svar;
        out.coinFlip = true;
        for (const char *key : {"HeadsSubAbility", "TailsSubAbility"}) {
            const QString name = body.param(QString::fromLatin1(key)).trimmed();
            if (isSelfCloneForm(ScriptAbility::parse(face.svars.value(name)))) {
                out.choices.append(name);
            } else {
                out.reasons.append(QStringLiteral("etbflip:branch"));
            }
        }
        return true;
    }

    // Enters as a choice of forms: `GenericChoice | Choices$ <SVar,...>` where each SVar clones the card onto
    // itself with P/T, keyword or type changes (Primal Clay, Aquamorph Entity, Primal Plasma).
    // Riot: the same line without a Layer, where every branch gives the card a counter or haste as it enters
    // (`DB$ PutCounter | Defined$ Self | ETB$ True` or `DB$ Animate | Defined$ Self | Keywords$ Haste | Duration$
    // Permanent`).
    if (body.api == QLatin1String("GenericChoice") && (layer == QLatin1String("Copy") || layer.isEmpty())) {
        QSet<QString> keys = commonKeys;
        keys.insert(QStringLiteral("Layer"));
        if (!detail::onlyKeys(line, keys) || subject != QLatin1String("Card.Self")) {
            return false;
        }
        const bool grants = layer.isEmpty();
        const QStringList branchNames =
            body.param(QStringLiteral("Choices")).split(QLatin1Char(','), Qt::SkipEmptyParts);
        if (grants) {
            for (const QString &raw : branchNames) {
                const ScriptAbility b = ScriptAbility::parse(face.svars.value(raw.trimmed()));
                if (!b.isValid() || b.kind != QLatin1String("DB") ||
                    (b.api != QLatin1String("PutCounter") && b.api != QLatin1String("Animate") &&
                     b.api != QLatin1String("Pump"))) {
                    return false;
                }
            }
            if (branchNames.isEmpty()) {
                return false;
            }
        }
        out.kind = ReplacementSpec::EnterPrompt::Kind::Choice;
        out.svar = svar;
        static const QSet<QString> choiceKeys = {"Choices", "Defined", "ChoicePrompt", "SpellDescription",
                                                 "StackDescription"};
        // KW-TRIBUTE: `Defined$ Opponent` is the opponent the controller chose answering instead of the controller.
        const QString chooser = body.param(QStringLiteral("Defined")).trimmed();
        out.opponentChooses = PlayerSpec::parse(chooser).isOpponentsOnly();
        if (!detail::onlyKeys(body, choiceKeys) || (chooser != QLatin1String("You") && !out.opponentChooses)) {
            out.reasons.append(QStringLiteral("etbchoice:shape"));
            return true;
        }
        const QStringList names = body.param(QStringLiteral("Choices")).split(QLatin1Char(','), Qt::SkipEmptyParts);
        for (const QString &raw : names) {
            const QString name = raw.trimmed();
            const ScriptAbility branch = ScriptAbility::parse(face.svars.value(name));
            if (grants) {
                if (!parseEnterGrantBranch(branch)) {
                    out.reasons.append(QStringLiteral("etbchoice:branch"));
                    continue;
                }
                out.choices.append(name);
                continue;
            }
            if (!isSelfCloneForm(branch)) {
                out.reasons.append(QStringLiteral("etbchoice:branch"));
                continue;
            }
            out.choices.append(name);
        }
        if (out.choices.size() < 2) {
            out.reasons.append(QStringLiteral("etbchoice:choices"));
        }
        return true;
    }
    return false;
}

/// Self enters-tapped (unconditional, with or without literal counters, conditional on battlefield/opponents/life, or
/// unless pay life) and self doesn't-untap. Every key must be understood (or ignored); other sub-abilities, reveal
/// costs and other ReplaceWith bodies stay Unsupported.
ReplacementSpec::Kind classifyApplied(const CardFace &face,
                                      const ScriptAbility &r,
                                      ReplacementSpec::EnterTapped &enterTapped,
                                      ReplacementSpec::CounterGrant &counterGrant)
{
    if (r.kind != QLatin1String("Event") ||
        r.param(QStringLiteral("ValidCard")).trimmed() != QLatin1String("Card.Self")) {
        return ReplacementSpec::Unsupported;
    }
    if (r.api == QLatin1String("Untap")) {
        static const QSet<QString> keys = {"ValidCard", "ValidStepTurnToController", "Layer"};
        if (detail::onlyKeys(r, keys) &&
            r.param(QStringLiteral("ValidStepTurnToController")).trimmed() == QLatin1String("You") &&
            r.param(QStringLiteral("Layer")).trimmed() == QLatin1String("CantHappen")) {
            return ReplacementSpec::SelfDoesntUntap;
        }
        return ReplacementSpec::Unsupported;
    }
    if (r.api == QLatin1String("Counter")) {
        static const QSet<QString> keys = {"ValidCard", "ValidSA", "Layer", "ActiveZones"};
        const bool gateKeys = [&r]() {
            for (const auto &[key, value] : r.params) {
                if (!StaticCondition::isGateKey(key) && key != QLatin1String("Secondary") && !keys.contains(key) &&
                    !isIgnoredParam(key)) {
                    return false;
                }
            }
            return true;
        }();
        if (gateKeys && r.param(QStringLiteral("ValidCard")).trimmed() == QLatin1String("Card.Self") &&
            r.param(QStringLiteral("ValidSA")).trimmed() == QLatin1String("Spell") &&
            r.param(QStringLiteral("Layer")).trimmed() == QLatin1String("CantHappen") &&
            (r.param(QStringLiteral("ActiveZones")).trimmed().isEmpty() ||
             r.param(QStringLiteral("ActiveZones")).trimmed() == QLatin1String("Battlefield"))) {
            StaticCondition condition = StaticCondition::parseParams(r);
            if (condition.conditional && !condition.isSupported()) {
                return ReplacementSpec::Unsupported;
            }
            counterGrant.condition = condition;
            return ReplacementSpec::SelfCantBeCountered;
        }
        return ReplacementSpec::Unsupported;
    }
    if (r.api != QLatin1String("Moved")) {
        return ReplacementSpec::Unsupported;
    }
    static const QSet<QString> keys = {"ValidCard",   "Destination", "ReplacementResult",
                                       "ReplaceWith", "Origin",      "ValidCause"};
    const QString result = r.param(QStringLiteral("ReplacementResult"), QStringLiteral("Updated")).trimmed();
    const QString body = face.svars.value(r.param(QStringLiteral("ReplaceWith")).trimmed());
    if (!detail::onlyKeys(r, keys) ||
        r.param(QStringLiteral("Destination")).trimmed() != QLatin1String("Battlefield") ||
        result != QLatin1String("Updated") || body.isEmpty()) {
        return ReplacementSpec::Unsupported;
    }
    enterTapped.causes.clear();
    for (const QString &raw : r.param(QStringLiteral("ValidCause")).split(QLatin1Char(','), Qt::SkipEmptyParts)) {
        enterTapped.causes.append(raw.trimmed());
    }
    const ScriptAbility tap = ScriptAbility::parse(body);
    const QString defined = tap.param(QStringLiteral("Defined"), QStringLiteral("Self")).trimmed();
    if (!tap.isValid() || tap.kind != QLatin1String("DB") || tap.api != QLatin1String("Tap") ||
        tap.param(QStringLiteral("ETB")).trimmed() != QLatin1String("True") ||
        (defined != QLatin1String("Self") && defined != QLatin1String("ReplacedCard"))) {
        return ReplacementSpec::Unsupported;
    }
    static const QSet<QString> plainTapKeys = {"Defined", "ETB"};
    if (detail::onlyKeys(tap, plainTapKeys)) {
        enterTapped.mode = ReplacementSpec::EnterTapped::Unconditional;
        return ReplacementSpec::SelfEntersTapped;
    }
    static const QSet<QString> counterTapKeys = {"Defined", "ETB", "SubAbility"};
    if (tap.has(QStringLiteral("SubAbility")) && detail::onlyKeys(tap, counterTapKeys) &&
        !r.has(QStringLiteral("Origin")) && !r.has(QStringLiteral("ValidCause")) &&
        parseEntryCounters(face, tap.param(QStringLiteral("SubAbility")), enterTapped)) {
        enterTapped.mode = ReplacementSpec::EnterTapped::Unconditional;
        return ReplacementSpec::SelfEntersTapped;
    }
    static const QSet<QString> presentTapKeys = {"Defined", "ETB", "ConditionPresent", "ConditionCompare"};
    if (tap.has(QStringLiteral("ConditionPresent")) && detail::onlyKeys(tap, presentTapKeys)) {
        const QString present = tap.param(QStringLiteral("ConditionPresent")).trimmed();
        const ValidSelector selector = ValidSelector::parse(present);
        ConditionCompare cmp;
        const bool cmpOk = tap.has(QStringLiteral("ConditionCompare"))
                               ? parseLiteralCompare(tap.param(QStringLiteral("ConditionCompare")), cmp)
                               : true; // Forge default: GE1
        if (!present.isEmpty() && selector.isSupported() && cmpOk) {
            enterTapped.mode = ReplacementSpec::EnterTapped::ConditionPresent;
            enterTapped.selector = selector;
            enterTapped.compare = cmp;
            return ReplacementSpec::SelfEntersTapped;
        }
        return ReplacementSpec::Unsupported;
    }
    static const QSet<QString> turnTapKeys = {"Defined", "ETB", "ConditionPlayerTurn"};
    if (tap.has(QStringLiteral("ConditionPlayerTurn")) && detail::onlyKeys(tap, turnTapKeys)) {
        // "enters tapped if it's not your turn"; the `True` form ("only on your turn") has no card and stays manual.
        if (tap.param(QStringLiteral("ConditionPlayerTurn")).trimmed() == QLatin1String("False")) {
            enterTapped.mode = ReplacementSpec::EnterTapped::ConditionNotYourTurn;
            return ReplacementSpec::SelfEntersTapped;
        }
        return ReplacementSpec::Unsupported;
    }
    static const QSet<QString> svarTapKeys = {"Defined", "ETB", "ConditionCheckSVar", "ConditionSVarCompare"};
    if (tap.has(QStringLiteral("ConditionCheckSVar")) && tap.has(QStringLiteral("ConditionSVarCompare")) &&
        detail::onlyKeys(tap, svarTapKeys)) {
        const QString svarName = tap.param(QStringLiteral("ConditionCheckSVar")).trimmed();
        const QString svarExpr = face.svars.value(svarName).trimmed();
        ConditionCompare cmp;
        if (!parseLiteralCompare(tap.param(QStringLiteral("ConditionSVarCompare")), cmp)) {
            return ReplacementSpec::Unsupported;
        }
        if (svarExpr == QLatin1String("PlayerCountOpponents$Amount")) {
            enterTapped.mode = ReplacementSpec::EnterTapped::ConditionOpponents;
            enterTapped.compare = cmp;
            return ReplacementSpec::SelfEntersTapped;
        }
        if (svarExpr == QLatin1String("PlayerCountPlayers$LowestLifeTotal")) {
            enterTapped.mode = ReplacementSpec::EnterTapped::ConditionLowestLife;
            enterTapped.compare = cmp;
            return ReplacementSpec::SelfEntersTapped;
        }
        int startingValue = 0;
        int otherwiseValue = 0;
        bool usesYourTurns = false;
        if (parseStartingPlayerTurns(face, svarExpr, usesYourTurns, startingValue, otherwiseValue)) {
            enterTapped.mode = ReplacementSpec::EnterTapped::ConditionStartingPlayerTurns;
            enterTapped.compare = cmp;
            enterTapped.startingValue = startingValue;
            enterTapped.otherwiseValue = otherwiseValue;
            enterTapped.usesYourTurns = usesYourTurns;
            return ReplacementSpec::SelfEntersTapped;
        }
        // Any other expression the count expressions read (Starting Town's Count$Compare over YourTurns) is
        // evaluated on entry by the server. Only what the entry board lists is accepted: no library cards, no
        // target or trigger objects, and no individual hand cards (only hand sizes are known).
        const CountExpr expr = CountExpr::parseAmount(svarExpr, face.svars);
        const bool readableAtEntry =
            expr.isSupported() && !expr.usesLibraryCards() && !expr.usesTarget() && !expr.usesTriggeredCard() &&
            !expr.usesTriggeredAttacker() && !expr.usesTriggeredSpell() && !expr.usesTriggeredPlayer() &&
            !expr.usesTriggeredTargetPlayer() && expr.usesTriggeredPlayerCounts().isEmpty() &&
            expr.usesTriggeredObjects().isEmpty() && !expr.usesChosenColor() && !expr.usesParentTarget() &&
            !svarExpr.contains(QLatin1String("ValidHand")) && !svarExpr.contains(QLatin1String("ChosenNumber"));
        if (readableAtEntry) {
            enterTapped.mode = ReplacementSpec::EnterTapped::ConditionSVar;
            enterTapped.checkSvar = svarName;
            enterTapped.compare = cmp;
            return ReplacementSpec::SelfEntersTapped;
        }
        return ReplacementSpec::Unsupported;
    }
    static const QSet<QString> unlessTapKeys = {"Defined", "ETB", "UnlessCost", "UnlessPayer"};
    if (tap.has(QStringLiteral("UnlessCost")) && detail::onlyKeys(tap, unlessTapKeys)) {
        const QString payer = tap.param(QStringLiteral("UnlessPayer"), QStringLiteral("You")).trimmed();
        if (payer != QLatin1String("You")) {
            return ReplacementSpec::Unsupported;
        }
        static const QRegularExpression payLife(QStringLiteral("^PayLife<(\\d+)>$"));
        const QRegularExpressionMatch m = payLife.match(tap.param(QStringLiteral("UnlessCost")).trimmed());
        bool ok = false;
        const int amount = m.hasMatch() ? m.captured(1).toInt(&ok) : 0;
        if (ok && amount > 0) {
            enterTapped.mode = ReplacementSpec::EnterTapped::UnlessPayLife;
            enterTapped.payLife = amount;
            return ReplacementSpec::SelfEntersTapped;
        }
        // SNARL: `Reveal<1/Type;Type[/description]>`: reveal one hand card of one of the listed types.
        static const QRegularExpression reveal(QStringLiteral("^Reveal<1/([^/>]+)(?:/[^>]*)?>$"));
        const QRegularExpressionMatch rm = reveal.match(tap.param(QStringLiteral("UnlessCost")).trimmed());
        if (rm.hasMatch()) {
            const ValidSelector selector =
                ValidSelector::parse(rm.captured(1).trimmed().replace(QLatin1Char(';'), QLatin1Char(',')));
            if (selector.isSupported()) {
                enterTapped.mode = ReplacementSpec::EnterTapped::UnlessReveal;
                enterTapped.selector = selector;
                return ReplacementSpec::SelfEntersTapped;
            }
        }
        // BEHOLD: `Behold<1/Type>` is "choose a Type you control or reveal a Type card from your hand" (CR 701.4):
        // the reveal-or-control question, which already offers both.
        static const QRegularExpression behold(QStringLiteral("^Behold<1/([^>]+)>$"));
        const QRegularExpressionMatch bm = behold.match(tap.param(QStringLiteral("UnlessCost")).trimmed());
        if (bm.hasMatch()) {
            const ValidSelector selector =
                ValidSelector::parse(bm.captured(1).trimmed().replace(QLatin1Char(';'), QLatin1Char(',')));
            if (selector.isSupported()) {
                enterTapped.mode = ReplacementSpec::EnterTapped::UnlessRevealOrControl;
                enterTapped.selector = selector;
                return ReplacementSpec::SelfEntersTapped;
            }
        }
        return ReplacementSpec::Unsupported;
    }
    return ReplacementSpec::Unsupported;
}

/// T6: one `ValidCause$` alternative, judged from what the server knows of the move. `LandAbility` is a land
/// entering from the hand (the only way a land play arrives here), `SpellAbility`/`Spell` a permanent spell from the
/// stack; a `MayPlaySource` cause (played through a may-play effect) and other cause nouns are not tracked.
static Match oneEnterCause(const QString &raw, const QString &fromZone, bool cardIsLand, bool causeControllerIsHolder)
{
    const QString cause = raw.trimmed();
    if (cause.isEmpty()) {
        return Match::No;
    }
    if (cause.contains(QLatin1String("MayPlaySource"))) {
        return Match::Unknown;
    }
    const bool land = cause.startsWith(QLatin1String("LandAbility"));
    const bool spell =
        !land && (cause.startsWith(QLatin1String("SpellAbility")) || cause.startsWith(QLatin1String("Spell")));
    if (!land && !spell) {
        return Match::Unknown;
    }
    // The cause's controller, when it names one: `YouCtrl`/`OppCtrl`, or `CastSa Spell.<who>`.
    int who = 0; // 0: anyone, 1: the holder's controller, 2: an opponent
    if (cause.contains(QLatin1String("YouCtrl")) || cause.contains(QLatin1String("Spell.You"))) {
        who = 1;
    } else if (cause.contains(QLatin1String("OppCtrl")) || cause.contains(QLatin1String("Spell.Opponent"))) {
        who = 2;
    }
    if ((who == 1 && !causeControllerIsHolder) || (who == 2 && causeControllerIsHolder)) {
        return Match::No;
    }
    if (land) {
        if (fromZone == QLatin1String("Hand")) {
            return cardIsLand ? Match::Yes : Match::No;
        }
        return fromZone.isEmpty() ? Match::Unknown : Match::No;
    }
    if (fromZone == QLatin1String("Stack")) {
        return Match::Yes;
    }
    return fromZone.isEmpty() ? Match::Unknown : Match::No;
}

/// F2-6: `DB$ Untap` in place of `DB$ Tap` is the "enter untapped" line (Gond Gate, Warp Speed, Horizon Explorer).
/// `Event$ Moved | ValidCard$ <selector> | Destination$ Battlefield | ReplaceWith$ <DB$ Tap | Defined$ ReplacedCard |
/// ETB$ True>` on a permanent or an Effect: everything matching enters tapped (Kismet, Orb of Dreams, Thalia,
/// Due Respect, Cone of Cold). `ActiveZones$` may be absent (an Effect's line, or a permanent's own line active
/// wherever it is), `Battlefield` or `Command` (a commander's line working from the command zone). `Origin$` and
/// `ValidCause$` are kept and matched against the move; the untap path never checks them (such a line stays manual).
bool parseEntersTappedLine(const CardFace &face,
                           const ScriptAbility &r,
                           ValidSelector &out,
                           bool &untaps,
                           ReplacementSpec::HolderState &holder,
                           bool &selfExile,
                           QStringList &causes)
{
    if (r.kind != QLatin1String("Event") || r.api != QLatin1String("Moved")) {
        return false;
    }
    static const QSet<QString> keys = {"ValidCard", "Destination", "ReplacementResult", "ReplaceWith", "ActiveZones",
                                       "IsPresent", "Origin",      "ValidCause"};
    const QString zones = r.param(QStringLiteral("ActiveZones")).trimmed();
    if (!detail::onlyKeys(r, keys) ||
        r.param(QStringLiteral("Destination")).trimmed() != QLatin1String("Battlefield") ||
        r.param(QStringLiteral("ReplacementResult"), QStringLiteral("Updated")).trimmed() != QLatin1String("Updated") ||
        (!zones.isEmpty() && zones != QLatin1String("Battlefield") && zones != QLatin1String("Command"))) {
        return false;
    }
    holder = ReplacementSpec::HolderState::Any;
    if (r.has(QStringLiteral("IsPresent"))) {
        const QString present = r.param(QStringLiteral("IsPresent")).trimmed();
        if (present == QLatin1String("Card.Self+tapped")) {
            holder = ReplacementSpec::HolderState::Tapped;
        } else if (present == QLatin1String("Card.Self+untapped")) {
            holder = ReplacementSpec::HolderState::Untapped;
        } else {
            return false;
        }
    }
    const ScriptAbility tap = ScriptAbility::parse(face.svars.value(r.param(QStringLiteral("ReplaceWith")).trimmed()));
    static const QSet<QString> tapKeys = {"Defined", "ETB", "SubAbility"};
    if (!tap.isValid() || tap.kind != QLatin1String("DB") ||
        (tap.api != QLatin1String("Tap") && tap.api != QLatin1String("Untap")) || !detail::onlyKeys(tap, tapKeys) ||
        tap.param(QStringLiteral("ETB")).trimmed() != QLatin1String("True") ||
        tap.param(QStringLiteral("Defined")).trimmed() != QLatin1String("ReplacedCard")) {
        return false;
    }
    selfExile = false;
    if (tap.has(QStringLiteral("SubAbility"))) {
        // The tail some printings spell out ("then exile this effect"): it only ends the Effect, which is read here
        // so the line counts as understood.
        const ScriptAbility exile =
            ScriptAbility::parse(face.svars.value(tap.param(QStringLiteral("SubAbility")).trimmed()));
        static const QSet<QString> exileKeys = {"Defined", "Origin", "Destination"};
        if (!exile.isValid() || exile.kind != QLatin1String("DB") || exile.api != QLatin1String("ChangeZone") ||
            !detail::onlyKeys(exile, exileKeys) ||
            exile.param(QStringLiteral("Defined")).trimmed() != QLatin1String("Self") ||
            exile.param(QStringLiteral("Origin")).trimmed() != QLatin1String("Command") ||
            exile.param(QStringLiteral("Destination")).trimmed() != QLatin1String("Exile")) {
            return false;
        }
        selfExile = true;
    }
    const ValidSelector selector = ValidSelector::parse(r.param(QStringLiteral("ValidCard")).trimmed());
    if (!selector.isSupported()) {
        return false;
    }
    untaps = tap.api == QLatin1String("Untap");
    causes = splitTrimmed(r.param(QStringLiteral("ValidCause")), QLatin1Char(','));
    if (untaps && (r.has(QStringLiteral("Origin")) || !causes.isEmpty())) {
        return false; // the untap path never checks where the card came from or how
    }
    out = selector;
    return true;
}

/// `Event$ Moved | ValidCard$ Card.Self | Destination$ Battlefield | ReplaceWith$ <SVar: DB$ LoseLife | LifeAmount$
/// <N or an SVar of Count$YourLifeTotal>>`: as the card enters, its controller loses that much life (Lich: "you lose
/// life equal to your life total"). Only the card's own line with no other keys is read.
bool parseEnterLoseLife(const CardFace &face, const ScriptAbility &r, ReplacementSpec::EnterLoseLife &out)
{
    static const QSet<QString> lineKeys = {"ValidCard",         "Destination", "ReplaceWith",
                                           "ReplacementResult", "Description", "ActiveZones"};
    if (r.kind != QLatin1String("Event") || r.api != QLatin1String("Moved") || !detail::onlyKeys(r, lineKeys) ||
        r.param(QStringLiteral("ValidCard")).trimmed() != QLatin1String("Card.Self") ||
        r.param(QStringLiteral("Destination")).trimmed() != QLatin1String("Battlefield")) {
        return false;
    }
    const ScriptAbility body = ScriptAbility::parse(face.svars.value(r.param(QStringLiteral("ReplaceWith")).trimmed()));
    static const QSet<QString> bodyKeys = {"LifeAmount", "Defined", "SpellDescription", "StackDescription"};
    if (!body.isValid() || body.kind != QLatin1String("DB") || body.api != QLatin1String("LoseLife") ||
        !detail::onlyKeys(body, bodyKeys)) {
        return false;
    }
    const QString who = body.param(QStringLiteral("Defined")).trimmed();
    if (!who.isEmpty() && who != QLatin1String("You")) {
        return false;
    }
    const QString amountText = body.param(QStringLiteral("LifeAmount")).trimmed();
    bool ok = false;
    const int fixed = amountText.toInt(&ok);
    if (ok && fixed > 0) {
        out.amount = fixed;
    } else if (face.svars.value(amountText).trimmed() == QLatin1String("Count$YourLifeTotal")) {
        out.allLife = true;
    } else {
        return false;
    }
    out.present = true;
    return true;
}

/// `Event$ Moved | ValidCard$ Card.Self | Destination$ Battlefield | Layer$ Control | ReplaceWith$ <SVar>` whose body
/// is `DB$ ChoosePlayer | Defined$ You | Choices$ Player.Opponent` followed by `DB$ ChangeZone | Origin$ All |
/// Destination$ Battlefield | Defined$ ReplacedCard | GainControl$ ChosenPlayer` and an optional
/// `DB$ Cleanup | ClearChosenPlayer$ True`: the permanent enters under an opponent's control of the controller's
/// choice.
bool parseEnterUnderChosenControl(const CardFace &face, const ScriptAbility &r)
{
    static const QSet<QString> lineKeys = {"ValidCard",         "Destination", "ReplaceWith", "Layer",
                                           "ReplacementResult", "Description", "ActiveZones"};
    if (r.kind != QLatin1String("Event") || r.api != QLatin1String("Moved") || !detail::onlyKeys(r, lineKeys) ||
        r.param(QStringLiteral("ValidCard")).trimmed() != QLatin1String("Card.Self") ||
        r.param(QStringLiteral("Destination")).trimmed() != QLatin1String("Battlefield") ||
        r.param(QStringLiteral("Layer")).trimmed() != QLatin1String("Control")) {
        return false;
    }
    const ScriptAbility choose =
        ScriptAbility::parse(face.svars.value(r.param(QStringLiteral("ReplaceWith")).trimmed()));
    static const QSet<QString> chooseKeys = {"Defined", "Choices", "ChoiceTitle", "AILogic", "SubAbility"};
    if (!choose.isValid() || choose.kind != QLatin1String("DB") || choose.api != QLatin1String("ChoosePlayer") ||
        !detail::onlyKeys(choose, chooseKeys) ||
        choose.param(QStringLiteral("Defined")).trimmed() != QLatin1String("You") ||
        choose.param(QStringLiteral("Choices")).trimmed() != QLatin1String("Player.Opponent")) {
        return false;
    }
    const ScriptAbility move =
        ScriptAbility::parse(face.svars.value(choose.param(QStringLiteral("SubAbility")).trimmed()));
    static const QSet<QString> moveKeys = {"Hidden", "Origin", "Destination", "Defined", "GainControl", "SubAbility"};
    if (!move.isValid() || move.kind != QLatin1String("DB") || move.api != QLatin1String("ChangeZone") ||
        !detail::onlyKeys(move, moveKeys) || move.param(QStringLiteral("Origin")).trimmed() != QLatin1String("All") ||
        move.param(QStringLiteral("Destination")).trimmed() != QLatin1String("Battlefield") ||
        move.param(QStringLiteral("Defined")).trimmed() != QLatin1String("ReplacedCard") ||
        move.param(QStringLiteral("GainControl")).trimmed() != QLatin1String("ChosenPlayer")) {
        return false;
    }
    // A face that also moves cards by an owner-defined player (`DefinedPlayer$ CardOwner`, Pendant of Prosperity) needs
    // owner-versus-controller handling the server does not have, so the whole face stays out.
    for (auto it = face.svars.cbegin(); it != face.svars.cend(); ++it) {
        const ScriptAbility other = ScriptAbility::parse(it.value());
        if (other.api == QLatin1String("ChangeZone") && other.has(QStringLiteral("DefinedPlayer"))) {
            return false;
        }
    }
    const QString tail = move.param(QStringLiteral("SubAbility")).trimmed();
    if (!tail.isEmpty()) {
        const ScriptAbility cleanup = ScriptAbility::parse(face.svars.value(tail));
        static const QSet<QString> cleanupKeys = {"ClearChosenPlayer"};
        if (!cleanup.isValid() || cleanup.api != QLatin1String("Cleanup") || !detail::onlyKeys(cleanup, cleanupKeys) ||
            cleanup.param(QStringLiteral("ClearChosenPlayer")).trimmed() != QLatin1String("True")) {
            return false;
        }
    }
    return true;
}

/// S2a2: `Event$ Moved | ValidCard$ Card.Self | Destination$ Battlefield | DayTime$ Neither | ReplaceWith$ <SVar:
/// DB$ DayTime | Value$ Day|Night>`: as the card enters, it becomes day (or night) if it is neither (Brimstone
/// Vandal, Firmament Sage, The Celestus). The line is the card's own and changes the game's day/night state.
bool parseEnterDayTime(const CardFace &face, const ScriptAbility &r, ReplacementSpec::EnterDayTime &out)
{
    if (r.kind != QLatin1String("Event") || r.api != QLatin1String("Moved")) {
        return false;
    }
    static const QSet<QString> keys = {"ValidCard", "Destination", "DayTime", "ReplaceWith", "ReplacementResult"};
    if (!detail::onlyKeys(r, keys) || r.param(QStringLiteral("ValidCard")).trimmed() != QLatin1String("Card.Self") ||
        r.param(QStringLiteral("Destination")).trimmed() != QLatin1String("Battlefield") ||
        r.param(QStringLiteral("DayTime")).trimmed() != QLatin1String("Neither") ||
        r.param(QStringLiteral("ReplacementResult"), QStringLiteral("Updated")).trimmed() != QLatin1String("Updated")) {
        return false;
    }
    const ScriptAbility body = ScriptAbility::parse(face.svars.value(r.param(QStringLiteral("ReplaceWith")).trimmed()));
    static const QSet<QString> bodyKeys = {"Value"};
    if (!body.isValid() || body.kind != QLatin1String("DB") || body.api != QLatin1String("DayTime") ||
        !detail::onlyKeys(body, bodyKeys)) {
        return false;
    }
    const QString value = body.param(QStringLiteral("Value")).trimmed();
    if (value == QLatin1String("Day")) {
        out.value = ReplacementSpec::EnterDayTime::Day;
    } else if (value == QLatin1String("Night")) {
        out.value = ReplacementSpec::EnterDayTime::Night;
    } else {
        return false;
    }
    out.present = true;
    return true;
}

/// Reads the subject of a Moved replacement: `ValidCard$`, or `ValidLKI$` (the card as it last existed) which names
/// the same card. A single alternative carrying the `Other` property means "every match except the holder".
/// `Card.CastSa Spell.MayPlaySource` is not a selector: it names a spell cast through a play permission, which the
/// move verdict judges against the cast's sources (CAST-VIA-MAYPLAY).
void readMovedSubject(const ScriptAbility &r,
                      bool &selfOnly,
                      ValidSelector &validCard,
                      bool &excludeHolder,
                      bool &ownerFilterOpponent,
                      QStringList &reasons,
                      bool &castMayPlay)
{
    const bool lki = r.has(QStringLiteral("ValidLKI"));
    if (lki && r.has(QStringLiteral("ValidCard"))) {
        reasons.append(QStringLiteral("param.ValidLKI"));
    }
    QString subject = r.param(lki ? QStringLiteral("ValidLKI") : QStringLiteral("ValidCard")).trimmed();
    // CAST-VIA-MAYPLAY: only a `ValidLKI$` names the spell's last-known state ("if a spell cast this way ...");
    // the LKI of a resolving spell is the spell itself, so the move verdict reads the cast's sources.
    // The `CastSa Spell.MayPlaySource` term is lifted out; whatever else the subject says (`Card.IsRemembered`) is read
    // by the general selector.
    if (lki) {
        const int dot = subject.indexOf(QLatin1Char('.'));
        if (dot >= 0 && !subject.contains(QLatin1Char(','))) {
            QStringList props = subject.mid(dot + 1).split(QLatin1Char('+'));
            if (props.removeAll(QStringLiteral("CastSa Spell.MayPlaySource")) > 0) {
                castMayPlay = true;
                if (subject.contains(QLatin1String("IsRemembered"))) {
                    // A stored grant for remembered cards carries no source permission to match the cast against
                    // (Radiant Scrollwielder, Quintorius, Loremaster): stays manual.
                    reasons.append(QStringLiteral("valid:MayPlaySource.IsRemembered"));
                }
                subject = props.isEmpty() ? subject.left(dot) : subject.left(dot + 1) + props.join(QLatin1Char('+'));
            }
        }
    }
    // A single alternative carrying the `Other` property ("another creature") is the global line minus the permanent
    // holding it; the server knows the holder, so it skips the holder itself. Several alternatives stay manual.
    if (subject.contains(QLatin1String("Other")) && !subject.contains(QLatin1Char(','))) {
        const int dot = subject.indexOf(QLatin1Char('.'));
        QStringList props = dot >= 0 ? subject.mid(dot + 1).split(QLatin1Char('+')) : QStringList();
        if (props.removeAll(QStringLiteral("Other")) > 0) {
            excludeHolder = true;
            subject = props.isEmpty() ? subject.left(dot) : subject.left(dot + 1) + props.join(QLatin1Char('+'));
        }
    }
    if (subject == QLatin1String("Card.Self")) {
        selfOnly = true;
    } else if (subject.isEmpty()) {
        reasons.append(QStringLiteral("valid:missing"));
    } else if (subject.contains(QLatin1String("Other"))) {
        reasons.append(QStringLiteral("valid:Other"));
    } else {
        validCard = ValidSelector::parse(subject);
        for (const QString &part : validCard.unsupported) {
            reasons.append(QStringLiteral("valid:") + part);
        }
        for (const QString &alt : subject.split(QLatin1Char(','))) {
            const int dot = alt.indexOf(QLatin1Char('.'));
            if (dot >= 0 && alt.mid(dot + 1).split(QLatin1Char('+')).contains(QStringLiteral("OppOwn"))) {
                ownerFilterOpponent = true;
            }
        }
    }
}

/// T5B: `Event$ Moved | [ActiveZones$ Battlefield] | [Origin$ ...] | [Destination$ ...] | ValidCard$/ValidLKI$
/// <selector> | Prevent$ True | Layer$ CantHappen`: the move can't happen (Grafdigger's Cage, Kunoros, Worms of the
/// Earth). `Layer$ CantHappen` without `Prevent$ True` is not this shape.
bool parseMovePrevention(const ScriptAbility &r, ReplacementSpec::MovePrevention &out)
{
    if (r.kind != QLatin1String("Event") || r.api != QLatin1String("Moved") ||
        r.param(QStringLiteral("Prevent")).trimmed() != QLatin1String("True") ||
        r.param(QStringLiteral("Layer")).trimmed() != QLatin1String("CantHappen") ||
        r.has(QStringLiteral("ReplaceWith"))) {
        return false;
    }
    static const QSet<QString> keys = {"Event",     "ActiveZones", "Origin",  "Destination",
                                       "ValidCard", "ValidLKI",    "Prevent", "Layer"};
    if (!detail::onlyKeys(r, keys)) {
        return false;
    }
    const QString zones = r.param(QStringLiteral("ActiveZones")).trimmed();
    if (!zones.isEmpty() && zones != QLatin1String("Battlefield")) {
        return false;
    }
    bool ownerFilterOpponent = false;
    bool castMayPlay = false;
    QStringList reasons;
    readMovedSubject(r, out.selfOnly, out.validCard, out.excludeHolder, ownerFilterOpponent, reasons, castMayPlay);
    if (castMayPlay) {
        reasons.append(QStringLiteral("valid:MayPlaySource")); // a prevention never reads a cast's permission
    }
    if (!reasons.isEmpty() || !out.validCard.isSupported()) {
        return false;
    }
    out.present = true;
    return true;
}

/// Describes `Event$ Moved | Destination$ Graveyard` lines whose ReplaceWith$ SVar is a
/// `DB$ ChangeZone | Defined$ ReplacedCard` with a fixed destination. Description only.
ReplacementSpec::Redirect parseRedirect(const CardFace &face, const ScriptAbility &r)
{
    ReplacementSpec::Redirect out;
    // DISCARD-LIBRARY: a discard replacement (Library of Leng) names no Destination$; it only concerns a card
    // discarded into the graveyard, which matchesMove narrows it to.
    const QString lineDestination = r.param(QStringLiteral("Destination")).trimmed();
    const bool discardOnly = r.param(QStringLiteral("Discard")).trimmed() == QLatin1String("True") &&
                             r.param(QStringLiteral("EffectOnly")).trimmed() == QLatin1String("True");
    if (r.api != QLatin1String("Moved") ||
        (!lineDestination.isEmpty() && lineDestination != QLatin1String("Graveyard")) ||
        (lineDestination.isEmpty() && !discardOnly)) {
        return out;
    }
    const QString body = face.svars.value(r.param(QStringLiteral("ReplaceWith")).trimmed());
    if (body.isEmpty()) {
        return out;
    }
    ScriptAbility change = ScriptAbility::parse(body);
    // Nephalia Academy shape: `DB$ Reveal | Defined$ You | RevealDefined$ ReplacedCard` ahead of the move.
    bool reveal = false;
    if (change.isValid() && change.kind == QLatin1String("DB") && change.api == QLatin1String("Reveal") &&
        change.param(QStringLiteral("Defined")).trimmed() == QLatin1String("You") &&
        change.param(QStringLiteral("RevealDefined")).trimmed() == QLatin1String("ReplacedCard")) {
        static const QSet<QString> revealKeys = {"Defined", "RevealDefined", "SubAbility"};
        for (const auto &[key, value] : change.params) {
            if (!revealKeys.contains(key) && !isIgnoredParam(key)) {
                return out;
            }
        }
        reveal = true;
        change = ScriptAbility::parse(face.svars.value(change.param(QStringLiteral("SubAbility")).trimmed()));
    }
    const QString dest = change.param(QStringLiteral("Destination")).trimmed();
    if (!change.isValid() || change.kind != QLatin1String("DB") || change.api != QLatin1String("ChangeZone") ||
        change.param(QStringLiteral("Defined")).trimmed() != QLatin1String("ReplacedCard") || dest.isEmpty()) {
        return out;
    }
    out.present = true;
    out.newDestination = dest;
    out.reveal = reveal;
    // DISCARD-BATTLEFIELD (Dodecapod, Loxodon Smiter): the card itself, in the hand, enters the battlefield instead.
    out.activeInHand = r.param(QStringLiteral("ActiveZones")).trimmed() == QLatin1String("Hand");

    static const QSet<QString> lineKeys = {"Event",      "ValidCard",   "ValidLKI",          "Destination",
                                           "Origin",     "ReplaceWith", "ReplacementResult", "Discard",
                                           "EffectOnly", "Optional",    "ValidCause"};
    for (const auto &[key, value] : r.params) {
        if (key == QLatin1String("ActiveZones") && value.trimmed() == QLatin1String("Battlefield")) {
            continue; // the normal case for a permanent's own replacement effect
        }
        if (key == QLatin1String("ActiveZones") && out.activeInHand) {
            continue; // judged with the Battlefield destination below
        }
        if (!lineKeys.contains(key) && !isIgnoredParam(key)) {
            out.reasons.append(QStringLiteral("param.") + key);
        }
    }
    if (r.param(QStringLiteral("ReplacementResult"), QStringLiteral("Updated")).trimmed() != QLatin1String("Updated")) {
        out.reasons.append(QStringLiteral("param.ReplacementResult"));
    }
    static const QSet<QString> bodyKeys = {"Defined", "Destination",     "Origin",
                                           "Hidden",  "LibraryPosition", "NoShuffle"};
    const bool toBattlefield = dest == QLatin1String("Battlefield");
    for (const auto &[key, value] : change.params) {
        if (toBattlefield && (key == QLatin1String("WithCountersType") || key == QLatin1String("WithCountersAmount"))) {
            continue; // read below
        }
        if (!bodyKeys.contains(key) && !isIgnoredParam(key)) {
            out.reasons.append(QStringLiteral("body.") + key);
        }
    }
    if (toBattlefield) {
        // Only the card's own hand line against an opponent's effect discard (checked once the subject is read).
        out.enterBattlefield = true;
        const QString counterType = change.param(QStringLiteral("WithCountersType")).trimmed();
        const QString counterAmount = change.param(QStringLiteral("WithCountersAmount")).trimmed();
        if (counterType.isEmpty()) {
            if (!counterAmount.isEmpty()) {
                out.reasons.append(QStringLiteral("body.WithCountersAmount"));
            }
        } else {
            bool amountOk = true;
            int amount = 1;
            if (!counterAmount.isEmpty()) {
                amount = counterAmount.toInt(&amountOk);
            }
            if (counterType.contains(QLatin1Char(',')) || counterType.contains(QLatin1Char('$')) ||
                counterType.contains(QLatin1Char(' ')) || !amountOk || amount < 1) {
                out.reasons.append(QStringLiteral("body.WithCounters"));
            } else {
                out.counterType = counterType;
                out.counterAmount = amount;
            }
        }
    } else if (dest != QLatin1String("Exile") && dest != QLatin1String("Hand") && dest != QLatin1String("Library")) {
        out.reasons.append(QStringLiteral("destination.") + dest);
    }
    if (change.has(QStringLiteral("NoShuffle")) &&
        change.param(QStringLiteral("NoShuffle")).trimmed() != QLatin1String("True")) {
        out.reasons.append(QStringLiteral("body.NoShuffle"));
    }
    // DISCARD-LIBRARY (Library of Leng): "if an effect causes you to discard a card, you may put it on top of your
    // library instead of into your graveyard". Only that shape: an optional, effect-only discard replacement that
    // puts the card on top of the library. Every other Discard$ / EffectOnly$ / Optional$ use stays manual.
    const auto isTrue = [&r](const char *key) {
        return r.param(QString::fromLatin1(key)).trimmed() == QLatin1String("True");
    };
    out.effectDiscardOnly = isTrue("Discard") && isTrue("EffectOnly");
    out.optional = isTrue("Optional");
    for (const char *key : {"Discard", "EffectOnly", "Optional"}) {
        if (r.has(QString::fromLatin1(key)) && !isTrue(key)) {
            out.reasons.append(QStringLiteral("param.") + QString::fromLatin1(key));
        }
    }
    if (r.has(QStringLiteral("Discard")) != r.has(QStringLiteral("EffectOnly"))) {
        out.reasons.append(QStringLiteral("param.Discard")); // a cost discard, or EffectOnly outside a discard
    }
    if (dest == QLatin1String("Library")) {
        bool ok = false;
        const int pos = change.param(QStringLiteral("LibraryPosition"), QStringLiteral("0")).trimmed().toInt(&ok);
        if (ok && (pos == 0 || pos == -1)) {
            out.libraryPosition = pos;
        } else {
            out.reasons.append(QStringLiteral("body.LibraryPosition"));
        }
    } else if (change.has(QStringLiteral("LibraryPosition"))) {
        out.reasons.append(QStringLiteral("body.LibraryPosition"));
    }
    // Optional: only Library of Leng's shape. A mandatory effect-only discard line is read only when it enters the
    // card.
    if (out.optional ? (!out.effectDiscardOnly || dest != QLatin1String("Library") || out.libraryPosition != 0)
                     : (out.effectDiscardOnly && !out.enterBattlefield)) {
        out.reasons.append(QStringLiteral("param.Optional")); // other optional lines: the player's choice is not asked
    }

    if (r.has(QStringLiteral("ValidCause"))) {
        // "a spell or ability an opponent controls causes you to discard": only read on a discard line.
        out.opponentCauseOnly =
            r.param(QStringLiteral("ValidCause")).trimmed() == QLatin1String("SpellAbility.OppCtrl");
        if (!out.opponentCauseOnly || !out.effectDiscardOnly) {
            out.reasons.append(QStringLiteral("param.ValidCause"));
        }
    }
    if (out.reveal && !out.effectDiscardOnly) {
        out.reasons.append(QStringLiteral("body.Reveal")); // only the discard paths show the card
    }

    // REPLACE-MOVED: `ValidLKI$` (the card as it last existed on the battlefield) names the dying card like ValidCard$
    // does; the server judges the card before it leaves, so the two read the same. Both on one line stay manual.
    bool castMayPlay = false;
    readMovedSubject(r, out.selfOnly, out.validCard, out.excludeHolder, out.ownerFilterOpponent, out.reasons,
                     castMayPlay);
    if (castMayPlay) {
        out.reasons.append(QStringLiteral("valid:MayPlaySource")); // the redirect never reads a cast's permission
    }
    if (out.enterBattlefield != out.activeInHand ||
        (out.enterBattlefield &&
         (!out.selfOnly || !out.effectDiscardOnly || !out.opponentCauseOnly || out.optional || out.reveal))) {
        out.reasons.append(QStringLiteral("destination.Battlefield")); // only the card's own hand line is read
    }
    return out;
}

/// S2a1: the links of a Moved body after the move. `ReplacedCard` is the moved card, which the replacement body
/// planner names `Remembered`, and its controller is `ReplacedPlayer`. Returns a reason when a link cannot run there.
QString moveBodyFollowUps(const CardFace &face, const ScriptAbility &change, bool retiresEffect, QString &firstSvar)
{
    // Only APIs with a registered handler can run inside a replacement body (planReplacementBody plans each link).
    static const QSet<QString> apis = {"DelayedTrigger", "ImmediateTrigger", "Token",          "PutCounter",
                                       "Pump",           "Effect",           "AlterAttribute", "AddTurn",
                                       "ChangeZone",     "GainLife",         "Cleanup"};
    // The planner reads the face's SVars with these names rewritten to what a replacement body names.
    const QMap<QString, QString> svars = replacementBodySvars(face.svars);
    QString next = change.param(QStringLiteral("SubAbility")).trimmed();
    // The self-exile tail of a once-only Effect's body only ends the Effect: there is no link to run.
    if (retiresEffect && detail::isSelfExileTail(svars.value(next))) {
        next.clear();
    }
    firstSvar = next;
    return bodyFollowUpReason(svars, next, apis);
}

/// S2a1: see ReplacementSpec::MoveBody. `Event$ Moved` lines whose body is a single `DB$ ChangeZone` to Exile or
/// Library. A line about a card entering (`Destination$ Battlefield`) is read too when its body sends the card
/// elsewhere: the move verdict applies it where it can (a spell resolving) and refuses it elsewhere.
bool parseMoveBody(const CardFace &face, const ScriptAbility &r, ReplacementSpec::MoveBody &out)
{
    if (r.kind != QLatin1String("Event") || r.api != QLatin1String("Moved")) {
        return false;
    }
    static const QSet<QString> lineKeys = {"Event",
                                           "ValidCard",
                                           "ValidLKI",
                                           "Origin",
                                           "Destination",
                                           "ReplaceWith",
                                           "ReplacementResult",
                                           "ActiveZones",
                                           "Cycling",
                                           "ExcludeDestination",
                                           "EffectZone",
                                           "RetiresEffect",
                                           "Fizzle",
                                           "FoundSearchingLibrary"};
    if (!detail::onlyKeys(r, lineKeys)) {
        return false;
    }
    // FoundSearchingLibrary$ True (Opposition Agent): the line concerns only a card a library search found. The
    // move verdict matches it only when its caller says the move is a search's (never a draw, mill or scry).
    if (r.has(QStringLiteral("FoundSearchingLibrary"))) {
        if (r.param(QStringLiteral("FoundSearchingLibrary")).trimmed() != QLatin1String("True") ||
            r.param(QStringLiteral("Origin")).trimmed() != QLatin1String("Library")) {
            return false;
        }
        out.foundSearching = true;
    }
    // Fizzle$ False (Rod of Absorption): "the spell is exiled instead of going to the graveyard as it finishes
    // resolving". Only the resolve path moves a spell stack to graveyard without being countered or fizzled, and only
    // for a remembered spell going from the stack to the graveyard.
    if (r.has(QStringLiteral("Fizzle"))) {
        if (r.param(QStringLiteral("Fizzle")).trimmed() != QLatin1String("False") ||
            r.param(QStringLiteral("Origin")).trimmed() != QLatin1String("Stack") ||
            r.param(QStringLiteral("Destination")).trimmed() != QLatin1String("Graveyard") ||
            (r.param(QStringLiteral("ValidCard")).trimmed() != QLatin1String("Card.IsRemembered") &&
             r.param(QStringLiteral("ValidCard")).trimmed() != QLatin1String("Card.IsRemembered+YouOwn"))) {
            return false;
        }
        out.notFizzled = true;
    }
    // An Effect-held line may name the Command zone as where its source sits (Yawgmoth's Will and the like); only the
    // Effect that holds it decides when it is active, and the server reads it from there. A permanent's own line is
    // only read on the battlefield.
    const QString activeZones = r.param(QStringLiteral("ActiveZones")).trimmed();
    if (!activeZones.isEmpty() && activeZones != QLatin1String("Battlefield") &&
        activeZones != QLatin1String("Command")) {
        return false;
    }
    if (r.has(QStringLiteral("EffectZone")) &&
        r.param(QStringLiteral("EffectZone")).trimmed() != QLatin1String("Command")) {
        return false;
    }
    if (r.param(QStringLiteral("ReplacementResult"), QStringLiteral("Updated")).trimmed() != QLatin1String("Updated")) {
        return false;
    }
    // Cycling$ False: the line skips the card a cycling ability discarded (it is a cost, not an effect).
    if (r.has(QStringLiteral("Cycling"))) {
        if (r.param(QStringLiteral("Cycling")).trimmed() != QLatin1String("False")) {
            return false;
        }
        out.notCycled = true;
    }
    // ExcludeDestination$ Exile: "if it would leave the battlefield, exile it instead of anywhere else". A redirect
    // to where the card is already going changes nothing, so the exclusion needs no special case.
    if (r.has(QStringLiteral("ExcludeDestination")) &&
        r.param(QStringLiteral("ExcludeDestination")).trimmed() != QLatin1String("Exile")) {
        return false;
    }
    const ScriptAbility change =
        ScriptAbility::parse(face.svars.value(r.param(QStringLiteral("ReplaceWith")).trimmed()));
    static const QSet<QString> bodyKeys = {"Defined",
                                           "Destination",
                                           "Origin",
                                           "Hidden",
                                           "Reveal",
                                           "Shuffle",
                                           "NoShuffle",
                                           "LibraryPosition",
                                           "SubAbility",
                                           "RememberChanged",
                                           "WithCountersType",
                                           "WithCountersAmount",
                                           "ExiledWithEffectSource"};
    if (!change.isValid() || change.kind != QLatin1String("DB") || change.api != QLatin1String("ChangeZone") ||
        !detail::onlyKeys(change, bodyKeys) ||
        change.param(QStringLiteral("Defined")).trimmed() != QLatin1String("ReplacedCard")) {
        return false;
    }
    // ExiledWithEffectSource$ True: the exiled card is recorded as exiled with the Effect's source (the server writes
    // the link where the spell leaves the stack), and only for the spell leaving the stack to exile as it resolves.
    if (change.has(QStringLiteral("ExiledWithEffectSource"))) {
        if (change.param(QStringLiteral("ExiledWithEffectSource")).trimmed() != QLatin1String("True") ||
            change.param(QStringLiteral("Destination")).trimmed() != QLatin1String("Exile") || !out.notFizzled) {
            return false; // only the resolve path (`Fizzle$ False`) writes the link
        }
        out.exiledWithEffectSource = true;
    }
    // RememberChanged$: the moved card is the chain's Remembered card. Only meaningful with a follow-up link.
    if (change.has(QStringLiteral("RememberChanged"))) {
        if (change.param(QStringLiteral("RememberChanged")).trimmed() != QLatin1String("True") ||
            !change.has(QStringLiteral("SubAbility"))) {
            return false;
        }
        out.rememberChanged = true;
    }
    const QString dest = change.param(QStringLiteral("Destination")).trimmed();
    if (dest != QLatin1String("Exile") && dest != QLatin1String("Library") && dest != QLatin1String("Hand")) {
        return false;
    }
    const bool shuffle = change.param(QStringLiteral("Shuffle")).trimmed() == QLatin1String("True");
    const bool noShuffle = change.param(QStringLiteral("NoShuffle")).trimmed() == QLatin1String("True");
    if (change.has(QStringLiteral("Shuffle")) && !shuffle &&
        change.param(QStringLiteral("Shuffle")).trimmed() != QLatin1String("False")) {
        return false;
    }
    if (dest != QLatin1String("Library")) {
        if (shuffle || noShuffle || change.has(QStringLiteral("LibraryPosition"))) {
            return false; // a position or shuffle only means something for a library
        }
    } else if (shuffle) {
        out.libraryPosition = 0; // shuffled in: no fixed position
    } else {
        bool ok = false;
        const int pos = change.param(QStringLiteral("LibraryPosition"), QStringLiteral("0")).trimmed().toInt(&ok);
        if (!ok || (pos != 0 && pos != -1)) {
            return false;
        }
        out.libraryPosition = pos;
    }
    out.shuffle = shuffle;
    out.newDestination = dest;
    const QString bodyOrigin = change.param(QStringLiteral("Origin")).trimmed();
    out.fromZone = bodyOrigin == QLatin1String("All") ? QString() : bodyOrigin;

    // T8-003: `WithCountersType$` / `WithCountersAmount$`: the card keeps the counters where it lands. One literal
    // counter type (a dynamic type such as `EachFromSource` is a different body) and a literal amount (1 by default).
    const QString counterType = change.param(QStringLiteral("WithCountersType")).trimmed();
    const QString counterAmount = change.param(QStringLiteral("WithCountersAmount")).trimmed();
    if (counterType.isEmpty()) {
        if (!counterAmount.isEmpty()) {
            out.reasons.append(QStringLiteral("body.WithCountersAmount"));
        }
    } else {
        bool amountOk = true;
        int amount = 1;
        if (!counterAmount.isEmpty()) {
            amount = counterAmount.toInt(&amountOk);
        }
        const bool typeOk = dest == QLatin1String("Exile") && !counterType.contains(QLatin1Char(',')) &&
                            !counterType.contains(QLatin1Char('$')) && !counterType.contains(QLatin1Char(' ')) &&
                            !counterType.startsWith(QLatin1String("EACH"), Qt::CaseInsensitive);
        if (!typeOk || !amountOk || amount < 1) {
            out.reasons.append(QStringLiteral("body.WithCounters"));
        } else {
            out.counterType = counterType;
            out.counterAmount = amount;
        }
    }

    const QString followReason =
        moveBodyFollowUps(face, change, r.has(QStringLiteral("RetiresEffect")), out.followUpSvar);
    if (!followReason.isEmpty()) {
        out.reasons.append(followReason);
    }
    readMovedSubject(r, out.selfOnly, out.validCard, out.excludeHolder, out.ownerFilterOpponent, out.reasons,
                     out.castMayPlay);
    out.present = true;
    return true;
}

/// `Event$ AddCounter` lines whose ReplaceWith$ SVar is `DB$ ReplaceCounter` with a +1, doubling or -1 amount. Sets
/// @p out and returns true only when every key on the line and the body is understood.
bool parseCounterAmount(const CardFace &face,
                        const ScriptAbility &r,
                        const LineFilters &filters,
                        ReplacementSpec::CounterAmount &out)
{
    if (r.kind != QLatin1String("Event") || r.api != QLatin1String("AddCounter")) {
        return false;
    }
    // Read first: it also says which counters a line the server can't apply is not about.
    const QString effectOnly = r.param(QStringLiteral("EffectOnly")).trimmed();
    out.effectOnly = effectOnly == QLatin1String("True");
    static const QSet<QString> lineKeys = {"Event",       "ActiveZones", "ValidCard",   "ValidCounterType",
                                           "EffectOnly",  "ReplaceWith", "ValidSource", "ValidObject",
                                           "ValidPlayer", "Description", "Secondary"};
    // Exactly one of ValidCard$ (permanents), ValidObject$ (permanents and/or you) or ValidPlayer$ (players).
    const int subjects = int(r.has(QStringLiteral("ValidCard"))) + int(r.has(QStringLiteral("ValidObject"))) +
                         int(r.has(QStringLiteral("ValidPlayer")));
    if (!detail::onlyKeys(r, lineKeys) ||
        r.param(QStringLiteral("ActiveZones")).trimmed() != QLatin1String("Battlefield") || subjects != 1) {
        return false;
    }
    // REPLACE-QW-2: `ValidSource$ You` (Doc Samson, Lae'zel) or `Opponent` (Vorinclex, Halving Season) is the only
    // source filter read: the server passes who puts the counters. `ValidPlayer$ You` (Winding Constrictor) is the only
    // player filter.
    const auto isYouOrOpponent = [](const QStringList &words) {
        return words == QStringList{QStringLiteral("You")} || words == QStringList{QStringLiteral("Opponent")};
    };
    if ((r.has(QStringLiteral("ValidSource")) && !isYouOrOpponent(filters.sources)) ||
        (r.has(QStringLiteral("ValidPlayer")) && filters.players != QStringList{QStringLiteral("You")}) ||
        filters.players.contains(QStringLiteral("Opponent")) || (filters.cards && !filters.validCard.isSupported())) {
        return false;
    }
    if (!effectOnly.isEmpty() && effectOnly != QLatin1String("True")) {
        return false;
    }
    const QString body = face.svars.value(r.param(QStringLiteral("ReplaceWith")).trimmed());
    if (body.isEmpty()) {
        return false;
    }
    const ScriptAbility replace = ScriptAbility::parse(body);
    static const QSet<QString> bodyKeys = {"ValidCounterType", "ChooseCounter", "Amount", "ValidSource"};
    if (!replace.isValid() || replace.kind != QLatin1String("DB") || replace.api != QLatin1String("ReplaceCounter") ||
        !detail::onlyKeys(replace, bodyKeys) ||
        replace.param(QStringLiteral("ValidCounterType")).trimmed() !=
            r.param(QStringLiteral("ValidCounterType")).trimmed() ||
        // A source filter the body repeats must be the line's (the line's is what the server reads).
        (replace.has(QStringLiteral("ValidSource")) &&
         replace.param(QStringLiteral("ValidSource")).trimmed() != r.param(QStringLiteral("ValidSource")).trimmed())) {
        return false;
    }
    QString amount = replace.param(QStringLiteral("Amount")).trimmed();
    if (!amount.startsWith(QLatin1String("ReplaceCount$"))) {
        amount = face.svars.value(amount).trimmed(); // `Amount$ X` with `SVar:X:ReplaceCount$CounterNum/Plus.1`
    }
    if (amount == QLatin1String("ReplaceCount$CounterNum/Plus.1")) {
        out.mode = ReplacementSpec::CounterAmount::PlusOne;
    } else if (amount == QLatin1String("ReplaceCount$CounterNum/Twice")) {
        out.mode = ReplacementSpec::CounterAmount::Twice;
    } else if (amount == QLatin1String("ReplaceCount$CounterNum/Minus.1")) {
        out.mode = ReplacementSpec::CounterAmount::MinusOne;
    } else if (amount == QLatin1String("ReplaceCount$CounterNum/HalfDown")) {
        out.mode = ReplacementSpec::CounterAmount::HalfDown;
    } else if (amount == QLatin1String("ReplaceCount$CounterNum/HalfUp")) {
        out.mode = ReplacementSpec::CounterAmount::HalfUp;
    } else {
        return false;
    }
    return true;
}

/// The `TokenScript$ a,b` of a `Type$ ReplaceToken` body. False when it names none, or `Chosen` (Mirrormind Crown,
/// Esix: a copy of a chosen permanent, read by the copy branch).
bool parseReplaceScripts(const ScriptAbility &replace, QStringList &out)
{
    for (const QString &raw :
         replace.param(QStringLiteral("TokenScript")).split(QLatin1Char(','), Qt::SkipEmptyParts)) {
        const QString script = raw.trimmed();
        if (script.isEmpty() || script == QLatin1String("Chosen")) {
            return false;
        }
        out.append(script);
    }
    return !out.isEmpty();
}

/// The branches of a `DB$ GenericChoice | Choices$ a,b` body, each a `DB$ ReplaceToken | Type$ ReplaceToken`.
bool parseTokenChoices(const CardFace &face, const ScriptAbility &choice, ReplacementSpec::TokenAmount &out)
{
    static const QSet<QString> choiceKeys = {"Choices"};
    static const QSet<QString> branchKeys = {"Type", "TokenScript", "SpellDescription"};
    if (choice.kind != QLatin1String("DB") || !detail::onlyKeys(choice, choiceKeys)) {
        return false;
    }
    for (const QString &name : choice.param(QStringLiteral("Choices")).split(QLatin1Char(','), Qt::SkipEmptyParts)) {
        const ScriptAbility branch = ScriptAbility::parse(face.svars.value(name.trimmed()));
        QStringList scripts;
        if (!branch.isValid() || branch.kind != QLatin1String("DB") || branch.api != QLatin1String("ReplaceToken") ||
            !detail::onlyKeys(branch, branchKeys) ||
            branch.param(QStringLiteral("Type")).trimmed() != QLatin1String("ReplaceToken") ||
            !parseReplaceScripts(branch, scripts)) {
            return false;
        }
        const QString label = branch.param(QStringLiteral("SpellDescription")).trimmed();
        out.choices.append({label.isEmpty() ? name.trimmed() : label, scripts});
    }
    return out.choices.size() > 1;
}

/// DOUBLE-TOKEN: `Event$ CreateToken` lines whose ReplaceWith$ SVar is `DB$ ReplaceToken | Type$ Amount` (doubling,
/// `Amount$ Thrice`, `Amount$ HalfDown/HalfUp`) or `Type$ ReplaceToken | TokenScript$ a,b` ("instead create one of
/// each"). Sets @p out and returns true only when every key on the line and the body is understood.
bool parseTokenAmount(const CardFace &face, const ScriptAbility &r, ReplacementSpec::TokenAmount &out)
{
    if (r.kind != QLatin1String("Event") || r.api != QLatin1String("CreateToken")) {
        return false;
    }
    static const QSet<QString> lineKeys = {"Event",       "ActiveZones", "ValidToken",  "EffectOnly", "ReplaceWith",
                                           "Description", "Secondary",   "ValidPlayer", "Optional",   "IsPresent",
                                           "Layer",       "CheckSVar",   "SVarCompare", "PlayerTurn"};
    // t8-438a: an Effect's line (Crafty Cutpurse) lives in the Command zone; only a controller change is read there.
    const QString zones = r.param(QStringLiteral("ActiveZones")).trimmed();
    const bool commandZone = zones == QLatin1String("Command");
    if (!detail::onlyKeys(r, lineKeys) || (zones != QLatin1String("Battlefield") && !commandZone)) {
        return false;
    }
    if (r.has(QStringLiteral("PlayerTurn"))) {
        // "during your turn": the holder's controller is the active player.
        if (r.param(QStringLiteral("PlayerTurn")).trimmed() != QLatin1String("True") || commandZone) {
            return false;
        }
        out.playerTurn = true;
    }
    if (r.has(QStringLiteral("Optional"))) {
        if (r.param(QStringLiteral("Optional")).trimmed() != QLatin1String("True")) {
            return false;
        }
        out.optional = true;
    }
    if (r.has(QStringLiteral("IsPresent"))) {
        const QString present = r.param(QStringLiteral("IsPresent")).trimmed();
        if (present == QLatin1String("Card.Self+AttachedTo Creature")) {
            out.holderAttached = true; // Mirrormind Crown: only while the Equipment is attached to a creature
        } else if (present == QLatin1String("Card.Self+IsSolved")) {
            out.holderSolved = true;
        } else {
            return false;
        }
    }
    // t8-438b: "the first time each turn" is exactly `X = tokens you created this turn` compared to 0.
    if (r.has(QStringLiteral("CheckSVar")) || r.has(QStringLiteral("SVarCompare"))) {
        if (face.svars.value(r.param(QStringLiteral("CheckSVar")).trimmed()) !=
                QLatin1String("Count$ThisTurnEntered_Battlefield_Card.tokenCreated+YouOwn") ||
            r.param(QStringLiteral("SVarCompare")).trimmed() != QLatin1String("EQ0")) {
            return false;
        }
        out.oncePerTurn = true;
    }
    if (r.has(QStringLiteral("ValidPlayer"))) {
        const QString who = r.param(QStringLiteral("ValidPlayer")).trimmed();
        if (who == QLatin1String("You")) {
            out.playerYou = true;
        } else if (who == QLatin1String("Opponent")) {
            out.playerOpponent = true;
        } else {
            return false;
        }
    }
    const QString effectOnly = r.param(QStringLiteral("EffectOnly")).trimmed();
    if (!effectOnly.isEmpty() && effectOnly != QLatin1String("True")) {
        return false;
    }
    const QString body = face.svars.value(r.param(QStringLiteral("ReplaceWith")).trimmed());
    if (body.isEmpty()) {
        return false;
    }
    const ScriptAbility replace = ScriptAbility::parse(body);
    static const QSet<QString> bodyKeys = {"Type", "Amount", "TokenScript", "NewController", "ValidChoices"};
    const bool choice = replace.isValid() && replace.api == QLatin1String("GenericChoice");
    if (choice) {
        // Only a "you may" choice between token kinds: a choice that must be made has no card here.
        if (!out.optional || !parseTokenChoices(face, replace, out)) {
            return false;
        }
    } else if (!replace.isValid() || replace.kind != QLatin1String("DB") ||
               replace.api != QLatin1String("ReplaceToken") || !detail::onlyKeys(replace, bodyKeys)) {
        return false;
    }
    const QString type = choice ? QStringLiteral("GenericChoice") : replace.param(QStringLiteral("Type")).trimmed();
    // `Optional$` is asked only for a body that changes the tokens; `IsPresent$` is read only for an added token.
    if ((out.optional && !choice && type != QLatin1String("ReplaceToken")) ||
        (out.holderSolved && type != QLatin1String("AddToken"))) {
        return false;
    }
    // t8-438b: `TokenScript$ Chosen | ValidChoices$ Card.EquippedBy|EnchantedBy` is a copy of the one permanent the
    // holder is attached to (a single candidate, so only the "you may" is asked). Esix's pick among creatures is read
    // too (t8-438c: the server asks which one).
    const QString validChoices = replace.param(QStringLiteral("ValidChoices")).trimmed();
    const bool copyChosen = !choice && type == QLatin1String("ReplaceToken") &&
                            replace.param(QStringLiteral("TokenScript")).trimmed() == QLatin1String("Chosen");
    if (copyChosen) {
        if (!out.optional || !out.playerYou || out.holderSolved || commandZone || r.has(QStringLiteral("ValidToken")) ||
            r.param(QStringLiteral("Layer")).trimmed() != QLatin1String("Copy") ||
            !r.has(QStringLiteral("CheckSVar")) || validChoices.isEmpty()) {
            return false;
        }
        if (validChoices != QLatin1String("Card.EquippedBy") && validChoices != QLatin1String("Card.EnchantedBy")) {
            // t8-438c: Esix's pick among the matching permanents.
            out.copyPick = ValidSelector::parse(validChoices);
            if (!out.copyPick.isSupported()) {
                return false;
            }
            out.copyPicked = true;
        }
        out.copyOfAttached = true;
    } else if (!validChoices.isEmpty() || out.holderAttached || out.oncePerTurn) {
        return false;
    }
    const QString amount = replace.param(QStringLiteral("Amount")).trimmed();
    // `Layer$ Control` is read only with a controller change, and a controller change only with it.
    const bool controller = type == QLatin1String("ReplaceController");
    if ((r.has(QStringLiteral("Layer")) != (controller || copyChosen)) || (commandZone && !controller) ||
        (replace.has(QStringLiteral("NewController")) != controller)) {
        return false;
    }
    if (copyChosen) {
        if (!amount.isEmpty()) {
            return false;
        }
        out.factor = 1;
    } else if (controller) {
        // "created under your control instead": the holder's controller takes the tokens; nothing else is asked.
        if (out.optional || out.holderSolved || out.playerYou || out.playerOpponent || choice || !amount.isEmpty() ||
            replace.has(QStringLiteral("TokenScript")) ||
            r.param(QStringLiteral("Layer")).trimmed() != QLatin1String("Control") ||
            replace.param(QStringLiteral("NewController")).trimmed() != QLatin1String("You")) {
            return false;
        }
        out.factor = 1;
        out.controllerYou = true;
    } else if (type == QLatin1String("AddToken")) {
        // "those tokens plus an additional <token>": one extra batch per creation. Forge reads an omitted Amount$ as
        // "that many" (Chatterfang): addAmount 0.
        const QString script = replace.param(QStringLiteral("TokenScript")).trimmed();
        bool ok = true;
        const int n = amount.isEmpty() ? 0 : amount.toInt(&ok);
        if (script.isEmpty() || script.contains(QLatin1Char(',')) || !ok || n < 0 || (!amount.isEmpty() && n == 0)) {
            return false;
        }
        out.factor = 1;
        out.addScript = script;
        out.addAmount = n;
    } else if (type == QLatin1String("ReplaceToken")) {
        // "instead create one of each": every matching token becomes one of these scripts (Divine Visitation, Academy
        // Manufactor). A chosen script (Mirrormind Crown) needs the player's choice, so it stays manual; Esix's pick is
        // asked (t8-438c).
        if (!amount.isEmpty()) {
            return false;
        }
        if (!parseReplaceScripts(replace, out.replaceScripts)) {
            return false;
        }
        out.factor = 1;
    } else if (choice) {
        out.factor = 1;
    } else if (type != QLatin1String("Amount") || replace.has(QStringLiteral("TokenScript"))) {
        return false;
    } else if (amount.isEmpty() || amount == QLatin1String("Twice")) {
        out.factor = 2;
    } else if (amount == QLatin1String("Thrice")) {
        out.factor = 3;
    } else if (amount == QLatin1String("HalfDown")) {
        out.mode = ReplacementSpec::TokenAmount::HalfDown;
    } else if (amount == QLatin1String("HalfUp")) {
        out.mode = ReplacementSpec::TokenAmount::HalfUp;
    } else {
        return false;
    }
    // No ValidToken$: every token, whoever makes it.
    const QString subject =
        r.has(QStringLiteral("ValidToken")) ? r.param(QStringLiteral("ValidToken")).trimmed() : QStringLiteral("Card");
    if (subject.isEmpty() || subject.contains(QLatin1String("Remembered")) ||
        subject.contains(QLatin1String("Chosen"))) {
        return false;
    }
    out.validToken = ValidSelector::parse(subject);
    if (!out.validToken.isSupported()) {
        return false;
    }
    out.effectOnly = effectOnly == QLatin1String("True");
    return true;
}
/// FX-S4 "boon" idiom: an Effect remembers a resolving spell (`RememberObjects$ TriggeredCard`) and grants it
/// counters as it becomes a permanent. S2a2 widens the same shape to an Effect's source card
/// (`Card.EffectSource`), to a plain selector (`Creature.YouCtrl`), and to a computed `CounterNum$` the count
/// expressions read. Sets @p out and returns true only when every key on the line and the body is understood; a
/// trailing self-exile `SubAbility$` (the "then exile this effect" step some printings spell out) is only checked
/// here, since the server's own remembered-object bookkeeping (FX-S4) never matches the same card a second time
/// regardless of whether anything exiles the Effect.
bool parseRememberedCounters(const CardFace &face, const ScriptAbility &r, ReplacementSpec::RememberedCounters &out)
{
    if (r.kind != QLatin1String("Event") || r.api != QLatin1String("Moved") ||
        r.param(QStringLiteral("Destination")).trimmed() != QLatin1String("Battlefield") ||
        r.param(QStringLiteral("ReplacementResult"), QStringLiteral("Updated")).trimmed() != QLatin1String("Updated")) {
        return false;
    }
    static const QSet<QString> lineKeys = {"Event",       "ActiveZones",       "Origin",   "Destination", "ValidCard",
                                           "ReplaceWith", "ReplacementResult", "Secondary"};
    if (!detail::onlyKeys(r, lineKeys)) {
        return false;
    }
    const QString zones = r.param(QStringLiteral("ActiveZones")).trimmed();
    // A permanent's own line (`ActiveZones$ Battlefield`, "each other creature you control enters with ...") is judged
    // against the cards entering while it is on the battlefield; the Effect form is held in the command zone.
    if (!zones.isEmpty() && zones != QLatin1String("Command") && zones != QLatin1String("Battlefield")) {
        return false;
    }
    out.battlefieldHeld = zones == QLatin1String("Battlefield");
    const QString origin = r.param(QStringLiteral("Origin")).trimmed();
    if (!origin.isEmpty() && origin != QLatin1String("Stack")) {
        return false;
    }
    QString subject = r.param(QStringLiteral("ValidCard")).trimmed();
    const int dot = subject.indexOf(QLatin1Char('.'));
    const QString suffix = dot < 0 ? QString() : subject.mid(dot + 1);
    if (subject == QLatin1String("Remembered")) {
        // A bare `Remembered` is the shorthand of `Card.IsRemembered`: the card the Effect remembered.
        out.needsRemembered = true;
        subject = QStringLiteral("Card");
    } else if (suffix == QLatin1String("IsRemembered")) {
        out.needsRemembered = true;
        subject = subject.left(dot);
    } else if (suffix == QLatin1String("EffectSource")) {
        out.needsRemembered = false;
        out.effectSource = true;
        subject = subject.left(dot);
    } else {
        // Any other selector is judged against the entering card directly (it needs no remembered set).
        out.needsRemembered = false;
    }
    if (subject.isEmpty()) {
        return false;
    }
    if (subject.startsWith(QLatin1String("Card.Self"))) {
        return false; // the card's own line: parseSelfEnterCounters applies it
    }
    out.validCard = ValidSelector::parse(subject);
    if (!out.validCard.isSupported()) {
        return false;
    }
    const QString body = face.svars.value(r.param(QStringLiteral("ReplaceWith")).trimmed());
    if (body.isEmpty()) {
        return false;
    }
    const ScriptAbility put = ScriptAbility::parse(body);
    if (!parseEnterCounterBody(face, put, false, out)) {
        return false;
    }
    return true;
}

/// `Event$ Moved | ValidCard$ Card.Self[+props] | Destination$ Battlefield | ReplaceWith$ <SVar: DB$ PutCounter |
/// Defined$ Self | ETB$ True | CounterType[s]$ T[,T...] | CounterNum$ N [| SubAbility$ ...]>
/// [| ActiveZones$ Battlefield]`: the card enters with counters, and the follow-up links parseEnterFollowUp reads (a
/// conditional tap, a permanent Animate) apply with it.
bool parseSelfEnterCounters(const CardFace &face, const ScriptAbility &r, ReplacementSpec::RememberedCounters &out)
{
    if (r.kind != QLatin1String("Event") || r.api != QLatin1String("Moved") ||
        r.param(QStringLiteral("Destination")).trimmed() != QLatin1String("Battlefield") ||
        r.param(QStringLiteral("ReplacementResult"), QStringLiteral("Updated")).trimmed() != QLatin1String("Updated")) {
        return false;
    }
    static const QSet<QString> lineKeys = {"Event",       "ActiveZones",       "ValidCard", "Destination",
                                           "ReplaceWith", "ReplacementResult", "Secondary"};
    if (!detail::onlyKeys(r, lineKeys)) {
        return false;
    }
    const QString zones = r.param(QStringLiteral("ActiveZones")).trimmed();
    if (!zones.isEmpty() && zones != QLatin1String("Battlefield")) {
        return false;
    }
    const QString subject = r.param(QStringLiteral("ValidCard")).trimmed();
    if (subject != QLatin1String("Card.Self") && !subject.startsWith(QLatin1String("Card.Self+"))) {
        return false;
    }
    // `Card.Self+kicked` and the like: the props are judged against the entering card when the line is applied.
    const bool hasProps = subject != QLatin1String("Card.Self");
    if (hasProps) {
        out.validCard = ValidSelector::parse(subject);
        if (!out.validCard.isSupported()) {
            return false;
        }
        out.selfProps = true;
    }
    const ScriptAbility put = ScriptAbility::parse(face.svars.value(r.param(QStringLiteral("ReplaceWith")).trimmed()));
    if (!parseEnterCounterBody(face, put, true, out)) {
        return false;
    }
    // The conditional tap is decided with the other tap lines, which do not read these props.
    return !(hasProps && out.tapAfter);
}
} // namespace

bool ReplacementSpec::parseDayNightKeywordEnter(const CardFace &face, EnterDayTime &out)
{
    if (!DayNightKeywords::parse(face).daybound) {
        return false;
    }
    out.value = EnterDayTime::Day;
    out.present = true;
    return true;
}

/// A permanent's own `Prevent$ True` line gated by `IsPresent$` / `CheckSVar$`: the gate is kept in @p p.condition for
/// the server to measure. An Effect's line (no board to read it from) and an unmeasurable gate stay unsupported.
static void applyPreventionCondition(const CardFace &face, const ScriptAbility &r, ReplacementSpec::Prevention &p)
{
    if (!p.present || r.has(QStringLiteral("ReplaceWith"))) {
        return;
    }
    const StaticCondition condition = StaticCondition::parseParams(r);
    if (!condition.conditional) {
        return;
    }
    p.reasons.append(QStringLiteral("prevent:condition"));
    if (!condition.measurable(face.svars)) {
        p.permanentReasons.append(QStringLiteral("prevent:condition"));
        return;
    }
    p.condition = condition;
}

/// `Event$ DamageDone | Prevent$ True` with filters the selector code reads.
/// With @p amountForm the line is a `ReplaceWith$` damage amount change (DamageAmountLine) instead: no `Prevent$`, and
/// `ReplaceWith$` / `PreventionEffect$` are allowed keys. Only the filters are read; the caller reads the body.
/// With @p allowGate an amount-form line may carry `IsPresent$` / `CheckSVar$` keys; the caller then reads them.
static ReplacementSpec::Prevention
parsePrevention(const ScriptAbility &r, bool amountForm = false, bool allowGate = false)
{
    ReplacementSpec::Prevention out;
    if (r.kind != QLatin1String("Event") || r.api != QLatin1String("DamageDone")) {
        return out;
    }
    if (amountForm ? (!r.has(QStringLiteral("ReplaceWith")) || r.has(QStringLiteral("Prevent")))
                   : (r.param(QStringLiteral("Prevent")).trimmed() != QLatin1String("True") ||
                      r.has(QStringLiteral("ReplaceWith")))) {
        return out;
    }
    out.present = true;
    // `reasons` rule it out as an Effect's line, `perm` as a permanent's own line.
    QStringList &reasons = out.reasons;
    QStringList &perm = out.permanentReasons;
    static const QSet<QString> keys = {
        "Event",       "Prevent",    "IsCombat",          "ActiveZones",      "ValidSource", "ValidTarget",
        "Description", "Secondary",  "PlayerTurn",        "DamageAmount",     "Hellbent",    "RetiresEffect",
        "GainsLife",   "RedirectTo", "ReplacementResult", "RelativeToSource", "ValidCause",  "CauseIsSource"};
    for (const auto &[key, value] : r.params) {
        if (!keys.contains(key) && !((!amountForm || allowGate) && StaticCondition::isGateKey(key)) &&
            !(amountForm && (key == QLatin1String("ReplaceWith") || key == QLatin1String("PreventionEffect")))) {
            reasons.append(QStringLiteral("prevent:") + key);
            perm.append(QStringLiteral("prevent:") + key);
        }
    }
    // t8-831: `ValidCause$ Spell.IsTargeting Self | CauseIsSource$ True` (Bronze Horse): only damage whose source is a
    // spell that targets the line's holder. Only the pair is read, and only on a permanent's own line (an Effect has
    // no holder to be "Self"); any other ValidCause$ / CauseIsSource$ stays unsupported.
    if (r.has(QStringLiteral("ValidCause")) || r.has(QStringLiteral("CauseIsSource"))) {
        if (r.param(QStringLiteral("ValidCause")).trimmed() == QLatin1String("Spell.IsTargeting Self") &&
            r.param(QStringLiteral("CauseIsSource")).trimmed() == QLatin1String("True") &&
            !r.has(QStringLiteral("ValidSource"))) {
            out.spellTargetsHolder = true;
            reasons.append(QStringLiteral("prevent:ValidCause")); // an Effect's line has no holder to be targeted
        } else {
            reasons.append(QStringLiteral("prevent:ValidCause"));
            perm.append(QStringLiteral("prevent:ValidCause"));
        }
    }
    // "if they share a color": the victim card must share a colour with the source (the server compares both).
    if (r.has(QStringLiteral("RelativeToSource"))) {
        if (r.param(QStringLiteral("RelativeToSource")).trimmed() == QLatin1String("Creature.SharesColorWith") &&
            r.param(QStringLiteral("ValidTarget")).trimmed() == QLatin1String("Creature")) {
            out.sharesColorWithSource = true;
        } else {
            reasons.append(QStringLiteral("prevent:RelativeToSource"));
            perm.append(QStringLiteral("prevent:RelativeToSource"));
        }
        reasons.append(QStringLiteral("prevent:RelativeToSource")); // an Effect's line has no such check
    }
    // RX1: effectReplacementLine marks an Effect line whose self-exile tail it dropped.
    out.retiresEffect = r.param(QStringLiteral("RetiresEffect")).trimmed() == QLatin1String("True");
    if (out.retiresEffect) {
        perm.append(QStringLiteral("prevent:RetiresEffect")); // only an Effect's line retires anything
    }
    out.gainsLife = r.param(QStringLiteral("GainsLife")).trimmed() == QLatin1String("True");
    // RX2: a once-only Effect line gains life and retires; t8-487: a turn-long one (no tail) gains life on every
    // prevented amount and stays. Both are read; a permanent's own line never gains life.
    if (out.gainsLife && !out.retiresEffect) {
        perm.append(QStringLiteral("prevent:GainsLife"));
    }
    // RX3: effectReplacementLine marks an Effect line that deals the damage to a player instead.
    out.redirectTo = r.param(QStringLiteral("RedirectTo")).trimmed();
    if (!out.redirectTo.isEmpty()) {
        if (!out.retiresEffect || out.gainsLife ||
            (out.redirectTo != QLatin1String("You") && out.redirectTo != QLatin1String("ReplacedSourceController"))) {
            reasons.append(QStringLiteral("prevent:RedirectTo")); // only the once-only Effect line redirects
        }
        perm.append(QStringLiteral("prevent:RedirectTo"));
    }
    const QString zones = r.param(QStringLiteral("ActiveZones")).trimmed();
    // t5b-repl-prevent-filters: an Effect's line names the source permanent's zone (`Battlefield`) as often as its own
    // (`Command`), and a permanent's own line may sit on an emblem-like `Command` holder. Any other zone is not read.
    bool zonesRead = true;
    for (const QString &raw : zones.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
        const QString zone = raw.trimmed();
        zonesRead = zonesRead && (zone == QLatin1String("Battlefield") || zone == QLatin1String("Command"));
    }
    if (!zones.isEmpty() && !zonesRead) {
        reasons.append(QStringLiteral("prevent:ActiveZones"));
        perm.append(QStringLiteral("prevent:ActiveZones"));
    }
    const QString isCombat = r.param(QStringLiteral("IsCombat")).trimmed();
    if (isCombat == QLatin1String("True")) {
        out.combatOnly = true;
    } else if (isCombat == QLatin1String("False")) {
        out.nonCombatOnly = true;
    } else if (!isCombat.isEmpty()) {
        reasons.append(QStringLiteral("prevent:IsCombat"));
        perm.append(QStringLiteral("prevent:IsCombat"));
    }
    if (out.nonCombatOnly && !amountForm) {
        // An Effect's `IsCombat$ False` stays unread (the effect path never evaluated it).
        reasons.append(QStringLiteral("prevent:IsCombat"));
    }
    // DAMAGE-PARAMS-2: `PlayerTurn$ True` (the holder's controller's turn) and `DamageAmount$ <op><n>` are read by the
    // server's damage check, but only a permanent's own line uses them: an Effect's line stays unsupported.
    if (r.has(QStringLiteral("PlayerTurn"))) {
        if (r.param(QStringLiteral("PlayerTurn")).trimmed() == QLatin1String("True")) {
            out.playerTurn = true;
        } else {
            perm.append(QStringLiteral("prevent:PlayerTurn"));
        }
        reasons.append(QStringLiteral("prevent:PlayerTurn"));
    }
    // `Hellbent$ True` reads the holder's controller's hand, so only a permanent's own line applies it.
    if (r.has(QStringLiteral("Hellbent"))) {
        if (r.param(QStringLiteral("Hellbent")).trimmed() == QLatin1String("True")) {
            out.hellbent = true;
        } else {
            perm.append(QStringLiteral("prevent:Hellbent"));
        }
        reasons.append(QStringLiteral("prevent:Hellbent"));
    }
    if (r.has(QStringLiteral("DamageAmount"))) {
        static const QRegularExpression amountShape(QStringLiteral("^(LE|LT|GE|GT|EQ)(\\d+)$"));
        const QRegularExpressionMatch amount = amountShape.match(r.param(QStringLiteral("DamageAmount")).trimmed());
        if (amount.hasMatch()) {
            out.amountOp = amount.captured(1);
            out.amountN = amount.captured(2).toInt();
        } else {
            perm.append(QStringLiteral("prevent:DamageAmount"));
        }
        reasons.append(QStringLiteral("prevent:DamageAmount"));
    }
    // "Chosen" reads the choice the holder made (`Card.ChosenColor`); an Effect has none of its own to read.
    const auto holderRelative = [](const QString &text) {
        return text.contains(QLatin1String("Remembered")) || text.contains(QLatin1String("EffectSource"));
    };
    // t5b-repl-prevent-filters: `NamedCard` reads the chosen name of the card that holds the line. A permanent's own
    // line has that holder (factsOf passes it); an Effect's line does not.
    const auto namedCardForm = [](const QString &text) { return text.contains(QLatin1String("NamedCard")); };
    QString source = r.param(QStringLiteral("ValidSource")).trimmed();
    // The holder's own choice is passed to the damage check on its facts (CardFacts::sourceChosenColor / Type), so
    // `ChosenColor`, `ChosenType` / `IsNotChosenType` are read against the card whose script holds the line - an
    // Effect's line against its source card. A chosen card, player or controller is another mechanism.
    QString chosenCheck = source;
    static const QRegularExpression holderChosen(QStringLiteral("\\b(ChosenColor|ChosenType|IsNotChosenType)\\b"));
    chosenCheck.remove(holderChosen);
    if (chosenCheck.contains(QLatin1String("Chosen"))) {
        reasons.append(QStringLiteral("prevent:ValidSource"));
    }
    {
        // An emblem never deals damage the server automates (no emblem is a source on its board), so the `Emblem`
        // alternative of `Card,Emblem` only repeats what `Card` says for the sources that exist. `inZoneBattlefield`
        // only rules out a spell on the stack, which a creature or artifact type word already does.
        QStringList kept;
        for (const QString &raw : source.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
            QString alt = raw.trimmed();
            if (alt == QLatin1String("Emblem") || alt.startsWith(QLatin1String("Emblem."))) {
                continue;
            }
            // S5a: `Card.EffectSource` is the card holding an Effect's line, which the server passes as the line's
            // holder: read it as `Self` against that card. A permanent's own line has no effect source.
            if (alt.contains(QLatin1String("EffectSource"))) {
                alt.replace(QLatin1String("EffectSource"), QLatin1String("Self"));
                perm.append(QStringLiteral("prevent:ValidSource"));
            }
            const int dot = alt.indexOf(QLatin1Char('.'));
            if (dot > 0 && alt.left(dot) != QLatin1String("Card") && alt.left(dot) != QLatin1String("Permanent")) {
                QStringList props = alt.mid(dot + 1).split(QLatin1Char('+'));
                props.removeAll(QStringLiteral("inZoneBattlefield"));
                alt = props.isEmpty() ? alt.left(dot) : alt.left(dot) + QLatin1Char('.') + props.join(QLatin1Char('+'));
            }
            // "A red source" (`Card.RedSource`) is a damage source that is red; the selector reads the colour itself.
            alt = LineFilters::readColorSources(alt);
            // "A spell" as a damage source is a card that is on the stack.
            if (alt == QLatin1String("Spell")) {
                alt = QStringLiteral("Card.inZoneStack");
            } else if (alt.startsWith(QLatin1String("Spell."))) {
                alt = QStringLiteral("Card.inZoneStack+") + alt.mid(6);
            }
            kept.append(alt);
        }
        if (!kept.isEmpty()) {
            source = kept.join(QLatin1Char(','));
        }
    }
    // "A creature it's blocking" / "a creature blocking it": the holder's combat relation to the source, read from the
    // server's combat state. Only a lone alternative carries it, and an Effect has no holder to be in combat.
    if (!source.contains(QLatin1Char(','))) {
        const int dot = source.indexOf(QLatin1Char('.'));
        QStringList props = dot < 0 ? QStringList() : source.mid(dot + 1).split(QLatin1Char('+'));
        out.blockedByHolder = props.removeAll(QStringLiteral("blockedBySource")) > 0;
        out.blockingHolder = props.removeAll(QStringLiteral("blockingSource")) > 0;
        if (out.blockedByHolder || out.blockingHolder) {
            source =
                props.isEmpty() ? source.left(dot) : source.left(dot) + QLatin1Char('.') + props.join(QLatin1Char('+'));
            reasons.append(QStringLiteral("prevent:ValidSource"));
        }
    }
    if (!source.isEmpty()) {
        out.anySource = false;
        out.source = ValidSelector::parse(source);
        if (!out.source.isSupported() || holderRelative(source)) {
            reasons.append(QStringLiteral("prevent:ValidSource"));
            perm.append(QStringLiteral("prevent:ValidSource"));
        } else if (namedCardForm(source)) {
            reasons.append(QStringLiteral("prevent:ValidSource")); // no holder on an Effect's line to read the name
        } else if (source.contains(QLatin1String("Player")) ||
                   // `YouCtrl` / `YouDontCtrl` read against an Effect's controller as well as a permanent's.
                   QString(source)
                       .remove(QStringLiteral("YouCtrl"))
                       .remove(QStringLiteral("YouDontCtrl"))
                       .contains(QLatin1String("You"))) {
            reasons.append(QStringLiteral("prevent:ValidSource"));
            if (source.contains(QLatin1String("Player")) || source.startsWith(QLatin1String("You"))) {
                perm.append(QStringLiteral("prevent:ValidSource"));
            }
        }
    }
    const QString target = r.param(QStringLiteral("ValidTarget")).trimmed();
    if (!target.isEmpty()) {
        out.anyTarget = false;
        QStringList cards;
        for (const QString &raw : target.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
            QString alt = raw.trimmed();
            // S5a: `Card.EffectSource` is the card holding an Effect's line, which the server passes as the line's
            // holder: read it as `Self` against that card. A permanent's own line has no effect source.
            if (alt.contains(QLatin1String("EffectSource"))) {
                alt.replace(QLatin1String("EffectSource"), QLatin1String("Self"));
                perm.append(QStringLiteral("prevent:ValidTarget"));
            }
            if (alt == QLatin1String("You")) {
                out.targetYou = true;
            } else if (alt == QLatin1String("Player")) {
                out.targetPlayer = true;
            } else if (PlayerSpec::parse(alt).isOpponentsOnly()) {
                out.targetOpponent = true;
            } else if (alt == QLatin1String("Player.EnchantedBy")) {
                // The player the holder (a Curse) enchants: only a permanent's own line has one, so an Effect's line
                // keeps the reason. The server judges it in damageLineHits.
                out.targetEnchantedPlayer = true;
                reasons.append(QStringLiteral("prevent:ValidTarget"));
            } else if (alt == QLatin1String("Player.Chosen") || alt == QLatin1String("Permanent.ChosenCtrl")) {
                // t8-903 (Sawhorn Nemesis): the player the holder chose, or a permanent that player controls. Only a
                // permanent's own line has a choice to read; the server judges it in damageLineHits.
                (alt == QLatin1String("Player.Chosen") ? out.targetChosenPlayer : out.targetChosenCtrl) = true;
                reasons.append(QStringLiteral("prevent:ValidTarget"));
            } else if (alt.startsWith(QLatin1String("Player.")) || alt.startsWith(QLatin1String("Opponent.")) ||
                       holderRelative(alt)) {
                reasons.append(QStringLiteral("prevent:ValidTarget"));
                perm.append(QStringLiteral("prevent:ValidTarget"));
            } else if (namedCardForm(alt)) {
                reasons.append(QStringLiteral("prevent:ValidTarget")); // no holder on an Effect's line
                cards.append(alt);
            } else {
                if (alt.contains(QLatin1String("EnchantedBy")) || alt.contains(QLatin1String("EquippedBy")) ||
                    alt.contains(QLatin1String("AttachedBy")) || alt.contains(QLatin1String("Other"))) {
                    reasons.append(QStringLiteral("prevent:ValidTarget"));
                }
                cards.append(alt);
            }
        }
        if (!cards.isEmpty()) {
            out.hasTargetCard = true;
            out.targetCard = ValidSelector::parse(cards.join(QLatin1Char(',')));
            if (!out.targetCard.isSupported()) {
                reasons.append(QStringLiteral("prevent:ValidTarget"));
                perm.append(QStringLiteral("prevent:ValidTarget"));
            }
        }
    }
    reasons.removeDuplicates();
    perm.removeDuplicates();
    return out;
}

/// PREVENT-TOKEN: "prevent that damage and create that many tokens". Only combat damage (the one path that makes the
/// tokens), tokens for "you", and a body that does nothing else but optionally end in the self-exile tail (t8-487:
/// Ria Ivor's Effect retires once the tokens are made).
static ReplacementSpec::Prevention parsePreventionTokens(const CardFace &face, const ScriptAbility &r)
{
    if (r.param(QStringLiteral("PreventionEffect")).trimmed() != QLatin1String("True")) {
        return {};
    }
    const ScriptAbility body = ScriptAbility::parse(face.svars.value(r.param(QStringLiteral("ReplaceWith")).trimmed()));
    static const QSet<QString> bodyKeys = {"TokenScript", "TokenAmount", "TokenOwner", "SubAbility"};
    static const QRegularExpression scriptName(QStringLiteral("^[A-Za-z0-9_]+$"));
    const QString script = body.param(QStringLiteral("TokenScript")).trimmed();
    const QString owner = body.param(QStringLiteral("TokenOwner")).trimmed();
    const QString tailName = body.param(QStringLiteral("SubAbility")).trimmed();
    const ScriptAbility tail = ScriptAbility::parse(face.svars.value(tailName));
    const bool retires = tail.isValid() && tail.kind == QLatin1String("DB") &&
                         tail.api == QLatin1String("ChangeZone") && tail.params.size() == 3 &&
                         tail.param(QStringLiteral("Defined")).trimmed() == QLatin1String("Self") &&
                         tail.param(QStringLiteral("Origin")).trimmed() == QLatin1String("Command") &&
                         tail.param(QStringLiteral("Destination")).trimmed() == QLatin1String("Exile");
    if (!body.isValid() || body.kind != QLatin1String("DB") || body.api != QLatin1String("Token") ||
        !detail::onlyKeys(body, bodyKeys) || !scriptName.match(script).hasMatch() ||
        (!owner.isEmpty() && owner != QLatin1String("You")) || (!tailName.isEmpty() && !retires) ||
        face.svars.value(body.param(QStringLiteral("TokenAmount")).trimmed()).trimmed() !=
            QLatin1String("ReplaceCount$DamageAmount")) {
        return {};
    }
    ReplacementSpec::Prevention out = parsePrevention(r, true);
    if (!out.combatOnly) {
        out.reasons.append(QStringLiteral("prevent:IsCombat"));
    }
    out.tokenScript = script;
    out.retiresEffect = retires;
    return out;
}

/// The N of an amount shield's body, `DB$ ReplaceDamage | Amount$ N` (or an SVar `Number$N`); 0 for any other body.
static int shieldBodyAmount(const CardFace &face, const ScriptAbility &body)
{
    if (!body.isValid() || body.kind != QLatin1String("DB") || body.api != QLatin1String("ReplaceDamage") ||
        !detail::onlyKeys(body, {"Amount"})) {
        return 0;
    }
    QString amount = body.param(QStringLiteral("Amount")).trimmed();
    const QString viaSvar = face.svars.value(amount).trimmed();
    if (viaSvar.startsWith(QLatin1String("Number$"))) {
        amount = viaSvar.mid(7);
    }
    return qMax(amount.toInt(), 0);
}

/// Deflecting Palm: "prevent that damage; CARDNAME deals that much damage to that source's controller". The body is
/// `DB$ DealDamage | Defined$ ChosenCardController | DamageSource$ EffectSource | NumDmg$ X` (X is
/// `ReplaceCount$DamageAmount`) then the Effect's self-exile tail.
static bool isReflectToSourceControllerBody(const CardFace &face, const ScriptAbility &body)
{
    static const QSet<QString> keys = {"Defined", "DamageSource", "NumDmg", "SubAbility"};
    if (!body.isValid() || body.kind != QLatin1String("DB") || body.api != QLatin1String("DealDamage") ||
        !detail::onlyKeys(body, keys) ||
        body.param(QStringLiteral("Defined")).trimmed() != QLatin1String("ChosenCardController") ||
        body.param(QStringLiteral("DamageSource")).trimmed() != QLatin1String("EffectSource") ||
        face.svars.value(body.param(QStringLiteral("NumDmg")).trimmed()).trimmed() !=
            QLatin1String("ReplaceCount$DamageAmount")) {
        return false;
    }
    const ScriptAbility tail =
        ScriptAbility::parse(face.svars.value(body.param(QStringLiteral("SubAbility")).trimmed()));
    return tail.isValid() && tail.kind == QLatin1String("DB") && tail.api == QLatin1String("ChangeZone") &&
           tail.params.size() == 3 && tail.param(QStringLiteral("Defined")).trimmed() == QLatin1String("Self") &&
           tail.param(QStringLiteral("Origin")).trimmed() == QLatin1String("Command") &&
           tail.param(QStringLiteral("Destination")).trimmed() == QLatin1String("Exile");
}

/// CHOOSESOURCE-PREVENT: "the next time the chosen source would deal damage to ..., prevent that damage":
/// `PreventionEffect$ True | ReplaceWith$ <DB$ ChangeZone | Defined$ Self | Origin$ Command | Destination$ Exile>` (the
/// Effect retires itself after one use), or "prevent all damage the chosen source would deal this turn": `Prevent$
/// True` with no body. The source is `Card.ChosenCard[Strict][+props],Emblem.ChosenCard` (or the `IsRemembered` pair
/// when the ChooseSource link remembered its pick). The server applies it as a shield on the line's controller tied to
/// the source a ChooseSource link of the same resolve picked: damage to "You" with no further filter. Extra properties
/// after a `+` (a colour or type word) narrow the chosen source; the server judges them once, when the shield is made,
/// against the source just chosen (CR 609.7: "a red source of your choice" is a restriction on the choice). Any other
/// filter keeps a reason.
static ReplacementSpec::Prevention parsePreventionNextFromChosen(const CardFace &face, const ScriptAbility &r)
{
    const bool plain =
        r.param(QStringLiteral("Prevent")).trimmed() == QLatin1String("True") && !r.has(QStringLiteral("ReplaceWith"));
    int shieldAmount = 0;
    bool reflect = false;
    if (!plain) {
        if (r.param(QStringLiteral("PreventionEffect")).trimmed() != QLatin1String("True")) {
            return {};
        }
        const ScriptAbility body =
            ScriptAbility::parse(face.svars.value(r.param(QStringLiteral("ReplaceWith")).trimmed()));
        shieldAmount = r.has(QStringLiteral("ShieldsRemembered")) ? shieldBodyAmount(face, body) : 0;
        static const QSet<QString> bodyKeys = {"Defined", "Origin", "Destination"};
        reflect = shieldAmount == 0 && isReflectToSourceControllerBody(face, body);
        if (shieldAmount == 0 && !reflect &&
            (!body.isValid() || body.kind != QLatin1String("DB") || body.api != QLatin1String("ChangeZone") ||
             !detail::onlyKeys(body, bodyKeys) ||
             body.param(QStringLiteral("Defined")).trimmed() != QLatin1String("Self") ||
             body.param(QStringLiteral("Origin")).trimmed() != QLatin1String("Command") ||
             body.param(QStringLiteral("Destination")).trimmed() != QLatin1String("Exile"))) {
            return {};
        }
    }
    // Every alternative must be the chosen card or the chosen emblem; extra properties after a `+` narrow the chosen
    // source and are read by the selector.
    static const QRegularExpression chosen(
        QStringLiteral("^(?:Card\\.ChosenCard(?:Strict)?|Emblem\\.ChosenCard)(?:\\+(.+))?$"));
    static const QRegularExpression colorSource(
        QStringLiteral("(?<=^|\\+)(White|Blue|Black|Red|Green|Colorless)Source(?=\\+|$)"));
    static const QRegularExpression chosenColorSource(QStringLiteral("(?<=^|\\+)ChosenColorSource(?=\\+|$)"));
    const QString sourceText = r.param(QStringLiteral("ValidSource")).trimmed();
    QStringList narrowing;
    bool allChosen = !sourceText.isEmpty();
    bool emblemNarrowed = false;
    bool plainAlternative = false; // an alternative with no narrowing accepts every chosen source
    for (const QString &raw : sourceText.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
        const QRegularExpressionMatch m = chosen.match(raw.trimmed());
        if (!m.hasMatch()) {
            allChosen = false;
            break;
        }
        if (raw.trimmed().startsWith(QLatin1String("Emblem"))) {
            emblemNarrowed = emblemNarrowed || !m.captured(1).isEmpty(); // the selector can't read an emblem's words
        } else if (m.captured(1).isEmpty()) {
            plainAlternative = true;
        } else {
            QString props = m.captured(1);
            props.replace(colorSource, QStringLiteral("\\1"));
            props.replace(chosenColorSource, QStringLiteral("ChosenColor"));
            narrowing.append(QStringLiteral("Card.") + props);
        }
    }
    if (!allChosen) {
        return {};
    }
    ScriptAbility filters = r;
    filters.params.removeIf([](const QPair<QString, QString> &pair) {
        return pair.first == QLatin1String("ValidSource") || pair.first == QLatin1String("ShieldsRemembered");
    });
    ReplacementSpec::Prevention out = parsePrevention(filters, !plain);
    if (!out.present) {
        return {};
    }
    out.chosenSource = true;
    out.reflectsToSourceController = reflect;
    out.shieldAmount = shieldAmount;
    out.nextOnly = shieldAmount == 0 && (!plain || out.retiresEffect);
    out.anySource = false;
    if (!narrowing.isEmpty() && !plainAlternative) {
        out.narrowsSource = true;
        out.source = ValidSelector::parse(narrowing.join(QLatin1Char(',')));
        // The colours of a sacrificed card are only known while an ability whose cost recorded the sacrifice resolves.
        // The line doesn't show which ability makes the shield, so the chosen source can't be sure to be judged.
        const bool sacrificedColors =
            narrowing.join(QLatin1Char(',')).contains(QLatin1String("SharesColorWith Sacrificed"), Qt::CaseInsensitive);
        if (!out.source.isSupported() || sacrificedColors) {
            out.reasons.append(QStringLiteral("prevent:ValidSource"));
        }
    }
    // The server keeps this as a shield on the line's controller (tied to the chosen source). It reads only damage to
    // "You" with no further filter: any other shape stays manual.
    // RX1: a once-only shield also reads damage to anything (no ValidTarget$) and to a card the Effect holds (the
    // caller's effectReplacementLine stripped `.IsImprinted`; the server checks the held set). Neither is read for a
    // shield that lasts the turn.
    const bool reflectsSourceController =
        out.nextOnly && out.retiresEffect && out.redirectTo == QLatin1String("ReplacedSourceController");
    if (reflectsSourceController) {
        out.reflectsToSourceController = true;
    }
    const bool onlyCard = out.hasTargetCard && !out.targetYou && !out.targetPlayer && !out.targetOpponent &&
                          !out.targetEnchantedPlayer && !out.targetChosenPlayer && !out.targetChosenCtrl;
    // t8-407: a line that names no victim at all filters only the source: the shield stops that source's damage to
    // anything (a player or a card), so any victim is read. Only the turn-long form: a once-only shield is used up by
    // the first victim of an event that damages several at once, so it stays manual.
    // t8-831: the once-only reflect shield (Reflect Damage) also covers every victim of the one event it stops.
    const bool anyVictim = out.anyTarget && (out.redirectTo.isEmpty() || reflectsSourceController);
    // t8-459: a once-only shield on the one target the Effect remembers, a card or a player
    // (effectReplacementLine stripped `.IsRemembered`; the caller refuses the line without that set).
    const bool cardOrPlayer =
        out.nextOnly && r.param(QStringLiteral("ValidTarget")).trimmed() == QLatin1String("Card,Player");
    const bool victimRead = shieldAmount > 0 || (out.targetYou && !out.hasTargetCard) || (out.nextOnly && onlyCard) ||
                            anyVictim || cardOrPlayer;
    // A redirect to the chosen source's controller (`DamageTarget$ ReplacedSourceController`, Reflect Damage) is the
    // reflect shield: it prevents the damage and deals it to that controller. A redirect to `You` has no field on the
    // shield to say where the damage goes, so it stays manual.
    const bool redirectRead = out.redirectTo.isEmpty() || reflectsSourceController;
    if (out.combatOnly || out.nonCombatOnly || !out.amountOp.isEmpty() || out.blockedByHolder || out.blockingHolder ||
        out.spellTargetsHolder || out.hellbent || out.playerTurn || !victimRead || !redirectRead ||
        !out.tokenScript.isEmpty()) {
        out.reasons.append(QStringLiteral("prevent:ValidTarget"));
    }
    if (emblemNarrowed) {
        out.reasons.append(QStringLiteral("prevent:ValidSource"));
    }
    out.reasons.removeDuplicates();
    return out;
}

/// LIFE-GAIN-REPLACE: a permanent's `Event$ GainLife | ActiveZones$ Battlefield | [ValidPlayer$ You |]
/// ReplaceWith$ <SVar>` line whose body is `DB$ ReplaceEffect | VarName$ LifeGained | VarValue$
/// ReplaceCount$LifeGained/Plus.<N>|Twice`. A `Prevent$ True` line (Sulfuric Vortex, no body) makes the gain 0
/// instead, and a `CheckSVar$`/`SVarCompare$` gate (Phial of Galadriel) is kept for the server to measure. Anything
/// else (an unread player filter, a non-literal amount, another body) is not read.
static bool parseLifeGainAmount(const CardFace &face, const ScriptAbility &r, ReplacementSpec::LifeGainAmount &out)
{
    static const QSet<QString> lineKeys = {"Event",       "ActiveZones", "ValidPlayer",     "ReplaceWith",
                                           "AILogic",     "Description", "Prevent",         "CheckSVar",
                                           "SVarCompare", "ValidSource", "SourceController"};
    if (r.kind != QLatin1String("Event") || r.api != QLatin1String("GainLife") || !detail::onlyKeys(r, lineKeys) ||
        r.param(QStringLiteral("ActiveZones")).trimmed() != QLatin1String("Battlefield")) {
        return false;
    }
    const QString who = r.param(QStringLiteral("ValidPlayer")).trimmed();
    if (who == QLatin1String("You")) {
        out.you = true;
    } else if (who == QLatin1String("Opponent")) {
        out.opponent = true;
    } else if (!who.isEmpty() && who != QLatin1String("Player")) {
        return false;
    }
    out.condition = StaticCondition::parseParams(r);
    if (!out.condition.measurable(face.svars)) {
        return false;
    }
    // `ValidSource$ SpellAbility` (Rain of Gore): only a gain a spell or ability causes. The server knows the cause
    // of a life change (Server_Game::lifeLossCauseController); only the "loses that much life instead" body reads it.
    // `SourceController$ True` (the real script) says the cause's controller is the gainer, which is how the server
    // reads spellAbilityCause; it is only meaningful beside ValidSource$.
    if (r.has(QStringLiteral("SourceController")) &&
        (!r.has(QStringLiteral("ValidSource")) ||
         r.param(QStringLiteral("SourceController")).trimmed() != QLatin1String("True"))) {
        return false;
    }
    if (r.has(QStringLiteral("ValidSource"))) {
        if (r.param(QStringLiteral("ValidSource")).trimmed() != QLatin1String("SpellAbility") ||
            r.has(QStringLiteral("Prevent"))) {
            return false;
        }
        out.spellAbilityCause = true;
    }
    if (r.has(QStringLiteral("Prevent"))) {
        // "If a player would gain life, that player gains no life instead": no amount body.
        if (r.param(QStringLiteral("Prevent")).trimmed() != QLatin1String("True") ||
            r.has(QStringLiteral("ReplaceWith"))) {
            return false;
        }
        out.prevent = true;
        return true;
    }
    const ScriptAbility body = ScriptAbility::parse(face.svars.value(r.param(QStringLiteral("ReplaceWith")).trimmed()));
    // "That player loses that much life instead" (Plague Drone, Tainted Remedy) names the replaced player.
    static const QSet<QString> loseKeys = {"Defined", "LifeAmount"};
    if (body.isValid() && body.kind == QLatin1String("DB") && body.api == QLatin1String("LoseLife") &&
        detail::onlyKeys(body, loseKeys) &&
        body.param(QStringLiteral("Defined")).trimmed() == QLatin1String("ReplacedPlayer")) {
        QString lost = body.param(QStringLiteral("LifeAmount")).trimmed();
        if (!lost.startsWith(QLatin1String("ReplaceCount$"))) {
            lost = face.svars.value(lost).trimmed();
        }
        if (lost != QLatin1String("ReplaceCount$LifeGained")) {
            return false;
        }
        out.loseInstead = true;
        return true;
    }
    // "You draw that many cards instead" (Nefarious Lich, CR 614.1a): the life is not gained and the holder draws.
    static const QSet<QString> drawKeys = {"Defined", "NumCards"};
    if (body.isValid() && body.kind == QLatin1String("DB") && body.api == QLatin1String("Draw") &&
        detail::onlyKeys(body, drawKeys) && body.param(QStringLiteral("Defined")).trimmed() == QLatin1String("You") &&
        who == QLatin1String("You") && !out.spellAbilityCause) {
        QString drawn = body.param(QStringLiteral("NumCards")).trimmed();
        if (!drawn.startsWith(QLatin1String("ReplaceCount$"))) {
            drawn = face.svars.value(drawn).trimmed();
        }
        if (drawn != QLatin1String("ReplaceCount$LifeGained")) {
            return false;
        }
        out.drawInstead = true;
        return true;
    }
    if (out.spellAbilityCause) {
        return false;
    }
    // An amount body is only read for the holder's own gain (as before): others' gain lines stay manual.
    if (who != QLatin1String("You")) {
        return false;
    }
    static const QSet<QString> bodyKeys = {"VarName", "VarValue"};
    if (!body.isValid() || body.kind != QLatin1String("DB") || body.api != QLatin1String("ReplaceEffect") ||
        !detail::onlyKeys(body, bodyKeys) ||
        body.param(QStringLiteral("VarName")).trimmed() != QLatin1String("LifeGained")) {
        return false;
    }
    const QString value = face.svars.value(body.param(QStringLiteral("VarValue")).trimmed()).trimmed();
    if (value == QLatin1String("ReplaceCount$LifeGained/Twice")) {
        out.multiplier = 2;
        return true;
    }
    static const QRegularExpression plus(QStringLiteral("^ReplaceCount\\$LifeGained/Plus\\.([1-9]\\d*)$"));
    const QRegularExpressionMatch m = plus.match(value);
    if (!m.hasMatch()) {
        return false;
    }
    bool ok = false;
    out.add = m.captured(1).toInt(&ok);
    return ok && out.add <= 1000;
}

/// MILL-REPLACE: a permanent's `Event$ Mill | ActiveZones$ Battlefield | [ValidPlayer$ You|Opponent|Player.Opponent] |
/// ReplaceWith$ <SVar>` line whose body is `DB$ ReplaceEffect | VarName$ Number | VarValue$
/// ReplaceCount$Number/Twice|Plus.<N>` (Bruvac the Grandiloquent, The Water Crystal). Anything else is not read.
static bool parseMillAmount(const CardFace &face, const ScriptAbility &r, ReplacementSpec::MillAmount &out)
{
    static const QSet<QString> lineKeys = {"Event",       "ActiveZones", "ValidPlayer",
                                           "ReplaceWith", "Description", "AILogic"};
    if (r.kind != QLatin1String("Event") || r.api != QLatin1String("Mill") || !detail::onlyKeys(r, lineKeys) ||
        r.param(QStringLiteral("ActiveZones")).trimmed() != QLatin1String("Battlefield")) {
        return false;
    }
    const QString who = r.param(QStringLiteral("ValidPlayer")).trimmed();
    if (who == QLatin1String("You")) {
        out.you = true;
    } else if (PlayerSpec::parse(who).isOpponentsOnly()) {
        out.opponent = true;
    } else if (!who.isEmpty() && who != QLatin1String("Player")) {
        return false;
    }
    const ScriptAbility body = ScriptAbility::parse(face.svars.value(r.param(QStringLiteral("ReplaceWith")).trimmed()));
    static const QSet<QString> bodyKeys = {"VarName", "VarValue"};
    if (!body.isValid() || body.kind != QLatin1String("DB") || body.api != QLatin1String("ReplaceEffect") ||
        !detail::onlyKeys(body, bodyKeys) ||
        body.param(QStringLiteral("VarName")).trimmed() != QLatin1String("Number")) {
        return false;
    }
    QString value = body.param(QStringLiteral("VarValue")).trimmed();
    if (!value.startsWith(QLatin1String("ReplaceCount$"))) {
        value = face.svars.value(value).trimmed();
    }
    if (value == QLatin1String("ReplaceCount$Number/Twice")) {
        out.multiplier = 2;
        return true;
    }
    static const QRegularExpression plus(QStringLiteral("^ReplaceCount\\$Number/Plus\\.([1-9]\\d*)$"));
    const QRegularExpressionMatch m = plus.match(value);
    if (!m.hasMatch()) {
        return false;
    }
    bool ok = false;
    out.add = m.captured(1).toInt(&ok);
    return ok && out.add <= 1000;
}

/// The `Plus.N` amount of a `DB$ ReplaceEffect | VarName$ <name> | VarValue$ ReplaceCount$<name>/Plus.N` body, or 0.
static int parseReplaceCountPlus(const CardFace &face, const ScriptAbility &body, const QString &name)
{
    static const QSet<QString> bodyKeys = {"VarName", "VarValue"};
    if (!body.isValid() || body.kind != QLatin1String("DB") || body.api != QLatin1String("ReplaceEffect") ||
        !detail::onlyKeys(body, bodyKeys) || body.param(QStringLiteral("VarName")).trimmed() != name) {
        return 0;
    }
    QString value = body.param(QStringLiteral("VarValue")).trimmed();
    if (!value.startsWith(QLatin1String("ReplaceCount$"))) {
        value = face.svars.value(value).trimmed();
    }
    const QString prefix = QStringLiteral("ReplaceCount$%1/Plus.").arg(name);
    if (!value.startsWith(prefix)) {
        return 0;
    }
    bool ok = false;
    const int add = value.mid(prefix.size()).toInt(&ok);
    return ok && add >= 1 && add <= 1000 ? add : 0;
}

/// A permanent's line adding to its controller's connive, spell copy or scry (see @ref ReplacementSpec::eventBonus).
/// Returns the kind it makes, or Unsupported for any other form.
static ReplacementSpec::Kind parseEventBonus(const CardFace &face, const ScriptAbility &r, int &out)
{
    const bool connive = r.api == QLatin1String("Connive");
    const bool copy = r.api == QLatin1String("CopySpell");
    if (r.kind != QLatin1String("Event") || (!connive && !copy && r.api != QLatin1String("Scry"))) {
        return ReplacementSpec::Unsupported;
    }
    QSet<QString> lineKeys = {"Event", "ActiveZones", "ReplaceWith", "Description"};
    lineKeys.insert(connive ? QStringLiteral("ValidCard") : QStringLiteral("ValidPlayer"));
    if (copy) {
        lineKeys.insert(QStringLiteral("ValidSpell"));
    }
    if (!detail::onlyKeys(r, lineKeys) ||
        r.param(QStringLiteral("ActiveZones")).trimmed() != QLatin1String("Battlefield")) {
        return ReplacementSpec::Unsupported;
    }
    const ScriptAbility body = ScriptAbility::parse(face.svars.value(r.param(QStringLiteral("ReplaceWith")).trimmed()));
    if (connive) {
        static const QSet<QString> drawKeys = {"SubAbility"};
        static const QSet<QString> tailKeys = {"Defined"};
        const ScriptAbility tail =
            ScriptAbility::parse(face.svars.value(body.param(QStringLiteral("SubAbility")).trimmed()));
        if (r.param(QStringLiteral("ValidCard")).trimmed() != QLatin1String("Creature.YouCtrl") || !body.isValid() ||
            body.kind != QLatin1String("DB") || body.api != QLatin1String("Draw") ||
            !detail::onlyKeys(body, drawKeys) || !tail.isValid() || tail.kind != QLatin1String("DB") ||
            tail.api != QLatin1String("Connive") || !detail::onlyKeys(tail, tailKeys) ||
            tail.param(QStringLiteral("Defined")).trimmed() != QLatin1String("ReplacedCard")) {
            return ReplacementSpec::Unsupported;
        }
        out = 1;
        return ReplacementSpec::ConniveDrawLine;
    }
    if (r.param(QStringLiteral("ValidPlayer")).trimmed() != QLatin1String("You") ||
        (copy && r.param(QStringLiteral("ValidSpell")).trimmed() != QLatin1String("Spell"))) {
        return ReplacementSpec::Unsupported;
    }
    out = parseReplaceCountPlus(face, body, copy ? QStringLiteral("Amount") : QStringLiteral("Num"));
    if (out == 0) {
        return ReplacementSpec::Unsupported;
    }
    return copy ? ReplacementSpec::CopySpellAmountLine : ReplacementSpec::ScryAmountLine;
}

/// `Event$ Proliferate | ValidPlayer$ You | ReplaceWith$ <DB$ ReplaceEffect | VarName$ Num | VarValue$
/// ReplaceCount$Num/Twice>` and `Event$ Explore | ValidExplorer$ Creature.YouCtrl | ReplaceWith$ <DB$ Explore |
/// Defined$ ReplacedCard | Num$ 2>` on a permanent: the event happens twice. Any other form is not read.
static bool parseRepeatEvent(const CardFace &face, const ScriptAbility &r, int &times)
{
    const bool prolif = r.api == QLatin1String("Proliferate");
    if (r.kind != QLatin1String("Event") || (!prolif && r.api != QLatin1String("Explore"))) {
        return false;
    }
    QSet<QString> lineKeys = {"Event", "ActiveZones", "ReplaceWith", "Description", "AILogic"};
    lineKeys.insert(prolif ? QStringLiteral("ValidPlayer") : QStringLiteral("ValidExplorer"));
    if (!detail::onlyKeys(r, lineKeys) ||
        r.param(QStringLiteral("ActiveZones")).trimmed() != QLatin1String("Battlefield")) {
        return false;
    }
    const ScriptAbility body = ScriptAbility::parse(face.svars.value(r.param(QStringLiteral("ReplaceWith")).trimmed()));
    if (!body.isValid() || body.kind != QLatin1String("DB")) {
        return false;
    }
    if (prolif) {
        static const QSet<QString> bodyKeys = {"VarName", "VarValue"};
        QString value = body.param(QStringLiteral("VarValue")).trimmed();
        if (!value.startsWith(QLatin1String("ReplaceCount$"))) {
            value = face.svars.value(value).trimmed();
        }
        if (r.param(QStringLiteral("ValidPlayer")).trimmed() != QLatin1String("You") ||
            body.api != QLatin1String("ReplaceEffect") || !detail::onlyKeys(body, bodyKeys) ||
            body.param(QStringLiteral("VarName")).trimmed() != QLatin1String("Num") ||
            value != QLatin1String("ReplaceCount$Num/Twice")) {
            return false;
        }
    } else {
        static const QSet<QString> bodyKeys = {"Defined", "Num"};
        if (r.param(QStringLiteral("ValidExplorer")).trimmed() != QLatin1String("Creature.YouCtrl") ||
            body.api != QLatin1String("Explore") || !detail::onlyKeys(body, bodyKeys) ||
            body.param(QStringLiteral("Defined")).trimmed() != QLatin1String("ReplacedCard") ||
            body.param(QStringLiteral("Num")).trimmed() != QLatin1String("2")) {
            return false;
        }
    }
    times = 2;
    return true;
}

/// t8-638b: `Event$ Cascade | ValidPlayer$ You | ActiveZones$ Battlefield | ReplaceWith$ <SVar> | ReplacementResult$
/// Updated` whose body is the one-land pick from the exiled cards onto the battlefield tapped (Averna). Any other body
/// or recipient is not read.
static bool parseCascadeLand(const CardFace &face, const ScriptAbility &r)
{
    static const QSet<QString> lineKeys = {"Event",       "ActiveZones", "ValidPlayer",
                                           "ReplaceWith", "Description", "ReplacementResult"};
    if (r.kind != QLatin1String("Event") || r.api != QLatin1String("Cascade") || !detail::onlyKeys(r, lineKeys) ||
        r.param(QStringLiteral("ActiveZones")).trimmed() != QLatin1String("Battlefield") ||
        r.param(QStringLiteral("ValidPlayer")).trimmed() != QLatin1String("You") ||
        r.param(QStringLiteral("ReplacementResult"), QStringLiteral("Updated")).trimmed() != QLatin1String("Updated")) {
        return false;
    }
    const ScriptAbility body = ScriptAbility::parse(face.svars.value(r.param(QStringLiteral("ReplaceWith")).trimmed()));
    static const QSet<QString> bodyKeys = {"Hidden",    "Origin",      "ChooseFromDefined",
                                           "ChangeNum", "Destination", "Tapped"};
    const auto is = [&](const QString &key, const QString &value) { return body.param(key).trimmed() == value; };
    return body.isValid() && body.kind == QLatin1String("DB") && body.api == QLatin1String("ChangeZone") &&
           detail::onlyKeys(body, bodyKeys) && is(QStringLiteral("Hidden"), QStringLiteral("True")) &&
           is(QStringLiteral("Origin"), QStringLiteral("Exile")) &&
           is(QStringLiteral("ChooseFromDefined"), QStringLiteral("ReplacedCards.Land")) &&
           is(QStringLiteral("ChangeNum"), QStringLiteral("1")) &&
           is(QStringLiteral("Destination"), QStringLiteral("Battlefield")) &&
           is(QStringLiteral("Tapped"), QStringLiteral("True"));
}

/// t8-638c: `Event$ Learn | ActiveZones$ Graveyard | ValidPlayer$ You | Optional$ True | ReplaceWith$ <SVar> |
/// IsPresent$ Card.Self | PresentZone$ Graveyard` whose body returns the card itself from the graveyard to the
/// battlefield (Retriever Phoenix). Any other body, recipient or zone is not read.
static bool parseLearnReturn(const CardFace &face, const ScriptAbility &r)
{
    static const QSet<QString> lineKeys = {"Event",       "ActiveZones", "ValidPlayer", "Optional",
                                           "ReplaceWith", "IsPresent",   "PresentZone", "Description"};
    const auto lineIs = [&](const QString &key, const QString &value) { return r.param(key).trimmed() == value; };
    if (r.kind != QLatin1String("Event") || r.api != QLatin1String("Learn") || !detail::onlyKeys(r, lineKeys) ||
        !lineIs(QStringLiteral("ActiveZones"), QStringLiteral("Graveyard")) ||
        !lineIs(QStringLiteral("ValidPlayer"), QStringLiteral("You")) ||
        !lineIs(QStringLiteral("Optional"), QStringLiteral("True")) ||
        (r.has(QStringLiteral("IsPresent")) && !lineIs(QStringLiteral("IsPresent"), QStringLiteral("Card.Self"))) ||
        (r.has(QStringLiteral("PresentZone")) && !lineIs(QStringLiteral("PresentZone"), QStringLiteral("Graveyard")))) {
        return false;
    }
    const ScriptAbility body = ScriptAbility::parse(face.svars.value(r.param(QStringLiteral("ReplaceWith")).trimmed()));
    static const QSet<QString> bodyKeys = {"Defined", "Origin", "Destination"};
    const auto is = [&](const QString &key, const QString &value) { return body.param(key).trimmed() == value; };
    return body.isValid() && body.kind == QLatin1String("DB") && body.api == QLatin1String("ChangeZone") &&
           detail::onlyKeys(body, bodyKeys) && is(QStringLiteral("Defined"), QStringLiteral("Self")) &&
           is(QStringLiteral("Origin"), QStringLiteral("Graveyard")) &&
           is(QStringLiteral("Destination"), QStringLiteral("Battlefield"));
}

/// `Event$ RollDice | ActiveZones$ Battlefield | ValidPlayer$ You | ReplaceWith$ PlusRoll`: one more die, ignore the
/// lowest (the body is two `ReplaceEffect` links with the literal `ReplaceCount$` values below).
static bool parseRollDiceAdvantage(const CardFace &face, const ScriptAbility &r)
{
    static const QSet<QString> lineKeys = {"Event", "ActiveZones", "ValidPlayer", "ReplaceWith", "Description"};
    if (r.kind != QLatin1String("Event") || r.api != QLatin1String("RollDice") || !detail::onlyKeys(r, lineKeys) ||
        r.param(QStringLiteral("ActiveZones")).trimmed() != QLatin1String("Battlefield") ||
        r.param(QStringLiteral("ValidPlayer")).trimmed() != QLatin1String("You")) {
        return false;
    }
    const auto valueOf = [&](const ScriptAbility &body, const QString &name, const QString &value) {
        static const QSet<QString> bodyKeys = {"VarName", "VarValue", "SubAbility"};
        if (!body.isValid() || body.kind != QLatin1String("DB") || body.api != QLatin1String("ReplaceEffect") ||
            !detail::onlyKeys(body, bodyKeys) || body.param(QStringLiteral("VarName")).trimmed() != name) {
            return false;
        }
        const QString text = body.param(QStringLiteral("VarValue")).trimmed();
        return text == value || face.svars.value(text).trimmed() == value;
    };
    const ScriptAbility plus = ScriptAbility::parse(face.svars.value(r.param(QStringLiteral("ReplaceWith")).trimmed()));
    const ScriptAbility ignore =
        ScriptAbility::parse(face.svars.value(plus.param(QStringLiteral("SubAbility")).trimmed()));
    return valueOf(plus, QStringLiteral("Number"), QStringLiteral("ReplaceCount$Number/Plus.1")) &&
           valueOf(ignore, QStringLiteral("Ignore"), QStringLiteral("ReplaceCount$Ignore/Plus.1")) &&
           !ignore.has(QStringLiteral("SubAbility"));
}

/// `Event$ RollDice | ActiveZones$ Battlefield | ValidPlayer$ You | ValidSides$ 6 | ReplaceWith$ SwapRoll`: the body
/// names the holder (`VarValue$ Self`) as the card whose base P/T a result may be exchanged with.
static bool parseRollDicePtExchange(const CardFace &face, const ScriptAbility &r)
{
    static const QSet<QString> lineKeys = {"Event",      "ActiveZones", "ValidPlayer",
                                           "ValidSides", "ReplaceWith", "Description"};
    static const QSet<QString> bodyKeys = {"VarName", "VarType", "VarValue"};
    if (r.kind != QLatin1String("Event") || r.api != QLatin1String("RollDice") || !detail::onlyKeys(r, lineKeys) ||
        r.param(QStringLiteral("ActiveZones")).trimmed() != QLatin1String("Battlefield") ||
        r.param(QStringLiteral("ValidPlayer")).trimmed() != QLatin1String("You") ||
        r.param(QStringLiteral("ValidSides")).trimmed() != QLatin1String("6")) {
        return false;
    }
    const ScriptAbility body = ScriptAbility::parse(face.svars.value(r.param(QStringLiteral("ReplaceWith")).trimmed()));
    return body.isValid() && body.kind == QLatin1String("DB") && body.api == QLatin1String("ReplaceEffect") &&
           detail::onlyKeys(body, bodyKeys) &&
           body.param(QStringLiteral("VarName")).trimmed() == QLatin1String("DicePTExchanges") &&
           body.param(QStringLiteral("VarType")).trimmed() == QLatin1String("CardSet") &&
           body.param(QStringLiteral("VarValue")).trimmed() == QLatin1String("Self");
}

/// F2-8: a permanent's `Event$ Draw | ActiveZones$ Battlefield | ValidPlayer$ You | ReplaceWith$ <SVar>` line whose
/// body is `DB$ Draw | NumCards$ N` (and an optional `DB$ LoseLife | Defined$ You | LifeAmount$ M` sub-ability).
static bool parseDrawAmount(const CardFace &face, const ScriptAbility &r, ReplacementSpec::DrawAmount &out)
{
    static const QSet<QString> lineKeys = {"Event",
                                           "ActiveZones",
                                           "ValidPlayer",
                                           "ReplaceWith",
                                           "NotFirstCardInDrawStep",
                                           "Hellbent",
                                           "Description",
                                           "FirstExtraCardDrawnThisTurn"};
    if (r.kind != QLatin1String("Event") || r.api != QLatin1String("Draw") || !detail::onlyKeys(r, lineKeys) ||
        r.param(QStringLiteral("ActiveZones")).trimmed() != QLatin1String("Battlefield") ||
        r.param(QStringLiteral("ValidPlayer")).trimmed() != QLatin1String("You")) {
        return false;
    }
    if (r.has(QStringLiteral("NotFirstCardInDrawStep"))) {
        if (r.param(QStringLiteral("NotFirstCardInDrawStep")).trimmed() != QLatin1String("True")) {
            return false;
        }
        out.notFirstInDrawStep = true;
    }
    if (r.has(QStringLiteral("Hellbent"))) {
        if (r.param(QStringLiteral("Hellbent")).trimmed() != QLatin1String("True")) {
            return false;
        }
        out.hellbent = true;
    }
    if (r.has(QStringLiteral("FirstExtraCardDrawnThisTurn"))) {
        if (r.param(QStringLiteral("FirstExtraCardDrawnThisTurn")).trimmed() != QLatin1String("True") ||
            out.notFirstInDrawStep) {
            return false;
        }
        out.firstExtra = true;
    }
    const ScriptAbility body = ScriptAbility::parse(face.svars.value(r.param(QStringLiteral("ReplaceWith")).trimmed()));
    static const QSet<QString> bodyKeys = {"Defined", "NumCards", "SubAbility"};
    const QString defined = body.param(QStringLiteral("Defined")).trimmed();
    if (!body.isValid() || body.kind != QLatin1String("DB") || body.api != QLatin1String("Draw") ||
        !detail::onlyKeys(body, bodyKeys) || (!defined.isEmpty() && defined != QLatin1String("You"))) {
        return false;
    }
    bool ok = false;
    const int numCards = body.param(QStringLiteral("NumCards")).trimmed().toInt(&ok);
    if (!ok || numCards < 1 || numCards > 100) {
        return false;
    }
    out.numCards = numCards;
    if (body.has(QStringLiteral("SubAbility"))) {
        const ScriptAbility sub =
            ScriptAbility::parse(face.svars.value(body.param(QStringLiteral("SubAbility")).trimmed()));
        static const QSet<QString> subKeys = {"Defined", "LifeAmount"};
        const QString subDefined = sub.param(QStringLiteral("Defined")).trimmed();
        bool lifeOk = false;
        const int lifeAmount = sub.param(QStringLiteral("LifeAmount")).trimmed().toInt(&lifeOk);
        if (!sub.isValid() || sub.kind != QLatin1String("DB") || sub.api != QLatin1String("LoseLife") ||
            !detail::onlyKeys(sub, subKeys) || (!subDefined.isEmpty() && subDefined != QLatin1String("You")) ||
            !lifeOk || lifeAmount < 1 || lifeAmount > 100 || sub.has(QStringLiteral("SubAbility"))) {
            return false;
        }
        out.loseLife = lifeAmount;
    }
    return true;
}

/// t5b: a permanent's `Event$ Draw | ... | Prevent$ True` line: that draw is skipped. Only the keys the draw gate
/// reads; a condition it can't measure stays manual. t8-339: `Optional$ True` (Obstinate Familiar) is kept: the
/// server asks the controller whether to skip, so the line is not applied silently.
static bool parseDrawPrevent(const ScriptAbility &r, ReplacementSpec::DrawAmount &out)
{
    if (r.kind != QLatin1String("Event") || r.api != QLatin1String("Draw") ||
        r.param(QStringLiteral("Prevent")).trimmed() != QLatin1String("True") || r.has(QStringLiteral("ReplaceWith"))) {
        return false;
    }
    static const QSet<QString> keys = {"Event",       "Prevent",        "ActiveZones", "ValidPlayer", "IsPresent",
                                       "PresentZone", "PresentCompare", "Description", "Secondary",   "Optional"};
    if (!detail::onlyKeys(r, keys)) {
        return false;
    }
    const QString optional = r.param(QStringLiteral("Optional")).trimmed();
    if (!optional.isEmpty() && optional != QLatin1String("True") && optional != QLatin1String("False")) {
        return false;
    }
    const QString zones = r.param(QStringLiteral("ActiveZones")).trimmed();
    if (!zones.isEmpty() && zones != QLatin1String("Battlefield") && zones != QLatin1String("Command")) {
        return false;
    }
    if (r.has(QStringLiteral("IsPresent")) || r.has(QStringLiteral("PresentZone")) ||
        r.has(QStringLiteral("PresentCompare"))) {
        if (r.param(QStringLiteral("IsPresent")).trimmed() != QLatin1String("Card.YouOwn") ||
            r.param(QStringLiteral("PresentZone")).trimmed() != QLatin1String("Library") ||
            r.param(QStringLiteral("PresentCompare")).trimmed() != QLatin1String("EQ0")) {
            return false;
        }
    }
    out.prevent = true;
    out.optional = optional == QLatin1String("True");
    out.numCards = 0;
    return true;
}

/// C3a: a permanent's `Event$ DamageDone | ValidTarget$ <selector> | DamageTarget$ Self | ReplaceWith$ <SVar>` line
/// whose body is `DB$ ReplaceEffect | VarName$ Affected | VarValue$ Self | VarType$ Card`: the damage goes to the
/// holder instead. A sub-ability, another `VarValue$` (an Effect's `Remembered` / `EffectSource` / `You`) or a
/// condition leaves the line unsupported.
static bool parseDamageRedirect(const CardFace &face, const ScriptAbility &r, ReplacementSpec::DamageRedirect &out)
{
    if (r.kind != QLatin1String("Event") || r.api != QLatin1String("DamageDone") ||
        r.param(QStringLiteral("DamageTarget")).trimmed() != QLatin1String("Self") ||
        r.param(QStringLiteral("ActiveZones")).trimmed() != QLatin1String("Battlefield") ||
        !r.has(QStringLiteral("ValidTarget"))) {
        return false;
    }
    ScriptAbility filterLine = r;
    for (int i = filterLine.params.size() - 1; i >= 0; --i) {
        if (filterLine.params[i].first == QLatin1String("DamageTarget")) {
            filterLine.params.removeAt(i);
        }
    }
    out.filter = parsePrevention(filterLine, true, /*allowGate=*/true);
    if (!out.filter.permanentSupported() || out.filter.anyTarget) {
        return false;
    }
    // t6-repl-dmg-redirect: "as long as CARDNAME is untapped" (Martyrs of Korlis, Veteran Bodyguard): the gate is
    // measured from the holder when the damage is matched.
    const StaticCondition gate = StaticCondition::parseParams(filterLine);
    if (gate.conditional) {
        if (!gate.measurable(face.svars)) {
            return false;
        }
        out.filter.condition = gate;
    }
    const ScriptAbility body = ScriptAbility::parse(face.svars.value(r.param(QStringLiteral("ReplaceWith")).trimmed()));
    static const QSet<QString> bodyKeys = {"VarName", "VarValue", "VarType"};
    return body.isValid() && body.kind == QLatin1String("DB") && body.api == QLatin1String("ReplaceEffect") &&
           detail::onlyKeys(body, bodyKeys) &&
           body.param(QStringLiteral("VarName")).trimmed() == QLatin1String("Affected") &&
           body.param(QStringLiteral("VarValue")).trimmed() == QLatin1String("Self") &&
           body.param(QStringLiteral("VarType")).trimmed() == QLatin1String("Card");
}

/// F2-7: "If damage would be dealt to CARDNAME (while it has a +1/+1 counter on it), prevent that damage and remove a /
/// that many +1/+1 counter(s) from it." t8-484: the removal may carry a tail (`SubAbility$`), run after it with the
/// removed count remembered as a number, and the line may replace the damage instead of preventing it.
static bool damageChainOk(const CardFace &face, const ScriptAbility &first);

static bool
parseDamageCounterRemoval(const CardFace &face, const ScriptAbility &r, ReplacementSpec::DamageCounterRemoval &out)
{
    static const QSet<QString> lineKeys = {
        "Event", "ActiveZones", "ValidTarget", "ReplaceWith", "PreventionEffect", "AlwaysReplace", "Description"};
    const QString target = r.param(QStringLiteral("ValidTarget")).trimmed();
    const bool needsCounter = target == QLatin1String("Card.Self+counters_GE1_P1P1");
    const bool prevention = r.param(QStringLiteral("PreventionEffect")).trimmed() == QLatin1String("True");
    if (r.kind != QLatin1String("Event") || r.api != QLatin1String("DamageDone") || !detail::onlyKeys(r, lineKeys) ||
        r.param(QStringLiteral("ActiveZones")).trimmed() != QLatin1String("Battlefield") ||
        (!needsCounter && target != QLatin1String("Card.Self")) || !prevention ||
        r.param(QStringLiteral("AlwaysReplace")).trimmed() != QLatin1String("True")) {
        return false;
    }
    const ScriptAbility body = ScriptAbility::parse(face.svars.value(r.param(QStringLiteral("ReplaceWith")).trimmed()));
    static const QSet<QString> bodyKeys = {"Defined",    "CounterType",    "CounterNum",
                                           "SubAbility", "RememberAmount", "RememberRemoved"};
    const QString defined = body.param(QStringLiteral("Defined")).trimmed();
    if (!body.isValid() || body.kind != QLatin1String("DB") || body.api != QLatin1String("RemoveCounter") ||
        !detail::onlyKeys(body, bodyKeys) ||
        (!defined.isEmpty() && defined != QLatin1String("Self") && defined != QLatin1String("ReplacedTarget"))) {
        return false;
    }
    // The counter kinds the server names: +1/+1 and -1/-1 have their own names, any other is its lowercase type.
    const QString rawType = body.param(QStringLiteral("CounterType")).trimmed();
    const QString counterType = rawType == QLatin1String("P1P1")       ? QStringLiteral("+1/+1")
                                : rawType == QLatin1String("M1M1")     ? QStringLiteral("-1/-1")
                                : rawType == QLatin1String("EYESTALK") ? QStringLiteral("eyestalk")
                                                                       : QString();
    if (counterType.isEmpty()) {
        return false;
    }
    const QString num = body.param(QStringLiteral("CounterNum")).trimmed();
    bool literal = false;
    const int count = num.toInt(&literal);
    const bool thatMany = !literal && (num == QLatin1String("ReplaceCount$DamageAmount") ||
                                       face.svars.value(num).trimmed() == QLatin1String("ReplaceCount$DamageAmount"));
    if (!thatMany && (!literal || count < 1)) {
        return false;
    }
    // The tail after the removal runs in the same resolve: every link must be one a DamageDone body can plan.
    const QString tailSvar = body.param(QStringLiteral("SubAbility")).trimmed();
    const ScriptAbility tail = tailSvar.isEmpty() ? ScriptAbility() : ScriptAbility::parse(face.svars.value(tailSvar));
    if (!tailSvar.isEmpty() && !damageChainOk(face, tail)) {
        return false;
    }
    out.counterType = counterType;
    out.count = thatMany ? 0 : count;
    out.thatMany = thatMany;
    out.needsCounter = needsCounter;
    out.tail = tail;
    return true;
}

/// DAMAGE-AMOUNT: a permanent's `Event$ DamageDone | ReplaceWith$ <SVar>` line that doubles the damage, adds or
/// prevents a literal N of it, or raises an amount below the holder's power to that power. Sets @p out and returns true
/// only when the filters and the body are understood.
static bool parseDamageAmount(const CardFace &face, const ScriptAbility &r, ReplacementSpec::DamageAmount &out)
{
    const QString bodyText = face.svars.value(r.param(QStringLiteral("ReplaceWith")).trimmed());
    const ScriptAbility replace = ScriptAbility::parse(bodyText);
    // t8-485: "prevent that damage and put that many counters on it instead" lines carry both `Prevent$ True` and
    // `ReplaceWith$`, and a few carry `ExecuteMode$` (per source / per target: how often the replacement runs). The
    // amount reader reads the filters without those keys: every damage assignment is already applied once, and the
    // body reader below judges the rest.
    const bool counterBody =
        replace.isValid() && replace.kind == QLatin1String("DB") && replace.api == QLatin1String("PutCounter");
    const QString execute = r.param(QStringLiteral("ExecuteMode")).trimmed();
    if (!execute.isEmpty() && execute != QLatin1String("PerSource") && execute != QLatin1String("PerTarget")) {
        return false;
    }
    ScriptAbility line = r;
    line.params.removeIf([&](const QPair<QString, QString> &pair) {
        return pair.first == QLatin1String("ExecuteMode") || (counterBody && pair.first == QLatin1String("Prevent"));
    });
    out.filter = parsePrevention(line, true, true);
    if (!out.filter.present) {
        return false;
    }
    // `IsPresent$` / `CheckSVar$` ("as long as CARDNAME is untapped"): measured from the holder's side by the server.
    // `Delirium$ True` is the same named condition `Condition$ Delirium` writes as a flag.
    StaticCondition gate = StaticCondition::parseParams(line);
    if (line.has(QStringLiteral("Delirium"))) {
        if (line.param(QStringLiteral("Delirium")).trimmed() != QLatin1String("True") || gate.conditional) {
            return false;
        }
        gate.conditional = true;
        gate.named = QStringLiteral("Delirium");
    }
    if (gate.conditional) {
        if (!gate.measurable(face.svars)) {
            return false;
        }
        out.filter.condition = gate;
        for (const auto &[key, value] : line.params) {
            if (StaticCondition::isGateKey(key) || key == QLatin1String("Delirium")) {
                settle(out.filter.permanentReasons, RefusalReason::fromLegacy(QStringLiteral("prevent:") + key));
            }
        }
    }
    if (!out.filter.amountOp.isEmpty()) {
        // `DamageAmount$ <op><n>` bounds the damage: the server checks it for every line it applies.
        settle(out.filter.permanentReasons, RefusalReason::fromLegacy(QStringLiteral("prevent:DamageAmount")));
    }
    if (!replace.isValid() || replace.kind != QLatin1String("DB")) {
        return false;
    }
    const bool prevention = r.param(QStringLiteral("PreventionEffect")).trimmed() == QLatin1String("True");
    // `DamageAmount$ LT<X> | VarValue$ <X>` with X the holder's power is one rule ("less than its power becomes its
    // power"), so the bound is part of the mode instead of a filter.
    const QString var = replace.param(QStringLiteral("VarValue")).trimmed();
    const bool raises = replace.api == QLatin1String("ReplaceEffect") && !var.isEmpty() &&
                        r.param(QStringLiteral("DamageAmount")).trimmed() == QLatin1String("LT") + var &&
                        face.svars.value(var).trimmed() == QLatin1String("Count$CardPower");
    if (raises) {
        settle(out.filter.permanentReasons, RefusalReason::fromLegacy(QStringLiteral("prevent:DamageAmount")));
    }
    // UNPREVENTABLE-EFFECTS: `AlwaysReplace$ True` on a "prevent that damage and put counters" line says the counters
    // come even when nothing could be prevented ("that many"); without it they are "for each 1 damage prevented".
    if (replace.api == QLatin1String("PutCounter") && prevention &&
        r.param(QStringLiteral("AlwaysReplace")).trimmed() == QLatin1String("True")) {
        settle(out.filter.permanentReasons, RefusalReason::fromLegacy(QStringLiteral("prevent:AlwaysReplace")));
    }
    if (replace.api == QLatin1String("ReplaceEffect")) {
        static const QSet<QString> keys = {"VarName", "VarValue"};
        // t8-588: an Effect's once-only amount line ends in the self-exile tail; the server retires the Effect after
        // the first damage event the line changes. A permanent's own line may not carry it (nothing to retire).
        static const QSet<QString> keysWithTail = {"VarName", "VarValue", "SubAbility"};
        const bool onceOnlyTail =
            replace.has(QStringLiteral("SubAbility")) &&
            detail::isSelfExileTail(face.svars.value(replace.param(QStringLiteral("SubAbility")).trimmed()));
        if (prevention || !detail::onlyKeys(replace, onceOnlyTail ? keysWithTail : keys) ||
            replace.param(QStringLiteral("VarName")).trimmed() != QLatin1String("DamageAmount")) {
            return false;
        }
        QString value = replace.param(QStringLiteral("VarValue")).trimmed();
        // The value may name another SVar (`VarValue$ Y` with `Y:ReplaceCount$DamageAmount/Twice`).
        for (int depth = 0;
             depth < 4 && !value.startsWith(QLatin1String("ReplaceCount$")) && face.svars.contains(value); ++depth) {
            value = face.svars.value(value).trimmed();
        }
        if (raises) {
            out.mode = ReplacementSpec::DamageAmount::RaiseToPower;
            return true;
        }
        if (onceOnlyTail) {
            out.filter.retiresEffect = true;
            out.filter.permanentReasons.append(QStringLiteral("prevent:RetiresEffect"));
        }
        if (value == QLatin1String("ReplaceCount$DamageAmount/Twice")) {
            out.mode = ReplacementSpec::DamageAmount::Double;
            return true;
        }
        if (value == QLatin1String("ReplaceCount$DamageAmount/Thrice")) {
            out.mode = ReplacementSpec::DamageAmount::Triple;
            return true;
        }
        if (value == QLatin1String("ReplaceCount$DamageAmount/HalfDown")) {
            out.mode = ReplacementSpec::DamageAmount::HalfDown;
            return true;
        }
        static const QRegularExpression minus(QStringLiteral("^ReplaceCount\\$DamageAmount/Minus\\.([1-9]\\d*)$"));
        const QRegularExpressionMatch taken = minus.match(value);
        if (taken.hasMatch()) {
            out.mode = ReplacementSpec::DamageAmount::Minus;
            out.amount = taken.captured(1).toInt();
            return true;
        }
        static const QRegularExpression plus(QStringLiteral("^ReplaceCount\\$DamageAmount/Plus\\.(.+)$"));
        const QRegularExpressionMatch added = plus.match(value);
        if (added.hasMatch()) {
            out.mode = ReplacementSpec::DamageAmount::Plus;
            const QString tail = added.captured(1);
            bool numeric = false;
            const int n = tail.toInt(&numeric);
            if (numeric) {
                if (n < 1) {
                    return false;
                }
                out.amount = n;
                return true;
            }
            // Plus.<SVar>: a count (power, counters, the chosen number) worked out when the damage is dealt.
            static const QString plusPrefix = QStringLiteral("ReplaceCount$DamageAmount/Plus.");
            QString expr = tail;
            for (int depth = 0; depth < 4; ++depth) {
                if (face.svars.contains(expr)) {
                    expr = face.svars.value(expr).trimmed();
                } else if (expr.startsWith(plusPrefix)) {
                    expr = expr.mid(plusPrefix.size());
                } else {
                    break;
                }
            }
            if (!CountExpr::parseAmount(expr, face.svars).isSupported()) {
                return false;
            }
            out.amountVar = expr;
            return true;
        }
        bool literal = false;
        const int fixed = value.toInt(&literal);
        if (literal && fixed > 0) {
            out.mode = ReplacementSpec::DamageAmount::SetTo;
            out.amount = fixed;
            return true;
        }
        return false;
    }
    if (replace.api == QLatin1String("PutCounter")) {
        // "If damage would be dealt to CARDNAME / another creature you control / equipped creature, (prevent it and)
        // put that many +1/+1 (-1/-1) counters on it instead." The count is the damage or a fixed number.
        static const QSet<QString> keys = {"Defined", "CounterType", "CounterNum"};
        const QString defined = replace.param(QStringLiteral("Defined")).trimmed();
        const QString type = replace.param(QStringLiteral("CounterType")).trimmed();
        QString num = replace.param(QStringLiteral("CounterNum")).trimmed();
        if (num != QLatin1String("ReplaceCount$DamageAmount")) {
            const QString viaSvar = face.svars.value(num).trimmed();
            if (viaSvar == QLatin1String("ReplaceCount$DamageAmount")) {
                num = viaSvar;
            }
        }
        bool literal = false;
        const int fixed = num.toInt(&literal);
        const QString target = r.param(QStringLiteral("ValidTarget")).trimmed();
        // The counters go on a card: a body naming the replaced target can't put them on a player, so the damaged
        // victim must be able to be a card (a bare `ValidTarget$ Player` is the damage run chain's line instead).
        if (defined == QLatin1String("ReplacedTarget") && !out.filter.hasTargetCard) {
            return false;
        }
        // Counters on the holder for damage to something else ("if damage would be dealt to you, put that many
        // counters on CARDNAME instead") are a body the damage body path runs, not an amount.
        if (defined == QLatin1String("Self") && target != QLatin1String("Card.Self") &&
            (!target.startsWith(QLatin1String("Card.Self+")) || target.contains(QLatin1Char(',')))) {
            return false;
        }
        if (!detail::onlyKeys(replace, keys) ||
            (defined != QLatin1String("Self") && defined != QLatin1String("ReplacedTarget") &&
             !(defined == QLatin1String("Equipped") && target.contains(QLatin1String("EquippedBy")))) ||
            (!literal && num != QLatin1String("ReplaceCount$DamageAmount")) || (literal && fixed < 1) ||
            r.has(QStringLiteral("DamageAmount")) || (type != QLatin1String("P1P1") && type != QLatin1String("M1M1"))) {
            return false;
        }
        out.mode = ReplacementSpec::DamageAmount::ToCounters;
        out.counterType = type == QLatin1String("P1P1") ? QStringLiteral("+1/+1") : QStringLiteral("-1/-1");
        out.counterAmount = literal ? fixed : 0;
        out.countersOnHolder = defined == QLatin1String("Self");
        return true;
    }
    if (replace.api == QLatin1String("ReplaceDamage")) {
        // t8-647: a once-only shield ends in the self-exile tail (Dark Sphere's "the next time ... prevent half"); the
        // server retires the Effect after the first damage event the line changes, as it does for ReplaceEffect.
        static const QSet<QString> keys = {"Amount"};
        static const QSet<QString> keysWithTail = {"Amount", "SubAbility"};
        const bool shieldTail =
            replace.has(QStringLiteral("SubAbility")) &&
            detail::isSelfExileTail(face.svars.value(replace.param(QStringLiteral("SubAbility")).trimmed()));
        if (!prevention || !detail::onlyKeys(replace, shieldTail ? keysWithTail : keys)) {
            return false;
        }
        if (shieldTail) {
            out.filter.retiresEffect = true;
            out.filter.permanentReasons.append(QStringLiteral("prevent:RetiresEffect"));
        }
        QString amountText = replace.param(QStringLiteral("Amount")).trimmed();
        if (!amountText.startsWith(QLatin1String("ReplaceCount$"))) {
            const QString viaSvar = face.svars.value(amountText).trimmed();
            amountText = viaSvar.startsWith(QLatin1String("ReplaceCount$")) ? viaSvar : amountText;
        }
        if (amountText == QLatin1String("ReplaceCount$DamageAmount/HalfUp")) {
            out.mode = ReplacementSpec::DamageAmount::HalfUp;
            return true;
        }
        if (amountText == QLatin1String("ReplaceCount$DamageAmount/HalfDown")) {
            out.mode = ReplacementSpec::DamageAmount::HalfDown;
            return true;
        }
        static const QRegularExpression allBut(QStringLiteral("^ReplaceCount\\$DamageAmount/Minus\\.([1-9]\\d*)$"));
        const QRegularExpressionMatch rest = allBut.match(amountText);
        if (rest.hasMatch()) {
            out.mode = ReplacementSpec::DamageAmount::PreventAllButN;
            out.amount = rest.captured(1).toInt();
            return true;
        }
        bool ok = false;
        const int n = amountText.toInt(&ok);
        if (!ok && !amountText.contains(QLatin1String("ReplaceCount$")) &&
            CountExpr::parseAmount(amountText, face.svars).isSupported()) {
            // "prevent X of that damage": X counted from the holder's side when the damage is dealt.
            out.mode = ReplacementSpec::DamageAmount::PreventN;
            out.amountVar = amountText;
            return true;
        }
        if (!ok || n <= 0) {
            return false;
        }
        out.mode = ReplacementSpec::DamageAmount::PreventN;
        out.amount = n;
        return true;
    }
    return false;
}

/// C3b: a permanent's `Event$ DamageDone | ReplaceWith$ <SVar>` line whose body is `DB$ Mill | Defined$ <who> |
/// NumCards$ <ReplaceCount$DamageAmount[/Twice]>` or `DB$ GainLife | Defined$ <who> | LifeAmount$ <the same>`, aimed at
/// players, or `DB$ PutCounter | Defined$ Self | CounterType$ T | CounterNum$ <the same or a literal N>`. Sets @p out
/// and returns true only when every key on the line and the body is understood.
/// S2b: `DB$ ReplaceEffect | VarName$ Affected | VarValue$ <where> | VarType$ ...` and `DB$ ReplaceSplitDamage |
/// DamageTarget$ <where>` send the damage elsewhere. A plain card-to-holder redirect stays with parseDamageRedirect.
static bool parseDamageBody(const CardFace &face, const ScriptAbility &r, ReplacementSpec::DamageBody &out)
{
    if (r.kind != QLatin1String("Event") || r.api != QLatin1String("DamageDone")) {
        return false;
    }
    const QString execute = r.param(QStringLiteral("ExecuteMode")).trimmed();
    const QString always = r.param(QStringLiteral("AlwaysReplace")).trimmed();
    const QString prevention = r.param(QStringLiteral("PreventionEffect")).trimmed();
    const QString damageTarget = r.param(QStringLiteral("DamageTarget")).trimmed();
    if ((!execute.isEmpty() && execute != QLatin1String("PerSource") && execute != QLatin1String("PerTarget")) ||
        (!always.isEmpty() && always != QLatin1String("True")) ||
        (!prevention.isEmpty() && prevention != QLatin1String("True"))) {
        return false;
    }
    // `ReplaceWith$` names an SVar; an inline `DB$ ...` body (t8-487: effectReplacementLine rewrites one) is read too.
    const QString bodyText = face.svars.value(r.param(QStringLiteral("ReplaceWith")).trimmed()).trimmed();
    const ScriptAbility body =
        ScriptAbility::parse(bodyText.isEmpty() ? r.param(QStringLiteral("ReplaceWith")).trimmed() : bodyText);
    if (!body.isValid() || body.kind != QLatin1String("DB")) {
        return false;
    }
    // S2b: the body names where the damage goes instead. `ReplaceEffect` changes the affected entity;
    // `ReplaceSplitDamage` sends at most `Amount$` (1) or the number `VarName$` holds of it.
    QString redirect;
    int split = 0;
    if (body.api == QLatin1String("ReplaceEffect") || body.api == QLatin1String("ReplaceSplitDamage")) {
        const bool splitBody = body.api == QLatin1String("ReplaceSplitDamage");
        static const QSet<QString> replaceKeys = {"VarName", "VarValue", "VarType"};
        static const QSet<QString> splitKeys = {"DamageTarget", "VarName", "DivideShield"};
        if (splitBody ? !detail::onlyKeys(body, splitKeys) : !detail::onlyKeys(body, replaceKeys)) {
            return false;
        }
        if (splitBody) {
            const QString amount = r.param(QStringLiteral("Amount")).trimmed();
            bool ok = false;
            const int next = amount.toInt(&ok);
            if (!amount.isEmpty() && (!ok || next != 1)) {
                return false;
            }
            const QString divide = body.param(QStringLiteral("DivideShield")).trimmed();
            if (!divide.isEmpty() && divide != QLatin1String("True")) {
                return false;
            }
            split = 1;
            const QString var = body.param(QStringLiteral("VarName")).trimmed();
            if (!var.isEmpty()) {
                // The split is the number the shield SVar holds. Only a literal `Number$N` is known while parsing:
                // one stored at resolve time (Shining Shoal's ShieldAmount) stays manual.
                static const QRegularExpression literalNumber(QStringLiteral("^Number\\$(\\d{1,4})$"));
                const QRegularExpressionMatch m = literalNumber.match(face.svars.value(var).trimmed());
                if (!m.hasMatch() || m.captured(1).toInt() <= 0 ||
                    (!amount.isEmpty() && amount.toInt() != m.captured(1).toInt())) {
                    return false;
                }
                split = m.captured(1).toInt();
            }
            redirect = body.param(QStringLiteral("DamageTarget")).trimmed();
        } else {
            if (body.param(QStringLiteral("VarName")).trimmed() != QLatin1String("Affected")) {
                return false;
            }
            const QString type = body.param(QStringLiteral("VarType")).trimmed();
            if (type != QLatin1String("Card") && type != QLatin1String("Player") &&
                type != QLatin1String("GameEntity")) {
                return false;
            }
            redirect = body.param(QStringLiteral("VarValue")).trimmed();
        }
        const bool sameTarget = damageTarget.isEmpty() || damageTarget == redirect ||
                                ((damageTarget == QLatin1String("Self") && redirect == QLatin1String("EffectSource")) ||
                                 (damageTarget == QLatin1String("EffectSource") && redirect == QLatin1String("Self")));
        if (redirect.isEmpty() || !sameTarget) {
            return false;
        }
        if (split == 0 && redirect == QLatin1String("Self")) {
            // Already read as a DamageRedirectLine (C3a): the holder takes the damage. Only the split form of it is
            // new here.
            return false;
        }
        if (redirect == QLatin1String("Self") || redirect == QLatin1String("EffectSource")) {
            out.redirectTo = ReplacementSpec::DamageBody::Holder;
        } else if (redirect == QLatin1String("You")) {
            out.redirectTo = ReplacementSpec::DamageBody::Controller;
        } else if (redirect == QLatin1String("ReplacedSourceController")) {
            out.redirectTo = ReplacementSpec::DamageBody::SourceController;
        } else if (redirect == QLatin1String("ReplacedTargetController")) {
            // t8-904: Treacherous Link sends damage to the damaged card's controller.
            out.redirectTo = ReplacementSpec::DamageBody::VictimController;
        } else if (redirect == QLatin1String("Remembered")) {
            out.redirectTo = ReplacementSpec::DamageBody::Remembered;
        } else if (redirect == QLatin1String("Enchanted") || redirect == QLatin1String("Equipped")) {
            // t6-repl-dmg-redirect: Pariah / Pariah's Shield send the damage to the permanent the aura or equipment
            // is attached to.
            out.redirectTo = ReplacementSpec::DamageBody::AttachedTo;
        } else {
            return false;
        }
    }
    // `AlwaysReplace$`, `ExecuteMode$`, `DamageTarget$` and (for a split body) `Amount$` are read here; the filter
    // parser sees the rest.
    ScriptAbility filterLine = r;
    filterLine.params.clear();
    for (const auto &[key, value] : r.params) {
        if (key != QLatin1String("AlwaysReplace") && key != QLatin1String("ExecuteMode") &&
            key != QLatin1String("DamageTarget") && (split == 0 || key != QLatin1String("Amount"))) {
            filterLine.params.append({key, value});
        }
    }
    out.filter = parsePrevention(filterLine, true, /*allowGate=*/true);
    const ReplacementSpec::Prevention &f = out.filter;
    // t5b-repl-dmg-redirect: an Effect's line (no ActiveZones, or ActiveZones$ Command) may send damage to what the
    // Effect remembers; the server plans that body for Effect hosts too (hasDamageRedirectBody). A chosen source's
    // card lives on the Effect, not in the line, so the body scan could never match it: that shape stays manual.
    if (r.param(QStringLiteral("ValidSource")).contains(QLatin1String("ChosenCard"))) {
        return false;
    }
    // t5b-repl-dmg-split: a card can be the victim (EffectSource, or a remembered/imprinted card stripped by
    // effectReplacementLine), so the target may be a card instead of a player. An Effect's line has no board of its
    // own: its filters are read when nothing but the holder-relative forms is left.
    const QString zones = r.param(QStringLiteral("ActiveZones")).trimmed();
    const bool effectHost = zones.isEmpty() || zones == QLatin1String("Command");
    // t6-repl-dmg-redirect: a permanent's own line may be gated ("as long as CARDNAME is untapped", Pariah's Shield's
    // "while equipped"). The server measures the gate from the holder; an Effect's line has no board of its own.
    const StaticCondition gate = StaticCondition::parseParams(filterLine);
    if (gate.conditional) {
        if (effectHost || !gate.measurable(face.svars)) {
            return false;
        }
        out.filter.condition = gate;
    }
    const bool redirectToRemembered = redirect == QLatin1String("Remembered");
    const bool redirectToSourceController = redirect == QLatin1String("ReplacedSourceController");
    const bool hasVictim = f.targetYou || f.targetPlayer || f.targetOpponent || f.targetEnchantedPlayer ||
                           f.targetChosenPlayer || f.targetChosenCtrl || f.hasTargetCard;
    // Only a redirect body reads a card victim: the Mill/GainLife/PutCounter bodies name a player.
    // t8-904: an Effect's redirect to the damage source's controller may name no victim (Reverberation: damage from
    // the remembered source to anything); the source is what it filters.
    const bool victimless =
        effectHost && f.anyTarget && redirectToSourceController && r.has(QStringLiteral("ValidSource")) && !hasVictim;
    const bool redirectToVictimController = redirect == QLatin1String("ReplacedTargetController");
    if ((!victimless && (f.anyTarget || !hasVictim)) || (f.hasTargetCard && redirect.isEmpty()) ||
        (redirectToVictimController && (!f.hasTargetCard || effectHost)) ||
        (!f.permanentSupported() && !(effectHost && f.reasons.isEmpty())) ||
        (f.hasTargetCard && !redirectToRemembered && !redirectToVictimController && !effectHost)) {
        return false;
    }
    if (!redirect.isEmpty()) {
        out.api = ReplacementSpec::DamageBody::Redirect;
        out.split = split;
        out.prevention = prevention == QLatin1String("True");
        out.alwaysReplace = always == QLatin1String("True");
        return true;
    }
    if (body.api == QLatin1String("PutCounter")) {
        // Counters on the permanent holding the line, as many as the damage or a literal number.
        static const QSet<QString> counterKeys = {"Defined", "CounterType", "CounterNum", "SpellDescription",
                                                  "StackDescription"};
        const QString type = body.param(QStringLiteral("CounterType")).trimmed();
        QString num = body.param(QStringLiteral("CounterNum")).trimmed();
        if (!detail::onlyKeys(body, counterKeys) ||
            body.param(QStringLiteral("Defined")).trimmed() != QLatin1String("Self") || type.isEmpty() ||
            type.contains(QLatin1Char(','))) {
            return false;
        }
        bool literal = false;
        const int fixed = num.toInt(&literal);
        if (literal) {
            if (fixed <= 0) {
                return false;
            }
            out.fixedCount = fixed;
        } else {
            if (!num.startsWith(QLatin1String("ReplaceCount$"))) {
                num = face.svars.value(num).trimmed();
            }
            if (num == QLatin1String("ReplaceCount$DamageAmount")) {
                out.multiplier = 1;
            } else if (num == QLatin1String("ReplaceCount$DamageAmount/Twice")) {
                out.multiplier = 2;
            } else {
                return false;
            }
        }
        out.api = ReplacementSpec::DamageBody::PutCounter;
        out.who = ReplacementSpec::DamageBody::You;
        out.counterType = type;
        out.prevention = prevention == QLatin1String("True");
        out.alwaysReplace = always == QLatin1String("True");
        return true;
    }
    const bool mill = body.api == QLatin1String("Mill");
    if (!mill && body.api != QLatin1String("GainLife")) {
        return false;
    }
    static const QSet<QString> millKeys = {"Defined", "NumCards", "SpellDescription", "StackDescription"};
    static const QSet<QString> gainKeys = {"Defined", "LifeAmount", "SpellDescription", "StackDescription"};
    if (!detail::onlyKeys(body, mill ? millKeys : gainKeys)) {
        return false;
    }
    const QString who = body.param(QStringLiteral("Defined"), QStringLiteral("You")).trimmed();
    if (who == QLatin1String("ReplacedTarget")) {
        out.who = ReplacementSpec::DamageBody::Victim;
    } else if (who == QLatin1String("You")) {
        out.who = ReplacementSpec::DamageBody::You;
    } else if (who == QLatin1String("Opponent") && mill) {
        out.who = ReplacementSpec::DamageBody::Opponents;
    } else {
        return false;
    }
    QString amount = body.param(QString::fromLatin1(mill ? "NumCards" : "LifeAmount")).trimmed();
    if (!amount.startsWith(QLatin1String("ReplaceCount$"))) {
        amount = face.svars.value(amount).trimmed();
    }
    if (amount == QLatin1String("ReplaceCount$DamageAmount")) {
        out.multiplier = 1;
    } else if (amount == QLatin1String("ReplaceCount$DamageAmount/Twice")) {
        out.multiplier = 2;
    } else {
        return false;
    }
    out.api = mill ? ReplacementSpec::DamageBody::Mill : ReplacementSpec::DamageBody::GainLife;
    out.prevention = prevention == QLatin1String("True");
    out.alwaysReplace = always == QLatin1String("True");
    return true;
}

/// t5b: true when @p raw is an amount a DamageDone body can read: a positive literal, or `X` (directly or through
/// SVars) resolving to `ReplaceCount$DamageAmount` with a form the planner binds to the damage it replaces.
static bool damageBodyAmountOk(const CardFace &face, const QString &raw, bool allowLiteral = false)
{
    QString text = raw.trimmed();
    if (text.isEmpty()) {
        text = QStringLiteral("1"); // Forge's default for a missing count
    }
    for (int depth = 0; depth < 4 && !text.startsWith(QLatin1String("ReplaceCount$")) && face.svars.contains(text);
         ++depth) {
        text = face.svars.value(text).trimmed();
    }
    // t8-484: the number an earlier part of the replacement remembered (the counters a removal line took off) is
    // bound when the body is planned, so a link may read it.
    if (text == QLatin1String("Remembered$Amount") || text.startsWith(QLatin1String("Count$RememberedNumber")) ||
        text.startsWith(QLatin1String("Count$RememberedSize"))) {
        return true;
    }
    bool ok = false;
    const int literal = text.toInt(&ok);
    if (ok) {
        return allowLiteral && literal >= 1;
    }
    static const QString prefix = QStringLiteral("ReplaceCount$DamageAmount");
    if (!text.startsWith(prefix)) {
        return false;
    }
    static const QRegularExpression form(
        QStringLiteral("^/(Twice|Thrice|HalfUp|HalfDown|Minus\\.[1-9]\\d*|Plus\\.[1-9]\\d*)$"));
    const QString suffix = text.mid(prefix.size());
    return suffix.isEmpty() || form.match(suffix).hasMatch();
}

/// t5b: the APIs a DamageDone run chain can plan. Each one has a branch in damageChainLinkOk; the set also names a
/// DamageDone refusal by its body API (`DamageDone.body:<api>`) so coverage groups by mechanism, not by SVar name.
static const QSet<QString> &damageChainApis()
{
    static const QSet<QString> apis = {"PutCounter",   "RemoveCounter", "DealDamage", "ChangeZone", "ImmediateTrigger",
                                       "GainLife",     "Mill",          "Draw",       "Token",      "Dig",
                                       "HealDamage",   "Cleanup",       "Destroy",    "Sacrifice",  "LosesGame",
                                       "ChoosePlayer", "GainControl"};
    return apis;
}

/// t8-597: Forge's "the Effect is used up" tail: `ChangeZone | Defined$ Self | Origin$ Command | Destination$ Exile`.
static bool isSelfExileTailLink(const ScriptAbility &link)
{
    return link.isValid() && link.kind == QLatin1String("DB") && link.api == QLatin1String("ChangeZone") &&
           link.params.size() == 3 && link.param(QStringLiteral("Defined")).trimmed() == QLatin1String("Self") &&
           link.param(QStringLiteral("Origin")).trimmed() == QLatin1String("Command") &&
           link.param(QStringLiteral("Destination")).trimmed() == QLatin1String("Exile");
}

/// t8-963: the operand of a `ConditionSVarCompare$ <GE|LT><operand>` whose checked SVar reads @p count, or an empty
/// string when the gate is not that one. `Count$ValidGraveyard Card.YouOwn` / `Count$ValidExile Card.IsRemembered`
/// are the only counts a DamageDone chain can measure.
static QString damageGateOperand(const CardFace &face, const ScriptAbility &link, const QString &count, const char *op)
{
    const QString compare = link.param(QStringLiteral("ConditionSVarCompare")).trimmed();
    if (face.svars.value(link.param(QStringLiteral("ConditionCheckSVar")).trimmed()).trimmed() != count ||
        !compare.startsWith(QLatin1String(op)) || !damageBodyAmountOk(face, compare.mid(2))) {
        return {};
    }
    return compare.mid(2);
}

/// t8-963: Nefarious Lich's gated move: `ChangeZone | Origin$ Graveyard | Destination$ Exile | DefinedPlayer$
/// ReplacedTarget | RememberChanged$ True | ConditionCheckSVar$ <graveyard size> | ConditionSVarCompare$ GE<X>`. The
/// move runs only when the graveyard holds at least X cards.
static bool isGatedGraveyardExile(const CardFace &face, const ScriptAbility &link)
{
    return link.api == QLatin1String("ChangeZone") && link.has(QStringLiteral("ConditionCheckSVar")) &&
           link.param(QStringLiteral("Origin")).trimmed() == QLatin1String("Graveyard") &&
           link.param(QStringLiteral("Destination")).trimmed() == QLatin1String("Exile") &&
           link.param(QStringLiteral("DefinedPlayer")).trimmed() == QLatin1String("ReplacedTarget") &&
           link.param(QStringLiteral("RememberChanged")).trimmed() == QLatin1String("True") &&
           link.param(QStringLiteral("Mandatory")).trimmed() == QLatin1String("True") &&
           !damageGateOperand(face, link, QStringLiteral("Count$ValidGraveyard Card.YouOwn"), "GE").isEmpty() &&
           damageGateOperand(face, link, QStringLiteral("Count$ValidGraveyard Card.YouOwn"), "GE") ==
               link.param(QStringLiteral("ChangeNum")).trimmed();
}

/// t5b: one link of a DamageDone run chain: a PutCounter / RemoveCounter / GainLife / Draw / Token / Dig / Mill /
/// DealDamage / ChangeZone / ImmediateTrigger whose parameters the planner reads, with no target of its own and no
/// condition.
static bool damageChainLinkOk(const CardFace &face, const ScriptAbility &link)
{
    if (!link.isValid() || link.kind != QLatin1String("DB") || link.has(QStringLiteral("ValidTgts")) ||
        link.has(QStringLiteral("UnlessCost")) || link.has(QStringLiteral("Optional")) ||
        !damageChainApis().contains(link.api)) {
        return false;
    }
    const QString who = link.param(QStringLiteral("Defined")).trimmed();
    const auto whoOk = [&who](const QStringList &forms) { return who.isEmpty() || forms.contains(who); };
    if (link.api == QLatin1String("PutCounter")) {
        static const QSet<QString> keys = {"Defined",    "CounterType",      "CounterNum",
                                           "SubAbility", "SpellDescription", "StackDescription"};
        static const QStringList forms = {"Self", "ReplacedTarget", "EffectSource", "Equipped", "Remembered"};
        const QString type = link.param(QStringLiteral("CounterType")).trimmed();
        return detail::onlyKeys(link, keys) && whoOk(forms) && !type.isEmpty() && !type.contains(QLatin1Char(',')) &&
               damageBodyAmountOk(face, link.param(QStringLiteral("CounterNum"), QStringLiteral("1")), true);
    }
    if (link.api == QLatin1String("RemoveCounter")) {
        // Only one fixed kind of counter: taking "any" needs a choice the body doesn't make.
        // t8-597: RememberRemoved$ is read by the Sacrifice link that follows (damageChainOk allows nothing else
        // after it); ReplacedTarget is the damaged card.
        static const QSet<QString> keys = {"Defined",    "CounterType",      "CounterNum",      "RememberRemoved",
                                           "SubAbility", "SpellDescription", "StackDescription"};
        static const QStringList forms = {"Self",       "EffectSource", "Equipped",
                                          "Remembered", "Enchanted",    "ReplacedTarget"};
        const QString type = link.param(QStringLiteral("CounterType")).trimmed();
        return detail::onlyKeys(link, keys) && whoOk(forms) && !type.isEmpty() && type != QLatin1String("Any") &&
               type != QLatin1String("All") && !type.contains(QLatin1Char(',')) &&
               damageBodyAmountOk(face, link.param(QStringLiteral("CounterNum"), QStringLiteral("1")), true);
    }
    if (link.api == QLatin1String("DealDamage")) {
        // Reflected damage goes to a player the planner can name; a creature's damage has its own replacement path.
        // t8-613: DamageSource$ EffectSource is the replacing Effect's own card (Deflecting Palm's damage comes from
        // the spell, not from the source it prevented).
        static const QSet<QString> keys = {"Defined",          "NumDmg",           "SubAbility",
                                           "SpellDescription", "StackDescription", "DamageSource",
                                           "ConditionDefined", "ConditionPresent", "ConditionCompare"};
        static const QStringList forms = {"You",      "ReplacedTarget", "ReplacedPlayer", "ReplacedSourceController",
                                          "Opponent", "Player",         "ReplacedSource"};
        const QString damageSource = link.param(QStringLiteral("DamageSource")).trimmed();
        if (!damageSource.isEmpty() && damageSource != QLatin1String("EffectSource")) {
            return false;
        }
        // t8-831: "if damage from a creature source is prevented this way, deal that much to that creature; from a
        // noncreature source, to the source's controller" (Comeuppance). The gate reads the damage's own source:
        // `ConditionDefined$ ReplacedSource | ConditionPresent$ Card.Creature / Card.nonCreature | ConditionCompare$
        // GE1`.
        const bool gated = link.has(QStringLiteral("ConditionDefined")) ||
                           link.has(QStringLiteral("ConditionPresent")) || link.has(QStringLiteral("ConditionCompare"));
        if (gated) {
            const QString present = link.param(QStringLiteral("ConditionPresent")).trimmed();
            if (link.param(QStringLiteral("ConditionDefined")).trimmed() != QLatin1String("ReplacedSource") ||
                link.param(QStringLiteral("ConditionCompare")).trimmed() != QLatin1String("GE1") ||
                (present != QLatin1String("Card.Creature") && present != QLatin1String("Card.nonCreature"))) {
                return false;
            }
        }
        // A card victim is the damaging creature itself, so it is only read behind the creature gate.
        // The server deals it from the replacing Effect's card, so the link has to say so.
        if (who == QLatin1String("ReplacedSource") &&
            (link.param(QStringLiteral("ConditionPresent")).trimmed() != QLatin1String("Card.Creature") ||
             damageSource != QLatin1String("EffectSource"))) {
            return false;
        }
        return detail::onlyKeys(link, keys) && forms.contains(who) &&
               damageBodyAmountOk(face, link.param(QStringLiteral("NumDmg")), true);
    }
    if (link.api == QLatin1String("ChangeZone") && isSelfExileTailLink(link)) {
        // The server retires the Effect that holds the line; parseDamageChain keeps this tail to an Effect's line.
        return true;
    }
    if (link.api == QLatin1String("ChangeZone")) {
        // The move handler judges the parameters; only the card words a DamageDone body can name are allowed here.
        // t6b: `DefinedPlayer$ ReplacedTarget` picks from the damaged player's zone (Immortal Coil), with Forge's
        // `Mandatory$` making the pick take every card when the zone holds no more than the count.
        static const QSet<QString> keys = {
            "Defined",    "DefinedPlayer",    "Origin",           "Destination",    "Hidden",     "Reveal",
            "Shuffle",    "NoShuffle",        "LibraryPosition",  "Mandatory",      "ChangeType", "ChangeNum",
            "SubAbility", "SpellDescription", "StackDescription", "RememberChanged"};
        // ReplacedTarget: a damage victim that is a card (Weeping Angel shuffles the damaged creature away).
        static const QStringList forms = {"Self",      "EffectSource", "Equipped",
                                          "Enchanted", "Remembered",   "ReplacedTarget"};
        TriggerScope scope;
        scope.replacementBody = true;
        // t8-963: the gate is read by the planner, so the move is judged without it.
        if (isGatedGraveyardExile(face, link)) {
            ScriptAbility bare = link;
            bare.params.clear();
            for (const auto &[key, value] : link.params) {
                if (key != QLatin1String("ConditionCheckSVar") && key != QLatin1String("ConditionSVarCompare")) {
                    bare.params.append({key, value});
                }
            }
            QSet<QString> gatedKeys = keys;
            gatedKeys.unite({"ConditionCheckSVar", "ConditionSVarCompare"});
            return detail::onlyKeys(link, gatedKeys) && checkAbilityLink(bare, false, &face.svars, scope).isEmpty();
        }
        return detail::onlyKeys(link, keys) && (who.isEmpty() || forms.contains(who)) &&
               checkAbilityLink(link, false, &face.svars, scope).isEmpty();
    }
    if (link.api == QLatin1String("LosesGame")) {
        // t8-963: "if fewer cards than that were exiled, you lose the game" (damageChainOk checks what the count
        // reads). The player is the holder's controller.
        static const QSet<QString> keys = {"Defined",    "ConditionCheckSVar", "ConditionSVarCompare",
                                           "SubAbility", "SpellDescription",   "StackDescription"};
        return detail::onlyKeys(link, keys) && whoOk({"You"}) && link.has(QStringLiteral("ConditionCheckSVar")) &&
               !damageGateOperand(face, link, QStringLiteral("Count$ValidExile Card.IsRemembered"), "LT").isEmpty();
    }
    if (link.api == QLatin1String("HealDamage")) {
        // Heals the damage marked on the card it names (Wolverine, Fierce Fighter). The replacement still deals
        // its own damage (`ReplacementResult$ Updated`), so the body only heals what was there before.
        static const QSet<QString> keys = {"Defined", "SubAbility", "SpellDescription", "StackDescription"};
        return detail::onlyKeys(link, keys) && (who.isEmpty() || who == QLatin1String("ReplacedTarget") ||
                                                who == QLatin1String("Self") || who == QLatin1String("Remembered"));
    }
    if (link.api == QLatin1String("ImmediateTrigger")) {
        // The reflexive trigger runs an SVar of the same face; its amounts are the replaced damage when they name one
        // (`ReplaceCount$DamageAmount`). The one shared ImmediateTrigger check reads its keys, conditions, carried
        // objects and amounts in the DamageDone context; only the application's own call is part of the body.
        const QString execute = link.param(QStringLiteral("Execute")).trimmed();
        // t8-484: a reflex that asks for its own target is fine when it resolves as its own offered trigger (the
        // target is chosen then, not while this body is planned); a target form the resolver can't read is not.
        const ScriptAbility reflex = ScriptAbility::parse(face.svars.value(execute));
        if (reflex.has(QStringLiteral("ValidTgts")) &&
            !rules::TargetSpec::parse(reflex.param(QStringLiteral("ValidTgts")), true).isSupported()) {
            return false;
        }
        return checkImmediateTriggerInContext(link, false, &face.svars, immediateTriggerDamageContext())
            .reasons.isEmpty();
    }
    if (link.api == QLatin1String("Destroy")) {
        // t8-597: the damaged card (or the remembered one) is destroyed instead (Kill-Suit Cultist's Effect). A
        // regeneration shield is respected: NoRegen and the other keys stay out.
        static const QSet<QString> keys = {"Defined", "SubAbility", "SpellDescription", "StackDescription"};
        return detail::onlyKeys(link, keys) && (who == QLatin1String("ReplacedTarget") ||
                                                who == QLatin1String("Remembered") || who == QLatin1String("Self"));
    }
    if (link.api == QLatin1String("Sacrifice")) {
        // t8-597: "if you can't, sacrifice it": the holder itself, no choice. With a gate it reads "fewer counters
        // came off than asked" (`Count$RememberedSize` < the damage amount); the server needs that removal first.
        static const QSet<QString> keys = {"SacValid",   "ConditionCheckSVar", "ConditionSVarCompare",
                                           "SubAbility", "SpellDescription",   "StackDescription"};
        // t8-831: "sacrifice that many permanents instead" (Dralnu, Lich Lord): the holder's controller picks that
        // many of their own permanents through the sacrifice handler; the count is the damage the line replaces.
        static const QSet<QString> pickKeys = {"Defined",    "SacValid",         "Amount",
                                               "SubAbility", "SpellDescription", "StackDescription"};
        // Only untyped permanents: the body offers every sacrificable permanent, so a type selector isn't filtered.
        static const QRegularExpression pickable(QStringLiteral("^Permanent(\\.YouCtrl)?$"));
        const QString sacValid = link.param(QStringLiteral("SacValid")).trimmed();
        if (sacValid != QLatin1String("Self")) {
            return detail::onlyKeys(link, pickKeys) && pickable.match(sacValid).hasMatch() &&
                   (!link.has(QStringLiteral("Defined")) ||
                    link.param(QStringLiteral("Defined")).trimmed() == QLatin1String("You")) &&
                   link.has(QStringLiteral("Amount")) &&
                   damageBodyAmountOk(face, link.param(QStringLiteral("Amount")), true);
        }
        if (!detail::onlyKeys(link, keys)) {
            return false;
        }
        if (!link.has(QStringLiteral("ConditionCheckSVar")) && !link.has(QStringLiteral("ConditionSVarCompare"))) {
            return true;
        }
        const QString compare = link.param(QStringLiteral("ConditionSVarCompare")).trimmed();
        return face.svars.value(link.param(QStringLiteral("ConditionCheckSVar")).trimmed()).trimmed() ==
                   QLatin1String("Count$RememberedSize") &&
               compare.startsWith(QLatin1String("LT")) &&
               face.svars.value(compare.mid(2)).trimmed() == QLatin1String("ReplaceCount$DamageAmount");
    }
    if (link.api == QLatin1String("ChoosePlayer")) {
        // t8-1051: "choose an opponent" (Khârn the Betrayer); the pick is read by a GainControl link after it.
        static const QSet<QString> keys = {"Choices", "SubAbility", "SpellDescription", "StackDescription"};
        const QString choices = link.param(QStringLiteral("Choices")).trimmed();
        return detail::onlyKeys(link, keys) && !link.has(QStringLiteral("Defined")) &&
               PlayerSpec::parse(choices).isOpponentsOnly();
    }
    if (link.api == QLatin1String("GainControl")) {
        // t8-1051: the damaged card (the line's holder) goes to the player an earlier ChoosePlayer link picked, with
        // no duration. damageChainOk checks the pick comes first.
        static const QSet<QString> keys = {"NewController", "Defined", "SubAbility", "SpellDescription",
                                           "StackDescription"};
        return detail::onlyKeys(link, keys) &&
               link.param(QStringLiteral("NewController")).trimmed() == QLatin1String("ChosenPlayer") &&
               (who.isEmpty() || who == QLatin1String("Self"));
    }
    if (link.api == QLatin1String("Cleanup")) {
        // Forge's bookkeeping tail: it only clears plan-local memory, which the server does itself.
        static const QSet<QString> keys = {"ClearRemembered", "ClearChosenPlayer", "SubAbility", "SpellDescription",
                                           "StackDescription"};
        return detail::onlyKeys(link, keys);
    }
    if (link.api == QLatin1String("GainLife")) {
        static const QSet<QString> keys = {"Defined", "LifeAmount", "SubAbility", "SpellDescription",
                                           "StackDescription"};
        static const QStringList forms = {"You", "ReplacedTarget", "ReplacedPlayer", "Opponent", "Player"};
        return detail::onlyKeys(link, keys) && whoOk(forms) &&
               damageBodyAmountOk(face, link.param(QStringLiteral("LifeAmount")), true);
    }
    if (link.api == QLatin1String("Mill") || link.api == QLatin1String("Draw")) {
        static const QSet<QString> keys = {"Defined", "NumCards", "SubAbility", "SpellDescription", "StackDescription"};
        static const QStringList forms = {"You",      "ReplacedTarget", "ReplacedPlayer", "ReplacedSourceController",
                                          "Opponent", "Player"};
        // `Defined$ CardController & ReplacedTarget` (Sokrates): both players draw. The controller of the card that
        // holds the line is the line's controller ("You") and the damaged player is ReplacedTarget.
        bool whoRead = whoOk(forms);
        const QStringList joined = PlayerSpec::joinedParts(who);
        if (!whoRead && !joined.isEmpty()) {
            whoRead = true;
            for (const QString &word : joined) {
                whoRead = whoRead && (word == QLatin1String("CardController") || forms.contains(word));
            }
        }
        return detail::onlyKeys(link, keys) && whoRead &&
               damageBodyAmountOk(face, link.param(QStringLiteral("NumCards"), QStringLiteral("1")), true);
    }
    if (link.api == QLatin1String("Token")) {
        static const QSet<QString> keys = {"TokenAmount", "TokenScript",      "TokenOwner",
                                           "SubAbility",  "SpellDescription", "StackDescription"};
        return detail::onlyKeys(link, keys) && who.isEmpty() &&
               (link.param(QStringLiteral("TokenOwner")).trimmed().isEmpty() ||
                link.param(QStringLiteral("TokenOwner")).trimmed() == QLatin1String("You")) &&
               !link.param(QStringLiteral("TokenScript")).trimmed().isEmpty() &&
               damageBodyAmountOk(face, link.param(QStringLiteral("TokenAmount")), true);
    }
    if (link.api == QLatin1String("Dig")) {
        static const QSet<QString> digKeys = {"DigNum",           "ChangeNum",        "ChangeValid",
                                              "Reveal",           "NoReveal",         "Defined",
                                              "DestinationZone",  "DestinationZone2", "LibraryPosition2",
                                              "SpellDescription", "StackDescription", "SubAbility"};
        const QString zone2 = link.param(QStringLiteral("DestinationZone2")).trimmed();
        const QString pos2 = link.param(QStringLiteral("LibraryPosition2")).trimmed();
        return detail::onlyKeys(link, digKeys) && whoOk({"You", "ReplacedPlayer", "ReplacedTarget"}) &&
               link.has(QStringLiteral("DigNum")) &&
               damageBodyAmountOk(face, link.param(QStringLiteral("DigNum")), true) &&
               (!link.has(QStringLiteral("ChangeNum")) ||
                link.param(QStringLiteral("ChangeNum")).trimmed() == QLatin1String("All") ||
                damageBodyAmountOk(face, link.param(QStringLiteral("ChangeNum")), true)) &&
               (zone2.isEmpty() || zone2 == QLatin1String("Graveyard") || zone2 == QLatin1String("Library")) &&
               (pos2.isEmpty() || (pos2 == QLatin1String("-1") && zone2 != QLatin1String("Graveyard"))) &&
               // t8-613: only the Effect's self-exile tail may follow a dig (Bone Mask exiles what it digs).
               (!link.has(QStringLiteral("SubAbility")) || isSelfExileTailLink(ScriptAbility::parse(face.svars.value(
                                                               link.param(QStringLiteral("SubAbility")).trimmed()))));
    }
    return false;
}

/// t5b: every link of @p first (followed through `SubAbility$`) is a link a DamageDone run chain can plan.
static bool damageChainOk(const CardFace &face, const ScriptAbility &first)
{
    QSet<QString> seen;
    ScriptAbility link = first;
    bool removedRemembered = false;
    bool playerChosen = false;
    bool gatedExile = false;
    bool gatedExileLost = false; // the loss that must follow a gated exile was seen
    QString gatedExileCount;
    for (int count = 0; link.isValid(); ++count) {
        if (count >= 8 || !damageChainLinkOk(face, link)) {
            return false;
        }
        // t8-597: the removed count is only read by a Sacrifice gate; any other link reading it is not planned.
        if (removedRemembered && link.api != QLatin1String("Sacrifice") && link.api != QLatin1String("Cleanup")) {
            return false;
        }
        // t8-1051: a GainControl naming the chosen player needs the pick before it.
        if (link.api == QLatin1String("ChoosePlayer")) {
            playerChosen = true;
        }
        if (link.api == QLatin1String("GainControl") && !playerChosen) {
            return false;
        }
        if (link.api == QLatin1String("RemoveCounter") && link.has(QStringLiteral("RememberRemoved"))) {
            removedRemembered = true;
        }
        // t8-963: the loss reads what the gated exile before it remembered, against the same amount.
        if (link.api == QLatin1String("LosesGame")) {
            if (!gatedExile || damageGateOperand(face, link, QStringLiteral("Count$ValidExile Card.IsRemembered"),
                                                 "LT") != gatedExileCount) {
                return false;
            }
            gatedExileLost = true;
        }
        if (isGatedGraveyardExile(face, link)) {
            gatedExile = true;
            gatedExileCount = link.param(QStringLiteral("ChangeNum")).trimmed();
        }
        const QString next = link.param(QStringLiteral("SubAbility")).trimmed();
        if (next.isEmpty()) {
            // t8-963: the gate only makes sense with the loss behind it; a gated exile alone would do nothing
            // when the graveyard is short.
            if (gatedExile && !gatedExileLost) {
                return false;
            }
            // A chain whose body is only a self-exile tail is not a real damage replacement — it's a prevention
            // shield. Refuse when the entire chain is just the tail (no other step).
            if (isSelfExileTailLink(link)) {
                return count > 0;
            }
            return true;
        }
        if (seen.contains(next)) {
            return false;
        }
        seen.insert(next);
        link = ScriptAbility::parse(face.svars.value(next));
    }
    return false;
}

/// t5b: APIs whose `Defined$` names a player (the rest name cards or objects).
static bool isPlayerDefinedApi(const QString &api)
{
    static const QSet<QString> apis = {"Draw", "Mill", "GainLife", "Discard"};
    return apis.contains(api);
}

/// t5b: the player words a Draw run-chain link can name. `Replaced*` are the draw's own players; the rest are the
/// ones the replacement planner resolves from its context.
static bool drawChainPlayerOk(const QString &who)
{
    if (who.isEmpty()) {
        return true;
    }
    // review-G1: the `Replaced*` words are the replacement's own; the rest are PlayerSpec words.
    static const QSet<QString> replaced = {"ReplacedPlayer", "ReplacedTarget", "ReplacedSourceController"};
    if (replaced.contains(who)) {
        return true;
    }
    const PlayerSpec spec = PlayerSpec::parse(who);
    return spec.kind == PlayerSpec::Kind::You || spec.kind == PlayerSpec::Kind::Each || spec.isOpponentsOnly();
}

/// t5b: one link of a Draw run chain: an API the draw gate's body planner can run, with no target of its own, no
/// unless-cost, no optional prompt, no condition the planner can't measure and a player word drawChainPlayerOk names.
static bool drawChainLinkOk(const CardFace &face, const ScriptAbility &link, const TriggerScope &scope)
{
    if (!link.isValid() || link.kind != QLatin1String("DB") || link.has(QStringLiteral("ValidTgts")) ||
        link.has(QStringLiteral("UnlessCost")) || link.has(QStringLiteral("Optional")) ||
        link.has(QStringLiteral("ConditionDefined")) || link.has(QStringLiteral("RememberDrawn")) ||
        !checkAbilityLink(link, false, &face.svars, scope).isEmpty()) {
        return false;
    }
    static const QSet<QString> apis = {"WinsGame", "LosesGame",  "Cleanup",    "Dig",  "DigUntil", "GenericChoice",
                                       "Draw",     "ChangeZone", "PutCounter", "Mill", "Token",    "GainLife"};
    if (!apis.contains(link.api)) {
        return false;
    }
    static const QSet<QString> playerApis = {"Draw", "Mill", "GainLife"};
    return !playerApis.contains(link.api) || drawChainPlayerOk(link.param(QStringLiteral("Defined")).trimmed());
}

/// t5b: every link of @p first (followed through `SubAbility$`) is one a Draw run chain can plan.
static bool drawChainOk(const CardFace &face, const ScriptAbility &first)
{
    TriggerScope scope;
    scope.replacementBody = true;
    QSet<QString> seen;
    ScriptAbility link = first;
    for (int count = 0; link.isValid(); ++count) {
        if (count >= 8 || !drawChainLinkOk(face, link, scope)) {
            return false;
        }
        const QString next = link.param(QStringLiteral("SubAbility")).trimmed();
        if (next.isEmpty()) {
            return true;
        }
        if (seen.contains(next)) {
            return false;
        }
        seen.insert(next);
        link = ScriptAbility::parse(face.svars.value(next));
    }
    return false;
}

/// t5b: a permanent's `Event$ DamageDone | ValidTarget$ <player selector> | ReplaceWith$ <SVar>` line whose body is
/// a chain of PutCounter/GainLife/Draw/Token/Dig/Mill links the planner can run. The damage amount is bound to the
/// body's `ReplaceCount$DamageAmount` amounts when it is planned.
static bool parseDamageChain(const CardFace &face, const ScriptAbility &r, ReplacementSpec::DamageBody &out)
{
    // A permanent's own line names ActiveZones$ Battlefield; an Effect's line (Kill-Suit Cultist's "next time damage
    // would be dealt to that creature") names none (or Command) and is read the same way.
    const QString zones = r.param(QStringLiteral("ActiveZones")).trimmed();
    const bool effectHost = zones.isEmpty() || zones == QLatin1String("Command");
    if (r.kind != QLatin1String("Event") || r.api != QLatin1String("DamageDone") ||
        (!effectHost && zones != QLatin1String("Battlefield")) || !r.has(QStringLiteral("ReplaceWith"))) {
        return false;
    }
    // t8-613: a chosen source (`Card.ChosenCardStrict`) is a shield tied to the card a ChooseSource link picked; that
    // shield carries no body, so a line with a body would run for every source. It stays manual.
    if (r.param(QStringLiteral("ValidSource")).contains(QLatin1String("ChosenCard"))) {
        return false;
    }
    const QString svar = r.param(QStringLiteral("ReplaceWith")).trimmed();
    const ScriptAbility body = ScriptAbility::parse(face.svars.value(svar));
    if (svar.isEmpty() || !body.isValid()) {
        return false;
    }
    ScriptAbility filterLine = r;
    filterLine.params.clear();
    for (const auto &[key, value] : r.params) {
        // `Prevent$ True | ReplaceWith$ <body>` (Sokrates) reads as `PreventionEffect$ True`: the damage is prevented
        // and the body runs in its place.
        if (key != QLatin1String("AlwaysReplace") && key != QLatin1String("ExecuteMode") &&
            key != QLatin1String("DamageTarget") && key != QLatin1String("Prevent")) {
            filterLine.params.append({key, value});
        }
    }
    // t8-597: the self-exile tail ends an Effect; a permanent's own line has no Effect to end.
    if (!effectHost) {
        for (ScriptAbility link = body;
             link.isValid() && !link.param(QStringLiteral("SubAbility")).trimmed().isEmpty();) {
            link = ScriptAbility::parse(face.svars.value(link.param(QStringLiteral("SubAbility")).trimmed()));
            if (isSelfExileTailLink(link)) {
                return false;
            }
        }
    }
    out.filter = parsePrevention(filterLine, true);
    const ReplacementSpec::Prevention &f = out.filter;
    if (!damageChainOk(face, body)) {
        return false;
    }
    // A player or a card can be the damaged victim (a creature is a card).
    if (!f.permanentSupported() || !(f.targetYou || f.targetPlayer || f.targetOpponent || f.targetEnchantedPlayer ||
                                     f.targetChosenPlayer || f.targetChosenCtrl || f.hasTargetCard)) {
        return false;
    }
    out.api = ReplacementSpec::DamageBody::Chain;
    out.prevention = r.param(QStringLiteral("PreventionEffect")).trimmed() == QLatin1String("True") ||
                     r.param(QStringLiteral("Prevent")).trimmed() == QLatin1String("True");
    out.alwaysReplace = r.param(QStringLiteral("AlwaysReplace")).trimmed() == QLatin1String("True");
    out.updated = r.param(QStringLiteral("ReplacementResult")).trimmed() == QLatin1String("Updated");
    return true;
}

/// `Event$ Untap | ValidCard$ <selector> | ValidStepTurnToController$ You | Layer$ CantHappen` on a permanent,
/// optionally gated (`CheckSVar$`, `IsPresent$`, `Condition$`...) so it holds only while the condition does.
static bool parseUntapBlock(const ScriptAbility &r, ReplacementSpec::UntapBlock &out, bool effectHeld = false)
{
    // `AddSVar$` only feeds Forge's AI; the condition parameters are read by StaticCondition below.
    static const QSet<QString> keys = {"ValidCard", "ValidStepTurnToController", "Layer", "ActiveZones", "Secondary",
                                       "AddSVar"};
    const bool keysRead = std::all_of(r.params.cbegin(), r.params.cend(), [](const auto &pair) {
        return keys.contains(pair.first) || StaticCondition::isGateKey(pair.first) || isIgnoredParam(pair.first);
    });
    if (r.kind != QLatin1String("Event") || r.api != QLatin1String("Untap") || r.has(QStringLiteral("ReplaceWith")) ||
        !keysRead || r.param(QStringLiteral("Layer")).trimmed() != QLatin1String("CantHappen")) {
        return false;
    }
    // Without ValidStepTurnToController the line stops every untap (step and effects).
    out.stepOnly = r.has(QStringLiteral("ValidStepTurnToController"));
    if (out.stepOnly) {
        const QString step = r.param(QStringLiteral("ValidStepTurnToController")).trimmed();
        out.activator = effectHeld && step == QLatin1String("Player.Activator");
        out.rememberedPlayer = effectHeld && step == QLatin1String("Player.IsRemembered");
        if (step != QLatin1String("You") && !out.activator && !out.rememberedPlayer) {
            return false;
        }
    }
    // An Effect's line with no step holds the cards it remembers through every untap, step and effect alike
    // (Spider-Woman: "can't become untapped for as long as you control her"). Without a remembered set it has no
    // permanent whose own untap effects it could stop, so only the all-remembered form is read (checked below).
    const QString zones = r.param(QStringLiteral("ActiveZones")).trimmed();
    if (!zones.isEmpty() && zones != QLatin1String("Battlefield")) {
        return false;
    }
    const QString subject = r.param(QStringLiteral("ValidCard")).trimmed();
    // `ChosenType` / `ChosenColor` read the choice on the permanent carrying the line; other chosen objects stay
    // manual.
    const QString unchosen =
        QString(subject).remove(QStringLiteral("ChosenType")).remove(QStringLiteral("ChosenColor"));
    if (effectHeld) {
        // Every alternative must read the remembered set, and nothing else may name it. R1: or none of them names it,
        // and the line holds everything its selector names ("lands you control don't untap during your next untap
        // step"); that form needs the Effect controller's own step, since nothing else says whose step it holds.
        const QStringList alternatives = subject.split(QLatin1Char(','), Qt::SkipEmptyParts);
        bool allRemembered = !alternatives.isEmpty();
        bool noneRemembered = !alternatives.isEmpty();
        for (const QString &alternative : alternatives) {
            const bool reads = alternative.contains(QLatin1String(".IsRemembered"));
            if (QString(alternative).remove(QStringLiteral("IsRemembered")).contains(QLatin1String("Remembered"))) {
                return false;
            }
            allRemembered = allRemembered && reads;
            noneRemembered = noneRemembered && !reads;
        }
        if (alternatives.isEmpty() || unchosen.contains(QLatin1String("Chosen")) ||
            (!allRemembered && !noneRemembered) || (!out.stepOnly && !allRemembered)) {
            return false;
        }
        // A line whose subject names no remembered card needs the step to be the Effect's own (activator): a
        // remembered player can come from any remembered set, so `Player.IsRemembered` holds cards the same way.
        if (noneRemembered && !out.activator && !out.rememberedPlayer) {
            return false;
        }
        out.rememberedCards = allRemembered;
    } else if (subject.isEmpty() || subject.contains(QLatin1String("Remembered")) ||
               unchosen.contains(QLatin1String("Chosen"))) {
        return false;
    }
    out.validCard = ValidSelector::parse(subject);
    // The plain presence count the untap-effect walk still reads (it has no StaticCondition of its own).
    if (r.has(QStringLiteral("IsPresent"))) {
        const QString present = r.param(QStringLiteral("IsPresent")).trimmed();
        out.hasPresent = true;
        out.present = ValidSelector::parse(present);
        if (!out.present.isSupported() || present.contains(QLatin1String("Remembered")) ||
            present.contains(QLatin1String("Chosen"))) {
            return false;
        }
        const QString compare = r.param(QStringLiteral("PresentCompare"), QStringLiteral("GE1")).trimmed();
        static const QRegularExpression shape(QStringLiteral("^(LE|LT|GE|GT|EQ)(\\d+)$"));
        const QRegularExpressionMatch m = shape.match(compare);
        if (!m.hasMatch()) {
            return false;
        }
        out.presentOp = m.captured(1);
        out.presentN = m.captured(2).toInt();
    } else if (r.has(QStringLiteral("PresentCompare"))) {
        return false;
    }
    out.condition = StaticCondition::parseParams(r);
    if (out.condition.conditional && !out.condition.isSupported()) {
        return false;
    }
    return out.validCard.isSupported();
}

bool ReplacementSpec::parseEffectUntapBlock(const ScriptAbility &line, UntapBlock &out)
{
    out = UntapBlock();
    return parseUntapBlock(line, out, true);
}

/// `Event$ Untap | ValidCard$ <selector> | ValidStepTurnToController$ You | ReplaceWith$ <SVar>` where the SVar is
/// `DB$ RemoveCounter | Defined$ ReplacedCard | CounterType$ T | CounterNum$ N|All`, optionally followed by Bewitching
/// Leechcraft's tail (`RememberRemoved$ True | SubAbility$ <DB$ Untap | Defined$ Self | ConditionCheckSVar$ X>` then a
/// cleanup, X being the remembered size).
static bool
parseUntapCounterRemoval(const CardFace &face, const ScriptAbility &r, ReplacementSpec::UntapCounterBlock &out)
{
    static const QSet<QString> keys = {"ValidCard", "ValidStepTurnToController", "ReplaceWith", "ActiveZones",
                                       "Secondary"};
    const bool keysRead = std::all_of(r.params.cbegin(), r.params.cend(), [](const auto &pair) {
        return keys.contains(pair.first) || StaticCondition::isGateKey(pair.first) || isIgnoredParam(pair.first);
    });
    if (r.kind != QLatin1String("Event") || r.api != QLatin1String("Untap") || !keysRead ||
        r.param(QStringLiteral("ValidStepTurnToController")).trimmed() != QLatin1String("You")) {
        return false;
    }
    const QString zones = r.param(QStringLiteral("ActiveZones")).trimmed();
    if (!zones.isEmpty() && zones != QLatin1String("Battlefield")) {
        return false;
    }
    const QString subject = r.param(QStringLiteral("ValidCard")).trimmed();
    if (subject.isEmpty() || subject.contains(QLatin1String("Remembered")) ||
        subject.contains(QLatin1String("Chosen"))) {
        return false;
    }
    const ScriptAbility body = ScriptAbility::parse(face.svars.value(r.param(QStringLiteral("ReplaceWith")).trimmed()));
    static const QSet<QString> bodyKeys = {"Defined", "CounterType", "CounterNum", "RememberRemoved", "SubAbility"};
    if (!body.isValid() || body.kind != QLatin1String("DB") || body.api != QLatin1String("RemoveCounter") ||
        !detail::onlyKeys(body, bodyKeys) ||
        body.param(QStringLiteral("Defined")).trimmed() != QLatin1String("ReplacedCard")) {
        return false;
    }
    const QString type = body.param(QStringLiteral("CounterType")).trimmed();
    const QString num = body.param(QStringLiteral("CounterNum")).trimmed();
    bool numOk = false;
    const int amount = num.toInt(&numOk);
    if (type.isEmpty() || type.contains(QLatin1Char(',')) || type == QLatin1String("Any") ||
        (num != QLatin1String("All") && (!numOk || amount < 1))) {
        return false;
    }
    out.untapIfRemoved = false;
    if (body.has(QStringLiteral("SubAbility")) || body.has(QStringLiteral("RememberRemoved"))) {
        if (body.param(QStringLiteral("RememberRemoved")).trimmed() != QLatin1String("True")) {
            return false;
        }
        const ScriptAbility untap =
            ScriptAbility::parse(face.svars.value(body.param(QStringLiteral("SubAbility")).trimmed()));
        static const QSet<QString> untapKeys = {"Defined", "ConditionCheckSVar", "SubAbility"};
        if (!untap.isValid() || untap.kind != QLatin1String("DB") || untap.api != QLatin1String("Untap") ||
            !detail::onlyKeys(untap, untapKeys) ||
            untap.param(QStringLiteral("Defined")).trimmed() != QLatin1String("Self")) {
            return false;
        }
        const QString check = untap.param(QStringLiteral("ConditionCheckSVar")).trimmed();
        if (check.isEmpty() || face.svars.value(check).trimmed() != QLatin1String("Count$RememberedSize")) {
            return false;
        }
        // Only the default compare (GE1) is read, and only a cleanup may follow.
        const ScriptAbility tail =
            ScriptAbility::parse(face.svars.value(untap.param(QStringLiteral("SubAbility")).trimmed()));
        if (untap.has(QStringLiteral("SubAbility")) &&
            (!tail.isValid() || tail.api != QLatin1String("Cleanup") || tail.has(QStringLiteral("SubAbility")))) {
            return false;
        }
        out.untapIfRemoved = true;
    }
    out.validCard = ValidSelector::parse(subject);
    out.counterType = type;
    out.amount = num == QLatin1String("All") ? 0 : amount;
    out.condition = StaticCondition::parseParams(r);
    if (out.condition.conditional && !out.condition.measurable(face.svars)) {
        return false;
    }
    return out.validCard.isSupported();
}

/// `Event$ RemoveCounter | ValidCard$ <selector> | ValidCounterType$ STUN | Layer$ CantHappen
/// [| ActiveZones$ Battlefield]`: the matching permanents keep their stun counters. Only the stun counter is read: the
/// untap step is the one removal the server runs itself.
static bool parseStunRemovalBlock(const ScriptAbility &r, ReplacementSpec::StunRemovalBlock &out)
{
    static const QSet<QString> keys = {"ValidCard", "ValidCounterType", "Layer", "ActiveZones", "Secondary"};
    const bool keysRead = std::all_of(r.params.cbegin(), r.params.cend(), [](const auto &pair) {
        return keys.contains(pair.first) || StaticCondition::isGateKey(pair.first) || isIgnoredParam(pair.first);
    });
    if (r.kind != QLatin1String("Event") || r.api != QLatin1String("RemoveCounter") ||
        r.has(QStringLiteral("ReplaceWith")) || !keysRead ||
        r.param(QStringLiteral("Layer")).trimmed() != QLatin1String("CantHappen") ||
        r.param(QStringLiteral("ValidCounterType")).trimmed().compare(QLatin1String("STUN"), Qt::CaseInsensitive) !=
            0) {
        return false;
    }
    const QString zones = r.param(QStringLiteral("ActiveZones")).trimmed();
    if (!zones.isEmpty() && zones != QLatin1String("Battlefield")) {
        return false;
    }
    const QString subject = r.param(QStringLiteral("ValidCard")).trimmed();
    if (subject.isEmpty() || subject.contains(QLatin1String("Remembered")) ||
        subject.contains(QLatin1String("Chosen"))) {
        return false;
    }
    out.validCard = ValidSelector::parse(subject);
    if (!out.validCard.isSupported()) {
        return false;
    }
    out.condition = StaticCondition::parseParams(r);
    return !out.condition.conditional || out.condition.isSupported();
}

/// `Event$ TurnFaceUp | ValidCard$ <selector> | Layer$ CantHappen [| ActiveZones$ Battlefield]
/// [| PlayerTurn$ True]` on a permanent: the matching permanents can't be turned face up (Karlov Watchdog,
/// Unable to Scream).
static bool parseTurnFaceUpBlock(const ScriptAbility &r, ReplacementSpec::TurnFaceUpBlock &out)
{
    static const QSet<QString> keys = {"ValidCard", "Layer", "ActiveZones", "Secondary", "PlayerTurn"};
    const bool keysRead = std::all_of(r.params.cbegin(), r.params.cend(), [](const auto &pair) {
        return keys.contains(pair.first) || StaticCondition::isGateKey(pair.first) || isIgnoredParam(pair.first);
    });
    if (r.kind != QLatin1String("Event") || r.api != QLatin1String("TurnFaceUp") ||
        r.has(QStringLiteral("ReplaceWith")) || !keysRead ||
        r.param(QStringLiteral("Layer")).trimmed() != QLatin1String("CantHappen")) {
        return false;
    }
    const QString zones = r.param(QStringLiteral("ActiveZones")).trimmed();
    if (!zones.isEmpty() && zones != QLatin1String("Battlefield")) {
        return false;
    }
    const QString subject = r.param(QStringLiteral("ValidCard")).trimmed();
    // A remembered or chosen subject needs a set the flip command does not have.
    if (subject.isEmpty() || subject.contains(QLatin1String("Remembered")) ||
        subject.contains(QLatin1String("Chosen"))) {
        return false;
    }
    out.validCard = ValidSelector::parse(subject);
    if (!out.validCard.isSupported()) {
        return false;
    }
    out.condition = StaticCondition::parseParams(r);
    // `PlayerTurn$` means the same as `Condition$` here, and only an AB line reads it in parseParams.
    const QString playerTurn = r.param(QStringLiteral("PlayerTurn")).trimmed();
    if (!playerTurn.isEmpty()) {
        if (playerTurn.compare(QLatin1String("True"), Qt::CaseInsensitive) == 0) {
            out.condition.conditional = true;
            out.condition.named = QStringLiteral("PlayerTurn");
        } else if (playerTurn.compare(QLatin1String("False"), Qt::CaseInsensitive) == 0) {
            out.condition.conditional = true;
            out.condition.named = QStringLiteral("NotPlayerTurn");
        } else {
            return false;
        }
    }
    return !out.condition.conditional || out.condition.isSupported();
}

/// `Event$ TurnFaceUp | ValidCard$ Card.Self | ReplaceWith$ <SVar: DB$ PutCounter | Defined$ Self |
/// CounterType[s]$ T[,T...] | CounterNum$ N> [| ActiveZones$ Battlefield | Secondary$ True]`: the counters a
/// face-down permanent gets as it is turned face up (Bubble Smuggler, Hooded Hydra, Crowd-Control Warden).
static bool
parseTurnFaceUpCounters(const CardFace &face, const ScriptAbility &r, ReplacementSpec::TurnFaceUpCounters &out)
{
    static const QSet<QString> lineKeys = {"ValidCard", "ReplaceWith", "ActiveZones", "Secondary"};
    if (r.kind != QLatin1String("Event") || r.api != QLatin1String("TurnFaceUp") || !detail::onlyKeys(r, lineKeys)) {
        return false;
    }
    const QString zones = r.param(QStringLiteral("ActiveZones")).trimmed();
    if ((!zones.isEmpty() && zones != QLatin1String("Battlefield")) ||
        r.param(QStringLiteral("ValidCard")).trimmed() != QLatin1String("Card.Self")) {
        return false;
    }
    const ScriptAbility put = ScriptAbility::parse(face.svars.value(r.param(QStringLiteral("ReplaceWith")).trimmed()));
    static const QSet<QString> bodyKeys = {"Defined", "CounterType", "CounterTypes", "CounterNum"};
    if (!put.isValid() || put.kind != QLatin1String("DB") || put.api != QLatin1String("PutCounter") ||
        !detail::onlyKeys(put, bodyKeys) || put.param(QStringLiteral("Defined")).trimmed() != QLatin1String("Self") ||
        put.has(QStringLiteral("CounterType")) == put.has(QStringLiteral("CounterTypes"))) {
        return false;
    }
    const QString types = put.param(put.has(QStringLiteral("CounterType")) ? QStringLiteral("CounterType")
                                                                           : QStringLiteral("CounterTypes"))
                              .trimmed();
    for (const QString &type : types.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
        const QString name = type.trimmed();
        if (name.isEmpty() || name.startsWith(QLatin1String("EACH"), Qt::CaseInsensitive)) {
            return false;
        }
        out.counterTypes.append(name);
    }
    if (out.counterTypes.isEmpty()) {
        return false;
    }
    const QString amount = put.param(QStringLiteral("CounterNum"), QStringLiteral("1")).trimmed();
    bool ok = false;
    const int literal = amount.toInt(&ok);
    if (ok) {
        if (literal <= 0) {
            return false;
        }
        out.counterNum = literal;
        return true;
    }
    // A computed amount is read at apply time against the permanent being turned up.
    if (!CountExpr::parseAmount(amount, face.svars).isSupported()) {
        return false;
    }
    out.counterExpr = amount;
    return true;
}

/// T8-511: `Event$ TurnFaceUp | ValidCard$ Card.Self | ReplaceWith$ <SVar>` where the SVar asks the controller a
/// question as the permanent turns up: which form of itself it becomes (Aquamorph Entity's `GenericChoice` of
/// Clone branches), what it attaches to (Gift of Doom's `Attach`), or what it copies (Vesuvan Shapeshifter's
/// `Clone | Duration$ UntilFacedown`).
static bool parseTurnFaceUpPrompt(const CardFace &face, const ScriptAbility &r, ReplacementSpec::TurnFaceUpPrompt &out)
{
    static const QSet<QString> lineKeys = {"ValidCard", "ReplaceWith", "ActiveZones",       "Secondary",
                                           "Optional",  "Description", "ReplacementResult", "Layer"};
    if (r.kind != QLatin1String("Event") || r.api != QLatin1String("TurnFaceUp") || !detail::onlyKeys(r, lineKeys) ||
        r.param(QStringLiteral("ValidCard")).trimmed() != QLatin1String("Card.Self")) {
        return false;
    }
    const QString zones = r.param(QStringLiteral("ActiveZones")).trimmed();
    if (!zones.isEmpty() && zones != QLatin1String("Battlefield")) {
        return false;
    }
    const QString svarName = r.param(QStringLiteral("ReplaceWith")).trimmed();
    const ScriptAbility body = ScriptAbility::parse(face.svars.value(svarName));
    if (svarName.isEmpty() || !body.isValid() || body.kind != QLatin1String("DB")) {
        return false;
    }
    const bool optional =
        r.param(QStringLiteral("Optional")).trimmed().compare(QLatin1String("True"), Qt::CaseInsensitive) == 0;
    if (body.api == QLatin1String("GenericChoice")) {
        static const QSet<QString> keys = {"Defined", "Choices"};
        if (!detail::onlyKeys(body, keys) || body.param(QStringLiteral("Defined")).trimmed() != QLatin1String("You")) {
            return false;
        }
        for (const QString &raw : body.param(QStringLiteral("Choices")).split(QLatin1Char(','), Qt::SkipEmptyParts)) {
            const QString name = raw.trimmed();
            CopySpec branch;
            if (name.isEmpty() || !CopySpec::parse(ScriptAbility::parse(face.svars.value(name)), face.svars, branch) ||
                !branch.isSupported() || branch.api != CopySpec::Api::Clone ||
                branch.defined != QLatin1String("Self") || !branch.choices.isEmpty()) {
                return false;
            }
            out.branches.append(name);
        }
        if (out.branches.size() < 2) {
            return false;
        }
        out.optional = optional;
        out.kind = ReplacementSpec::TurnFaceUpPrompt::Kind::Branch;
        return true;
    }
    if (body.api == QLatin1String("Attach")) {
        static const QSet<QString> keys = {"Choices", "ChoiceTitle", "Object", "Optional", "AILogic", "Defined"};
        const QString choices = body.param(QStringLiteral("Choices")).trimmed();
        if (!detail::onlyKeys(body, keys) || choices.isEmpty() ||
            body.param(QStringLiteral("Object")).trimmed() != QLatin1String("Self") ||
            !ValidSelector::parse(choices).isSupported()) {
            return false;
        }
        out.choices = choices;
        out.choiceTitle = body.param(QStringLiteral("ChoiceTitle")).trimmed();
        out.optional =
            optional ||
            body.param(QStringLiteral("Optional")).trimmed().compare(QLatin1String("True"), Qt::CaseInsensitive) == 0;
        out.kind = ReplacementSpec::TurnFaceUpPrompt::Kind::Attach;
        return true;
    }
    if (body.api == QLatin1String("Clone")) {
        CopySpec clone;
        if (!CopySpec::parse(body, face.svars, clone) || !clone.isSupported() || clone.api != CopySpec::Api::Clone ||
            clone.choices.isEmpty() || !clone.cloneTarget.isEmpty() || clone.choiceZone == QLatin1String("Exile") ||
            (clone.duration != CopySpec::Duration::Permanent && clone.duration != CopySpec::Duration::UntilFaceDown)) {
            return false;
        }
        out.clone = clone;
        out.choices = clone.choices;
        out.optional = optional || clone.optional;
        out.kind = ReplacementSpec::TurnFaceUpPrompt::Kind::Clone;
        return true;
    }
    return false;
}

namespace
{
/// The ManaPool index (0..5 = WUBRGC) of a `ReplaceType$`/`ReplaceColor$`/`ReplaceOnly$` value: a colour letter or a
/// colour name, -1 otherwise.
int manaTypeIndex(const QString &text)
{
    const QString value = text.trimmed().toLower();
    if (value == QLatin1String("c") || value == QLatin1String("colorless")) {
        return static_cast<int>(wubrgLetters().size()); // colourless follows the five colours
    }
    return wubrgIndexCi(value);
}

/// MANA-PRODUCE-REPLACE: reads the `ReplaceWith$` body of a `ProduceMana` line (`DB$ ReplaceMana | ReplaceType$ W |
/// ReplaceColor$ Chosen | ReplaceAmount$ 2 | ReplaceOnly$ W`). A body that is not a ReplaceMana, or a value the
/// server does not read, leaves @c unreadable (the tap is then refused).
void parseManaProduceBody(const CardFace &face, const ScriptAbility &line, ReplacementSpec::ManaProduce &out)
{
    const QString svar = line.param(QStringLiteral("ReplaceWith")).trimmed();
    if (svar.isEmpty()) {
        out.unreadable = true;
        return;
    }
    const ScriptAbility body = ScriptAbility::parse(face.svars.value(svar));
    static const QSet<QString> bodyKeys = {"ReplaceType", "ReplaceMana", "ReplaceColor", "ReplaceAmount",
                                           "ReplaceOnly"};
    if (!body.isValid() || body.kind != QLatin1String("DB") || body.api != QLatin1String("ReplaceMana") ||
        !detail::onlyKeys(body, bodyKeys)) {
        out.unreadable = true;
        return;
    }
    out.bodyRead = true;
    for (const ScriptAbility &ability : face.abilities) {
        if (ability.api != QLatin1String("Effect")) {
            continue;
        }
        for (const QString &name :
             ability.param(QStringLiteral("ReplacementEffects")).split(QLatin1Char(','), Qt::SkipEmptyParts)) {
            if (ScriptAbility::parse(face.svars.value(name.trimmed())).params == line.params) {
                out.effectHeld = true;
            }
        }
    }
    QString typeText = body.param(QStringLiteral("ReplaceType")).trimmed();
    bool fromReplaceMana = false;
    if (typeText.isEmpty()) {
        typeText = body.param(QStringLiteral("ReplaceMana")).trimmed();
        fromReplaceMana = true;
    }
    if (!typeText.isEmpty()) {
        out.singleMana = fromReplaceMana;
        if (typeText.compare(QLatin1String("Any"), Qt::CaseInsensitive) == 0) {
            out.chooseAny = true;
        } else {
            out.type = manaTypeIndex(typeText);
            if (out.type < 0) {
                out.unreadable = true;
            }
        }
    }
    if (body.has(QStringLiteral("ReplaceColor"))) {
        const QString text = body.param(QStringLiteral("ReplaceColor")).trimmed();
        if (text.compare(QLatin1String("Chosen"), Qt::CaseInsensitive) == 0) {
            out.needsChoice = true;
        } else {
            out.color = manaTypeIndex(text);
            if (out.color < 0) {
                out.unreadable = true;
            }
        }
    }
    if (body.has(QStringLiteral("ReplaceAmount"))) {
        bool ok = false;
        const int amount = body.param(QStringLiteral("ReplaceAmount")).trimmed().toInt(&ok);
        if (!ok || amount < 1) {
            out.unreadable = true;
        } else {
            out.amountMultiplier = amount;
        }
    }
    if (body.has(QStringLiteral("ReplaceOnly"))) {
        out.only = manaTypeIndex(body.param(QStringLiteral("ReplaceOnly")));
        if (out.only < 0) {
            out.unreadable = true;
        }
    }
    if (out.chooseAny && (body.has(QStringLiteral("ReplaceColor")) || body.has(QStringLiteral("ReplaceAmount")))) {
        out.unreadable = true; // a colour choice combined with another change is not read
    }
    if (!out.replacesMana()) {
        out.unreadable = true; // a body that changes nothing, or a colour the server would have to pick
    }
}

/// MANA-PRODUCE-GATE: reads the filters (and ReplaceMana body) of a `ProduceMana` line (see
/// ReplacementSpec::ManaProduce).
ReplacementSpec::ManaProduce parseManaProduce(const CardFace &face, const ScriptAbility &line)
{
    ReplacementSpec::ManaProduce out;
    out.present = true;
    static const QSet<QString> known = {"ActiveZones", "ValidCard",   "ValidActivator", "ManaAmount",
                                        "ValidSA",     "ReplaceWith", "Secondary"};
    for (const auto &[key, value] : line.params) {
        if (!known.contains(key) && !isIgnoredParam(key)) {
            out.unreadable = true;
        }
    }
    for (const QString &zone : line.param(QStringLiteral("ActiveZones")).split(QLatin1Char(','), Qt::SkipEmptyParts)) {
        out.activeZones.append(zone.trimmed());
    }
    if (line.has(QStringLiteral("ValidCard"))) {
        out.hasValidCard = true;
        out.validCard = ValidSelector::parse(line.param(QStringLiteral("ValidCard")).trimmed());
        if (!out.validCard.isSupported()) {
            out.unreadable = true;
        }
    }
    if (line.has(QStringLiteral("ValidActivator"))) {
        const QString who = line.param(QStringLiteral("ValidActivator")).trimmed();
        out.activator = who == QLatin1String("You")        ? ReplacementSpec::ManaProduce::You
                        : who == QLatin1String("Opponent") ? ReplacementSpec::ManaProduce::Opponent
                        : who == QLatin1String("Player")   ? ReplacementSpec::ManaProduce::AnyActivator
                                                           : ReplacementSpec::ManaProduce::Other;
    }
    if (line.has(QStringLiteral("ManaAmount"))) {
        out.hasAmount = true;
        if (!parseLiteralCompare(line.param(QStringLiteral("ManaAmount")).trimmed(), out.amount)) {
            out.unreadable = true;
        }
    }
    if (line.has(QStringLiteral("ValidSA"))) {
        const QStringList alternatives =
            line.param(QStringLiteral("ValidSA")).split(QLatin1Char(','), Qt::SkipEmptyParts);
        out.spellOnly = !alternatives.isEmpty();
        for (const QString &alternative : alternatives) {
            const QString text = alternative.trimmed();
            if (text == QLatin1String("SpellAbility.YouCtrl")) {
                out.controllerOnly = true;
                out.spellOnly = false; // an ability is not a spell
            } else if (text != QLatin1String("Spell") && !text.startsWith(QLatin1String("Spell."))) {
                out.spellOnly = false;
                out.saUnreadable = true;
            }
        }
    }
    parseManaProduceBody(face, line, out);
    return out;
}

/// LOSEMANA-CONVERT: a `LoseMana` line whose body is `DB$ ReplaceMana | ReplaceType$ <colour>` (see
/// ReplacementSpec::LoseManaConvert). `ValidPlayer$` must be absent, `Player` or `You`.
bool parseLoseManaConvert(const CardFace &face, const ScriptAbility &r, ReplacementSpec::LoseManaConvert &out)
{
    static const QSet<QString> lineKeys = {"Event",       "ActiveZones", "ValidPlayer",
                                           "ReplaceWith", "Secondary",   "ReplacementResult"};
    if (r.kind != QLatin1String("Event") || r.api != QLatin1String("LoseMana") || !detail::onlyKeys(r, lineKeys)) {
        return false;
    }
    const QString validPlayer = r.param(QStringLiteral("ValidPlayer")).trimmed();
    if (!validPlayer.isEmpty() && validPlayer != QLatin1String("You") && validPlayer != QLatin1String("Player")) {
        return false;
    }
    const QString svar = r.param(QStringLiteral("ReplaceWith")).trimmed();
    const ScriptAbility body = ScriptAbility::parse(face.svars.value(svar));
    static const QSet<QString> bodyKeys = {"ReplaceType"};
    if (svar.isEmpty() || !body.isValid() || body.kind != QLatin1String("DB") ||
        body.api != QLatin1String("ReplaceMana") || !detail::onlyKeys(body, bodyKeys)) {
        return false;
    }
    const int type = manaTypeIndex(body.param(QStringLiteral("ReplaceType")));
    if (type < 0) {
        return false;
    }
    out.present = true;
    out.type = type;
    out.anyPlayer = validPlayer.isEmpty() || validPlayer == QLatin1String("Player");
    return true;
}

/// `Event$ Counter | ValidSA$ Spell[.<props>][,...] | Layer$ CantHappen [| ActiveZones$ Battlefield]` (optionally with
/// a `ValidCard$` selector other than `Card.Self`, a `ValidCause$` on the countering spell, and a condition judged when
/// the counter resolves). Anything else (an ability kind in ValidSA$, a cause naming an ability) is not read.
bool parseCounterGrant(const ScriptAbility &r, ReplacementSpec::CounterGrant &out)
{
    static const QSet<QString> keys = {"ValidCard", "ValidSA", "Layer", "ActiveZones", "ValidCause", "Secondary"};
    if (r.kind != QLatin1String("Event") || r.api != QLatin1String("Counter") || !detail::onlyKeys(r, keys) ||
        r.param(QStringLiteral("Layer")).trimmed() != QLatin1String("CantHappen") ||
        (!r.param(QStringLiteral("ActiveZones")).trimmed().isEmpty() &&
         r.param(QStringLiteral("ActiveZones")).trimmed() != QLatin1String("Battlefield")) ||
        !r.has(QStringLiteral("ValidSA"))) {
        return false;
    }
    out.condition = StaticCondition::parseParams(r);
    if (out.condition.conditional && !out.condition.isSupported()) {
        return false;
    }
    if (r.has(QStringLiteral("ValidCause"))) {
        QStringList causes;
        for (const QString &part : r.param(QStringLiteral("ValidCause")).split(QLatin1Char(','), Qt::SkipEmptyParts)) {
            const QString text = part.trimmed();
            if (text == QLatin1String("Spell")) {
                causes.append(QStringLiteral("Card"));
            } else if (text.startsWith(QLatin1String("Spell."))) {
                causes.append(QStringLiteral("Card") + text.mid(5));
            } else if (text == QLatin1String("Card") || text.startsWith(QLatin1String("Card."))) {
                causes.append(text);
            } else {
                return false; // an ability, not a spell
            }
        }
        out.cause = ValidSelector::parse(causes.join(QLatin1Char(',')));
        out.hasValidCause = true;
        if (!out.cause.isSupported()) {
            return false;
        }
    }
    if (r.has(QStringLiteral("ValidCard"))) {
        const QString card = r.param(QStringLiteral("ValidCard")).trimmed();
        if (card == QLatin1String("Card.Self") || card.startsWith(QLatin1String("Card.Self+"))) {
            return false;
        }
        out.validCard = ValidSelector::parse(card);
        out.hasValidCard = true;
        if (!out.validCard.isSupported()) {
            return false;
        }
    }
    for (const QString &part : r.param(QStringLiteral("ValidSA")).split(QLatin1Char(','), Qt::SkipEmptyParts)) {
        const QString text = part.trimmed();
        if ((text == QLatin1String("Activated") || text == QLatin1String("Triggered")) && !out.hasValidCard &&
            !out.hasValidCause) {
            (text == QLatin1String("Activated") ? out.activated : out.triggered) = true;
            continue;
        }
        if (text != QLatin1String("Spell") && !text.startsWith(QLatin1String("Spell."))) {
            return false;
        }
        const ValidSelector selector = ValidSelector::parse(QStringLiteral("Card") + text.mid(5));
        if (!selector.isSupported()) {
            return false;
        }
        out.spells.append(selector);
    }
    return !out.spells.isEmpty() || out.activated || out.triggered;
}

/// t8-832: `Event$ GameLoss | ActiveZones$ Command | ValidPlayer$ You | ReplaceWith$ <body>`: the line an Effect holds
/// for its controller (Nira, Hellkite Duelist; Puresteel Angel's emblem; Stunning Reversal). Nothing else on the line.
bool isHeldGameLossBody(const ScriptAbility &line)
{
    static const QSet<QString> keys = {"Event",       "ActiveZones", "ValidPlayer",
                                       "ReplaceWith", "Description", "Secondary"};
    return line.kind == QLatin1String("Event") && line.api == QLatin1String("GameLoss") &&
           line.has(QStringLiteral("ReplaceWith")) && detail::onlyKeys(line, keys) &&
           line.param(QStringLiteral("ActiveZones")).trimmed() == QLatin1String("Command") &&
           line.param(QStringLiteral("ValidPlayer")).trimmed() == QLatin1String("You");
}

/// S5c: `Event$ <GameLoss|GameWin> | ActiveZones$ Battlefield | ValidPlayer$ <You|Opponent|Player> | Layer$
/// CantHappen` (optionally `ValidLoseReason$` / `ValidWinReason$ <reason>`, or an `IsPresent$` gate): the player can't
/// lose (win) the game. Any other line of the event (a `ReplaceWith$` body, a Command-zone emblem) is not read here
/// and stays a notice only.
bool parseGameEndShield(const CardFace &face,
                        const ScriptAbility &r,
                        const QString &event,
                        const QString &reasonKey,
                        ReplacementSpec::GameEndShield &out)
{
    if (r.kind != QLatin1String("Event") || r.api != event) {
        return false;
    }
    const QSet<QString> keys = {"Event",          "ActiveZones", "ValidPlayer",   "Layer",
                                reasonKey,        "Secondary",   "Description",   "IsPresent",
                                "PresentCompare", "PresentZone", "PresentPlayer", "PresentDefined"};
    if (!detail::onlyKeys(r, keys) || r.param(QStringLiteral("Layer")).trimmed() != QLatin1String("CantHappen")) {
        return false;
    }
    const QString zones = r.param(QStringLiteral("ActiveZones")).trimmed();
    if (!zones.isEmpty() && zones != QLatin1String("Battlefield")) {
        return false;
    }
    const QString who = r.param(QStringLiteral("ValidPlayer")).trimmed();
    if (who == QLatin1String("You")) {
        out.who = ReplacementSpec::GameEndShield::Who::You;
    } else if (who == QLatin1String("Opponent")) {
        out.who = ReplacementSpec::GameEndShield::Who::Opponent;
    } else if (who == QLatin1String("Player")) {
        out.who = ReplacementSpec::GameEndShield::Who::Player;
    } else {
        return false;
    }
    // The gate is measured by the server from the holder's side of the board.
    out.condition = StaticCondition::parseParams(r);
    if (!out.condition.measurable(face.svars)) {
        return false;
    }
    out.reason = r.param(reasonKey).trimmed();
    out.present = true;
    return true;
}

/// S5c: `Event$ LifeReduced | ActiveZones$ Battlefield | ValidPlayer$ You[.lifeGE<n>] | Result$ LT<m> |
/// IsDamage$ True | ReplaceWith$ ReduceLoss`, where the body is `DB$ ReplaceEffect | VarName$ Amount | VarValue$ X`,
/// `X` resolves to `ReplaceCount$Amount/LimitMax.Difference`, and `Difference` resolves to
/// `Count$YourLifeTotal/Minus.<floor>` with floor = m. That limits the loss to the player's life above the floor
/// (Worship, Ali from Cairo, Elderscale Wurm, Angel of Grace). Anything else (a doubling, another player, no damage
/// flag, an unread amount) is not read.
bool parseLifeReduced(const CardFace &face, const ScriptAbility &r, ReplacementSpec::LifeReduced &out)
{
    if (r.kind != QLatin1String("Event") || r.api != QLatin1String("LifeReduced")) {
        return false;
    }
    static const QSet<QString> lineKeys = {"Event",
                                           "ActiveZones",
                                           "ValidPlayer",
                                           "Result",
                                           "IsDamage",
                                           "ReplaceWith",
                                           "Description",
                                           "Secondary",
                                           "Condition",
                                           "CheckSVar",
                                           "SVarCompare",
                                           "CheckSecondSVar",
                                           "SecondSVarCompare",
                                           "CheckThirdSVar",
                                           "ThirdSVarCompare",
                                           "IsPresent",
                                           "PresentCompare",
                                           "PresentZone",
                                           "PresentPlayer",
                                           "PresentDefined",
                                           "IsPresent2",
                                           "PresentCompare2",
                                           "PresentZone2",
                                           "PresentPlayer2",
                                           "PlayerTurn",
                                           "Monarch",
                                           "Layer"};
    const QString zones = r.param(QStringLiteral("ActiveZones")).trimmed();
    if (!detail::onlyKeys(r, lineKeys) || (!zones.isEmpty() && zones != QLatin1String("Battlefield"))) {
        return false;
    }
    QString who = r.param(QStringLiteral("ValidPlayer")).trimmed();
    int minLife = 0;
    const qsizetype lifeAt = who.indexOf(QLatin1String(".lifeGE"));
    if (lifeAt >= 0) {
        bool ok = false;
        minLife = who.mid(lifeAt + 7).toInt(&ok);
        if (!ok) {
            return false;
        }
        who = who.left(lifeAt);
    }
    if (who == QLatin1String("Opponent")) {
        out.opponent = true;
    } else if (who != QLatin1String("You")) {
        return false;
    }
    // IsPresent$ / CheckSVar$ gates are measured by the server from the holder's side of the board.
    out.condition = StaticCondition::parseParams(r);
    if (!out.condition.measurable(face.svars)) {
        return false;
    }
    // Archon of Coronation: "as long as you're the monarch, damage doesn't cause you to lose life."
    if (r.has(QStringLiteral("Monarch"))) {
        if (r.param(QStringLiteral("Monarch")).trimmed() != QLatin1String("True") ||
            r.param(QStringLiteral("Layer")).trimmed() != QLatin1String("CantHappen") ||
            r.has(QStringLiteral("ReplaceWith")) || out.opponent ||
            r.param(QStringLiteral("IsDamage")).trimmed() != QLatin1String("True")) {
            return false;
        }
        out.present = true;
        out.monarchOnly = true;
        out.preventAll = true;
        out.damageOnly = true;
        return true;
    }
    // Bloodletter of Aclazotz: "if an opponent would lose life during your turn, they lose twice that much life
    // instead." The body doubles the loss instead of limiting it.
    const ScriptAbility body = ScriptAbility::parse(face.svars.value(r.param(QStringLiteral("ReplaceWith")).trimmed()));
    static const QSet<QString> bodyKeys = {"VarName", "VarValue"};
    if (body.isValid() && body.kind == QLatin1String("DB") && body.api == QLatin1String("ReplaceEffect") &&
        detail::onlyKeys(body, bodyKeys) &&
        body.param(QStringLiteral("VarName")).trimmed() == QLatin1String("Amount") &&
        body.param(QStringLiteral("VarValue")).trimmed() == QLatin1String("ReplaceCount$Amount/Twice")) {
        if (!out.opponent || r.param(QStringLiteral("PlayerTurn")).trimmed() != QLatin1String("True") ||
            r.param(QStringLiteral("IsDamage")).trimmed() == QLatin1String("True") ||
            !r.param(QStringLiteral("Result")).trimmed().isEmpty()) {
            return false;
        }
        out.present = true;
        out.doubles = true;
        out.yourTurn = true;
        out.damageOnly = false;
        return true;
    }
    if (r.param(QStringLiteral("IsDamage")).trimmed() != QLatin1String("True") || out.opponent) {
        return false;
    }
    static const QRegularExpression lt(QStringLiteral("^LT(\\d{1,3})$"));
    const QRegularExpressionMatch result = lt.match(r.param(QStringLiteral("Result")).trimmed());
    if (!result.hasMatch()) {
        return false;
    }
    const int floor = result.captured(1).toInt();
    if (floor < 1 || (lifeAt >= 0 && minLife != floor)) {
        return false;
    }
    if (!body.isValid() || body.kind != QLatin1String("DB") || body.api != QLatin1String("ReplaceEffect") ||
        !detail::onlyKeys(body, bodyKeys) ||
        body.param(QStringLiteral("VarName")).trimmed() != QLatin1String("Amount")) {
        return false;
    }
    QString value = body.param(QStringLiteral("VarValue")).trimmed();
    for (int depth = 0;
         depth < 4 && value != QLatin1String("ReplaceCount$Amount/LimitMax.Difference") && face.svars.contains(value);
         ++depth) {
        value = face.svars.value(value).trimmed();
    }
    if (value != QLatin1String("ReplaceCount$Amount/LimitMax.Difference")) {
        return false;
    }
    // The limited amount is the life above the floor: `Difference:Count$YourLifeTotal/Minus.<floor>`.
    static const QRegularExpression difference(QStringLiteral("^Count\\$YourLifeTotal/Minus\\.(\\d{1,3})$"));
    const QRegularExpressionMatch m = difference.match(face.svars.value(QStringLiteral("Difference")).trimmed());
    if (!m.hasMatch() || m.captured(1).toInt() != floor) {
        return false;
    }
    out.present = true;
    out.floor = floor;
    out.minLife = lifeAt >= 0 ? minLife : 0;
    out.damageOnly = true;
    return true;
}

/// `Event$ Destroy | ActiveZones$ Battlefield | ValidCard$ Card.Self | Regeneration$ True | ReplaceWith$ <SVar:
/// DB$ Regeneration | Defined$ ReplacedCard>` ("if CARDNAME would be destroyed, regenerate it"). The server treats it
/// as an intrinsic regeneration (see ReplacementSpec::SelfRegeneration). Anything else (another subject, a body with
/// more than the plain Regeneration on the replaced card, another zone) is not read.
bool parseSelfRegeneration(const CardFace &face, const ScriptAbility &r)
{
    if (r.kind != QLatin1String("Event") || r.api != QLatin1String("Destroy")) {
        return false;
    }
    static const QSet<QString> lineKeys = {"Event",       "ActiveZones", "ValidCard", "Regeneration",
                                           "ReplaceWith", "Description", "Secondary"};
    const QString zones = r.param(QStringLiteral("ActiveZones")).trimmed();
    if (!detail::onlyKeys(r, lineKeys) ||
        r.param(QStringLiteral("ValidCard")).trimmed() != QLatin1String("Card.Self") ||
        r.param(QStringLiteral("Regeneration")).trimmed() != QLatin1String("True") ||
        (!zones.isEmpty() && zones != QLatin1String("Battlefield"))) {
        return false;
    }
    const ScriptAbility body = ScriptAbility::parse(face.svars.value(r.param(QStringLiteral("ReplaceWith")).trimmed()));
    static const QSet<QString> bodyKeys = {"Defined"};
    return body.isValid() && body.kind == QLatin1String("DB") && body.api == QLatin1String("Regeneration") &&
           detail::onlyKeys(body, bodyKeys) &&
           body.param(QStringLiteral("Defined")).trimmed() == QLatin1String("ReplacedCard");
}

/// `Event$ Destroy | ValidCard$ Card.EnchantedBy | ReplaceWith$ X` on an Aura, X `DB$ Sacrifice | SubAbility$ Y`, Y
/// `DB$ Pump | Defined$ Enchanted | KW$ Indestructible` and nothing else (Crackling Emergence, Harmonious
/// Emergence). The Sacrifice has no Defined/SacValid, so Forge sacrifices the Aura itself. Any other shape is not read.
bool parseEnchantedDestroySacrifice(const CardFace &face, const ScriptAbility &r)
{
    if (r.kind != QLatin1String("Event") || r.api != QLatin1String("Destroy")) {
        return false;
    }
    static const QSet<QString> lineKeys = {"Event",       "ActiveZones", "ValidCard",
                                           "ReplaceWith", "Description", "Secondary"};
    const QString zones = r.param(QStringLiteral("ActiveZones")).trimmed();
    if (!detail::onlyKeys(r, lineKeys) ||
        r.param(QStringLiteral("ValidCard")).trimmed() != QLatin1String("Card.EnchantedBy") ||
        (!zones.isEmpty() && zones != QLatin1String("Battlefield")) ||
        !face.types.split(QLatin1Char(' '), Qt::SkipEmptyParts).contains(QStringLiteral("Aura"))) {
        return false;
    }
    const ScriptAbility body = ScriptAbility::parse(face.svars.value(r.param(QStringLiteral("ReplaceWith")).trimmed()));
    static const QSet<QString> bodyKeys = {"SubAbility"};
    if (!body.isValid() || body.kind != QLatin1String("DB") || body.api != QLatin1String("Sacrifice") ||
        !detail::onlyKeys(body, bodyKeys)) {
        return false;
    }
    const ScriptAbility pump =
        ScriptAbility::parse(face.svars.value(body.param(QStringLiteral("SubAbility")).trimmed()));
    static const QSet<QString> pumpKeys = {"Defined", "KW"};
    return pump.isValid() && pump.kind == QLatin1String("DB") && pump.api == QLatin1String("Pump") &&
           detail::onlyKeys(pump, pumpKeys) &&
           pump.param(QStringLiteral("Defined")).trimmed() == QLatin1String("Enchanted") &&
           pump.param(QStringLiteral("KW")).trimmed() == QLatin1String("Indestructible");
}

/// t8-411 / t8-965: `Event$ Attached | ValidCard$ Card.Self | ReplaceWith$ X` whose body is a chain of one or two
/// `DB$ ChooseColor / ChooseType / NameCard | Defined$ You` SVars linked by `SubAbility$` (Psychic Paper names a card,
/// then a creature type). Only read when the face has an Equip keyword and nothing else that attaches it (the choice
/// rides on the equip ability). @p svarsOut is the chain in order.
bool parseAttachedChooseChain(const CardFace &face, const ScriptAbility &r, QStringList &svarsOut)
{
    if (r.kind != QLatin1String("Event") || r.api != QLatin1String("Attached")) {
        return false;
    }
    static const QSet<QString> lineKeys = {"Event",       "ValidCard",   "ValidTarget", "ReplaceWith",
                                           "ActiveZones", "Description", "Secondary"};
    if (!detail::onlyKeys(r, lineKeys) ||
        r.param(QStringLiteral("ValidCard")).trimmed() != QLatin1String("Card.Self") ||
        r.param(QStringLiteral("ValidTarget")).trimmed() != QLatin1String("Creature") ||
        r.param(QStringLiteral("ActiveZones")).trimmed() != QLatin1String("Battlefield")) {
        return false;
    }
    static const QHash<QString, QSet<QString>> bodyKeys = {
        {QStringLiteral("ChooseColor"), {"Defined", "SubAbility"}},
        {QStringLiteral("ChooseType"), {"Defined", "SubAbility", "Type"}},
        {QStringLiteral("NameCard"), {"Defined", "SubAbility", "ValidCards", "ValidDescription"}}};
    QStringList chain;
    QString name = r.param(QStringLiteral("ReplaceWith")).trimmed();
    while (!name.isEmpty()) {
        if (chain.size() >= 2 || chain.contains(name)) {
            return false;
        }
        const ScriptAbility body = ScriptAbility::parse(face.svars.value(name));
        if (!body.isValid() || body.kind != QLatin1String("DB") || !bodyKeys.contains(body.api) ||
            !detail::onlyKeys(body, bodyKeys.value(body.api)) ||
            body.param(QStringLiteral("Defined")).trimmed() != QLatin1String("You")) {
            return false;
        }
        chain.append(name);
        name = body.param(QStringLiteral("SubAbility")).trimmed();
    }
    if (chain.isEmpty()) {
        return false;
    }
    bool equip = false;
    for (const QString &keyword : face.keywords) {
        equip = equip || keyword.startsWith(QLatin1String("Equip:"));
        if (keyword.startsWith(QLatin1String("Reconfigure")) || keyword.startsWith(QLatin1String("Enchant"))) {
            return false;
        }
    }
    if (!equip) {
        return false;
    }
    // Any other way the face attaches itself would skip the choice.
    auto attaches = [](const QString &text) {
        return text.contains(QLatin1String("$ Attach")) || text.contains(QLatin1String("AttachedTo$")) ||
               text.contains(QLatin1String("Attach "));
    };
    for (const ScriptAbility &a : face.abilities) {
        if (a.api == QLatin1String("Attach")) {
            return false;
        }
    }
    for (auto it = face.svars.cbegin(); it != face.svars.cend(); ++it) {
        if (attaches(it.value())) {
            return false;
        }
    }
    svarsOut = chain;
    return true;
}

} // namespace

bool ReplacementSpec::hasSelfRegeneration(const CardFace &face)
{
    for (const ScriptAbility &r : face.replacements) {
        if (parseSelfRegeneration(face, r)) {
            return true;
        }
    }
    return false;
}

bool ReplacementSpec::hasEnchantedDestroySacrifice(const CardFace &face)
{
    for (const ScriptAbility &r : face.replacements) {
        if (parseEnchantedDestroySacrifice(face, r)) {
            return true;
        }
    }
    return false;
}

QStringList ReplacementSpec::attachedChooseSvars(const CardFace &face)
{
    for (const ScriptAbility &r : face.replacements) {
        QStringList chain;
        if (parseAttachedChooseChain(face, r, chain)) {
            return chain;
        }
    }
    return {};
}

QString ReplacementSpec::attachedChooseColorSvar(const CardFace &face)
{
    const QStringList chain = attachedChooseSvars(face);
    return chain.isEmpty() ? QString() : chain.first();
}

Match ReplacementSpec::matchEnterCause(const QStringList &causes,
                                       const QString &fromZone,
                                       bool cardIsLand,
                                       bool causeControllerIsHolder)
{
    bool unknown = false;
    for (const QString &cause : causes) {
        const Match m = oneEnterCause(cause, fromZone, cardIsLand, causeControllerIsHolder);
        if (m == Match::Yes) {
            return Match::Yes;
        }
        unknown = unknown || m == Match::Unknown;
    }
    return unknown ? Match::Unknown : (causes.isEmpty() ? Match::Yes : Match::No);
}

ReplacementSpec::ExtraTurnSkip ReplacementSpec::ExtraTurnSkip::parse(const ScriptAbility &line)
{
    ExtraTurnSkip out;
    static const QSet<QString> keys = {"Event", "ActiveZones", "ValidPlayer", "ExtraTurn",
                                       "Skip",  "Description", "Secondary"};
    if (!line.isValid() || line.kind != QLatin1String("Event") || line.api != QLatin1String("BeginTurn") ||
        !detail::onlyKeys(line, keys) || line.param(QStringLiteral("ExtraTurn")).trimmed() != QLatin1String("True") ||
        line.param(QStringLiteral("Skip")).trimmed() != QLatin1String("True")) {
        return out;
    }
    const QString zones = line.param(QStringLiteral("ActiveZones")).trimmed();
    if (!zones.isEmpty() && zones != QLatin1String("Battlefield")) {
        return out;
    }
    const QString who = line.param(QStringLiteral("ValidPlayer")).trimmed();
    if (who.isEmpty() || who == QLatin1String("Player")) {
        out.who = Who::EveryPlayer;
    } else if (who == QLatin1String("You")) {
        out.who = Who::Holder;
    } else if (who == QLatin1String("Opponent")) {
        out.who = Who::Opponent;
    } else {
        return out;
    }
    out.present = true;
    return out;
}

namespace
{
template <class T> const T &emptyValue()
{
    static const T kEmpty{};
    return kEmpty;
}

template <class T> const T &variantValue(const ReplacementSpec::Payload &payload)
{
    if (const auto *value = std::get_if<T>(&payload)) {
        return *value;
    }
    return emptyValue<T>();
}

template <class T> const T &boxedValue(const ReplacementSpec::Payload &payload)
{
    if (const auto *value = std::get_if<std::shared_ptr<const T>>(&payload); value && *value) {
        return **value;
    }
    return emptyValue<T>();
}

const ReplacementSpec::UnsupportedData *unsupportedOf(const ReplacementSpec::Payload &payload)
{
    if (const auto *data = std::get_if<std::shared_ptr<const ReplacementSpec::UnsupportedData>>(&payload);
        data && *data) {
        return data->get();
    }
    return nullptr;
}
} // namespace

const ReplacementSpec::EnterTapped &ReplacementSpec::enterTapped() const
{
    return variantValue<EnterTapped>(payload);
}

const QStringList &ReplacementSpec::enterCauses() const
{
    if (const auto *self = std::get_if<EnterTapped>(&payload)) {
        return self->causes;
    }
    if (const auto *global = std::get_if<EntersTappedGlobal>(&payload)) {
        return global->causes;
    }
    return emptyValue<QStringList>();
}

const ValidSelector &ReplacementSpec::entersTappedValid() const
{
    if (const auto *global = std::get_if<EntersTappedGlobal>(&payload)) {
        return global->validCard;
    }
    return emptyValue<ValidSelector>();
}

ReplacementSpec::HolderState ReplacementSpec::entersTappedHolder() const
{
    if (const auto *global = std::get_if<EntersTappedGlobal>(&payload)) {
        return global->holder;
    }
    return HolderState::Any;
}

bool ReplacementSpec::entersTappedSelfExile() const
{
    if (const auto *global = std::get_if<EntersTappedGlobal>(&payload)) {
        return global->selfExile;
    }
    return false;
}

const ReplacementSpec::Redirect &ReplacementSpec::redirect() const
{
    if (const auto *value = std::get_if<Redirect>(&payload)) {
        return *value;
    }
    if (const auto *value = std::get_if<std::shared_ptr<const MoveBodyWithRedirect>>(&payload); value && *value) {
        return (*value)->redirect;
    }
    if (const auto *data = unsupportedOf(payload); data && data->redirect) {
        return *data->redirect;
    }
    return emptyValue<Redirect>();
}

const ReplacementSpec::MoveBody &ReplacementSpec::moveBody() const
{
    if (const auto *value = std::get_if<MoveBody>(&payload)) {
        return *value;
    }
    if (const auto *value = std::get_if<std::shared_ptr<const MoveBodyWithRedirect>>(&payload); value && *value) {
        return (*value)->body;
    }
    if (const auto *data = unsupportedOf(payload); data && data->moveBody) {
        return *data->moveBody;
    }
    return emptyValue<MoveBody>();
}

const ReplacementSpec::MovePrevention &ReplacementSpec::movePrevention() const
{
    return variantValue<MovePrevention>(payload);
}

const ReplacementSpec::CounterAmount &ReplacementSpec::counterAmount() const
{
    if (const auto *value = std::get_if<CounterAmountPayload>(&payload)) {
        return value->amount;
    }
    return emptyValue<CounterAmount>();
}

const LineFilters &ReplacementSpec::filters() const
{
    if (const auto *value = std::get_if<CounterAmountPayload>(&payload); value && value->filters) {
        return *value->filters;
    }
    if (const auto *data = unsupportedOf(payload); data && data->filters) {
        return *data->filters;
    }
    return emptyValue<LineFilters>();
}

const ReplacementSpec::TokenAmount &ReplacementSpec::tokenAmount() const
{
    return variantValue<TokenAmount>(payload);
}

ReplacementSpec::TokenAmount *ReplacementSpec::mutableTokenAmount()
{
    return std::get_if<TokenAmount>(&payload);
}

const ReplacementSpec::ExtraTurnSkip &ReplacementSpec::extraTurnSkip() const
{
    return variantValue<ExtraTurnSkip>(payload);
}

const ReplacementSpec::Prevention &ReplacementSpec::prevention() const
{
    if (const auto *value = std::get_if<std::shared_ptr<const Prevention>>(&payload); value && *value) {
        return **value;
    }
    if (const auto *data = unsupportedOf(payload); data && data->prevention) {
        return *data->prevention;
    }
    return emptyValue<Prevention>();
}

const ReplacementSpec::DamageAmount &ReplacementSpec::damageAmount() const
{
    if (const auto *value = std::get_if<std::shared_ptr<const DamageAmount>>(&payload); value && *value) {
        return **value;
    }
    if (const auto *data = unsupportedOf(payload); data && data->damageAmount) {
        return *data->damageAmount;
    }
    return emptyValue<DamageAmount>();
}

const ReplacementSpec::DamageRedirect &ReplacementSpec::damageRedirect() const
{
    return boxedValue<DamageRedirect>(payload);
}

const ReplacementSpec::DamageBody &ReplacementSpec::damageBody() const
{
    if (const auto *value = std::get_if<std::shared_ptr<const DamageBodyWithChain>>(&payload); value && *value) {
        return (*value)->body;
    }
    return emptyValue<DamageBody>();
}

const ReplacementSpec::DamageCounterRemoval &ReplacementSpec::damageRemoval() const
{
    return variantValue<DamageCounterRemoval>(payload);
}

const ReplacementSpec::LifeGainAmount &ReplacementSpec::lifeGain() const
{
    return boxedValue<LifeGainAmount>(payload);
}

const ReplacementSpec::MillAmount &ReplacementSpec::millAmount() const
{
    return variantValue<MillAmount>(payload);
}

int ReplacementSpec::eventBonus() const
{
    if (kind == ConniveDrawLine || kind == CopySpellAmountLine || kind == ScryAmountLine) {
        if (const int *value = std::get_if<int>(&payload)) {
            return *value;
        }
    }
    return 0;
}

int ReplacementSpec::repeatTimes() const
{
    if (kind == RepeatEventLine) {
        if (const int *value = std::get_if<int>(&payload)) {
            return *value;
        }
    }
    return 1;
}

const ReplacementSpec::DrawAmount &ReplacementSpec::drawAmount() const
{
    return variantValue<DrawAmount>(payload);
}

const ReplacementSpec::RunChain *ReplacementSpec::runChain() const
{
    if (const auto *value = std::get_if<std::shared_ptr<const DamageBodyWithChain>>(&payload); value && *value) {
        return &(*value)->runChain;
    }
    if (const auto *data = unsupportedOf(payload); data && data->runChain) {
        return data->runChain.get();
    }
    return nullptr;
}

void ReplacementSpec::setRunChain(RunChain chain)
{
    if (const auto *value = std::get_if<std::shared_ptr<const DamageBodyWithChain>>(&payload); value && *value) {
        auto copy = std::make_shared<DamageBodyWithChain>(**value);
        copy->runChain = std::move(chain);
        payload = std::move(copy);
        return;
    }
    UnsupportedData data;
    if (const auto *existing = unsupportedOf(payload)) {
        data = *existing;
    }
    data.runChain = std::make_shared<const RunChain>(std::move(chain));
    payload = std::make_shared<const UnsupportedData>(std::move(data));
}

const ReplacementSpec::EnterRedirect &ReplacementSpec::enterRedirect() const
{
    if (const auto *data = unsupportedOf(payload); data && data->enterRedirect) {
        return *data->enterRedirect;
    }
    return emptyValue<EnterRedirect>();
}

const ReplacementSpec::EnterPrompt &ReplacementSpec::enterPrompt() const
{
    if (const auto *value = std::get_if<EnterPrompt>(&payload)) {
        return *value;
    }
    if (const auto *data = unsupportedOf(payload); data && data->enterPrompt) {
        return *data->enterPrompt;
    }
    return emptyValue<EnterPrompt>();
}

const ReplacementSpec::EffectEnterCopy &ReplacementSpec::effectEnterCopy() const
{
    return variantValue<EffectEnterCopy>(payload);
}

const ReplacementSpec::EnterLoseLife &ReplacementSpec::enterLoseLife() const
{
    return variantValue<EnterLoseLife>(payload);
}

const ReplacementSpec::EnterDayTime &ReplacementSpec::enterDayTime() const
{
    return variantValue<EnterDayTime>(payload);
}

const ReplacementSpec::LoseManaConvert &ReplacementSpec::loseManaConvert() const
{
    return variantValue<LoseManaConvert>(payload);
}

const ReplacementSpec::GameEndShield &ReplacementSpec::gameLoss() const
{
    if (kind == GameLossShieldLine) {
        return boxedValue<GameEndShield>(payload);
    }
    return emptyValue<GameEndShield>();
}

const ReplacementSpec::GameEndShield &ReplacementSpec::gameWin() const
{
    if (kind == GameWinShieldLine) {
        return boxedValue<GameEndShield>(payload);
    }
    return emptyValue<GameEndShield>();
}

const ReplacementSpec::LifeReduced &ReplacementSpec::lifeReduced() const
{
    return boxedValue<LifeReduced>(payload);
}

const ReplacementSpec::RememberedCounters &ReplacementSpec::rememberedCounters() const
{
    if (const auto *value = std::get_if<RememberedCounters>(&payload)) {
        return *value;
    }
    if (const auto *data = unsupportedOf(payload); data && data->rememberedCounters) {
        return *data->rememberedCounters;
    }
    return emptyValue<RememberedCounters>();
}

const ReplacementSpec::ManaProduce &ReplacementSpec::manaProduce() const
{
    if (const auto *value = std::get_if<ManaProduce>(&payload)) {
        return *value;
    }
    if (const auto *data = unsupportedOf(payload); data && data->manaProduce) {
        return *data->manaProduce;
    }
    return emptyValue<ManaProduce>();
}

const ReplacementSpec::UntapBlock &ReplacementSpec::untapBlock() const
{
    return boxedValue<UntapBlock>(payload);
}

const ReplacementSpec::UntapCounterBlock &ReplacementSpec::untapCounter() const
{
    return boxedValue<UntapCounterBlock>(payload);
}

const ReplacementSpec::TurnFaceUpBlock &ReplacementSpec::turnFaceUpBlock() const
{
    return boxedValue<TurnFaceUpBlock>(payload);
}

const ReplacementSpec::StunRemovalBlock &ReplacementSpec::stunRemovalBlock() const
{
    return boxedValue<StunRemovalBlock>(payload);
}

const ReplacementSpec::TurnFaceUpCounters &ReplacementSpec::turnFaceUpCounters() const
{
    return variantValue<TurnFaceUpCounters>(payload);
}

const ReplacementSpec::TurnFaceUpPrompt &ReplacementSpec::turnFaceUpPrompt() const
{
    return boxedValue<TurnFaceUpPrompt>(payload);
}

const ReplacementSpec::CounterGrant &ReplacementSpec::counterGrant() const
{
    return boxedValue<CounterGrant>(payload);
}

ReplacementSpec ReplacementSpec::parse(const CardFace &face, const ScriptAbility &line)
{
    ReplacementSpec spec;
    if (!line.isValid()) {
        spec.event = QStringLiteral("?");
        spec.label = spec.event;
        return spec;
    }
    spec.event = line.api;
    spec.label = line.api;

    // S5c: the can't-lose layer of GameLoss is applied; every other GameLoss line stays a notice (Inert below). The
    // same holds for the can't-win layer of GameWin.
    GameEndShield gameLoss;
    if (parseGameEndShield(face, line, QStringLiteral("GameLoss"), QStringLiteral("ValidLoseReason"), gameLoss)) {
        spec.kind = GameLossShieldLine;
        spec.payload = std::make_shared<const GameEndShield>(std::move(gameLoss));
        return spec;
    }
    GameEndShield gameWin;
    if (parseGameEndShield(face, line, QStringLiteral("GameWin"), QStringLiteral("ValidWinReason"), gameWin)) {
        spec.kind = GameWinShieldLine;
        spec.payload = std::make_shared<const GameEndShield>(std::move(gameWin));
        return spec;
    }

    // t8-832: a GameLoss line an Effect holds in the command zone, whose body runs instead of the loss ("the next time
    // you would lose the game this turn, instead draw three cards and your life total becomes 5"). It is read as an
    // ordinary run chain below, and the server runs it where it plans a player's loss. Any other body stays a notice.
    const bool heldGameLossBody = isHeldGameLossBody(line);
    if (inertEvents().contains(line.api) && !heldGameLossBody) {
        spec.kind = Inert;
        return spec;
    }

    static const QHash<QString, int> eventBits = {
        {"Moved", MoveEvent},
        {"Destroy", MoveEvent},
        {"Discard", MoveEvent},
        {"DamageDone", DamageEvent},
        {"Connive", ConniveEvent},
        {"CopySpell", CopySpellEvent},
        {"Scry", ScryEvent},
        {"GainLife", LifeGainEvent},
        {"LifeReduced", LifeLossEvent},
        {"LoseLife", LifeLossEvent},
        {"Draw", DrawEvent},
        {"DrawCards", DrawEvent},
        {"GameLoss", GameLossEvent},
        {"AddCounter", AddCounterEvent},
        {"CreateToken", CreateTokenEvent},
        {"ProduceMana", ManaEvent},
        {"Counter", CounterEvent},
        {"LoseMana", LoseManaEvent},
        {"BeginPhase", BeginPhaseEvent},
        {"BeginTurn", BeginTurnEvent},
        {"Mill", MillEvent},
        {"Proliferate", ProliferateEvent},
        {"Explore", ExploreEvent},
        {"Cascade", CascadeEvent},
        {"Learn", LearnEvent},
        {"Transform", TransformEvent},
    };
    spec.events = eventBits.value(line.api, 0);
    LineFilters filters = LineFilters::parse(line);
    UnsupportedData unsupported;

    auto commitUnsupported = [&]() {
        if (spec.kind == Unsupported) {
            unsupported.filters = std::make_shared<const LineFilters>(std::move(filters));
            spec.payload = std::make_shared<const UnsupportedData>(std::move(unsupported));
        }
    };

    const QString subject = line.param(line.api == QLatin1String("DamageDone") ? QStringLiteral("ValidTarget")
                                                                               : QStringLiteral("ValidCard"))
                                .trimmed();
    spec.validCard = subject;
    // `Card.Self+kicked` and the like still only concern the card carrying the line.
    spec.selfOnly = subject == QLatin1String("Card.Self") || subject.startsWith(QLatin1String("Card.Self+"));
    if (line.api == QLatin1String("Moved")) {
        auto zones = [&](const QString &key) { return splitTrimmed(line.param(key), QLatin1Char(',')); };
        spec.origins = zones(QStringLiteral("Origin"));
        spec.destinations = zones(QStringLiteral("Destination"));
        spec.activeZones = zones(QStringLiteral("ActiveZones"));
        MovePrevention movePrevention;
        if (parseMovePrevention(line, movePrevention)) {
            spec.kind = MovePreventionLine;
            spec.payload = std::move(movePrevention);
            return spec;
        }
    }

    if (parseSelfRegeneration(face, line)) {
        spec.kind = SelfRegeneration;
        return spec;
    }
    if (parseEnchantedDestroySacrifice(face, line)) {
        spec.kind = EnchantedDestroySacrificeLine;
        return spec;
    }

    if (line.api == QLatin1String("ProduceMana")) {
        ManaProduce manaProduce = parseManaProduce(face, line);
        if (manaProduce.replacesMana()) {
            spec.kind = ManaProduceLine;
            spec.payload = std::move(manaProduce);
            return spec;
        }
        if (manaProduce.present) {
            unsupported.manaProduce = std::move(manaProduce);
        }
    }

    CounterGrant counterGrant;
    if (parseCounterGrant(line, counterGrant)) {
        spec.kind = GrantedCantBeCountered;
        spec.payload = std::make_shared<const CounterGrant>(std::move(counterGrant));
        return spec;
    }
    counterGrant = {};

    EnterTapped enterTapped;
    spec.kind = classifyApplied(face, line, enterTapped, counterGrant);
    if (spec.isApplied()) {
        if (spec.kind == SelfEntersTapped) {
            spec.payload = std::move(enterTapped);
        } else if (spec.kind == SelfCantBeCountered) {
            spec.payload = std::make_shared<const CounterGrant>(std::move(counterGrant));
        }
        return spec;
    }

    EntersTappedGlobal entersTappedGlobal;
    bool untaps = false;
    if (parseEntersTappedLine(face, line, entersTappedGlobal.validCard, untaps, entersTappedGlobal.holder,
                              entersTappedGlobal.selfExile, entersTappedGlobal.causes)) {
        spec.kind = untaps ? EntersUntappedLine : EntersTappedLine;
        spec.payload = std::move(entersTappedGlobal);
        return spec;
    }

    RememberedCounters rememberedCounters;
    if (parseSelfEnterCounters(face, line, rememberedCounters)) {
        spec.kind = SelfEntersWithCounters;
        spec.payload = std::move(rememberedCounters);
        return spec;
    }

    enterTapped = {};
    if (parseRevealOrTapped(face, line, enterTapped)) {
        spec.kind = SelfEntersTapped;
        spec.payload = std::move(enterTapped);
        return spec;
    }

    EffectEnterCopy effectEnterCopy;
    if (parseEffectEnterCopy(line, effectEnterCopy)) {
        spec.kind = EffectEnterCopyLine;
        spec.payload = std::move(effectEnterCopy);
        spec.label = QStringLiteral("Moved.EffectEnterCopy"); // read, not yet applied: the card stays manual
        return spec;
    }

    EnterDayTime enterDayTime;
    if (parseEnterDayTime(face, line, enterDayTime)) {
        spec.kind = EnterDayTimeLine;
        spec.payload = enterDayTime;
        return spec;
    }

    EnterLoseLife enterLoseLife;
    if (parseEnterLoseLife(face, line, enterLoseLife)) {
        spec.kind = EnterLoseLifeLine;
        spec.payload = enterLoseLife;
        return spec;
    }

    if (parseEnterUnderChosenControl(face, line)) {
        spec.kind = EnterUnderChosenControl;
        return spec;
    }

    // T5B: an entering permanent that asks something first (what to devour, copy or become). The detailed shape is
    // read by the Etb*Spec parsers; a recognized shape with reasons stays Unsupported so the ETB stays vetoed (and
    // falls through so the label keeps the ReplaceWith$ name).
    EnterPrompt enterPrompt;
    if (parseEnterPrompt(face, line, enterPrompt)) {
        if (enterPrompt.reasons.isEmpty()) {
            spec.kind = EnterPromptLine;
            spec.payload = std::move(enterPrompt);
            return spec;
        }
        unsupported.enterPrompt = std::move(enterPrompt);
    }

    LoseManaConvert loseManaConvert;
    if (parseLoseManaConvert(face, line, loseManaConvert)) {
        spec.kind = LoseManaConvertLine;
        spec.payload = loseManaConvert;
        return spec;
    }

    LifeReduced lifeReduced;
    if (parseLifeReduced(face, line, lifeReduced)) {
        spec.kind = LifeReducedLine;
        spec.payload = std::make_shared<const LifeReduced>(std::move(lifeReduced));
        return spec;
    }

    CounterAmount counterAmount;
    if (parseCounterAmount(face, line, filters, counterAmount)) {
        spec.kind = CounterAmountLine;
        spec.payload = CounterAmountPayload{counterAmount, std::make_shared<const LineFilters>(std::move(filters))};
        return spec;
    }

    if (const ExtraTurnSkip turnSkip = ExtraTurnSkip::parse(line); turnSkip.present) {
        spec.kind = ExtraTurnSkipLine;
        spec.payload = turnSkip;
        return spec;
    }

    TokenAmount tokenAmount;
    if (parseTokenAmount(face, line, tokenAmount)) {
        spec.kind = TokenAmountLine;
        spec.payload = std::move(tokenAmount);
        return spec;
    }

    UntapBlock untapBlock;
    if (parseUntapBlock(line, untapBlock)) {
        spec.kind = UntapPrevention;
        spec.payload = std::make_shared<const UntapBlock>(std::move(untapBlock));
        return spec;
    }

    UntapCounterBlock untapCounter;
    if (parseUntapCounterRemoval(face, line, untapCounter)) {
        spec.kind = UntapCounterRemoval;
        spec.payload = std::make_shared<const UntapCounterBlock>(std::move(untapCounter));
        return spec;
    }

    StunRemovalBlock stunRemovalBlock;
    if (parseStunRemovalBlock(line, stunRemovalBlock)) {
        spec.kind = StunRemovalPrevention;
        spec.events = RemoveCounterEvent;
        spec.payload = std::make_shared<const StunRemovalBlock>(std::move(stunRemovalBlock));
        return spec;
    }

    TurnFaceUpBlock turnFaceUpBlock;
    if (parseTurnFaceUpBlock(line, turnFaceUpBlock)) {
        spec.kind = TurnFaceUpPrevention;
        spec.payload = std::make_shared<const TurnFaceUpBlock>(std::move(turnFaceUpBlock));
        return spec;
    }

    TurnFaceUpCounters turnFaceUpCounters;
    if (parseTurnFaceUpCounters(face, line, turnFaceUpCounters)) {
        spec.kind = TurnFaceUpCounterLine;
        spec.payload = std::move(turnFaceUpCounters);
        return spec;
    }

    if (QStringList attachedSvars; parseAttachedChooseChain(face, line, attachedSvars)) {
        spec.kind = AttachedChooseColorLine;
        return spec;
    }

    TurnFaceUpPrompt turnFaceUpPrompt;
    if (parseTurnFaceUpPrompt(face, line, turnFaceUpPrompt)) {
        spec.kind = TurnFaceUpPromptLine;
        spec.payload = std::make_shared<const TurnFaceUpPrompt>(std::move(turnFaceUpPrompt));
        return spec;
    }

    // An amount shield from a chosen source ("prevent the next 3 damage") is used up as it prevents: the amount line
    // below would take the same amount off every damage event.
    Prevention prevention;
    DamageAmount damageAmount;
    if (const Prevention shield = parsePreventionNextFromChosen(face, line); shield.shieldAmount > 0) {
        prevention = shield;
    } else if (parseDamageAmount(face, line, damageAmount)) {
        damageAmount.present = true;
        // The permanent's own line is applied only when its filters read against that permanent; an Effect's line may
        // still hold one the permanent path cannot read (effect_static reads `damageAmount`).
        // t8-588: a once-only Effect line (body ends in the self-exile tail) is read the same way; the
        // server retires the Effect after the damage event it changes.
        if (damageAmount.filter.permanentSupported() ||
            (damageAmount.filter.retiresEffect && damageAmount.filter.supported())) {
            spec.kind = DamageAmountLine;
            spec.payload = std::make_shared<const DamageAmount>(std::move(damageAmount));
            return spec;
        }
        unsupported.damageAmount = std::make_shared<const DamageAmount>(std::move(damageAmount));
    }

    DamageBody damageBody;
    if (parseDamageBody(face, line, damageBody)) {
        spec.kind = DamageBodyLine;
        // S2b: the redirect bodies are planned by planReplacementBody itself from damageBody; the run chain keeps the
        // body's name and text so the allow-list and the planner can read it.
        const QString with = line.param(QStringLiteral("ReplaceWith")).trimmed();
        spec.payload = std::make_shared<const DamageBodyWithChain>(
            DamageBodyWithChain{std::move(damageBody),
                                ReplacementSpec::RunChain{with, ScriptAbility::parse(face.svars.value(with)), false}});
        return spec;
    }

    DamageCounterRemoval damageRemoval;
    if (parseDamageCounterRemoval(face, line, damageRemoval)) {
        spec.kind = DamageCounterRemovalLine;
        spec.payload = std::move(damageRemoval);
        return spec;
    }

    DamageRedirect damageRedirect;
    if (parseDamageRedirect(face, line, damageRedirect)) {
        spec.kind = DamageRedirectLine;
        spec.payload = std::make_shared<const DamageRedirect>(std::move(damageRedirect));
        return spec;
    }

    // PREVENT-TOKEN: read here so a run chain below doesn't take a line only an Effect holds (Inkshield): the server
    // makes the tokens from `prevention`, and runs no chain an Effect holds.
    const Prevention preventionTokens = parsePreventionTokens(face, line);
    const bool effectTokens = preventionTokens.present && preventionTokens.supported() &&
                              line.param(QStringLiteral("ActiveZones")).trimmed() != QLatin1String("Battlefield");

    // t5b: an ordinary run chain on a DamageDone line (the specialized damage bodies above did not take it).
    damageBody = {};
    if (!effectTokens && parseDamageChain(face, line, damageBody)) {
        spec.kind = DamageBodyLine;
        const QString with = line.param(QStringLiteral("ReplaceWith")).trimmed();
        spec.payload = std::make_shared<const DamageBodyWithChain>(
            DamageBodyWithChain{std::move(damageBody),
                                ReplacementSpec::RunChain{with, ScriptAbility::parse(face.svars.value(with)), false}});
        return spec;
    }

    LifeGainAmount lifeGain;
    if (parseLifeGainAmount(face, line, lifeGain)) {
        spec.kind = LifeGainAmountLine;
        spec.payload = std::make_shared<const LifeGainAmount>(std::move(lifeGain));
        return spec;
    }

    int repeatTimes = 1;
    if (parseRepeatEvent(face, line, repeatTimes)) {
        spec.kind = RepeatEventLine;
        spec.payload = repeatTimes;
        return spec;
    }

    if (parseCascadeLand(face, line)) {
        spec.kind = CascadeLandLine;
        return spec;
    }

    if (parseLearnReturn(face, line)) {
        spec.kind = LearnReturnLine;
        return spec;
    }

    MillAmount millAmount;
    if (parseMillAmount(face, line, millAmount)) {
        spec.kind = MillAmountLine;
        spec.payload = millAmount;
        return spec;
    }

    int eventBonus = 0;
    if (const Kind kind = parseEventBonus(face, line, eventBonus); kind != Unsupported) {
        spec.kind = kind;
        spec.payload = eventBonus;
        return spec;
    }

    if (parseRollDiceAdvantage(face, line)) {
        spec.kind = RollDiceAdvantageLine;
        return spec;
    }

    if (parseRollDicePtExchange(face, line)) {
        spec.kind = RollDicePtExchangeLine;
        return spec;
    }

    DrawAmount drawAmount;
    if (parseDrawAmount(face, line, drawAmount)) {
        spec.kind = DrawAmountLine;
        spec.payload = drawAmount;
        return spec;
    }

    // t5b: a bare `Prevent$ True` draw line skips that draw.
    if (parseDrawPrevent(line, drawAmount)) {
        spec.kind = DrawAmountLine;
        spec.payload = drawAmount;
        return spec;
    }

    // CHOOSESOURCE-PREVENT: a source naming the ChooseSource pick is an Effect's shield, never a permanent's own line
    // (the selector would otherwise read a bare `ChosenCard` itself).
    if (const Prevention chosen = parsePreventionNextFromChosen(face, line); chosen.present) {
        prevention = chosen;
    } else {
        prevention = parsePrevention(line);
        applyPreventionCondition(face, line, prevention);
    }
    if (!prevention.chosenSource && prevention.permanentSupported()) {
        spec.kind = DamagePrevention;
        spec.payload = std::make_shared<const Prevention>(std::move(prevention));
        return spec;
    }

    // PREVENT-TOKEN: applied only when an Effect holds the line; the kind stays Unsupported for a permanent's own.
    if (preventionTokens.present) {
        prevention = preventionTokens;
    }
    if (prevention.present || !prevention.reasons.isEmpty() || !prevention.permanentReasons.isEmpty()) {
        unsupported.prevention = std::make_shared<const Prevention>(std::move(prevention));
    }

    // A supported redirect is applied by the server's replacement layer; the others stay Unsupported.
    Redirect redirect = parseRedirect(face, line);
    if (redirect.supported()) {
        spec.kind = GraveyardRedirect;
        spec.payload = std::move(redirect);
    } else {
        MoveBody body;
        if (parseMoveBody(face, line, body)) {
            // The body's Origin$ says where the card comes from when the line itself does not.
            if (spec.origins.isEmpty() && !body.fromZone.isEmpty()) {
                spec.origins = {body.fromZone};
            }
            // `Card.Self` entering the battlefield: the server looks for these lines on permanents already there, so
            // "exile it instead" about the entering card itself is never applied. It stays manual.
            const bool ownEntering =
                body.selfOnly && line.param(QStringLiteral("Destination")).trimmed() == QLatin1String("Battlefield");
            if (body.supported() && !ownEntering) {
                spec.kind = MoveBodyLine;
                if (redirect.present || !redirect.reasons.isEmpty()) {
                    spec.payload = std::make_shared<const MoveBodyWithRedirect>(
                        MoveBodyWithRedirect{std::move(body), std::move(redirect)});
                } else {
                    spec.payload = std::move(body);
                }
            } else {
                unsupported.moveBody = std::move(body);
            }
        } else if (parseRememberedCounters(face, line, rememberedCounters)) {
            spec.kind = RememberedEntersWithCounters;
            spec.payload = std::move(rememberedCounters);
        }
        if (spec.kind == Unsupported && (redirect.present || !redirect.reasons.isEmpty())) {
            unsupported.redirect = std::move(redirect);
        }
    }

    if (spec.kind == Unsupported) {
        if (auto chain = parseRunChain(face, line)) {
            unsupported.runChain = std::make_shared<const RunChain>(std::move(*chain));
        }
        if (EnterRedirect enterRedirect = parseEnterRedirect(face, line); enterRedirect.present) {
            unsupported.enterRedirect = std::move(enterRedirect);
        }
        if (!rememberedCounters.followUpReason.isEmpty()) {
            unsupported.rememberedCounters = rememberedCounters;
        }
        commitUnsupported();
    }

    // An enter-with-counters line refused only for its follow-up chain is labelled by that refusal
    // (`<Event>.<followUpReason>`): checkSupport vetoes the card with it, so a refused enter says why.
    if (spec.kind == Unsupported && !rememberedCounters.followUpReason.isEmpty()) {
        spec.label = line.api + QLatin1Char('.') + rememberedCounters.followUpReason;
        return spec;
    }

    // Anything else is Unsupported; the label says what would be needed. A body is labelled by the first API the
    // event's allowlist does not take (`<Event>.body:<api>`): every card that needs the same body reader then
    // groups together instead of one reason per card SVar.
    const QString with = line.param(QStringLiteral("ReplaceWith")).trimmed();
    if (spec.kind == Unsupported && !with.isEmpty()) {
        ReplacementSpec labelSpec = spec;
        if (!labelSpec.runChain()) {
            labelSpec.setRunChain(ReplacementSpec::RunChain{with, ScriptAbility::parse(face.svars.value(with)), false});
        }
        const QString failedApi = labelSpec.firstUnsupportedBodyApi(face);
        if (!failedApi.isEmpty()) {
            // DamageDone names the body API after `.body:` so its chain reader groups on its own; every other
            // event keeps the shorter `.<api>`.
            spec.label = line.api +
                         ((spec.events & DamageEvent) != 0 ? QStringLiteral(".body:") : QStringLiteral(".")) +
                         failedApi;
            return spec;
        }
    }
    if (!with.isEmpty()) {
        spec.label += QLatin1Char('.') + with;
    } else if (line.has(QStringLiteral("Prevent"))) {
        spec.label += QStringLiteral(".Prevent");
    }
    return spec;
}

std::optional<ReplacementSpec::DrawBody> ReplacementSpec::parseDrawBody(const CardFace &face, const ScriptAbility &link)
{
    static const QSet<QString> keys = {"Defined", "NumCards", "SpellDescription", "StackDescription"};
    if (!link.isValid() || link.kind != QLatin1String("DB") || link.api != QLatin1String("Draw") ||
        !detail::onlyKeys(link, keys)) {
        return std::nullopt;
    }
    DrawBody out;
    const QString defined = link.param(QStringLiteral("Defined"), QStringLiteral("You")).trimmed();
    const QStringList joined = PlayerSpec::joinedParts(defined);
    for (const QString &who : joined.isEmpty() ? QStringList{defined} : joined) {
        if (who != QLatin1String("You") && who != QLatin1String("ReplacedPlayer")) {
            return std::nullopt;
        }
        const bool replaced = who == QLatin1String("ReplacedPlayer");
        if (out.order.contains(replaced)) {
            return std::nullopt;
        }
        out.order.append(replaced);
    }
    QString amount = link.param(QStringLiteral("NumCards"), QStringLiteral("1")).trimmed();
    if (face.svars.contains(amount)) {
        amount = face.svars.value(amount).trimmed();
    }
    static const QRegularExpression plus(QStringLiteral("^ReplaceCount\\$Number/Plus\\.(\\d{1,2})$"));
    const QRegularExpressionMatch m = plus.match(amount);
    bool ok = false;
    if (m.hasMatch()) {
        out.plusReplaced = true;
        out.numCards = m.captured(1).toInt();
        return out.numCards >= 1 ? std::optional<DrawBody>(out) : std::nullopt;
    }
    out.numCards = amount.toInt(&ok);
    return ok && out.numCards >= 1 && out.numCards <= 100 ? std::optional<DrawBody>(out) : std::nullopt;
}

bool ReplacementSpec::ShieldFollowUp::parse(const ScriptAbility &link,
                                            const QMap<QString, QString> &svars,
                                            ShieldFollowUp &out)
{
    if (link.api != QLatin1String("PreventDamage")) {
        return false;
    }
    const QString sub = link.param(QStringLiteral("PreventionSubAbility")).trimmed();
    const QString target = link.param(QStringLiteral("ShieldEffectTarget")).trimmed();
    if (sub.isEmpty() || target.isEmpty()) {
        return false;
    }
    if (target == QLatin1String("You")) {
        out.target = Target::You;
    } else if (target == QLatin1String("Targeted")) {
        out.target = Target::Targeted;
    } else {
        return false; // ParentTarget and anything else: the shield's target isn't the body's
    }
    const ScriptAbility body = ScriptAbility::parse(svars.value(sub));
    if (!body.isValid() || body.kind != QLatin1String("DB") || body.has(QStringLiteral("SubAbility")) ||
        body.param(QStringLiteral("Defined")).trimmed() != QLatin1String("ShieldEffectTarget")) {
        return false;
    }
    // The amount the body works with is the damage the shield prevented (`PreventedDamage`, maybe through SVars).
    const auto amountIsPrevented = [&svars](QString text) {
        text = text.trimmed();
        for (int depth = 0; depth < 4 && text != QLatin1String("PreventedDamage") && svars.contains(text); ++depth) {
            text = svars.value(text).trimmed();
        }
        return text == QLatin1String("PreventedDamage");
    };
    if (body.api == QLatin1String("GainLife")) {
        static const QSet<QString> keys = {"Defined", "LifeAmount", "SpellDescription", "StackDescription"};
        if (!detail::onlyKeys(body, keys) || !amountIsPrevented(body.param(QStringLiteral("LifeAmount")))) {
            return false;
        }
        out.present = true;
        out.api = Api::GainLife;
        return true;
    }
    if (body.api == QLatin1String("PutCounter")) {
        static const QSet<QString> keys = {"Defined", "CounterType", "CounterNum", "SpellDescription",
                                           "StackDescription"};
        const QString type = body.param(QStringLiteral("CounterType")).trimmed();
        if (!detail::onlyKeys(body, keys) || type.isEmpty() || type.contains(QLatin1Char(',')) ||
            !amountIsPrevented(body.param(QStringLiteral("CounterNum")))) {
            return false;
        }
        out.present = true;
        out.api = Api::PutCounter;
        out.counterType = type;
        return true;
    }
    return false;
}

/// C1-2: the link APIs a replacement run-chain body may run, keyed by the event that raises it. One row per event is
/// the smaller key: a new SVar name on a known event needs no reader of its own. An event has a row only when the
/// server runs a body for it, so an event with no row takes nothing (#2391). Draw rows are the draw gate's set;
/// DamageDone is listed for the label of a damage chain that fails (its links are judged by damageChainLinkOk).
const QSet<QString> &bodyAllowFor(const QString &event)
{
    static const QSet<QString> none;
    static const QSet<QString> drawApis = {"WinsGame",      "LosesGame", "Cleanup",    "Dig",        "DigUntil",
                                           "GenericChoice", "Draw",      "ChangeZone", "PutCounter", "Mill",
                                           "Token",         "GainLife",  "DealDamage", "Discard"};
    // t8-832: what a held GameLoss body runs in place of the loss.
    static const QSet<QString> gameLossApis = {"Draw", "SetLife", "ChangeZoneAll"};
    // t8-1052: what a permanent's own `Event$ Transform` line runs as it turns to that face. Another API is
    // enabled by adding it here (and its limits to linkOk below): every way of transforming then runs it (#4783).
    static const QSet<QString> transformApis = {"Effect", "ChoosePlayer", "Attach", "Clone", "PutCounter"};
    static const QHash<QString, QSet<QString>> table = {
        {QStringLiteral("Draw"), drawApis},
        {QStringLiteral("DrawCards"), drawApis},
        {QStringLiteral("GameLoss"), gameLossApis},
        {QStringLiteral("Transform"), transformApis},
        {QStringLiteral("DamageDone"), damageChainApis()},
    };
    const auto row = table.constFind(event);
    return row == table.constEnd() ? none : row.value();
}

bool ReplacementSpec::bodySupported(const CardFace &face) const
{
    // S2b: a redirect body is planned by planReplacementBody from damageBody (it is not an ordinary handler chain).
    // The other bodies parseDamageBody read (C3b: mill, gain life, counters) are applied from damageBody too.
    const DamageBody &body = damageBody();
    const RunChain *chain = runChain();
    if (body.api == DamageBody::Redirect || (kind == DamageBodyLine && body.api != DamageBody::Chain)) {
        return true;
    }
    // t5b: a DamageDone run chain was already judged link by link when the line was parsed.
    if (body.api == DamageBody::Chain) {
        return chain && damageChainOk(face, chain->body);
    }
    // #2391: from here on only the draw gate runs a body. Any other event has nothing that would run it (a damage
    // chain was judged above), so the line stays manual.
    if (!chain || !(events & (DrawEvent | GameLossEvent | TransformEvent))) {
        return false;
    }
    // t8-1052: only the card's own line (`ValidCard$ Card.Self`) is run, by the transform that turns it to this face.
    if ((events & TransformEvent) && validCard != QLatin1String("Card.Self")) {
        return false;
    }
    // C1-9: a body that draws is turned into draws by other players (no handler, no prompt, no second link). It reads
    // `Number$` only as the whole-instruction minimum and is never asked as a "may".
    if (chain->body.api == QLatin1String("Draw") && !(events & (GameLossEvent | TransformEvent))) {
        if (!chain->optional && chain->optionalDecider.isEmpty() && parseDrawBody(face, chain->body) &&
            (chain->number.isEmpty() || chain->number == QLatin1String("GE2"))) {
            return true;
        }
        // t5b: a Draw link with more to it (a SubAbility, another Defined) runs link by link instead.
        // #2301: the draw planner reads `Number$` only as GE2, and a body that parseDrawBody reads is drawn without a
        // "may" prompt; a line that is optional or has another `Number$` stays manual on this path too.
        if (chain->optional || !chain->optionalDecider.isEmpty() ||
            !(chain->number.isEmpty() || chain->number == QLatin1String("GE2"))) {
            return false;
        }
        return drawChainOk(face, chain->body);
    }
    // C1-5: WinsGame. The handler never ends the game: it offers each other player a concede.
    // C1-6: Dig, in the forms below (the library top is read at plan time, so the planner guards the order).
    // C1-8: DigUntil in the forms below, and a GenericChoice between supported branches (Abundance).
    static const QSet<QString> digKeys = {
        "DigNum",           "ChangeNum",       "ChangeValid",      "Reveal",           "NoReveal",
        "Defined",          "DestinationZone", "DestinationZone2", "LibraryPosition2", "SpellDescription",
        "StackDescription", "LibraryPosition", "RestRandomOrder",  "SubAbility"};
    static const QSet<QString> digUntilKeys = {"Valid",
                                               "ValidDescription",
                                               "FoundDestination",
                                               "Defined",
                                               "RevealedDestination",
                                               "RevealedLibraryPosition",
                                               "RevealRandomOrder",
                                               "SpellDescription",
                                               "StackDescription"};
    static const QSet<QString> choiceKeys = {"Choices", "Defined", "ChoicePrompt", "SpellDescription",
                                             "StackDescription"};
    // C1-7: "may" is asked of the replacing permanent's controller; another decider stays manual.
    if (!chain->optionalDecider.isEmpty() && (!chain->optional || chain->optionalDecider != QLatin1String("You"))) {
        return false;
    }
    TriggerScope scope;
    scope.replacementBody = true;
    // The event-keyed allowlist (one row per event, not one reader per SVar name).
    const QSet<QString> &linkAllowed = bodyAllowFor(event);
    QSet<QString> seen;
    std::function<bool(const ScriptAbility &, bool)> linkOk = [&](const ScriptAbility &link, bool inChoice) {
        const QString who = link.param(QStringLiteral("Defined")).trimmed();
        // A card word is judged by checkAbilityLink.
        const bool whoOk = !isPlayerDefinedApi(link.api) || drawChainPlayerOk(who);
        if (link.kind != QLatin1String("DB") || !linkAllowed.contains(link.api) ||
            (inChoice && link.api == QLatin1String("GenericChoice")) || link.has(QStringLiteral("ValidTgts")) ||
            !whoOk || !checkAbilityLink(link, false, &face.svars, scope).isEmpty()) {
            return false;
        }
        if (link.api == QLatin1String("ChangeZone") &&
            link.param(QStringLiteral("Origin")).contains(QLatin1String("Sideboard"))) {
            // Ring of Ma'ruf: the card comes from outside the game, a hidden pile the body cannot pick from.
            return false;
        }
        if (link.api == QLatin1String("Attach") &&
            (link.param(QStringLiteral("Object"), QStringLiteral("Self")).trimmed() != QLatin1String("Self") ||
             !link.has(QStringLiteral("PlayerChoices")))) {
            // #4783: "as this transforms, attach it to a player" (a Curse). A host among permanents is picked by a
            // reader that judges the face the permanent still shows, so it stays manual.
            return false;
        }
        if (link.api == QLatin1String("Dig")) {
            // Take all, or a fixed number, into the hand; the rest go to the bottom (default) or the graveyard.
            const QString zone2 = link.param(QStringLiteral("DestinationZone2")).trimmed();
            const QString pos2 = link.param(QStringLiteral("LibraryPosition2")).trimmed();
            const QString change = link.param(QStringLiteral("ChangeNum")).trimmed();
            bool changeOk = false;
            const int changeNum = change.toInt(&changeOk);
            // t8-438d: "look at the top X, keep one on top, the rest on the bottom in a random order, then draw": the
            // pick goes back on top of the library (`DestinationZone$ Library | LibraryPosition$ 0`), so the Draw
            // link after it takes it. The pick placement is read only in that one form.
            const QString pickZone = link.param(QStringLiteral("DestinationZone")).trimmed();
            const QString pickPos = link.param(QStringLiteral("LibraryPosition")).trimmed();
            const bool pickOnTop = pickZone == QLatin1String("Library") && pickPos == QLatin1String("0");
            if ((link.has(QStringLiteral("LibraryPosition")) && !pickOnTop) ||
                (link.has(QStringLiteral("RestRandomOrder")) &&
                 link.param(QStringLiteral("RestRandomOrder")).trimmed() != QLatin1String("True"))) {
                return false;
            }
            if (!detail::onlyKeys(link, digKeys) || !link.has(QStringLiteral("DigNum")) ||
                (!zone2.isEmpty() && zone2 != QLatin1String("Graveyard") && zone2 != QLatin1String("Library")) ||
                (!pos2.isEmpty() && (pos2 != QLatin1String("-1") || zone2 == QLatin1String("Graveyard"))) ||
                (!change.isEmpty() && change != QLatin1String("All") && !(changeOk && changeNum >= 0)) ||
                (!link.param(QStringLiteral("SubAbility")).trimmed().isEmpty() && !pickOnTop)) {
                return false;
            }
        }
        if (link.api == QLatin1String("DigUntil")) {
            // The first card of the kind goes to the hand; every card revealed before it goes to the library bottom.
            if (!detail::onlyKeys(link, digUntilKeys) || !link.has(QStringLiteral("Valid")) ||
                link.param(QStringLiteral("FoundDestination")).trimmed() != QLatin1String("Hand") ||
                link.param(QStringLiteral("RevealedDestination")).trimmed() != QLatin1String("Library") ||
                link.param(QStringLiteral("RevealedLibraryPosition")).trimmed() != QLatin1String("-1") ||
                !link.param(QStringLiteral("SubAbility")).trimmed().isEmpty()) {
                return false;
            }
        }
        if (link.api == QLatin1String("Discard")) {
            // t8-911: "each opponent discards a card instead" (Words of Waste): the named players each pick a card of
            // their own to discard. Anything that reads the result (Magus of the Chains' RememberDiscarded, which
            // also draws again into the same replacement) or picks differently stays manual.
            static const QSet<QString> discardKeys = {"Defined",    "NumCards",         "Mode",
                                                      "SubAbility", "SpellDescription", "StackDescription"};
            bool amountOk = false;
            const int amount = link.param(QStringLiteral("NumCards"), QStringLiteral("1")).trimmed().toInt(&amountOk);
            if (!detail::onlyKeys(link, discardKeys) || !amountOk || amount < 1 || !discardModeIs(link, "TgtChoose") ||
                who.isEmpty()) {
                return false;
            }
        }
        if (link.api == QLatin1String("DealDamage")) {
            // t8-832: a "the next time you would draw" Effect deals damage instead (Words of War): to the one thing
            // the Effect remembers, from the card it imprints. Any other damage body stays manual.
            static const QSet<QString> damageKeys = {"Defined", "DamageSource", "NumDmg", "SubAbility"};
            bool amountOk = false;
            const int amount = link.param(QStringLiteral("NumDmg")).trimmed().toInt(&amountOk);
            if (!chain->retiresEffect || !detail::onlyKeys(link, damageKeys) || !amountOk || amount <= 0 ||
                who != QLatin1String("Remembered") ||
                link.param(QStringLiteral("DamageSource")).trimmed() != QLatin1String("Imprinted")) {
                return false;
            }
        }
        if (link.api == QLatin1String("GenericChoice")) {
            // The controller picks one branch; each branch is a single supported link (no chains inside a choice).
            if (!detail::onlyKeys(link, choiceKeys) || !link.param(QStringLiteral("SubAbility")).trimmed().isEmpty() ||
                (!who.isEmpty() && who != QLatin1String("You"))) {
                return false;
            }
            const QStringList names = link.param(QStringLiteral("Choices")).split(',', Qt::SkipEmptyParts);
            if (names.size() < 2) {
                return false;
            }
            QSet<QString> branches;
            for (const QString &raw : names) {
                const QString name = raw.trimmed();
                const ScriptAbility branch = ScriptAbility::parse(face.svars.value(name));
                if (name.isEmpty() || branches.contains(name) || !branch.isValid() ||
                    !branch.param(QStringLiteral("SubAbility")).trimmed().isEmpty() ||
                    branch.param(QStringLiteral("SpellDescription")).trimmed().isEmpty() || !linkOk(branch, true)) {
                    return false;
                }
                branches.insert(name);
            }
        }
        return true;
    };
    ScriptAbility link = chain->body;
    while (link.isValid()) {
        if (!linkOk(link, false)) {
            return false;
        }
        const QString next = link.param(QStringLiteral("SubAbility")).trimmed();
        if (next.isEmpty()) {
            return true;
        }
        // t8-438d: the Effect's self-exile tail only ends the Effect; the caller retires it after the body.
        if (chain->retiresEffect && detail::isSelfExileTail(face.svars.value(next))) {
            return true;
        }
        if (seen.contains(next)) {
            return false;
        }
        seen.insert(next);
        link = ScriptAbility::parse(face.svars.value(next));
    }
    return false;
}

QString ReplacementSpec::firstUnsupportedBodyApi(const CardFace &face) const
{
    const RunChain *chain = runChain();
    if (!chain || damageBody().api == DamageBody::Redirect) {
        return {};
    }
    const QSet<QString> &allowed = bodyAllowFor(event);
    QSet<QString> seen;
    ScriptAbility link = chain->body;
    while (link.isValid()) {
        if (!allowed.contains(link.api)) {
            return link.api;
        }
        const QString next = link.param(QStringLiteral("SubAbility")).trimmed();
        if (next.isEmpty() || seen.contains(next)) {
            return {};
        }
        seen.insert(next);
        link = ScriptAbility::parse(face.svars.value(next));
    }
    return {};
}

bool ReplacementSpec::isEntersUntappedShape(const CardFace &face, const ScriptAbility &line)
{
    if (line.kind != QLatin1String("Event") || line.api != QLatin1String("Moved") ||
        line.param(QStringLiteral("Destination")).trimmed() != QLatin1String("Battlefield")) {
        return false;
    }
    const ScriptAbility body =
        ScriptAbility::parse(face.svars.value(line.param(QStringLiteral("ReplaceWith")).trimmed()));
    return body.isValid() && body.kind == QLatin1String("DB") && body.api == QLatin1String("Untap");
}

bool ReplacementSpec::matchesMove(const QString &origin, const QString &destination) const
{
    if (event == QLatin1String("Destroy")) {
        // Destroying a permanent moves it from the battlefield to its owner's graveyard (CR 701.8a).
        return (origin.isEmpty() || origin == QLatin1String("Battlefield")) &&
               (destination.isEmpty() || destination == QLatin1String("Graveyard"));
    }
    if (event != QLatin1String("Moved")) {
        return true;
    }
    // DISCARD-LIBRARY: a discard replacement names no Destination$; it only concerns a card discarded into the
    // graveyard (the only move its "instead of into your graveyard" can replace).
    if (redirect().effectDiscardOnly && destinations.isEmpty()) {
        return origin == QLatin1String("Hand") && destination == QLatin1String("Graveyard");
    }
    auto ok = [](const QStringList &wanted, const QString &actual) {
        return wanted.isEmpty() || actual.isEmpty() || wanted.contains(actual) ||
               wanted.contains(QStringLiteral("Any"));
    };
    return ok(origins, origin) && ok(destinations, destination);
}

QString replacementBodyText(QString text)
{
    text.replace(QLatin1String("ReplacedCardController"), QLatin1String("ReplacedPlayer"));
    text.replace(QLatin1String("ReplacedCard"), QLatin1String("Remembered"));
    return text;
}

QMap<QString, QString> replacementBodySvars(QMap<QString, QString> svars)
{
    for (QString &value : svars) {
        value = replacementBodyText(value);
    }
    return svars;
}

} // namespace rules
