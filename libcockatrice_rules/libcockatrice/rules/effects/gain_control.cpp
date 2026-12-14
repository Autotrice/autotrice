// GainControl / GainControlVariant: the support side. The resolve side is game/effects/gain_control_handler.cpp in
// the network library. GainControlVariant is the same shape under the AbilityKey some cards use when the new
// controller is not the caster (e.g. a chosen or targeted player); it reuses every check and the handler below.
// The parsing is rules::ControlSpec (CTRL-S1a). Only a targeted permanent that the caster gains, for good or until
// end of turn, is resolved (`Untap$` and, for until-end-of-turn, `AddKWs$` included), as is a `Defined$` card given to
// a targeted player. Other player-target shapes, other new controllers, other durations, ExchangeControl, ControlPlayer
// and control statics stay manual. GAINCONTROL-DURATION adds `LoseControl$ LeavesPlay / LoseControl / Untap` (until the
// source leaves, changes controller or untaps) and a new controller named by an earlier link (`NewController$
// ParentTarget`). GAINCONTROL-NEXTTURN adds `LoseControl$ UntilTheEndOfYourNextTurn`. GAINCONTROL-DIRECTION adds GainControlVariant's `AllValid$ | ChangeController$
// NextPlayerInChosenDirection` and GAINCONTROL-OWNER its `ChangeController$ CardOwner` form.

#include "../control_spec.h"
#include "../count_expr.h"
#include "../defined_spec.h"
#include "../effect_registry.h"

namespace rules
{

namespace
{

QStringList checkGainControl(const ScriptAbility &ability, bool, const QMap<QString, QString> *svars)
{
    const bool allowX = svars && svars->contains(QStringLiteral("X")) &&
                        CountExpr::parseAmount(QStringLiteral("X"), *svars).isSupported();
    const ControlSpec spec = ControlSpec::parse(ability, allowX);
    if (spec.api != ControlSpec::Api::GainControl && spec.api != ControlSpec::Api::GainControlVariant) {
        return {QStringLiteral("unparsed")};
    }
    QStringList reasons = spec.reasons;
    if (!spec.allValid.isEmpty()) {
        return reasons; // mass form: no target, Defined$, new controller or duration to check
    }
    if (spec.controllerIsTarget) {
        // PLAYER-TARGET-GAIN: `ValidTgts$ Opponent|Player | Defined$ <card>` hands that card to the targeted player.
        reasons.append(DefinedSpec::parse(spec.defined).reasons(QStringLiteral("GainControl"), false));
    } else if (spec.targetsPlayer) {
        reasons.append(QStringLiteral("valid:Player"));
    } else if (spec.validTgts.isEmpty()) {
        // No ValidTgts$: the card comes from Defined$ (TARGETS-NONE-2); none at all is `shape:noSubject`.
        if (spec.defined.isEmpty()) {
            reasons.append(QStringLiteral("targets:none"));
        } else {
            reasons.append(DefinedSpec::parse(spec.defined).reasons(QStringLiteral("GainControl"), false));
        }
    }
    // GAINCONTROL-DURATION: a new controller named by an earlier link's player target or a ChoosePlayer is read at
    // resolve. GAINCONTROL-TRIGGERED: so are the Triggered* players; script_support refuses them where the trigger's
    // event does not fill the player. Every other player form (TargetedController, ...) stays manual.
    static const QStringList kControllers = {QStringLiteral("You"),
                                             QStringLiteral("ParentTarget"),
                                             QStringLiteral("TargetedPlayer"),
                                             QStringLiteral("ChosenPlayer"),
                                             QStringLiteral("Player.Chosen"),
                                             QStringLiteral("TriggeredPlayer"),
                                             QStringLiteral("TriggeredTarget"),
                                             QStringLiteral("TriggeredSourceController")};
    if (!kControllers.contains(spec.newController)) {
        reasons.append(QStringLiteral("newController:") + spec.newController);
    }
    // GAINCONTROL-DURATION: `LoseControl$ LeavesPlay / LoseControl / Untap` ends with the source (the permanent that
    // made the effect). Other durations (until the end of your next turn, end of combat, a static's check) stay manual.
    if (spec.staticCommandCheck) {
        reasons.append(QStringLiteral("loseControl:StaticCommandCheck"));
    } else if (spec.duration == ControlSpec::Duration::NextTurn) {
        reasons.append(QStringLiteral("duration:GainControl"));
    }
    if ((spec.endOfTurn || spec.untilNextTurnEnd) && spec.loseControl.size() > 1) {
        reasons.append(QStringLiteral("loseControl:combined"));
    }
    if (!spec.addKeywords.isEmpty() && !spec.endOfTurn) {
        reasons.append(QStringLiteral("param:GainControl.AddKWs"));
    }
    // Several permanents each change control. One card can't be handed to several players.
    const int targetMax = spec.targetMax < 0 ? 1 : spec.targetMax; // -1: not written
    if (targetMax < 1 || spec.targetMin > targetMax || (spec.controllerIsTarget && targetMax > 1)) {
        reasons.append(QStringLiteral("targets:many"));
    }
    reasons.removeDuplicates();
    return reasons;
}

/// EXCHANGE-CONTROL: two permanents swap controllers: `Defined$` (the source) and one target, or two targets. Reads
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

} // namespace

void registerGainControlChecks(EffectRegistry &registry)
{
    EffectCheck check;
    check.check = [](const ScriptAbility &ability, bool playerChosen) {
        return checkGainControl(ability, playerChosen, nullptr);
    };
    check.checkWithSvars = checkGainControl;
    check.changesBoard = true;
    registry.add(QStringLiteral("GainControl"), check);
    // GainControlVariant (CTRL-S1a): the same shape, read and checked identically; ControlSpec::parse tells the two
    // apart only to keep the api they were written with.
    registry.add(QStringLiteral("GainControlVariant"), check);
    EffectCheck exchange;
    exchange.check = checkExchangeControl;
    exchange.changesBoard = true;
    registry.add(QStringLiteral("ExchangeControl"), exchange);
}

} // namespace rules
