// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// Mode$ DamageDone / DamageDoneOnce / DamageDealtOnce (damage_done.h): offered by the server for combat damage and the
// Damage effect (TRIG-S7b). Shapes DamageDoneSpec does not parse stay manual with their reasons.

#include "damage_done.h"

#include "../player_spec.h"
#include "../script_support.h"
#include "../trigger_mode.h"
#include "event_params.h"

#include <QRegularExpression>
#include <QSet>

namespace rules
{

bool DamageParty::acceptsPlayer(bool controlledByYou, bool isDefendingPlayer, bool attackedYouLastTurn) const
{
    if (any) {
        return true;
    }
    if (attackedYouTheirLastTurn) {
        return attackedYouLastTurn && (!attackedYouTheirLastTurnOpponent || !controlledByYou);
    }
    if (triggeredDefendingPlayer && isDefendingPlayer) {
        return true;
    }
    return anyPlayer || (you && controlledByYou) || (opponent && !controlledByYou);
}

bool DamageDoneSpec::amountMatches(int amount, const CardFacts *damagedTarget) const
{
    const QString &op = amountCompare;
    if (op.isEmpty()) {
        return true;
    }
    int operand = amountOperand;
    if (amountTargetToughness) {
        // EQTargetToughness: an unreadable toughness (`*/*`, a player) is never a clear yes.
        if (!damagedTarget || !damagedTarget->powerKnown) {
            return false;
        }
        operand = damagedTarget->toughness;
    }
    if (op == QLatin1String("EQ") || op == QLatin1String("NE")) {
        return (amount == operand) == (op == QLatin1String("EQ"));
    }
    if (op == QLatin1String("GE") || op == QLatin1String("LT")) {
        return (amount >= operand) == (op == QLatin1String("GE"));
    }
    return (amount > operand) == (op == QLatin1String("GT"));
}

namespace
{

/// T6-PLAYER-BASE: the shared player reader reads a player term, also when it is written with the every-player base
/// (`Player.TriggeredDefendingPlayer` is the bare property).
PlayerSpec playerForm(const QString &term)
{
    PlayerSpec who = PlayerSpec::parse(term);
    if (who.kind == PlayerSpec::Kind::Unsupported && term.startsWith(QLatin1String("Player."))) {
        who = PlayerSpec::parse(term.mid(7));
    }
    return who;
}

/// The alternatives of @p text that can't be read (empty when every one can). A player form is read by the shared
/// player reader; the ones the damage trigger can judge are kept, the rest are returned so the caller names the
/// parameter that sent them. @p allowAttackedYou: `Player.attackedYouTheirLastTurn` is only meaningful on the damaged
/// player, not on the damage source.
QStringList parseParty(const QString &text, DamageParty &out, bool allowAttackedYou)
{
    out = DamageParty();
    if (text.trimmed().isEmpty()) {
        return {};
    }
    out.any = false;
    QStringList cardTerms;
    QStringList unreadable;
    for (const QString &raw : text.split(QLatin1Char(','))) {
        const QString term = raw.trimmed();
        if (term == QLatin1String("Player")) {
            out.anyPlayer = true;
        } else if (term == QLatin1String("You")) {
            out.you = true;
        } else if (term == QLatin1String("Opponent") || term == QLatin1String("Player.Opponent") ||
                   term == QLatin1String("Player.Other")) {
            out.opponent = true;
        } else if (term == QLatin1String("Player.attackedYouTheirLastTurn") ||
                   term == QLatin1String("Opponent.attackedYouTheirLastTurn")) {
            if (!allowAttackedYou) {
                unreadable.append(term);
            } else {
                out.attackedYouTheirLastTurn = true;
                out.attackedYouTheirLastTurnOpponent = term.startsWith(QLatin1String("Opponent."));
            }
        } else if (term.startsWith(QLatin1String("Player")) || term.startsWith(QLatin1String("You.")) ||
                   term.startsWith(QLatin1String("Opponent."))) {
            // A player with a property (EnchantedBy, TriggeredDefendingPlayer, ...). The defending player is the
            // one a damage trigger can judge; another property stays manual.
            if (playerForm(term).kind == PlayerSpec::Kind::TriggeredDefendingPlayer) {
                out.triggeredDefendingPlayer = true;
            } else {
                unreadable.append(term);
            }
        } else if (term == QLatin1String("Emblem") || term.startsWith(QLatin1String("Emblem."))) {
            continue; // emblems are not modelled, so this alternative matches nothing
        } else if (!term.isEmpty()) {
            cardTerms.append(term);
        }
    }
    if (!cardTerms.isEmpty()) {
        out.cards = true;
        const QString joined = cardTerms.join(QLatin1Char(','));
        out.selfOnly = joined == QLatin1String("Card.Self");
        // A damage source may be a spell on the stack (`Spell.Instant+YouCtrl`): the Spell base reads the stack flag
        // the facts carry, and matches nothing off the stack. COMBAT-REFS: the source is also a card in play, so
        // its combat-reference forms (goaded, had-to-attack, blocking, ...) are read; an unanswerable one is Unknown.
        out.card = ValidSelector::parse(joined, false, false, true, false, true);
        unreadable.append(out.card.unsupported);
    }
    return unreadable;
}

} // namespace

DamageDoneSpec DamageDoneSpec::parse(const ScriptAbility &trigger)
{
    DamageDoneSpec spec;
    spec.once = trigger.api == QLatin1String("DamageDoneOnce");
    spec.dealtOnce = trigger.api == QLatin1String("DamageDealtOnce");
    spec.all = trigger.api == QLatin1String("DamageAll");
    const QString prefix = QStringLiteral("trigger-param:") + trigger.api + QLatin1Char('.');

    static const QSet<QString> known = {"Execute",      "OptionalDecider",   "TriggerZones", "ValidSource",
                                        "ValidTarget",  "CombatDamage",      "PlayerTurn",   "OpponentTurn",
                                        "DamageAmount", "TriggerController", "ActiveZones"};
    for (const auto &param : trigger.params) {
        const QString &key = param.first;
        if (isIgnoredParam(key) || key == QLatin1String("Secondary") || key == QLatin1String("Mode") ||
            known.contains(key)) {
            continue;
        }
        spec.unsupported.append(prefix + key);
    }

    const QString source = trigger.param(QStringLiteral("ValidSource")).trimmed();
    for (const QString &term : parseParty(source, spec.source, false)) {
        spec.unsupported.append(QStringLiteral("trigger-valid:ValidSource.") + term);
    }
    const QString target = trigger.param(QStringLiteral("ValidTarget")).trimmed();
    for (const QString &term : parseParty(target, spec.target, true)) {
        spec.unsupported.append(QStringLiteral("trigger-valid:ValidTarget.") + term);
    }
    // TriggerController$ TriggeredSourceController: the trigger belongs to the damage source's controller. When the
    // source is the watcher itself that is the watcher's controller, so the ordinary offer already is that one; any
    // other source could be another player's, which the offer can't route.
    const QString controller = trigger.param(QStringLiteral("TriggerController")).trimmed();
    if (!controller.isEmpty() && (controller != QLatin1String("TriggeredSourceController") || !spec.source.selfOnly)) {
        spec.unsupported.append(prefix + QStringLiteral("TriggerController"));
    }
    // ActiveZones$ is where the trigger is active, the same idea as TriggerZones$; the battlefield is the default, so
    // only that (alone) reads as nothing new. Another zone would change where the watcher sits.
    const QString activeZones = trigger.param(QStringLiteral("ActiveZones")).trimmed();
    if (!activeZones.isEmpty() && (activeZones != QLatin1String("Battlefield") ||
                                   !trigger.param(QStringLiteral("TriggerZones")).trimmed().isEmpty())) {
        spec.unsupported.append(prefix + QStringLiteral("ActiveZones"));
    }

    if (trigger.has(QStringLiteral("DamageAmount"))) {
        static const QRegularExpression compare(QStringLiteral("^(EQ|NE|GE|GT|LE|LT)(\\d+)$"));
        static const QRegularExpression targetToughness(QStringLiteral("^(EQ|NE|GE|GT|LE|LT)TargetToughness$"));
        const QString amount = trigger.param(QStringLiteral("DamageAmount")).trimmed();
        const auto match = compare.match(amount);
        const auto toughness = targetToughness.match(amount);
        // DamageDoneOnce judges the batch's total, which the offer knows once it is complete. DamageDealtOnce and
        // DamageAll judge totals of their own and stay manual; TargetToughness is one card's, so not a batch's.
        if (match.hasMatch() && !spec.dealtOnce && !spec.all) {
            spec.amountCompare = match.captured(1);
            spec.amountOperand = match.captured(2).toInt();
        } else if (toughness.hasMatch() && !spec.once && !spec.dealtOnce && !spec.all) {
            spec.amountCompare = toughness.captured(1);
            spec.amountTargetToughness = true;
        } else {
            spec.unsupported.append(prefix + QStringLiteral("DamageAmount"));
        }
    }
    if (trigger.has(QStringLiteral("CombatDamage"))) {
        const QString combat = trigger.param(QStringLiteral("CombatDamage")).trimmed();
        if (combat == QLatin1String("True")) {
            spec.combat = Combat::Only;
        } else if (combat == QLatin1String("False")) {
            spec.combat = Combat::NonCombat;
        } else {
            spec.unsupported.append(prefix + QStringLiteral("CombatDamage"));
        }
    }
    if (trigger.has(QStringLiteral("OptionalDecider"))) {
        if (trigger.param(QStringLiteral("OptionalDecider")).trimmed() == QLatin1String("You")) {
            spec.optional = true;
        } else {
            spec.unsupported.append(prefix + QStringLiteral("OptionalDecider"));
        }
    }
    const QString zones = trigger.param(QStringLiteral("TriggerZones")).trimmed();
    if (!eventparams::watchZonesSupported(zones)) {
        spec.unsupported.append(QStringLiteral("trigger-zone:TriggerZones.") + zones);
    }
    spec.execute = trigger.param(QStringLiteral("Execute")).trimmed();
    return spec;
}

namespace
{

void parseDamageDone(const ScriptAbility &trigger, TriggerSpec &spec)
{
    spec.event = TriggerSpec::Event::DamageDone;
    spec.damageDone = DamageDoneSpec::parse(trigger);
    eventparams::parseTurnFilter(trigger, spec, trigger.api);
    spec.optional = spec.damageDone.optional;
    spec.execute = spec.damageDone.execute;
    spec.unsupported.append(spec.damageDone.unsupported);
    eventparams::readDesignation(trigger, spec);
}

/// The source passes ValidSource$ (a clear yes only: Unknown never offers), the target passes ValidTarget$ and
/// the damage is of the kind `CombatDamage$` names.
bool damageMatches(const TriggerSpec &spec, const TriggerContext &context)
{
    const DamageDoneSpec &d = spec.damageDone;
    if ((spec.turn == TriggerSpec::TurnFilter::YourTurn && !context.controllerIsTurnPlayer) ||
        (spec.turn == TriggerSpec::TurnFilter::OpponentTurn && context.controllerIsTurnPlayer)) {
        return false;
    }
    if ((d.combat == DamageDoneSpec::Combat::Only && !context.damageCombat) ||
        (d.combat == DamageDoneSpec::Combat::NonCombat && context.damageCombat)) {
        return false;
    }
    // DamageDoneOnce's DamageAmount is the batch's total: the server checks it when the offer is complete.
    if (!d.amountJudgedOnTotal() && !d.amountMatches(context.damageAmount, &context.damageTarget)) {
        return false;
    }
    if (!d.source.any && (!d.source.cards || d.source.card.matches(context.facts) != Match::Yes)) {
        return false; // a player is not a source of damage; only cards are judged
    }
    if (d.target.any) {
        return true;
    }
    if (context.damageToPlayer) {
        // Combat damage dealt to a player is dealt to the defending player: the one the source attacks.
        return d.target.acceptsPlayer(context.damageTargetYours, context.damageCombat,
                                      context.damageTargetAttackedYouLastTurn);
    }
    return d.target.cards && d.target.card.matches(context.damageTarget) == Match::Yes;
}

} // namespace

void registerDamageDoneTrigger(TriggerModeRegistry &registry)
{
    TriggerMode mode;
    mode.name = QStringLiteral("DamageDone");
    mode.apis = {QStringLiteral("DamageDone"), QStringLiteral("DamageDoneOnce"), QStringLiteral("DamageDealtOnce"),
                 QStringLiteral("DamageAll")};
    mode.parse = parseDamageDone;
    mode.checksChain = true;

    TriggerEventRule damage;
    damage.event = TriggerSpec::Event::DamageDone;
    damage.matches = damageMatches;
    damage.subjectIsDamage = true;
    damage.defaultText = QStringLiteral("When damage is dealt.");
    mode.events.append(damage);
    registry.add(mode);
}

} // namespace rules
