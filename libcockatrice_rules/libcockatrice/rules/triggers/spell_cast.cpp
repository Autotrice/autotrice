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
    // PlayerTurn$ / OpponentTurn$ are about the watcher's controller, as for Phase triggers.
    if ((spec.turn == TriggerSpec::TurnFilter::YourTurn && !context.controllerIsTurnPlayer) ||
        (spec.turn == TriggerSpec::TurnFilter::OpponentTurn && context.controllerIsTurnPlayer)) {
        return false;
    }
    if (spec.spellFilter.matches(context.spell) != Match::Yes) {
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
        // IsSingleTarget$ True: judged on the first target only, so a spell choosing a second one is not offered here.
        if (spec.singleTarget && !context.priorTargets.isEmpty()) {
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

} // namespace

void registerSpellCastTrigger(TriggerModeRegistry &registry)
{
    TriggerMode mode;
    mode.name = QStringLiteral("SpellCast");
    mode.apis = {QStringLiteral("SpellCast"), QStringLiteral("SpellCastOrCopy")};
    mode.parse = parseSpellCast;
    mode.checksChain = true;

    TriggerEventRule cast;
    cast.event = TriggerSpec::Event::SpellCast;
    cast.matches = spellMatches;
    cast.subjectIsSpell = true;
    cast.defaultText = QStringLiteral("When a spell is cast.");
    mode.events.append(cast);

    registry.add(mode);
}

} // namespace rules
