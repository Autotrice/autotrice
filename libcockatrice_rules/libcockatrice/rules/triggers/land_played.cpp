// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// Mode$ LandPlayed: a land was played (CR 305.1: a land drop, not a land put onto the battlefield by an effect).
// ValidCard$ is judged against the land on the battlefield. Origin$ names the zone it was played from. ValidSA$ is read
// only as `SpellAbility.MayPlaySource` (CS7: the land was played through this permanent's own play permission, judged
// by the server like `Spell.MayPlaySource` on a SpellCast); any other ValidSA$ keeps the trigger manual.

#include "../gap_report.h"
#include "../trigger_mode.h"
#include "../trigger_spellcast.h"
#include "event_params.h"

namespace rules
{

namespace
{

void parseLandPlayed(const ScriptAbility &trigger, TriggerSpec &spec)
{
    spec.event = TriggerSpec::Event::LandPlayed;
    eventparams::checkParams(trigger, spec, QStringLiteral("LandPlayed"),
                             {"ValidCard", "Origin", "Execute", "TriggerZones", "OptionalDecider", "ValidSA",
                              "ValidActivatingPlayer", "NotFirstLand"});
    // NotFirstLand$ True: the Nth land play of the turn must be N >= 2 (the server counts the plays).
    if (trigger.has(QStringLiteral("NotFirstLand"))) {
        if (trigger.param(QStringLiteral("NotFirstLand")).trimmed() == QLatin1String("True")) {
            spec.notFirstLand = true;
        } else {
            spec.unsupported.append(QStringLiteral("trigger-param:LandPlayed.NotFirstLand"));
        }
    }
    if (trigger.has(QStringLiteral("ValidSA"))) {
        if (trigger.param(QStringLiteral("ValidSA")).trimmed() == QLatin1String("SpellAbility.MayPlaySource")) {
            spec.spellFilter = SpellFilter::parse(QStringLiteral("Card.MayPlaySource"));
        } else {
            spec.unsupported.append(QStringLiteral("trigger-param:LandPlayed.ValidSA"));
        }
    }
    // ValidActivatingPlayer$: who played the land, which is the player who controls it once it is on the battlefield.
    if (!eventparams::playerFilter(trigger.param(QStringLiteral("ValidActivatingPlayer")), spec.activator)) {
        spec.unsupported.append(QStringLiteral("trigger-param:LandPlayed.ValidActivatingPlayer"));
    }
    const QString valid = trigger.param(QStringLiteral("ValidCard")).trimmed();
    spec.selfOnly = valid == QLatin1String("Card.Self");
    spec.validCard =
        eventparams::cardSelector(valid.isEmpty() ? QStringLiteral("Card") : valid, spec, QStringLiteral("ValidCard"));
    eventparams::parseZones(trigger.param(QStringLiteral("Origin")), QStringLiteral("Origin"), spec.originZones, spec);
}

bool landPlayedMatches(const TriggerSpec &spec, const TriggerContext &context)
{
    if (spec.activator != TriggerSpec::PlayerFilter::Any &&
        (spec.activator == TriggerSpec::PlayerFilter::You) != context.facts.youControl) {
        return false;
    }
    if (spec.notFirstLand && context.drawNumber < 2) {
        return false;
    }
    if (!spec.originZones.isEmpty() && !spec.originZones.contains(context.originZone)) {
        return false;
    }
    if (spec.spellFilter.usesSource()) {
        if (!context.spell.sourceKnown) {
            reportGap(QStringLiteral("trigger:spell-source-unknown"), QStringLiteral("MayPlaySource"));
            return false;
        }
        if (!context.spell.throughSource) {
            return false;
        }
    }
    return spec.validCard.matches(context.facts) == Match::Yes;
}

} // namespace

void registerLandPlayedTrigger(TriggerModeRegistry &registry)
{
    TriggerMode mode;
    mode.name = QStringLiteral("LandPlayed");
    mode.apis = {QStringLiteral("LandPlayed")};
    mode.parse = parseLandPlayed;
    mode.checksChain = true;
    TriggerEventRule rule;
    rule.event = TriggerSpec::Event::LandPlayed;
    rule.matches = landPlayedMatches;
    rule.subjectIsLive = true;
    rule.defaultText = QStringLiteral("When a land is played.");
    mode.events.append(rule);
    registry.add(mode);
}

} // namespace rules
