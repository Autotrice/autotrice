#include "trigger_spec.h"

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

/// Drops the `trigger-param:<Mode>.<key>` reasons a mode listed for parameters that are judged centrally.
void removeUnsupported(TriggerSpec &spec, const QStringList &keys)
{
    const QString prefix = QStringLiteral("trigger-param:");
    for (const QString &key : keys) {
        const QString suffix = QLatin1Char('.') + key;
        for (int i = spec.unsupported.size() - 1; i >= 0; --i) {
            if (spec.unsupported[i].startsWith(prefix) && spec.unsupported[i].endsWith(suffix)) {
                spec.unsupported.removeAt(i);
            }
        }
    }
}

/// Whether the mode left @p key as an unknown parameter (`trigger-param:<Mode>.<key>`), so nothing else reads it.
bool modeListsUnknown(const TriggerSpec &spec, const QString &key)
{
    return spec.unsupported.contains(QStringLiteral("trigger-param:") + spec.mode + QLatin1Char('.') + key);
}

/// `TriggerZones$` (the zones a watcher may sit in) and `NoResolvingCheck$`, read for every mode.
void parseZonesAndResolve(const ScriptAbility &trigger, TriggerSpec &spec)
{
    static const QHash<QString, QString> zones = {{"Battlefield", "table"}, {"Graveyard", "grave"}, {"Hand", "hand"},
                                                  {"Library", "deck"},      {"Exile", "rfg"},       {"Stack", "stack"},
                                                  {"Command", "command"}};
    for (const QString &raw :
         trigger.param(QStringLiteral("TriggerZones")).split(QLatin1Char(','), Qt::SkipEmptyParts)) {
        const QString zone = zones.value(raw.trimmed(), QStringLiteral("?"));
        if (!spec.watchZones.contains(zone)) {
            spec.watchZones.append(zone);
        }
    }
    if (trigger.has(QStringLiteral("NoResolvingCheck")) &&
        trigger.param(QStringLiteral("NoResolvingCheck")).trimmed() == QLatin1String("True")) {
        spec.noResolvingCheck = true;
        removeUnsupported(spec, {QStringLiteral("NoResolvingCheck")});
    }
    if (trigger.has(QStringLiteral("ResolvedLimit"))) {
        bool ok = false;
        const int limit = trigger.param(QStringLiteral("ResolvedLimit")).trimmed().toInt(&ok);
        const QString reason = QStringLiteral("trigger-param:") + spec.mode + QStringLiteral(".ResolvedLimit");
        if (ok && limit > 0) {
            spec.resolvedLimit = limit;
            removeUnsupported(spec, {QStringLiteral("ResolvedLimit")});
        } else if (!spec.unsupported.contains(reason)) {
            spec.unsupported.append(reason);
        }
    }
    // A Saga chapter judges its own ActivationLimit$ (the final-chapter offer); every other mode counts its offers.
    const bool chapter =
        spec.event == TriggerSpec::Event::ChapterResolved || spec.event == TriggerSpec::Event::ChapterTriggered;
    if (trigger.has(QStringLiteral("ActivationLimit")) && !chapter) {
        bool ok = false;
        const int limit = trigger.param(QStringLiteral("ActivationLimit")).trimmed().toInt(&ok);
        const QString reason = QStringLiteral("trigger-param:") + spec.mode + QStringLiteral(".ActivationLimit");
        if (ok && limit > 0) {
            spec.activationLimit = limit;
            removeUnsupported(spec, {QStringLiteral("ActivationLimit")});
        } else if (!spec.unsupported.contains(reason)) {
            spec.unsupported.append(reason);
        }
    }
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

void parseGate(const ScriptAbility &trigger, TriggerSpec &spec)
{
    ScriptAbility copy;
    copy.kind = QStringLiteral("Mode");
    copy.api = QStringLiteral("Continuous");
    QStringList present;
    // The reason a mode gave for one parameter, dropped once something reads it.
    const auto dropReason = [&spec](const QString &key) {
        spec.unsupported.removeAll(QStringLiteral("trigger-param:") + spec.mode + QLatin1Char('.') + key);
    };
    // A source that waits in the command zone or in exile asks `IsPresent$ Card.Self` (or StrictlySelf) /
    // `PresentZone$`. The board the gate measures has neither zone, so the server compares the source's zone.
    const QString selector = trigger.param(QStringLiteral("IsPresent")).trimmed();
    const QString zone = trigger.param(QStringLiteral("PresentZone")).trimmed();
    if ((selector == QLatin1String("Card.Self") || selector == QLatin1String("Card.StrictlySelf")) &&
        !trigger.has(QStringLiteral("PresentCompare")) && !trigger.has(QStringLiteral("PresentPlayer")) &&
        !trigger.has(QStringLiteral("PresentDefined"))) {
        if (zone == QLatin1String("Command")) {
            spec.selfZone = QStringLiteral("command");
        } else if (zone == QLatin1String("Exile")) {
            spec.selfZone = QStringLiteral("rfg");
        }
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
        removeUnsupported(spec, {QStringLiteral("IsPresent"), QStringLiteral("PresentZone")});
    }
    // An effect's `Condition*` parameters stand for the gate's own: `ConditionCheckSVar$` is `CheckSVar$`,
    // `ConditionPresent$` is `IsPresent$` with its `ConditionZone$` / `ConditionCompare$`, and
    // `ConditionYouCastThisTurn$` counts the spells you cast. `CheckOnTriggeredCard$ <SVar> <compare>` compares the
    // count named by the SVar. Each is read only when the mode writes none of its counterparts itself (the gate
    // holds one condition per kind); the reasons go once the whole gate parses.
    QStringList aliased;
    const bool noSVar = !trigger.has(QStringLiteral("CheckSVar")) && !trigger.has(QStringLiteral("SVarCompare")) &&
                        !copy.has(QStringLiteral("CheckSVar")) && !copy.has(QStringLiteral("SVarCompare"));
    const bool noPresence = !trigger.has(QStringLiteral("IsPresent")) && !trigger.has(QStringLiteral("PresentZone")) &&
                            !trigger.has(QStringLiteral("PresentCompare")) &&
                            !trigger.has(QStringLiteral("ConditionDefined")) &&
                            !copy.has(QStringLiteral("IsPresent")) && !copy.has(QStringLiteral("PresentZone")) &&
                            !copy.has(QStringLiteral("PresentCompare"));
    if (noSVar && trigger.has(QStringLiteral("ConditionCheckSVar"))) {
        copy.params.append({QStringLiteral("CheckSVar"), trigger.param(QStringLiteral("ConditionCheckSVar"))});
        aliased.append(QStringLiteral("ConditionCheckSVar"));
        if (trigger.has(QStringLiteral("ConditionSVarCompare"))) {
            copy.params.append({QStringLiteral("SVarCompare"), trigger.param(QStringLiteral("ConditionSVarCompare"))});
            aliased.append(QStringLiteral("ConditionSVarCompare"));
        }
    }
    if (noSVar && !copy.has(QStringLiteral("CheckSVar")) && trigger.has(QStringLiteral("ConditionYouCastThisTurn"))) {
        ConditionCompare compare;
        if (ConditionCompare::parse(trigger.param(QStringLiteral("ConditionYouCastThisTurn")).trimmed(), compare)) {
            copy.params.append({QStringLiteral("CheckSVar"), QStringLiteral("Count$ThisTurnCast_Card.YouCtrl")});
            copy.params.append(
                {QStringLiteral("SVarCompare"), trigger.param(QStringLiteral("ConditionYouCastThisTurn")).trimmed()});
            aliased.append(QStringLiteral("ConditionYouCastThisTurn"));
        }
    }
    if (noSVar && !copy.has(QStringLiteral("CheckSVar"))) {
        const QStringList parts =
            trigger.param(QStringLiteral("CheckOnTriggeredCard")).trimmed().split(QLatin1Char(' '), Qt::SkipEmptyParts);
        ConditionCompare compare;
        if (parts.size() == 2 && ConditionCompare::parse(parts[1], compare)) {
            copy.params.append({QStringLiteral("CheckSVar"), parts[0]});
            copy.params.append({QStringLiteral("SVarCompare"), parts[1]});
            aliased.append(QStringLiteral("CheckOnTriggeredCard"));
        }
    }
    if (noPresence && trigger.has(QStringLiteral("ConditionPresent"))) {
        copy.params.append({QStringLiteral("IsPresent"), trigger.param(QStringLiteral("ConditionPresent"))});
        aliased.append(QStringLiteral("ConditionPresent"));
        if (trigger.has(QStringLiteral("ConditionZone"))) {
            copy.params.append({QStringLiteral("PresentZone"), trigger.param(QStringLiteral("ConditionZone"))});
            aliased.append(QStringLiteral("ConditionZone"));
        }
        if (trigger.has(QStringLiteral("ConditionCompare"))) {
            copy.params.append({QStringLiteral("PresentCompare"), trigger.param(QStringLiteral("ConditionCompare"))});
            aliased.append(QStringLiteral("ConditionCompare"));
        }
    }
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
        // `OpponentTurn$ True` is "not your turn", the same named condition as `Condition$ NotPlayerTurn`.
        if (trigger.param(QStringLiteral("OpponentTurn")).trimmed() == QLatin1String("True") &&
            modeListsUnknown(spec, QStringLiteral("OpponentTurn"))) {
            words.append({QStringLiteral("OpponentTurn"), QStringLiteral("NotPlayerTurn")});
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
    // `Revolt$ True`: a permanent its controller had lost this turn, judged where the offer is made. Every event kind
    // reaches that check in the offer loop except a spell's own SpellCast trigger (judged on the stack, with the gate
    // only), so SpellCast keeps the reason.
    if (trigger.param(QStringLiteral("Revolt")).trimmed() == QLatin1String("True") &&
        spec.event != TriggerSpec::Event::SpellCast && modeListsUnknown(spec, QStringLiteral("Revolt"))) {
        spec.revolt = true;
        removeUnsupported(spec, {QStringLiteral("Revolt")});
    }
    readZoneSizeAsCount(copy, spec.event);
    if (copy.params.isEmpty()) {
        return;
    }
    spec.gate = StaticCondition::parseParams(copy);
    const QString prefix = QStringLiteral("trigger-param:");
    if (spec.gate.isSupported()) {
        // The mode listed these as unknown; the gate now judges them. `(none)` is a mode's complaint that it has
        // no condition at all, answered by the gate's own.
        for (const QString &key : present + aliased + QStringList{QStringLiteral("(none)")}) {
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

} // namespace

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
        mode->parse(trigger, spec);
        parseZonesAndResolve(trigger, spec);
        // FirstTime$ True: only the first such event this turn. The activation limit counts a watcher's offers per
        // turn, which is exactly that first one; an explicit smaller ActivationLimit$ still wins. Any other value
        // stays as the mode left it (LifeGained, BecomesTarget and Cycled read it themselves).
        if (trigger.param(QStringLiteral("FirstTime")).trimmed() == QLatin1String("True") &&
            modeListsUnknown(spec, QStringLiteral("FirstTime"))) {
            spec.activationLimit = spec.activationLimit > 0 ? qMin(spec.activationLimit, 1) : 1;
            removeUnsupported(spec, {QStringLiteral("FirstTime")});
        }
        parseGate(trigger, spec);
        // `Static$ True` on any mode whose chain is checked: the trigger resolves without the stack. The server never
        // offers it; checkTrigger lets only a Cleanup-only chain through and keeps the reason otherwise.
        if (mode->checksChain && modeListsUnknown(spec, QStringLiteral("Static")) &&
            trigger.param(QStringLiteral("Static")).trimmed() == QLatin1String("True")) {
            spec.staticCleanup = true;
            removeUnsupported(spec, {QStringLiteral("Static")});
        }
        if (spec.staticCleanup) {
            switch (spec.event) {
                case TriggerSpec::Event::Phase:
                    spec.staticRuns = spec.phase >= 0; // Untap 0 and Cleanup 11 included (M1-3)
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
