// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// GainControl / GainControlVariant: the support side. The resolve side is game/effects/gain_control_handler.cpp in
// the network library. GainControlVariant is the same shape under the AbilityKey some cards use when the new
// controller is not the caster (e.g. a chosen or targeted player); it reuses every check and the handler below.
// The parsing is rules::ControlSpec. Only a targeted permanent that the caster gains, for good or until
// end of turn, is resolved (`Untap$` and, for until-end-of-turn, `AddKWs$` included), as is a `Defined$` card given to
// a targeted player. Other player-target shapes, other new controllers, other durations, ExchangeControl
// and control statics stay manual. `ControlPlayer | ValidTgts$` (a player controls another's next turn) also
// reads here, but stays manual until a client can play the controlled turn. Also read: `LoseControl$
// LeavesPlay / LoseControl / Untap` (until the source leaves, changes controller or untaps) and a new controller named
// by an earlier link (`NewController$ ParentTarget`). Also `LoseControl$
// UntilTheEndOfYourNextTurn`. GainControlVariant's `AllValid$ | ChangeController$
// NextPlayerInChosenDirection` and its `ChangeController$ CardOwner` form are read too.

#include "../chain_reads.h"
#include "../check_context.h"
#include "../control_spec.h"
#include "../count_expr.h"
#include "../defined_spec.h"
#include "../effect_registry.h"
#include "control_player_spec.h"
#include "effect_spec_cache.h"

namespace rules
{

ControlPlayerSpec ControlPlayerSpec::parse(const ScriptAbility &ability)
{
    ControlPlayerSpec spec;
    spec.control = ControlSpec::parse(ability);
    spec.hasDefined = ability.has(QStringLiteral("Defined"));
    spec.definedRaw = ability.param(QStringLiteral("Defined")).trimmed();
    spec.hasController = ability.has(QStringLiteral("Controller"));
    spec.controllerRaw = ability.param(QStringLiteral("Controller")).trimmed();
    spec.combatOnly = ability.param(QStringLiteral("Combat")).trimmed() == QLatin1String("True");
    return spec;
}

std::shared_ptr<const ControlPlayerSpec> ControlPlayerSpec::cached(const ScriptAbility &ability)
{
    return detail::cachedLinkSpec<ControlPlayerSpec>(ability, ControlPlayerSpec::parse);
}

namespace
{

QStringList checkGainControl(const ScriptAbility &ability, bool, const QMap<QString, QString> *svars)
{
    const bool allowX = svars && svars->contains(QStringLiteral("X")) &&
                        CountExpr::parseAmount(QStringLiteral("X"), *svars).isSupported();
    // SELX: the face's SVars let ValidTgts$ read Y and named values too (`powerLTZ` with `Z:Count$CardPower`),
    // matching what the target picker binds at resolve.
    const ControlSpec spec = ControlSpec::parse(ability, allowX, svars);
    if (spec.api != ControlSpec::Api::GainControl && spec.api != ControlSpec::Api::GainControlVariant) {
        return {QStringLiteral("unparsed")};
    }
    QStringList reasons = spec.reasons;
    if (!spec.allValid.isEmpty()) {
        return reasons; // mass form: no target, Defined$, new controller or duration to check
    }
    if (spec.controllerIsTarget) {
        // `ValidTgts$ Opponent|Player | Defined$ <card>` hands that card to the targeted player.
        reasons.append(DefinedSpec::parse(spec.defined).reasons(QStringLiteral("GainControl"), false));
    } else if (spec.targetsPlayer) {
        reasons.append(QStringLiteral("valid:Player"));
    } else if (spec.validTgts.isEmpty()) {
        // No ValidTgts$: the card comes from Defined$; with none written ControlSpec reads Self.
        reasons.append(DefinedSpec::parse(spec.defined).reasons(QStringLiteral("GainControl"), false));
    }
    // A new controller named by an earlier link's player target or a ChoosePlayer is read at
    // resolve. So are the Triggered* players; script_support refuses them where the trigger's
    // event does not fill the player. isSinglePlayerRef is the parser's own table (ControlSpec::parse), so the two
    // sides can't disagree.
    // `NewController$ Opponent` hands the card to the one opponent; newControllerOf names the player through
    // the shared resolver and refuses at resolve (not here) when the game has several opponents.
    if (!isSinglePlayerRef(spec.newController) && spec.newController != QLatin1String("Opponent")) {
        reasons.append(QStringLiteral("newController:") + spec.newController);
    }
    // `LoseControl$ LeavesPlay / LoseControl / Untap` ends with the source (the permanent that
    // made the effect). Other durations (until the end of your next turn, end of combat, a static's check) stay manual.
    if (spec.staticCommandCheck) {
        reasons.append(QStringLiteral("loseControl:StaticCommandCheck"));
    } else if (spec.duration == ControlSpec::Duration::NextTurn) {
        reasons.append(QStringLiteral("duration:GainControl"));
    }
    if ((spec.endOfTurn || spec.untilNextTurnEnd || spec.endOfCombat) && spec.loseControl.size() > 1) {
        reasons.append(QStringLiteral("loseControl:combined"));
    }
    // AddKWs$ is always granted until end of turn (gain_control_handler applies it as an EOT buff), so it does not
    // depend on the control's duration. The mass form (parseGainControlMassTake) still requires EOT for it.
    // Several permanents each change control. One card can't be handed to several players.
    if (spec.targetMinComputed || spec.targetMaxComputed) {
        // A computed bound (`TargetMax$ OneEach` with its SVar) is checked by the server's target-range reader
        // when the spell is cast; the resolve acts on every arrow that reader allowed.
        if (spec.controllerIsTarget) {
            reasons.append(QStringLiteral("targets:many"));
        }
    } else {
        const int targetMax = spec.targetMax < 0 ? 1 : spec.targetMax; // -1: not written
        if (targetMax < 1 || spec.targetMin > targetMax || (spec.controllerIsTarget && targetMax > 1)) {
            reasons.append(QStringLiteral("targets:many"));
        }
    }
    reasons.removeDuplicates();
    return reasons;
}

/// Two permanents swap controllers: `Defined$` (the source) and one target, or two targets. Reads
/// the same ControlSpec; the swap itself reuses the GainControl move on each permanent.
QStringList checkExchangeControl(const ScriptAbility &ability, bool)
{
    const ControlSpec spec = ControlSpec::parse(ability);
    if (spec.api != ControlSpec::Api::ExchangeControl) {
        return {QStringLiteral("unparsed")};
    }
    QStringList reasons = spec.reasons;
    if (!spec.defined.isEmpty()) {
        reasons.append(DefinedSpec::parse(spec.defined).reasons(QStringLiteral("ExchangeControl"), false));
    }
    reasons.removeDuplicates();
    return reasons;
}

/// CR 722 (game/effects/control_player_handler.cpp): the caster controls the targeted player's next turn. Another
/// player named by Defined$ and another controller stay manual. `Combat$ True` (control of the target's next combat
/// phase only) is read: the server starts it at that begin combat step and ends it with the combat phase.
///
/// The server side is complete, but no client can act for the controlled seat yet, so a controlled turn would stop the
/// game: its player may not act and its controller has no way to. Every line therefore keeps `controlPlayer:no-client`.
/// To switch it back on, once a client acts for the player whose `turn_controller_id` is its own seat
/// (CommandContainer.acting_player_id): delete the line that adds the reason, the ControlPlayerSwitchedOn wrapper in
/// t8_724_control_player_test.cpp and the expectations of the reason there and in t5_api_turn_structure_spec_test.cpp.
QStringList checkControlPlayer(const ScriptAbility &ability, bool)
{
    const std::shared_ptr<const ControlPlayerSpec> cpSpec = ControlPlayerSpec::cached(ability);
    const ControlSpec &spec = cpSpec->control;
    if (spec.api != ControlSpec::Api::ControlPlayer) {
        return {QStringLiteral("unparsed")};
    }
    QStringList reasons = spec.reasons;
    // Only `Defined$ Targeted|Player.Chosen|You` and `Controller$ Player.Chosen|ParentTarget|You` are read by
    // the resolve side (control_player_handler.cpp). ControlSpec::parse lists the words that are no player reference
    // at all; every other reference word is listed here. A word that needs the chain (a target, a chosen player) gets
    // a `defined:ControlPlayer.` reason that script_support settles once the chain supplies it.
    const auto judge = [&reasons](const QString &word, const QStringList &allowed, const char *what) {
        if (word.isEmpty() || word == QLatin1String("You")) {
            return;
        }
        if (!allowed.contains(word)) {
            if (isSinglePlayerRef(word)) {
                reasons.append(QStringLiteral("controlPlayer:") + QLatin1String(what) + QLatin1Char(':') + word);
            }
            return;
        }
        reasons.append(QStringLiteral("defined:ControlPlayer.") + word);
    };
    judge(spec.defined, {QStringLiteral("Targeted"), QStringLiteral("Player.Chosen")}, "defined");
    judge(spec.newController, {QStringLiteral("Player.Chosen"), QStringLiteral("ParentTarget")}, "controller");
    reasons.append(QStringLiteral("controlPlayer:no-client"));
    reasons.removeDuplicates();
    return reasons;
}

/// Taking control of a spell on the stack. The same reader the resolve side
/// (gain_control_handler.cpp) parses the link with.
QStringList checkControlSpell(const ScriptAbility &ability, bool, const QMap<QString, QString> *)
{
    ControlSpellSpec spec;
    if (!ControlSpellSpec::parse(ability, spec)) {
        return {QStringLiteral("unparsed")};
    }
    return spec.reasons;
}

} // namespace

namespace
{
/// The trigger forms GainControl and GainControlVariant answer upfront before the base check runs.
bool gainControlAnswers(const CheckContext &context, const RefusalReason &reason)
{
    const ScriptAbility &ability = context.ability;
    // Gain control of the triggering spell's targets (Dack Fayden's emblem).
    // ControlSpec keeps the form out of its card list (it is checked without a trigger), but the shared Defined
    // reader names those cards, so it stands when this trigger's event put the spell's arrows in the record and
    // the link takes no target of its own.
    return reason == RefusalReason::defined({}, QStringLiteral("TriggeredSpellAbilityTargets")) &&
           ability.param(QStringLiteral("Defined")).trimmed() == QLatin1String("TriggeredSpellAbilityTargets") &&
           !ability.has(QStringLiteral("ValidTgts")) && context.trigger().hasTriggeredSpellAbilityTargets;
}

/// The trigger forms GainControl and GainControlVariant read.
void gainControlInContext(const CheckContext &context, CheckResult &out)
{
    const ScriptAbility &ability = context.ability;
    const TriggerScope triggerScope = context.trigger();
    // `NewController$ TriggeredPlayer / TriggeredTarget / TriggeredSourceController` is read
    // from the offered trigger's record, so it is refused where this trigger's event doesn't fill that field.
    const QString who = ability.param(QStringLiteral("NewController")).trimmed();
    // The resolver reads the recorded source controller (damageSourceController), which the event fills
    // where hasTriggeredSourceController says: the source card itself is not needed.
    const bool filled = who == QLatin1String("TriggeredSourceController")
                            ? triggerScope.hasTriggeredSourceController
                            : ((who == QLatin1String("TriggeredPlayer") || who == QLatin1String("TriggeredTarget")) &&
                               detail::definedPlayerSupported(who, triggerScope));
    if (!filled && (who == QLatin1String("TriggeredPlayer") || who == QLatin1String("TriggeredTarget") ||
                    who == QLatin1String("TriggeredSourceController"))) {
        out.raise(QStringLiteral("newController:") + who);
    }
}
} // namespace

void registerGainControlChecks(EffectRegistry &registry)
{
    EffectCheck check;
    check.check = inContext(listCheck(checkGainControl), gainControlInContext, gainControlAnswers);
    check.changesBoard = true;
    registry.add(QStringLiteral("GainControl"), check);
    // GainControlVariant: the same shape, read and checked identically; ControlSpec::parse tells the two
    // apart only to keep the api they were written with.
    registry.add(QStringLiteral("GainControlVariant"), check);
    EffectCheck controlPlayer;
    controlPlayer.check = listCheck(checkControlPlayer);
    controlPlayer.changesBoard = true;
    registry.add(QStringLiteral("ControlPlayer"), controlPlayer);
    EffectCheck exchange;
    exchange.check = listCheck(checkExchangeControl);
    exchange.changesBoard = true;
    registry.add(QStringLiteral("ExchangeControl"), exchange);
    // ControlSpell moves a spell between stack zones.
    EffectCheck controlSpell;
    controlSpell.check = listCheck(checkControlSpell);
    controlSpell.changesBoard = true;
    registry.add(QStringLiteral("ControlSpell"), controlSpell);
}

} // namespace rules
