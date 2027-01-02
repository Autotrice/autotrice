#include "server_turn_service.h"

#include "../server.h"
#include "../server_database_interface.h"
#include "../server_protocolhandler.h"
#include "../server_room.h"
#include "effect_duration.h"
#include "game/effect_handler.h"
#include "game/effect_support.h"
#include "game/effects/gain_control_duration.h"
#include "game/effects/library_ledger.h"
#include "game/effects/life_replace.h"
#include "game/effects/replacement_body.h"
#include "game/game_config.h"
#include "game/server_abstract_participant.h"
#include "game/server_arrowtarget.h"
#include "game/server_deck_validation_strategy.h"
#include "game/server_effect_statics.h"
#include "game/server_enter_event.h"
#include "game/server_eval_cache.h"
#include "game/server_exile_by.h"
#include "game/server_exile_links.h"
#include "game/server_game_lifecycle_strategy.h"
#include "game/server_granted_abilities.h"
#include "game/server_keyword_statics.h"
#include "game/server_lost_abilities.h"
#include "game/server_match_result_strategy.h"
#include "game/server_pt_statics.h"
#include "game/server_restart.h"
#include "game/server_rules_capabilities.h"
#include "game/server_rules_support.h"
#include "game/server_trigger_offers.h"
#include "game_state_snapshot.h"
#include "left_effects.h"
#include "libcockatrice/protocol/pb/card_attributes.pb.h"
#include "libcockatrice/protocol/pb/command_move_card.pb.h"
#include "libcockatrice/protocol/pb/command_mulligan.pb.h"
#include "libcockatrice/protocol/pb/command_test_player.pb.h"
#include "libcockatrice/protocol/pb/event_resolve_history_changed.pb.h"
#include "libcockatrice/protocol/pb/game_event.pb.h"
#include "libcockatrice/protocol/pb/game_event_container.pb.h"
#include "libcockatrice/protocol/pb/response.pb.h"
#include "libcockatrice/protocol/pb/response_add_test_player.pb.h"
#include "libcockatrice/protocol/pb/server_message.pb.h"
#include "libcockatrice/protocol/pb/serverinfo_game.pb.h"
#include "libcockatrice/protocol/pb/serverinfo_gametype.pb.h"
#include "libcockatrice/protocol/pb/serverinfo_playerproperties.pb.h"
#include "libcockatrice/protocol/pb/serverinfo_replay.pb.h"
#include "libcockatrice/protocol/pb/serverinfo_replay_match.pb.h"
#include "libcockatrice/protocol/pb/serverinfo_user.pb.h"
#include "libcockatrice/protocol/pb/session_event.pb.h"
#include "resolve_pause.h"
#include "rewind_vote.h"
#include "server_abilities.h"
#include "server_abstract_player.h"
#include "server_abstractuserinterface.h"
#include "server_arrow.h"
#include "server_cant_actions.h"
#include "server_card.h"
#include "server_card_effects.h"
#include "server_cardzone.h"
#include "server_combat.h"
#include "server_control_statics.h"
#include "server_draft_deck_validation.h"
#include "server_draft_event.h"
#include "server_enter_copy.h"
#include "server_etb_counters.h"
#include "server_game.h"
#include "server_game_rules_state.h"
#include "server_gap_recorder.h"
#include "server_life_statics.h"
#include "server_mana.h"
#include "server_mutators.h"
#include "server_phasing.h"
#include "server_play_permissions.h"
#include "server_player.h"
#include "server_prerelease_deck_validation.h"
#include "server_prerelease_event.h"
#include "server_prompt.h"
#include "server_response_containers.h"
#include "server_saga.h"
#include "server_sba.h"
#include "server_spectator.h"
#include "server_turn_hooks.h"
#include "undo_entries.h"

#include <QDebug>
#include <QElapsedTimer>
#include <QMetaObject>
#include <QMutexLocker>
#include <QRandomGenerator>
#include <QReadWriteLock>
#include <QRegularExpression>
#include <QRegularExpressionMatch>
#include <QScopeGuard>
#include <QSharedPointer>
#include <QStringList>
#include <QTimer>
#include <algorithm>
#include <google/protobuf/descriptor.h>
#include <google/protobuf/message.h>
#include <iterator>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_set_designation.pb.h>
#include <libcockatrice/protocol/pb/context_deck_select.pb.h>
#include <libcockatrice/protocol/pb/context_ping_changed.pb.h>
#include <libcockatrice/protocol/pb/event_attach_card.pb.h>
#include <libcockatrice/protocol/pb/event_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_destroy_card.pb.h>
#include <libcockatrice/protocol/pb/event_effects_changed.pb.h>
#include <libcockatrice/protocol/pb/event_game_closed.pb.h>
#include <libcockatrice/protocol/pb/event_game_host_changed.pb.h>
#include <libcockatrice/protocol/pb/event_game_joined.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_game_say.pb.h>
#include <libcockatrice/protocol/pb/event_game_state_changed.pb.h>
#include <libcockatrice/protocol/pb/event_join.pb.h>
#include <libcockatrice/protocol/pb/event_kicked.pb.h>
#include <libcockatrice/protocol/pb/event_leave.pb.h>
#include <libcockatrice/protocol/pb/event_player_order_changed.pb.h>
#include <libcockatrice/protocol/pb/event_player_properties_changed.pb.h>
#include <libcockatrice/protocol/pb/event_prerelease.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_closed.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/event_replay_added.pb.h>
#include <libcockatrice/protocol/pb/event_reveal_cards.pb.h>
#include <libcockatrice/protocol/pb/event_roll_die.pb.h>
#include <libcockatrice/protocol/pb/event_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/event_set_active_player.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/event_stack_changed.pb.h>
#include <libcockatrice/protocol/pb/game_replay.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/ability_grant.h>
#include <libcockatrice/rules/alt_cast_spec.h>
#include <libcockatrice/rules/animate_spec.h>
#include <libcockatrice/rules/attach_spec.h>
#include <libcockatrice/rules/begin_phase_skip.h>
#include <libcockatrice/rules/cant_target.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effects/effect_static.h>
#include <libcockatrice/rules/hand_size_static.h>
#include <libcockatrice/rules/keyword_grant.h>
#include <libcockatrice/rules/parsed_specs.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/rules/rules_primitives.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/set_state_spec.h>
#include <libcockatrice/rules/untap_other_static.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>
#include <optional>
#include <qlogging.h>
#include <qnamespace.h>
#include <string>

// Defined in server_game.cpp.
void emptyManaPools(Server_Game *game);
bool beginPhaseAllowed(Server_Game *game, const rules::CardScriptLibrary &library, const QString &site);
bool standingSkipsExtraTurn(const Server_Game &game, const rules::CardScriptLibrary *library, int turnPlayerId);
bool standingSkipsPhase(const Server_Game &game, const rules::CardScriptLibrary *library, int phase);

int TurnService::turnControllerOf(int playerId) const
{
    if (!game.gameStarted || playerId < 0 || game.rules->turnControlledId != playerId) {
        return -1;
    }
    const Server_AbstractPlayer *controller = game.getPlayers().value(game.rules->turnControllerId, nullptr);
    return controller && !controller->getConceded() ? game.rules->turnControllerId : -1;
}

bool TurnService::controlsTurnOf(const Server_AbstractParticipant *viewer, int playerId) const
{
    return viewer && !viewer->isSpectator() && viewer->getPlayerId() != playerId &&
           turnControllerOf(playerId) == viewer->getPlayerId();
}

int TurnService::turnControlledBy(const Server_AbstractParticipant *viewer) const
{
    return viewer && controlsTurnOf(viewer, game.rules->turnControlledId) ? game.rules->turnControlledId : -1;
}

Server_AbstractParticipant *TurnService::turnControlledSeat(const Server_AbstractParticipant *controller,
                                                            int playerId) const
{
    return controlsTurnOf(controller, playerId) ? game.participants.value(playerId, nullptr) : nullptr;
}

int TurnService::setPendingTurnControl(int playerId, int controllerId, bool combatOnly)
{
    QMutexLocker locker(&game.gameMutex);
    // CR 722.1a: a combat-only control does not replace a whole-turn one waiting for the same player.
    const auto waiting = game.rules->pendingTurnControls.constFind(playerId);
    if (combatOnly && waiting != game.rules->pendingTurnControls.constEnd() && !waiting->combatOnly) {
        return waiting->serial;
    }
    const int serial = game.rules->nextTurnControlSerial++;
    game.rules->pendingTurnControls.insert(playerId, {controllerId, serial, combatOnly});
    return serial;
}

bool TurnService::pendingTurnControlCombatOnly(int playerId) const
{
    return game.rules->pendingTurnControls.value(playerId).combatOnly;
}

bool TurnService::turnControlIsCombatOnly(int playerId) const
{
    return game.rules->turnControlCombatOnly && turnControllerOf(playerId) >= 0;
}

int TurnService::pendingTurnControlSerial(int playerId) const
{
    return game.rules->pendingTurnControls.value(playerId).serial;
}

int TurnService::pendingTurnController(int playerId) const
{
    return game.rules->pendingTurnControls.value(playerId).controllerId;
}

bool TurnService::dropTurnControlOf(int playerId)
{
    const int pendingBefore = game.rules->pendingTurnControls.size();
    game.rules->pendingTurnControls.removeIf(
        [playerId](const auto &entry) { return entry.key() == playerId || entry.value().controllerId == playerId; });
    bool changed = game.rules->pendingTurnControls.size() != pendingBefore;
    if (game.rules->turnControlledId == playerId || game.rules->turnControllerId == playerId) {
        game.rules->turnControlledId = -1;
        game.rules->turnControllerId = -1;
        game.rules->turnControlCombatOnly = false;
        changed = true;
    }
    return changed;
}

void TurnService::restorePendingTurnControl(int playerId, int controllerId, int serial, bool combatOnly)
{
    QMutexLocker locker(&game.gameMutex);
    if (serial > 0) {
        game.rules->pendingTurnControls.insert(playerId, {controllerId, serial, combatOnly});
    } else {
        game.rules->pendingTurnControls.remove(playerId);
    }
}

void TurnService::setActivePlayer(int _activePlayer)
{
    QMutexLocker locker(&game.gameMutex);

    game.rules->handSizeHold = -1; // whichever way the turn changes, a cleanup that was waiting is over
    game.rules->handSizeHoldLimit = -1;
    game.rules->cleanupTriggerHold = -1;
    game.removeArrows(0, true);

    game.releaseUntapHolds();
    // The turn-ended hooks below see the player and turn that are ending through turnChange: by then activePlayer
    // and turnNumber already name the next turn.
    game.rules->turnChange.outgoingPlayer = game.activePlayer;
    game.rules->turnChange.outgoingTurn = game.turnNumber;
    game.rules->turnChange.skippedSeats = game.rules->pendingSkippedSeats;
    game.rules->pendingSkippedSeats.clear();
    game.activePlayer = _activePlayer;
    ++game.turnNumber;
    ++game.turnsTaken[_activePlayer]; // S2a2: Count$YourTurns
    game.noticeState.turnStarted(_activePlayer); // web#856
    // CR 722: control of a turn ends with it; what waits for the new active player starts. A skipped turn never gets
    // here, so the effect waits for the turn that is actually taken.
    const bool wasControlled = game.rules->turnControlledId >= 0;
    const int endingControlled = game.rules->turnControlledId;
    const int endingController = game.rules->turnControllerId;
    // A combat-only control waits for that player's begin combat step (setActivePhase), however many turns that takes.
    Server_Game::RulesState::TurnControl control;
    if (!game.rules->pendingTurnControls.value(_activePlayer).combatOnly) {
        control = game.rules->pendingTurnControls.take(_activePlayer);
    }
    game.rules->turnControlCombatOnly = false;
    game.rules->turnControlledId =
        control.controllerId >= 0 && control.controllerId != _activePlayer ? _activePlayer : -1;
    game.rules->turnControllerId = game.rules->turnControlledId >= 0 ? control.controllerId : -1;
    if (wasControlled || game.rules->turnControlledId >= 0) {
        game.rewindResyncPending = true; // what each seat may see changed: send everyone their state again
    }
    if (wasControlled || game.rules->turnControlledId >= 0) {
        // The table is told when control of a turn ends and when the next one starts; the player is the controlled one,
        // value the controller's seat.
        GameEventStorage controlGes;
        if (wasControlled) {
            Event_GameLogNotice ended =
                effecthandlers::makeNotice(Event_GameLogNotice::TURN_CONTROL_ENDED, QString(), {}, endingController);
            controlGes.enqueueGameEvent(ended, endingControlled);
        }
        if (game.rules->turnControlledId >= 0) {
            Event_GameLogNotice started = effecthandlers::makeNotice(Event_GameLogNotice::TURN_CONTROL_STARTED,
                                                                     QString(), {}, game.rules->turnControllerId);
            controlGes.enqueueGameEvent(started, game.rules->turnControlledId);
        }
        controlGes.sendToGame(&game);
    }
    game.rules->currentTurnIsExtra = game.rules->startingExtraTurn;
    if (!game.rules->startingExtraTurn) {
        game.rules->lastRegularTurnPlayer = _activePlayer;
    }
    // Rule 302.6: what the new active player controls now has been under their control since their turn began.
    if (Server_AbstractPlayer *active = game.getPlayers().value(game.activePlayer, nullptr)) {
        if (Server_CardZone *table = active->getZones().value(ZoneNames::TABLE)) {
            GameEventStorage sickGes;
            for (Server_Card *c : table->getCards()) {
                if (c->getSummoningSick()) {
                    active->setCardAttrHelper(sickGes, game.activePlayer, ZoneNames::TABLE, c->getId(),
                                              AttrSummoningSick, QStringLiteral("0"));
                }
            }
            sickGes.sendToGame(&game);
        }
    }
    game.rules->endStepHandled = false;
    game.rules->mainTwoEndedThisTurn = false;
    game.rules->offeredPhasesThisTurn = 0;
    game.rules->stopsNotifiedThisTurn = 0;
    if (!game.rules->extraPhaseQueue.isEmpty()) {
        game.rules->extraPhaseQueue
            .clear(); // EXTRA-PHASES: an AddPhase insertion only applies within the turn that queued it
        game.rules->extraPhasesDirty = true;
    }
    turnOverPhaseSkips();
    game.rules->spellsCastThisTurn.clear();
    game.rules->castOffers.clear();
    game.rules->lastTurnHistory = game.rules->turnHistory;
    game.rules->turnHistory = std::make_shared<rules::TurnHistory>();
    game.rules->turnHistory->monarchAtTurnStart = game.getDesignationHolder(Command_SetDesignation::MONARCH);
    game.rules->turnHistory->combatLog = game.rules->lastTurnHistory->combatLog;
    game.rules->turnHistory->carryDamageDealers(*game.rules->lastTurnHistory);
    // CR 730.2: as a turn begins, day and night follow from what the previous turn's active player cast during it:
    // no spell while it is day makes it night, two or more while it is night make it day. Every Daybound or
    // Nightbound permanent then shows the face for the new state.
    if (game.automateCardEffects && game.dayTime != Server_Game::DayTime::Neither) {
        const int outgoing = game.rules->turnChange.outgoingPlayer;
        int casts = 0;
        if (game.rules->lastTurnHistory->castsTruncated) {
            casts = 2; // the history dropped entries: there were many casts, never none
        } else {
            for (const rules::TurnCast &cast : game.rules->lastTurnHistory->casts) {
                casts += cast.casterId == outgoing ? 1 : 0;
            }
        }
        if ((game.dayTime == Server_Game::DayTime::Day && casts == 0) ||
            (game.dayTime == Server_Game::DayTime::Night && casts >= 2)) {
            GameEventStorage dayGes;
            game.setDayTimeAndTransform(game.dayTime == Server_Game::DayTime::Day ? Server_Game::DayTime::Night
                                                                                  : Server_Game::DayTime::Day,
                                        outgoing, dayGes);
            dayGes.sendToGame(&game);
        }
    }
    // CastSinceBeginningOfYourLastTurn: each player's window carries over, also as their own turn begins: until that
    // turn ends, their last turn is the one before it. The turn that just ended is now its player's last turn, so only
    // what was cast during it stays in theirs. A player who has not finished a turn yet keeps every cast of the game.
    game.rules->turnHistory->castsSinceLastTurn = game.rules->lastTurnHistory->castsSinceLastTurn;
    if (game.rules->turnChange.outgoingPlayer >= 0) {
        game.rules->turnHistory->castsSinceLastTurn[game.rules->turnChange.outgoingPlayer] = {
            game.rules->lastTurnHistory->casts, game.rules->lastTurnHistory->castsTruncated};
    }
    for (Server_AbstractPlayer *participant : game.getPlayers()) {
        if (participant && !game.rules->turnHistory->castsSinceLastTurn.contains(participant->getPlayerId())) {
            game.rules->turnHistory->castsSinceLastTurn.insert(participant->getPlayerId(), rules::TurnCastWindow());
        }
    }
    // LifeStartedThisTurnWith: every player's life as this turn began, kept on the turn history so it survives
    // a player leaving the game and is restored with the rest of the history when a resolve is undone.
    for (Server_AbstractPlayer *participant : game.getPlayers()) {
        auto *player = qobject_cast<Server_Player *>(participant);
        if (!player) {
            continue;
        }
        if (player->hasLifeCounter()) {
            game.rules->turnHistory->lifeStarted[player->getPlayerId()] = player->getLifeTotal();
        }
        const Server_CardZone *hand = player->getZones().value(ZoneNames::HAND);
        game.rules->turnHistory->handStarted[player->getPlayerId()] = hand ? hand->getCards().size() : 0;
    }
    game.rules->turnHistory->lifeLostLastTurn = game.rules->lastTurnHistory->lifeLost;
    game.rules->turnHistory->damageTakenLastTurn = game.rules->lastTurnHistory->damageTaken;
    game.rules->turnHistory->combatDamageTakenLastTurn = game.rules->lastTurnHistory->combatDamageTaken;
    game.rules->turnHistory->drawnLastTurn = game.rules->lastTurnHistory->drawn;
    // LastTurnEntered: the moves of the turn that just ended.
    game.rules->turnHistory->movesLastTurn = game.rules->lastTurnHistory->moves;
    game.rules->turnHistory->movesTruncatedLastTurn = game.rules->lastTurnHistory->movesTruncated;
    // attackedYouTheirLastTurn: the outgoing player's attacks are now their last turn's; every other player keeps
    // what their own last turn left.
    game.rules->turnHistory->attackedPlayersLastTurn = game.rules->lastTurnHistory->attackedPlayersLastTurn;
    // blockedSinceUpkeep: each player's window runs from the end of their own last upkeep, kept across turns.
    game.rules->turnHistory->blockedSinceUpkeep = game.rules->lastTurnHistory->blockedSinceUpkeep;
    // BeenDealtCombatDamageSinceLastTurn: each player's window runs to the end of their own next turn, so the
    // outgoing player's mark is dropped as their turn ends and every other player keeps theirs.
    game.rules->turnHistory->playersDealtCombatDamageSinceLastTurn =
        game.rules->lastTurnHistory->playersDealtCombatDamageSinceLastTurn;
    if (game.rules->turnChange.outgoingPlayer >= 0) {
        game.rules->turnHistory->playersDealtCombatDamageSinceLastTurn.remove(game.rules->turnChange.outgoingPlayer);
    }
    // attackedLastTurn: the outgoing player's attackers are now their last turn's; every other player keeps what their
    // own last turn left.
    game.rules->turnHistory->attackersLastTurnByController = game.rules->lastTurnHistory->attackersLastTurnByController;
    game.rules->turnHistory->attackersLastTurnTruncated = game.rules->lastTurnHistory->attackersLastTurnTruncated;
    if (game.rules->turnChange.outgoingPlayer >= 0) {
        QSet<QPair<quintptr, int>> attackedWith;
        for (const rules::TurnAttacker &attacker : game.rules->lastTurnHistory->attackers) {
            if (attacker.controllerId == game.rules->turnChange.outgoingPlayer) {
                attackedWith.insert(attacker.card);
            }
        }
        game.rules->turnHistory->attackersLastTurnByController[game.rules->turnChange.outgoingPlayer] = attackedWith;
        if (game.rules->lastTurnHistory->attackersTruncated) {
            game.rules->turnHistory->attackersLastTurnTruncated = true;
        }
    }
    if (game.rules->turnChange.outgoingPlayer >= 0) {
        QSet<int> defenders;
        const auto &byDefender =
            game.rules->lastTurnHistory->attackedDirectlyByPlayer.value(game.rules->turnChange.outgoingPlayer);
        for (auto it = byDefender.cbegin(); it != byDefender.cend(); ++it) {
            if (!it.value().isEmpty()) {
                defenders.insert(it.key());
            }
        }
        game.rules->turnHistory->attackedPlayersLastTurn[game.rules->turnChange.outgoingPlayer] = defenders;
    }
    game.rules->historyAtCommandStart = game.rules->turnHistory;
    ++game.rules->turnHistoryEpoch;
    game.dropCombatAdvances(); // COMBAT-UNDO: a snapshot of an earlier turn is of no use

    // Damage wears off at the end of every turn; with card effects automated the server clears it here.
    if (game.automateCardEffects) {
        GameEventStorage damageGes;
        for (Server_AbstractPlayer *p : game.getPlayers()) {
            Server_CardZone *table = p->getZones().value(ZoneNames::TABLE);
            for (Server_Card *c : table ? table->getCards() : QList<Server_Card *>()) {
                if (c->getDamage() > 0) {
                    mutators::setCardDamage(p, damageGes, c->getId(), 0);
                }
            }
        }
        damageGes.sendToGame(&game);
    }

    game.rules->turnHooks.runTurnEnded(game);

    // EXTRA-TURN-DELAYED: register the extra turn's delayed trigger after the previous turn's EndOfTurn effects
    // have been swept so it lives for this extra turn only.
    if (game.rules->startingExtraTurn && game.rules->startingExtraTurnDelayed) {
        game.addEffectStatic(*game.rules->startingExtraTurnDelayed);
    }

    Event_SetActivePlayer event;
    event.set_active_player_id(game.activePlayer);
    event.set_turn_number(game.turnNumber);
    game.sendGameEventContainer(game.prepareGameEvent(event, -1));

    // The turn begins before its untap step: Mode$ TurnBegin triggers (and static reset lines) are offered first.
    offerTurnBeginTriggers();

    if (!game.rules->pendingDesignations.isEmpty()) {
        GameEventStorage ges;
        for (int designation : game.rules->pendingDesignations.values()) {
            // A CantBecomeMonarch static naming the active player leaves the monarch unclaimed (it stays pending).
            if (designation == int(Command_SetDesignation::MONARCH) &&
                !serverrules::canBecomeMonarch(
                    qobject_cast<Server_Player *>(game.getPlayers().value(game.activePlayer, nullptr)))) {
                continue;
            }
            game.setDesignationHolder(designation, game.activePlayer, ges);
        }
        ges.sendToGame(&game);
    }

    // NumPowerSurgeLands: the untapped lands the active player controlled as the turn began, before the untap step
    // (phased-out permanents do not exist; types come from the current facts so type changes count). Nobody else
    // has an entry (they read 0).
    game.rules->turnHistory->untappedLandsAtTurnStart.clear();
    if (const rules::CardScriptLibrary *library =
            game.room ? game.room->getServer()->getCardScriptLibrary() : nullptr) {
        auto *active = qobject_cast<Server_Player *>(game.getPlayers().value(game.activePlayer, nullptr));
        const Server_CardZone *table = active ? active->getZones().value(ZoneNames::TABLE) : nullptr;
        if (table) {
            // One read-only scope for the count; it ends here, before phasing and the untap step change the board.
            const serverrules::BoardEvalScope evalScope(&game, *library);
            int lands = 0;
            for (const Server_Card *card : table->getCards()) {
                if (card->getTapped() || !serverrules::exists(card)) {
                    continue;
                }
                const rules::CardFacts facts = serverrules::factsOf(*library, card, true);
                if (facts.types.contains(QStringLiteral("Land"))) {
                    ++lands;
                }
            }
            game.rules->turnHistory->untappedLandsAtTurnStart[game.activePlayer] = lands;
        }
    }

    // SKIP-PHASE: a skipped untap step does none of its work (phasing in, untap holds, its triggers), and the turn
    // goes straight on to upkeep. `AddTurn | SkipUntap$ True` starts an extra turn that way too.
    const bool skipQueuedUntap = game.takeUntapStepSkip();
    const bool skipUntap = skipQueuedUntap || game.rules->startingExtraTurnSkipUntap;
    if (!skipUntap) {
        phaseInActivePlayer();
        game.holdUntapRestricted();
    }
    {
        // #4783: a permanent day or night has just turned asks now, before the upkeep looks at what it became.
        GameEventStorage transformGes;
        game.rules->enterPrompts.advance(&game, transformGes);
        transformGes.sendToGame(&game);
    }
    setActivePhase(skipUntap ? Server_Game::UPKEEP_PHASE : 0, /*turnChange=*/true);
    if (!skipUntap) {
        untapActivePlayer();
        game.untapForOtherPlayerStatics();
        GameEventStorage askGes;
        game.askOptionalUntaps(askGes);
        askGes.sendToGame(&game);
    }
    game.rules->turnStartPending = true;
}

void TurnService::phaseInActivePlayer()
{
    if (!game.automateCardEffects || !game.gameStarted) {
        return;
    }
    // PHASING: the active player's phased-out permanents phase in before they untap (CR 502.1).
    auto *player = qobject_cast<Server_Player *>(game.getPlayers().value(game.activePlayer, nullptr));
    if (!player || player->getConceded()) {
        return;
    }
    GameEventStorage ges;
    // The Phasing keyword: the permanents that have it phase out in the same step, simultaneously with the others
    // phasing in (so what phases in now stays in); the set is read before anything phases in.
    const QList<Server_Card *> keywordOut = phasing::keywordPhasingOut(&game, player);
    phasing::phaseInForPlayer(&game, player, ges);
    phasing::phaseOutKeywordForPlayer(&game, player, keywordOut, ges);
    ges.sendToGame(&game);
}

void TurnService::untapActivePlayer()
{
    // #2013: with automation on, the server untaps the active player's permanents in the untap step (CR 502.3), after
    // phasing in and the untap holds and while the holds still stand (they are released when the step ends), so upkeep
    // triggers and their intervening-if checks see the untapped board. It is
    // the same untap-all a player sends: held and "doesn't untap" permanents stay tapped, and a one-shot mark is spent.
    // CapTurnStartSteps tells clients not to send their own untap-all after Command_NextTurn.
    if (!game.automateCardEffects || !game.gameStarted) {
        return;
    }
    auto *player = qobject_cast<Server_Player *>(game.getPlayers().value(game.activePlayer, nullptr));
    if (!player || player->getConceded() || !player->getZones().value(ZoneNames::TABLE)) {
        return;
    }
    // Each permanent this untaps "becomes untapped" (Mode$ Untaps), as with a player's own untap-all.
    QList<Server_Card *> candidates;
    for (Server_Card *card : player->getZones().value(ZoneNames::TABLE)->getCards()) {
        if (card->getTapped() && !card->getFaceDown() && !card->isOfferedTrigger()) {
            candidates.append(card);
        }
    }
    GameEventStorage ges;
    // Before the scope closes the entry of the turn that ended: a number that changed with it belongs to that entry.
    effectsupport::refreshOfferNames(&game, ges);
    undoentries::Scope undoScope(&game, undoentries::SYSTEM_ACTOR, QStringLiteral("Untap step"),
                                 undoentries::ScopeKind::Pacing);
    game.serverUntapTurn = -1; // the helper below must not see last turn's kept set
    game.serverUntapKeptTapped.clear();
    if (player->setCardAttrHelper(ges, game.activePlayer, ZoneNames::TABLE, -1, AttrTapped, QStringLiteral("0")) ==
        Response::RespOk) {
        // #3911: everything has untapped by now and noting an event changes nothing on the board, so the facts of all
        // of them are read from one view of it.
        std::optional<serverrules::BoardEvalScope> evalScope;
        if (const rules::CardScriptLibrary *library =
                game.room ? game.room->getServer()->getCardScriptLibrary() : nullptr) {
            evalScope.emplace(&game, *library);
        }
        for (Server_Card *card : candidates) {
            if (!card->getTapped()) {
                game.noteCardEvent(rules::TriggerSpec::Event::Untaps, card);
            }
        }
    }
    // What stayed tapped stays tapped against an old client's untap-all echo (keptTappedByServerUntap).
    for (Server_Card *card : player->getZones().value(ZoneNames::TABLE)->getCards()) {
        if (card->getTapped()) {
            game.serverUntapKeptTapped.insert(card->getId());
        }
    }
    game.serverUntapTurn = game.turnNumber;
    // UntilTargetedUntaps: an effect that lasts while its remembered cards stay tapped ends as they untap.
    if (std::any_of(game.rules->effectStatics.cbegin(), game.rules->effectStatics.cend(),
                    [](const EffectStatic &e) { return e.forgetUntapped; })) {
        game.recomputeStatics(ges);
    }
    // Offered now: Command_NextTurn's own tail does not offer, and clears what is still pending.
    game.offerTriggers(ges);
    game.flushRulesState(ges);
    ges.sendToGame(&game);
    undoScope.finish(); // its own entry unless the turn's command covers it
}

void TurnService::setActivePhase(int newPhase, bool turnChange)
{
    QMutexLocker locker(&game.gameMutex);

    const int requestedPhase = newPhase;
    bool beginPhaseAllowed = true;
    if (game.automateCardEffects && game.gameStarted && newPhase != game.activePhase) {
        if (const rules::CardScriptLibrary *library =
                game.room && game.room->getServer() ? game.room->getServer()->getCardScriptLibrary() : nullptr) {
            beginPhaseAllowed = ::beginPhaseAllowed(&game, *library, QStringLiteral("setActivePhase"));
        }
    }
    if (beginPhaseAllowed) {
        newPhase = redirectPhase(newPhase);
    }

    game.removeArrows(newPhase);
    // CR 511: what is due at the end of combat is done at the beginning of that step. A jump out of combat past the
    // step still has it happen, and before combat::reset forgets the combat so the triggers see it. So does a combat
    // nobody attacked in (CR 508.8), but not going back from its beginning.
    if ((game.activePhase >= combat::FIRST_PHASE && game.activePhase < combat::LAST_PHASE &&
         (newPhase < combat::FIRST_PHASE || newPhase > combat::LAST_PHASE)) ||
        (game.activePhase == combat::FIRST_PHASE - 1 && (newPhase > combat::LAST_PHASE || turnChange))) {
        game.runDuties(DutyMoment::EndOfCombat);
    }
    if ((game.rules->combatState.isActive() ||
         (game.getAutomateCardEffects() && game.activePhase >= combat::FIRST_PHASE &&
          game.activePhase <= combat::LAST_PHASE)) &&
        (newPhase < combat::FIRST_PHASE || newPhase > combat::LAST_PHASE)) {
        // Combat lives from declare attackers to end of combat; leaving that window forgets it. With automation an
        // attacking flag set by hand goes too when the turn leaves the combat steps (not on the way in, where a flag
        // set by hand before combat is kept), so a later turn's gates (ActivationAfterBlockers$) never see it.
        GameEventStorage ges;
        combat::reset(&game, ges);
        ges.sendToGame(&game);
    }
    serverrules::expireEndOfCombatEffects(&game, game.activePhase, newPhase);
    const int previousPhase = game.activePhase;
    // An extra copy of the step just left (the extra end step) sends a forward move back to the same number: the step
    // still ended and a new one begins, so it empties mana (CR 500.4) and starts its bookkeeping over like any change.
    const bool reenteredPhase = newPhase == previousPhase && requestedPhase > previousPhase;
    if (newPhase != previousPhase || reenteredPhase) {
        emptyManaPools(&game);
    }
    if (reenteredPhase && previousPhase == Server_Game::END_PHASE) {
        game.rules->endStepHandled = false;
        for (EndStepDuty &duty : game.rules->endStepDuties) {
            duty.madeInEndStep = false; // made in the end step just over: it waits for this one
        }
    }
    game.activePhase = newPhase;
    // CR 722.1: a combat-only control starts as its player's begin combat step does and ends with the combat phase.
    if (game.gameStarted && !turnChange && newPhase != previousPhase) {
        const int beginCombat = combat::FIRST_PHASE - 1;
        const bool inCombat = newPhase >= beginCombat && newPhase <= combat::LAST_PHASE;
        const bool wasInCombat = previousPhase >= beginCombat && previousPhase <= combat::LAST_PHASE;
        // A combat phase begins when combat is entered from outside it (Beginning of Combat may have been skipped) or
        // when an extra combat phase follows the end of combat.
        const bool newCombat = inCombat && (!wasInCombat || newPhase <= previousPhase);
        const bool combatControlEnds =
            game.rules->turnControlCombatOnly && game.rules->turnControlledId >= 0 && (!inCombat || newCombat);
        const bool combatControlStarts = newCombat && (game.rules->turnControlledId < 0 || combatControlEnds) &&
                                         game.rules->pendingTurnControls.value(game.activePlayer).combatOnly;
        if (combatControlEnds || combatControlStarts) {
            GameEventStorage controlGes;
            if (combatControlEnds) {
                Event_GameLogNotice ended = effecthandlers::makeNotice(Event_GameLogNotice::TURN_CONTROL_ENDED,
                                                                       QString(), {}, game.rules->turnControllerId);
                controlGes.enqueueGameEvent(ended, game.rules->turnControlledId);
                game.rules->turnControlledId = -1;
                game.rules->turnControllerId = -1;
                game.rules->turnControlCombatOnly = false;
            }
            if (combatControlStarts) {
                const Server_Game::RulesState::TurnControl control =
                    game.rules->pendingTurnControls.take(game.activePlayer);
                if (control.controllerId >= 0 && control.controllerId != game.activePlayer) {
                    game.rules->turnControlledId = game.activePlayer;
                    game.rules->turnControllerId = control.controllerId;
                    game.rules->turnControlCombatOnly = true;
                    Event_GameLogNotice started = effecthandlers::makeNotice(Event_GameLogNotice::TURN_CONTROL_STARTED,
                                                                             QString(), {}, control.controllerId);
                    controlGes.enqueueGameEvent(started, game.activePlayer);
                }
            }
            game.rewindResyncPending = true;
            controlGes.sendToGame(&game);
        }
    }
    if (turnChange) {
        game.rules->mainTwoEndedThisTurn = false;
    } else if (previousPhase == 9 && newPhase != 9) {
        game.rules->mainTwoEndedThisTurn = true;
    }
    // blockedSinceUpkeep: a player's window runs from the end of their last upkeep (the upkeep trigger still reads
    // it), so their record is dropped as the upkeep step ends. A turn change has already made the incoming player
    // active, so the upkeep that ends is the outgoing one's.
    if (game.gameStarted && newPhase != previousPhase && previousPhase == 1 && newPhase != 1) {
        const int upkeepPlayer = turnChange ? game.rules->turnChange.outgoingPlayer : game.activePlayer;
        if (upkeepPlayer >= 0) {
            game.editTurnHistory().blockedSinceUpkeep.remove(upkeepPlayer);
            serverrules::invalidateActiveEvalCache(&game);
        }
    }
    // The draw step's first card (`FirstCardInDrawStep$`): snapshot every player's draw count as it begins, so a draw
    // made earlier in the turn (an upkeep draw) does not hide the step's own first card.
    if (game.gameStarted && newPhase != previousPhase) {
        if (newPhase == 2) {
            auto &history = game.editTurnHistory();
            history.drawnAtDrawStepStart.clear();
            for (auto it = game.participants.constBegin(); it != game.participants.constEnd(); ++it) {
                history.drawnAtDrawStepStart.insert(it.key(), history.drawn.value(it.key(), 0));
            }
        } else if (previousPhase == 2) {
            game.editTurnHistory().drawnAtDrawStepStart.clear();
        }
    }
    // A combat begins at its beginning of combat step, or by a jump straight into the later combat steps.
    if (game.gameStarted && newPhase != previousPhase &&
        (newPhase == combat::FIRST_PHASE - 1 ||
         (newPhase >= combat::FIRST_PHASE && newPhase <= combat::LAST_PHASE &&
          (previousPhase < combat::FIRST_PHASE - 1 || previousPhase > combat::LAST_PHASE)))) {
        auto &history = game.editTurnHistory();
        ++history.combatsBegun;
        game.rules->combatSerial = ++game.rules->lastCombatSerial;
        QList<QPair<int, int>> &log = history.combatLog[game.activePlayer];
        log.append({game.rules->turnHistoryEpoch, history.combatsBegun});
        while (log.size() > 2) {
            log.removeFirst();
        }
    }
    if (previousPhase == 0 && newPhase != 0) {
        game.releaseUntapHolds(); // REPL-UNTAP: the untap step is over
    }

    Event_SetActivePhase event;
    event.set_phase(game.activePhase);
    game.sendGameEventContainer(game.prepareGameEvent(event, -1));
    if (game.rules->extraPhasesDirty) {
        game.flushRulesState();
    }

    // A static delayed trigger of the extra phase that just began applies before anything triggers off the step.
    if (const auto onStart = std::exchange(game.rules->startingExtraPhase, {});
        onStart && game.automateCardEffects && game.gameStarted) {
        onStart();
    }
    if (game.commanderRules && game.gameStarted && game.activePhase == Server_Game::END_PHASE &&
        !game.rules->endStepHandled) {
        game.runEndStepHooks();
    }
    if (game.activePhase == combat::LAST_PHASE && previousPhase != combat::LAST_PHASE) {
        game.runDuties(
            DutyMoment::EndOfCombat); // the beginning of the end of combat step; its effects end with the phase
    }
    if (game.gameStarted && previousPhase < Server_Game::UPKEEP_PHASE && newPhase >= Server_Game::UPKEEP_PHASE) {
        GameEventStorage upkeepGes;
        game.sweepDurations({serverrules::DurationMoment::UpkeepStart, game.activePlayer, game.turnNumber},
                            upkeepGes); // R1
        upkeepGes.sendToGame(&game);
    }
    if (game.gameStarted && previousPhase == Server_Game::UPKEEP_PHASE && newPhase > Server_Game::UPKEEP_PHASE) {
        GameEventStorage upkeepEndGes; // t8-836: "until the end of your next upkeep"
        game.sweepDurations({serverrules::DurationMoment::UpkeepEnd, game.activePlayer, game.turnNumber}, upkeepEndGes);
        upkeepEndGes.sendToGame(&game);
    }
    if (game.activePhase == Server_Game::UPKEEP_PHASE && previousPhase != Server_Game::UPKEEP_PHASE) {
        game.runDuties(DutyMoment::Upkeep);
    }
    if (game.activePhase == Server_Game::END_PHASE) {
        game.runDuties(DutyMoment::EndStep, newPhase != previousPhase || reenteredPhase, reenteredPhase);
    }
    game.rules->turnHooks.runPhaseBegan(game, previousPhase, newPhase);
    if (game.gameStarted && previousPhase != newPhase && game.activePhase == combat::DECLARE_ATTACKERS_PHASE) {
        GameEventStorage attackGes;
        combat::attackStepBegan(&game, attackGes);
        attackGes.sendToGame(&game);
    }
}

void TurnService::notifyPhaseStops(int fromPhase, int toPhase)
{
    if (!game.gameStarted || game.activePlayer == -1 || game.rules->phaseStops.isEmpty()) {
        return;
    }
    for (int phase = 0; phase <= Server_Game::END_PHASE; ++phase) {
        const bool reached = fromPhase < toPhase ? (phase > fromPhase && phase <= toPhase) : phase == toPhase;
        if (!reached || (game.rules->stopsNotifiedThisTurn & (1 << phase))) {
            continue;
        }
        game.rules->stopsNotifiedThisTurn |= 1 << phase;
        for (auto it = game.rules->phaseStops.constBegin(); it != game.rules->phaseStops.constEnd(); ++it) {
            if (!(it.value() & (1u << phase)) || !game.participants.contains(it.key())) {
                continue;
            }
            Event_GameLogNotice notice =
                effecthandlers::makeNotice(Event_GameLogNotice::PHASE_STOP, QString(), {}, phase);
            // One container for the stopper and the active player (one notice if they are the same), the stopper's id
            // on it; the replay records it once.
            GameEventContainer *cont = game.prepareGameEvent(notice, it.key());
            cont->set_game_id(game.gameId);
            for (auto *participant : game.participants.values()) {
                if (game.canSeePrivateEventsFor(participant, it.key()) ||
                    game.canSeePrivateEventsFor(participant, game.activePlayer)) {
                    participant->sendGameEvent(*cont);
                }
            }
            cont->set_seconds_elapsed(game.secondsElapsed - game.startTimeOfThisGame);
            cont->clear_game_id();
            game.currentReplay->add_event_list()->CopyFrom(*cont);
            delete cont;
        }
    }
}

void TurnService::offerPhaseTriggers(int fromPhase, int toPhase, int turnPlayerId)
{
    if (!game.automateCardEffects || !game.gameStarted || turnPlayerId == -1) {
        return;
    }
    // The phases a Forge Phase$ can name. Untap (0) and Cleanup (CLEANUP_PHASE) have no priority, so only a `Static$
    // True` line or an Effect that ends itself reads them (M1-3). A judge can send any number, so the list is walked
    // rather than shifting by it.
    static constexpr int phases[] = {0, 1, 2, 3, 4, 8, 9, Server_Game::END_PHASE, Server_Game::CLEANUP_PHASE};
    QList<TriggerEvent> events;
    for (const int phase : phases) {
        // Skipping ahead still passes through the phases in between (0 to 3 is upkeep, draw and main).
        const bool reached = fromPhase < toPhase ? (phase > fromPhase && phase <= toPhase) : phase == toPhase;
        if (!reached || (game.rules->offeredPhasesThisTurn & (1 << phase))) {
            continue;
        }
        game.rules->offeredPhasesThisTurn |= 1 << phase;
        TriggerEvent event;
        event.kind = rules::TriggerSpec::Event::Phase;
        event.phase = phase;
        event.turnPlayerId = turnPlayerId;
        event.controllerId = turnPlayerId;
        // FirstCombat$: the combat window (beginning of combat through end of combat) of the turn's first combat.
        event.firstCombat = phase >= combat::FIRST_PHASE - 1 && phase <= combat::LAST_PHASE &&
                            game.rules->turnHistory && game.rules->turnHistory->combatsBegun <= 1;
        events.append(event);
    }
    if (events.isEmpty()) {
        return;
    }
    for (const TriggerEvent &event : events) {
        if (event.phase == 1) {
            // ECHO: this upkeep starts now; what came under the player's control since the one before is due.
            auto &marks = game.rules->upkeepMarks[turnPlayerId];
            marks = {marks.second, game.nextTimestamp()};
        }
    }
    GameEventStorage ges;
    ::offerTriggers(&game, events, ges);
    game.runStaticOffers(ges, false); // M1-2: phase offers are made outside any command's own resolve
    for (const TriggerEvent &event : events) {
        if (event.phase == 1 && game.rules->initiativeId == turnPlayerId) {
            if (auto *holder = qobject_cast<Server_Player *>(game.getPlayers().value(turnPlayerId, nullptr));
                holder && !holder->getConceded()) {
                effecthandlers::offerInitiativeUpkeepVenture(&game, holder, ges);
            }
        }
        if (event.phase == 3) {
            offerSagaDrawLore(&game, turnPlayerId, ges); // after the draw step: the first main phase
        }
    }
    game.flushRulesState(ges);
    ges.sendToGame(&game);
}

void TurnService::offerTurnBeginTriggers()
{
    if (!game.automateCardEffects || !game.gameStarted || game.activePlayer == -1) {
        return;
    }
    TriggerEvent event;
    event.kind = rules::TriggerSpec::Event::TurnBegin;
    event.turnPlayerId = game.activePlayer;
    event.controllerId = game.activePlayer;
    GameEventStorage ges;
    ::offerTriggers(&game, {event}, ges);
    game.runStaticOffers(ges, false); // a `Static$ True` TurnBegin line runs without the stack
    game.flushRulesState(ges);
    ges.sendToGame(&game);
}

void TurnService::nextTurn(bool force)
{
    QMutexLocker locker(&game.gameMutex);

    if (game.participants.isEmpty()) {
        qWarning() << "TurnService::nextTurn was called while players is empty; gameId = " << game.gameId;
        return;
    }

    auto players = game.getPlayers();
    // A held cleanup resumes here: the end step and the cleanup hooks ran when it began and do not run again.
    const bool resumingHandHold = game.rules->handSizeHold != -1;
    const bool resumingTriggerHold = game.rules->cleanupTriggerHold != -1;
    const bool resumingCleanup = resumingHandHold || resumingTriggerHold;
    if (resumingCleanup) {
        const int heldId = resumingHandHold ? game.rules->handSizeHold : game.rules->cleanupTriggerHold;
        Server_AbstractPlayer *held = players.value(heldId);
        if (!game.gameStarted || heldId != game.activePlayer || !held || held->getConceded()) {
            game.rules->handSizeHold =
                -1; // the held player conceded or left, or the game moved on: nothing to wait for
            game.rules->handSizeHoldLimit = -1;
            game.rules->cleanupTriggerHold = -1;
        }
    }
    // CLEANUP-WAIT: a trigger offered in the cleanup step and still on the stack keeps the turn there (CR 514.3a).
    // A pass only re-sends the cleanup; releaseCleanupTriggerHoldIfMet() comes back once nothing is offered.
    if (game.rules->cleanupTriggerHold != -1 && !force && !game.waitingTriggers(/*abilities=*/true).isEmpty()) {
        return;
    }
    const bool resuming = game.rules->handSizeHold != -1 || game.rules->cleanupTriggerHold != -1;
    if (game.gameStarted && game.activePlayer != -1 && !resuming) {
        undoentries::captureKeyframe(&game); // the table as this turn ends: a rewind to the Next turn entry restores it
    }

    // A turn passed before its end step still had one: offer the phases it skipped, for the outgoing player.
    // Game start (no active player), leaving and conceding don't get here with a live outgoing player.
    if (game.gameStarted && game.activePlayer != -1 && !resuming) {
        Server_AbstractPlayer *outgoing = players.value(game.activePlayer);
        if (outgoing && !outgoing->getConceded()) {
            offerPhaseTriggers(game.activePhase, Server_Game::END_PHASE, game.activePlayer);
            // Stops for the phases it skips too (the end step); Cockatrice has no phase number for cleanup.
            notifyPhaseStops(game.activePhase, Server_Game::END_PHASE);
        }
    }

    // Finish the outgoing turn (end step if it was skipped, then cleanup) before the next one starts, so the log
    // reads in order. Commander rules also hold the turn while the active player's hand is over its limit; every
    // ruleset holds it while a trigger offered in the cleanup step is still to be dealt with (CR 514.3a). A
    // conceding player's zones are already gone, so skip them.
    if (game.gameStarted && game.activePlayer != -1) {
        Server_AbstractPlayer *outgoing = players.value(game.activePlayer);
        if (outgoing && !outgoing->getConceded()) {
            GameEventStorage ges;
            bool held = false;
            if (resuming) {
                // The held cleanup runs again: nothing new is offered (the phase was offered once this turn), and
                // the hand is judged against the limit as it is now.
                game.rules->cleanupTriggerHold = -1;
                auto *player = qobject_cast<Server_Player *>(outgoing);
                const int limit = player ? game.handSizeLimit(player) : -1;
                const Server_CardZone *hand = outgoing->getZones().value(ZoneNames::HAND);
                held = game.commanderRules && !force && limit >= 0 && hand && hand->getCards().size() > limit;
                if (held) {
                    game.announceHandSize(player, ges);
                    game.rules->handSizeHold = game.activePlayer;
                }
            } else {
                if (game.commanderRules && !game.rules->endStepHandled) {
                    game.runEndStepHooks();
                }
                held = game.runCleanupHooks(ges) && !force;
                if (!force && game.rules->cleanupTriggerHold != -1) {
                    held = true; // the offered cleanup trigger waits on the stack
                }
            }
            if (held) {
                // Cockatrice has no cleanup phase: the turn waits at its last one (the end step).
                if (game.activePhase != Server_Game::END_PHASE) {
                    game.activePhase = Server_Game::END_PHASE;
                    Event_SetActivePhase phaseEvent;
                    phaseEvent.set_phase(game.activePhase);
                    ges.enqueueGameEvent(phaseEvent, -1);
                }
                if (game.rules->cleanupTriggerHold == -1) {
                    game.rules->handSizeHold = game.activePlayer;
                }
                ges.sendToGame(&game);
                return;
            }
            ges.sendToGame(&game);
        }
    }
    game.rules->handSizeHold = -1;
    game.rules->handSizeHoldLimit = -1;
    game.rules->cleanupTriggerHold = -1;

    // Advance in seat order, not id order, so shuffles/reorders change the
    // turn sequence while ids stay stable.
    QList<int> keys;
    keys.reserve(players.size());
    for (int id : game.seatOrder) {
        if (players.contains(id)) {
            keys.append(id);
        }
    }
    for (int id : players.keys()) {
        if (!keys.contains(id)) {
            keys.append(id);
        }
    }
    const rules::CardScriptLibrary *standingLibrary =
        game.room && game.room->getServer() ? game.room->getServer()->getCardScriptLibrary() : nullptr;
    // Whether an extra or a skipped turn of this player can be handled here: false when a line the server can't apply
    // may change how their turn begins.
    const auto turnAllowed = [this, &players, standingLibrary](int playerId) {
        const effectsupport::EventSubject whose{qobject_cast<Server_Player *>(players.value(playerId)), {}};
        return !game.automateCardEffects || !game.gameStarted || !standingLibrary ||
               effectsupport::eventGate(&game, *standingLibrary, serverrules::livePlayers(&game),
                                        rules::ReplacementSpec::BeginTurnEvent, nullptr, {}, {}, false, false, {},
                                        QStringLiteral("BeginTurn"), QStringLiteral("nextTurn"), nullptr, whose)
                   .allowed();
    };
    // CR 500.7: extra turns go first, the most recently added one before the others. A turn its player skips
    // (500.11) is not taken, and the next one in the queue is.
    while (!game.rules->extraTurnQueue.isEmpty() && turnAllowed(game.rules->extraTurnQueue.constLast().playerId)) {
        const Server_Game::RulesState::PendingExtraTurn extraTurn = game.rules->extraTurnQueue.takeLast();
        const int extraPlayer = extraTurn.playerId;
        Server_AbstractPlayer *extra = players.value(extraPlayer);
        // BEGIN-TURN-SKIP: a standing "that player skips that turn instead" line drops the extra turn.
        if (standingSkipsExtraTurn(game, standingLibrary, extraPlayer) || !extra || extra->getConceded() ||
            game.takeSkippedTurn(extraPlayer)) {
            continue;
        }
        game.rolledFirstPlayer = -1;
        game.rules->startingExtraTurn = true;
        game.rules->startingExtraTurnSkipUntap = extraTurn.skipUntap;
        game.rules->startingExtraTurnDelayed = extraTurn.delayedTrigger;
        setActivePlayer(extraPlayer);
        game.rules->startingExtraTurn = false;
        game.rules->startingExtraTurnSkipUntap = false;
        game.rules->startingExtraTurnDelayed.reset();
        return;
    }
    int listPos = -1;
    if (game.activePlayer != -1) {
        // The seat order resumes after the last regular turn, not after an extra turn.
        const int fromSeat =
            game.rules->lastRegularTurnPlayer != -1 ? game.rules->lastRegularTurnPlayer : game.activePlayer;
        listPos = keys.indexOf(fromSeat);
        if (listPos < 0) {
            // The seat left the game: continue from the next remaining seat after it, in the turn direction.
            const int leftAt = game.seatHistory.indexOf(fromSeat);
            for (int step = 1; leftAt >= 0 && step < game.seatHistory.size(); ++step) {
                const int at = game.turnOrderReversed
                                   ? (leftAt + game.seatHistory.size() - step) % game.seatHistory.size()
                                   : (leftAt + step) % game.seatHistory.size();
                const int target = keys.indexOf(game.seatHistory.at(at));
                if (target >= 0) {
                    // Step from the seat before it so the loop below lands on it.
                    listPos = target + (game.turnOrderReversed ? 1 : -1);
                    break;
                }
            }
        }
    } else if (keys.contains(game.rolledFirstPlayer)) {
        // Step from the seat before the roll-off winner so the loop below lands on them.
        listPos = keys.indexOf(game.rolledFirstPlayer) + (game.turnOrderReversed ? 1 : -1);
    }
    game.rolledFirstPlayer = -1;
    do {
        if (game.turnOrderReversed) {
            --listPos;
            if (listPos < 0) {
                listPos = keys.size() - 1;
            }
        } else {
            ++listPos;
            if (listPos == keys.size()) {
                listPos = 0;
            }
        }
    } while (
        players.value(keys[listPos])->getConceded() ||
        (game.getTurnsToSkip(keys[listPos]) > 0 && turnAllowed(keys[listPos]) && game.takeSkippedTurn(keys[listPos])));

    // CR 800.4m: the seats of players who left (or conceded) between the last turn and this one are passed over, but
    // their turns would have begun: effects waiting for them end there, in turn order.
    game.rules->pendingSkippedSeats.clear();
    const QList<int> &history = game.seatHistory.isEmpty() ? keys : game.seatHistory;
    const int from = game.rules->lastRegularTurnPlayer != -1 ? game.rules->lastRegularTurnPlayer : game.activePlayer;
    int pos = history.indexOf(from);
    if (game.activePlayer != -1 && pos >= 0 && history.contains(keys[listPos])) {
        for (int step = 0; step < history.size(); ++step) {
            pos = game.turnOrderReversed ? (pos + history.size() - 1) % history.size() : (pos + 1) % history.size();
            const int seat = history.at(pos);
            if (seat == keys[listPos]) {
                break;
            }
            const Server_AbstractPlayer *there = players.value(seat, nullptr);
            if (!there || there->getConceded()) {
                game.rules->pendingSkippedSeats.append(seat);
            }
        }
    }

    setActivePlayer(keys[listPos]);
}

void TurnService::forgetPhasesReached(int firstPhase, int lastPhase)
{
    // An extra phase is a new step of its own (CR 500.8): its "at the beginning of" triggers and phase stops happen
    // again, though the same step earlier this turn already used them.
    for (int phase = qMax(0, firstPhase); phase <= lastPhase && phase < 31; ++phase) {
        game.rules->offeredPhasesThisTurn &= ~(1 << phase);
        game.rules->stopsNotifiedThisTurn &= ~(1 << phase);
    }
}

void TurnService::turnOverPhaseSkips()
{
    game.rules->phaseSkips.removeIf([](const Server_Game::RulesState::PhaseSkipEntry &entry) {
        return entry.live && entry.span != PhaseSkipSpan::NextOne;
    });
    for (Server_Game::RulesState::PhaseSkipEntry &entry : game.rules->phaseSkips) {
        entry.live = entry.live || entry.playerId == game.activePlayer;
    }
}

int TurnService::takePhaseSkip(int origin, int newPhase, bool *redirect)
{
    if (redirect) {
        *redirect = false;
    }
    if (!game.automateCardEffects || !game.gameStarted) {
        return -1;
    }
    // BEGINPHASE-SKIP: a permanent's "skip your draw step" line skips that step of the matching player's turn every
    // time and is never used up, so it goes before the queued skips (which stay for a later turn). Any step or phase
    // may be skipped (`Phase$ Untap`, `Upkeep`, ...); a move that lands in one is redirected past it.
    const rules::CardScriptLibrary *standingLibrary =
        game.room && game.room->getServer() ? game.room->getServer()->getCardScriptLibrary() : nullptr;
    if (newPhase > origin || origin < 0) {
        if (standingSkipsPhase(game, standingLibrary, newPhase)) {
            game.rules->offeredPhasesThisTurn |= 1 << newPhase;
            game.rules->stopsNotifiedThisTurn |= 1 << newPhase;
            if (redirect) {
                *redirect = true;
            }
            return newPhase;
        }
    }
    QList<phasetrack::Skip> view;
    for (const Server_Game::RulesState::PhaseSkipEntry &entry : game.rules->phaseSkips) {
        const bool applies = entry.live && entry.playerId == game.activePlayer;
        view.append({applies ? entry.phaseMask : 0u, int(entry.span)});
    }
    // One skip is used per step or phase skipped (CR 614.10a: two "skip your next" effects skip the next two). A move
    // that passes a skipped one without landing in it still uses it up: a manual jump past draw or combat spends it.
    const phasetrack::SkipMatch match = phasetrack::matchSkip(view, origin, newPhase);
    if (match.index == -1) {
        return -1;
    }
    const Server_Game::RulesState::PhaseSkipEntry taken = game.rules->phaseSkips.at(match.index);
    if (taken.span == PhaseSkipSpan::NextOne || taken.span == PhaseSkipSpan::NextOneThisTurn) {
        game.rules->phaseSkips.removeAt(match.index);
    } else {
        game.rules->phaseSkips[match.index].used = true;
    }
    // Nothing happens in a skipped step: no "at the beginning of" offers and no stop notices for it.
    for (int phase = match.runStart; phase <= match.runEnd; ++phase) {
        game.rules->offeredPhasesThisTurn |= 1 << phase;
        game.rules->stopsNotifiedThisTurn |= 1 << phase;
    }
    if (redirect) {
        *redirect = match.redirect;
    }
    return match.redirect ? match.runEnd : newPhase;
}

int TurnService::redirectPhase(int intendedPhase)
{
    // Extra phases come first: one inserted before the regular phase is the next one, so it is what a pending skip
    // skips. A skipped phase is then left at its end like one that was played, which brings the next inserted phase
    // or the place the game was headed to; that one may be skipped too. Each round uses up a skip or an inserted copy.
    int fromPhase = game.activePhase;
    while (true) {
        Server_Game::RulesState::ExtraPhaseRedirect redirect;
        redirect.origin = fromPhase;
        const int newPhase = game.rules->takeExtraPhaseRedirect(game, fromPhase, intendedPhase, redirect);
        bool skipRedirect = false;
        const int skippedTo = takePhaseSkip(redirect.origin, newPhase, &skipRedirect);
        if (skippedTo == -1 || !skipRedirect) {
            return newPhase;
        }
        game.rules->startingExtraPhase = {}; // a skipped extra phase never begins
        fromPhase = redirect.began ? qMin(redirect.exitPhase, skippedTo) : skippedTo;
        intendedPhase = fromPhase + 1;
    }
}

bool TurnService::isExtraTurn() const
{
    return game.rules->currentTurnIsExtra;
}

bool TurnService::isMainPhase(int phase)
{
    return phase == Server_Game::MAIN1_PHASE || phase == Server_Game::MAIN2_PHASE;
}

int TurnService::getActivePlayer() const
{
    return game.activePlayer;
}

int TurnService::getTurnNumber() const
{
    return game.turnNumber;
}

int TurnService::getTurnsTaken(int playerId) const
{
    return game.turnsTaken.value(playerId);
}

int TurnService::getActivePhase() const
{
    return game.activePhase;
}
