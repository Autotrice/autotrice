// SetState (Transform, Flip, TurnFaceDown and TurnFaceUp): the resolve side. The support side is
// libcockatrice/rules/effects/set_state.cpp.
// A transform or flip sets the permanent's AttrActiveFace to the other face of its own script, the same thing the
// flip button does by hand. Turning face down is the ordinary Command_FlipCard, without a cost. Generic over every
// card: it reads the script's faces and never a card name.

#include "../../server_response_containers.h"
#include "../defined_resolver.h"
#include "../effect_handler.h"
#include "../server_card.h"
#include "../server_cardzone.h"
#include "../server_game.h"
#include "../server_player.h"
#include "../server_rules_support.h"

#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_flip_card.pb.h>
#include <libcockatrice/protocol/pb/event_flip_card.pb.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/defined_spec.h>
#include <libcockatrice/rules/set_state_spec.h>
#include <libcockatrice/utility/zone_names.h>

using effecthandlers::findLivePlayer;
using effecthandlers::nameOf;

namespace
{

const QString kFamily = QStringLiteral("SetState");

// Undo data of a TurnFaceDown step. A step without kTurnedDown is a change of the active face.
const QString kTurnedDown = QStringLiteral("turnedDown");
const QString kTurnedUp = QStringLiteral("turnedUp");
const QString kPtOverride = QStringLiteral("ptOverride");
const QString kManualPower = QStringLiteral("manualPowerDelta");
const QString kManualToughness = QStringLiteral("manualToughnessDelta");

/// Shows the other face of the permanent. The face is worked out when this runs, so two links that name the same
/// permanent turn it twice. Undo restores the face that was up, and is refused once the face has changed again.
class SetStateEffect : public PlannedEffect
{
public:
    SetStateEffect(Server_AbstractPlayer *_controller, Server_Card *_card, QStringList _faceNames, bool _flip)
        : controller(_controller), card(_card), faceNames(std::move(_faceNames)), flip(_flip)
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        Server_CardZone *table = controller->getZones().value(ZoneNames::TABLE);
        if (!table || table->getCard(card->getId()) != card || card->getFaceDown()) {
            return;
        }
        int current = faceNames.indexOf(card->getActiveFace());
        if (current < 0) {
            current = qMax(0, int(faceNames.indexOf(card->getName())));
        }
        if (flip && current == 1) {
            return; // a flipped card stays flipped
        }
        const QString next = faceNames.at(1 - current);
        const QString faceBefore = card->getActiveFace();
        ResolveUndoStep undoStep;
        undoStep.kind = ResolveUndoStep::Handler;
        undoStep.handler = kFamily;
        undoStep.playerId = controller->getPlayerId();
        undoStep.cardId = card->getId();
        undoStep.data.insert(QStringLiteral("before"), card->getActiveFace());
        undoStep.data.insert(QStringLiteral("after"), next);
        if (controller->setCardAttrHelper(ges, undoStep.playerId, ZoneNames::TABLE, undoStep.cardId, AttrActiveFace,
                                          next) == Response::RespOk) {
            undoSteps.append(undoStep);
            if (!flip) {
                controller->getGame()->noteTransformed(card, faceBefore);
            }
        }
    }

private:
    Server_AbstractPlayer *controller;
    Server_Card *card;
    QStringList faceNames;
    bool flip;
};

/// Turns a face-up permanent face down (CR 708.2a: a 2/2 creature with no text). Counters, attachments, damage and
/// combat stay. A permanent that is face down by the time this runs is left alone.
class TurnFaceDownEffect : public PlannedEffect
{
public:
    TurnFaceDownEffect(Server_AbstractPlayer *_controller, Server_Card *_card) : controller(_controller), card(_card)
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        Server_CardZone *table = controller->getZones().value(ZoneNames::TABLE);
        if (!table || table->getCard(card->getId()) != card || card->getFaceDown()) {
            return;
        }
        ResolveUndoStep undoStep;
        undoStep.kind = ResolveUndoStep::Handler;
        undoStep.handler = kFamily;
        undoStep.playerId = controller->getPlayerId();
        undoStep.cardId = card->getId();
        undoStep.data.insert(kTurnedDown, true);
        if (card->getPtOverride()) {
            undoStep.data.insert(kPtOverride, card->getPT());
        }
        // Always kept, zero too, so undo puts back exactly what the card had.
        undoStep.data.insert(kManualPower, card->getManualPowerDelta());
        undoStep.data.insert(kManualToughness, card->getManualToughnessDelta());
        Command_FlipCard cmd;
        cmd.set_zone(ZoneNames::TABLE);
        cmd.set_card_id(card->getId());
        cmd.set_face_down(true);
        ResponseContainer rc(-1);
        if (controller->cmdFlipCard(cmd, rc, ges) == Response::RespOk) {
            // A P/T the player typed belonged to the face that is now hidden: the P/T is recomputed as a 2/2.
            card->setPtOverride(false);
            undoSteps.append(undoStep);
        }
    }

private:
    Server_AbstractPlayer *controller;
    Server_Card *card;
};

/// Turns a face-down permanent face up for no cost (the ordinary Command_FlipCard, so TurnFaceUp triggers fire). A
/// permanent that is face up by the time this runs is left alone.
class TurnFaceUpEffect : public PlannedEffect
{
public:
    TurnFaceUpEffect(Server_AbstractPlayer *_controller, Server_Card *_card) : controller(_controller), card(_card)
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        Server_CardZone *table = controller->getZones().value(ZoneNames::TABLE);
        if (!table || table->getCard(card->getId()) != card || !card->getFaceDown()) {
            return;
        }
        ResolveUndoStep undoStep;
        undoStep.kind = ResolveUndoStep::Handler;
        undoStep.handler = kFamily;
        undoStep.playerId = controller->getPlayerId();
        undoStep.cardId = card->getId();
        undoStep.data.insert(kTurnedUp, true);
        if (card->getPtOverride()) {
            undoStep.data.insert(kPtOverride, card->getPT());
        }
        // Always kept, zero too, so undo puts back exactly what the card had.
        undoStep.data.insert(kManualPower, card->getManualPowerDelta());
        undoStep.data.insert(kManualToughness, card->getManualToughnessDelta());
        Command_FlipCard cmd;
        cmd.set_zone(ZoneNames::TABLE);
        cmd.set_card_id(card->getId());
        cmd.set_face_down(false);
        ResponseContainer rc(-1);
        if (controller->cmdFlipCard(cmd, rc, ges) == Response::RespOk) {
            undoSteps.append(undoStep);
        }
    }

private:
    Server_AbstractPlayer *controller;
    Server_Card *card;
};

class SetStateHandler : public EffectHandler
{
public:
    QString family() const override
    {
        return kFamily;
    }

    QStringList apis() const override
    {
        return {QStringLiteral("SetState")};
    }

    QString plan(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const override
    {
        rules::SetStateSpec spec;
        const bool parsed = rules::SetStateSpec::parseAbility(nullptr, link, spec);
        // The resolver has already measured a ConditionCheckSVar$ gate; a link that reaches here passed it.
        spec.reasons.removeAll(QStringLiteral("condition:CheckSVar"));
        const bool turnDown = spec.mode == rules::SetStateSpec::TurnFaceDown;
        const bool turnUp = spec.mode == rules::SetStateSpec::TurnFaceUp;
        if (!parsed || !spec.isSupported() ||
            (spec.mode != rules::SetStateSpec::Transform && spec.mode != rules::SetStateSpec::Flip && !turnDown &&
             !turnUp) ||
            (turnDown && spec.target == rules::SetStateSpec::Other)) {
            return QStringLiteral("this change of state is done by hand");
        }
        QList<EffectTarget> subjects;
        if (spec.target == rules::SetStateSpec::Other ||
            (spec.target == rules::SetStateSpec::Targeted && spec.validTgts.isEmpty())) {
            // TARGETS-NONE-2: Defined$ Targeted / Enchanted / Equipped / Remembered, read by the shared resolver.
            if (const QString reason = definedresolver::resolveCards(rules::DefinedSpec::parse(spec.defined), ctx,
                                                                     ZoneNames::TABLE, subjects);
                !reason.isEmpty()) {
                return reason;
            }
            if (subjects.isEmpty()) {
                return {}; // nothing remembered: nothing to turn over
            }
        } else if (spec.target == rules::SetStateSpec::Targeted) {
            if (!ctx.targeted || !ctx.targetCard || ctx.targetZone != ZoneNames::TABLE) {
                return QStringLiteral("this effect needs a permanent as its target");
            }
            subjects.append({nullptr, ctx.targetCard, ctx.targetController});
        } else {
            Server_Card *self = ctx.sourcePermanent;
            if (!self || !self->getZone() || self->getZone()->getName() != ZoneNames::TABLE) {
                return QStringLiteral("the permanent to turn over is not on the battlefield; do it by hand");
            }
            subjects.append({nullptr, self, qobject_cast<Server_Player *>(self->getZone()->getPlayer())});
        }
        QList<std::shared_ptr<PlannedEffect>> planned;
        for (const EffectTarget &subject : subjects) {
            Server_Card *card = subject.card;
            Server_AbstractPlayer *controller = subject.controller;
            if (turnDown && card->getFaceDown()) {
                continue; // already face down: nothing to do
            }
            // A card an earlier link puts onto the battlefield is still where it was: it may enter face down, and the
            // turn-up step itself leaves it alone if it comes in face up.
            const bool entering = ctx.remembered && ctx.remembered->enteringBattlefield.contains(card);
            if (turnUp && !card->getFaceDown() && !entering) {
                continue; // already face up: nothing to do
            }
            if (!controller || (ctx.isLeaving && ctx.isLeaving(card))) {
                return QStringLiteral("%1 is leaving the battlefield; turn it over by hand").arg(nameOf(card));
            }
            if ((card->getFaceDown() && !turnUp) || card->getDestroyOnZoneChange() ||
                !card->getTokenScript().isEmpty() || card->isOfferedTrigger()) {
                return QStringLiteral("%1 is face down, a token or a copy; turn it over by hand").arg(nameOf(card));
            }
            if (turnUp) {
                planned.append(std::make_shared<TurnFaceUpEffect>(controller, card));
                continue;
            }
            const auto lookup = ctx.library->find(card->getName());
            if (!lookup) {
                return QStringLiteral("no card script for %1").arg(nameOf(card));
            }
            const rules::FaceLayout layout = rules::FaceLayout::of(*lookup.script);
            if (turnDown) {
                if (!card->getCopyOf().isEmpty()) {
                    return QStringLiteral("%1 is a copy; turn it over by hand").arg(nameOf(card));
                }
                // A double-faced permanent can't be turned face down (CR 712.16); other two-part cards stay manual.
                if (lookup.script->faces.size() != 1) {
                    return QStringLiteral("%1 has more than one face; do it by hand").arg(nameOf(card));
                }
                planned.append(std::make_shared<TurnFaceDownEffect>(controller, card));
                continue;
            }
            const bool flip = spec.mode == rules::SetStateSpec::Flip;
            if (flip ? !layout.flip : !layout.doubleFaced) {
                return QStringLiteral("%1 has no other face to turn to; do it by hand").arg(nameOf(card));
            }
            planned.append(std::make_shared<SetStateEffect>(controller, card, layout.faceNames, flip));
        }
        for (const auto &effect : planned) {
            out.effects.append(effect);
        }
        return {};
    }

    QString checkUndo(Server_Game *game, const ResolveUndoStep &step) const override
    {
        Server_Player *p = findLivePlayer(game, step.playerId);
        Server_CardZone *table = p ? p->getZones().value(ZoneNames::TABLE) : nullptr;
        const Server_Card *permanent = table ? table->getCard(step.cardId) : nullptr;
        if (!permanent) {
            if (step.data.contains(kTurnedUp)) {
                return QStringLiteral("a permanent that was turned face up is no longer on the battlefield");
            }
            return step.data.contains(kTurnedDown)
                       ? QStringLiteral("a permanent that was turned face down is no longer on the battlefield")
                       : QStringLiteral("a transformed permanent is no longer on the battlefield");
        }
        if (step.data.contains(kTurnedUp)) {
            return permanent->getFaceDown()
                       ? QStringLiteral("%1 has been turned face down since the resolve").arg(nameOf(permanent))
                       : QString();
        }
        if (step.data.contains(kTurnedDown)) {
            return permanent->getFaceDown()
                       ? QString()
                       : QStringLiteral("%1 has been turned face up since the resolve").arg(nameOf(permanent));
        }
        if (permanent->getActiveFace() != step.data.value(QStringLiteral("after")).toString()) {
            return QStringLiteral("%1 has been turned over since the resolve").arg(nameOf(permanent));
        }
        return {};
    }

    void undo(Server_Game *game, const ResolveUndoStep &step, GameEventStorage &ges) const override
    {
        Server_Player *p = findLivePlayer(game, step.playerId);
        if (step.data.contains(kTurnedUp)) {
            undoTurnFaceUp(p, step, ges);
            return;
        }
        if (step.data.contains(kTurnedDown)) {
            undoTurnFaceDown(p, step, ges);
            return;
        }
        p->setCardAttrHelper(ges, step.playerId, ZoneNames::TABLE, step.cardId, AttrActiveFace,
                             step.data.value(QStringLiteral("before")).toString());
    }

private:
    /// Hides the permanent again as if it had never been turned up (no trigger).
    static void undoTurnFaceUp(Server_Player *p, const ResolveUndoStep &step, GameEventStorage &ges)
    {
        Server_Card *card = p->getZones().value(ZoneNames::TABLE)->getCard(step.cardId);
        card->setFaceDown(true);
        Event_FlipCard event;
        event.set_zone_name(ZoneNames::TABLE);
        event.set_card_id(card->getId());
        event.set_face_down(true);
        ges.enqueueGameEvent(event, step.playerId);
        if (step.data.contains(kPtOverride)) {
            p->setCardAttrHelper(ges, step.playerId, ZoneNames::TABLE, step.cardId, AttrPT,
                                 step.data.value(kPtOverride).toString());
            card->setPtOverride(true);
        }
        if (step.data.contains(kManualPower)) {
            card->setManualPtDelta(step.data.value(kManualPower).toInt(), step.data.value(kManualToughness).toInt());
        }
    }

    /// Shows the face again as if it had never been hidden. Not through cmdFlipCard: that is a permanent being turned
    /// face up, which triggers abilities.
    static void undoTurnFaceDown(Server_Player *p, const ResolveUndoStep &step, GameEventStorage &ges)
    {
        Server_Card *card = p->getZones().value(ZoneNames::TABLE)->getCard(step.cardId);
        card->setFaceDown(false);
        Event_FlipCard event;
        event.set_zone_name(ZoneNames::TABLE);
        event.set_card_id(card->getId());
        event.set_card_name(card->getName().toStdString());
        event.set_card_provider_id(card->getProviderId().toStdString());
        if (!card->getFoil().isEmpty()) {
            event.set_card_foil(card->getFoil().toStdString());
        }
        event.set_face_down(false);
        ges.enqueueGameEvent(event, step.playerId);
        if (!card->getActiveFace().isEmpty()) {
            p->setCardAttrHelper(ges, step.playerId, ZoneNames::TABLE, step.cardId, AttrActiveFace,
                                 card->getActiveFace());
        }
        if (step.data.contains(kPtOverride)) {
            p->setCardAttrHelper(ges, step.playerId, ZoneNames::TABLE, step.cardId, AttrPT,
                                 step.data.value(kPtOverride).toString());
            card->setPtOverride(true);
        }
        if (step.data.contains(kManualPower)) {
            card->setManualPtDelta(step.data.value(kManualPower).toInt(), step.data.value(kManualToughness).toInt());
        }
    }
};

} // namespace

std::shared_ptr<const EffectHandler> effecthandlers::makeSetStateHandler()
{
    return std::make_shared<SetStateHandler>();
}
