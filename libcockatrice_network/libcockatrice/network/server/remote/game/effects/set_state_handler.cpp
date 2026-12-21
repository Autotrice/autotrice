// SetState (Transform, Flip, TurnFaceDown and TurnFaceUp) and Meld: the resolve side. The support side is
// libcockatrice/rules/effects/set_state.cpp.
// A transform or flip sets the permanent's AttrActiveFace to the other face of its own script, the same thing the
// flip button does by hand. Turning face down is the ordinary Command_FlipCard, without a cost. A Meld exiles the
// other half (kept as exiled with the source) and shows the meld face on the source (CR 712.4). Generic over every
// card: it reads the script's faces and never a card name.

#include "../../server_response_containers.h"
#include "../defined_resolver.h"
#include "../effect_handler.h"
#include "../effect_support.h"
#include "../server_card.h"
#include "../server_cardzone.h"
#include "../server_effect_statics.h"
#include "../server_eval_cache.h"
#include "../server_game.h"
#include "../server_gap_recorder.h"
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
// Undo data of a Meld's exiled-with record: the EffectStatic id to drop.
const QString kExileLinkId = QStringLiteral("exileLinkId");
// Undo data of an UnlockDoor step: the door lists before and after, and the active face when the step moved it.
const QString kUnlockDoors = QStringLiteral("unlockDoors");
const QString kDoorFaceBefore = QStringLiteral("doorFaceBefore");
const QString kDoorFaceAfter = QStringLiteral("doorFaceAfter");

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

/// MELD (#2067): exiles the other half and shows the meld face on the source (CR 712.4). The exiled card
/// stays linked to the source as exiled with it. One effect, so one undo unit: the face is put back, the link is
/// dropped and the exiled half returns with its state, in that order.
class MeldEffect : public PlannedEffect
{
public:
    MeldEffect(Server_Game *_game,
               Server_Player *_controller,
               Server_Card *_source,
               Server_Card *_other,
               QString _meldFace)
        : game(_game), controller(_controller), source(_source), other(_other), meldFace(std::move(_meldFace))
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        Server_CardZone *table = controller->getZones().value(ZoneNames::TABLE);
        Server_CardZone *exile = controller->getZones().value(ZoneNames::EXILE);
        if (!table || !exile || table->getCard(source->getId()) != source || table->getCard(other->getId()) != other ||
            source->getFaceDown() || other->getFaceDown()) {
            return; // the board changed since the plan: nothing is done
        }
        // The other half leaves for exile as one LeaveBattlefield step, so undo restores its state and place.
        ResolveUndoStep leave;
        leave.kind = ResolveUndoStep::LeaveBattlefield;
        leave.leftBattlefield.append(effectsupport::snapshotCard(other, controller->getPlayerId(),
                                                                 controller->getPlayerId(), ZoneNames::EXILE, 0));
        for (Server_Card *attached : other->getAttachedCards()) {
            if (attached->getZone() && attached->getZone()->getPlayer()) {
                leave.detachedAttachments.append({attached->getZone()->getPlayer()->getPlayerId(), attached->getId(),
                                                  controller->getPlayerId(), other->getId()});
            }
        }
        effectsupport::moveCards(ges, controller, table, {other}, exile, 0);
        ResolveSnapshotCard &snap = leave.leftBattlefield.last();
        if (!snap.wasToken) {
            snap.movedCardId = other->getId();
        }
        undoSteps.append(leave);
        // The source is the card the other half was exiled with (Defined$ ExiledWith reads it).
        EffectStatic entry;
        entry.controllerId = controller->getPlayerId();
        entry.sourcePlayerId = controller->getPlayerId();
        entry.sourceCardId = source->getId();
        entry.sourceCard = source;
        entry.exiledWith = true;
        entry.sourceZoneChanges = source->getZoneChanges();
        entry.duration = serverrules::Duration::permanent();
        entry.remembered.append({other, other->getId(), ZoneNames::EXILE});
        ResolveUndoStep record;
        record.kind = ResolveUndoStep::Handler;
        record.handler = kFamily;
        record.playerId = controller->getPlayerId();
        record.data.insert(kExileLinkId, game->addEffectStatic(entry));
        undoSteps.append(record);
        // The meld face, with the same undo data as a transform's face change.
        ResolveUndoStep face;
        face.kind = ResolveUndoStep::Handler;
        face.handler = kFamily;
        face.playerId = controller->getPlayerId();
        face.cardId = source->getId();
        face.data.insert(QStringLiteral("before"), source->getActiveFace());
        face.data.insert(QStringLiteral("after"), meldFace);
        if (controller->setCardAttrHelper(ges, face.playerId, ZoneNames::TABLE, face.cardId, AttrActiveFace,
                                          meldFace) == Response::RespOk) {
            undoSteps.append(face);
        }
    }

private:
    Server_Game *game;
    Server_Player *controller;
    Server_Card *source;
    Server_Card *other;
    QString meldFace;
};

/// Unlocks or locks one door of a Room (CR 709.5): the door list on the permanent changes, the active face moves to
/// the door the change leaves showing, and the game notes the DoorUnlocked (and FullyUnlock) events. Undo puts both
/// the list and the face back.
class UnlockDoorEffect : public PlannedEffect
{
public:
    UnlockDoorEffect(Server_AbstractPlayer *_controller, Server_Card *_card, QStringList _before, QStringList _after)
        : controller(_controller), card(_card), before(std::move(_before)), after(std::move(_after))
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        Server_CardZone *table = controller->getZones().value(ZoneNames::TABLE);
        if (!table || table->getCard(card->getId()) != card || card->getUnlockedDoors() != before) {
            return;
        }
        // The evaluated half and its trigger lines come from the active face, so it follows the door that changed: the
        // door just unlocked, or the one still unlocked after a lock.
        const QString faceBefore = card->getActiveFace();
        const QString faceAfter = faceAfterChange(faceBefore);
        ResolveUndoStep step;
        step.kind = ResolveUndoStep::Handler;
        step.handler = kFamily;
        step.playerId = controller->getPlayerId();
        step.cardId = card->getId();
        step.data.insert(kUnlockDoors, true);
        step.data.insert(QStringLiteral("before"), before);
        step.data.insert(QStringLiteral("after"), after);
        if (!faceAfter.isEmpty() && faceAfter != faceBefore) {
            if (controller->setCardAttrHelper(ges, step.playerId, ZoneNames::TABLE, step.cardId, AttrActiveFace,
                                              faceAfter) != Response::RespOk) {
                return;
            }
            step.data.insert(kDoorFaceBefore, faceBefore);
            step.data.insert(kDoorFaceAfter, faceAfter);
        }
        card->setUnlockedDoors(after);
        serverrules::invalidateActiveEvalCache(controller->getGame());
        Server_Game *game = controller->getGame();
        for (const QString &door : after) {
            if (!before.contains(door)) {
                game->noteCardEvent(rules::TriggerSpec::Event::DoorUnlocked, card);
            }
        }
        if (before.size() < 2 && after.size() >= 2) {
            game->noteCardEvent(rules::TriggerSpec::Event::FullyUnlock, card); // CR 709.5i
        }
        undoSteps.append(step);
    }

private:
    /// The face the Room shows after this change: the newly unlocked door, else the remaining unlocked door when the
    /// locked one was showing, else the face that was already up.
    QString faceAfterChange(const QString &faceBefore) const
    {
        for (const QString &door : after) {
            if (!before.contains(door)) {
                return door;
            }
        }
        for (const QString &door : before) {
            if (!after.contains(door)) {
                return after.contains(faceBefore) ? faceBefore : after.value(0);
            }
        }
        return faceBefore;
    }

    Server_AbstractPlayer *controller;
    Server_Card *card;
    QStringList before;
    QStringList after;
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
        return {QStringLiteral("SetState"), QStringLiteral("Meld"), QStringLiteral("UnlockDoor")};
    }

    QString plan(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const override
    {
        if (link.api == QLatin1String("UnlockDoor")) {
            return planUnlockDoor(link, ctx, out);
        }
        rules::SetStateSpec spec;
        const bool parsed = rules::SetStateSpec::parseAbility(nullptr, link, spec);
        // The resolver has already measured a ConditionCheckSVar$ gate; a link that reaches here passed it.
        spec.reasons.removeAll(QStringLiteral("condition:CheckSVar"));
        if (parsed && spec.mode == rules::SetStateSpec::Meld) {
            return planMeld(link, spec, ctx, out);
        }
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
        if (step.data.contains(kExileLinkId)) {
            return {}; // the exiled-with record of a meld already taken back leaves nothing to check
        }
        if (step.data.contains(kUnlockDoors)) {
            Server_Player *p = findLivePlayer(game, step.playerId);
            Server_CardZone *table = p ? p->getZones().value(ZoneNames::TABLE) : nullptr;
            const Server_Card *permanent = table ? table->getCard(step.cardId) : nullptr;
            if (!permanent) {
                return QStringLiteral("the Room is no longer on the battlefield");
            }
            if (permanent->getUnlockedDoors() != step.data.value(QStringLiteral("after")).toStringList()) {
                return QStringLiteral("%1's doors have changed since the resolve").arg(nameOf(permanent));
            }
            if (step.data.contains(kDoorFaceBefore) &&
                permanent->getActiveFace() != step.data.value(kDoorFaceAfter).toString()) {
                return QStringLiteral("%1 has been turned over since the resolve").arg(nameOf(permanent));
            }
            return {};
        }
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
        if (step.data.contains(kExileLinkId)) {
            game->removeEffectStaticById(step.data.value(kExileLinkId).toInt());
            return;
        }
        Server_Player *p = findLivePlayer(game, step.playerId);
        if (step.data.contains(kUnlockDoors)) {
            Server_CardZone *table = p ? p->getZones().value(ZoneNames::TABLE) : nullptr;
            if (Server_Card *permanent = table ? table->getCard(step.cardId) : nullptr) {
                permanent->setUnlockedDoors(step.data.value(QStringLiteral("before")).toStringList());
                serverrules::invalidateActiveEvalCache(game);
                if (step.data.contains(kDoorFaceBefore)) {
                    p->setCardAttrHelper(ges, step.playerId, ZoneNames::TABLE, step.cardId, AttrActiveFace,
                                         step.data.value(kDoorFaceBefore).toString());
                }
            }
            return;
        }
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
    /// UnlockDoor: unlocks or locks one door of a target Room (CR 709.5). A Room on the battlefield has one
    /// unlocked door; unlocking opens the other half, locking closes the second one again.
    static QString planUnlockDoor(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out)
    {
        if (!ctx.caster) {
            return QStringLiteral("nobody is changing the doors; resolve it by hand");
        }
        bool targetMin0 = false;
        link.param(QStringLiteral("TargetMin")).trimmed().toInt(&targetMin0);
        if (!ctx.targetCard && targetMin0) {
            return {}; // an optional target that wasn't taken: nothing to unlock
        }
        Server_Card *card = ctx.targetCard;
        Server_CardZone *table = card ? card->getZone() : nullptr;
        if (!card || !table || table->getName() != ZoneNames::TABLE) {
            return QStringLiteral("UnlockDoor needs a permanent on the battlefield as its target");
        }
        if (ctx.isLeaving && ctx.isLeaving(card)) {
            return QStringLiteral("%1 is leaving the battlefield; change its doors by hand").arg(nameOf(card));
        }
        if (card->getFaceDown() || !card->getCopyOf().isEmpty() || !card->getTokenScript().isEmpty()) {
            return QStringLiteral("%1 is face down, a token or a copy; change its doors by hand").arg(nameOf(card));
        }
        if (!ctx.library) {
            return QStringLiteral("no card scripts; change the doors by hand");
        }
        const auto lookup = ctx.library->find(card->getName());
        if (!lookup || !lookup.script->isSplit()) {
            return QStringLiteral("%1 is not a Room the server can read").arg(nameOf(card));
        }
        const rules::FaceLayout layout = rules::FaceLayout::of(*lookup.script);
        if (layout.faceNames.size() != 2) {
            return QStringLiteral("%1 does not have two doors").arg(nameOf(card));
        }
        QString mode = link.param(QStringLiteral("Mode")).trimmed();
        if (mode == QLatin1String("LockOrUnlock")) {
            PromptSpec spec;
            spec.kind = PromptSpec::PickMode;
            spec.responderId = ctx.caster->getPlayerId();
            spec.min = 1;
            spec.max = 1;
            spec.text = QStringLiteral("Lock or unlock a door of %1?").arg(nameOf(card));
            spec.options = {{QStringLiteral("unlock"), QStringLiteral("Unlock a door")},
                            {QStringLiteral("lock"), QStringLiteral("Lock a door")}};
            QStringList keys;
            if (!ctx.ask(spec, keys)) {
                return {};
            }
            mode = keys.value(0) == QLatin1String("lock") ? QStringLiteral("Lock") : QStringLiteral("Unlock");
        }
        QStringList before = card->getUnlockedDoors();
        QStringList after = before;
        if (mode == QLatin1String("Unlock")) {
            for (const QString &face : layout.faceNames) {
                if (!after.contains(face)) {
                    after.append(face);
                    break;
                }
            }
        } else if (mode == QLatin1String("Lock")) {
            if (after.size() >= 2) {
                after.removeLast();
            }
        } else {
            return QStringLiteral("this door change is done by hand");
        }
        if (after == before) {
            return {};
        }
        out.effects.append(std::make_shared<UnlockDoorEffect>(ctx.caster, card, before, after));
        return {};
    }

    /// MELD (#2067): only when both named halves are on the activator's battlefield and the source can show the meld
    /// face. Anything else is refused with a gap reason rather than automated wrongly.
    static QString planMeld(const rules::ScriptAbility &link,
                            const rules::SetStateSpec &spec,
                            const EffectPlanContext &ctx,
                            EffectPlan &out)
    {
        const QString cardName = ctx.sourcePermanent ? nameOf(ctx.sourcePermanent)
                                 : ctx.spell         ? nameOf(ctx.spell)
                                                     : spec.meldName;
        const auto refuse = [&](const QString &why) {
            gaplog::recordGap(ctx.game, QStringLiteral("refused:resolve"), cardName, {}, link.api, why,
                              QStringLiteral("resolve"));
            return why;
        };
        if (!spec.isSupported()) {
            return refuse(QStringLiteral("this meld is done by hand"));
        }
        Server_Card *source = ctx.sourcePermanent;
        Server_CardZone *table = source ? source->getZone() : nullptr;
        if (!source || !table || table->getName() != ZoneNames::TABLE || !ctx.caster ||
            table->getPlayer() != ctx.caster) {
            return refuse(
                QStringLiteral("the melding permanent is not on the battlefield under its activator's control"));
        }
        if (source->getFaceDown()) {
            return refuse(QStringLiteral("%1 is face down; meld it by hand").arg(cardName));
        }
        if (!ctx.library) {
            return refuse(QStringLiteral("this meld is done by hand"));
        }
        const auto lookup = ctx.library->find(source->getName());
        if (!lookup) {
            return refuse(QStringLiteral("no card script for %1").arg(cardName));
        }
        const rules::FaceLayout layout = rules::FaceLayout::of(*lookup.script);
        if (!layout.meld || lookup.script->faceIndex(spec.meldName) < 0) {
            // The meld face is not on the resolving source: there is nothing to turn it into.
            return refuse(QStringLiteral("%1 has no meld face %2; meld it by hand").arg(cardName, spec.meldName));
        }
        const auto folded = [](const QString &name) { return rules::CardScriptLibrary::foldName(name); };
        const QString sourceName = folded(source->getName());
        QString otherName;
        if (folded(spec.meldPrimary) == sourceName) {
            otherName = spec.meldSecondary;
        } else if (folded(spec.meldSecondary) == sourceName) {
            otherName = spec.meldPrimary;
        } else {
            return refuse(QStringLiteral("%1 is not one of the meld pair; meld it by hand").arg(cardName));
        }
        Server_Card *other = nullptr;
        bool controlledElsewhere = false;
        for (Server_Player *player : ctx.players) {
            Server_CardZone *each = player->getZones().value(ZoneNames::TABLE);
            for (Server_Card *card : each ? each->getCards() : QList<Server_Card *>()) {
                if (card == source || folded(card->getName()) != folded(otherName)) {
                    continue;
                }
                if (player != ctx.caster) {
                    controlledElsewhere = true;
                    continue;
                }
                other = card;
            }
        }
        if (!other) {
            return refuse(controlledElsewhere
                              ? QStringLiteral("%1 is controlled by another player; meld by hand").arg(otherName)
                              : QStringLiteral("%1 is not on the battlefield; meld by hand").arg(otherName));
        }
        if (other->getFaceDown()) {
            return refuse(QStringLiteral("%1 is face down; meld by hand").arg(otherName));
        }
        out.effects.append(std::make_shared<MeldEffect>(ctx.game, ctx.caster, source, other, spec.meldName));
        return {};
    }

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
