// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// Mode$ ChangesZone: a card entering the battlefield (Entered), leaving the battlefield (Dies: to a zone in
// spec.destinationZones, or to any zone when empty), or moving between any other zones the server tracks (ZoneChanged).

#include "../rules_primitives.h"
#include "../script_support.h"
#include "../trigger_mode.h"
#include "event_params.h"

#include <QHash>
#include <QRegularExpression>
#include <QSet>

namespace rules
{

namespace
{

/// Forge zone name to the server's zone name; empty for one a leaving card can't be judged against.
QString leaveZone(const QString &forge)
{
    return forgeZoneToServerZoneIn(forge, {"Graveyard", "Hand", "Library", "Exile", "Command"});
}

/// Removes `DamagedBy` from a one-alternative selector (`Creature.DamagedBy`, `Creature.DamagedBy+Other`); any other
/// shape is returned unchanged, so ValidSelector refuses it.
/// `Phase$` as Cockatrice phase numbers: a comma list of steps, each a name or an `A->B` range (first to last, in turn
/// order). False when a name is unknown or a range runs backwards; @p out is then unspecified. Forge writes the
/// steps "Declare Attackers", "Declare Blockers", "Combat Damage" and "End of Turn" with spaces.
bool parseEventPhases(const QString &text, QList<int> &out)
{
    static const QHash<QString, int> numbers = {{"Untap", 0},
                                                {"Upkeep", 1},
                                                {"Draw", 2},
                                                {"Main1", 3},
                                                {"BeginCombat", 4},
                                                {"Declare Attackers", 5},
                                                {"Declare Blockers", 6},
                                                {"First Strike Damage", 7},
                                                {"Combat Damage", 7},
                                                {"EndCombat", 8},
                                                {"Main2", 9},
                                                {"End of Turn", 10},
                                                {"End Of Turn", 10}};
    const auto number = [&](const QString &name, int &value) {
        const auto found = numbers.constFind(name.trimmed());
        if (found == numbers.constEnd()) {
            return false;
        }
        value = *found;
        return true;
    };
    out.clear();
    for (const QString &part : text.split(QLatin1Char(','))) {
        const QStringList ends = part.split(QStringLiteral("->"));
        int first = 0;
        int last = 0;
        if (ends.size() > 2 || !number(ends.first(), first) || !number(ends.last(), last) || last < first) {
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

void parseChangesZone(const ScriptAbility &trigger, TriggerSpec &spec)
{
    static const QSet<QString> known = {
        "Destination",  "ValidCard",         "Origin",     "Execute",      "OptionalDecider",      "TriggerZones",
        "Static",       "TriggerController", "Phase",      "ManaSpent",    "ExcludedDestinations", "NotThisAbility",
        "ManaNotSpent", "ExcludedOrigins",   "ValidCards", "SpellResolved"};
    for (const auto &param : trigger.params) {
        const QString &key = param.first;
        if (isIgnoredParam(key) || key == QLatin1String("Secondary") || key == QLatin1String("CheckDefinedPlayer")) {
            continue;
        }
        if (!known.contains(key)) {
            spec.unsupported.append(QStringLiteral("trigger-param:ChangesZone.") + key);
        }
    }
    eventparams::readDesignation(trigger, spec);
    // Phase$: the card moves only while the game is in one of those phases; the server compares the current phase
    // when it makes the offer (server_trigger_offers.cpp). A name it can't place keeps the trigger manual.
    if (trigger.has(QStringLiteral("Phase")) &&
        !parseEventPhases(trigger.param(QStringLiteral("Phase")), spec.eventPhases)) {
        spec.eventPhases.clear();
        spec.unsupported.append(QStringLiteral("trigger-param:ChangesZone.Phase"));
    }
    if (trigger.has(QStringLiteral("ManaSpent"))) {
        const int color = wubrgLetters().indexOf(trigger.param(QStringLiteral("ManaSpent")).trimmed());
        if (color < 0 || trigger.param(QStringLiteral("ManaSpent")).trimmed().size() != 1) {
            spec.unsupported.append(QStringLiteral("trigger-param:ChangesZone.ManaSpent"));
        } else {
            spec.movedManaSpentColor = color;
        }
    }
    // ManaNotSpent$ <colour>: the inverse (Court Hussar, Plaxmanta: "sacrifice it unless W was spent"). The colour
    // the card was cast with is read off the permanent as it enters, like ManaSpent$.
    if (trigger.has(QStringLiteral("ManaNotSpent"))) {
        const QString text = trigger.param(QStringLiteral("ManaNotSpent")).trimmed();
        const int color = wubrgLetters().indexOf(text);
        if (color < 0 || text.size() != 1) {
            spec.unsupported.append(QStringLiteral("trigger-param:ChangesZone.ManaNotSpent"));
        } else {
            spec.movedManaNotSpentColor = color;
        }
    }
    const QString destination = trigger.param(QStringLiteral("Destination")).trimmed();
    const QString origin = trigger.param(QStringLiteral("Origin"), QStringLiteral("Any")).trimmed();
    // ExcludedDestinations$: zones the card must not move to for this trigger. It also stands in for a missing
    // Destination$ (the card may go anywhere else), which is how a "moved anywhere but ..." line is written.
    if (trigger.has(QStringLiteral("ExcludedDestinations"))) {
        const QString excluded = trigger.param(QStringLiteral("ExcludedDestinations")).trimmed();
        if (excluded.isEmpty() || excluded.contains(QLatin1String("Any"))) {
            spec.unsupported.append(QStringLiteral("trigger-zone:ExcludedDestinations.") + excluded);
        } else {
            eventparams::parseZones(excluded, QStringLiteral("ExcludedDestinations"), spec.excludedDestinations, spec);
        }
    }
    // ExcludedOrigins$: the mirror of ExcludedDestinations$, "from anywhere other than ..." (a missing Origin$ is Any).
    if (trigger.has(QStringLiteral("ExcludedOrigins"))) {
        const QString excluded = trigger.param(QStringLiteral("ExcludedOrigins")).trimmed();
        if (excluded.isEmpty()) {
            spec.unsupported.append(QStringLiteral("trigger-param:ChangesZone.ExcludedOrigins"));
        } else {
            eventparams::parseZones(excluded, QStringLiteral("ExcludedOrigins"), spec.excludedOrigins, spec);
        }
    }
    if (destination == QLatin1String("Battlefield") && origin == QLatin1String("Any")) {
        spec.event = TriggerSpec::Event::Entered;
    } else if (origin == QLatin1String("Battlefield") &&
               (destination == QLatin1String("Any") || destination.isEmpty())) {
        spec.event = TriggerSpec::Event::Dies; // leaves the battlefield for any zone: no zone list
    } else if (origin == QLatin1String("Battlefield")) {
        spec.event = TriggerSpec::Event::Dies;
        const QStringList rawZones = destination.split(QLatin1Char(','), Qt::SkipEmptyParts);
        bool otherZone = false;
        for (const QString &raw : rawZones) {
            otherZone = otherZone || raw.trimmed() != QLatin1String("Ante");
        }
        for (const QString &raw : rawZones) {
            // No card is ever in or moves to the ante zone, so a raw Ante among other zones can never match.
            if (otherZone && raw.trimmed() == QLatin1String("Ante")) {
                continue;
            }
            const QString zone = leaveZone(raw.trimmed());
            if (zone.isEmpty()) {
                spec.unsupported.append(QStringLiteral("trigger-zone:Destination.") + raw.trimmed());
            } else if (!spec.destinationZones.contains(zone)) {
                spec.destinationZones.append(zone);
            }
        }
    } else if (origin == QLatin1String("Any") && (destination.isEmpty() || destination == QLatin1String("Any"))) {
        if (trigger.has(QStringLiteral("ExcludedDestinations"))) {
            spec.event = TriggerSpec::Event::ZoneChanged; // anywhere but the excluded zones
        } else {
            spec.unsupported.append(QStringLiteral("trigger-zone:Destination.") +
                                    (destination.isEmpty() ? QStringLiteral("(none)") : destination));
        }
    } else {
        spec.event = TriggerSpec::Event::ZoneChanged;
        eventparams::parseZones(origin, QStringLiteral("Origin"), spec.originZones, spec);
        eventparams::parseZones(destination, QStringLiteral("Destination"), spec.destinationZones, spec);
    }
    // `ValidCards$` is a script typo of `ValidCard$` (Mangled Soulrager's boon); Forge's mode reads only ValidCard, so
    // the typo'd line never filters there, but the card's text is the ValidCard selector: read it as that.
    const QString validKey =
        trigger.has(QStringLiteral("ValidCard")) ? QStringLiteral("ValidCard") : QStringLiteral("ValidCards");
    const QString valid = TriggerSelfState::strip(trigger.param(validKey).trimmed(), spec.selfState);
    // The mana spent is read off the permanent as it enters; a leaver no longer carries it.
    if (spec.movedManaSpentColor >= 0 && spec.event != TriggerSpec::Event::Entered) {
        spec.unsupported.append(QStringLiteral("trigger-param:ChangesZone.ManaSpent"));
    }
    if (spec.movedManaNotSpentColor >= 0 && spec.event != TriggerSpec::Event::Entered) {
        spec.unsupported.append(QStringLiteral("trigger-param:ChangesZone.ManaNotSpent"));
    }
    if (trigger.has(QStringLiteral("Static"))) {
        if (trigger.param(QStringLiteral("Static")).trimmed() == QLatin1String("True")) {
            spec.staticCleanup = true;
        } else {
            spec.unsupported.append(QStringLiteral("trigger-param:ChangesZone.Static"));
        }
    }
    // NotThisAbility$ True: the card did not change zone because of this trigger's own ability (Kodama of the East
    // Tree). The offer loop drops the event when the resolve that produced it is this watcher's own trigger.
    if (trigger.has(QStringLiteral("NotThisAbility"))) {
        if (trigger.param(QStringLiteral("NotThisAbility")).trimmed() == QLatin1String("True")) {
            spec.notThisAbility = true;
        } else {
            spec.unsupported.append(QStringLiteral("trigger-param:ChangesZone.NotThisAbility"));
        }
    }
    // SpellResolved$ True: only a spell that finished resolving and left the stack, not one countered or fizzled
    // (CR 702.99a: only a resolved Cipher spell is encoded).
    if (trigger.has(QStringLiteral("SpellResolved"))) {
        if (trigger.param(QStringLiteral("SpellResolved")).trimmed() == QLatin1String("True") &&
            spec.event == TriggerSpec::Event::ZoneChanged) {
            spec.requiresResolvedSpell = true;
        } else {
            spec.unsupported.append(QStringLiteral("trigger-param:ChangesZone.SpellResolved"));
        }
    }
    spec.selfOnly = valid == QLatin1String("Card.Self");
    // A card that changes zone is judged with the combat-reference forms the facts can answer
    // (blocked this turn, ...); a form no server fact fills yet (goaded, enlisted, had to attack) keeps its reason
    // through appendSelectorReasons, which adds nothing for any other readable selector.
    // `Creature.powerGTX` with `SVar:X:Count$CardPower` compares the moved card with the watcher's own
    // power or toughness. X is read here; checkTrigger accepts it only when the face SVar names a host stat, and the
    // server binds it to the watcher's stat when it judges the event (server_trigger_offers.cpp).
    spec.validCard = ValidSelector::parse(valid, {.allowX = true, .allowY = true, .allowCombatRefs = true});
    // EquippedBy / EnchantedBy / AttachedBy: the watcher is attached to the card that moved (CardFacts::attachedBy).
    // IsGoaded: a leaver's facts (Dies event) are captured before it moves, while it is still on the battlefield, so
    // they carry the goad fill (buffs and statics): its last-known goad state (CR 701.15). Other origins have no fill.
    eventparams::appendSelectorReasons(spec.validCard, spec.unsupported, spec.event == TriggerSpec::Event::Dies);
    // Watchers sit on the battlefield, in a graveyard or in the command zone (TriggerSpec::watchZones).
    const QString zones = trigger.param(QStringLiteral("TriggerZones")).trimmed();
    if (!eventparams::watchZonesSupported(zones)) {
        spec.unsupported.append(QStringLiteral("trigger-zone:TriggerZones.") + zones);
    }
    // Every comma-separated alternative must be YouCtrl-constrained, or an opponent's card could match another one.
    bool youCtrlOnly = !valid.isEmpty();
    for (const QString &alt : valid.split(QLatin1Char(','))) {
        static const QRegularExpression selectorSep(QStringLiteral("[.+]"));
        const QStringList tokens = alt.trimmed().split(selectorSep);
        youCtrlOnly = youCtrlOnly && tokens.contains(QStringLiteral("YouCtrl"));
    }
    // OptionalDecider$ / TriggerController$: the shared readers take You and TriggeredCardController (the controller
    // of the card that moved), any other word keeps its reason. The engine has no "may" prompt for a trigger, so the
    // decider is recorded only; a TriggerController$ naming the moved card's controller moves the offer onto that
    // player's stack (server_trigger_offers.cpp), since the trigger belongs to them.
    // OptionalDecider$ TriggeredCardController: that player is the watcher's controller only when the moved card is
    // the watcher itself or one it controls (Card.Self, every alternative YouCtrl). Any other ValidCard$ keeps the
    // reason until the offer (or its accept/decline) can go to the moved card's controller.
    const QString deciderWord = trigger.param(QStringLiteral("OptionalDecider")).trimmed();
    const bool cardDeciderAccepted =
        deciderWord != QLatin1String("TriggeredCardController") || spec.selfOnly || youCtrlOnly;
    if (!cardDeciderAccepted) {
        spec.unsupported.append(QStringLiteral("trigger-param:ChangesZone.OptionalDecider"));
    } else if (!eventparams::readOptionalDecider(trigger, spec)) {
        spec.unsupported.append(QStringLiteral("trigger-param:ChangesZone.OptionalDecider"));
    }
    if (!eventparams::readTriggerController(trigger, spec)) {
        spec.unsupported.append(QStringLiteral("trigger-param:ChangesZone.TriggerController"));
    }
    // A `Static$ True` line runs in the causing command, so a trigger it belongs to the moved card's controller has
    // its run queued for that player (spec.triggerControllerIsCard). Only when the moved card is not provably the
    // watcher's controller's: a gate on such a line is judged as the wrong "you" (staticLineRuns).
    if (spec.staticCleanup && spec.triggerController == TriggerSpec::TriggerPlayer::TriggeredCardController) {
        spec.triggerControllerIsCard = !(spec.selfOnly || youCtrlOnly);
    }
}

/// Only a clear yes offers; an unknown type or a selector the facts can't answer does not.
bool movedCardMatches(const TriggerSpec &spec, const TriggerContext &context)
{
    if (spec.staticCleanup || (spec.destroyedOnly && !context.destroyed)) {
        return false;
    }
    if (spec.causer != TriggerSpec::Causer::Any &&
        (!context.causerKnown || context.causerIsYou != (spec.causer == TriggerSpec::Causer::You))) {
        return false;
    }
    if (spec.excludedDestinations.contains(context.destinationZone) ||
        spec.excludedOrigins.contains(context.originZone)) {
        return false;
    }
    if (!spec.destinationZones.isEmpty() && !context.destinationZone.isEmpty() &&
        !spec.destinationZones.contains(context.destinationZone)) {
        return false;
    }
    if (spec.movedManaSpentColor >= 0 && (context.facts.coldData().manaSpent.size() <= spec.movedManaSpentColor ||
                                          context.facts.coldData().manaSpent.at(spec.movedManaSpentColor) <= 0)) {
        return false; // no record of mana spent (not cast by the server) or none of that colour
    }
    // ManaNotSpent$: the opposite. Neither an uncast permanent nor one cast with other colours fails it.
    if (spec.movedManaNotSpentColor >= 0 && context.facts.coldData().manaSpent.size() > spec.movedManaNotSpentColor &&
        context.facts.coldData().manaSpent.at(spec.movedManaNotSpentColor) > 0) {
        return false; // that colour was spent
    }
    return spec.validCard.matches(context.facts) == Match::Yes && spec.selfState.matches(context.facts);
}

bool zoneChangedMatches(const TriggerSpec &spec, const TriggerContext &context)
{
    if (spec.staticCleanup || (spec.requiresResolvedSpell && !context.spellResolved)) {
        return false;
    }
    if (spec.excludedDestinations.contains(context.destinationZone) ||
        spec.excludedOrigins.contains(context.originZone) ||
        (!spec.originZones.isEmpty() && !spec.originZones.contains(context.originZone)) ||
        (!spec.destinationZones.isEmpty() && !spec.destinationZones.contains(context.destinationZone))) {
        return false;
    }
    // ValidPlayer$ (Milled): the player the card came from, judged as its controller in the zone it went to.
    if (spec.player != TriggerSpec::PlayerFilter::Any &&
        (spec.player == TriggerSpec::PlayerFilter::You) != context.facts.youControl) {
        return false;
    }
    // PlayerTurn$ / OpponentTurn$ (Milled): whose turn it is.
    if ((spec.turn == TriggerSpec::TurnFilter::YourTurn && !context.controllerIsTurnPlayer) ||
        (spec.turn == TriggerSpec::TurnFilter::OpponentTurn && context.controllerIsTurnPlayer)) {
        return false;
    }
    return spec.validCard.matches(context.facts) == Match::Yes && spec.selfState.matches(context.facts);
}

} // namespace

void registerChangesZoneTrigger(TriggerModeRegistry &registry)
{
    TriggerMode mode;
    mode.name = QStringLiteral("ChangesZone");
    mode.apis = {QStringLiteral("ChangesZone")};
    mode.parse = parseChangesZone;
    mode.checksChain = true;

    TriggerEventRule entered;
    entered.event = TriggerSpec::Event::Entered;
    entered.matches = movedCardMatches;
    entered.subjectIsLive = true;
    entered.defaultText = QStringLiteral("When a permanent enters.");
    mode.events.append(entered);

    TriggerEventRule dies;
    dies.event = TriggerSpec::Event::Dies;
    dies.matches = movedCardMatches;
    dies.watchesLeavers = true;
    dies.defaultText = QStringLiteral("When a permanent dies.");
    mode.events.append(dies);

    TriggerEventRule zoneChanged;
    zoneChanged.event = TriggerSpec::Event::ZoneChanged;
    zoneChanged.matches = zoneChangedMatches;
    zoneChanged.watchesLeavers = true;
    zoneChanged.defaultText = QStringLiteral("When a card changes zones.");
    mode.events.append(zoneChanged);

    registry.add(mode);
}

} // namespace rules
