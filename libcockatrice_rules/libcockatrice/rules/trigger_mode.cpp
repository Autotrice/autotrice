// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#include "trigger_mode.h"

#include "triggers/event_params.h"

#include <QHash>
#include <utility>

namespace rules
{

namespace
{

/// Mode$ DungeonCompleted: a player completed a dungeon. ValidPlayer$ names who (You, Opponent or any player, the
/// default). TriggerZones$ lets a graveyard or command zone card watch too (Dungeon Crawler waits in a graveyard).
/// The venture handler notes the event once per completion, after the dungeon left and the completed list got the
/// name, so the trigger sees the new state.
void parseDungeonCompleted(const ScriptAbility &trigger, TriggerSpec &spec)
{
    spec.event = TriggerSpec::Event::DungeonCompleted;
    eventparams::checkParams(trigger, spec, QStringLiteral("DungeonCompleted"),
                             {"ValidPlayer", "Execute", "TriggerZones", "OptionalDecider"});
    if (eventparams::watchZonesSupported(trigger.param(QStringLiteral("TriggerZones")))) {
        spec.unsupported.removeAll(QStringLiteral("trigger-param:DungeonCompleted.TriggerZones"));
    } else {
        spec.unsupported.append(QStringLiteral("trigger-param:DungeonCompleted.TriggerZones"));
    }
    if (!eventparams::playerFilter(trigger.param(QStringLiteral("ValidPlayer")), spec.player)) {
        spec.unsupported.append(QStringLiteral("trigger-param:DungeonCompleted.ValidPlayer"));
    }
}

bool dungeonCompletedMatches(const TriggerSpec &spec, const TriggerContext &context)
{
    return spec.player == TriggerSpec::PlayerFilter::Any ||
           (spec.player == TriggerSpec::PlayerFilter::You) == context.subjectIsController;
}

/// Mode$ Attached: a card (an Aura, Equipment or Fortification) became attached to a permanent. ValidSource$ judges
/// the card that attached, ValidTarget$ the permanent it attached to. The server notes the event when an attach
/// really moves the card onto a host (Server_AbstractPlayer::cmdAttachCard), so a manual attach, an Attach or Equip
/// resolve and a card entering attached are all covered.
void parseAttached(const ScriptAbility &trigger, TriggerSpec &spec)
{
    spec.event = TriggerSpec::Event::Attached;
    eventparams::checkParams(trigger, spec, QStringLiteral("Attached"),
                             {"ValidSource", "ValidTarget", "Execute", "TriggerZones", "OptionalDecider"});
    const QString source = trigger.param(QStringLiteral("ValidSource")).trimmed();
    if (!source.isEmpty()) {
        spec.anyAttachedSource = false;
        spec.validSource = ValidSelector::parse(source);
        eventparams::appendSelectorReasons(spec.validSource, spec.unsupported);
    }
    const QString target = trigger.param(QStringLiteral("ValidTarget")).trimmed();
    if (!target.isEmpty()) {
        spec.anyAttachedTarget = false;
        spec.validCard = ValidSelector::parse(target);
        eventparams::appendSelectorReasons(spec.validCard, spec.unsupported);
    }
    // "an Aura you control becomes attached to a nonland permanent an opponent controls with mana value less than or
    // equal to that Aura's mana value": comparing the host with the source is not read yet.
    if (trigger.has(QStringLiteral("TargetRelativeToSource"))) {
        spec.unsupported.append(QStringLiteral("trigger-param:Attached.TargetRelativeToSource"));
    }
    spec.optional = trigger.param(QStringLiteral("OptionalDecider")).trimmed() == QLatin1String("You");
    spec.execute = trigger.param(QStringLiteral("Execute")).trimmed();
}

/// ValidSource$ is judged on the card that attached (`facts`, isSource set when the watcher is that card), ValidTarget$
/// on the host (`attachedTarget`, isSource set when the watcher is the host).
bool attachedMatches(const TriggerSpec &spec, const TriggerContext &context)
{
    if (!spec.anyAttachedSource && spec.validSource.matches(context.facts) != Match::Yes) {
        return false;
    }
    if (!spec.anyAttachedTarget && spec.validCard.matches(context.attachedTarget) != Match::Yes) {
        return false;
    }
    return true;
}

void registerAttachedTrigger(TriggerModeRegistry &registry)
{
    TriggerMode mode;
    mode.name = QStringLiteral("Attached");
    mode.apis = {QStringLiteral("Attached")};
    mode.parse = parseAttached;
    mode.checksChain = true;
    TriggerEventRule rule;
    rule.event = TriggerSpec::Event::Attached;
    rule.matches = attachedMatches;
    rule.defaultText = QStringLiteral("Whenever a permanent becomes attached.");
    mode.events.append(rule);
    registry.add(mode);
}

/// Mode$ Unattached: a card became unattached from a permanent. ValidAttachment$ judges the card (the subject),
/// ValidObject$ the permanent it left (TriggerContext::attachedTarget). Server_Card::setParentCard is the one path
/// every detach takes (a moved host, a moved attachment, a re-attach), so it raises the event.
void parseUnattached(const ScriptAbility &trigger, TriggerSpec &spec)
{
    spec.event = TriggerSpec::Event::Unattached;
    eventparams::checkParams(trigger, spec, QStringLiteral("Unattached"),
                             {"ValidAttachment", "ValidObject", "Execute", "TriggerZones", "OptionalDecider"});
    const QString attachment = trigger.param(QStringLiteral("ValidAttachment")).trimmed();
    if (!attachment.isEmpty()) {
        spec.anyAttachment = false;
        spec.validAttachment = ValidSelector::parse(attachment);
        eventparams::appendSelectorReasons(spec.validAttachment, spec.unsupported);
    }
    const QString object = trigger.param(QStringLiteral("ValidObject")).trimmed();
    if (!object.isEmpty()) {
        spec.anyObject = false;
        spec.validObject = ValidSelector::parse(object);
        eventparams::appendSelectorReasons(spec.validObject, spec.unsupported);
    }
    spec.optional = trigger.param(QStringLiteral("OptionalDecider")).trimmed() == QLatin1String("You");
}

bool unattachedMatches(const TriggerSpec &spec, const TriggerContext &context)
{
    if (!spec.anyAttachment && spec.validAttachment.matches(context.facts) != Match::Yes) {
        return false;
    }
    if (!spec.anyObject && spec.validObject.matches(context.attachedTarget) != Match::Yes) {
        return false;
    }
    return true;
}

void registerUnattachedTrigger(TriggerModeRegistry &registry)
{
    TriggerMode mode;
    mode.name = QStringLiteral("Unattached");
    mode.apis = {QStringLiteral("Unattached")};
    mode.parse = parseUnattached;
    mode.checksChain = true;
    TriggerEventRule rule;
    rule.event = TriggerSpec::Event::Unattached;
    rule.matches = unattachedMatches;
    rule.watchesLeavers = true; // an Equipment or Aura that left the battlefield sees itself become unattached
    rule.defaultText = QStringLiteral("Whenever a card becomes unattached.");
    mode.events.append(rule);
    registry.add(mode);
}

/// Mode$ Mutates: a permanent was merged with another card through mutate (CR 702.140, 730). ValidCard$ is judged
/// against the merged permanent. The server notes the event when a card is merged into a host
/// (server_merged_face.cpp), so every component's trigger sees it, including the card that just merged.
void parseMutates(const ScriptAbility &trigger, TriggerSpec &spec)
{
    spec.event = TriggerSpec::Event::Mutates;
    eventparams::checkParams(trigger, spec, QStringLiteral("Mutates"),
                             {"ValidCard", "Execute", "TriggerZones", "OptionalDecider"});
    const QString valid = trigger.param(QStringLiteral("ValidCard")).trimmed();
    spec.selfOnly = valid == QLatin1String("Card.Self");
    spec.validCard =
        eventparams::cardSelector(valid.isEmpty() ? QStringLiteral("Card") : valid, spec, QStringLiteral("ValidCard"));
    spec.optional = trigger.param(QStringLiteral("OptionalDecider")).trimmed() == QLatin1String("You");
    spec.execute = trigger.param(QStringLiteral("Execute")).trimmed();
}

bool mutatesMatches(const TriggerSpec &spec, const TriggerContext &context)
{
    return spec.validCard.matches(context.facts) == Match::Yes;
}

void registerMutatesTrigger(TriggerModeRegistry &registry)
{
    TriggerMode mode;
    mode.name = QStringLiteral("Mutates");
    mode.apis = {QStringLiteral("Mutates")};
    mode.parse = parseMutates;
    mode.checksChain = true;
    TriggerEventRule rule;
    rule.event = TriggerSpec::Event::Mutates;
    rule.matches = mutatesMatches;
    rule.subjectIsLive = true;
    rule.defaultText = QStringLiteral("Whenever this permanent mutates.");
    mode.events.append(rule);
    registry.add(mode);
}

void registerDungeonCompletedTrigger(TriggerModeRegistry &registry)
{
    TriggerMode mode;
    mode.name = QStringLiteral("DungeonCompleted");
    mode.apis = {QStringLiteral("DungeonCompleted")};
    mode.parse = parseDungeonCompleted;
    mode.checksChain = true;
    TriggerEventRule rule;
    rule.event = TriggerSpec::Event::DungeonCompleted;
    rule.matches = dungeonCompletedMatches;
    rule.subjectIsPlayer = true;
    rule.defaultText = QStringLiteral("Whenever a player completes a dungeon.");
    mode.events.append(rule);
    registry.add(mode);
}
/// Mode$ PayCumulativeUpkeep: the expanded `K:Cumulative upkeep` link answered (paid or declined), noted by the
/// unless payment in server_card_effects.cpp. ValidCard$ judges the permanent (Card.Self for every card that watches
/// its own upkeep) and Paid$ True/False narrows to one answer; absent matches either. The event carries the
/// permanent's last-known facts, so a declined upkeep (the permanent was sacrificed) still reads its age counters.
void parsePayCumulativeUpkeep(const ScriptAbility &trigger, TriggerSpec &spec)
{
    spec.event = TriggerSpec::Event::PayCumulativeUpkeep;
    eventparams::checkParams(trigger, spec, QStringLiteral("PayCumulativeUpkeep"),
                             {"ValidCard", "Paid", "Execute", "TriggerZones", "OptionalDecider"});
    const QString valid = trigger.param(QStringLiteral("ValidCard")).trimmed();
    spec.selfOnly = valid == QLatin1String("Card.Self");
    spec.validCard =
        eventparams::cardSelector(valid.isEmpty() ? QStringLiteral("Card") : valid, spec, QStringLiteral("ValidCard"));
    const QString paid = trigger.param(QStringLiteral("Paid")).trimmed();
    if (paid.isEmpty()) {
        spec.paid = TriggerSpec::PaidFilter::Any;
    } else if (paid == QLatin1String("True")) {
        spec.paid = TriggerSpec::PaidFilter::Paid;
    } else if (paid == QLatin1String("False")) {
        spec.paid = TriggerSpec::PaidFilter::NotPaid;
    } else {
        spec.unsupported.append(QStringLiteral("trigger-param:PayCumulativeUpkeep.Paid"));
    }
    spec.optional = trigger.param(QStringLiteral("OptionalDecider")).trimmed() == QLatin1String("You");
    spec.execute = trigger.param(QStringLiteral("Execute")).trimmed();
}

bool payCumulativeUpkeepMatches(const TriggerSpec &spec, const TriggerContext &context)
{
    return spec.validCard.matches(context.facts) == Match::Yes &&
           (spec.paid == TriggerSpec::PaidFilter::Any ||
            (spec.paid == TriggerSpec::PaidFilter::Paid) == context.upkeepPaid);
}

void registerPayCumulativeUpkeepTrigger(TriggerModeRegistry &registry)
{
    TriggerMode mode;
    mode.name = QStringLiteral("PayCumulativeUpkeep");
    mode.apis = {QStringLiteral("PayCumulativeUpkeep")};
    mode.parse = parsePayCumulativeUpkeep;
    mode.checksChain = true;
    TriggerEventRule rule;
    rule.event = TriggerSpec::Event::PayCumulativeUpkeep;
    rule.matches = payCumulativeUpkeepMatches;
    // A declined upkeep sacrifices the source first, so its own watcher is a leaver by the time it is offered.
    rule.watchesLeavers = true;
    rule.defaultText = QStringLiteral("Whenever a cumulative upkeep is paid or not paid.");
    mode.events.append(rule);
    registry.add(mode);
}

/// `Phase$` as Cockatrice phase numbers, for the modes that narrow by phase (Crewed, ...). The same names
/// changes_zone.cpp reads: a comma list of steps, each a name or an `A->B` range in turn order. False when a name is
/// unknown or a range runs backwards.
bool parseEventPhases(const QString &text, QList<int> &out)
{
    // The same names eventparams::parsePhaseSteps reads, including Forge's spaced step names.
    static const QHash<QString, int> numbers = {{"Untap", 0},
                                                {"Upkeep", 1},
                                                {"Draw", 2},
                                                {"Main1", 3},
                                                {"Precombat Main", 3},
                                                {"Begin Combat", 4},
                                                {"BeginCombat", 4},
                                                {"Declare Attackers", 5},
                                                {"Declare Blockers", 6},
                                                {"First Strike Damage", 7},
                                                {"Combat Damage", 7},
                                                {"End Combat", 8},
                                                {"EndCombat", 8},
                                                {"Main2", 9},
                                                {"Postcombat Main", 9},
                                                {"End of Turn", 10},
                                                {"End Of Turn", 10}};
    out.clear();
    for (const QString &part : text.split(QLatin1Char(','))) {
        const QStringList ends = part.split(QStringLiteral("->"));
        int first = 0;
        int last = 0;
        const auto found = numbers.constFind(ends.first().trimmed());
        const auto foundLast = numbers.constFind(ends.last().trimmed());
        if (ends.size() > 2 || found == numbers.constEnd() || foundLast == numbers.constEnd()) {
            return false;
        }
        first = *found;
        last = *foundLast;
        if (last < first) {
            return false;
        }
        for (int phase = first; phase <= last; ++phase) {
            if (!out.contains(phase)) {
                out.append(phase);
            }
        }
    }
    return !out.isEmpty();
}

/// The shared `ValidPlayer$` shape of a player-subject event: the base words plus the player properties
/// (monarch, enchanted, remembered) every mode shares. A `controls<Type>` qualifier is kept in the spec and judged
/// by the mode's match against the board facts the event lists.
bool playerSubjectMatches(const TriggerSpec &spec, const TriggerContext &context)
{
    eventparams::PlayerFacts facts;
    facts.isController = context.subjectIsController;
    facts.isTurnPlayer = context.subjectIsTurnPlayer;
    facts.isMonarch = context.subjectIsMonarch;
    facts.isEnchantedPlayer = context.subjectIsEnchantedPlayer;
    facts.isRemembered = context.subjectIsRemembered;
    facts.controlsRememberedCard = context.subjectControlsRemembered;
    return eventparams::playerFilterAccepts(spec, facts, context.subjectControlled);
}

/// Mode$ Crewed: a creature crewed a Vehicle. ValidCrew$ judges the crewing creature (TriggerContext::crew); the
/// Vehicle is the event's subject, so `Defined$ TriggeredCard*` names it. Phase$ / PlayerTurn$ narrow when.
void parseCrewed(const ScriptAbility &trigger, TriggerSpec &spec)
{
    spec.event = TriggerSpec::Event::Crewed;
    eventparams::checkParams(
        trigger, spec, QStringLiteral("Crewed"),
        {"ValidCrew", "Execute", "TriggerZones", "OptionalDecider", "Phase", "PlayerTurn", "OpponentTurn"});
    const QString crew = trigger.param(QStringLiteral("ValidCrew")).trimmed();
    spec.selfOnly = crew == QLatin1String("Card.Self");
    spec.validCard =
        eventparams::cardSelector(crew.isEmpty() ? QStringLiteral("Card") : crew, spec, QStringLiteral("ValidCrew"));
    eventparams::parseTurnFilter(trigger, spec, QStringLiteral("Crewed"));
    if (trigger.has(QStringLiteral("Phase")) &&
        !parseEventPhases(trigger.param(QStringLiteral("Phase")), spec.eventPhases)) {
        spec.eventPhases.clear();
        spec.unsupported.append(QStringLiteral("trigger-param:Crewed.Phase"));
    }
}

bool crewedMatches(const TriggerSpec &spec, const TriggerContext &context)
{
    return spec.validCard.matches(context.crew) == Match::Yes;
}

/// Mode$ BecomesCrewed: a Vehicle became crewed. ValidCard$ judges the Vehicle (the event's subject); the optional
/// FirstTimeCrewed$ and ValidCrewAmount$ read how often and by how many creatures it was crewed.
void parseBecomesCrewed(const ScriptAbility &trigger, TriggerSpec &spec)
{
    spec.event = TriggerSpec::Event::BecomesCrewed;
    eventparams::checkParams(
        trigger, spec, QStringLiteral("BecomesCrewed"),
        {"ValidCard", "FirstTimeCrewed", "ValidCrewAmount", "Execute", "TriggerZones", "OptionalDecider"});
    const QString valid = trigger.param(QStringLiteral("ValidCard")).trimmed();
    spec.selfOnly = valid == QLatin1String("Card.Self");
    spec.validCard =
        eventparams::cardSelector(valid.isEmpty() ? QStringLiteral("Card") : valid, spec, QStringLiteral("ValidCard"));
    const QString first = trigger.param(QStringLiteral("FirstTimeCrewed")).trimmed();
    if (!first.isEmpty() && first != QLatin1String("True") && first != QLatin1String("False")) {
        spec.unsupported.append(QStringLiteral("trigger-param:BecomesCrewed.FirstTimeCrewed"));
    } else {
        spec.firstTimeCrewed = first == QLatin1String("True");
    }
    const QString amount = trigger.param(QStringLiteral("ValidCrewAmount")).trimmed();
    if (!amount.isEmpty()) {
        bool ok = false;
        spec.hasCrewAmount = true;
        if (amount.at(0).isDigit()) {
            spec.crewAmount.op = ConditionCompare::EQ; // a bare number is exactly that many crewers
            spec.crewAmount.value = amount.toInt(&ok);
        } else if (ConditionCompare::parse(amount, spec.crewAmount)) {
            ok = true;
        }
        if (!ok) {
            spec.hasCrewAmount = false;
            spec.unsupported.append(QStringLiteral("trigger-param:BecomesCrewed.ValidCrewAmount"));
        }
    }
}

bool becomesCrewedMatches(const TriggerSpec &spec, const TriggerContext &context)
{
    if (spec.validCard.matches(context.facts) != Match::Yes) {
        return false;
    }
    if (spec.firstTimeCrewed && !context.firstTimeCrewed) {
        return false;
    }
    return !spec.hasCrewAmount || spec.crewAmount.test(context.crewCount, spec.crewAmount.value);
}

/// Mode$ Saddled: a creature saddled a Mount (CR 702.171). The Mount is the event's subject; ValidCrew$ judges the
/// creature (TriggerContext::crew). Phase$ / PlayerTurn$ narrow when. A crew action is Mode$ Crewed's, never this one.
void parseSaddled(const ScriptAbility &trigger, TriggerSpec &spec)
{
    spec.event = TriggerSpec::Event::Saddled;
    eventparams::checkParams(
        trigger, spec, QStringLiteral("Saddled"),
        {"ValidCrew", "Execute", "TriggerZones", "OptionalDecider", "Phase", "PlayerTurn", "OpponentTurn"});
    const QString crew = trigger.param(QStringLiteral("ValidCrew")).trimmed();
    if (!crew.isEmpty()) {
        spec.anyCrew = false;
        spec.validCrew = eventparams::cardSelector(crew, spec, QStringLiteral("ValidCrew"));
    }
    eventparams::parseTurnFilter(trigger, spec, QStringLiteral("Saddled"));
    if (trigger.has(QStringLiteral("Phase")) &&
        !parseEventPhases(trigger.param(QStringLiteral("Phase")), spec.eventPhases)) {
        spec.eventPhases.clear();
        spec.unsupported.append(QStringLiteral("trigger-param:Saddled.Phase"));
    }
}

bool saddledMatches(const TriggerSpec &spec, const TriggerContext &context)
{
    if ((spec.turn == TriggerSpec::TurnFilter::YourTurn && !context.controllerIsTurnPlayer) ||
        (spec.turn == TriggerSpec::TurnFilter::OpponentTurn && context.controllerIsTurnPlayer)) {
        return false;
    }
    return spec.anyCrew || spec.validCrew.matches(context.crew) == Match::Yes;
}

/// Mode$ BecomesSaddled: a Mount became saddled. ValidSaddled$ judges the Mount (the event's subject);
/// FirstTimeSaddled$ keeps only the first saddle of the turn.
void parseBecomesSaddled(const ScriptAbility &trigger, TriggerSpec &spec)
{
    spec.event = TriggerSpec::Event::BecomesSaddled;
    eventparams::checkParams(trigger, spec, QStringLiteral("BecomesSaddled"),
                             {"ValidSaddled", "FirstTimeSaddled", "Execute", "TriggerZones", "OptionalDecider"});
    const QString valid = trigger.param(QStringLiteral("ValidSaddled")).trimmed();
    spec.validCard = eventparams::cardSelector(valid.isEmpty() ? QStringLiteral("Card") : valid, spec,
                                               QStringLiteral("ValidSaddled"));
    const QString first = trigger.param(QStringLiteral("FirstTimeSaddled")).trimmed();
    if (!first.isEmpty() && first != QLatin1String("True") && first != QLatin1String("False")) {
        spec.unsupported.append(QStringLiteral("trigger-param:BecomesSaddled.FirstTimeSaddled"));
    } else {
        spec.firstTimeSaddled = first == QLatin1String("True");
    }
}

bool becomesSaddledMatches(const TriggerSpec &spec, const TriggerContext &context)
{
    return spec.validCard.matches(context.facts) == Match::Yes && (!spec.firstTimeSaddled || context.firstTimeSaddled);
}

/// Mode$ Stationed: a creature stationed a Spacecraft (CR 702.184). ValidCard$ judges the Spacecraft (the event's
/// subject), ValidCrew$ the creature (TriggerContext::crew).
void parseStationed(const ScriptAbility &trigger, TriggerSpec &spec)
{
    spec.event = TriggerSpec::Event::Stationed;
    eventparams::checkParams(trigger, spec, QStringLiteral("Stationed"),
                             {"ValidCard", "ValidCrew", "Execute", "TriggerZones", "OptionalDecider"});
    const QString valid = trigger.param(QStringLiteral("ValidCard")).trimmed();
    spec.validCard =
        eventparams::cardSelector(valid.isEmpty() ? QStringLiteral("Card") : valid, spec, QStringLiteral("ValidCard"));
    const QString crew = trigger.param(QStringLiteral("ValidCrew")).trimmed();
    if (!crew.isEmpty()) {
        spec.anyCrew = false;
        spec.validCrew = eventparams::cardSelector(crew, spec, QStringLiteral("ValidCrew"));
    }
}

bool stationedMatches(const TriggerSpec &spec, const TriggerContext &context)
{
    return spec.validCard.matches(context.facts) == Match::Yes &&
           (spec.anyCrew || spec.validCrew.matches(context.crew) == Match::Yes);
}

/// Mode$ Devoured: a creature was devoured (CR 702.82: sacrificed to a Devour keyword or a devour-like enter
/// question). ValidDevoured$ judges the devoured card (the event's subject, judged as it was before it left).
void parseDevoured(const ScriptAbility &trigger, TriggerSpec &spec)
{
    spec.event = TriggerSpec::Event::Devoured;
    eventparams::checkParams(trigger, spec, QStringLiteral("Devoured"),
                             {"ValidDevoured", "Execute", "TriggerZones", "OptionalDecider"});
    const QString valid = trigger.param(QStringLiteral("ValidDevoured")).trimmed();
    spec.validCard = eventparams::cardSelector(valid.isEmpty() ? QStringLiteral("Card") : valid, spec,
                                               QStringLiteral("ValidDevoured"));
}

bool devouredMatches(const TriggerSpec &spec, const TriggerContext &context)
{
    return spec.validCard.matches(context.facts) == Match::Yes;
}

/// Mode$ BecomesPlotted (CR 702.170): a card became plotted, by the plot special action or an AlterAttribute. The
/// plotted card is the subject; it waits in exile, so a printed trigger names TriggerZones$ Exile.
void parseBecomesPlotted(const ScriptAbility &trigger, TriggerSpec &spec)
{
    spec.event = TriggerSpec::Event::BecomesPlotted;
    eventparams::checkParams(trigger, spec, QStringLiteral("BecomesPlotted"),
                             {"ValidCard", "Execute", "TriggerZones", "OptionalDecider"});
    const QString valid = trigger.param(QStringLiteral("ValidCard")).trimmed();
    spec.selfOnly = valid == QLatin1String("Card.Self");
    spec.validCard =
        eventparams::cardSelector(valid.isEmpty() ? QStringLiteral("Card") : valid, spec, QStringLiteral("ValidCard"));
}

bool becomesPlottedMatches(const TriggerSpec &spec, const TriggerContext &context)
{
    return spec.validCard.matches(context.facts) == Match::Yes;
}

/// Mode$ Exerted: a permanent became exerted (an exert attack cost or an exert cost paid for mana).
void parseExerted(const ScriptAbility &trigger, TriggerSpec &spec)
{
    spec.event = TriggerSpec::Event::Exerted;
    eventparams::checkParams(trigger, spec, QStringLiteral("Exerted"),
                             {"ValidCard", "Execute", "TriggerZones", "OptionalDecider"});
    const QString valid = trigger.param(QStringLiteral("ValidCard")).trimmed();
    spec.selfOnly = valid == QLatin1String("Card.Self");
    spec.validCard =
        eventparams::cardSelector(valid.isEmpty() ? QStringLiteral("Card") : valid, spec, QStringLiteral("ValidCard"));
}

bool exertedMatches(const TriggerSpec &spec, const TriggerContext &context)
{
    return spec.validCard.matches(context.facts) == Match::Yes;
}

/// Mode$ Explores: a creature explored. ValidCard$ judges the exploring creature, ValidExplored$ the card it
/// revealed (Land, Card.nonLand, ...).
void parseExplores(const ScriptAbility &trigger, TriggerSpec &spec)
{
    spec.event = TriggerSpec::Event::Explores;
    eventparams::checkParams(trigger, spec, QStringLiteral("Explores"),
                             {"ValidCard", "ValidExplored", "Execute", "TriggerZones", "OptionalDecider"});
    const QString valid = trigger.param(QStringLiteral("ValidCard")).trimmed();
    spec.selfOnly = valid == QLatin1String("Card.Self");
    spec.validCard = eventparams::cardSelector(valid.isEmpty() ? QStringLiteral("Creature") : valid, spec,
                                               QStringLiteral("ValidCard"));
    const QString explored = trigger.param(QStringLiteral("ValidExplored")).trimmed();
    if (!explored.isEmpty()) {
        spec.anyExplored = false;
        spec.validExplored = ValidSelector::parse(explored);
        eventparams::appendSelectorReasons(spec.validExplored, spec.unsupported);
    }
}

bool exploresMatches(const TriggerSpec &spec, const TriggerContext &context)
{
    if (spec.validCard.matches(context.facts) != Match::Yes) {
        return false;
    }
    return spec.anyExplored || (context.exploredKnown && spec.validExplored.matches(context.explored) == Match::Yes);
}

/// Mode$ Championed (CR 702.72): a permanent exiled a card to pay its champion cost. ValidSource$ judges the champion
/// (the event's subject), ValidCard$ the exiled card (the `explored` slot, as the watcher's controller sees it).
void parseChampioned(const ScriptAbility &trigger, TriggerSpec &spec)
{
    spec.event = TriggerSpec::Event::Championed;
    eventparams::checkParams(trigger, spec, QStringLiteral("Championed"),
                             {"ValidCard", "ValidSource", "Execute", "TriggerZones", "OptionalDecider"});
    const QString source = trigger.param(QStringLiteral("ValidSource")).trimmed();
    spec.selfOnly = source == QLatin1String("Card.Self");
    spec.validCard = eventparams::cardSelector(source.isEmpty() ? QStringLiteral("Card") : source, spec,
                                               QStringLiteral("ValidSource"));
    const QString championed = trigger.param(QStringLiteral("ValidCard")).trimmed();
    if (!championed.isEmpty()) {
        spec.anyExplored = false;
        spec.validExplored = ValidSelector::parse(championed);
        eventparams::appendSelectorReasons(spec.validExplored, spec.unsupported);
    }
}

bool championedMatches(const TriggerSpec &spec, const TriggerContext &context)
{
    if (spec.validCard.matches(context.facts) != Match::Yes) {
        return false;
    }
    return spec.anyExplored || (context.exploredKnown && spec.validExplored.matches(context.explored) == Match::Yes);
}

void registerChampionedTrigger(TriggerModeRegistry &registry)
{
    TriggerMode mode;
    mode.name = QStringLiteral("Championed");
    mode.apis = {QStringLiteral("Championed")};
    mode.parse = parseChampioned;
    mode.checksChain = true;
    TriggerEventRule rule;
    rule.event = TriggerSpec::Event::Championed;
    rule.matches = championedMatches;
    rule.subjectIsLive = true;
    rule.defaultText = QStringLiteral("Whenever a permanent championed a card.");
    mode.events.append(rule);
    registry.add(mode);
}

/// Mode$ Proliferate: a player proliferated. ValidPlayer$ names who.
void parseProliferate(const ScriptAbility &trigger, TriggerSpec &spec)
{
    spec.event = TriggerSpec::Event::Proliferate;
    eventparams::checkParams(
        trigger, spec, QStringLiteral("Proliferate"),
        {"ValidPlayer", "Execute", "TriggerZones", "OptionalDecider", "PlayerTurn", "OpponentTurn"});
    if (!eventparams::playerFilter(trigger.param(QStringLiteral("ValidPlayer")), spec.player, nullptr, nullptr,
                                   eventparams::PlayerWords::Event)) {
        spec.unsupported.append(QStringLiteral("trigger-param:Proliferate.ValidPlayer"));
    }
    eventparams::parseTurnFilter(trigger, spec, QStringLiteral("Proliferate"));
}

/// Mode$ SpellCopy / SpellAbilityCopy: a spell was copied. ValidCard$ judges the copied spell, ValidActivatingPlayer$
/// who copied it, IsSingleTarget$ True only a copy of a spell with a single target (the copy reselects it).
void parseSpellCopy(const ScriptAbility &trigger, TriggerSpec &spec)
{
    spec.event = TriggerSpec::Event::SpellCopy;
    eventparams::checkParams(
        trigger, spec, trigger.api,
        {"ValidCard", "ValidActivatingPlayer", "IsSingleTarget", "Execute", "TriggerZones", "OptionalDecider"});
    const QString valid = trigger.param(QStringLiteral("ValidCard")).trimmed();
    spec.spellFilter = SpellFilter::parse(valid.isEmpty() ? QStringLiteral("Card") : valid);
    for (const QString &reason : spec.spellFilter.unsupported) {
        spec.unsupported.append(QStringLiteral("trigger-valid:ValidCard.") + reason);
    }
    const QString who = trigger.param(QStringLiteral("ValidActivatingPlayer")).trimmed();
    if (!eventparams::playerFilter(who, spec.activator)) {
        // The caster words SpellCast also reads: `Player.EnchantedBy` (the watcher is an Aura), `Player.Active` and
        // `Player.!Active` (the copier is, or is not, the turn player). Judged where the offer is made.
        if (who == QLatin1String("Player.EnchantedBy")) {
            spec.activator = TriggerSpec::PlayerFilter::Any;
            spec.activatorEnchantedBy = true;
        } else if (who == QLatin1String("Player.Active")) {
            spec.activator = TriggerSpec::PlayerFilter::Any;
            spec.activatorActive = true;
        } else if (who == QLatin1String("Player.!Active")) {
            spec.activator = TriggerSpec::PlayerFilter::Any;
            spec.activatorNotActive = true;
        } else {
            spec.unsupported.append(QStringLiteral("trigger-param:") + spec.mode +
                                    QStringLiteral(".ValidActivatingPlayer"));
        }
    }
    if (trigger.has(QStringLiteral("IsSingleTarget"))) {
        if (trigger.param(QStringLiteral("IsSingleTarget")).trimmed() == QLatin1String("True")) {
            spec.singleTarget = true;
        } else {
            spec.unsupported.append(QStringLiteral("trigger-param:") + spec.mode + QStringLiteral(".IsSingleTarget"));
        }
    }
}

bool spellCopyMatches(const TriggerSpec &spec, const TriggerContext &context)
{
    if (spec.spellFilter.matches(context.spell) != Match::Yes) {
        return false;
    }
    if (spec.singleTarget && !context.spellOnlyTarget) {
        return false;
    }
    if (spec.activator != TriggerSpec::PlayerFilter::Any &&
        (spec.activator == TriggerSpec::PlayerFilter::You) != context.casterIsController) {
        return false;
    }
    // The same caster words SpellCast judges: with no known turn player nothing is offered.
    if (spec.activatorActive && (!context.turnPlayerKnown || !context.casterIsTurnPlayer)) {
        return false;
    }
    if (spec.activatorNotActive && (!context.turnPlayerKnown || context.casterIsTurnPlayer)) {
        return false;
    }
    return !spec.activatorEnchantedBy || context.casterIsEnchantedPlayer;
}

/// Mode$ BecomeMonarch: a player became the monarch. ValidPlayer$ names who. BeginTurn$ You ("if you were the
/// monarch as the turn began") reads only the word You (TurnHistory::monarchAtTurnStart).
void parseBecomeMonarch(const ScriptAbility &trigger, TriggerSpec &spec)
{
    spec.event = TriggerSpec::Event::BecomeMonarch;
    eventparams::checkParams(trigger, spec, QStringLiteral("BecomeMonarch"),
                             {"ValidPlayer", "Execute", "TriggerZones", "OptionalDecider", "BeginTurn"});
    if (!eventparams::playerFilter(trigger.param(QStringLiteral("ValidPlayer")), spec.player, nullptr, nullptr,
                                   eventparams::PlayerWords::Event)) {
        spec.unsupported.append(QStringLiteral("trigger-param:BecomeMonarch.ValidPlayer"));
    }
    if (trigger.has(QStringLiteral("BeginTurn"))) {
        if (trigger.param(QStringLiteral("BeginTurn")).trimmed() == QLatin1String("You")) {
            spec.beginTurnMonarchYou = true;
        } else {
            spec.unsupported.append(QStringLiteral("trigger-param:BecomeMonarch.BeginTurn"));
        }
    }
}

bool becomeMonarchMatches(const TriggerSpec &spec, const TriggerContext &context)
{
    return (!spec.beginTurnMonarchYou || context.watcherWasMonarchAtTurnStart) && playerSubjectMatches(spec, context);
}

/// Mode$ Adapt: a permanent adapted (a PutCounter with `Adapt$ N` put counters on it). ValidCard$ judges it.
void parseAdapt(const ScriptAbility &trigger, TriggerSpec &spec)
{
    spec.event = TriggerSpec::Event::Adapt;
    eventparams::checkParams(trigger, spec, QStringLiteral("Adapt"),
                             {"ValidCard", "Execute", "TriggerZones", "OptionalDecider"});
    const QString valid = trigger.param(QStringLiteral("ValidCard")).trimmed();
    spec.selfOnly = valid == QLatin1String("Card.Self");
    spec.validCard =
        eventparams::cardSelector(valid.isEmpty() ? QStringLiteral("Card") : valid, spec, QStringLiteral("ValidCard"));
}

bool adaptMatches(const TriggerSpec &spec, const TriggerContext &context)
{
    return spec.validCard.matches(context.facts) == Match::Yes;
}

/// Mode$ BecomeRenowned: a creature became renowned (K:Renown after it dealt combat damage to a player).
void parseBecomeRenowned(const ScriptAbility &trigger, TriggerSpec &spec)
{
    spec.event = TriggerSpec::Event::BecomeRenowned;
    eventparams::checkParams(trigger, spec, QStringLiteral("BecomeRenowned"),
                             {"ValidCard", "Execute", "TriggerZones", "OptionalDecider"});
    const QString valid = trigger.param(QStringLiteral("ValidCard")).trimmed();
    spec.selfOnly = valid == QLatin1String("Card.Self");
    spec.validCard =
        eventparams::cardSelector(valid.isEmpty() ? QStringLiteral("Card") : valid, spec, QStringLiteral("ValidCard"));
}

bool becomeRenownedMatches(const TriggerSpec &spec, const TriggerContext &context)
{
    return spec.validCard.matches(context.facts) == Match::Yes;
}

void registerCrewedTrigger(TriggerModeRegistry &registry)
{
    TriggerMode mode;
    mode.name = QStringLiteral("Crewed");
    mode.apis = {QStringLiteral("Crewed")};
    mode.parse = parseCrewed;
    mode.checksChain = true;
    TriggerEventRule rule;
    rule.event = TriggerSpec::Event::Crewed;
    rule.matches = crewedMatches;
    rule.subjectIsLive = true;
    rule.defaultText = QStringLiteral("Whenever a creature crews a Vehicle.");
    mode.events.append(rule);
    registry.add(mode);
}

void registerBecomesCrewedTrigger(TriggerModeRegistry &registry)
{
    TriggerMode mode;
    mode.name = QStringLiteral("BecomesCrewed");
    mode.apis = {QStringLiteral("BecomesCrewed")};
    mode.parse = parseBecomesCrewed;
    mode.checksChain = true;
    TriggerEventRule rule;
    rule.event = TriggerSpec::Event::BecomesCrewed;
    rule.matches = becomesCrewedMatches;
    rule.subjectIsLive = true;
    rule.defaultText = QStringLiteral("Whenever a Vehicle becomes crewed.");
    mode.events.append(rule);
    registry.add(mode);
}

/// Mode$ GiveGift: a player gave a gift promised as a spell was cast (CR 702.174). ValidPlayer$ names who; the
/// gift itself is given by the spell's GiftAbility chain, so the event belongs to the player, not a card.
void parseGiveGift(const ScriptAbility &trigger, TriggerSpec &spec)
{
    spec.event = TriggerSpec::Event::GiveGift;
    eventparams::checkParams(trigger, spec, QStringLiteral("GiveGift"),
                             {"ValidPlayer", "Execute", "TriggerZones", "OptionalDecider"});
    if (!eventparams::playerFilter(trigger.param(QStringLiteral("ValidPlayer")), spec.player, nullptr, nullptr,
                                   eventparams::PlayerWords::Event)) {
        spec.unsupported.append(QStringLiteral("trigger-param:GiveGift.ValidPlayer"));
    }
}

/// Saddled, BecomesSaddled, Stationed and Devoured: keyword actions a handler performs on a card it already names.
/// The permanent the action happened to is the event's subject; the creature that did it travels in the crew slot.
void registerKeywordActionTriggers(TriggerModeRegistry &registry)
{
    auto add = [&registry](const QString &name, TriggerSpec::Event event,
                           bool (*matches)(const TriggerSpec &, const TriggerContext &),
                           void (*parse)(const ScriptAbility &, TriggerSpec &), const QString &text, bool subjectIsLive,
                           bool subjectIsPlayer = false) {
        TriggerMode mode;
        mode.name = name;
        mode.apis = {name};
        mode.parse = parse;
        mode.checksChain = true;
        TriggerEventRule rule;
        rule.event = event;
        rule.matches = matches;
        rule.subjectIsLive = subjectIsLive;
        rule.subjectIsPlayer = subjectIsPlayer;
        rule.defaultText = text;
        mode.events.append(rule);
        registry.add(mode);
    };
    add(QStringLiteral("Saddled"), TriggerSpec::Event::Saddled, saddledMatches, parseSaddled,
        QStringLiteral("Whenever a creature saddles a Mount."), true);
    add(QStringLiteral("BecomesSaddled"), TriggerSpec::Event::BecomesSaddled, becomesSaddledMatches,
        parseBecomesSaddled, QStringLiteral("Whenever a Mount becomes saddled."), true);
    add(QStringLiteral("Stationed"), TriggerSpec::Event::Stationed, stationedMatches, parseStationed,
        QStringLiteral("Whenever a creature stations a Spacecraft."), true);
    add(QStringLiteral("Devoured"), TriggerSpec::Event::Devoured, devouredMatches, parseDevoured,
        QStringLiteral("Whenever a creature is devoured."), false);
    add(QStringLiteral("BecomesPlotted"), TriggerSpec::Event::BecomesPlotted, becomesPlottedMatches,
        parseBecomesPlotted, QStringLiteral("Whenever a card becomes plotted."), false);
    add(QStringLiteral("GiveGift"), TriggerSpec::Event::GiveGift, playerSubjectMatches, parseGiveGift,
        QStringLiteral("Whenever a player gives a gift."), false, true);
}

void registerExertedTrigger(TriggerModeRegistry &registry)
{
    TriggerMode mode;
    mode.name = QStringLiteral("Exerted");
    mode.apis = {QStringLiteral("Exerted")};
    mode.parse = parseExerted;
    mode.checksChain = true;
    TriggerEventRule rule;
    rule.event = TriggerSpec::Event::Exerted;
    rule.matches = exertedMatches;
    rule.subjectIsLive = true;
    rule.defaultText = QStringLiteral("Whenever a permanent is exerted.");
    mode.events.append(rule);
    registry.add(mode);
}

void registerExploresTrigger(TriggerModeRegistry &registry)
{
    TriggerMode mode;
    mode.name = QStringLiteral("Explores");
    mode.apis = {QStringLiteral("Explores")};
    mode.parse = parseExplores;
    mode.checksChain = true;
    TriggerEventRule rule;
    rule.event = TriggerSpec::Event::Explores;
    rule.matches = exploresMatches;
    rule.subjectIsLive = true;
    rule.defaultText = QStringLiteral("Whenever a creature explores.");
    mode.events.append(rule);
    registry.add(mode);
}

void registerProliferateTrigger(TriggerModeRegistry &registry)
{
    TriggerMode mode;
    mode.name = QStringLiteral("Proliferate");
    mode.apis = {QStringLiteral("Proliferate")};
    mode.parse = parseProliferate;
    mode.checksChain = true;
    TriggerEventRule rule;
    rule.event = TriggerSpec::Event::Proliferate;
    rule.matches = playerSubjectMatches;
    rule.subjectIsPlayer = true;
    rule.defaultText = QStringLiteral("Whenever a player proliferates.");
    mode.events.append(rule);
    registry.add(mode);
}

void registerSpellCopyTrigger(TriggerModeRegistry &registry)
{
    TriggerMode mode;
    mode.name = QStringLiteral("SpellCopy");
    mode.apis = {QStringLiteral("SpellCopy"), QStringLiteral("SpellAbilityCopy")};
    mode.parse = parseSpellCopy;
    mode.checksChain = true;
    TriggerEventRule rule;
    rule.event = TriggerSpec::Event::SpellCopy;
    rule.matches = spellCopyMatches;
    rule.subjectIsSpell = true;
    rule.defaultText = QStringLiteral("Whenever a spell is copied.");
    mode.events.append(rule);
    registry.add(mode);
}

void registerBecomeMonarchTrigger(TriggerModeRegistry &registry)
{
    TriggerMode mode;
    mode.name = QStringLiteral("BecomeMonarch");
    mode.apis = {QStringLiteral("BecomeMonarch")};
    mode.parse = parseBecomeMonarch;
    mode.checksChain = true;
    TriggerEventRule rule;
    rule.event = TriggerSpec::Event::BecomeMonarch;
    rule.matches = becomeMonarchMatches;
    rule.subjectIsPlayer = true;
    rule.defaultText = QStringLiteral("Whenever a player becomes the monarch.");
    mode.events.append(rule);
    registry.add(mode);
}

void registerAdaptTrigger(TriggerModeRegistry &registry)
{
    TriggerMode mode;
    mode.name = QStringLiteral("Adapt");
    mode.apis = {QStringLiteral("Adapt")};
    mode.parse = parseAdapt;
    mode.checksChain = true;
    TriggerEventRule rule;
    rule.event = TriggerSpec::Event::Adapt;
    rule.matches = adaptMatches;
    rule.subjectIsLive = true;
    rule.defaultText = QStringLiteral("Whenever a permanent adapts.");
    mode.events.append(rule);
    registry.add(mode);
}

void registerBecomeRenownedTrigger(TriggerModeRegistry &registry)
{
    TriggerMode mode;
    mode.name = QStringLiteral("BecomeRenowned");
    mode.apis = {QStringLiteral("BecomeRenowned")};
    mode.parse = parseBecomeRenowned;
    mode.checksChain = true;
    TriggerEventRule rule;
    rule.event = TriggerSpec::Event::BecomeRenowned;
    rule.matches = becomeRenownedMatches;
    rule.subjectIsLive = true;
    rule.defaultText = QStringLiteral("Whenever a creature becomes renowned.");
    mode.events.append(rule);
    registry.add(mode);
}

/// The shared shape of a mode whose event happens to a player: ValidPlayer$ into spec.player and OptionalDecider$
/// into spec.optional (a decider other than You is a reason checkParams already names). @p extra lists the mode's
/// other parameters.
void parsePlayerSubject(const ScriptAbility &trigger,
                        TriggerSpec &spec,
                        const QString &mode,
                        const QSet<QString> &extra = {})
{
    QSet<QString> known = {"ValidPlayer", "Execute", "TriggerZones", "OptionalDecider"};
    for (const QString &key : extra) {
        known.insert(key);
    }
    eventparams::checkParams(trigger, spec, mode, known);
    if (!eventparams::playerFilter(trigger.param(QStringLiteral("ValidPlayer")), spec.player, nullptr,
                                   &spec.playerControls, eventparams::PlayerWords::Event)) {
        spec.unsupported.append(QStringLiteral("trigger-param:") + mode + QStringLiteral(".ValidPlayer"));
    }
    spec.optional = trigger.param(QStringLiteral("OptionalDecider")).trimmed() == QLatin1String("You");
}

/// Mode$ LosesGame: a player lost the game (conceded). ValidPlayer$ names who (You, Opponent or any player).
void parseLosesGame(const ScriptAbility &trigger, TriggerSpec &spec)
{
    spec.event = TriggerSpec::Event::LosesGame;
    parsePlayerSubject(trigger, spec, QStringLiteral("LosesGame"));
}

/// Mode$ FacesDilemma: a player faced a dilemma, choosing one or more modes for a spell or ability. ValidPlayer$
/// names who. Random$ True fires only for a choice the server made at random (`AtRandom$`).
void parseFacesDilemma(const ScriptAbility &trigger, TriggerSpec &spec)
{
    spec.event = TriggerSpec::Event::FacesDilemma;
    parsePlayerSubject(trigger, spec, QStringLiteral("FacesDilemma"), {"Random"});
    const QString random = trigger.param(QStringLiteral("Random")).trimmed();
    if (random == QLatin1String("True")) {
        spec.randomOnly = true;
    } else if (trigger.has(QStringLiteral("Random")) && random != QLatin1String("False")) {
        spec.unsupported.append(QStringLiteral("trigger-param:FacesDilemma.Random"));
    }
}

bool facesDilemmaMatches(const TriggerSpec &spec, const TriggerContext &context)
{
    return (!spec.randomOnly || context.randomChoice) && playerSubjectMatches(spec, context);
}

/// Mode$ TurnBegin: a turn began. ValidPlayer$ names whose turn (You, Opponent or any player).
void parseTurnBegin(const ScriptAbility &trigger, TriggerSpec &spec)
{
    spec.event = TriggerSpec::Event::TurnBegin;
    parsePlayerSubject(trigger, spec, QStringLiteral("TurnBegin"));
}

/// Mode$ PayLife: a player paid life as a cost (not damage, which is LifeLost). ValidPlayer$ names who;
/// TriggerCount$LifeAmount is the amount paid.
void parsePayLife(const ScriptAbility &trigger, TriggerSpec &spec)
{
    spec.event = TriggerSpec::Event::PayLife;
    parsePlayerSubject(trigger, spec, QStringLiteral("PayLife"));
}

/// Mode$ Foretell: a player foretold a card, exiling it face down from hand as the foretell special action
/// (CR 702.143a). ValidPlayer$ names who; the card is face down, so nothing names it.
void parseForetell(const ScriptAbility &trigger, TriggerSpec &spec)
{
    spec.event = TriggerSpec::Event::Foretell;
    parsePlayerSubject(trigger, spec, QStringLiteral("Foretell"));
}

/// Mode$ CollectEvidence: a player collected evidence, exiling cards from their graveyard whose mana values total the
/// amount as a cost (CR 701.59). ValidPlayer$ names who.
void parseCollectEvidence(const ScriptAbility &trigger, TriggerSpec &spec)
{
    spec.event = TriggerSpec::Event::CollectEvidence;
    parsePlayerSubject(trigger, spec, QStringLiteral("CollectEvidence"));
}

/// Mode$ Shuffled: a player shuffled their library. ValidPlayer$ names who.
void parseShuffled(const ScriptAbility &trigger, TriggerSpec &spec)
{
    spec.event = TriggerSpec::Event::Shuffled;
    parsePlayerSubject(trigger, spec, QStringLiteral("Shuffled"));
}

/// Mode$ DamagePreventedOnce: damage that would be dealt to a player was prevented (CR 615). ValidTarget$ names the
/// player (the same words ValidPlayer$ takes); TriggerCount$DamageAmount is the amount prevented. A ValidSource$ is not
/// judged (the event does not keep the source), so it keeps the trigger manual.
void parseDamagePrevented(const ScriptAbility &trigger, TriggerSpec &spec)
{
    spec.event = TriggerSpec::Event::DamagePrevented;
    eventparams::checkParams(trigger, spec, QStringLiteral("DamagePreventedOnce"),
                             {"ValidTarget", "Execute", "TriggerZones", "OptionalDecider"});
    if (!trigger.has(QStringLiteral("ValidTarget")) ||
        !eventparams::playerFilter(trigger.param(QStringLiteral("ValidTarget")), spec.player, nullptr,
                                   &spec.playerControls, eventparams::PlayerWords::Event)) {
        spec.unsupported.append(QStringLiteral("trigger-param:DamagePreventedOnce.ValidTarget"));
    }
    spec.optional = trigger.param(QStringLiteral("OptionalDecider")).trimmed() == QLatin1String("You");
}

/// Mode$ ChangesController: a permanent on a battlefield changed controller. ValidCard$ judges it as the watcher
/// sees it now (under the new controller). ValidOriginalController$ judges the controller it had before the change:
/// for the card's own trigger `You` is the controller that lost it (the trigger belongs to them), otherwise it is the
/// watcher's controller. TriggerController$ TriggeredCardController is the default; any other form would need the
/// offer on another player's stack and stays manual.
void parseChangesController(const ScriptAbility &trigger, TriggerSpec &spec)
{
    spec.event = TriggerSpec::Event::ChangesController;
    eventparams::checkParams(
        trigger, spec, QStringLiteral("ChangesController"),
        {"ValidCard", "ValidOriginalController", "Execute", "TriggerZones", "OptionalDecider", "TriggerController"});
    const QString valid = trigger.param(QStringLiteral("ValidCard")).trimmed();
    spec.selfOnly = valid == QLatin1String("Card.Self");
    spec.validCard =
        eventparams::cardSelector(valid.isEmpty() ? QStringLiteral("Card") : valid, spec, QStringLiteral("ValidCard"));
    if (!eventparams::playerFilter(trigger.param(QStringLiteral("ValidOriginalController")), spec.originalController)) {
        spec.unsupported.append(QStringLiteral("trigger-param:ChangesController.ValidOriginalController"));
    }
    const QString controller = trigger.param(QStringLiteral("TriggerController")).trimmed();
    if (!controller.isEmpty() &&
        !eventparams::readTriggerController(trigger, spec,
                                            {TriggerSpec::TriggerPlayer::TriggeredCardController,
                                             TriggerSpec::TriggerPlayer::TriggeredOriginalController})) {
        spec.unsupported.append(QStringLiteral("trigger-param:ChangesController.TriggerController"));
    }
    if (!eventparams::readOptionalDecider(trigger, spec)) {
        spec.unsupported.append(QStringLiteral("trigger-param:ChangesController.OptionalDecider"));
    }
}

bool changesControllerMatches(const TriggerSpec &spec, const TriggerContext &context)
{
    if (spec.validCard.matches(context.facts) != Match::Yes) {
        return false;
    }
    if (spec.originalController == TriggerSpec::PlayerFilter::Any) {
        return true;
    }
    if (!context.originalControllerKnown) {
        return false; // an unknown original controller never matches
    }
    // "You" is the trigger's controller. The card's own trigger belongs to the player who lost it (the original
    // controller); a watcher of another card is its own controller.
    const bool oldIsYou = context.originalControllerIsYou || context.facts.isSource;
    if (spec.originalController == TriggerSpec::PlayerFilter::You) {
        return oldIsYou;
    }
    if (spec.originalController == TriggerSpec::PlayerFilter::Opponent) {
        return !oldIsYou;
    }
    return true;
}

/// Mode$ DayTimeChanges: day became night or night became day (CR 730). NewDayTime$ narrows it to one direction.
void parseDayTimeChanges(const ScriptAbility &trigger, TriggerSpec &spec)
{
    spec.event = TriggerSpec::Event::DayTimeChanges;
    eventparams::checkParams(trigger, spec, QStringLiteral("DayTimeChanges"),
                             {"NewDayTime", "Execute", "TriggerZones", "OptionalDecider"});
    const QString when = trigger.param(QStringLiteral("NewDayTime")).trimmed();
    if (when == QLatin1String("Day")) {
        spec.newDayTime = 1;
    } else if (when == QLatin1String("Night")) {
        spec.newDayTime = 2;
    } else if (!when.isEmpty()) {
        spec.unsupported.append(QStringLiteral("trigger-param:DayTimeChanges.NewDayTime"));
    }
    spec.optional = trigger.param(QStringLiteral("OptionalDecider")).trimmed() == QLatin1String("You");
}

bool dayTimeChangesMatches(const TriggerSpec &spec, const TriggerContext &context)
{
    return spec.newDayTime == 0 || (context.dayTimeKnown && context.dayTime == spec.newDayTime);
}

/// Mode$ Vote: the players finished a vote (CR 701.38). List$ names which of the vote's lists the effect reads
/// (OppVotedSame, OppVotedDiff); the offer records both for the watcher's controller, so it only has to be known. The
/// trigger fires for every vote that finishes, as the card text says; a list no reader knows stays manual.
void parseVote(const ScriptAbility &trigger, TriggerSpec &spec)
{
    spec.event = TriggerSpec::Event::Vote;
    eventparams::checkParams(trigger, spec, QStringLiteral("Vote"),
                             {"List", "Execute", "TriggerZones", "OptionalDecider"});
    for (const QString &name : trigger.param(QStringLiteral("List")).split(',', Qt::SkipEmptyParts)) {
        const QString list = name.trimmed();
        if (list != QLatin1String("OppVotedSame") && list != QLatin1String("OppVotedDiff")) {
            spec.unsupported.append(QStringLiteral("trigger-param:Vote.List"));
        }
    }
    spec.optional = trigger.param(QStringLiteral("OptionalDecider")).trimmed() == QLatin1String("You");
}

bool voteMatches(const TriggerSpec &, const TriggerContext &)
{
    return true;
}

void registerLosesGameTrigger(TriggerModeRegistry &registry)
{
    TriggerMode mode;
    mode.name = QStringLiteral("LosesGame");
    mode.apis = {QStringLiteral("LosesGame")};
    mode.parse = parseLosesGame;
    mode.checksChain = true;
    TriggerEventRule rule;
    rule.event = TriggerSpec::Event::LosesGame;
    rule.matches = playerSubjectMatches;
    rule.subjectIsPlayer = true;
    rule.defaultText = QStringLiteral("Whenever a player loses the game.");
    mode.events.append(rule);
    registry.add(mode);
}

void registerFacesDilemmaTrigger(TriggerModeRegistry &registry)
{
    TriggerMode mode;
    mode.name = QStringLiteral("FacesDilemma");
    mode.apis = {QStringLiteral("FacesDilemma")};
    mode.parse = parseFacesDilemma;
    mode.checksChain = true;
    TriggerEventRule rule;
    rule.event = TriggerSpec::Event::FacesDilemma;
    rule.matches = facesDilemmaMatches;
    rule.subjectIsPlayer = true;
    rule.defaultText = QStringLiteral("Whenever a player faces a dilemma.");
    mode.events.append(rule);
    registry.add(mode);
}

void registerTurnBeginTrigger(TriggerModeRegistry &registry)
{
    TriggerMode mode;
    mode.name = QStringLiteral("TurnBegin");
    mode.apis = {QStringLiteral("TurnBegin")};
    mode.parse = parseTurnBegin;
    mode.checksChain = true;
    TriggerEventRule rule;
    rule.event = TriggerSpec::Event::TurnBegin;
    rule.matches = playerSubjectMatches;
    rule.subjectIsPlayer = true; // the turn player is the subject, so ValidPlayer$ can name whose turn it is
    rule.defaultText = QStringLiteral("At the beginning of each turn.");
    mode.events.append(rule);
    registry.add(mode);
}

void registerPayLifeTrigger(TriggerModeRegistry &registry)
{
    TriggerMode mode;
    mode.name = QStringLiteral("PayLife");
    mode.apis = {QStringLiteral("PayLife")};
    mode.parse = parsePayLife;
    mode.checksChain = true;
    TriggerEventRule rule;
    rule.event = TriggerSpec::Event::PayLife;
    rule.matches = playerSubjectMatches;
    rule.subjectIsPlayer = true; // the payer is the subject: ValidPlayer$ judges them
    rule.defaultText = QStringLiteral("Whenever a player pays life.");
    mode.events.append(rule);
    registry.add(mode);
}

void registerForetellTrigger(TriggerModeRegistry &registry)
{
    TriggerMode mode;
    mode.name = QStringLiteral("Foretell");
    mode.apis = {QStringLiteral("Foretell")};
    mode.parse = parseForetell;
    mode.checksChain = true;
    TriggerEventRule rule;
    rule.event = TriggerSpec::Event::Foretell;
    rule.matches = playerSubjectMatches;
    rule.subjectIsPlayer = true; // the player who foretold is the subject
    rule.defaultText = QStringLiteral("Whenever a player foretells a card.");
    mode.events.append(rule);
    registry.add(mode);
}

void registerCollectEvidenceTrigger(TriggerModeRegistry &registry)
{
    TriggerMode mode;
    mode.name = QStringLiteral("CollectEvidence");
    mode.apis = {QStringLiteral("CollectEvidence")};
    mode.parse = parseCollectEvidence;
    mode.checksChain = true;
    TriggerEventRule rule;
    rule.event = TriggerSpec::Event::CollectEvidence;
    rule.matches = playerSubjectMatches;
    rule.subjectIsPlayer = true; // the player who collected is the subject
    rule.defaultText = QStringLiteral("Whenever a player collects evidence.");
    mode.events.append(rule);
    registry.add(mode);
}

void registerShuffledTrigger(TriggerModeRegistry &registry)
{
    TriggerMode mode;
    mode.name = QStringLiteral("Shuffled");
    mode.apis = {QStringLiteral("Shuffled")};
    mode.parse = parseShuffled;
    mode.checksChain = true;
    TriggerEventRule rule;
    rule.event = TriggerSpec::Event::Shuffled;
    rule.matches = playerSubjectMatches;
    rule.subjectIsPlayer = true;
    rule.defaultText = QStringLiteral("Whenever a player shuffles their library.");
    mode.events.append(rule);
    registry.add(mode);
}

void registerDamagePreventedTrigger(TriggerModeRegistry &registry)
{
    TriggerMode mode;
    mode.name = QStringLiteral("DamagePreventedOnce");
    mode.apis = {QStringLiteral("DamagePreventedOnce")};
    mode.parse = parseDamagePrevented;
    mode.checksChain = true;
    TriggerEventRule rule;
    rule.event = TriggerSpec::Event::DamagePrevented;
    rule.matches = playerSubjectMatches;
    rule.subjectIsPlayer = true;
    rule.defaultText = QStringLiteral("Whenever damage that would be dealt to a player is prevented.");
    mode.events.append(rule);
    registry.add(mode);
}

void registerChangesControllerTrigger(TriggerModeRegistry &registry)
{
    TriggerMode mode;
    mode.name = QStringLiteral("ChangesController");
    mode.apis = {QStringLiteral("ChangesController")};
    mode.parse = parseChangesController;
    mode.checksChain = true;
    TriggerEventRule rule;
    rule.event = TriggerSpec::Event::ChangesController;
    rule.matches = changesControllerMatches;
    rule.subjectIsLive = true;
    rule.defaultText = QStringLiteral("Whenever a permanent changes controller.");
    mode.events.append(rule);
    registry.add(mode);
}

void registerVoteTrigger(TriggerModeRegistry &registry)
{
    TriggerMode mode;
    mode.name = QStringLiteral("Vote");
    mode.apis = {QStringLiteral("Vote")};
    mode.parse = parseVote;
    mode.checksChain = true;
    TriggerEventRule rule;
    rule.event = TriggerSpec::Event::Vote;
    rule.matches = voteMatches;
    rule.subjectless = true;
    rule.defaultText = QStringLiteral("Whenever players finish voting.");
    mode.events.append(rule);
    registry.add(mode);
}

void registerDayTimeChangesTrigger(TriggerModeRegistry &registry)
{
    TriggerMode mode;
    mode.name = QStringLiteral("DayTimeChanges");
    mode.apis = {QStringLiteral("DayTimeChanges")};
    mode.parse = parseDayTimeChanges;
    mode.checksChain = true;
    TriggerEventRule rule;
    rule.event = TriggerSpec::Event::DayTimeChanges;
    rule.matches = dayTimeChangesMatches;
    rule.subjectless = true;
    rule.defaultText = QStringLiteral("Whenever day becomes night or night becomes day.");
    mode.events.append(rule);
    registry.add(mode);
}

/// Mode$ Exiled: a card was put into exile. Origin$ narrows the zone it left and ValidCard$ judges the card as it was.
/// The server already notes the zone change (Server_AbstractPlayer::moveCard), and the ChangesZone rule for it checks
/// exactly those fields, so the mode rides that event instead of raising one of its own.
void parseExiled(const ScriptAbility &trigger, TriggerSpec &spec)
{
    spec.event = TriggerSpec::Event::ZoneChanged;
    eventparams::checkParams(trigger, spec, QStringLiteral("Exiled"),
                             {"ValidCard", "Origin", "Execute", "TriggerZones", "OptionalDecider"});
    eventparams::parseZones(trigger.param(QStringLiteral("Origin")), QStringLiteral("Origin"), spec.originZones, spec);
    spec.destinationZones = {QStringLiteral("rfg")};
    // `wasCastByYou` and the other history terms are read off the card the move captured, as for ChangesZone.
    const QString valid = TriggerSelfState::strip(trigger.param(QStringLiteral("ValidCard")).trimmed(), spec.selfState);
    const QString selector = valid.isEmpty() ? QStringLiteral("Card") : valid;
    spec.selfOnly = selector == QLatin1String("Card.Self");
    spec.validCard = ValidSelector::parse(selector);
    if (selector.isEmpty() || !spec.validCard.isSupported()) {
        eventparams::appendSelectorReasons(spec.validCard, spec.unsupported);
    }
    spec.optional = trigger.param(QStringLiteral("OptionalDecider")).trimmed() == QLatin1String("You");
}

void registerExiledTrigger(TriggerModeRegistry &registry)
{
    TriggerMode mode;
    mode.name = QStringLiteral("Exiled");
    mode.apis = {QStringLiteral("Exiled")};
    mode.parse = parseExiled;
    mode.checksChain = true;
    // No event rule of its own: TriggerModeRegistry::ruleFor(ZoneChanged) is ChangesZone's, which judges Origin$,
    // Destination$ and ValidCard$ from the spec. Adding another ZoneChanged rule here would be dead (the first wins).
    registry.add(mode);
}

/// Mode$ Destroyed: a permanent was destroyed. The server notes every card leaving the battlefield as a Dies event,
/// so the mode rides it instead of raising one of its own; the destination is narrowed to the graveyard, which is
/// where a destroyed permanent goes (a bounce, exile or command-zone move is not one). The event must also be marked
/// as a destruction (a Destroy effect, lethal damage or deathtouch, CR 701.8 and 704.5g-h): a sacrifice, zero
/// toughness or the legend rule does not offer it (#2269). ValidCauser$ reads Player.Opponent / Player.You.
void parseDestroyed(const ScriptAbility &trigger, TriggerSpec &spec)
{
    spec.event = TriggerSpec::Event::Dies;
    spec.destinationZones = {QStringLiteral("grave")};
    spec.destroyedOnly = true;
    eventparams::checkParams(trigger, spec, QStringLiteral("Destroyed"),
                             {"ValidCard", "Execute", "TriggerZones", "OptionalDecider", "ValidCauser"});
    // ValidCauser$: whose spell or ability destroyed it. Only the two player words are read; the server records the
    // controller of a Destroy / DestroyAll effect (lethal damage has none, so it never matches a causer).
    if (trigger.has(QStringLiteral("ValidCauser"))) {
        const QString causer = trigger.param(QStringLiteral("ValidCauser")).trimmed();
        if (causer == QLatin1String("Player.Opponent")) {
            spec.causer = TriggerSpec::Causer::Opponent;
        } else if (causer == QLatin1String("Player.You") || causer == QLatin1String("You")) {
            spec.causer = TriggerSpec::Causer::You;
        } else {
            spec.unsupported.append(QStringLiteral("trigger-param:Destroyed.ValidCauser"));
        }
    }
    const QString valid = trigger.param(QStringLiteral("ValidCard")).trimmed();
    spec.selfOnly = valid == QLatin1String("Card.Self");
    spec.validCard =
        eventparams::cardSelector(valid.isEmpty() ? QStringLiteral("Card") : valid, spec, QStringLiteral("ValidCard"));
    spec.optional = trigger.param(QStringLiteral("OptionalDecider")).trimmed() == QLatin1String("You");
}

void registerDestroyedTrigger(TriggerModeRegistry &registry)
{
    TriggerMode mode;
    mode.name = QStringLiteral("Destroyed");
    mode.apis = {QStringLiteral("Destroyed")};
    mode.parse = parseDestroyed;
    mode.checksChain = true;
    // No event rule of its own: TriggerModeRegistry::ruleFor(Dies) is ChangesZone's, which judges ValidCard$ against
    // the card as it left. Adding another Dies rule here would be dead (the first wins).
    registry.add(mode);
}

/// `Card.phasedOutSelf` / `.phasedOutOther` (and the phased-in forms) say what the event already is: the subject is
/// the permanent that phased, so Self is "it is the watcher" (facts.isSource) and Other the opposite. They become the
/// ordinary selector words ValidSelector judges.
QString replacePhasedProps(QString valid)
{
    valid.replace(QLatin1String("phasedOutSelf"), QLatin1String("Self"));
    valid.replace(QLatin1String("phasedInSelf"), QLatin1String("Self"));
    valid.replace(QLatin1String("phasedOutOther"), QLatin1String("Other"));
    valid.replace(QLatin1String("phasedInOther"), QLatin1String("Other"));
    return valid;
}

/// Mode$ PhaseIn / PhaseOut: a permanent phased in or out. ValidCard$ judges it (its phased state is the event).
/// Mode$ PhaseOutAll: one or more permanents phased out; ValidCards$ judges each and the trigger is offered once.
void parsePhasingEvent(const ScriptAbility &trigger,
                       TriggerSpec &spec,
                       TriggerSpec::Event event,
                       const QString &mode,
                       bool all)
{
    spec.event = event;
    eventparams::checkParams(trigger, spec, mode,
                             {all ? QStringLiteral("ValidCards") : QStringLiteral("ValidCard"),
                              QStringLiteral("Execute"), QStringLiteral("TriggerZones"),
                              QStringLiteral("OptionalDecider")});
    const QString key = all ? QStringLiteral("ValidCards") : QStringLiteral("ValidCard");
    QString valid = trigger.param(key).trimmed();
    if (valid.isEmpty()) {
        valid = QStringLiteral("Card");
    }
    valid = replacePhasedProps(valid);
    spec.selfOnly = valid == QLatin1String("Card.Self");
    spec.validCard = ValidSelector::parse(valid);
    eventparams::appendSelectorReasons(spec.validCard, spec.unsupported);
    spec.optional = trigger.param(QStringLiteral("OptionalDecider")).trimmed() == QLatin1String("You");
}

bool phasingMatches(const TriggerSpec &spec, const TriggerContext &context)
{
    return spec.validCard.matches(context.facts) == Match::Yes;
}

bool phasingAllMatches(const TriggerSpec &spec, const TriggerContext &context)
{
    for (const CardFacts &facts : context.batch) {
        if (spec.validCard.matches(facts) == Match::Yes) {
            return true;
        }
    }
    return false;
}

void registerPhasingTriggers(TriggerModeRegistry &registry)
{
    TriggerMode phaseIn;
    phaseIn.name = QStringLiteral("PhaseIn");
    phaseIn.apis = {QStringLiteral("PhaseIn")};
    phaseIn.parse = [](const ScriptAbility &trigger, TriggerSpec &spec) {
        parsePhasingEvent(trigger, spec, TriggerSpec::Event::PhaseIn, QStringLiteral("PhaseIn"), false);
    };
    phaseIn.checksChain = true;
    TriggerEventRule inRule;
    inRule.event = TriggerSpec::Event::PhaseIn;
    inRule.matches = phasingMatches;
    inRule.subjectIsLive = true;
    inRule.defaultText = QStringLiteral("Whenever a permanent phases in.");
    phaseIn.events.append(inRule);
    registry.add(phaseIn);

    TriggerMode phaseOut;
    phaseOut.name = QStringLiteral("PhaseOut");
    phaseOut.apis = {QStringLiteral("PhaseOut")};
    phaseOut.parse = [](const ScriptAbility &trigger, TriggerSpec &spec) {
        parsePhasingEvent(trigger, spec, TriggerSpec::Event::PhaseOut, QStringLiteral("PhaseOut"), false);
    };
    phaseOut.checksChain = true;
    TriggerEventRule outRule;
    outRule.event = TriggerSpec::Event::PhaseOut;
    outRule.matches = phasingMatches;
    outRule.subjectIsLive = true;
    // A phased-out permanent no longer "exists" for the board scan, so its own triggers watch as a leaver would.
    outRule.watchesLeavers = true;
    outRule.defaultText = QStringLiteral("Whenever a permanent phases out.");
    phaseOut.events.append(outRule);
    registry.add(phaseOut);

    TriggerMode phaseOutAll;
    phaseOutAll.name = QStringLiteral("PhaseOutAll");
    phaseOutAll.apis = {QStringLiteral("PhaseOutAll")};
    phaseOutAll.parse = [](const ScriptAbility &trigger, TriggerSpec &spec) {
        parsePhasingEvent(trigger, spec, TriggerSpec::Event::PhaseOutAll, QStringLiteral("PhaseOutAll"), true);
    };
    phaseOutAll.checksChain = true;
    TriggerEventRule allRule;
    allRule.event = TriggerSpec::Event::PhaseOutAll;
    allRule.matches = phasingAllMatches;
    allRule.subjectIsBatch = true;
    // A permanent phasing out with the batch no longer exists for the board scan: it watches as a leaver (CR 603.10a).
    allRule.watchesLeavers = true;
    allRule.once = TriggerEventRule::Once::PerWatcher;
    allRule.defaultText = QStringLiteral("Whenever one or more permanents phase out.");
    phaseOutAll.events.append(allRule);
    registry.add(phaseOutAll);
}

/// The shared shape of a handler event about a card: ValidCard$ (or @p validKey) into validCard, the zones and the
/// optional decider read like every other mode.
void parseCardEvent(const ScriptAbility &trigger,
                    TriggerSpec &spec,
                    TriggerSpec::Event event,
                    const QString &mode,
                    const QString &validKey = QStringLiteral("ValidCard"))
{
    spec.event = event;
    eventparams::checkParams(
        trigger, spec, mode,
        {validKey, QStringLiteral("Execute"), QStringLiteral("TriggerZones"), QStringLiteral("OptionalDecider")});
    QString valid = trigger.param(validKey).trimmed();
    if (valid.isEmpty()) {
        valid = QStringLiteral("Card");
    }
    spec.selfOnly = valid == QLatin1String("Card.Self");
    spec.validCard = ValidSelector::parse(valid);
    eventparams::appendSelectorReasons(spec.validCard, spec.unsupported);
    spec.optional = trigger.param(QStringLiteral("OptionalDecider")).trimmed() == QLatin1String("You");
}

bool cardSubjectMatches(const TriggerSpec &spec, const TriggerContext &context)
{
    return spec.validCard.matches(context.facts) == Match::Yes;
}

void parseFight(const ScriptAbility &trigger, TriggerSpec &spec)
{
    parseCardEvent(trigger, spec, TriggerSpec::Event::Fight, QStringLiteral("Fight"));
}

void parseFightOnce(const ScriptAbility &trigger, TriggerSpec &spec)
{
    parseCardEvent(trigger, spec, TriggerSpec::Event::FightOnce, QStringLiteral("FightOnce"));
}

void parseConnives(const ScriptAbility &trigger, TriggerSpec &spec)
{
    parseCardEvent(trigger, spec, TriggerSpec::Event::Connives, QStringLiteral("Connives"));
}

void parseInvestigated(const ScriptAbility &trigger, TriggerSpec &spec)
{
    spec.event = TriggerSpec::Event::Investigated;
    parsePlayerSubject(trigger, spec, QStringLiteral("Investigated"));
}

void parseDiscover(const ScriptAbility &trigger, TriggerSpec &spec)
{
    spec.event = TriggerSpec::Event::Discover;
    parsePlayerSubject(trigger, spec, QStringLiteral("Discover"));
}

void parseManifestDread(const ScriptAbility &trigger, TriggerSpec &spec)
{
    spec.event = TriggerSpec::Event::ManifestDread;
    parsePlayerSubject(trigger, spec, QStringLiteral("ManifestDread"));
}

/// Mode$ SearchedLibrary: a player searched a library. ValidPlayer$ names who; SearchOwnLibrary$ True says the
/// searcher owns the library, which the event already assumes (it names the searcher). Any other value stays manual.
void parseSearchedLibrary(const ScriptAbility &trigger, TriggerSpec &spec)
{
    spec.event = TriggerSpec::Event::SearchedLibrary;
    parsePlayerSubject(trigger, spec, QStringLiteral("SearchedLibrary"), {QStringLiteral("SearchOwnLibrary")});
    if (trigger.has(QStringLiteral("SearchOwnLibrary")) &&
        trigger.param(QStringLiteral("SearchOwnLibrary")).trimmed() != QLatin1String("True")) {
        spec.unsupported.append(QStringLiteral("trigger-param:SearchedLibrary.SearchOwnLibrary"));
    }
}

/// Mode$ Countered: a spell or ability was countered. ValidCause$ judges the countering spell or ability (whose
/// controller it is), ValidSA$ the countered object and ValidCard$ the countered card.
void parseCountered(const ScriptAbility &trigger, TriggerSpec &spec)
{
    spec.event = TriggerSpec::Event::Countered;
    eventparams::checkParams(trigger, spec, QStringLiteral("Countered"),
                             {"ValidCard", "ValidSA", "ValidCause", "Execute", "TriggerZones", "OptionalDecider"});
    spec.optional = trigger.param(QStringLiteral("OptionalDecider")).trimmed() == QLatin1String("You");
    eventparams::readValidCause(trigger, spec, QStringLiteral("Countered"));
    const QString sa = trigger.param(QStringLiteral("ValidSA")).trimmed();
    if (!sa.isEmpty()) {
        // `Spell` and `Spell.<props>` are the card the spell is (as SpellCast reads them); a card type stands alone.
        QStringList cardParts;
        bool ok = true;
        for (const QString &raw : sa.split(QLatin1Char(','))) {
            const QString part = raw.trimmed();
            if (part == QLatin1String("Spell")) {
                cardParts.append(QStringLiteral("Card"));
            } else if (part.startsWith(QLatin1String("Spell.")) && part.size() > 6) {
                cardParts.append(QStringLiteral("Card") + part.mid(5));
            } else if (part.startsWith(QLatin1String("Instant")) || part.startsWith(QLatin1String("Sorcery"))) {
                cardParts.append(part);
            } else {
                ok = false;
            }
        }
        if (ok) {
            spec.hasSpellAbilityFilter = true;
            spec.spellAbilityFilter = SpellFilter::parse(cardParts.join(QLatin1Char(',')));
            for (const QString &reason : spec.spellAbilityFilter.unsupported) {
                spec.unsupported.append(QStringLiteral("trigger-valid:ValidSA.") + reason);
            }
        }
        if (!ok) {
            spec.unsupported.append(QStringLiteral("trigger-param:Countered.ValidSA"));
        }
    }
    const QString valid = trigger.param(QStringLiteral("ValidCard")).trimmed();
    spec.validCard = ValidSelector::parse(valid.isEmpty() ? QStringLiteral("Card") : valid);
    if (!spec.validCard.isSupported()) {
        eventparams::appendSelectorReasons(spec.validCard, spec.unsupported);
    }
}

bool counteredMatches(const TriggerSpec &spec, const TriggerContext &context)
{
    if (spec.validCauseSpellAbility) {
        if (!context.sourceKnown) {
            return false;
        }
        if (spec.validCausePlayer != TriggerSpec::PlayerFilter::Any &&
            (spec.validCausePlayer == TriggerSpec::PlayerFilter::You) != context.sourceIsController) {
            return false;
        }
    }
    if (spec.hasSpellAbilityFilter && spec.spellAbilityFilter.matches(context.spell) != Match::Yes) {
        return false;
    }
    return spec.validCard.matches(context.spell.card) == Match::Yes;
}

/// Fight, Investigated, Connives, Discover: the handler notes the event, the mode reads its parameters. A fight is
/// about each creature that fought (FightOnce: one offer per watcher).
void registerHandlerEventTriggers(TriggerModeRegistry &registry)
{
    auto addCardMode = [&registry](const QString &name, TriggerSpec::Event event,
                                   void (*parse)(const ScriptAbility &, TriggerSpec &), bool once) {
        TriggerMode mode;
        mode.name = name;
        mode.apis = {name};
        mode.parse = parse;
        mode.checksChain = true;
        TriggerEventRule rule;
        rule.event = event;
        rule.matches = cardSubjectMatches;
        rule.subjectIsLive = true;
        if (once) {
            rule.once = TriggerEventRule::Once::PerWatcher;
        }
        rule.defaultText = QStringLiteral("Whenever %1 happens.").arg(name);
        mode.events.append(rule);
        registry.add(mode);
    };
    addCardMode(QStringLiteral("Fight"), TriggerSpec::Event::Fight, parseFight, false);
    addCardMode(QStringLiteral("FightOnce"), TriggerSpec::Event::FightOnce, parseFightOnce, true);
    addCardMode(QStringLiteral("Connives"), TriggerSpec::Event::Connives, parseConnives, false);

    auto addPlayerMode = [&registry](const QString &name, TriggerSpec::Event event,
                                     void (*parse)(const ScriptAbility &, TriggerSpec &)) {
        TriggerMode mode;
        mode.name = name;
        mode.apis = {name};
        mode.parse = parse;
        mode.checksChain = true;
        TriggerEventRule rule;
        rule.event = event;
        rule.matches = playerSubjectMatches;
        rule.subjectIsPlayer = true;
        rule.defaultText = QStringLiteral("Whenever a player triggers %1.").arg(name);
        mode.events.append(rule);
        registry.add(mode);
    };
    addPlayerMode(QStringLiteral("Investigated"), TriggerSpec::Event::Investigated, parseInvestigated);
    addPlayerMode(QStringLiteral("Discover"), TriggerSpec::Event::Discover, parseDiscover);
    addPlayerMode(QStringLiteral("ManifestDread"), TriggerSpec::Event::ManifestDread, parseManifestDread);
    addPlayerMode(QStringLiteral("SearchedLibrary"), TriggerSpec::Event::SearchedLibrary, parseSearchedLibrary);

    TriggerMode countered;
    countered.name = QStringLiteral("Countered");
    countered.apis = {QStringLiteral("Countered")};
    countered.parse = parseCountered;
    countered.checksChain = true;
    TriggerEventRule counteredRule;
    counteredRule.event = TriggerSpec::Event::Countered;
    counteredRule.matches = counteredMatches;
    counteredRule.subjectIsSpell = true;
    counteredRule.defaultText = QStringLiteral("Whenever a spell or ability is countered.");
    countered.events.append(counteredRule);
    registry.add(countered);
}

} // namespace

TriggerModeRegistry::TriggerModeRegistry()
{
    // One line per mode; each mode's parsing and matching live in its own file under triggers/.
    registerChangesZoneTrigger(*this);
    registerPhaseTrigger(*this);
    registerAttacksTrigger(*this);
    registerAttackersDeclaredTrigger(*this);
    registerAttackerBlockedTrigger(*this);
    registerAttackerBlockedByCreatureTrigger(*this);
    registerAttackerUnblockedTrigger(*this);
    registerSpellCastTrigger(*this);
    registerDamageDoneTrigger(*this);
    registerAttachedTrigger(*this);
    registerUnattachedTrigger(*this);
    registerDrawnTrigger(*this);
    registerTapsTrigger(*this);
    registerUntapsTrigger(*this);
    registerLifeGainedTrigger(*this);
    registerLifeLostTrigger(*this);
    registerFinalChapterTrigger(*this);
    registerBecomesTargetTrigger(*this);
    registerChangesZoneAllTrigger(*this);
    registerDiscardedTrigger(*this);
    registerCycledTrigger(*this);
    registerAbilityCastTrigger(*this);
    registerBlocksTrigger(*this);
    registerSacrificedTrigger(*this);
    registerTapsForManaTrigger(*this);
    registerTurnFaceUpTrigger(*this);
    registerUnlockDoorTrigger(*this);
    registerCommitCrimeTrigger(*this);
    registerFullyUnlockTrigger(*this);
    registerBecomeMonstrousTrigger(*this);
    registerMutatesTrigger(*this);
    registerAlwaysTrigger(*this);
    registerLibraryLookTriggers(*this);
    registerLandPlayedTrigger(*this);
    registerCounterAddedOnceTrigger(*this);
    registerRingTemptsTrigger(*this);
    registerTransformedTrigger(*this);
    registerCounterAddedTrigger(*this);
    registerClashedTrigger(*this);
    registerPayCumulativeUpkeepTrigger(*this);
    registerRolledDieTrigger(*this);
    registerFlippedCoinTrigger(*this);
    registerExploitedTrigger(*this);
    registerTokenCreatedTriggers(*this);
    registerManaExpendTrigger(*this);
    registerDungeonCompletedTrigger(*this);
    registerCrewedTrigger(*this);
    registerBecomesCrewedTrigger(*this);
    registerKeywordActionTriggers(*this);
    registerExertedTrigger(*this);
    registerExploresTrigger(*this);
    registerChampionedTrigger(*this);
    registerProliferateTrigger(*this);
    registerSpellCopyTrigger(*this);
    registerBecomeMonarchTrigger(*this);
    registerAdaptTrigger(*this);
    registerBecomeRenownedTrigger(*this);
    registerLosesGameTrigger(*this);
    registerFacesDilemmaTrigger(*this);
    registerTurnBeginTrigger(*this);
    registerPayLifeTrigger(*this);
    registerForetellTrigger(*this);
    registerCollectEvidenceTrigger(*this);
    registerShuffledTrigger(*this);
    registerDamagePreventedTrigger(*this);
    registerChangesControllerTrigger(*this);
    registerDayTimeChangesTrigger(*this);
    registerVoteTrigger(*this);
    registerExiledTrigger(*this);
    registerDestroyedTrigger(*this);
    registerPhasingTriggers(*this);
    registerHandlerEventTriggers(*this);
}

TriggerModeRegistry &TriggerModeRegistry::instance()
{
    static TriggerModeRegistry registry;
    return registry;
}

void TriggerModeRegistry::add(TriggerMode mode)
{
    entries.append(std::move(mode));
}

const TriggerMode *TriggerModeRegistry::find(const QString &api) const
{
    for (const TriggerMode &mode : entries) {
        if (mode.apis.contains(api)) {
            return &mode;
        }
    }
    return nullptr;
}

const TriggerEventRule *TriggerModeRegistry::ruleFor(TriggerSpec::Event event) const
{
    for (const TriggerMode &mode : entries) {
        for (const TriggerEventRule &rule : mode.events) {
            if (rule.event == event) {
                return &rule;
            }
        }
    }
    return nullptr;
}

} // namespace rules
