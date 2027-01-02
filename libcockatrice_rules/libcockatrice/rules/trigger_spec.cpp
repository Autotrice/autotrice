// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#include "trigger_spec.h"

#include "refusal_reason.h"
#include "rules_primitives.h"
#include "trigger_mode.h"

#include <QHash>
#include <QRegularExpression>

namespace rules
{

bool lifeGateCompare(const ScriptAbility &trigger, QString *compare)
{
    if (trigger.param(QStringLiteral("LifeTotal")).trimmed() != QLatin1String("You")) {
        return false;
    }
    static const QRegularExpression literal(QStringLiteral("^(GE|GT|LE|LT|EQ|NE)-?\\d+$"));
    const QString amount = trigger.param(QStringLiteral("LifeAmount")).trimmed();
    if (!literal.match(amount).hasMatch()) {
        return false;
    }
    if (compare) {
        *compare = amount;
    }
    return true;
}

namespace
{

/// The intervening-if parameters every trigger mode shares (CR 603.4). They are read once, here, by the evaluator the
/// Continuous statics use, so a mode's own known-key list needs no entry for them.
const QStringList &gateKeys()
{
    static const QStringList keys = {"CheckSVar",         "SVarCompare",    "IsPresent",        "PresentCompare",
                                     "PresentZone",       "Condition",      "IsPresent2",       "PresentCompare2",
                                     "PresentZone2",      "PresentPlayer",  "PresentDefined",   "CheckSecondSVar",
                                     "SecondSVarCompare", "CheckThirdSVar", "ThirdSVarCompare", "IsPresent3",
                                     "PresentCompare3",   "PresentZone3",   "PresentPlayer2"};
    return keys;
}

/// Records `trigger-param:<Mode>.<key>` entries a mode listed for parameters that are judged centrally so
/// TriggerSpec::parse omits them when assembling `spec.unsupported`. <Mode> is not always spec.mode: a parser shared
/// by two Mode$ values files them under one name (SpellCastOrCopy as SpellCast, FlippedCoinOnce as FlippedCoin).
void markHandled(const TriggerSpec &spec, const QStringList &keys, QSet<QString> &answeredSet)
{
    constexpr qsizetype kPrefixLen = sizeof("trigger-param:") - 1;
    for (const QString &key : keys) {
        const QString suffix = QLatin1Char('.') + key;
        for (const QString &reason : spec.unsupported) {
            if (reason.startsWith(QLatin1String("trigger-param:")) && reason.endsWith(suffix) &&
                reason.size() > kPrefixLen + suffix.size()) {
                answeredSet.insert(reason);
            }
        }
    }
}

/// Whether the mode left @p key as an unknown parameter (`trigger-param:<Mode>.<key>`), so nothing else reads it.
bool modeListsUnknown(const TriggerSpec &spec, const QString &key)
{
    return spec.unsupported.contains(QStringLiteral("trigger-param:") + spec.mode + QLatin1Char('.') + key);
}

/// The per-trigger limits and markers every mode shares: `ResolvingCheck$`, `Mandatory$`, `ForReveal$` and
/// `Stackable$`. Read after the mode, which may already have judged its own spelling of one.
void parseCentralLimits(const ScriptAbility &trigger, TriggerSpec &spec, QSet<QString> &answeredSet)
{
    // ResolvingCheck$ names the gate expression to judge again as the trigger resolves (`IsPresent`, `IsPresent2`,
    // `CheckSVar`, ...), or True / False for every gate or none. Only the named expression is judged again (Forge's
    // intervening "if"), so its key is kept for the resolver; a word the trigger doesn't hold (the mode never made it
    // a gate) keeps the reason. True leaves noResolvingCheck clear, so the whole gate is rechecked; False sets it.
    if (trigger.has(QStringLiteral("ResolvingCheck"))) {
        const QString value = trigger.param(QStringLiteral("ResolvingCheck")).trimmed();
        const bool named = gateKeys().contains(value) && trigger.has(value);
        const bool read = value == QLatin1String("True") || value == QLatin1String("False") || named;
        if (read) {
            spec.noResolvingCheck = value == QLatin1String("False");
            if (named) {
                spec.resolvingCheckKey = value;
            }
            markHandled(spec, {QStringLiteral("ResolvingCheck")}, answeredSet);
        } else if (!modeListsUnknown(spec, QStringLiteral("ResolvingCheck"))) {
            spec.unsupported.append(QStringLiteral("trigger-param:") + spec.mode + QStringLiteral(".ResolvingCheck"));
        }
    }
    // Mandatory$ True: the trigger goes on the stack, which every offer already does (an optional trigger is
    // OptionalDecider$). ForReveal$ True: the drawn card is revealed by the Execute$ chain; the marker adds nothing.
    for (const char *raw : {"Mandatory", "ForReveal"}) {
        const QString key = QString::fromLatin1(raw);
        if (trigger.has(key) && trigger.param(key).trimmed() == QLatin1String("True")) {
            markHandled(spec, {key}, answeredSet);
        }
    }
    // Stackable$ is the Effect's key (Stackable$ False: a second identical effect is not made), read where the
    // effect is; the trigger it carries resolves normally either way.
    if (trigger.has(QStringLiteral("Stackable")) &&
        (trigger.param(QStringLiteral("Stackable")).trimmed() == QLatin1String("True") ||
         trigger.param(QStringLiteral("Stackable")).trimmed() == QLatin1String("False"))) {
        markHandled(spec, {QStringLiteral("Stackable")}, answeredSet);
    }
}

/// `TriggerZones$` (the zones a watcher may sit in) and `NoResolvingCheck$`, read for every mode.
void parseZonesAndResolve(const ScriptAbility &trigger, TriggerSpec &spec, QSet<QString> &answeredSet)
{
    for (const QString &raw :
         trigger.param(QStringLiteral("TriggerZones")).split(QLatin1Char(','), Qt::SkipEmptyParts)) {
        QString zone = forgeZoneToServerZone(raw.trimmed());
        if (zone.isEmpty()) {
            zone = QStringLiteral("?");
        }
        if (!spec.watchZones.contains(zone)) {
            spec.watchZones.append(zone);
        }
    }
    if (trigger.has(QStringLiteral("NoResolvingCheck")) &&
        trigger.param(QStringLiteral("NoResolvingCheck")).trimmed() == QLatin1String("True")) {
        spec.noResolvingCheck = true;
        markHandled(spec, {QStringLiteral("NoResolvingCheck")}, answeredSet);
    }
    if (trigger.has(QStringLiteral("ResolvedLimit"))) {
        bool ok = false;
        const int limit = trigger.param(QStringLiteral("ResolvedLimit")).trimmed().toInt(&ok);
        const QString reason = QStringLiteral("trigger-param:") + spec.mode + QStringLiteral(".ResolvedLimit");
        if (ok && limit > 0) {
            spec.resolvedLimit = limit;
            markHandled(spec, {QStringLiteral("ResolvedLimit")}, answeredSet);
        } else if (!spec.unsupported.contains(reason)) {
            spec.unsupported.append(reason);
        }
    }
    if (trigger.has(QStringLiteral("ActivationLimit"))) {
        // Forge writes reminder text after the number (`ActivationLimit$ 1:Activate only once each turn`); the
        // number before the colon is the limit. An expression (`X`) is not a count the offers can keep.
        bool ok = false;
        const int limit =
            trigger.param(QStringLiteral("ActivationLimit")).trimmed().section(QLatin1Char(':'), 0, 0).toInt(&ok);
        const QString reason = QStringLiteral("trigger-param:") + spec.mode + QStringLiteral(".ActivationLimit");
        if (ok && limit > 0) {
            spec.activationLimit = limit;
            markHandled(spec, {QStringLiteral("ActivationLimit")}, answeredSet);
        } else if (!spec.unsupported.contains(reason)) {
            spec.unsupported.append(reason);
        }
    }
    // GameActivationLimit$ N: the same offer limit, but game-long ("This ability triggers only once"). The number
    // before any reminder text is the limit, as for ActivationLimit$.
    if (trigger.has(QStringLiteral("GameActivationLimit"))) {
        bool ok = false;
        const int limit =
            trigger.param(QStringLiteral("GameActivationLimit")).trimmed().section(QLatin1Char(':'), 0, 0).toInt(&ok);
        const QString reason = QStringLiteral("trigger-param:") + spec.mode + QStringLiteral(".GameActivationLimit");
        if (ok && limit > 0) {
            spec.gameActivationLimit = limit;
            markHandled(spec, {QStringLiteral("GameActivationLimit")}, answeredSet);
        } else if (!spec.unsupported.contains(reason)) {
            spec.unsupported.append(reason);
        }
    }
    // BoonAmount$ N: the trigger of a boon Effect offers N times before the Effect is spent. The count is the boon's
    // (EffectStaticSpec reads it); the key is read here so no mode has to know it.
    if (trigger.has(QStringLiteral("BoonAmount"))) {
        bool ok = false;
        const int amount = trigger.param(QStringLiteral("BoonAmount")).trimmed().toInt(&ok);
        const QString reason = QStringLiteral("trigger-param:") + spec.mode + QStringLiteral(".BoonAmount");
        if (ok && amount > 0) {
            spec.boonAmount = amount;
            markHandled(spec, {QStringLiteral("BoonAmount")}, answeredSet);
        } else if (!spec.unsupported.contains(reason)) {
            spec.unsupported.append(reason);
        }
    }
    parseCentralLimits(trigger, spec, answeredSet);
}

/// A presence count over a zone the board only knows by size is that player's hand or library size, so it is read as
/// the equivalent `CheckSVar$` count: a Phase trigger's `Card.ControlledBy TriggeredPlayer` in hand (the turn player's
/// hand, which only a phase gate fills in), or your own library.
void readZoneSizeAsCount(ScriptAbility &gate, TriggerSpec::Event event)
{
    const QString selector = gate.param(QStringLiteral("IsPresent")).trimmed();
    const QString zone = gate.param(QStringLiteral("PresentZone")).trimmed();
    QString expr;
    if (event == TriggerSpec::Event::Phase && zone == QLatin1String("Hand") &&
        selector == QLatin1String("Card.ControlledBy TriggeredPlayer")) {
        expr = QStringLiteral("TriggeredPlayer$CardsInHand");
    } else if (zone == QLatin1String("Library") &&
               (selector == QLatin1String("Card.YouOwn") || selector == QLatin1String("Card.YouCtrl"))) {
        expr = QStringLiteral("Count$ValidLibrary Card.YouOwn");
    }
    // `IsPresent$ Desert | PresentZone$ Battlefield,Graveyard | PresentPlayer$ You`: one count over both of your zones.
    // Only a bare type word: a property such as `tapped` or `Other` would not mean the same in each zone.
    static const QRegularExpression typeWord(QStringLiteral("^[A-Z][A-Za-z'-]*$"));
    const bool bothZones =
        zone == QLatin1String("Battlefield,Graveyard") || zone == QLatin1String("Graveyard,Battlefield");
    const bool yourBothZones = bothZones && typeWord.match(selector).hasMatch() &&
                               gate.param(QStringLiteral("PresentPlayer")).trimmed() == QLatin1String("You");
    if (yourBothZones) {
        expr = QStringLiteral("Count$ValidBattlefield,Graveyard %1.YouCtrl").arg(selector);
    }
    // A second expression or a narrowed count would need combining; those stay as written.
    if (expr.isEmpty() || gate.has(QStringLiteral("CheckSVar")) || gate.has(QStringLiteral("SVarCompare")) ||
        (gate.has(QStringLiteral("PresentPlayer")) && !yourBothZones) || gate.has(QStringLiteral("PresentDefined"))) {
        return;
    }
    const QString compare = gate.param(QStringLiteral("PresentCompare"), QStringLiteral("GE1"));
    gate.params.removeIf([](const auto &param) {
        return param.first == QLatin1String("IsPresent") || param.first == QLatin1String("PresentZone") ||
               param.first == QLatin1String("PresentCompare") || param.first == QLatin1String("PresentPlayer");
    });
    gate.params.append({QStringLiteral("CheckSVar"), expr});
    gate.params.append({QStringLiteral("SVarCompare"), compare});
}

void parseGate(const ScriptAbility &trigger, TriggerSpec &spec, QSet<QString> &answeredSet)
{
    ScriptAbility copy;
    copy.kind = QStringLiteral("Mode");
    copy.api = QStringLiteral("Continuous");
    QStringList present;
    // The reason a mode gave for one parameter, dropped once something reads it.
    const auto dropReason = [&spec, &answeredSet](const QString &key) {
        answeredSet.insert(QStringLiteral("trigger-param:") + spec.mode + QLatin1Char('.') + key);
    };
    // A source that waits in the command zone or in exile asks `IsPresent$ Card.Self` (or StrictlySelf) /
    // `PresentZone$`. The board the gate measures has neither zone, so the server compares the source's zone.
    const QString selector = trigger.param(QStringLiteral("IsPresent")).trimmed();
    const QString zone = trigger.param(QStringLiteral("PresentZone")).trimmed();
    if ((selector == QLatin1String("Card.Self") || selector == QLatin1String("Card.StrictlySelf")) &&
        !trigger.has(QStringLiteral("PresentCompare")) && !trigger.has(QStringLiteral("PresentPlayer")) &&
        !trigger.has(QStringLiteral("PresentDefined"))) {
        spec.selfZone = forgeZoneToServerZoneIn(zone, {"Command", "Exile"});
    }
    for (const auto &param : trigger.params) {
        if (!spec.selfZone.isEmpty() &&
            (param.first == QLatin1String("IsPresent") || param.first == QLatin1String("PresentZone"))) {
            continue;
        }
        if (gateKeys().contains(param.first)) {
            copy.params.append(param);
            present.append(param.first);
        }
    }
    if (!spec.selfZone.isEmpty()) {
        markHandled(spec, {QStringLiteral("IsPresent"), QStringLiteral("PresentZone")}, answeredSet);
    }
    // `CheckOnTriggeredCard$ <SVar> <compare>` counts for the card the event is about (the land that entered), not for
    // the trigger's host. The gate can read it when the gate holds no other expression (one gate, one source): for an
    // entering card, which is on the battlefield to be the gate's source, and for one that left the battlefield, which
    // is judged as it last was there, under the identity it had then (its damage and sacrifice history). Other zone
    // changes stay manual.
    bool eventCardSource = false;
    if (trigger.has(QStringLiteral("CheckOnTriggeredCard")) && copy.params.isEmpty() &&
        (spec.event == TriggerSpec::Event::Entered || spec.event == TriggerSpec::Event::Dies)) {
        const QString text = trigger.param(QStringLiteral("CheckOnTriggeredCard")).trimmed();
        const int space = text.indexOf(QLatin1Char(' '));
        ConditionCompare compare;
        if (space > 0 && ConditionCompare::parse(text.mid(space + 1).trimmed(), compare)) {
            copy.params.append({QStringLiteral("CheckSVar"), text.left(space)});
            copy.params.append({QStringLiteral("SVarCompare"), text.mid(space + 1).trimmed()});
            present.append(QStringLiteral("CheckOnTriggeredCard"));
            eventCardSource = true;
        }
    }
    // Every other `CheckOnTriggeredCard$` keeps its reason: a trigger on another kind of event, a gate that
    // already holds an expression, and a delayed
    // trigger (where it belongs to the link that makes the trigger, not to the trigger).
    // `ConditionYouCastThisTurn$` ("the second spell you cast") is a fact about one cast, not a count that may change
    // before the recheck at resolution. `Condition*` on a trigger (ConditionCheckSVar$, ConditionPresent$) is judged at
    // resolution only: read as the gate it would also stop the offer when the count fails at first but would hold by
    // then. All keep their reasons.
    // `Delirium$ True` on a Phase trigger is the Delirium condition; a trigger that already has a Condition$ keeps it
    // manual (the gate holds one condition).
    bool hasNamed = copy.has(QStringLiteral("Condition"));
    if (spec.event == TriggerSpec::Event::Phase &&
        trigger.param(QStringLiteral("Delirium")).trimmed() == QLatin1String("True") && !hasNamed) {
        copy.params.append({QStringLiteral("Condition"), QStringLiteral("Delirium")});
        hasNamed = true;
    }
    // `Blessing$ True` on any trigger mode is the City's Blessing condition, and `PlayerTurn$`, `OpponentTurn$`,
    // `Threshold$`, `Hellbent$`, `Metalcraft$` and `Delirium$` `True` are the matching named conditions for a mode
    // that left them listed as unknown (a mode that reads PlayerTurn into spec.turn, or Delirium on Phase, never
    // lists them, so nothing is gated twice). The gate holds one condition: a second word, or one beside a
    // Condition$, stays manual with its reasons kept.
    if (!hasNamed) {
        QList<QPair<QString, QString>> words; // the mode's parameter, the condition it means
        if (trigger.param(QStringLiteral("Blessing")).trimmed() == QLatin1String("True")) {
            words.append({QStringLiteral("Blessing"), QStringLiteral("Blessing")});
        }
        for (const char *key : {"PlayerTurn", "Threshold", "Hellbent", "Metalcraft", "Delirium"}) {
            const QString name = QString::fromLatin1(key);
            // A Phase trigger's PlayerTurn$ stays manual: its turn player is the one whose phase it is.
            const bool phaseTurn = spec.event == TriggerSpec::Event::Phase && name == QLatin1String("PlayerTurn");
            if (trigger.param(name).trimmed() == QLatin1String("True") && !phaseTurn && modeListsUnknown(spec, name)) {
                words.append({name, name});
            }
        }
        // `OpponentTurn$ True` / `NotPlayerTurn$ True` are "not your turn", the same named condition as
        // `Condition$ NotPlayerTurn`.
        for (const char *key : {"OpponentTurn", "NotPlayerTurn"}) {
            const QString name = QString::fromLatin1(key);
            if (trigger.param(name).trimmed() == QLatin1String("True") && modeListsUnknown(spec, name)) {
                words.append({name, QStringLiteral("NotPlayerTurn")});
            }
        }
        // The Phase player conditions: a player has strictly the most life / the most cards in hand (the named
        // conditions count the players the board lists).
        for (const auto &form :
             {qMakePair(QStringLiteral("APlayerHasMoreLifeThanEachOther"), QStringLiteral("MostLife")),
              qMakePair(QStringLiteral("APlayerHasMostCardsInHand"), QStringLiteral("MostCardsInHand"))}) {
            if (trigger.param(form.first).trimmed() == QLatin1String("True") && modeListsUnknown(spec, form.first)) {
                words.append({form.first, form.second});
            }
        }
        if (words.size() == 1) {
            copy.params.append({QStringLiteral("Condition"), words.first().second});
            dropReason(words.first().first);
        }
    }
    // `LifeTotal$ You | LifeAmount$ <compare>` on any mode: your life total against a number or an SVar, the same
    // count `Count$YourLifeTotal` reads. A gate that already uses its first expression puts it in the second.
    if (trigger.param(QStringLiteral("LifeTotal")).trimmed() == QLatin1String("You") &&
        trigger.has(QStringLiteral("LifeAmount"))) {
        const QString lifeCompare = trigger.param(QStringLiteral("LifeAmount")).trimmed();
        ConditionCompare compare;
        if (ConditionCompare::parse(lifeCompare, compare)) {
            const bool first = !copy.has(QStringLiteral("CheckSVar")) && !copy.has(QStringLiteral("SVarCompare"));
            bool read = first;
            if (first) {
                copy.params.append({QStringLiteral("CheckSVar"), QStringLiteral("Count$YourLifeTotal")});
                copy.params.append({QStringLiteral("SVarCompare"), lifeCompare});
            } else if (!copy.has(QStringLiteral("CheckSecondSVar")) && !copy.has(QStringLiteral("SecondSVarCompare"))) {
                copy.params.append({QStringLiteral("CheckSecondSVar"), QStringLiteral("Count$YourLifeTotal")});
                copy.params.append({QStringLiteral("SecondSVarCompare"), lifeCompare});
                read = true;
            } else {
                spec.unsupported.append(QStringLiteral("trigger-param:") + spec.mode + QStringLiteral(".LifeTotal"));
                spec.phaseReady = false;
            }
            if (read) {
                dropReason(QStringLiteral("LifeTotal"));
                dropReason(QStringLiteral("LifeAmount"));
            }
        }
    }
    // `Adamant$ <colour|Any>` on an entering trigger: at least three mana of that colour (Any: of one colour) was
    // spent to cast it. The entering permanent carries the mana spent, so it is the same count the etbCounter
    // `Adamant$` condition reads (`Count$Adamant.<colour>.<if>.<if not>`).
    if (spec.event == TriggerSpec::Event::Entered && trigger.has(QStringLiteral("Adamant")) &&
        !copy.has(QStringLiteral("CheckSVar")) && !copy.has(QStringLiteral("SVarCompare"))) {
        const QStringList &colors = wubrgAnyNames();
        const QString word = trigger.param(QStringLiteral("Adamant")).trimmed();
        if (colors.contains(word)) {
            copy.params.append({QStringLiteral("CheckSVar"), QStringLiteral("Count$Adamant.%1.1.0").arg(word)});
            copy.params.append({QStringLiteral("SVarCompare"), QStringLiteral("EQ1")});
            dropReason(QStringLiteral("Adamant"));
        }
    }
    // `ConditionYouCastThisTurn$ <compare>`: how many spells you cast this turn, the turn-history count the board
    // keeps for you (`PlayerCountPropertyYou$SpellsCastThisTurn`).
    if (trigger.has(QStringLiteral("ConditionYouCastThisTurn")) && !copy.has(QStringLiteral("CheckSVar")) &&
        !copy.has(QStringLiteral("SVarCompare"))) {
        ConditionCompare compare;
        const QString text = trigger.param(QStringLiteral("ConditionYouCastThisTurn")).trimmed();
        if (ConditionCompare::parse(text, compare) && compare.operandSVar.isEmpty()) {
            copy.params.append(
                {QStringLiteral("CheckSVar"), QStringLiteral("PlayerCountPropertyYou$SpellsCastThisTurn")});
            copy.params.append({QStringLiteral("SVarCompare"), text});
            dropReason(QStringLiteral("ConditionYouCastThisTurn"));
        }
    }
    // `Revolt$ True`: a permanent its controller had lost this turn, judged where the offer is made. Every event kind
    // reaches that check in the offer loop except a spell's own SpellCast trigger (judged on the stack, with the gate
    // only), so SpellCast keeps the reason.
    if (trigger.param(QStringLiteral("Revolt")).trimmed() == QLatin1String("True") &&
        spec.event != TriggerSpec::Event::SpellCast && modeListsUnknown(spec, QStringLiteral("Revolt"))) {
        spec.revolt = true;
        markHandled(spec, {QStringLiteral("Revolt")}, answeredSet);
    }
    // `Revolt$ None`: the inverse of `Revolt$ True` ("if no permanent left the battlefield this turn"), read as the
    // count that answers it: `Count$Revolt.0.1` is 1 when none left. One gate holds one condition, so a trigger with
    // another gate expression keeps the Phase mode's reason. The mode's reason is dropped once the count is read.
    if (trigger.param(QStringLiteral("Revolt")).trimmed() == QLatin1String("None") &&
        !copy.has(QStringLiteral("CheckSVar")) && !copy.has(QStringLiteral("SVarCompare")) &&
        !copy.has(QStringLiteral("Condition")) && !copy.has(QStringLiteral("IsPresent")) &&
        !copy.has(QStringLiteral("IsPresent2")) && !copy.has(QStringLiteral("CheckSecondSVar")) &&
        !copy.has(QStringLiteral("CheckThirdSVar"))) {
        copy.params.append({QStringLiteral("CheckSVar"), QStringLiteral("Count$Revolt.0.1")});
        copy.params.append({QStringLiteral("SVarCompare"), QStringLiteral("EQ1")});
        present.append(QStringLiteral("Revolt"));
    }
    readZoneSizeAsCount(copy, spec.event);
    if (copy.params.isEmpty()) {
        return;
    }
    spec.gate = StaticCondition::parseParams(copy, /*triggerGate=*/true);
    if (eventCardSource) {
        spec.gate.eventCardSource = true;
    }
    const QString prefix = QStringLiteral("trigger-param:");
    if (spec.gate.isSupported()) {
        // The mode listed these as unknown; the gate now judges them. `(none)` is a mode's complaint that it has
        // no condition at all, answered by the gate's own.
        for (const QString &key : present + QStringList{QStringLiteral("(none)")}) {
            dropReason(key);
        }
        return;
    }
    // Unsupported condition: the trigger stays manual, naming each parameter.
    for (const QString &key : present) {
        const QString reason = prefix + spec.mode + QLatin1Char('.') + key;
        if (!spec.unsupported.contains(reason)) {
            spec.unsupported.append(reason);
        }
    }
    spec.phaseReady = false;
}

/// The one expression @p key names inside @p gate, for `ResolvingCheck$ <key>`: Forge judges only that intervening
/// "if" again as the trigger resolves, not the rest of the gate. False when the gate has no such expression.
bool namedGatePart(const StaticCondition &gate, const QString &key, StaticCondition *part)
{
    StaticCondition named;
    named.conditional = true;
    if (key == QLatin1String("Condition")) {
        if (gate.named.isEmpty()) {
            return false;
        }
        named.named = gate.named;
    } else if (key == QLatin1String("CheckSVar") || key == QLatin1String("SVarCompare")) {
        if (!gate.hasSVarCheck) {
            return false;
        }
        named.hasSVarCheck = true;
        named.svarName = gate.svarName;
        named.svarCompare = gate.svarCompare;
        named.eventCardSource = gate.eventCardSource;
    } else if (key == QLatin1String("CheckSecondSVar") || key == QLatin1String("SecondSVarCompare")) {
        if (!gate.hasSecondSVarCheck) {
            return false;
        }
        named.hasSecondSVarCheck = true;
        named.secondSvarName = gate.secondSvarName;
        named.secondSvarCompare = gate.secondSvarCompare;
    } else if (key == QLatin1String("CheckThirdSVar") || key == QLatin1String("ThirdSVarCompare")) {
        if (!gate.hasThirdSVarCheck) {
            return false;
        }
        named.hasThirdSVarCheck = true;
        named.thirdSvarName = gate.thirdSvarName;
        named.thirdSvarCompare = gate.thirdSvarCompare;
    } else if (key == QLatin1String("IsPresent") || key == QLatin1String("PresentCompare") ||
               key == QLatin1String("PresentZone") || key == QLatin1String("PresentPlayer") ||
               key == QLatin1String("PresentDefined")) {
        if (!gate.hasPresence) {
            return false;
        }
        named.hasPresence = true;
        named.presentSelector = gate.presentSelector;
        named.presentCompare = gate.presentCompare;
        named.presentZone = gate.presentZone;
        named.presentPlayer = gate.presentPlayer;
        named.presentSelfOnly = gate.presentSelfOnly;
        named.presentDefined = gate.presentDefined;
    } else if (key == QLatin1String("IsPresent2") || key == QLatin1String("PresentCompare2") ||
               key == QLatin1String("PresentZone2") || key == QLatin1String("PresentPlayer2")) {
        if (!gate.secondPresence) {
            return false;
        }
        named = *gate.secondPresence;
        named.conditional = true;
    } else {
        return false;
    }
    *part = named;
    return true;
}

} // namespace

QStringList triggerZoneNames(const ScriptAbility &trigger)
{
    QStringList names = splitTrimmed(trigger.param(QStringLiteral("TriggerZones")), QLatin1Char(','));
    if (names.isEmpty() && trigger.has(QStringLiteral("EffectZone"))) {
        names.append(trigger.param(QStringLiteral("EffectZone")).trimmed());
    }
    return names;
}

TriggerSpec TriggerSpec::parse(const ScriptAbility &trigger)
{
    TriggerSpec spec;
    if (!trigger.isValid()) {
        spec.mode = QStringLiteral("(unparsed)");
        spec.unsupported.append(QStringLiteral("unparsed"));
        return spec;
    }
    spec.mode = trigger.api;
    // Each Mode$ lives in its own file under triggers/ (see TriggerModeRegistry); an unknown one stays manual.
    if (const TriggerMode *mode = TriggerModeRegistry::instance().find(trigger.api)) {
        QSet<QString> answeredSet;
        mode->parse(trigger, spec);
        parseZonesAndResolve(trigger, spec, answeredSet);
        // FirstTime$ True: only the first such event this turn. The activation limit counts a watcher's offers per
        // turn, which is exactly that first one; an explicit smaller ActivationLimit$ still wins. Any other value
        // stays as the mode left it (LifeGained, BecomesTarget and Cycled read it themselves).
        if (trigger.param(QStringLiteral("FirstTime")).trimmed() == QLatin1String("True") &&
            modeListsUnknown(spec, QStringLiteral("FirstTime"))) {
            spec.activationLimit = spec.activationLimit > 0 ? qMin(spec.activationLimit, 1) : 1;
            markHandled(spec, {QStringLiteral("FirstTime")}, answeredSet);
        }
        parseGate(trigger, spec, answeredSet);
        // ResolvingCheck$ named one expression: the resolver judges only that intervening "if" again. A name the
        // parsed gate no longer holds (it was rewritten, e.g. a zone size read as a count) stays manual.
        if (!spec.resolvingCheckKey.isEmpty() &&
            !namedGatePart(spec.gate, spec.resolvingCheckKey, &spec.resolvingGate)) {
            const QString reason = QStringLiteral("trigger-param:") + spec.mode + QStringLiteral(".ResolvingCheck");
            answeredSet.remove(reason);
            if (!spec.unsupported.contains(reason)) {
                spec.unsupported.append(reason);
            }
        }
        // `Static$ True` on any mode whose chain is checked: the trigger resolves without the stack. The server never
        // offers it; checkTrigger lets only a Cleanup-only chain through and keeps the reason otherwise.
        if (mode->checksChain && modeListsUnknown(spec, QStringLiteral("Static")) &&
            trigger.param(QStringLiteral("Static")).trimmed() == QLatin1String("True")) {
            spec.staticCleanup = true;
            markHandled(spec, {QStringLiteral("Static")}, answeredSet);
        }
        if (spec.staticCleanup) {
            switch (spec.event) {
                case TriggerSpec::Event::Phase:
                    spec.staticRuns = spec.phase >= 0; // Untap 0 and Cleanup 11 included
                    break;
                case TriggerSpec::Event::TurnBegin:
                case TriggerSpec::Event::SpellCast:
                case TriggerSpec::Event::LandPlayed:
                case TriggerSpec::Event::Entered:
                case TriggerSpec::Event::Dies:
                case TriggerSpec::Event::ZoneChanged:
                case TriggerSpec::Event::DamageDone:
                case TriggerSpec::Event::CounterAdded:
                case TriggerSpec::Event::CounterAddedOnce:
                case TriggerSpec::Event::CounterRemoved:
                case TriggerSpec::Event::CounterRemovedOnce:
                // Notes made while a command runs, offered when it ends: a drawn card and an attachment. The chain
                // check decides whether the line runs. A state trigger stays manual: its condition is checked again
                // after the run, so a chain that leaves it true would run once per pass.
                case TriggerSpec::Event::Drawn:
                case TriggerSpec::Event::Attached:
                // One-shot events of an effect: a card turned face up and a library shuffled. The chain check
                // decides whether the line runs, as for the events above.
                case TriggerSpec::Event::TurnFaceUp:
                case TriggerSpec::Event::Shuffled:
                // A creature blocked (the blocker remembers what it blocked) and a spell or ability countered
                // (the trap cards remember the countered card): both are one-shot notes of a command.
                case TriggerSpec::Event::Blocks:
                case TriggerSpec::Event::Countered:
                // An ability activated, a player becoming the monarch and an attack declaration are one-shot
                // notes of a command too (Vodalian War Machine, Palace Jailer, Territorial Hellkite).
                case TriggerSpec::Event::AbilityActivated:
                case TriggerSpec::Event::ExhaustActivated:
                case TriggerSpec::Event::BecomeMonarch:
                case TriggerSpec::Event::Attacks:
                    spec.staticRuns = true;
                    break;
                default:
                    break;
            }
        }
        // The server asks about the gate only when it is conditional; these two are judged there, beside it.
        if (!spec.selfZone.isEmpty() || spec.designation != DesignationCondition::None) {
            spec.gate.conditional = true;
        }
        if (!answeredSet.isEmpty()) {
            QStringList remaining;
            remaining.reserve(spec.unsupported.size());
            for (const QString &reason : std::as_const(spec.unsupported)) {
                if (!answeredSet.contains(reason)) {
                    remaining.append(reason);
                }
            }
            spec.unsupported = std::move(remaining);
        }
        // A phase mode clears phaseReady for a parameter it doesn't read; once the central readers have taken every
        // such reason back, the trigger can be offered.
        if (spec.event == TriggerSpec::Event::Phase && spec.unsupported.isEmpty()) {
            spec.phaseReady = true;
        }
    } else {
        spec.unsupported.append(QStringLiteral("trigger:") + trigger.api);
    }
    return spec;
}

} // namespace rules
