#include "resolve_pause.h"

#include "../server.h"
#include "../server_response_containers.h"
#include "../server_room.h"
#include "effect_handler.h"
#include "effect_support.h"
#include "effects/resolve_arms.h"
#include "server_abstract_player.h"
#include "server_card.h"
#include "server_cardzone.h"
#include "server_game.h"
#include "server_gap_recorder.h"
#include "server_mutators.h"
#include "server_player.h"
#include "server_rules_support.h"

#include <QSet>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_closed.pb.h>
#include <libcockatrice/protocol/pb/move_card_to_zone.pb.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/trigger_spec.h>
#include <libcockatrice/rules/valid_selector.h>
#include <libcockatrice/utility/zone_names.h>

using effecthandlers::findLivePlayer;
using effecthandlers::nameOf;
using effectsupport::moveCards;
using effectsupport::MoveVerdict;
using effectsupport::moveVerdict;
using resolvearms::Step;
using serverrules::factsOf;
using serverrules::livePlayers;

namespace resolvepause
{

namespace
{

const rules::CardScriptLibrary *libraryOf(Server_Game *game)
{
    return game->getRoom()->getServer()->getCardScriptLibrary();
}

Server_Player *casterOf(Server_Game *game, const PendingResolve &pending)
{
    return qobject_cast<Server_Player *>(game->getPlayers().value(pending.casterId, nullptr));
}

Server_Card *spellOf(Server_Player *caster, const PendingResolve &pending)
{
    Server_CardZone *stack = caster ? caster->getZones().value(ZoneNames::STACK) : nullptr;
    return stack ? stack->getCard(pending.cardId) : nullptr;
}

QString keyOf(const Server_Card *card)
{
    return QStringLiteral("c%1").arg(card->getId());
}

/// The cards the player may pick as the board is now. Returns why that can't be told, or an empty string; the text
/// never names a card in a hand.
QString findCandidates(Server_Game *game, const PendingResolve &pending, QList<Server_Card *> &candidates)
{
    const PausedResolve &paused = *pending.paused;
    const rules::CardScriptLibrary *library = libraryOf(game);
    Server_Player *picker = findLivePlayer(game, paused.pickerId);
    if (!library || !picker) {
        return QStringLiteral("the player who chooses has left the game");
    }
    Server_CardZone *zone = picker->getZones().value(paused.discard ? ZoneNames::HAND : ZoneNames::TABLE);
    if (!zone) {
        return QStringLiteral("%1's zones are unavailable").arg(picker->getPlayerName());
    }
    const rules::ValidSelector selector =
        rules::ValidSelector::parse(paused.valid.isEmpty() ? QStringLiteral("Card") : paused.valid);
    for (Server_Card *card : zone->getCards()) {
        const rules::Match match = paused.valid.isEmpty()
                                       ? rules::Match::Yes
                                       : selector.matches(factsOf(*library, card, paused.pickerId == pending.casterId,
                                                                  paused.source && paused.source.data() == card));
        if (match == rules::Match::Unknown) {
            return QStringLiteral("can't tell whether %1 is %2")
                .arg(paused.discard ? QStringLiteral("a card in %1's hand").arg(picker->getPlayerName()) : nameOf(card),
                     paused.valid);
        }
        if (match == rules::Match::Yes) {
            candidates.append(card);
        }
    }
    return {};
}

/// Checks everything the end of the resolve needs (the replacement effects an unpaused discard, sacrifice and
/// resolved spell are checked against) and fills @p steps. Changes nothing; returns why it can't go ahead.
QString
planPick(Server_Game *game, const PendingResolve &pending, const QList<Server_Card *> &chosen, QList<Step> &steps)
{
    const PausedResolve &paused = *pending.paused;
    const rules::CardScriptLibrary *library = libraryOf(game);
    Server_Player *picker = findLivePlayer(game, paused.pickerId);
    Server_Player *caster = casterOf(game, pending);
    Server_Card *spell = spellOf(caster, pending);
    if (!library || !picker) {
        return QStringLiteral("the player who chooses has left the game");
    }
    if (!spell || caster->getConceded()) {
        return QStringLiteral("the spell is no longer on the stack");
    }
    const QList<Server_Player *> players = livePlayers(game);
    if (!spell->isOfferedTrigger()) {
        Server_Player *owner = caster;
        if (!spell->getDestroyOnZoneChange()) {
            if (const QString reason = effectsupport::findOwner(game, spell, caster, owner); !reason.isEmpty()) {
                return reason;
            }
        }
        const MoveVerdict verdict =
            moveVerdict(*library, players, spell, caster, owner, QStringLiteral("Stack"), QStringLiteral("Graveyard"));
        if (verdict.blocker || verdict.redirector) {
            return QStringLiteral("a replacement effect changes where the spell goes");
        }
    }
    if (paused.discard) {
        for (const Server_Card *card : chosen) {
            const MoveVerdict verdict = moveVerdict(*library, players, card, picker, picker, QStringLiteral("Hand"),
                                                    QStringLiteral("Graveyard"));
            const bool madness = verdict.redirector == card && verdict.zone == QLatin1String(ZoneNames::EXILE);
            if (verdict.blocker || (verdict.redirector && !madness)) {
                pending.paused->redirected = true;
                return QStringLiteral("a replacement effect changes where discarded cards go");
            }
        }
        if (!chosen.isEmpty()) {
            Step step{Step::Discard, {picker}, 0};
            step.discarded = chosen;
            steps.append(step);
        }
        return {};
    }
    for (Server_Card *card : chosen) {
        Server_Player *owner = nullptr;
        if (const QString reason = effectsupport::findOwner(game, card, picker, owner); !reason.isEmpty()) {
            return reason;
        }
        const MoveVerdict verdict = moveVerdict(*library, players, card, picker, owner, QStringLiteral("Battlefield"),
                                                QStringLiteral("Graveyard"));
        if (verdict.blocker) {
            return QStringLiteral("%1 changes where cards go").arg(nameOf(verdict.blocker));
        }
        // One step per destination, as an unpaused sacrifice has it, so the notice and undo name the right zone.
        const QString zone = verdict.redirector ? verdict.zone : QString(ZoneNames::GRAVE);
        const int position = verdict.redirector ? verdict.libraryPosition : 0;
        Step *into = nullptr;
        for (Step &step : steps) {
            if (step.destination == zone && step.x == position && step.redirector == verdict.redirector) {
                into = &step;
            }
        }
        if (!into) {
            Step step{Step::LeaveBattlefield, {}, 0};
            step.sacrificed = true;
            step.destination = zone;
            step.x = position;
            step.redirector = verdict.redirector;
            steps.append(step);
            into = &steps.last();
        }
        into->cards[{picker, owner}].append(card);
    }
    return {};
}

void runDiscard(Server_Game *game, const Step &step, PausedResolve &paused, GameEventStorage &ges)
{
    QVariantList fromIds; // the ids the cards had in hand: the first part's undo is checked against them
    for (const Server_Card *card : step.discarded) {
        fromIds.append(card->getId());
    }
    QList<ResolveUndoStep> &undoSteps = paused.record.steps;
    const int before = int(undoSteps.size());
    resolvearms::executeDiscardStep(game, step, ges, undoSteps);
    if (undoSteps.size() == before + 1 && undoSteps.last().kind == ResolveUndoStep::Discard &&
        undoSteps.last().discardedCardIds.size() == fromIds.size()) {
        undoSteps.last().data.insert(QStringLiteral("fromIds"), fromIds);
    }
}

/// Takes a token this same resolve made out of its undo record, once it is sacrificed: undoing the whole resolve leaves
/// no such token either way. False when @p card is not one.
bool forgetOwnToken(QList<ResolveUndoStep> &steps, int controllerId, int cardId)
{
    bool made = false;
    for (ResolveUndoStep &step : steps) {
        if (step.kind == ResolveUndoStep::CreateTokens && step.playerId == controllerId) {
            made = step.createdTokenIds.removeAll(cardId) > 0 || made;
        }
    }
    if (made) {
        steps.removeIf([&](const ResolveUndoStep &step) {
            return step.kind == ResolveUndoStep::CardCounter && step.counterZone.isEmpty() &&
                   step.playerId == controllerId && step.cardId == cardId;
        });
    }
    return made;
}

/// The resolver's LeaveBattlefield step (server_card_effects.cpp, leaveRunner) for permanents their controller
/// sacrifices; keep the two in step.
void runSacrifice(Server_Game *game, const Step &step, PausedResolve &paused, GameEventStorage &ges)
{
    const rules::CardScriptLibrary &library = *libraryOf(game);
    QSet<QPair<int, int>> leaving;
    for (auto it = step.cards.cbegin(); it != step.cards.cend(); ++it) {
        for (Server_Card *card : it.value()) {
            leaving.insert({it.key().first->getPlayerId(), card->getId()});
            game->noteSacrificed(card, it.key().first->getPlayerId());
        }
    }
    ResolveUndoStep undoStep;
    undoStep.kind = ResolveUndoStep::LeaveBattlefield;
    for (auto it = step.cards.cbegin(); it != step.cards.cend(); ++it) {
        Server_Player *controller = it.key().first;
        Server_Player *owner = it.key().second;
        QList<QPair<int, Server_Card *>> snapped; // where each card's snapshot is
        for (Server_Card *card : it.value()) {
            rules::CardFacts facts = factsOf(library, card, true, false);
            if (card->getFaceDown()) {
                facts.typesKnown = false;
                facts.types.clear();
            }
            game->noteSacrificed(controller->getPlayerId(), owner->getPlayerId(), facts);
            if (forgetOwnToken(paused.record.steps, controller->getPlayerId(), card->getId())) {
                continue;
            }
            snapped.append({int(undoStep.leftBattlefield.size()), card});
            undoStep.leftBattlefield.append(effectsupport::snapshotCard(
                card, controller->getPlayerId(), owner->getPlayerId(), step.destination, step.x));
            int dealt = 0;
            for (const auto &marked : paused.dealt) {
                dealt += marked.first.data() == card ? marked.second : 0;
            }
            undoStep.leftBattlefield.last().damage = qMax(0, card->getDamage() - dealt);
            for (Server_Card *attached : card->getAttachedCards()) {
                if (attached->getZone() && attached->getZone()->getPlayer()) {
                    const int attachmentSide = attached->getZone()->getPlayer()->getPlayerId();
                    if (!leaving.contains({attachmentSide, attached->getId()})) {
                        undoStep.detachedAttachments.append(
                            {attachmentSide, attached->getId(), controller->getPlayerId(), card->getId()});
                    }
                }
            }
        }
        if (controller != owner) {
            moveCards(ges, controller, controller->getZones().value(ZoneNames::TABLE), it.value(),
                      owner->getZones().value(ZoneNames::TABLE), 0);
        }
        moveCards(ges, owner, owner->getZones().value(ZoneNames::TABLE), it.value(),
                  owner->getZones().value(step.destination), step.x);
        for (const auto &entry : snapped) {
            ResolveSnapshotCard &snap = undoStep.leftBattlefield[entry.first];
            if (!snap.wasToken && step.destination != QLatin1String(ZoneNames::DECK)) {
                snap.movedCardId = entry.second->getId();
            }
        }
    }
    if (undoStep.leftBattlefield.isEmpty()) {
        return;
    }
    if (step.redirector) {
        QStringList names;
        for (const ResolveSnapshotCard &snap : undoStep.leftBattlefield) {
            names.append(snap.name);
        }
        Event_GameLogNotice notice;
        notice.set_notice_type(Event_GameLogNotice::GRAVEYARD_REDIRECTED);
        notice.set_card_id(step.redirector->getId());
        notice.set_card_name(nameOf(step.redirector).toStdString());
        notice.set_zone_name(step.destination.toStdString());
        notice.set_value(int(undoStep.leftBattlefield.size()));
        notice.set_reason(names.join(QStringLiteral(", ")).toStdString());
        ges.enqueueGameEvent(notice, paused.record.casterPlayerId);
    }
    paused.record.steps.append(undoStep);
}

void runPick(Server_Game *game, const QList<Step> &steps, PausedResolve &paused, GameEventStorage &ges)
{
    for (const Step &step : steps) {
        if (step.kind == Step::Discard) {
            runDiscard(game, step, paused, ges);
        } else {
            runSacrifice(game, step, paused, ges);
        }
    }
}

/// The resolved spell goes to its owner's graveyard (an ability's token ceases to exist); planPick checked the way.
void spellLeavesStack(Server_Game *game, const PendingResolve &pending, GameEventStorage &ges)
{
    Server_Player *caster = casterOf(game, pending);
    Server_Card *spell = spellOf(caster, pending);
    if (!spell) {
        return;
    }
    Server_Player *owner = caster;
    if (!spell->isOfferedTrigger() && !spell->getDestroyOnZoneChange()) {
        (void)effectsupport::findOwner(game, spell, caster, owner);
    }
    const Server_AbstractPlayer::CrossOwnerMoves cross(caster);
    CardToMove move;
    move.set_card_id(spell->getId());
    mutators::moveCard(caster, ges, caster->getZones().value(ZoneNames::STACK), {&move},
                       owner->getZones().value(ZoneNames::GRAVE), 0, 0);
    if (owner != caster) {
        pending.paused->record.spellMovedCardId = spell->getId(); // it has a new id there
    }
}

/// The events an automated command offers: the kinds of Server_Game::offerZoneBatches (keep the two in step).
bool offeredAfterResolve(const TriggerEvent &event)
{
    using Event = rules::TriggerSpec::Event;
    static const QList<Event> kinds = {Event::ChangesZoneAll,
                                       Event::ZoneChanged,
                                       Event::Dies,
                                       Event::Cycled,
                                       Event::Discarded,
                                       Event::DiscardedAll,
                                       Event::Sacrificed,
                                       Event::Exploited,
                                       Event::TapsForMana,
                                       Event::LifeLost,
                                       Event::Drawn,
                                       Event::Taps,
                                       Event::Untaps,
                                       Event::BecomeMonstrous,
                                       Event::CounterAdded,
                                       Event::CounterAddedOnce,
                                       Event::CounterRemovedOnce,
                                       Event::CounterRemoved,
                                       Event::Transformed,
                                       Event::Scry,
                                       Event::Surveil,
                                       Event::RingTempts,
                                       Event::RingTemptsPlayer,
                                       Event::ExhaustActivated,
                                       Event::Clashed,
                                       Event::RolledDie,
                                       Event::Entered};
    return kinds.contains(event.kind);
}

} // namespace

bool isPaused(const Server_Game *game)
{
    const PendingResolve *pending = game->getPendingResolve();
    return pending && pending->paused;
}

bool justPaused(const Server_Game *game)
{
    return isPaused(game) && !game->getPendingResolve()->paused->held;
}

void holdTriggers(Server_Game *game)
{
    if (!justPaused(game)) {
        return;
    }
    const PendingResolve *pending = game->getPendingResolve();
    pending->paused->held = true;
    for (const TriggerEvent &event : game->takeTriggerEvents()) {
        if (offeredAfterResolve(event)) {
            pending->paused->heldTriggers.append(event);
        }
    }
}

void askPausedPick(Server_Game *game, PendingResolve pending, GameEventStorage &ges)
{
    const PausedResolve &paused = *pending.paused;
    QList<Server_Card *> candidates;
    QString reason = findCandidates(game, pending, candidates);
    if (reason.isEmpty() && candidates.size() <= paused.amount) {
        // Nothing to choose between: no question, the resolve ends in the same command.
        QList<Step> steps;
        reason = planPick(game, pending, candidates, steps);
        if (reason.isEmpty()) {
            runPick(game, steps, *pending.paused, ges);
            finishPausedResolve(game, pending, Event_PromptClosed::ANSWERED, {}, ges);
            return;
        }
    }
    if (reason.isEmpty() && game->getPendingResolve()) {
        reason = QStringLiteral("another question is open"); // the first part opened one (madness, a shock land)
    }
    if (!reason.isEmpty()) {
        finishPausedResolve(game, pending, Event_PromptClosed::STALE, reason, ges);
        return;
    }
    pending.responderId = paused.pickerId;
    pending.revealsDraw = true; // Server_Game::closePrompt hands an unanswered one to Server_Player::drawThenManual
    pending.spec = PromptSpec();
    pending.spec.kind = PromptSpec::PickCards;
    pending.spec.responderId = paused.pickerId;
    pending.spec.valid = true;
    pending.spec.step = int(pending.answers.size());
    pending.spec.min = pending.spec.max = paused.amount;
    pending.spec.text = paused.discard ? QStringLiteral("Discard %1 card(s)").arg(paused.amount)
                                       : QStringLiteral("Sacrifice %1 permanent(s)").arg(paused.amount);
    for (const Server_Card *card : candidates) {
        PromptOption option;
        option.key = keyOf(card);
        option.label = card->getName();
        option.playerId = paused.pickerId;
        option.zoneName = paused.discard ? ZoneNames::HAND : ZoneNames::TABLE;
        option.cardId = card->getId();
        pending.spec.options.append(option);
    }
    // A batch of events has one private recipient. Sent apart, a card the caster drew is not shown to the player who
    // picks, nor the hand to pick from to whoever the rest of this command tells something in private.
    ges.flushToGame(game);
    game->openPrompt(pending, ges);
    ges.flushToGame(game);
}

Response::ResponseCode
answerPausedPick(Server_Game *game, const PendingResolve &pending, const QStringList &keys, GameEventStorage &ges)
{
    QList<Server_Card *> candidates;
    QList<Server_Card *> chosen;
    QList<Step> steps;
    QString reason = findCandidates(game, pending, candidates);
    for (Server_Card *card : candidates) {
        if (keys.contains(keyOf(card))) {
            chosen.append(card);
        }
    }
    if (reason.isEmpty() && chosen.size() != keys.size()) {
        reason = QStringLiteral("a chosen card is no longer there to pick");
    }
    if (reason.isEmpty()) {
        reason = planPick(game, pending, chosen, steps);
    }
    if (!reason.isEmpty()) {
        game->closePrompt(Event_PromptClosed::STALE, reason, ges); // finishes it as unanswered
        return Response::RespContextError;
    }
    // Closed first: a discarded card with madness asks its own question.
    game->closePrompt(Event_PromptClosed::ANSWERED, QString(), ges);
    runPick(game, steps, *pending.paused, ges);
    finishPausedResolve(game, pending, Event_PromptClosed::ANSWERED, {}, ges);
    return Response::RespOk;
}

void finishPausedResolve(Server_Game *game,
                         const PendingResolve &pending,
                         int reason,
                         const QString &why,
                         GameEventStorage &ges)
{
    PausedResolve &paused = *pending.paused;
    if (paused.finished) {
        return;
    }
    paused.finished = true;
    if (paused.undone || !game->getGameStarted()) {
        // Nothing of it is left to undo or to trigger: taken back, or the game is over and its zones are empty.
        paused.heldTriggers.clear();
        paused.damageEvents.clear();
        paused.heldSagas = {};
        return;
    }
    const bool answered = reason == Event_PromptClosed::ANSWERED;
    if (answered) {
        spellLeavesStack(game, pending, ges);
    } else {
        paused.record.noSpell = true; // undo takes back the first part and leaves the spell where it is
    }
    game->pushResolveRecord(paused.record);

    // The resolve is over, finished or not: what its first part triggered goes on the stack now (CR 603.3b).
    // A player who left or conceded gets no offers (CR 800.4a); both offer functions pass them over.
    QList<QPair<int, int>> offers;
    offerTriggers(game, paused.heldTriggers, ges, &offers);
    offers.append(effectsupport::offerDamage(game, paused.damageEvents, ges));
    offerHeldSagas(game, paused.heldSagas, ges, &offers);
    paused.heldTriggers.clear();
    paused.damageEvents.clear();
    paused.heldSagas = {};
    if (!offers.isEmpty()) {
        game->addOffersToLastResolve(offers);
    }

    Event_GameLogNotice notice;
    notice.set_card_name(pending.cardName.toStdString());
    if (answered) {
        notice.set_notice_type(Event_GameLogNotice::CARD_RESOLVED);
    } else {
        gaplog::recordGap(
            game, paused.redirected ? QStringLiteral("pick:discard-redirected") : QStringLiteral("pick:unanswered"),
            pending.cardName, {}, paused.discard ? QStringLiteral("Discard") : QStringLiteral("Sacrifice"), why,
            QStringLiteral("resolve"));
        notice.set_card_id(pending.cardId);
        notice.set_notice_type(Event_GameLogNotice::CARD_PARTIALLY_RESOLVED);
        notice.set_reason(QStringLiteral("finish by hand: the %1 was not made (%2); the spell %3")
                              .arg(paused.discard ? QStringLiteral("discard") : QStringLiteral("sacrifice"), why,
                                   findLivePlayer(game, pending.casterId) ? QStringLiteral("stays on the stack")
                                                                          : QStringLiteral("left with its caster"))
                              .toStdString());
    }
    ges.enqueueGameEvent(notice, pending.casterId);
    game->openDeferredEnterPrompt(ges); // a question the first part left waiting behind this one

    if (!answered && findLivePlayer(game, pending.casterId) && findLivePlayer(game, paused.pickerId)) {
        // The timer closes a question outside any command, so nobody else does what follows every command (after a
        // cancel it is done twice, which changes nothing). A player leaving does it for itself.
        game->recomputeStatics(ges);
        game->applyAdvisorySbas(ges);
    }
}

QString undoPausedResolve(Server_Game *game, GameEventStorage &ges)
{
    const std::shared_ptr<PausedResolve> paused = game->getPendingResolve()->paused;
    ResolveRecord record = paused->record;
    record.noSpell = true; // the spell still waits on the stack
    const QString reason = CardEffectResolver::undo(game, record, ges);
    if (!reason.isEmpty()) {
        return reason; // checked before anything moved
    }
    game->restoreTurnHistory(record.turnHistoryBefore, record.turnHistoryEpoch); // as popResolveRecord does
    paused->undone = true;
    game->closePrompt(Event_PromptClosed::CANCELLED, {}, ges); // reaches finishPausedResolve
    return {};
}

void playerLeaving(Server_Game *game, Server_AbstractParticipant *participant)
{
    auto *player = qobject_cast<Server_AbstractPlayer *>(participant);
    if (!player || !isPaused(game)) {
        return;
    }
    GameEventStorage ges;
    const bool conceded = player->getConceded();
    player->setConceded(true); // already counted out, so nothing is offered to them
    game->cancelPromptFor(player->getPlayerId(), ges);
    player->setConceded(conceded);
    ges.sendToGame(game);
}

void closeIfGameEnded(Server_Game *game, GameEventStorage &ges)
{
    if (isPaused(game) && !game->getGameStarted()) {
        game->closePrompt(Event_PromptClosed::CANCELLED, {}, ges);
    }
}

} // namespace resolvepause
