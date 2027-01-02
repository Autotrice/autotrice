#include "resolve_pause.h"

#include "../server.h"
#include "../server_response_containers.h"
#include "../server_room.h"
#include "effect_handler.h"
#include "effect_support_offer_lifecycle.h"
#include "game_state_snapshot.h"
#include "server_abstract_player.h"
#include "server_card.h"
#include "server_cardzone.h"
#include "server_combat.h"
#include "server_eval_cache.h"
#include "server_game.h"
#include "server_gap_recorder.h"
#include "server_player.h"
#include "server_rules_support.h"
#include "undo_entries.h"

#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_closed.pb.h>
#include <libcockatrice/rules/card_script_library.h>
#include <optional>

using effecthandlers::findLivePlayer;

namespace resolvepause
{

PausedDeltaHold::~PausedDeltaHold()
{
    if (delta && game && game->findSnapshotRegistry()) {
        game->findSnapshotRegistry()->release(delta.get());
    }
}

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

void erasePriorDamageSteps(QList<ResolveUndoStep> &steps, int playerId, int cardId)
{
    steps.removeIf([&](const ResolveUndoStep &step) {
        return step.kind == ResolveUndoStep::Damage && step.playerId == playerId && step.cardId == cardId;
    });
}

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
    Server_Room *room = game->getRoom();
    const rules::CardScriptLibrary *library = room ? room->getServer()->getCardScriptLibrary() : nullptr;
    std::optional<serverrules::BoardEvalScope> evalScope;
    if (library) {
        evalScope.emplace(game, *library);
    }
    for (TriggerEvent event : game->takeTriggerEvents()) {
        if (offeredByAutomation(event)) {
            // The rest of the resolve may change what entered (a token that becomes a copy): an enters trigger is
            // judged on the permanent as it entered (CR 603.6a, 603.10), so read it now.
            const auto *subject = qobject_cast<const Server_Card *>(event.subject.data());
            if (library && subject && event.kind == rules::TriggerSpec::Event::Entered && !event.playerSubject &&
                subject->getZone() && subject->getZone()->getName() == QLatin1String(ZoneNames::TABLE)) {
                event.facts = serverrules::factsOf(*library, subject, true);
                event.factsFrozen = true;
            } else if (library && readCreatedTokenFacts(*library, event)) {
                event.factsFrozen = true; // the same tokens as one batch ("one or more creatures enter")
            }
            pending->paused->heldTriggers.append(event);
        }
    }
}

void askPausedPick(Server_Game *game, PendingResolve pending, GameEventStorage &ges)
{
    if (!pending.paused || !pending.paused->resume) {
        return;
    }
    PausedResolve &paused = *pending.paused;
    const GameEventStorage::ResolvedByScope resolvedBy(ges, pending.casterId, pending.resolvedById);
    ges.setResolvingCard(pending.cardId);
    for (int hop = 0; hop < 32; ++hop) {
        PromptCursor cursor;
        cursor.canPause = true;
        bool stillPaused = false;
        const QString reason = resumeSegment(game, pending, paused, paused.resume->segmentAnswers, cursor, ges,
                                             /*planOnly=*/true, stillPaused);
        if (!reason.isEmpty()) {
            finishPausedResolve(game, pending, Event_PromptClosed::STALE, reason, ges);
            return;
        }
        if (cursor.needed.valid) {
            if (game->getPendingResolve()) {
                finishPausedResolve(game, pending, Event_PromptClosed::STALE,
                                    QStringLiteral("another question is open"), ges);
                return;
            }
            pending.responderId = cursor.needed.responderId >= 0 ? cursor.needed.responderId : pending.casterId;
            paused.pickerId = pending.responderId;
            paused.held = false;
            pending.revealsDraw = true; // Server_Game::closePrompt hands unanswered to Server_Player::drawThenManual
            pending.spec = cursor.needed;
            pending.answers.clear();
            // The state the executed segments left, before the question is in it: undo while waiting reconciles
            // against this delta so a step's own work is not applied twice and a later mana action stays.
            if (paused.record.beforeCapture) {
                auto segment = gamestate::GameStateDelta::diff(*paused.record.beforeCapture,
                                                               gamestate::GameStateSnapshot::capture(game));
                auto delta = std::make_shared<const gamestate::GameStateDelta>(
                    paused.committedDelta ? paused.committedDelta->mergedWith(segment) : segment);
                auto hold = std::make_shared<PausedDeltaHold>();
                hold->game = game;
                hold->delta = delta;
                game->snapshotRegistry().hold(delta.get(), delta->referencedCards());
                paused.pausedDelta = std::move(hold);
            }
            // A batch of events has one private recipient. Sent apart, hidden cards stay hidden to other players.
            ges.flushToGame(game);
            game->openPrompt(pending, ges);
            ges.flushToGame(game);
            return;
        }
        bool execPaused = false;
        PromptCursor execCursor;
        execCursor.canPause = true;
        const QString execReason = resumeSegment(game, pending, paused, paused.resume->segmentAnswers, execCursor, ges,
                                                 /*planOnly=*/false, execPaused);
        if (!execReason.isEmpty()) {
            finishPausedResolve(game, pending, Event_PromptClosed::STALE, execReason, ges);
            return;
        }
        if (!execPaused) {
            finishPausedResolve(game, pending, Event_PromptClosed::ANSWERED, {}, ges);
            return;
        }
        if (game->getPendingResolve()) {
            finishPausedResolve(game, pending, Event_PromptClosed::STALE, QStringLiteral("another question is open"),
                                ges);
            return;
        }
    }
    finishPausedResolve(game, pending, Event_PromptClosed::STALE, QStringLiteral("too many pause steps"), ges);
}

Response::ResponseCode
answerPausedPick(Server_Game *game, const PendingResolve &pending, const QStringList &keys, GameEventStorage &ges)
{
    if (pending.paused->combatDeal) {
        return CombatResolver::answerDeal(game, pending, keys, ges);
    }
    PausedResolve &paused = *pending.paused;
    const GameEventStorage::ResolvedByScope resolvedBy(ges, pending.casterId, pending.resolvedById);
    ges.setResolvingCard(pending.cardId);
    if (!paused.resume) {
        game->closePrompt(Event_PromptClosed::STALE, QStringLiteral("no continuation state"), ges);
        return Response::RespContextError;
    }
    QList<QStringList> candidateAnswers = paused.resume->segmentAnswers;
    candidateAnswers.append(keys);

    PromptCursor cursor;
    cursor.canPause = true;
    bool stillPaused = false;
    const QString reason =
        resumeSegment(game, pending, paused, candidateAnswers, cursor, ges, /*planOnly=*/true, stillPaused);
    if (!reason.isEmpty()) {
        game->closePrompt(Event_PromptClosed::STALE, reason, ges); // finishes it as unanswered
        return Response::RespContextError;
    }
    if (cursor.needed.valid) {
        paused.resume->segmentAnswers = candidateAnswers;
        game->closePrompt(Event_PromptClosed::ANSWERED, QString(), ges);
        if (game->getPendingResolve()) {
            finishPausedResolve(game, pending, Event_PromptClosed::STALE, QStringLiteral("another question is open"),
                                ges);
            return Response::RespOk;
        }
        PendingResolve next = pending;
        next.promptId = game->newPromptId();
        next.deadline = game->promptDeadline();
        next.responderId = cursor.needed.responderId >= 0 ? cursor.needed.responderId : pending.casterId;
        paused.pickerId = next.responderId;
        paused.held = false;
        next.revealsDraw = true;
        next.spec = cursor.needed;
        next.answers.clear();
        ges.flushToGame(game);
        game->openPrompt(next, ges);
        ges.flushToGame(game);
        return Response::RespOk;
    }
    // Closed first: a discarded card with madness asks its own question.
    game->closePrompt(Event_PromptClosed::ANSWERED, QString(), ges);
    bool execPaused = false;
    PromptCursor execCursor;
    execCursor.canPause = true;
    const QString execReason =
        resumeSegment(game, pending, paused, candidateAnswers, execCursor, ges, /*planOnly=*/false, execPaused);
    if (!execReason.isEmpty()) {
        finishPausedResolve(game, pending, Event_PromptClosed::STALE, execReason, ges);
        return Response::RespContextError;
    }
    if (!execPaused) {
        finishPausedResolve(game, pending, Event_PromptClosed::ANSWERED, {}, ges);
        return Response::RespOk;
    }
    paused.held = false;
    PendingResolve next = pending;
    next.promptId = game->newPromptId();
    next.deadline = game->promptDeadline();
    next.answers.clear();
    askPausedPick(game, next, ges);
    return Response::RespOk;
}

void finishPausedResolve(Server_Game *game,
                         const PendingResolve &pending,
                         int reason,
                         const QString &why,
                         GameEventStorage &ges)
{
    PausedResolve &paused = *pending.paused;
    if (paused.finished || paused.combatDeal) { // F2-7: combat damage that waits for a choice has changed nothing
        return;
    }
    paused.finished = true;
    const GameEventStorage::ResolvedByScope resolvedBy(ges, pending.casterId, pending.resolvedById);
    ges.setResolvingCard(pending.cardId);
    struct ClearResumeGuard
    {
        std::shared_ptr<PauseResumeState> &resume;
        ~ClearResumeGuard()
        {
            resume.reset();
        }
    } clearResume{paused.resume};

    if (paused.undone || !game->getGameStarted()) {
        // Nothing of it is left to undo or to trigger: taken back, or the game is over and its zones are empty.
        paused.heldTriggers.clear();
        paused.damageEvents.clear();
        paused.heldSagas = {};
        return;
    }
    const bool answered = reason == Event_PromptClosed::ANSWERED;
    if (answered) {
        finishSpellOffStack(game, pending, ges);
    } else {
        paused.record.noSpell = true; // undo takes back what ran and leaves the spell where it is
    }
    if (paused.committedDelta) {
        paused.record.delta = paused.committedDelta;
    }
    game->pushResolveRecord(paused.record);

    // The resolve is over, finished or not: what earlier parts triggered goes on the stack now (CR 603.3b).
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

    const QString gapApi = paused.pauseApi.isEmpty()
                               ? (paused.discard ? QStringLiteral("Discard") : QStringLiteral("Sacrifice"))
                               : paused.pauseApi;
    const QString noun = paused.pauseNoun.isEmpty()
                             ? (paused.discard ? QStringLiteral("discard") : QStringLiteral("sacrifice"))
                             : paused.pauseNoun;

    if (!answered) {
        gaplog::noteResolveGap(
            game, paused.redirected ? QStringLiteral("pick:discard-redirected") : QStringLiteral("pick:unanswered"),
            pending.cardName, {}, gapApi, why, QStringLiteral("resolve"));
    }
    game->enqueuePromptNotice(
        pending, why,
        [&](const QString &cardName, const QString &reasonText) {
            Event_GameLogNotice notice;
            notice.set_card_name(cardName.toStdString());
            if (answered) {
                notice.set_notice_type(Event_GameLogNotice::CARD_RESOLVED);
                return notice;
            }
            notice.set_card_id(pending.cardId);
            notice.set_notice_type(Event_GameLogNotice::CARD_PARTIALLY_RESOLVED);
            // A Ring-bearer can't be set by hand: the way back is to undo and resolve again.
            const QString how = paused.pauseApi == QLatin1String("RingTemptsYou")
                                    ? QStringLiteral("undo and resolve again to choose")
                                    : QStringLiteral("finish by hand");
            notice.set_reason(QStringLiteral("%1: the %2 was not made (%3); the spell %4")
                                  .arg(how, noun, reasonText,
                                       findLivePlayer(game, pending.casterId) ? QStringLiteral("stays on the stack")
                                                                              : QStringLiteral("left with its caster"))
                                  .toStdString());
            return notice;
        },
        ges);
    game->openDeferredEnterPrompt(ges); // a question earlier parts left waiting behind this one

    if (!answered && findLivePlayer(game, pending.casterId) &&
        (paused.pickerId < 0 || findLivePlayer(game, paused.pickerId))) {
        // The timer closes a question outside any command, so nobody else does what follows every command (after a
        // cancel it is done twice, which changes nothing). A player leaving does it for itself.
        game->recomputeStatics(ges);
        game->applyAdvisorySbas(ges);
    }
}

QString undoPausedResolve(Server_Game *game, GameEventStorage &ges)
{
    const std::shared_ptr<PausedResolve> paused = game->getPendingResolve()->paused;
    if (paused->combatDeal) {
        game->closePrompt(Event_PromptClosed::CANCELLED, {}, ges); // nothing was dealt yet; the deal is called off
        return {};
    }
    ResolveRecord record = paused->record;
    record.noSpell = true; // the spell still waits on the stack
    const gamestate::GameStateSnapshot beforeSteps = gamestate::GameStateSnapshot::capture(game);
    QString reason = CardEffectResolver::undo(game, record, ges);
    if (!reason.isEmpty()) {
        return reason; // checked before anything moved
    }
    if (record.beforeCapture) {
        record.delta = paused->pausedDelta && paused->pausedDelta->delta
                           ? paused->pausedDelta->delta
                           : std::make_shared<const gamestate::GameStateDelta>(
                                 gamestate::GameStateDelta::diff(*record.beforeCapture, beforeSteps));
        bool changed = false;
        reason = undoentries::reconcileRecord(game, record, &beforeSteps, &changed);
        if (!reason.isEmpty()) {
            return reason;
        }
        // A paused undo closed a question the clients still show and may have moved cards by its steps: resync them.
        game->markRewindResync();
    } else {
        game->restoreTurnHistory(record.turnHistoryBefore, record.turnHistoryEpoch); // as popResolveRecord does
    }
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
