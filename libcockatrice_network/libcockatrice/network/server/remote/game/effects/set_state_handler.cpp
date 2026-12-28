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
#include "../server_cant_actions.h"
#include "../server_card.h"
#include "../server_card_effects.h"
#include "../server_cardzone.h"
#include "../server_combat.h"
#include "../server_effect_statics.h"
#include "../server_eval_cache.h"
#include "../server_exile_links.h"
#include "../server_game.h"
#include "../server_gap_recorder.h"
#include "../server_mutators.h"
#include "../server_player.h"
#include "../server_prompt.h"
#include "../server_rules_support.h"
#include "../undo_entries.h"
#include "replacement_body.h"

#include <QRegularExpression>
#include <array>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_flip_card.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/event_flip_card.pb.h>
#include <libcockatrice/rules/branch_spec.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/defined_spec.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/rules/set_state_spec.h>
#include <libcockatrice/utility/zone_names.h>

using effecthandlers::findLivePlayer;
using effecthandlers::nameOf;

namespace
{

const QString kFamily = QStringLiteral("SetState");

// Undo data of a TurnFaceDown step. A step without kTurnedDown is a change of the active face.
const QString kTurnUpStage = QStringLiteral("TurnUpStage");
const QString kTurnUpCtrl = QStringLiteral("TurnUpCtrl");
const QString kTurnedDown = QStringLiteral("turnedDown");
const QString kTurnedUp = QStringLiteral("turnedUp");
const QString kExileTurnedUp = QStringLiteral("exileTurnedUp");
const QString kTurnUpCounters = QStringLiteral("turnUpCounters");
const QString kPtOverride = QStringLiteral("ptOverride");
const QString kManualPower = QStringLiteral("manualPowerDelta");
const QString kManualToughness = QStringLiteral("manualToughnessDelta");
// Undo data of a Meld's exiled-with record: the EffectStatic id to drop.
const QString kExileLinkId = QStringLiteral("exileLinkId");
// Undo data of a Meld's return of the melded permanent from exile, and of a melded half following it.
const QString kMeldReturned = QStringLiteral("meldReturned");
const QString kMeldFollowed = QStringLiteral("meldFollowed");
// Undo data of an UnlockDoor step: the door lists before and after, and the active face when the step moved it.
const QString kUnlockDoors = QStringLiteral("unlockDoors");
const QString kDoorFaceBefore = QStringLiteral("doorFaceBefore");
const QString kDoorFaceAfter = QStringLiteral("doorFaceAfter");
const QString kCopyOf = QStringLiteral("copyOf"); // the copy that ended as the permanent was turned face down
const QString kCopyMods = QStringLiteral("copyMods");
const QString kCopyNote = QStringLiteral("copyNote");
const QString kCopyBefore = QStringLiteral("copyBefore");
const QString kCopyBeforeMods = QStringLiteral("copyBeforeMods");
const QString kCopyBeforeNote = QStringLiteral("copyBeforeNote");
const QString kCopyDuration = QStringLiteral("copyDuration");

/// A copy that lasts until the permanent is turned face down (Vesuvan Shapeshifter).
bool copyEndsFaceDown(const Server_Card *card)
{
    return card->isTempCopy() && card->getTempCopyDuration().kind == serverrules::Duration::Kind::UntilFaceDown;
}

/// `FaceDownSetType$` beyond the face-down "Creature": the types the set-types buff adds (empty when there are none).
QStringList faceDownSetTypes(const rules::SetStateSpec &spec)
{
    for (const QString &type : spec.faceDownSetType) {
        if (type != QLatin1String("Creature")) {
            return spec.faceDownSetType;
        }
    }
    return {};
}

/// `RevealFirst$ True`: shows a face-down permanent's card to every player. Nothing moves, so there is nothing to
/// undo.
class RevealCardEffect : public PlannedEffect
{
public:
    RevealCardEffect(Server_AbstractPlayer *_controller, Server_Card *_card) : controller(_controller), card(_card)
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> & /*undoSteps*/) override
    {
        Server_CardZone *table = controller->getZones().value(ZoneNames::TABLE);
        if (!table || table->getCard(card->getId()) != card) {
            return; // it left the battlefield since the plan
        }
        controller->revealCards(table, {card}, {card->getId()}, false, -1, false, ges);
    }

private:
    Server_AbstractPlayer *controller;
    Server_Card *card;
};

/// Tells the players why one of several targets was left as it is.
class SkippedNoticeEffect : public PlannedEffect
{
public:
    SkippedNoticeEffect(Server_Player *_caster, Server_Card *_card, QString _reason)
        : caster(_caster), card(_card), reason(std::move(_reason))
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> & /*undoSteps*/) override
    {
        if (caster) {
            effecthandlers::emitManualEnterNotice(ges, caster->getPlayerId(), card, reason);
        }
    }

private:
    Server_Player *caster;
    Server_Card *card;
    QString reason;
};

/// Shows the other face of the permanent. The face is worked out when this runs, so two links that name the same
/// permanent turn it twice. Undo restores the face that was up, and is refused once the face has changed again.
class SetStateEffect : public PlannedEffect
{
public:
    /// @p _specializedFace names the face a Specialize turns the permanent to (empty for a transform or flip).
    SetStateEffect(Server_AbstractPlayer *_controller,
                   Server_Card *_card,
                   QStringList _faceNames,
                   bool _flip,
                   QString _specializedFace = {})
        : controller(_controller), card(_card), faceNames(std::move(_faceNames)), flip(_flip),
          specializedFace(std::move(_specializedFace))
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
        if (!specializedFace.isEmpty() && current != 0) {
            return; // already specialized: the keyword is gone with the base face
        }
        const QString next = specializedFace.isEmpty() ? faceNames.at(1 - current) : specializedFace;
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
    QString specializedFace;
};

/// Turns a face-up permanent face down (CR 708.2a: a 2/2 creature with no text). Counters, attachments, damage and
/// combat stay. A permanent that is face down by the time this runs is left alone. `FaceDownSetType$` gives the
/// face-down permanent extra types as a permanent buff (like ChangeZone's), dropped again by undo.
class TurnFaceDownEffect : public PlannedEffect
{
public:
    TurnFaceDownEffect(Server_AbstractPlayer *_controller,
                       Server_Card *_card,
                       QStringList _setTypes = {},
                       QString _sourceName = {})
        : controller(_controller), card(_card), setTypes(std::move(_setTypes)), sourceName(std::move(_sourceName))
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
        if (copyEndsFaceDown(card)) {
            // Turning it face down ends the copy, so undo needs what it was copying.
            undoStep.data.insert(kCopyOf, card->getCopyOf());
            undoStep.data.insert(kCopyMods, QVariant::fromValue(card->getCopyMods()));
            undoStep.data.insert(kCopyNote, card->getAnnotation());
            undoStep.data.insert(kCopyBefore, card->getTempBeforeCopyOf());
            undoStep.data.insert(kCopyBeforeMods, QVariant::fromValue(card->getTempBeforeMods()));
            undoStep.data.insert(kCopyBeforeNote, card->getTempBeforeNote());
            undoStep.data.insert(kCopyDuration, serverrules::toVariant(card->getTempCopyDuration()));
        }
        Command_FlipCard cmd;
        cmd.set_zone(ZoneNames::TABLE);
        cmd.set_card_id(card->getId());
        cmd.set_face_down(true);
        ResponseContainer rc(-1);
        if (controller->cmdFlipCard(cmd, rc, ges) == Response::RespOk) {
            // A P/T the player typed belonged to the face that is now hidden: the P/T is recomputed as a 2/2.
            card->setPtOverride(false);
            undoSteps.append(undoStep);
            addSetTypes(undoSteps);
        }
    }

private:
    /// The extra types `FaceDownSetType$` names, as the permanent animation ChangeZone uses for the same option:
    /// kept until the permanent leaves the battlefield, and undone by the Animate handler.
    void addSetTypes(QList<ResolveUndoStep> &undoSteps)
    {
        if (setTypes.isEmpty() || !controller->getGame()) {
            return;
        }
        EndOfTurnBuff buff;
        buff.targetPlayerId = controller->getPlayerId();
        buff.targetCardId = card->getId();
        buff.addTypes = setTypes;
        buff.whileFaceDown = true;
        buff.duration = serverrules::Duration::permanent();
        buff.sourceName = sourceName;
        const QList<EndOfTurnBuff> buffs{buff};
        controller->getGame()->addEotBuffs(buffs);
        ResolveUndoStep undoStep;
        undoStep.kind = ResolveUndoStep::Handler;
        undoStep.handler = QStringLiteral("Animate");
        undoStep.playerId = buff.targetPlayerId;
        undoStep.cardId = buff.targetCardId;
        undoStep.addedBuffs = buffs;
        undoSteps.append(undoStep);
    }

    Server_AbstractPlayer *controller;
    Server_Card *card;
    QStringList setTypes;
    QString sourceName;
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
        for (const EndOfTurnBuff &buff : controller->getGame()->getEotBuffs()) {
            if (buff.whileFaceDown && buff.targetPlayerId == undoStep.playerId &&
                buff.targetCardId == undoStep.cardId) {
                undoStep.endedBuffs.append(buff); // the flip ends it; undo gives it back
            }
        }
        Command_FlipCard cmd;
        cmd.set_zone(ZoneNames::TABLE);
        cmd.set_card_id(card->getId());
        cmd.set_face_down(false);
        ResponseContainer rc(-1);
        if (controller->cmdFlipCard(cmd, rc, ges) == Response::RespOk) {
            // T8-412: the counters the turn-up replacement put on are undone with the turn-down.
            QStringList encoded;
            for (const auto &[type, amount] : controller->getLastFlipCounters()) {
                encoded << type + QLatin1Char('|') + QString::number(amount);
            }
            if (!encoded.isEmpty()) {
                undoStep.data.insert(kTurnUpCounters, encoded);
            }
            undoSteps.append(undoStep);
        }
    }

private:
    Server_AbstractPlayer *controller;
    Server_Card *card;
};

void enqueueExileFlip(GameEventStorage &ges, int playerId, const Server_Card *card, bool faceDown)
{
    Event_FlipCard event;
    event.set_zone_name(ZoneNames::EXILE);
    event.set_card_id(card->getId());
    if (!faceDown) {
        event.set_card_name(serverrules::publicIdentityOf(card).name.toStdString());
        event.set_card_provider_id(card->getProviderId().toStdString());
        if (!card->getFoil().isEmpty()) {
            event.set_card_foil(card->getFoil().toStdString());
        }
    }
    event.set_face_down(faceDown);
    ges.enqueueGameEvent(event, playerId);
}

/// Turns a card lying face down in exile face up. It is no permanent, so nothing triggers. The card gets its exile id
/// when the earlier link moves it there, so the id is read when this runs.
class TurnExiledFaceUpEffect : public PlannedEffect
{
public:
    explicit TurnExiledFaceUpEffect(Server_Card *_card) : card(_card)
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        Server_CardZone *zone = card->getZone();
        if (!zone || zone->getName() != ZoneNames::EXILE || !card->getFaceDown()) {
            return;
        }
        ResolveUndoStep undoStep;
        undoStep.kind = ResolveUndoStep::Handler;
        undoStep.handler = kFamily;
        undoStep.playerId = zone->getPlayer()->getPlayerId();
        undoStep.cardId = card->getId();
        undoStep.data.insert(kExileTurnedUp, true);
        // Read by the undo check: a later link that moves the card on puts it back before this step is checked.
        undoStep.data.insert(QStringLiteral("zone"), QString::fromLatin1(ZoneNames::EXILE));
        card->setFaceDown(false);
        enqueueExileFlip(ges, undoStep.playerId, card, false);
        undoSteps.append(undoStep);
    }

private:
    Server_Card *card;
};

/// The card an exile turn-up step turned, if it is still in that player's exile.
Server_Card *exiledCard(Server_Game *game, const ResolveUndoStep &step)
{
    Server_Player *p = effecthandlers::findLivePlayer(game, step.playerId);
    Server_CardZone *exile = p ? p->getZones().value(ZoneNames::EXILE) : nullptr;
    return exile ? exile->getCard(step.cardId) : nullptr;
}

/// MELD (#2067): exiles both halves, then returns the source to the battlefield showing the meld face as one new
/// object (CR 701.37a, 712.4). The other half stays in exile, linked to the melded permanent: exiled with it
/// (Defined$ ExiledWith) and melded with it, so it follows the melded permanent when that leaves the battlefield
/// (exilelinks::followMelded). `Tapped$` / `Attacking$` are applied to the melded permanent; it attacks what the
/// source attacked. One effect, so one undo unit: the link is dropped, the melded permanent goes back to exile, and
/// both halves return with their state, in that order.
class MeldEffect : public PlannedEffect
{
public:
    MeldEffect(Server_Game *_game,
               Server_Player *_controller,
               Server_Card *_source,
               Server_Card *_other,
               QString _meldFace,
               bool _tapped,
               bool _attacking)
        : game(_game), controller(_controller), source(_source), other(_other), meldFace(std::move(_meldFace)),
          tapped(_tapped), attacking(_attacking)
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
        // Whom the source attacks, for `Attacking$ True` (read before it leaves combat).
        int defenderPlayerId = -1;
        int defenderCardId = -1;
        if (const CombatAttack *attack = game->getCombat().findAttack(controller->getPlayerId(), source->getId())) {
            defenderPlayerId = attack->defenderPlayerId;
            defenderCardId = attack->defenderCardId;
        }
        // Both halves leave for exile as one LeaveBattlefield step, so undo restores their state and place.
        const int playerId = controller->getPlayerId();
        ResolveUndoStep leave;
        leave.kind = ResolveUndoStep::LeaveBattlefield;
        for (Server_Card *half : {other, source}) {
            leave.leftBattlefield.append(effectsupport::snapshotCard(half, playerId, playerId, ZoneNames::EXILE, 0));
            for (Server_Card *attached : half->getAttachedCards()) {
                if (attached->getZone() && attached->getZone()->getPlayer()) {
                    leave.detachedAttachments.append({attached->getZone()->getPlayer()->getPlayerId(),
                                                      attached->getId(), playerId, half->getId(),
                                                      attached->isBestowed()});
                }
            }
        }
        effectsupport::moveCards(ges, controller, table, {other, source}, exile, 0);
        leave.leftBattlefield[0].movedCardId = other->getId();
        leave.leftBattlefield[1].movedCardId = source->getId();
        undoSteps.append(leave);
        if (other->getZone() != exile || source->getZone() != exile) {
            return; // a replacement sent a half elsewhere: nothing is melded (CR 701.37c)
        }
        // The source comes back as the melded permanent, a new object showing the meld face.
        const int fromId = source->getId();
        effectsupport::moveCards(ges, controller, exile, {source}, table, 0, meldFace);
        if (source->getZone() != table) {
            return;
        }
        ResolveUndoStep back;
        back.kind = ResolveUndoStep::Handler;
        back.handler = kFamily;
        back.playerId = playerId;
        back.cardId = source->getId();
        back.data.insert(kMeldReturned, true);
        back.data.insert(QStringLiteral("fromId"), fromId);
        back.data.insert(QStringLiteral("origin"), QString::fromLatin1(ZoneNames::EXILE));
        back.data.insert(QStringLiteral("zone"), QString::fromLatin1(ZoneNames::TABLE));
        back.data.insert(QStringLiteral("after"), meldFace);
        undoSteps.append(back);
        if (tapped && !source->getTapped()) {
            mutators::setCardTapped(controller, ges, source, true, false); // undone by the move back to exile
        }
        if (attacking && defenderPlayerId >= 0) {
            combat::enterAttacking(game, ges, controller, source, defenderPlayerId, defenderCardId);
        }
        // The melded permanent is what the other half was exiled with, and what it is melded with.
        EffectStatic entry;
        entry.controllerId = playerId;
        entry.sourcePlayerId = playerId;
        entry.sourceCardId = source->getId();
        entry.sourceCard = source;
        entry.exiledWith = true;
        entry.melded = true;
        entry.sourceZoneChanges = source->getZoneChanges();
        entry.duration = serverrules::Duration::permanent();
        entry.remembered.append({other, other->getId(), ZoneNames::EXILE});
        ResolveUndoStep record;
        record.kind = ResolveUndoStep::Handler;
        record.handler = kFamily;
        record.playerId = playerId;
        record.data.insert(kExileLinkId, game->addEffectStatic(entry));
        undoSteps.append(record);
        serverrules::invalidateActiveEvalCache(game);
    }

private:
    Server_Game *game;
    Server_Player *controller;
    Server_Card *source;
    Server_Card *other;
    QString meldFace;
    bool tapped;
    bool attacking;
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

/// SETSTATE-CHOICES: the permanent a turn-up link's `Choices$` selector lists, picked by the caster instead of
/// targeted (Bustle, Ugin's Mastery). One candidate is taken without asking, unless the link is optional: its "may"
/// is the pick, so it always asks. None does nothing. @p picked stays empty while a question is open.
QString planChoicesTurnUp(const rules::ScriptAbility &link,
                          const rules::SetStateSpec &spec,
                          const EffectPlanContext &ctx,
                          EffectTarget &picked)
{
    if (!ctx.library || !ctx.caster) {
        return QStringLiteral("can't read the cards to choose from; turn it over by hand");
    }
    PromptSpec prompt;
    prompt.kind = PromptSpec::PickCards;
    prompt.responderId = ctx.caster->getPlayerId();
    prompt.min = spec.optional ? 0 : 1;
    prompt.max = 1;
    const QString title = link.param(QStringLiteral("ChoiceTitle")).trimmed();
    prompt.text = title.isEmpty() ? QStringLiteral("Choose a permanent to turn face up") : title;
    QMap<QString, EffectTarget> byKey;
    for (Server_Player *p : ctx.players) {
        for (Server_Card *card : serverrules::permanentsOf(p)) {
            if (card->isOfferedTrigger() || (ctx.isLeaving && ctx.isLeaving(card))) {
                continue;
            }
            rules::CardFacts facts = serverrules::factsOf(
                *ctx.library, card, p == ctx.caster, ctx.sourcePermanent && card == ctx.sourcePermanent,
                ctx.sourcePermanent && ctx.sourcePermanent->getParentCard() == card);
            const rules::Match m = spec.choicesSelector.matches(facts);
            if (m == rules::Match::Unknown) {
                return QStringLiteral("can't tell whether %1 is %2; choose it by hand").arg(nameOf(card), spec.choices);
            }
            if (m != rules::Match::Yes) {
                continue;
            }
            PromptOption o;
            o.key = QStringLiteral("c%1:%2").arg(p->getPlayerId()).arg(card->getId());
            o.label = nameOf(card);
            o.playerId = p->getPlayerId();
            o.zoneName = ZoneNames::TABLE;
            o.cardId = card->getId();
            prompt.options.append(o);
            byKey.insert(o.key, {nullptr, card, p});
        }
    }
    if (prompt.options.isEmpty()) {
        return {};
    }
    QStringList keys;
    if (prompt.options.size() > 1 || spec.optional) {
        if (!ctx.ask || !ctx.ask(prompt, keys)) {
            return {}; // asked: the resolver reports the question
        }
        if (keys.isEmpty()) {
            return {}; // declined: the "may" was answered no
        }
    } else {
        keys.append(prompt.options.first().key);
    }
    if (!byKey.contains(keys.first())) {
        return QStringLiteral("the chosen permanent is no longer there; turn it over by hand");
    }
    picked = byKey.value(keys.first());
    return {};
}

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

    /// T8-474: plan() turns every entry of EffectPlanContext::targets over, one effect each. Meld and UnlockDoor
    /// links keep one target: their bounds are refused by their own checks.
    bool multipleTargets() const override
    {
        return true;
    }

    QString plan(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const override
    {
        if (link.api == QLatin1String("UnlockDoor")) {
            return planUnlockDoor(link, ctx, out);
        }
        rules::SetStateSpec spec;
        // The resolver has already measured a ConditionCheckSVar$ gate; a link that reaches here passed it. That holds
        // for a Branch arm link's own gate too (t8-1006 hidden keys, measured by the plan loop: Primal Amulet).
        const bool parsed = rules::SetStateSpec::parseAbility(nullptr, rules::BranchPlan::withoutArmGate(link), spec);
        spec.reasons.removeAll(QStringLiteral("condition:CheckSVar"));
        if (parsed && spec.mode == rules::SetStateSpec::Meld) {
            return planMeld(link, spec, ctx, out);
        }
        const bool turnDown = spec.mode == rules::SetStateSpec::TurnFaceDown;
        const bool turnUp = spec.mode == rules::SetStateSpec::TurnFaceUp;
        if (!parsed || !spec.isSupported() ||
            (spec.mode != rules::SetStateSpec::Transform && spec.mode != rules::SetStateSpec::Flip && !turnDown &&
             !turnUp && spec.mode != rules::SetStateSpec::Specialize) ||
            (spec.mode == rules::SetStateSpec::Specialize && spec.target != rules::SetStateSpec::Self) ||
            (turnDown && spec.target == rules::SetStateSpec::Other)) {
            return QStringLiteral("this change of state is done by hand");
        }
        // `Defined$ Remembered` cards an earlier link put face down into exile are turned face up where they lie.
        if (turnUp && planExileTurnUp(link, spec, ctx, out)) {
            return {};
        }
        QList<EffectTarget> subjects;
        // The second half of a revealed optional turn-up: the card was shown by the first half, the caster is asked
        // now.
        const bool staged = link.has(kTurnUpStage);
        if (staged) {
            Server_Player *owner = findLivePlayer(ctx.game, link.param(kTurnUpCtrl).toInt());
            Server_CardZone *table = owner ? owner->getZones().value(ZoneNames::TABLE) : nullptr;
            Server_Card *card = table ? table->getCard(link.param(kTurnUpStage).toInt()) : nullptr;
            if (!card || !card->getFaceDown()) {
                return {}; // gone or already face up: nothing left to turn up
            }
            subjects.append({nullptr, card, owner});
        } else if (!spec.choices.isEmpty()) {
            // SETSTATE-CHOICES: the caster picks the face-down permanent; the turn-up checks below still apply.
            EffectTarget picked;
            if (const QString reason = planChoicesTurnUp(link, spec, ctx, picked); !reason.isEmpty()) {
                return reason;
            }
            if (!picked.card) {
                return {}; // nothing matched, or the question is out / was declined
            }
            subjects.append(picked);
        } else if (spec.target == rules::SetStateSpec::Other ||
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
            // T8-474: the link may take several arrows ("turn any number of target creatures face down"); each one
            // is a subject. A player target is not a permanent the server can turn over.
            if (!ctx.targeted || ctx.targets.isEmpty() || ctx.targetZone != ZoneNames::TABLE) {
                return QStringLiteral("this effect needs a permanent as its target");
            }
            for (const EffectTarget &each : ctx.targets) {
                if (!each.card) {
                    return QStringLiteral("this effect needs a permanent as its target");
                }
                subjects.append({nullptr, each.card, each.controller});
            }
        } else {
            Server_Card *self = ctx.sourcePermanent;
            if (!self || !self->getZone() || self->getZone()->getName() != ZoneNames::TABLE) {
                return QStringLiteral("the permanent to turn over is not on the battlefield; do it by hand");
            }
            subjects.append({nullptr, self, qobject_cast<Server_Player *>(self->getZone()->getPlayer())});
        }
        QList<std::shared_ptr<PlannedEffect>> planned;
        // `Defined$ Valid <selector>` names every matching permanent: one with no face to turn to is simply skipped.
        const bool selectorSet = spec.target == rules::SetStateSpec::Other &&
                                 rules::DefinedSpec::parse(spec.defined).kind == rules::DefinedSpec::ValidCards;
        // Plans one permanent of the link: nothing to do or planned is an empty string, a permanent that can't be
        // turned over is its reason. The caller decides whether that reason refuses the whole effect.
        const auto planOne = [&](const EffectTarget &subject) -> QString {
            Server_Card *card = subject.card;
            Server_AbstractPlayer *controller = subject.controller;
            if (turnDown && card->getFaceDown()) {
                return {}; // already face down: nothing to do
            }
            // A card an earlier link puts onto the battlefield is still where it was: it may enter face down, and the
            // turn-up step itself leaves it alone if it comes in face up.
            const bool entering = ctx.remembered && ctx.remembered->enteringBattlefield.contains(card);
            if (turnUp && !card->getFaceDown() && !entering) {
                return {}; // already face up: nothing to do
            }
            // A `Event$ TurnFaceUp | Layer$ CantHappen` line keeps it face down (Karlov Watchdog, Unable to Scream).
            if (turnUp && !entering && ctx.library &&
                effectsupport::turnFaceUpBlocked(ctx.game, *ctx.library, card, controller)) {
                return QStringLiteral("%1 can't be turned face up right now").arg(nameOf(card));
            }
            if (!controller || (ctx.isLeaving && ctx.isLeaving(card))) {
                return QStringLiteral("%1 is leaving the battlefield; turn it over by hand").arg(nameOf(card));
            }
            // A `Mode$ ...CantTransform` static keeps the permanent on the face it shows.
            if (spec.mode == rules::SetStateSpec::Transform && !serverrules::canTransform(card)) {
                return {};
            }
            // CR 702.145d: while it is day or night, a Daybound or Nightbound permanent turns only as day becomes
            // night or night becomes day, never by another transform effect.
            if (spec.mode == rules::SetStateSpec::Transform && card->getZone() &&
                card->getZone()->getName() == ZoneNames::TABLE &&
                ctx.game->getDayTime() != Server_Game::DayTime::Neither) {
                if (const auto lookup = ctx.library->find(card->getName())) {
                    const rules::FaceLayout bound = rules::FaceLayout::of(*lookup.script);
                    if (bound.daybound || bound.nightbound) {
                        return {};
                    }
                }
            }
            // A token made from a double-faced token script (an Incubator token) turns over like a card; any other
            // way of acting on a token stays manual.
            const bool transformsToken = spec.mode == rules::SetStateSpec::Transform && !turnUp && !turnDown &&
                                         !card->getTokenScript().isEmpty() && ctx.library &&
                                         ctx.library->findToken(card->getTokenScript());
            if ((card->getFaceDown() && !turnUp) ||
                (!transformsToken && (card->getDestroyOnZoneChange() || !card->getTokenScript().isEmpty())) ||
                card->isOfferedTrigger()) {
                if (selectorSet) {
                    return {}; // "transform all Humans": a token or face-down permanent can't turn over (CR 701.28c)
                }
                return QStringLiteral("%1 is face down, a token or a copy; turn it over by hand").arg(nameOf(card));
            }
            if (turnUp) {
                // `RevealFirst$` shows the card; `ValidNewFace$` judges the face it would turn up to; `Optional$`
                // then asks the caster, but only when one of those keys makes the turn-up a decision.
                bool turnsUp = true;
                if (!spec.validNewFace.isEmpty()) {
                    const rules::CardFace *printed =
                        ctx.library ? serverrules::printedFaceOf(*ctx.library, card) : nullptr;
                    if (!printed) {
                        return QStringLiteral("no card script for %1").arg(nameOf(card));
                    }
                    rules::CardFacts facts;
                    facts.typesKnown = true;
                    facts.types = printed->types.split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts);
                    facts.youControl = controller == ctx.caster;
                    facts.changeling = printed->keywords.contains(QStringLiteral("Changeling"));
                    const rules::Match m = spec.newFaceSelector.matches(facts);
                    if (m == rules::Match::Unknown) {
                        return QStringLiteral("can't tell whether %1 is %2; turn it over by hand")
                            .arg(nameOf(card), spec.validNewFace);
                    }
                    turnsUp = m == rules::Match::Yes;
                }
                if (turnsUp && spec.optional && (staged || !spec.revealFirst) &&
                    (staged || !spec.validNewFace.isEmpty())) {
                    if (!ctx.caster || !ctx.ask) {
                        return QStringLiteral("can't ask whether to turn %1 face up; do it by hand").arg(nameOf(card));
                    }
                    PromptSpec may;
                    may.kind = PromptSpec::Confirm;
                    may.responderId = ctx.caster->getPlayerId();
                    may.text = QStringLiteral("Turn %1 face up?").arg(nameOf(card));
                    may.options = {{QStringLiteral("yes"), QStringLiteral("Yes")},
                                   {QStringLiteral("no"), QStringLiteral("No")}};
                    QStringList keys;
                    if (!ctx.ask(may, keys)) {
                        return {}; // asked: the resolver plans again with the answer
                    }
                    turnsUp = keys.value(0) == QLatin1String("yes");
                }
                if (spec.revealFirst) {
                    planned.append(std::make_shared<RevealCardEffect>(controller, card));
                    if (turnsUp && spec.optional) {
                        // The caster decides after seeing the card: the resolver pauses between the reveal and this
                        // link, which then asks and turns it up.
                        if (subjects.size() != 1 || !ctx.caster || !ctx.ask) {
                            planned.clear();
                            return QStringLiteral(
                                       "can't ask whether to turn %1 face up after showing it; do it by hand")
                                .arg(nameOf(card));
                        }
                        out.continuation =
                            QStringLiteral("DB$ SetState | Mode$ TurnFaceUp | Optional$ True | "
                                           "ValidNewFace$ %1 | %2$ %3 | %4$ %5")
                                .arg(spec.validNewFace.isEmpty() ? QStringLiteral("Card") : spec.validNewFace,
                                     kTurnUpStage)
                                .arg(card->getId())
                                .arg(kTurnUpCtrl)
                                .arg(controller->getPlayerId());
                        out.continuationRefusal = QStringLiteral("this chain can't stop to ask whether to turn %1 face "
                                                                 "up after showing it; do it by hand")
                                                      .arg(nameOf(card));
                        return {};
                    }
                }
                if (turnsUp) {
                    planned.append(std::make_shared<TurnFaceUpEffect>(controller, card));
                }
                return {};
            }
            const auto lookup = transformsToken
                                    ? rules::CardScriptLibrary::Lookup{ctx.library->findToken(card->getTokenScript())}
                                    : ctx.library->find(card->getName());
            if (!lookup) {
                if (selectorSet) {
                    return {}; // a permanent with no script has no other face to turn to (CR 701.28c)
                }
                return QStringLiteral("no card script for %1").arg(nameOf(card));
            }
            const rules::FaceLayout layout = rules::FaceLayout::of(*lookup.script);
            const bool flip = spec.mode == rules::SetStateSpec::Flip;
            if (spec.mode == rules::SetStateSpec::Transform && layout.doubleFaced) {
                // CR 701.27d: a double-faced permanent does not transform if the face it would turn to is an instant
                // or sorcery card (a modal double-faced card whose other side is a spell).
                int current = layout.faceNames.indexOf(card->getActiveFace());
                if (current < 0) {
                    current = qMax(0, int(layout.faceNames.indexOf(card->getName())));
                }
                const int other = 1 - current;
                if (other >= 0 && other < lookup.script->faces.size()) {
                    const QStringList otherTypes =
                        lookup.script->faces.at(other).types.split(QLatin1Char(' '), Qt::SkipEmptyParts);
                    if (otherTypes.contains(QStringLiteral("Instant")) ||
                        otherTypes.contains(QStringLiteral("Sorcery"))) {
                        return {};
                    }
                }
            }
            if (turnDown) {
                if (!card->getCopyOf().isEmpty() && !copyEndsFaceDown(card)) {
                    return QStringLiteral("%1 is a copy; turn it over by hand").arg(nameOf(card));
                }
                // A double-faced permanent can't be turned face down (CR 712.16); other two-part cards stay manual.
                if (lookup.script->faces.size() != 1) {
                    return QStringLiteral("%1 has more than one face; do it by hand").arg(nameOf(card));
                }
                planned.append(std::make_shared<TurnFaceDownEffect>(controller, card, faceDownSetTypes(spec),
                                                                    ctx.spell ? nameOf(ctx.spell) : QString()));
                return {};
            }
            if (spec.mode == rules::SetStateSpec::Specialize) {
                return planSpecialize(card, controller, *lookup.script, ctx, planned);
            }
            if (flip ? !layout.flip : !layout.doubleFaced) {
                if (selectorSet) {
                    return {}; // "transform all Humans": a permanent with no other face is not affected (CR 701.28c)
                }
                return QStringLiteral("%1 has no other face to turn to; do it by hand").arg(nameOf(card));
            }
            planned.append(std::make_shared<SetStateEffect>(controller, card, layout.faceNames, flip));
            if (!flip) {
                // t8-1052: the face it turns to may hold `Event$ Transform | ValidCard$ Card.Self | ReplaceWith$
                // <body>` (CR 614.1: the body runs as the permanent transforms, an emblem or a chosen player). It runs
                // after the turn and undoes with it.
                int current = layout.faceNames.indexOf(card->getActiveFace());
                if (current < 0) {
                    current = qMax(0, int(layout.faceNames.indexOf(card->getName())));
                }
                const int to = lookup.script->faceIndex(layout.faceNames.value(1 - current));
                auto *player = qobject_cast<Server_Player *>(controller);
                if (to >= 0 && to < lookup.script->faces.size() && player) {
                    const rules::CardFace &toFace = lookup.script->faces.at(to);
                    for (const rules::ScriptAbility &line : toFace.replacements) {
                        if (line.api != QLatin1String("Transform")) {
                            continue;
                        }
                        const rules::ReplacementSpec lineSpec = rules::ReplacementSpec::parse(toFace, line);
                        if (!(lineSpec.events & rules::ReplacementSpec::TransformEvent) || !lineSpec.runChain ||
                            !lineSpec.bodySupported(toFace)) {
                            continue;
                        }
                        effecthandlers::ReplacementBodyRequest request{ctx, card, player, player, toFace, lineSpec};
                        request.enforceAllowList = false; // bodySupported was checked just above
                        QList<std::shared_ptr<PlannedEffect>> body;
                        if (const QString why = effecthandlers::planReplacementBody(request, body); !why.isEmpty()) {
                            planned.clear();
                            return why;
                        }
                        planned.append(body);
                    }
                }
            }
            return {};
        };
        for (const EffectTarget &subject : subjects) {
            const QString reason = planOne(subject);
            // With several targets one permanent that can't be turned over does not cancel the rest (CR 608.2b):
            // it is skipped and the others are acted on. A single target keeps its refusal, so that form stays
            // manual.
            if (!reason.isEmpty() && subjects.size() == 1) {
                return reason;
            }
            if (!reason.isEmpty()) {
                planned.append(std::make_shared<SkippedNoticeEffect>(ctx.caster, subject.card, reason));
            }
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
        if (step.data.contains(kMeldReturned)) {
            Server_Player *p = findLivePlayer(game, step.playerId);
            Server_CardZone *table = p ? p->getZones().value(ZoneNames::TABLE) : nullptr;
            const Server_Card *permanent = table ? table->getCard(step.cardId) : nullptr;
            if (!permanent) {
                return QStringLiteral("the melded permanent is no longer on the battlefield");
            }
            if (permanent->getActiveFace() != step.data.value(QStringLiteral("after")).toString()) {
                return QStringLiteral("%1 has been turned over since the meld").arg(nameOf(permanent));
            }
            return {};
        }
        if (step.data.contains(kExileTurnedUp)) {
            const Server_Card *card = exiledCard(game, step);
            if (!card) {
                return QStringLiteral("a card that was turned face up is no longer in exile");
            }
            return card->getFaceDown()
                       ? QStringLiteral("%1 has been turned face down since the resolve").arg(nameOf(card))
                       : QString();
        }
        if (step.data.contains(kMeldFollowed)) {
            return followedCard(game, step) ? QString()
                                            : QStringLiteral("a melded card has moved since it followed its permanent");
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
        if (step.data.contains(kMeldReturned) || step.data.contains(kMeldFollowed)) {
            backToExile(game, step, ges);
            return;
        }
        if (step.data.contains(kExileTurnedUp)) {
            if (Server_Card *card = exiledCard(game, step)) {
                card->setFaceDown(true);
                enqueueExileFlip(ges, step.playerId, card, true);
            }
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
    /// Specialize: the permanent becomes the specialized face whose colour (or associated basic land type) the card
    /// discarded to pay for it has. A discard that fits several faces is asked; one that fits none is refused.
    static QString planSpecialize(Server_Card *card,
                                  Server_AbstractPlayer *controller,
                                  const rules::CardScript &script,
                                  const EffectPlanContext &ctx,
                                  QList<std::shared_ptr<PlannedEffect>> &planned)
    {
        if (script.faces.size() < 2 || !controller) {
            return QStringLiteral("%1 has no specialized face; do it by hand").arg(nameOf(card));
        }
        const QString shown = card->getActiveFace();
        if (!shown.isEmpty() && shown != script.faces[0].name) {
            return {}; // already specialized
        }
        const auto paid = ctx.spell ? ctx.spell->getPaidDiscarded() : std::nullopt;
        if (!paid || paid->isEmpty() || !paid->first().colorsKnown) {
            return QStringLiteral("the discarded card for %1 isn't known; specialize by hand").arg(nameOf(card));
        }
        const rules::CardFacts &discarded = paid->first();
        static const QList<std::array<const char *, 3>> kColors = {{"WHITE", "White", "Plains"},
                                                                   {"BLUE", "Blue", "Island"},
                                                                   {"BLACK", "Black", "Swamp"},
                                                                   {"RED", "Red", "Mountain"},
                                                                   {"GREEN", "Green", "Forest"}};
        QStringList faceNames;
        QList<int> candidates;
        for (int i = 0; i < script.faces.size(); ++i) {
            faceNames.append(script.faces[i].name);
            for (const auto &entry : kColors) {
                if (i > 0 && script.faces[i].specializeColor == QLatin1String(entry[0]) &&
                    (discarded.colors.contains(QLatin1String(entry[1])) ||
                     discarded.types.contains(QLatin1String(entry[2])))) {
                    candidates.append(i);
                }
            }
        }
        if (candidates.isEmpty()) {
            return QStringLiteral("the discarded card has no colour %1 can specialize to; do it by hand")
                .arg(nameOf(card));
        }
        int chosen = candidates.first();
        if (candidates.size() > 1) {
            if (!ctx.caster || !ctx.ask) {
                return QStringLiteral("can't ask which face %1 specializes to; do it by hand").arg(nameOf(card));
            }
            PromptSpec prompt;
            prompt.kind = PromptSpec::PickMode;
            prompt.responderId = ctx.caster->getPlayerId();
            prompt.text = QStringLiteral("Specialize %1: choose a colour").arg(nameOf(card));
            for (int index : std::as_const(candidates)) {
                PromptOption o;
                o.key = QString::number(index);
                o.label = script.faces[index].specializeColor;
                prompt.options.append(o);
            }
            QStringList keys;
            if (!ctx.ask(prompt, keys)) {
                return {}; // asked: the resolver plans again with the answer
            }
            chosen = keys.value(0).toInt();
            if (!candidates.contains(chosen)) {
                return QStringLiteral("that is not a face %1 can specialize to").arg(nameOf(card));
            }
        }
        planned.append(std::make_shared<SetStateEffect>(controller, card, faceNames, false, faceNames.at(chosen)));
        return {};
    }

    /// The plain `Defined$ Remembered | Mode$ TurnFaceUp` link over cards that will all lie face down in exile. False
    /// leaves every other form to the battlefield reading.
    static bool planExileTurnUp(const rules::ScriptAbility &link,
                                const rules::SetStateSpec &spec,
                                const EffectPlanContext &ctx,
                                EffectPlan &out)
    {
        if (spec.defined != QLatin1String("Remembered") || spec.optional || spec.revealFirst ||
            !spec.validNewFace.isEmpty() || !spec.choices.isEmpty() || link.has(kTurnUpStage) || !ctx.remembered ||
            !ctx.remembered->produced || ctx.remembered->cards.isEmpty()) {
            return false;
        }
        for (const Server_Card *card : std::as_const(ctx.remembered->cards)) {
            const bool planned = ctx.remembered->exiledFaceDown.contains(card);
            const bool there = card->getZone() && card->getZone()->getName() == ZoneNames::EXILE && card->getFaceDown();
            if ((!planned && !there) || ctx.remembered->turnedFaceUp.contains(card)) {
                return false;
            }
        }
        for (Server_Card *card : std::as_const(ctx.remembered->cards)) {
            out.effects.append(std::make_shared<TurnExiledFaceUpEffect>(card));
            ctx.remembered->turnedFaceUp.insert(card);
        }
        return true;
    }

    /// UNLOCK-DOOR-CHOICES: the Room an UnlockDoor link's `Choices$` selector lists, picked by the controller
    /// (Ghostly Dancers) instead of targeted. One candidate is taken without asking, unless the link is optional.
    /// None does nothing. @p picked stays empty while a question is open.
    static QString
    planUnlockChoices(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectTarget &picked)
    {
        if (!ctx.library || !ctx.caster) {
            return QStringLiteral("can't read the cards to choose from; change the doors by hand");
        }
        const QString valid = link.param(QStringLiteral("Choices")).trimmed();
        const rules::ValidSelector selector = rules::ValidSelector::parse(valid);
        if (!selector.isSupported()) {
            return QStringLiteral("Choices$ %1 is not resolved by the server yet").arg(valid);
        }
        const bool optional = link.param(QStringLiteral("Optional")).trimmed() == QLatin1String("True");
        PromptSpec prompt;
        prompt.kind = PromptSpec::PickCards;
        prompt.responderId = ctx.caster->getPlayerId();
        prompt.min = optional ? 0 : 1;
        prompt.max = 1;
        const QString title = link.param(QStringLiteral("ChoiceTitle")).trimmed();
        prompt.text = title.isEmpty() ? QStringLiteral("Choose a Room whose doors to change") : title;
        QMap<QString, EffectTarget> byKey;
        for (Server_Player *p : ctx.players) {
            for (Server_Card *card : serverrules::permanentsOf(p)) {
                if (card->isOfferedTrigger() || (ctx.isLeaving && ctx.isLeaving(card))) {
                    continue;
                }
                rules::CardFacts facts = serverrules::factsOf(
                    *ctx.library, card, p == ctx.caster, ctx.sourcePermanent && card == ctx.sourcePermanent,
                    ctx.sourcePermanent && ctx.sourcePermanent->getParentCard() == card);
                const rules::Match m = selector.matches(facts);
                if (m == rules::Match::Unknown) {
                    return QStringLiteral("can't tell whether %1 is %2; choose it by hand").arg(nameOf(card), valid);
                }
                if (m != rules::Match::Yes) {
                    continue;
                }
                PromptOption o;
                o.key = QStringLiteral("c%1:%2").arg(p->getPlayerId()).arg(card->getId());
                o.label = nameOf(card);
                o.playerId = p->getPlayerId();
                o.zoneName = ZoneNames::TABLE;
                o.cardId = card->getId();
                prompt.options.append(o);
                byKey.insert(o.key, {nullptr, card, p});
            }
        }
        if (prompt.options.isEmpty()) {
            return {};
        }
        QStringList keys;
        if (prompt.options.size() > 1 || optional) {
            if (!ctx.ask || !ctx.ask(prompt, keys)) {
                return {}; // asked: the resolver reports the question
            }
            if (keys.isEmpty()) {
                return {}; // declined: the "may" was answered no
            }
        } else {
            keys.append(prompt.options.first().key);
        }
        if (!byKey.contains(keys.first())) {
            return QStringLiteral("the chosen Room is no longer there; change its doors by hand");
        }
        picked = byKey.value(keys.first());
        return {};
    }

    /// UnlockDoor: unlocks or locks one door of a target Room (CR 709.5). A Room on the battlefield has one
    /// unlocked door; unlocking opens the other half, locking closes the second one again.
    static QString planUnlockDoor(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out)
    {
        if (!ctx.caster) {
            return QStringLiteral("nobody is changing the doors; resolve it by hand");
        }
        bool targetMin0 = false;
        link.param(QStringLiteral("TargetMin")).trimmed().toInt(&targetMin0);
        const bool choices = link.has(QStringLiteral("Choices"));
        if (!ctx.targetCard && targetMin0 && !choices) {
            return {}; // an optional target that wasn't taken: nothing to unlock
        }
        Server_Card *card = ctx.targetCard;
        if (!card && choices) {
            // The controller picks a Room the selector lists instead of targeting one.
            EffectTarget picked;
            if (const QString reason = planUnlockChoices(link, ctx, picked); !reason.isEmpty()) {
                return reason;
            }
            if (!picked.card) {
                return {}; // nothing matched, or the question is open / was declined
            }
            card = picked.card;
        }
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
            QStringList locked;
            for (const QString &face : layout.faceNames) {
                if (!after.contains(face)) {
                    locked.append(face);
                }
            }
            if (locked.size() > 1) {
                PromptSpec which;
                which.kind = PromptSpec::PickMode;
                which.responderId = ctx.caster->getPlayerId();
                which.min = 1;
                which.max = 1;
                which.text = QStringLiteral("Which door of %1 do you unlock?").arg(nameOf(card));
                for (int i = 0; i < locked.size(); ++i) {
                    which.options.append({QStringLiteral("door%1").arg(i), locked.at(i)});
                }
                QStringList keys;
                if (!ctx.ask || !ctx.ask(which, keys)) {
                    return {};
                }
                locked = locked.mid(keys.value(0) == QLatin1String("door1") ? 1 : 0, 1);
            }
            after.append(locked);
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
            gaplog::noteResolveGap(ctx.game, QStringLiteral("refused:resolve"), cardName, {}, link.api, why,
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
        const auto folded = [&ctx](const QString &name) {
            return rules::CardScriptLibrary::foldName(ctx.library->realName(name));
        };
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
            for (Server_Card *card : serverrules::permanentsOf(player)) {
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
        // CR 701.37b: only two cards melds; a token copy of a half does not.
        if (source->getDestroyOnZoneChange() || other->getDestroyOnZoneChange()) {
            return refuse(QStringLiteral("a token can't meld; meld by hand"));
        }
        // CR 701.37b: only a pair the player both owns and controls melds.
        for (const Server_Card *half :
             {static_cast<const Server_Card *>(source), static_cast<const Server_Card *>(other)}) {
            if (effectsupport::cardOwner(ctx.game, half, ctx.caster) != ctx.caster) {
                return refuse(QStringLiteral("%1 is owned by another player; meld by hand").arg(nameOf(half)));
            }
        }
        // `SecondaryType$`: the other half must be of that type (Forge looks the secondary up by it).
        const QString secondaryType = link.param(QStringLiteral("SecondaryType")).trimmed();
        if (!secondaryType.isEmpty() && folded(otherName) == folded(spec.meldSecondary)) {
            const rules::CardFace *otherFace = serverrules::faceOf(*ctx.library, other);
            if (!otherFace || !otherFace->types.split(QLatin1Char(' '), Qt::SkipEmptyParts).contains(secondaryType)) {
                return refuse(QStringLiteral("%1 is not a %2; meld by hand").arg(otherName, secondaryType));
            }
        }
        const auto isTrue = [&link](const char *key) {
            return link.flag(QString::fromLatin1(key), Qt::CaseInsensitive);
        };
        out.effects.append(std::make_shared<MeldEffect>(ctx.game, ctx.caster, source, other, spec.meldName,
                                                        isTrue("Tapped"), isTrue("Attacking")));
        return {};
    }

public:
    /// MELD: the card a Meld step put on the battlefield (kMeldReturned) or a follow step moved out of exile
    /// (kMeldFollowed), where the step left it; null when it has moved since.
    static Server_Card *followedCard(Server_Game *game, const ResolveUndoStep &step)
    {
        Server_Player *p = findLivePlayer(game, step.playerId);
        Server_CardZone *zone = p ? p->getZones().value(step.data.value(QStringLiteral("zone")).toString()) : nullptr;
        if (!zone) {
            return nullptr;
        }
        if (zone->getType() == ServerInfo_Zone::HiddenZone) {
            // A library addresses its cards by position: the card must still be there, under its name.
            Server_Card *card = zone->getCards().value(step.data.value(QStringLiteral("slot")).toInt(), nullptr);
            return card && card->getName() == step.data.value(QStringLiteral("name")).toString() ? card : nullptr;
        }
        return zone->getCard(step.cardId);
    }

    /// MELD: puts the card of a kMeldReturned or kMeldFollowed step back into its owner's exile, under the id it had
    /// there, so the earlier steps of the record find it.
    static void backToExile(Server_Game *game, const ResolveUndoStep &step, GameEventStorage &ges)
    {
        Server_Player *p = findLivePlayer(game, step.playerId);
        Server_Card *card = followedCard(game, step);
        Server_CardZone *from = card ? card->getZone() : nullptr;
        Server_CardZone *exile = p ? p->getZones().value(ZoneNames::EXILE) : nullptr;
        if (!card || !from || !exile) {
            return;
        }
        CardToMove move;
        move.set_card_id(from->getType() == ServerInfo_Zone::HiddenZone ? int(from->getCards().indexOf(card))
                                                                        : card->getId());
        mutators::moveCard(p, ges, from, {&move}, exile, 0, 0, false);
        if (card->getZone() == exile) {
            card->setId(step.data.value(QStringLiteral("fromId")).toInt());
        }
    }

private:
    /// Hides the permanent again as if it had never been turned up (no trigger).
    static void undoTurnFaceUp(Server_Player *p, const ResolveUndoStep &step, GameEventStorage &ges)
    {
        Server_Card *card = p->getZones().value(ZoneNames::TABLE)->getCard(step.cardId);
        // T8-412: the counters the turn-up replacement put on go off with the turn-down.
        for (const QString &entry : step.data.value(kTurnUpCounters).toStringList()) {
            const QString type = entry.section(QLatin1Char('|'), 0, 0);
            const int amount = entry.section(QLatin1Char('|'), 1, 1).toInt();
            const int id = card->counterIdForType(type);
            mutators::setCardCounterByType(ges, step.playerId, card->getZone(), card, type,
                                           qMax(0, card->getCounter(id) - amount));
        }
        card->setFaceDown(true);
        if (!step.endedBuffs.isEmpty()) {
            QList<EndOfTurnBuff> back = step.endedBuffs; // they keep their timestamps
            for (EndOfTurnBuff &buff : back) {
                buff.targetPlayerId = step.playerId;
                buff.targetCardId = card->getId();
            }
            p->getGame()->addEotBuffs(back);
        }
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
        if (step.data.contains(kCopyOf)) {
            card->setCopyOf(step.data.value(kCopyOf).toString());
            card->setCopyMods(step.data.value(kCopyMods).value<CardRulesState::CopyMods>());
            const serverrules::Duration copyDuration = step.data.contains(kCopyDuration)
                                                           ? serverrules::durationFrom(step.data.value(kCopyDuration))
                                                           : serverrules::Duration::untilFaceDown();
            card->setTempCopy(step.data.value(kCopyBefore).toString(),
                              step.data.value(kCopyBeforeMods).value<CardRulesState::CopyMods>(),
                              step.data.value(kCopyBeforeNote).toString(), copyDuration);
            p->setCardAttrHelper(ges, step.playerId, ZoneNames::TABLE, step.cardId, AttrAnnotation,
                                 step.data.value(kCopyNote).toString());
        }
        Event_FlipCard event;
        event.set_zone_name(ZoneNames::TABLE);
        event.set_card_id(card->getId());
        event.set_card_name(serverrules::publicIdentityOf(card).name.toStdString());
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

void exilelinks::followMelded(Server_Game *game, GameEventStorage &ges)
{
    if (!game || !game->getAutomateCardEffects() || !game->getGameStarted()) {
        return;
    }
    ResolveRecord record;
    record.noSpell = true;
    record.spellName = QStringLiteral("A melded permanent left the battlefield");
    record.beforeCapture = undoentries::recordBeforeForCapture(game);
    int casterId = -1;
    const QList<EffectStatic> entries = game->getEffectStatics(); // a copy: the loop drops entries
    for (const EffectStatic &entry : entries) {
        if (!entry.melded || entry.remembered.isEmpty()) {
            continue;
        }
        // Where the melded permanent's card is now. The host is compared, and only read once found in a zone.
        Server_CardZone *hostZone = nullptr;
        for (Server_AbstractPlayer *each : game->getPlayers()) {
            for (Server_CardZone *zone : each->getZones()) {
                if (zone && zone->getCards().contains(const_cast<Server_Card *>(entry.sourceCard))) {
                    hostZone = zone;
                }
            }
        }
        const bool onTable = hostZone && hostZone->getName() == QLatin1String(ZoneNames::TABLE);
        if (onTable && entry.sourceCard->getZoneChanges() == entry.sourceZoneChanges) {
            continue; // still the melded permanent
        }
        // The link ends here for good, like returnOrphaned's: undoing the follow leaves the half in exile unlinked
        // rather than restoring a link that would move it again at once while the melded card is still gone.
        game->removeEffectStaticById(entry.id);
        if (casterId < 0) {
            casterId = entry.controllerId;
        }
        // CR 712.4c: the melded permanent's cards go to the same zone. Back on a battlefield (a new object), on the
        // stack or already in exile, the other half stays where it is.
        if (!hostZone || onTable || hostZone->getName() == QLatin1String(ZoneNames::EXILE) ||
            hostZone->getName() == QLatin1String(ZoneNames::STACK) ||
            !serverrules::rememberedObjectPresent(game, entry.remembered.first())) {
            continue;
        }
        Server_Card *card = nullptr;
        Server_Player *owner = nullptr;
        for (Server_AbstractPlayer *each : game->getPlayers()) {
            const Server_CardZone *exile = each->getZones().value(ZoneNames::EXILE);
            for (Server_Card *candidate : exile ? exile->getCards() : QList<Server_Card *>()) {
                if (candidate == entry.remembered.first().card &&
                    candidate->getId() == entry.remembered.first().cardId) {
                    card = candidate;
                    owner = qobject_cast<Server_Player *>(each);
                }
            }
        }
        Server_CardZone *from = owner ? owner->getZones().value(ZoneNames::EXILE) : nullptr;
        Server_CardZone *to = owner ? owner->getZones().value(hostZone->getName()) : nullptr;
        if (!card || !from || !to || owner->getConceded()) {
            continue;
        }
        const bool hidden = to->getType() == ServerInfo_Zone::HiddenZone;
        // In a library the other half goes just under the melded card, so the pair stays together.
        const int x = hidden ? int(hostZone->getCards().indexOf(const_cast<Server_Card *>(entry.sourceCard))) + 1 : 0;
        const int fromId = card->getId();
        effectsupport::moveCards(ges, owner, from, {card}, to, hidden ? qMin(x, int(to->getCards().size())) : 0);
        if (card->getZone() != to) {
            continue;
        }
        ResolveUndoStep step;
        step.kind = ResolveUndoStep::Handler;
        step.handler = kFamily;
        step.playerId = owner->getPlayerId();
        step.cardId = card->getId();
        step.data.insert(kMeldFollowed, true);
        step.data.insert(QStringLiteral("fromId"), fromId);
        step.data.insert(QStringLiteral("origin"), QString::fromLatin1(ZoneNames::EXILE));
        step.data.insert(QStringLiteral("zone"), to->getName());
        step.data.insert(QStringLiteral("slot"), int(to->getCards().indexOf(card)));
        step.data.insert(QStringLiteral("name"), card->getName());
        record.steps.append(step);
    }
    if (!record.steps.isEmpty()) {
        record.casterPlayerId = casterId;
        game->pushResolveRecord(record);
        serverrules::invalidateActiveEvalCache(game);
        game->recomputeStatics(ges);
    } else {
        undoentries::discardRecordBefore(game, record.beforeCapture);
    }
}
