// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// Mode$ TapsForMana: a permanent was tapped for mana through the server's mana path. ValidCard$ is judged against the
// tapped permanent, Activator$ (You, Opponent) against whoever tapped it (its controller), and Produced$ against the
// mana letters the tap added.
// Mode$ ManaAdded: a player added mana through a permanent's mana ability. It is the same event, with Forge's other
// names for the parts: ValidSource$ judges the permanent, Player$ who added the mana, ValidSA$ whether the ability is a
// mana ability or a non-mana one whose Mana effect resolved (CR 605.1a), and Produced$ the mana.
//
// A trigger with `Static$ True` is a triggered mana ability (rule 605.1b): it adds its mana at once, never on a stack.
// The server does that in the mana path (manaBonuses, MANA-S7), so such a trigger is never offered here; it counts as
// supported only when manaBonuses can read it (see checkTrigger). Any other effect goes on the stack as an offer.

#include "../trigger_mode.h"
#include "event_params.h"

#include <QHash>

namespace rules
{

namespace
{

void parseTapsForMana(const ScriptAbility &trigger, TriggerSpec &spec)
{
    spec.event = TriggerSpec::Event::TapsForMana;
    eventparams::checkParams(trigger, spec, trigger.api,
                             {"ValidCard", "Activator", "Produced", "Static", "Execute", "TriggerZones",
                              "OptionalDecider", "ValidSource", "Player", "ValidSA"});
    // OptionalDecider$: checkParams names any word but You; the shared reader takes the players a tap's event
    // names (the tapped permanent's controller ...) and any other word keeps the reason.
    if (!eventparams::readOptionalDecider(trigger, spec)) {
        spec.unsupported.append(QStringLiteral("trigger-param:") + spec.mode + QStringLiteral(".OptionalDecider"));
    }
    // Player$ (ManaAdded) and Activator$ (TapsForMana) both name who got the mana.
    const QString who = trigger.has(QStringLiteral("Player")) ? trigger.param(QStringLiteral("Player"))
                                                              : trigger.param(QStringLiteral("Activator"));
    if (!eventparams::playerFilter(who, spec.player, &spec.playerActive)) {
        spec.unsupported.append(
            QStringLiteral("trigger-param:") + spec.mode +
            (trigger.has(QStringLiteral("Player")) ? QStringLiteral(".Player") : QStringLiteral(".Activator")));
    }
    const QString produced = trigger.param(QStringLiteral("Produced")).trimmed();
    static const QString letters = QStringLiteral("WUBRGC");
    bool ok = true;
    for (const QChar c : produced) {
        ok = ok && letters.contains(c);
    }
    if (produced == QLatin1String("Chosen") || produced == QLatin1String("ChosenColor")) {
        // The colour the trigger's source chose, matched against what the tap added.
        spec.producedChosen = true;
    } else if (!ok) {
        spec.unsupported.append(QStringLiteral("trigger-param:") + spec.mode + QStringLiteral(".Produced"));
    } else {
        spec.produced = produced;
    }
    // ValidSA$: the server notes this event for a mana ability (the tap path) and for a Mana effect a non-mana ability
    // resolves (marked with kNonManaMarker in `produced`), so both shapes are answered.
    if (trigger.has(QStringLiteral("ValidSA"))) {
        const QString sa = trigger.param(QStringLiteral("ValidSA")).trimmed();
        if (sa == QLatin1String("SpellAbility.ManaAbility")) {
            spec.manaAbilityFilter = 1;
        } else if (sa == QLatin1String("SpellAbility.!ManaAbility") && trigger.api == QLatin1String("ManaAdded")) {
            spec.manaAbilityFilter = -1;
        } else {
            spec.unsupported.append(QStringLiteral("trigger-param:") + spec.mode + QStringLiteral(".ValidSA"));
        }
    }
    const QString valid = trigger.has(QStringLiteral("ValidSource")) ? trigger.param(QStringLiteral("ValidSource"))
                                                                     : trigger.param(QStringLiteral("ValidCard"));
    spec.selfOnly = valid.trimmed() == QLatin1String("Card.Self");
    spec.validCard = eventparams::cardSelector(valid.trimmed().isEmpty() ? QStringLiteral("Card") : valid, spec,
                                               QStringLiteral("ValidCard"));
    if (trigger.param(QStringLiteral("Static")).trimmed() == QLatin1String("True")) {
        spec.staticMana = true;
    }
}

bool tapsForManaMatches(const TriggerSpec &spec, const TriggerContext &context)
{
    if (spec.staticMana) {
        return false; // added by the mana path, not offered
    }
    // The server marks mana a non-mana ability added with a trailing '*' on the letters (see noteTappedForMana).
    const bool nonMana = context.produced.endsWith(QLatin1Char('*'));
    if (nonMana ? (spec.manaAbilityFilter == 1 || spec.mode == QLatin1String("TapsForMana"))
                : spec.manaAbilityFilter == -1) {
        return false;
    }
    // The tapper is the permanent's controller: Activator$ / Player$ You or Opponent is read from that.
    if (spec.player != TriggerSpec::PlayerFilter::Any &&
        (spec.player == TriggerSpec::PlayerFilter::You) != context.facts.youControl) {
        return false;
    }
    // `Player.Active` / `Player.!Active`: the tapper is, or is not, the turn player. Unknown never matches.
    if (spec.playerActive != 0 && (!context.sourceTurnKnown || (spec.playerActive > 0) != context.sourceIsTurnPlayer)) {
        return false;
    }
    for (const QChar c : spec.produced) {
        if (!context.produced.contains(c)) {
            return false;
        }
    }
    if (spec.producedChosen) {
        static const QHash<QString, QChar> letters = {
            {"White", 'W'}, {"Blue", 'U'}, {"Black", 'B'}, {"Red", 'R'}, {"Green", 'G'}};
        const QChar chosen = letters.value(context.sourceChosenColor, QChar());
        if (!context.sourceChosenKnown || chosen.isNull() || !context.produced.contains(chosen)) {
            return false;
        }
    }
    return spec.validCard.matches(context.facts) == Match::Yes;
}

} // namespace

void registerTapsForManaTrigger(TriggerModeRegistry &registry)
{
    TriggerMode mode;
    mode.name = QStringLiteral("TapsForMana");
    mode.apis = {QStringLiteral("TapsForMana"), QStringLiteral("ManaAdded")};
    mode.parse = parseTapsForMana;
    mode.checksChain = true;
    TriggerEventRule rule;
    rule.event = TriggerSpec::Event::TapsForMana;
    rule.matches = tapsForManaMatches;
    rule.subjectIsLive = true;
    rule.defaultText = QStringLiteral("Whenever a permanent is tapped for mana.");
    mode.events.append(rule);
    registry.add(mode);
}

} // namespace rules
