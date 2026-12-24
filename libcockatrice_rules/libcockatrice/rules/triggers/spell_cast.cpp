// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// Mode$ SpellCast: a card put on a stack from a hand or command zone (parsed by trigger_spellcast.h).

#include "../gap_report.h"
#include "../trigger_mode.h"
#include "../trigger_spellcast.h"

#include <QHash>

namespace rules
{

namespace
{

/// `SnowSpentForCardsColor$ True`: snow mana of one of the spell's colours was spent on it. The provenance ledger
/// knows snow per mana type (a colour), so each of the spell's colours is asked; an unsure one keeps the answer
/// Unknown, which never offers the trigger.
Match snowOfSpellColors(const SpellFacts &spell)
{
    if (!spell.colorsKnown) {
        reportGap(QStringLiteral("trigger:spell-colors-unknown"), QStringLiteral("SnowSpentForCardsColor"));
        return Match::Unknown;
    }
    static const QHash<QString, int> types = {{QStringLiteral("White"), 0},
                                              {QStringLiteral("Blue"), 1},
                                              {QStringLiteral("Black"), 2},
                                              {QStringLiteral("Red"), 3},
                                              {QStringLiteral("Green"), 4}};
    Match result = Match::No;
    for (const QString &color : spell.colors) {
        const auto type = types.constFind(color);
        if (type == types.constEnd()) {
            continue;
        }
        const Match m = spell.spentFrom.atLeastSnowOf(*type, 1);
        if (m == Match::Yes) {
            return Match::Yes;
        }
        if (m == Match::Unknown) {
            result = Match::Unknown;
        }
    }
    return result;
}

/// `ActivatorThisTurnCastEach$`: every comma alternative of ValidCard$ is counted on its own, and one the cast spell
/// itself matches must meet the compare. A count that may still grow keeps the trigger manual instead of guessing.
bool eachCastCountMatches(const TriggerSpec &spec, const TriggerContext &context)
{
    const QList<Match> current = spec.spellFilter.matchesEach(context.spell);
    QList<int> counts(current.size(), 0);
    QList<bool> unsure(current.size(), false);
    for (const SpellFacts &past : context.castHistory) {
        const QList<Match> each = spec.spellFilter.matchesEach(past);
        for (int a = 0; a < counts.size() && a < each.size(); ++a) {
            if (each[a] == Match::Yes) {
                ++counts[a];
            } else if (each[a] == Match::Unknown) {
                unsure[a] = true;
            }
        }
    }
    for (int a = 0; a < counts.size(); ++a) {
        // The cast spell must be of this alternative's kind: a second instant is not "the first sorcery".
        if (current[a] != Match::Yes) {
            continue;
        }
        if (!unsure[a] && spec.castCountCompare.test(counts[a], spec.castCountCompare.value)) {
            return true;
        }
    }
    return false;
}

/// The spell passes the trigger's ValidCard$ (a clear yes only), its ValidActivatingPlayer$, its turn filter,
/// and any `ActivatorThisTurnCast$` count against the activator's matching spells cast this turn.
bool spellMatches(const TriggerSpec &spec, const TriggerContext &context)
{
    using Filter = TriggerSpec::PlayerFilter;
    if (!spec.saNamesSpell) {
        return false; // SpellAbilityCast whose ValidSA$ named abilities only
    }
    if ((spec.activator == Filter::You && !context.casterIsController) ||
        (spec.activator == Filter::Opponent && context.casterIsController)) {
        return false;
    }
    // `.!Active`: the caster is not the turn player; with no known turn player nothing is offered.
    if (spec.activatorNotActive && (!context.turnPlayerKnown || context.casterIsTurnPlayer)) {
        return false;
    }
    // `Player.Active`: the caster has the turn; same care when the turn player is unknown.
    if (spec.activatorActive && (!context.turnPlayerKnown || !context.casterIsTurnPlayer)) {
        return false;
    }
    // `Player.EnchantedBy`: only a caster the watcher (an Aura) enchants.
    if (spec.activatorEnchantedBy && !context.casterIsEnchantedPlayer) {
        return false;
    }
    // PlayerTurn$ / OpponentTurn$ are about the watcher's controller, as for Phase triggers.
    if ((spec.turn == TriggerSpec::TurnFilter::YourTurn && !context.controllerIsTurnPlayer) ||
        (spec.turn == TriggerSpec::TurnFilter::OpponentTurn && context.controllerIsTurnPlayer)) {
        return false;
    }
    // Cost-dependent ValidSA$ props wait for the paid event; every other trigger judges the cast itself.
    if (spec.needsCostFacts != context.spellPaidEvent) {
        return false;
    }
    if (spec.spellFilter.matches(context.spell) != Match::Yes) {
        return false;
    }
    if (spec.requiresXCost && !(context.spell.xKnown && context.spell.hasXInCost)) {
        return false;
    }
    // NoColoredMana$ / SnowSpentForCardsColor$: read from the mana paid (the paid event carries it).
    if (spec.noColoredMana && (!context.spell.manaTypesKnown || context.spell.coloredManaSpent != 0)) {
        return false;
    }
    if (spec.snowSpentForCardsColor && snowOfSpellColors(context.spell) != Match::Yes) {
        return false;
    }
    if (spec.hasSpellAbilityFilter && spec.spellAbilityFilter.matches(context.spell) != Match::Yes) {
        return false;
    }
    // TargetsValid$ / IsSingleTarget$ triggers wait for a target (a spell with none never matches); the rest judge
    // the cast itself.
    const bool wantsTarget = spec.hasTargetsValid || spec.singleTarget;
    if (wantsTarget != context.spellTargetEvent) {
        return false;
    }
    if (wantsTarget) {
        if (spec.hasTargetsValid && spec.targetsValid.matches(context.spellTarget) != Match::Yes) {
            return false;
        }
        // IsSingleTarget$ True: targets are chosen one at a time, so a spell that could still take another stays
        // manual.
        if (spec.singleTarget && !context.spellOnlyTarget) {
            return false;
        }
        // "Whenever you cast a spell that targets ...": once per spell, so an earlier matching (or unsure) target
        // means the trigger was already offered (or stays manual).
        for (const SpellTargetFacts &prior : context.priorTargets) {
            if (!spec.hasTargetsValid || spec.targetsValid.matches(prior) != Match::No) {
                return false;
            }
        }
    }
    if (spec.hasCastCount) {
        if (spec.castCountEach) {
            return eachCastCountMatches(spec, context);
        }
        int matched = 0;
        for (const SpellFacts &past : context.castHistory) {
            const Match m = spec.spellFilter.matches(past);
            if (m == Match::Unknown) {
                return false; // unsure whether an earlier spell counted: stay manual
            }
            if (m == Match::Yes) {
                ++matched;
            }
        }
        return spec.castCountCompare.test(matched, spec.castCountCompare.value);
    }
    return true;
}

/// parseSpellCast, then the caster words built from `+` properties that it leaves as unsupported: `.!Active`
/// (the caster is not the turn player) and `Player.Opponent+Active` (an opponent casting during their own turn).
void parseSpellCastActive(const ScriptAbility &trigger, TriggerSpec &spec)
{
    parseSpellCast(trigger, spec);
    const QString who = trigger.param(QStringLiteral("ValidActivatingPlayer")).trimmed();
    const bool any = who == QLatin1String("Player.!Active");
    const bool opponent = who == QLatin1String("Opponent.!Active") || who == QLatin1String("Player.Opponent+!Active");
    const bool opponentActive =
        who == QLatin1String("Player.Opponent+Active") || who == QLatin1String("Opponent+Active");
    if (!any && !opponent && !opponentActive) {
        return;
    }
    spec.unsupported.removeAll(QStringLiteral("trigger-param:SpellCast.ValidActivatingPlayer"));
    spec.activator = opponent || opponentActive ? TriggerSpec::PlayerFilter::Opponent : TriggerSpec::PlayerFilter::Any;
    spec.activatorNotActive = any || opponent;
    spec.activatorActive = opponentActive;
}

} // namespace

void registerSpellCastTrigger(TriggerModeRegistry &registry)
{
    TriggerMode mode;
    mode.name = QStringLiteral("SpellCast");
    mode.apis = {QStringLiteral("SpellCast"), QStringLiteral("SpellCastOrCopy")};
    mode.parse = parseSpellCastActive;
    mode.checksChain = true;

    TriggerEventRule cast;
    cast.event = TriggerSpec::Event::SpellCast;
    cast.matches = spellMatches;
    cast.subjectIsSpell = true;
    cast.defaultText = QStringLiteral("When a spell is cast.");
    mode.events.append(cast);

    registry.add(mode);

    // Mode$ SpellAbilityCast: parsed into a SpellCast spec that also listens for AbilityActivated (see
    // triggers/ability_cast.cpp); it has no events of its own.
    TriggerMode abilityCast;
    abilityCast.name = QStringLiteral("SpellAbilityCast");
    abilityCast.apis = {QStringLiteral("SpellAbilityCast")};
    abilityCast.parse = parseSpellAbilityCast;
    abilityCast.checksChain = true;
    registry.add(abilityCast);
}

} // namespace rules
