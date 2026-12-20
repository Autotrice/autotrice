// Mode$ SpellCast: a card put on a stack from a hand or command zone (parsed by trigger_spellcast.h).

#include "../trigger_mode.h"
#include "../trigger_spellcast.h"

namespace rules
{

namespace
{

/// The spell passes the trigger's ValidCard$ (a clear yes only), its ValidActivatingPlayer$, its turn filter,
/// and any `ActivatorThisTurnCast$` count against the activator's matching spells cast this turn.
bool spellMatches(const TriggerSpec &spec, const TriggerContext &context)
{
    using Filter = TriggerSpec::PlayerFilter;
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
    if (spec.hasSpellAbilityFilter && spec.spellAbilityFilter.matches(context.spell) != Match::Yes) {
        return false;
    }
    // TargetsValid$ triggers wait for a target (a spell with none never matches); the rest judge the cast itself.
    if (spec.hasTargetsValid != context.spellTargetEvent) {
        return false;
    }
    if (spec.hasTargetsValid) {
        if (spec.targetsValid.matches(context.spellTarget) != Match::Yes) {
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
            if (spec.targetsValid.matches(prior) != Match::No) {
                return false;
            }
        }
    }
    if (spec.hasCastCount) {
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

/// parseSpellCast, then the `.!Active` caster words it leaves as unsupported.
void parseSpellCastActive(const ScriptAbility &trigger, TriggerSpec &spec)
{
    parseSpellCast(trigger, spec);
    const QString who = trigger.param(QStringLiteral("ValidActivatingPlayer")).trimmed();
    const bool any = who == QLatin1String("Player.!Active");
    const bool opponent = who == QLatin1String("Opponent.!Active") || who == QLatin1String("Player.Opponent+!Active");
    if (!any && !opponent) {
        return;
    }
    spec.unsupported.removeAll(QStringLiteral("trigger-param:SpellCast.ValidActivatingPlayer"));
    spec.activator = opponent ? TriggerSpec::PlayerFilter::Opponent : TriggerSpec::PlayerFilter::Any;
    spec.activatorNotActive = true;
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
