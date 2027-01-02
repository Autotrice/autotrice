// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// Mode$ DamageDone / DamageDoneOnce / DamageDealtOnce (damage_done.h): offered by the server for combat damage and the
// Damage effect. Shapes DamageDoneSpec does not parse stay manual with their reasons.

#include "damage_done.h"

#include "../player_spec.h"
#include "../script_support.h"
#include "../trigger_mode.h"
#include "event_params.h"

#include <QRegularExpression>
#include <QSet>

namespace rules
{

bool DamageParty::acceptsPlayer(const DamagePlayerFacts &facts) const
{
    if (any) {
        return true;
    }
    if (attackedYouTheirLastTurn) {
        return facts.attackedYouLastTurn && (!attackedYouTheirLastTurnOpponent || !facts.controlledByYou);
    }
    bool hit = false;
    if (triggeredDefendingPlayer && facts.isDefendingPlayer) {
        hit = true;
    }
    if (enchantedBy && facts.enchantedByWatcher) {
        hit = true;
    }
    if (isRemembered && facts.isRemembered) {
        hit = true;
    }
    if (originalHostRemembered && facts.originalHostRemembered) {
        hit = true;
    }
    if (moreLandsThanYou && facts.moreLandsThanYou) {
        hit = true;
    }
    if (hasCounterCompare && facts.counterCountKnown && counterCompare.test(facts.counterCount, counterCompare.value)) {
        hit = true;
    }
    return hit || anyPlayer || (you && facts.controlledByYou) || (opponent && !facts.controlledByYou);
}

bool DamageParty::acceptsPlayer(bool controlledByYou, bool isDefendingPlayer, bool attackedYouLastTurn) const
{
    DamagePlayerFacts facts;
    facts.controlledByYou = controlledByYou;
    facts.isDefendingPlayer = isDefendingPlayer;
    facts.attackedYouLastTurn = attackedYouLastTurn;
    return acceptsPlayer(facts);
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

/// The shared player reader reads a player term, also when it is written with the every-player base
/// (`Player.TriggeredDefendingPlayer` is the bare property).
PlayerSpec playerForm(const QString &term)
{
    PlayerSpec who = PlayerSpec::parse(term);
    if (who.kind == PlayerSpec::Kind::Unsupported && term.startsWith(QLatin1String("Player."))) {
        who = PlayerSpec::parse(term.mid(7));
    }
    return who;
}

/// Reads one player alternative's property into @p out: every property the damage event can supply a fact for.
/// False when the term names one no fact answers (the caller keeps its reason).
bool readPlayerTerm(const QString &term, DamageParty &out)
{
    // The remembered players of the card that granted this trigger (Hellish Rebuke: the player who cast it): the
    // shared player reader has no word for it, so it is read here.
    if (term.trimmed() == QLatin1String("Player.OriginalHostRemembered")) {
        out.originalHostRemembered = true;
        return true;
    }
    const PlayerSpec who = playerForm(term);
    switch (who.kind) {
        case PlayerSpec::Kind::TriggeredDefendingPlayer:
            out.triggeredDefendingPlayer = true;
            return true;
        case PlayerSpec::Kind::EnchantedPlayer:
            out.enchantedBy = true;
            return true;
        case PlayerSpec::Kind::IsRemembered:
            if (who.negated) {
                return false; // "not a player it remembered" needs the remembered set's complement, which no fact has
            }
            out.isRemembered = true;
            return true;
        case PlayerSpec::Kind::MoreLandsThanYou:
            out.moreLandsThanYou = true;
            return true;
        default:
            break;
    }
    // `Player.counters_<compare>_<type>` (counters_EQ0_Contract): the shared player reader has no counter comparison,
    // so the property is read here.
    static const QString prefix = QStringLiteral("counters_");
    QString prop = term.trimmed();
    if (prop.startsWith(QLatin1String("Player."))) {
        prop = prop.mid(7);
    }
    if (!prop.startsWith(prefix)) {
        return false;
    }
    const QString rest = prop.mid(prefix.size());
    const int underscore = rest.indexOf(QLatin1Char('_'));
    if (underscore <= 0) {
        return false;
    }
    ConditionCompare compare;
    if (!ConditionCompare::parse(rest.left(underscore), compare) || !compare.operandSVar.isEmpty()) {
        return false;
    }
    out.hasCounterCompare = true;
    out.counterCompare = compare;
    out.counterType = rest.mid(underscore + 1);
    return true;
}

/// The alternatives of @p text that can't be read (empty when every one can). A player form is read by the shared
/// player reader; the ones the damage trigger can judge are kept, the rest are returned so the caller names the
/// parameter that sent them. @p allowAttackedYou: `Player.attackedYouTheirLastTurn` is only meaningful on the damaged
/// player, not on the damage source. @p allowPlayerProps: the player properties the damaged-player facts answer
/// (`Player.EnchantedBy`, `Player.IsRemembered`, `Player.counters_...`); a source alternative keeps only the
/// defending-player word.
QStringList parseParty(const QString &text, DamageParty &out, bool allowAttackedYou, bool allowPlayerProps = false)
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
            // one a damage trigger can judge; the damaged player's other properties have facts too.
            if (!allowPlayerProps) {
                if (playerForm(term).kind == PlayerSpec::Kind::TriggeredDefendingPlayer) {
                    out.triggeredDefendingPlayer = true;
                } else {
                    unreadable.append(term);
                }
            } else if (!readPlayerTerm(term, out)) {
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
        // the facts carry, and matches nothing off the stack. The source is also a card in play, so
        // its combat-reference forms (blocking, ...) are read; one no server fact fills yet (goaded, enlisted,
        // had-to-attack) keeps its reason, as on every trigger selector.
        out.card = ValidSelector::parse(joined, {.allowCombatRefs = true});
        unreadable.append(out.card.unsupported);
        for (const QString &prop : eventparams::unfilledCombatProps(out.card, true)) {
            if (!unreadable.contains(prop)) {
                unreadable.append(prop);
            }
        }
    }
    return unreadable;
}

} // namespace

DamageDoneSpec DamageDoneSpec::parse(const ScriptAbility &trigger)
{
    DamageDoneSpec spec;
    spec.once = trigger.api == QLatin1String("DamageDoneOnce");
    spec.dealtOnce = trigger.api == QLatin1String("DamageDealtOnce");
    spec.excess = trigger.api == QLatin1String("ExcessDamage");
    spec.all = trigger.api == QLatin1String("DamageAll");
    const QString prefix = QStringLiteral("trigger-param:") + trigger.api + QLatin1Char('.');

    static const QSet<QString> known = {"Execute",           "TriggerZones", "ValidSource",
                                        "ValidTarget",       "CombatDamage", "PlayerTurn",
                                        "OpponentTurn",      "DamageAmount", "AtLeastOneInstance",
                                        "TriggerController", "ActiveZones",  "TargetRelativeToSource"};
    for (const auto &param : trigger.params) {
        const QString &key = param.first;
        if (isIgnoredParam(key) || key == QLatin1String("Secondary") || key == QLatin1String("Mode") ||
            key == QLatin1String("CheckDefinedPlayer") || key == QLatin1String("OptionalDecider") ||
            known.contains(key)) {
            continue;
        }
        spec.unsupported.append(prefix + key);
    }
    if (trigger.has(QStringLiteral("CheckDefinedPlayer"))) {
        TriggerSpec::DesignationCondition designation = TriggerSpec::DesignationCondition::None;
        if (!eventparams::designationCondition(trigger.param(QStringLiteral("CheckDefinedPlayer")), designation,
                                               nullptr, trigger.api)) {
            spec.unsupported.append(prefix + QStringLiteral("CheckDefinedPlayer"));
        }
    }
    if (trigger.has(QStringLiteral("OptionalDecider"))) {
        TriggerSpec::TriggerPlayer decider = TriggerSpec::TriggerPlayer::Watcher;
        if (!eventparams::resolveOptionalDecider(trigger, trigger.api, decider)) {
            spec.unsupported.append(prefix + QStringLiteral("OptionalDecider"));
        }
    }

    if (trigger.has(QStringLiteral("TargetRelativeToSource"))) {
        if (trigger.param(QStringLiteral("TargetRelativeToSource")).trimmed() == QLatin1String("Player.CardOwner")) {
            spec.targetIsSourceOwner = true;
        } else {
            spec.unsupported.append(prefix + QStringLiteral("TargetRelativeToSource"));
        }
    }
    const QString source = trigger.param(QStringLiteral("ValidSource")).trimmed();
    for (const QString &term : parseParty(source, spec.source, false)) {
        spec.unsupported.append(QStringLiteral("trigger-valid:ValidSource.") + term);
    }
    const QString target = trigger.param(QStringLiteral("ValidTarget")).trimmed();
    for (const QString &term : parseParty(target, spec.target, true, true)) {
        spec.unsupported.append(QStringLiteral("trigger-valid:ValidTarget.") + term);
    }
    // CR 120.3c: a planeswalker (or battle) loses loyalty (defense) rather than marking damage, and the excess is
    // only modelled against a creature's marked damage. Any target that is not written as a creature stays manual
    // rather than silently never firing. A DamagedBy term needs damaged-by facts the offer never fills in, so it
    // could never match either.
    if (spec.excess) {
        for (const QString &raw : target.split(QLatin1Char(','))) {
            const QString term = raw.trimmed();
            if (!term.isEmpty() &&
                (!term.startsWith(QLatin1String("Creature")) || term.contains(QLatin1String("DamagedBy")))) {
                spec.unsupported.append(QStringLiteral("trigger-valid:ValidTarget.") + term);
            }
        }
        if (target.isEmpty()) {
            spec.unsupported.append(QStringLiteral("trigger-valid:ValidTarget.") + QStringLiteral("(any)"));
        }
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
    if (trigger.has(QStringLiteral("AtLeastOneInstance"))) {
        static const QRegularExpression compare(QStringLiteral("^(EQ|NE|GE|GT|LE|LT)(\\d+)$"));
        const QString text = trigger.param(QStringLiteral("AtLeastOneInstance")).trimmed();
        const auto match = compare.match(text);
        // One damage instance is one (source, thing damaged) hit. DamageDealtOnce folds several hits into one offer,
        // and the per-event match runs before that fold: an offer exists exactly when some hit passes, which is what
        // AtLeastOneInstance$ asks. So it shares DamageAmount$'s compare fields for that mode only.
        if (match.hasMatch() && spec.dealtOnce && !trigger.has(QStringLiteral("DamageAmount"))) {
            spec.amountCompare = match.captured(1);
            spec.amountOperand = match.captured(2).toInt();
        } else {
            spec.unsupported.append(prefix + QStringLiteral("AtLeastOneInstance"));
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
    spec.execute = spec.damageDone.execute;
    spec.unsupported.append(spec.damageDone.unsupported);
    eventparams::readOptionalDecider(trigger, spec);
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
    // The excess events and the hit events are separate: each watcher sees only its own kind.
    if (d.excess != context.damageExcess) {
        return false;
    }
    // DamageDoneOnce's DamageAmount is the batch's total: the server checks it when the offer is complete.
    if (!d.amountJudgedOnTotal() && !d.amountMatches(context.damageAmount, &context.damageTarget)) {
        return false;
    }
    if (!d.source.any && (!d.source.cards || d.source.card.matches(context.facts) != Match::Yes)) {
        return false; // a player is not a source of damage; only cards are judged
    }
    if (d.targetIsSourceOwner && (!context.damageToPlayer || !context.damageTargetIsSourceOwner)) {
        return false;
    }
    if (d.target.any) {
        return true;
    }
    if (context.damageToPlayer) {
        // Combat damage dealt to a player is dealt to the defending player: the one the source attacks.
        DamagePlayerFacts facts;
        facts.controlledByYou = context.damageTargetYours;
        facts.isDefendingPlayer = context.damageCombat;
        facts.attackedYouLastTurn = context.damageTargetAttackedYouLastTurn;
        facts.enchantedByWatcher = context.damageTargetEnchantedBy;
        facts.isRemembered = context.damageTargetIsRemembered;
        facts.originalHostRemembered = context.damageTargetIsOriginalHostRemembered;
        facts.moreLandsThanYou = context.damageTargetMoreLandsThanYou;
        if (context.damageTargetCountersKnown && d.target.hasCounterCompare) {
            facts.counterCountKnown = true;
            facts.counterCount = context.damageTargetCounters.value(d.target.counterType, 0);
        }
        return d.target.acceptsPlayer(facts);
    }
    return d.target.cards && d.target.card.matches(context.damageTarget) == Match::Yes;
}

} // namespace

void registerDamageDoneTrigger(TriggerModeRegistry &registry)
{
    TriggerMode mode;
    mode.name = QStringLiteral("DamageDone");
    mode.apis = {QStringLiteral("DamageDone"), QStringLiteral("DamageDoneOnce"), QStringLiteral("DamageDealtOnce"),
                 QStringLiteral("DamageAll"), QStringLiteral("ExcessDamage")};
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
