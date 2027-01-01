/***************************************************************************
 *   Copyright (C) 2008 by Max-Wilhelm Bruker   *
 *   brukie@laptop   *
 *                                                                         *
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 2 of the License, or     *
 *   (at your option) any later version.                                   *
 *                                                                         *
 *   This program is distributed in the hope that it will be useful,       *
 *   but WITHOUT ANY WARRANTY; without even the implied warranty of        *
 *   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the         *
 *   GNU General Public License for more details.                          *
 *                                                                         *
 *   You should have received a copy of the GNU General Public License     *
 *   along with this program; if not, write to the                         *
 *   Free Software Foundation, Inc.,                                       *
 *   59 Temple Place - Suite 330, Boston, MA  02111-1307, USA.             *
 ***************************************************************************/
#include "server_game.h"

#include "../server.h"
#include "../server_database_interface.h"
#include "../server_protocolhandler.h"
#include "../server_room.h"
#include "effect_duration.h"
#include "game/copy_origin.h"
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

namespace serverrules
{
bool changeController(Server_Game *game,
                      Server_Card *card,
                      Server_Player *to,
                      GameEventStorage &ges,
                      bool allowAttached = true);
} // namespace serverrules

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
#include <libcockatrice/rules/link_specs/game_link_spec.h>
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

Server_Game::Server_Game(const GameConfig &config, Server_Room *_room)
    : QObject(), rules(std::make_unique<RulesState>()), held(std::make_unique<HeldMembers>()), journal(held->journal),
      room(_room), nextPlayerId(0), hostId(0), creatorInfo(new ServerInfo_User(config.creatorInfo)), gameStarted(false),
      gameClosed(false), gameId(config.gameId), description(config.description.simplified()), password(config.password),
      maxPlayers(config.maxPlayers), gameTypes(config.gameTypes), activePlayer(-1), activePhase(-1),
      onlyBuddies(config.onlyBuddies), onlyRegistered(config.onlyRegistered),
      spectatorsAllowed(config.spectatorsAllowed), spectatorsNeedPassword(config.spectatorsNeedPassword),
      spectatorsCanTalk(config.spectatorsCanTalk), spectatorsSeeEverything(config.spectatorsSeeEverything),
      startingLifeTotal(config.startingLifeTotal), shareDecklistsOnLoad(config.shareDecklistsOnLoad),
      shufflePlayers(config.shufflePlayers), commanderRules(config.commanderRules),
      automateCardEffects(config.automateCardEffects), prereleaseEvent(config.prereleaseEvent),
      draftEvent(config.draftEvent), sealedCommander(config.sealedCommander), prereleaseCode(config.prereleaseCode),
      commanderPartyRuleset(config.commanderPartyRuleset), commanderParty(held->commanderParty),
      pendingTriggerEvents(held->pendingTriggerEvents), inactivityCounter(0), startTimeOfThisGame(0), secondsElapsed(0),
      firstGameStarted(false), turnOrderReversed(false), startTime(QDateTime::currentDateTime()), pingClock(nullptr),
      deckValidationStrategy(new Server_DefaultDeckValidationStrategy),
      lifecycleStrategy(new Server_DefaultLifecycleStrategy), matchResultStrategy(new Server_NullMatchResultStrategy),
      gameMutex()
{
    registerTurnHooks();
    draftSecret = QRandomGenerator::system()->generate64();
    if (prereleaseEvent) {
        lifecycleStrategy.reset(new Server_PrereleaseLobbyLifecycle);
        deckValidationStrategy.reset(new Server_PrereleaseDeckValidation(
            gameId, Server_PrereleaseDeckValidation::fromConfig(sealedCommander, config.commanderLimited)));
    }
    if (draftEvent) {
        // The drafted pool lives in the same store as a prerelease pool, but the deck must come from it. A
        // Commander draft (grouped with sealed Commander) also needs a commander and 60 cards; a regular draft
        // only needs a pool-legal 40-card deck.
        deckValidationStrategy.reset(new Server_DraftDeckValidation(gameId, commanderRules));
    }
    commanderParty.init(this, rules::party::findRuleset(commanderPartyRuleset));
    currentReplay = new GameReplay;
    currentReplay->set_replay_id(room->getServer()->getDatabaseInterface()->getNextReplayId());

    connect(this, &Server_Game::sigStartGameIfReady, this, &Server_Game::doStartGameIfReady, Qt::QueuedConnection);

    getInfo(*currentReplay->mutable_game_info());

    if (room->getServer()->getGameShouldPing()) {
        pingClock = new QTimer(this);
        connect(pingClock, &QTimer::timeout, this, &Server_Game::pingClockTimeout);
        pingClock->start(1000);
    }
}

Server_Game::~Server_Game()
{
    flushGaps(QStringLiteral("shutdown")); // a live game still reports what it could not automate
    room->gamesLock.lockForWrite();
    gameMutex.lock();

    gameClosed = true;
    sendGameEventContainer(prepareGameEvent(Event_GameClosed(), -1));
    for (auto *participant : participants.values()) {
        room->getServer()->removePersistentPlayer(QString::fromStdString(participant->getUserInfo()->name()),
                                                  room->getId(), gameId, participant->getPlayerId());
        participant->prepareDestroy();
    }
    participants.clear();
    rules->resolveHistory.clear();
    delete undoStatePtr;

    room->removeGame(this);
    delete creatorInfo;
    creatorInfo = nullptr;

    gameMutex.unlock();
    room->gamesLock.unlock();
    currentReplay->set_duration_seconds(secondsElapsed - startTimeOfThisGame);
    replayList.append(currentReplay);
    storeGameInformation();

    for (auto *replay : replayList) {
        delete replay;
    }
    replayList.clear();

    room = nullptr;
    currentReplay = nullptr;
    creatorInfo = nullptr;

    if (pingClock) {
        delete pingClock;
        pingClock = nullptr;
    }

    qDebug() << "Server_Game destructor: gameId=" << gameId;
    deleteLater();
}

void Server_Game::storeGameInformation()
{
    const ServerInfo_Game &gameInfo = replayList.first()->game_info();

    Event_ReplayAdded replayEvent;
    ServerInfo_ReplayMatch *replayMatchInfo = replayEvent.mutable_match_info();
    replayMatchInfo->set_game_id(gameInfo.game_id());
    replayMatchInfo->set_room_name(room->getName().toStdString());
    replayMatchInfo->set_time_started(QDateTime::currentDateTime().addSecs(-secondsElapsed).toSecsSinceEpoch());
    replayMatchInfo->set_length(secondsElapsed);
    replayMatchInfo->set_game_name(gameInfo.description());

    const QStringList &allGameTypes = room->getGameTypes();
    QStringList _gameTypes;
    for (int i = gameInfo.game_types_size() - 1; i >= 0; --i) {
        const int gameTypeId = gameInfo.game_types(i);
        if (gameTypeId < 0 || gameTypeId >= allGameTypes.size()) {
            continue; // never index out of bounds on a stored game type
        }
        _gameTypes.append(allGameTypes[gameTypeId]);
    }

    for (const auto &playerName : allPlayersEver) {
        replayMatchInfo->add_player_names(playerName.toStdString());
    }

    for (int i = 0; i < replayList.size(); ++i) {
        ServerInfo_Replay *replayInfo = replayMatchInfo->add_replay_list();
        replayInfo->set_replay_id(replayList[i]->replay_id());
        replayInfo->set_replay_name(gameInfo.description());
        replayInfo->set_duration(replayList[i]->duration_seconds());
    }

    SessionEvent *sessionEvent = Server_ProtocolHandler::prepareSessionEvent(replayEvent);
    Server *server = room->getServer();
    server->clientsLock.lockForRead();
    for (auto userName : allPlayersEver + allSpectatorsEver) {
        Server_AbstractUserInterface *userHandler = server->findUser(userName);
        if (userHandler && server->getStoreReplaysEnabled()) {
            userHandler->sendProtocolItem(*sessionEvent);
        }
    }
    server->clientsLock.unlock();
    delete sessionEvent;

    if (server->getStoreReplaysEnabled()) {
        server->getDatabaseInterface()->storeGameInformation(room->getName(), _gameTypes, gameInfo, allPlayersEver,
                                                             allSpectatorsEver, replayList);
    }
}

void Server_Game::pingClockTimeout()
{
    QMutexLocker locker(&gameMutex);
    ++secondsElapsed;

    if (automateCardEffects && rules->gapRecorderPtr && !rules->gapRecorderPtr->empty()) {
        if (rules->gapFlushDeadline < 0) {
            rules->gapFlushDeadline = secondsElapsed + GAP_LIVE_FLUSH_DELAY_SECONDS;
        } else if (secondsElapsed >= rules->gapFlushDeadline) {
            flushGaps(QStringLiteral("live"));
        }
    } else {
        rules->gapFlushDeadline = -1;
    }

    GameEventStorage ges;
    ges.setGameEventContext(Context_PingChanged());
    rewindvote::tick(this, ges); // UNDO-S4: a rewind request nobody answered in time is cancelled

    if (rules->pendingResolve && secondsElapsed >= rules->pendingResolve->deadline) {
        closePrompt(Event_PromptClosed::TIMEOUT, QStringLiteral("nobody answered in time"), ges);
        openDeferredEnterPrompt(ges);
        flushRulesState(ges); // the enters triggers this may have put on the stack
    }
    const QList<PendingResolve> spliceOffers = rules->spliceOffers;
    for (const PendingResolve &offer : spliceOffers) {
        if (secondsElapsed >= offer.deadline) {
            closeSpliceOffer(offer.promptId, Event_PromptClosed::TIMEOUT, QStringLiteral("nobody answered in time"),
                             ges);
        }
    }
    syncSpliceOffers(ges);

    bool allPlayersInactive = true;
    int playerCount = 0;
    for (auto *participant : participants) {
        if (participant == nullptr) {
            continue;
        }

        if (!participant->isSpectator()) {
            ++playerCount;
        }

        if (participant->updatePingTime()) {
            Event_PlayerPropertiesChanged event;
            event.mutable_player_properties()->set_ping_seconds(participant->getPingTime());
            ges.enqueueGameEvent(event, participant->getPlayerId());
        }

        if ((participant->getPingTime() != -1) &&
            (!participant->isSpectator() || participant->getPlayerId() == hostId)) {
            allPlayersInactive = false;
        }
    }
    flushRewindResync(ges); // a timed-out search question ends its CR 722.2 view with the commandless tick
    ges.sendToGame(this);

    const int maxTime = room->getServer()->getMaxGameInactivityTime();
    if (allPlayersInactive) {
        if (playerCount == 0 || ((maxTime > 0) && (++inactivityCounter >= maxTime))) {
            deleteLater();
        }
    } else {
        inactivityCounter = 0;
    }
}

int Server_Game::promptDeadline() const
{
    return secondsElapsed + qMax(1, room->getServer()->getPromptTimeoutSeconds());
}

namespace
{
/// Whether the player asked by @p pending can't know what @p card is: it is face down on the battlefield or the stack
/// of @p holderId, another player.
bool faceDownForResponder(const PendingResolve &pending, const Server_Card *card, int holderId)
{
    const Server_CardZone *zone = card ? card->getZone() : nullptr;
    const int askedId = pending.responderId >= 0 ? pending.responderId : pending.casterId;
    return zone && card->getFaceDown() && holderId != askedId &&
           (zone->getName() == QLatin1String(ZoneNames::TABLE) || zone->getName() == QLatin1String(ZoneNames::STACK));
}
} // namespace

void Server_Game::fillPrompt(ServerInfo_Prompt *out, const PendingResolve &pending, bool withOptions) const
{
    out->set_prompt_id(pending.promptId);
    // KW-MIRACLE: the drawn card is hidden, so neither the kind nor the option count may tell the others that it is a
    // card with two halves to choose from.
    const bool hidesFaces = pending.miracle && !withOptions;
    out->set_kind(static_cast<ServerInfo_Prompt::Kind>(hidesFaces ? PromptSpec::UnlessPay : pending.spec.kind));
    out->set_caster_player_id(pending.casterId);
    out->set_responder_player_id(pending.responderId);
    if (!pending.spec.hidesSource || withOptions) {
        // A source in a hidden zone (a card in hand) is named only to the responder.
        out->set_source_card_id(pending.cardId);
        out->set_source_card_name(pending.cardName.toStdString());
    }

    const bool hiddenChoice =
        !withOptions &&
        std::any_of(pending.spec.options.begin(), pending.spec.options.end(), [](const PromptOption &option) {
            return option.zoneName == QLatin1String(ZoneNames::HAND) ||
                   option.zoneName == QLatin1String(ZoneNames::DECK) ||
                   option.zoneName == QLatin1String(ZoneNames::SIDEBOARD);
        });
    // Whole-hand choices (Balance, Connive) already hide the hand size through hidesAmounts. A choice from a hidden
    // zone also hides how many cards match (#3131).
    if ((pending.spec.hidesAmounts || hiddenChoice) && !withOptions) {
        // The text can name the amount too ("choose up to 3 cards"). A choice from a hidden zone also hides how
        // many matching cards there are (#3131).
        out->set_text("Making a choice that depends on hidden cards");
    } else {
        out->set_text(pending.spec.text.toStdString());
        out->set_min(pending.spec.min);
        out->set_max(pending.spec.max);
        const int listed = hidesFaces ? 2 : int(pending.spec.options.size());
        out->set_total(pending.spec.kind == PromptSpec::Divide ? pending.spec.total : listed);
    }
    out->set_seconds_left(qMax(0, pending.deadline - secondsElapsed));
    out->set_step(pending.spec.step);
    if (!withOptions) {
        return;
    }
    std::optional<serverrules::BoardEvalScope> evalScope;
    if (automateCardEffects && !pending.spec.options.isEmpty()) {
        if (const rules::CardScriptLibrary *library =
                room && room->getServer() ? room->getServer()->getCardScriptLibrary() : nullptr) {
            evalScope.emplace(const_cast<Server_Game *>(this), *library);
        }
    }
    for (const PromptOption &o : pending.spec.options) {
        ServerInfo_Prompt::Option *option = out->add_options();
        option->set_label(o.label.toStdString());
        if (!o.group.isEmpty()) {
            option->set_group(o.group.toStdString());
        }
        option->set_player_id(o.playerId);
        if (pending.spec.kind == PromptSpec::Divide || pending.spec.kind == PromptSpec::PickAmounts) {
            option->set_suggested(o.suggested);
        }
        if (pending.spec.kind == PromptSpec::PickAmounts) {
            option->set_max(o.max);
        }
        if (o.cardId >= 0) {
            option->set_zone_name(o.zoneName.toStdString());
            option->set_card_id(o.cardId);
            Server_AbstractPlayer *owner = getPlayers().value(o.playerId, nullptr);
            Server_CardZone *zone = owner ? owner->getZones().value(o.zoneName) : nullptr;
            if (Server_Card *card = zone ? zone->getCard(o.cardId) : nullptr) {
                card->getInfo(option->mutable_card());
                // The handlers label an option with the card's own name; the card info above already leaves it out.
                if (!card->getName().isEmpty() && faceDownForResponder(pending, card, o.playerId)) {
                    QString label = o.label;
                    label.replace(card->getName(), QStringLiteral("a face-down card"));
                    option->set_label(label.toStdString());
                }
            }
        }
    }
}

void Server_Game::openPrompt(const PendingResolve &pending, GameEventStorage &ges)
{
    // OPTIONAL-UNTAP: another question replacing an open untap one must not drop that permanent; it is asked again
    // later.
    if (rules->pendingResolve && rules->pendingResolve->optionalUntap && !pending.optionalUntap) {
        rules->optionalUntapAsk.prepend(rules->pendingResolve->cardId);
    }
    rules->pendingResolve = pending;
    undoentries::notePromptOpened(this, *rules->pendingResolve);
    if (pending.spec.searchSearcherId >= 0) {
        markRewindResync(); // CR 722.2: the controller's view of the searcher's hidden cards changed
    }
    // The hand goes out before the question, so the chooser has seen every card (not only the legal picks).
    if (auto *owner = getPlayers().value(pending.spec.shownHandOf, nullptr)) {
        if (Server_CardZone *hand = owner->getZones().value(ZoneNames::HAND)) {
            effectsupport::showHand(owner, hand, pending.spec.shownCardIds, pending.spec.shownToAll,
                                    pending.responderId, ges);
        }
    }
    Event_PromptRequest full;
    fillPrompt(full.mutable_prompt(), pending, true);
    Event_PromptRequest stripped;
    fillPrompt(stripped.mutable_prompt(), pending, false);
    // CR 722.2: on a controlled search the full question goes to everyone who may see private events of the searcher
    // OR the responder (the responder, its turn/test controller included). Keying it to the searcher reaches both
    // through canSeePrivateEventsFor/controlsSearchOf; everyone else gets the stripped prompt.
    const int promptPrivateId =
        pending.spec.searchSearcherId >= 0 ? pending.spec.searchSearcherId : pending.responderId;
    ges.enqueueGameEvent(full, pending.casterId, GameEventStorageItem::SendToPrivate, promptPrivateId);
    ges.enqueueGameEvent(stripped, pending.casterId, GameEventStorageItem::SendToOthers);
}

namespace
{
/// Whether @p text names @p name as a whole ("Fire" is not in "Firebolt").
bool namesCard(const QString &text, const QString &name)
{
    if (name.isEmpty() || !text.contains(name)) {
        return false;
    }
    const QRegularExpression whole(QStringLiteral("(?<!\\w)%1(?!\\w)").arg(QRegularExpression::escape(name)),
                                   QRegularExpression::UseUnicodePropertiesOption);
    return whole.match(text).hasMatch();
}

using effectsupport::isPublicCard;

/// The names in @p text of cards that aren't public (in a hand, a library or a sideboard, or face down), each with the
/// players who know such a card: its owner, except in their library or face down in exile, and the responder of
/// @p pending when it was one of the options they were shown. When a public card has the name too, both players of
/// @p pending know it, and copies in a library alone don't make it hidden.
QMap<QString, QSet<int>>
hiddenNamesIn(const QString &text, const QList<Server_AbstractPlayer *> &players, const PendingResolve &pending)
{
    QMap<QString, QSet<int>> names;
    QSet<QString> publicNames;
    QSet<QString> outsideLibraries;
    for (const Server_AbstractPlayer *player : players) {
        for (const Server_CardZone *zone : player->getZones()) {
            const QString zoneName = zone->getName();
            const bool library = zoneName == QLatin1String(ZoneNames::DECK);
            for (const Server_Card *card : zone->getCards()) {
                const QString name = card->getName();
                if (!namesCard(text, name)) {
                    continue;
                }
                if (isPublicCard(card)) {
                    publicNames.insert(name);
                    continue;
                }
                if (!library) {
                    outsideLibraries.insert(name);
                }
                QSet<int> &knownTo = names[name];
                if (!library && zoneName != QLatin1String(ZoneNames::EXILE)) {
                    knownTo.insert(player->getPlayerId());
                }
                // An option for a library card carries its position, not its id, so the label says which card it is.
                for (const PromptOption &option : pending.spec.options) {
                    if (option.playerId == player->getPlayerId() && option.zoneName == zoneName &&
                        namesCard(option.label, name) && !faceDownForResponder(pending, card, option.playerId)) {
                        knownTo.insert(pending.responderId);
                    }
                }
            }
        }
    }
    for (const QString &name : std::as_const(publicNames)) {
        if (!outsideLibraries.contains(name)) {
            names.remove(name);
        } else {
            names[name] << pending.casterId << pending.responderId;
        }
    }
    return names;
}
} // namespace

void Server_Game::enqueuePromptNotice(const PendingResolve &pending,
                                      const QString &why,
                                      const std::function<Event_GameLogNotice(const QString &, const QString &)> &build,
                                      GameEventStorage &ges) const
{
    const QMap<QString, QSet<int>> hiddenNames = hiddenNamesIn(why, getPlayers().values(), pending);
    if (!pending.spec.hidesSource && hiddenNames.isEmpty()) {
        ges.enqueueGameEvent(build(pending.cardName, why), pending.casterId);
        return;
    }
    const auto knowsAll = [&hiddenNames](int playerId) {
        return std::all_of(hiddenNames.cbegin(), hiddenNames.cend(),
                           [playerId](const QSet<int> &knownTo) { return knownTo.contains(playerId); });
    };
    const QString neutral = QStringLiteral("the answer no longer fits, because of a card you can't see");
    const int askedId = pending.responderId >= 0 ? pending.responderId : pending.casterId;
    int toldId = askedId;
    bool tellWhy = knowsAll(askedId);
    if (!hiddenNames.isEmpty() && askedId != pending.casterId && !pending.spec.hidesSource) {
        // The card may be the caster's. When both know a card of that name, whose it was can't be told: neither hears.
        const bool casterKnows = knowsAll(pending.casterId);
        toldId = casterKnows ? pending.casterId : askedId;
        tellWhy = tellWhy != casterKnows;
    }
    ges.enqueueGameEvent(build(pending.cardName, tellWhy ? why : neutral), pending.casterId,
                         GameEventStorageItem::SendToPrivate, toldId);
    ges.enqueueGameEvent(build(pending.spec.hidesSource ? QStringLiteral("a card") : pending.cardName,
                               hiddenNames.isEmpty() ? why : neutral),
                         pending.casterId, GameEventStorageItem::SendToOthers);
}

namespace
{
struct HiddenNames
{
    bool any = false;            ///< the text names a card that not everyone can see
    bool unknownToActor = false; ///< ... and one the acting player has no copy of
};

/// Looks for the names of hidden cards in @p text. A name some public card has too is public, except that with
/// @p strict a copy outside the libraries (in a hand, say) still makes it hidden. @p announced is a name everyone is
/// told anyway.
HiddenNames findHiddenNames(const QString &text,
                            const QList<Server_AbstractPlayer *> &players,
                            int actorId,
                            bool strict,
                            const QString &announced = {})
{
    struct Copies
    {
        bool inPublic = false;
        bool inLibrary = false;
        bool elsewhere = false;
        bool ofActor = false;
    };
    QHash<QString, Copies> named;
    if (text.isEmpty()) {
        return {};
    }
    for (const Server_AbstractPlayer *player : players) {
        for (const Server_CardZone *zone : player->getZones()) {
            for (const Server_Card *card : zone->getCards()) {
                const QString name = card->getName();
                if (name == announced || (!named.contains(name) && !namesCard(text, name))) {
                    continue;
                }
                Copies &copies = named[name];
                if (isPublicCard(card)) {
                    copies.inPublic = true;
                    continue;
                }
                (zone->getName() == QLatin1String(ZoneNames::DECK) ? copies.inLibrary : copies.elsewhere) = true;
                copies.ofActor |= player->getPlayerId() == actorId;
            }
        }
    }
    // "Forest" in a reason is nearly always the land type, so it never costs the acting player the reason.
    static const QSet<QString> landTypes = {QStringLiteral("Plains"), QStringLiteral("Island"), QStringLiteral("Swamp"),
                                            QStringLiteral("Mountain"), QStringLiteral("Forest")};
    HiddenNames found;
    for (auto it = named.cbegin(); it != named.cend(); ++it) {
        const Copies &copies = it.value();
        if ((copies.inLibrary || copies.elsewhere) && (!copies.inPublic || (strict && copies.elsewhere))) {
            found.any = true;
            found.unknownToActor |= !copies.inPublic && !copies.ofActor && !landTypes.contains(it.key());
        }
    }
    return found;
}
} // namespace

void Server_Game::enqueueRefusal(const Event_GameLogNotice &notice,
                                 int actorId,
                                 const Server_Card *source,
                                 GameEventStorage &ges,
                                 RefusalAbout about,
                                 const QString &nameForOthers) const
{
    const QList<Server_AbstractPlayer *> players = getPlayers().values();
    const bool strict = about == RefusalAbout::Resolve;
    // A spell the server can't resolve is resolved by hand, in the open: the notice names it to everyone, so its reason
    // may too, whatever else is in a hand.
    const QString announced =
        strict && nameForOthers.isEmpty() ? QString::fromStdString(notice.card_name()) : QString();
    const HiddenNames inReason =
        findHiddenNames(QString::fromStdString(notice.reason()), players, actorId, strict, announced);
    const bool hiddenSource =
        source ? !isPublicCard(source)
               : !strict && findHiddenNames(QString::fromStdString(notice.card_name()), players, actorId, false).any;
    if (!hiddenSource && !inReason.any && nameForOthers.isEmpty()) {
        ges.enqueueGameEvent(notice, actorId);
        return;
    }
    const std::string neutral = "the reason is about a card you can't see";
    Event_GameLogNotice told = notice;
    if (inReason.unknownToActor) {
        told.set_reason(neutral);
    }
    Event_GameLogNotice stripped = notice;
    if (hiddenSource || inReason.any) {
        stripped.set_reason(neutral);
    }
    if (hiddenSource) {
        if (!notice.card_name().empty()) {
            stripped.set_card_name("a card");
        }
        // The id of a face-down permanent is public; one in a hand would tell which card is played later.
        const Server_CardZone *zone = source ? source->getZone() : nullptr;
        if (!zone || zone->getName() == QLatin1String(ZoneNames::HAND) ||
            zone->getName() == QLatin1String(ZoneNames::DECK) ||
            zone->getName() == QLatin1String(ZoneNames::SIDEBOARD)) {
            stripped.clear_card_id();
        }
    }
    if (!nameForOthers.isEmpty()) {
        stripped.set_card_name(nameForOthers.toStdString());
    }
    ges.enqueueGameEvent(told, actorId, GameEventStorageItem::SendToPrivate, actorId);
    ges.enqueueGameEvent(stripped, nameForOthers.isEmpty() ? actorId : -1, GameEventStorageItem::SendToOthers);
}

void Server_Game::closePrompt(int reason, const QString &why, GameEventStorage &ges)
{
    if (!rules->pendingResolve) {
        return;
    }
    const PendingResolve pending = *rules->pendingResolve;
    rules->pendingResolve.reset();
    undoentries::notePromptClosed(this, pending);
    if (pending.spec.searchSearcherId >= 0) {
        markRewindResync(); // CR 722.2: an ended search control no longer shows the searcher's hidden cards
    }
    const GameEventStorage::ResolvedByScope resolvedBy(ges, pending.casterId, pending.resolvedById);
    Event_PromptClosed closed;
    closed.set_prompt_id(pending.promptId);
    closed.set_reason(static_cast<Event_PromptClosed::Reason>(reason));
    ges.enqueueGameEvent(closed, pending.casterId);
    if (!why.isEmpty()) {
        if (reason == Event_PromptClosed::STALE) {
            // GAP-LOG-3: an answer the board no longer fits; the effect is left to the players
            gaplog::noteResolveGap(this, QStringLiteral("refused:prompt-stale"), pending.cardName, {}, {}, why,
                                   QStringLiteral("prompt"));
        }
        enqueuePromptNotice(
            pending, why,
            [](const QString &cardName, const QString &reasonText) {
                return gaplog::resolveRefusedNotice(-1, cardName, {}, reasonText, true);
            },
            ges);
    }
    rules->enterPrompts.closed(this, pending, reason == Event_PromptClosed::ANSWERED, ges);
    // OPTIONAL-UNTAP: no answer means the permanent untaps as usual; the next held one is asked about.
    if (pending.optionalUntap && reason != Event_PromptClosed::ANSWERED) {
        untapOptionalCard(pending, ges);
        askOptionalUntaps(ges);
    }
    // KW-OPENING-HAND: no answer declines; the next player is asked.
    if (pending.openingHand && reason != Event_PromptClosed::ANSWERED) {
        if (pending.openingHandExile && !pending.spec.options.isEmpty()) {
            exileFromOpeningHand(pending.casterId, pending.spec.options.first().key, ges); // it is not optional
        }
        askOpeningHand(ges);
    }
    // KW-MADNESS: an unanswered question puts the card into the graveyard (an answer handles its own outcome).
    if (pending.madness && reason != Event_PromptClosed::ANSWERED) {
        if (auto *owner = qobject_cast<Server_Player *>(getPlayers().value(pending.casterId, nullptr))) {
            owner->madnessToGraveyard(pending.cardId, ges);
        }
    }
    // KW-CREW-COST: the Crew cost was never paid, so the activation did not happen: the ability leaves the stack.
    if (pending.crewNeeded >= 0 && (reason == Event_PromptClosed::CANCELLED || reason == Event_PromptClosed::TIMEOUT ||
                                    reason == Event_PromptClosed::STALE)) {
        auto *activator = qobject_cast<Server_Player *>(getPlayers().value(pending.casterId, nullptr));
        Server_CardZone *stackZone = activator ? activator->getZones().value(ZoneNames::STACK) : nullptr;
        Server_CardZone *graveZone = activator ? activator->getZones().value(ZoneNames::GRAVE) : nullptr;
        if (stackZone && graveZone && stackZone->getCard(pending.cardId)) {
            CardToMove move;
            move.set_card_id(pending.cardId);
            mutators::moveCard(activator, ges, stackZone, {&move}, graveZone, 0, 0);
        }
    }
    // PROMPT-AFTER: a question that showed the cards about to be drawn is not simply forgotten.
    if (pending.revealsDraw && (reason == Event_PromptClosed::CANCELLED || reason == Event_PromptClosed::TIMEOUT ||
                                reason == Event_PromptClosed::STALE)) {
        auto *caster = qobject_cast<Server_Player *>(getPlayers().value(pending.casterId, nullptr));
        if (caster) {
            caster->drawThenManual(pending, why, ges);
        }
    }
    rules->spliceOfferHidden = true;
}

const PendingResolve *Server_Game::spliceOfferById(int promptId) const
{
    for (const PendingResolve &offer : std::as_const(rules->spliceOffers)) {
        if (offer.promptId == promptId) {
            return &offer;
        }
    }
    return nullptr;
}

const PendingResolve *Server_Game::spliceOfferFor(int casterId, int cardId) const
{
    for (const PendingResolve &offer : std::as_const(rules->spliceOffers)) {
        if (offer.casterId == casterId && offer.cardId == cardId) {
            return &offer;
        }
    }
    return nullptr;
}

void Server_Game::sendSpliceOffer(const PendingResolve &offer, GameEventStorage &ges)
{
    rules->sentSpliceOffers.insert(offer.promptId, offer.responderId);
    rules->spliceOfferSent = true;
    Event_PromptRequest request;
    fillPrompt(request.mutable_prompt(), offer, true);
    ges.enqueuePrivateAside(request, offer.casterId, offer.responderId);
}

void Server_Game::openSpliceOffer(PendingResolve offer, GameEventStorage &ges)
{
    offer.promptId = rules->nextSpliceOfferId++;
    rules->spliceOffers.append(offer);
    sendSpliceOffer(offer, ges);
}

void Server_Game::closeSpliceOffer(int promptId, int reason, const QString &why, GameEventStorage &ges)
{
    const PendingResolve *open = spliceOfferById(promptId);
    if (!open) {
        return;
    }
    const PendingResolve offer = *open;
    rules->spliceOffers.removeIf([promptId](const PendingResolve &other) { return other.promptId == promptId; });
    rules->sentSpliceOffers.remove(promptId);
    Event_PromptClosed closed;
    closed.set_prompt_id(promptId);
    closed.set_reason(static_cast<Event_PromptClosed::Reason>(reason));
    ges.enqueuePrivateAside(closed, offer.casterId, offer.responderId);
    if (!why.isEmpty()) {
        const Event_GameLogNotice offerNotice = gaplog::resolveRefusedNotice(-1, offer.cardName, {}, why, true);
        ges.enqueuePrivateAside(offerNotice, offer.casterId, offer.responderId);
    }
    rules->spliceOfferHidden = true;
    // Turned down or run out: it is settled, so no undo of something else asks it again.
    const Server_AbstractPlayer *caster = getPlayers().value(offer.casterId, nullptr);
    Server_CardZone *stack = caster ? caster->getZones().value(ZoneNames::STACK, nullptr) : nullptr;
    Server_Card *spell = stack ? stack->getCard(offer.cardId) : nullptr;
    if (spell && !spell->getSpliceChosen() &&
        (reason == Event_PromptClosed::CANCELLED || reason == Event_PromptClosed::TIMEOUT)) {
        spell->setSplicedCardIds({});
    }
}

void Server_Game::syncSpliceOffers(GameEventStorage &ges)
{
    if (rules->spliceOffers.isEmpty() && rules->sentSpliceOffers.isEmpty()) {
        rules->spliceOfferSent = false;
        rules->spliceOfferHidden = false;
        return;
    }
    const QList<PendingResolve> offers = rules->spliceOffers;
    for (const PendingResolve &offer : offers) {
        const Server_AbstractPlayer *caster = getPlayers().value(offer.casterId, nullptr);
        Server_CardZone *stack =
            caster && !caster->getConceded() ? caster->getZones().value(ZoneNames::STACK, nullptr) : nullptr;
        const Server_Card *spell = stack ? stack->getCard(offer.cardId) : nullptr;
        if (!spell || spell->getSpliceChosen()) {
            closeSpliceOffer(offer.promptId, Event_PromptClosed::CANCELLED, {}, ges);
        }
    }
    const QMap<int, int> sent = rules->sentSpliceOffers;
    for (auto it = sent.constBegin(); it != sent.constEnd(); ++it) {
        if (!spliceOfferById(it.key())) { // an undo took it back
            rules->sentSpliceOffers.remove(it.key());
            Event_PromptClosed closed;
            closed.set_prompt_id(it.key());
            closed.set_reason(Event_PromptClosed::CANCELLED);
            ges.enqueuePrivateAside(closed, it.value(), it.value());
        }
    }
    for (PendingResolve &offer : rules->spliceOffers) {
        // An undo restored it, or put back the deadline it had before (the clock closes an offer that runs out itself).
        if (!rules->sentSpliceOffers.contains(offer.promptId) || offer.deadline <= secondsElapsed) {
            offer.deadline = promptDeadline();
            sendSpliceOffer(offer, ges);
        }
    }
    // A client shows only the newest question it was sent. The table's question goes on top of an offer, and an open
    // offer is sent again once nothing hides it any more.
    if (rules->pendingResolve) {
        const PendingResolve &pending = *rules->pendingResolve;
        const bool covered =
            rules->spliceOfferSent &&
            std::any_of(rules->spliceOffers.cbegin(), rules->spliceOffers.cend(),
                        [&pending](const PendingResolve &offer) { return offer.responderId == pending.responderId; });
        if (covered) {
            Event_PromptRequest request;
            fillPrompt(request.mutable_prompt(), pending, true);
            // CR 722.2: as openPrompt, the searcher's private audience includes the responder and whoever acts for
            // the responder on a controlled search.
            const int promptPrivateId =
                pending.spec.searchSearcherId >= 0 ? pending.spec.searchSearcherId : pending.responderId;
            ges.enqueuePrivateAside(request, pending.casterId, promptPrivateId);
        }
    } else if (rules->spliceOfferHidden) {
        QMap<int, int> newest; // responder -> index
        for (int i = 0; i < rules->spliceOffers.size(); ++i) {
            newest.insert(rules->spliceOffers.at(i).responderId, i);
        }
        for (const int index : std::as_const(newest)) {
            sendSpliceOffer(rules->spliceOffers.at(index), ges);
        }
    }
    rules->spliceOfferSent = false;
    rules->spliceOfferHidden = false;
}

void Server_Game::cancelPromptFor(int playerId, GameEventStorage &ges)
{
    if (rules->pendingResolve &&
        (rules->pendingResolve->casterId == playerId || rules->pendingResolve->responderId == playerId)) {
        closePrompt(Event_PromptClosed::CANCELLED, QStringLiteral("the player left the game"), ges);
    }
    const QList<PendingResolve> offers = rules->spliceOffers;
    for (const PendingResolve &offer : offers) {
        if (offer.responderId == playerId) {
            closeSpliceOffer(offer.promptId, Event_PromptClosed::CANCELLED, {}, ges);
        }
    }
}

QMap<int, Server_AbstractPlayer *> Server_Game::getPlayers() const // copies pointers to new map
{
    QMap<int, Server_AbstractPlayer *> players;
    QMutexLocker locker(&gameMutex);
    for (int id : participants.keys()) {
        auto *participant = participants[id];
        if (!participant->isSpectator()) {
            players[id] = static_cast<Server_AbstractPlayer *>(participant);
        }
    }
    return players;
}

Server_AbstractPlayer *Server_Game::getPlayer(int id) const
{
    auto *participant = participants.value(id);
    if (participant && !participant->isSpectator()) {
        return static_cast<Server_AbstractPlayer *>(participant);
    } else {
        return nullptr;
    }
}

int Server_Game::getPlayerCount() const
{
    return participants.size() - getSpectatorCount();
}

QString Server_Game::participantAddress(const Server_AbstractParticipant *participant)
{
    if (participant == nullptr || participant->getUserInfo() == nullptr) {
        return QString();
    }
    return QString::fromStdString(participant->getUserInfo()->address());
}

int Server_Game::getSharedAddressCount(const Server_AbstractParticipant *participant) const
{
    const QString address = participantAddress(participant);
    if (address.isEmpty()) {
        return 1;
    }
    int count = 0;
    for (const Server_AbstractParticipant *other : participants) {
        if (participantAddress(other) == address) {
            ++count;
        }
    }
    return qMax(1, count);
}

void Server_Game::sendSharedAddressCount(Server_AbstractParticipant *participant)
{
    // A hint for pacing third-party requests (Scryfall's per-address limit), not game state: it goes
    // straight to the one participant instead of through the replay log.
    Event_PlayerPropertiesChanged event;
    event.mutable_player_properties()->set_player_id(participant->getPlayerId());
    event.mutable_player_properties()->set_shared_address_count(getSharedAddressCount(participant));
    GameEventContainer *cont = prepareGameEvent(event, participant->getPlayerId());
    participant->sendGameEvent(*cont);
    delete cont;
}

void Server_Game::sendSharedAddressCountUpdates(const QString &address, Server_AbstractParticipant *except)
{
    if (address.isEmpty()) {
        return;
    }
    for (auto *participant : participants) {
        if (participant != except && participantAddress(participant) == address) {
            sendSharedAddressCount(participant);
        }
    }
}

int Server_Game::getCardsInGame() const
{
    QMutexLocker locker(&gameMutex);

    int result = 0;
    for (auto *player : getPlayers()) {
        result += player->getCardCount();
    }
    return result;
}

int Server_Game::getSpectatorCount() const
{
    QMutexLocker locker(&gameMutex);

    int result = 0;
    for (Server_AbstractParticipant *participant : participants.values()) {
        if (participant->isSpectator()) {
            ++result;
        }
    }
    return result;
}

QList<Server_AbstractParticipant *> Server_Game::getParticipantsInSeatOrder() const
{
    // Players in seat order first (fall back to id order for seats predating
    // seatOrder), then spectators. Player ids are stable; only the ordering
    // changes on shuffle/reorder.
    QList<Server_AbstractParticipant *> ordered;
    ordered.reserve(participants.size());
    for (int id : seatOrder) {
        auto *participant = participants.value(id, nullptr);
        if (participant && !participant->isSpectator() && !ordered.contains(participant)) {
            ordered.append(participant);
        }
    }
    for (auto *participant : participants.values()) {
        if (!participant->isSpectator() && !ordered.contains(participant)) {
            ordered.append(participant);
        }
    }
    for (auto *participant : participants.values()) {
        if (participant->isSpectator()) {
            ordered.append(participant);
        }
    }
    return ordered;
}

/// QOL-UNDO-TO-POINT: the undoable resolves, oldest first, the 50 most recent, labelled as viewer @p viewerId sees
/// them. #2088: a face-down spell is named only for its controller and a judge (CR 708.6);
/// @p viewerSeesEverything is true for a judge, the replay and an omniscient spectator.
static void fillResolveHistoryEntries(const QList<ResolveRecord> &history,
                                      google::protobuf::RepeatedPtrField<ServerInfo_ResolveHistoryEntry> *out,
                                      int viewerId,
                                      bool viewerSeesEverything)
{
    // The 50 most recent actions, and the step entries among them (they are not counted).
    constexpr int MAX_PUBLISHED = 50;
    int firstPublished = int(history.size());
    for (int actions = 0; firstPublished > 0; --firstPublished) {
        if (!history.at(firstPublished - 1).step && ++actions > MAX_PUBLISHED) {
            break;
        }
    }
    for (int i = firstPublished; i < history.size(); ++i) {
        const ResolveRecord &record = history.at(i);
        ServerInfo_ResolveHistoryEntry *entry = out->Add();
        entry->set_id(record.id);
        if (record.kind == ResolveRecord::CombatDamage) {
            entry->set_kind(ServerInfo_ResolveHistoryEntry::COMBAT_DAMAGE);
            entry->set_label("Combat damage");
        } else {
            entry->set_kind(record.step                              ? ServerInfo_ResolveHistoryEntry::STEP
                            : record.kind == ResolveRecord::Snapshot ? ServerInfo_ResolveHistoryEntry::ACTION
                            : record.noSpell                         ? ServerInfo_ResolveHistoryEntry::STATE_BASED
                                                                     : ServerInfo_ResolveHistoryEntry::SPELL);
            const bool maySeeHiddenName = viewerSeesEverything || viewerId == record.casterPlayerId;
            entry->set_label(record.spellName.isEmpty() && record.noSpell
                                 ? "State-based action"
                                 : record.displayName(maySeeHiddenName).toStdString());
        }
        entry->set_controller_player_id(record.casterPlayerId);
        if (record.resolvedById != -1) {
            entry->set_resolved_by_player_id(record.resolvedById);
        }
        entry->set_turn(record.turn);
        entry->set_phase(record.phase);
        entry->set_active_player_id(record.activePlayerId);
        entry->set_group_id(record.groupId);
        entry->set_group_size(record.groupSize);
        entry->set_is_step(record.step);
        // A hidden card's identity follows the label's rule: only its controller and a judge get it.
        const bool mayKnowCard = !record.spellNameHidden || viewerSeesEverything || viewerId == record.casterPlayerId;
        if (!record.entryCardName.isEmpty() && mayKnowCard) {
            entry->set_card_name(record.entryCardName.toStdString());
            if (!record.entryCardProviderId.isEmpty()) {
                entry->set_card_provider_id(record.entryCardProviderId.toStdString());
            }
        }
    }
}

/// The stack order as clients get it, with the opponent who may resolve each entry too (@p resolvers, parallel).
static void fillStackOrder(const QList<StackRef> &order,
                           const QList<int> &resolvers,
                           google::protobuf::RepeatedPtrField<StackEntry> *out)
{
    for (int i = 0; i < order.size(); ++i) {
        StackEntry *entry = out->Add();
        entry->set_player_id(order.at(i).playerId);
        entry->set_card_id(order.at(i).cardId);
        if (resolvers.value(i, -1) != -1) {
            entry->set_resolver_player_id(resolvers.at(i));
        }
    }
}

QList<int> Server_Game::stackResolvers() const
{
    QList<int> out;
    const rules::CardScriptLibrary *library =
        automateCardEffects && gameStarted && room ? room->getServer()->getCardScriptLibrary() : nullptr;
    for (const StackRef &ref : rules->stackOrder) {
        const auto *owner = qobject_cast<const Server_Player *>(getPlayers().value(ref.playerId, nullptr));
        Server_CardZone *stack = owner ? owner->getZones().value(ZoneNames::STACK, nullptr) : nullptr;
        Server_Card *card = stack ? stack->getCard(ref.cardId) : nullptr;
        out.append(library && card
                       ? serverrules::opponentWhoMayResolve(const_cast<Server_Game *>(this), *library, owner, card)
                       : -1);
    }
    return out;
}

void Server_Game::fillRulesGameState(Event_GameStateChanged &event,
                                     const Server_AbstractParticipant *recipient,
                                     bool omniscient) const
{
    event.set_turn_order_reversed(turnOrderReversed);
    event.set_turn_number(turnNumber);
    // The extra turns still to come, next first, and one entry per turn a player will skip.
    for (int i = rules->extraTurnQueue.size() - 1; i >= 0; --i) {
        event.add_extra_turn_players(rules->extraTurnQueue.at(i).playerId);
    }
    for (auto it = rules->turnsToSkip.constBegin(); it != rules->turnsToSkip.constEnd(); ++it) {
        for (int n = 0; n < it.value(); ++n) {
            event.add_skip_turn_players(it.key());
        }
    }
    for (const RulesState::ExtraPhaseEntry &entry : rules->extraPhaseQueue) {
        for (int n = 0; n < entry.remaining; ++n) {
            event.add_extra_phases(entry.startPhase);
        }
    }
    fillStackOrder(rules->stackOrder, stackResolvers(), event.mutable_stack_order());
    const int viewerId = recipient ? recipient->getPlayerId() : -1;
    const bool viewerSeesEverything = omniscient || (recipient && recipient->isJudge());
    if (hasResolveHistory()) {
        const ResolveRecord &last = lastResolveRecord();
        event.set_last_resolve_card_name(
            last.displayName(viewerSeesEverything || viewerId == last.casterPlayerId).toStdString());
        event.set_last_resolve_player_id(last.casterPlayerId);
    }
    fillResolveHistoryEntries(rules->resolveHistory, event.mutable_resolve_history(), viewerId, viewerSeesEverything);
    if (rules->pendingResolve) {
        const PendingResolve &pending = *rules->pendingResolve;
        const int promptPrivateId =
            pending.spec.searchSearcherId >= 0 ? pending.spec.searchSearcherId : pending.responderId;
        const bool fullPrompt =
            recipient &&
            (canSeePrivateEventsFor(recipient, promptPrivateId) ||
             (pending.spec.searchSearcherId >= 0 && canSeePrivateEventsFor(recipient, pending.responderId)));
        fillPrompt(event.mutable_pending_prompt(), pending, omniscient || fullPrompt);
    } else {
        // A splice offer is in the state of those who may know of it, and in nobody else's (not even stripped).
        for (auto it = rules->spliceOffers.crbegin(); it != rules->spliceOffers.crend(); ++it) {
            if (omniscient || (recipient && canSeePrivateEventsFor(recipient, it->responderId))) {
                fillPrompt(event.mutable_pending_prompt(), *it, true);
                break;
            }
        }
    }
    rules->combatState.fillInfo(event.mutable_combat());
    if (rules->handSizeHold != -1) {
        const Server_AbstractPlayer *held = getPlayers().value(rules->handSizeHold, nullptr);
        const Server_CardZone *hand = held ? held->getZones().value(ZoneNames::HAND, nullptr) : nullptr;
        HandSizeHold *hold = event.mutable_hand_size_hold();
        hold->set_player_id(rules->handSizeHold);
        hold->set_hand_size(hand ? hand->getCards().size() : 0);
        hold->set_limit(rules->handSizeHoldLimit);
    }
    if (recipient && getPhaseStops(recipient->getPlayerId()) != 0) {
        event.set_phase_stops(getPhaseStops(recipient->getPlayerId()));
    }
    if (automateCardEffects &&
        (!rules->effectStatics.isEmpty() || !rules->endStepDuties.isEmpty() || !getEotBuffs().isEmpty())) {
        if (const rules::CardScriptLibrary *library = room->getServer()->getCardScriptLibrary()) {
            for (const QString &effectText :
                 serverrules::effectDescriptions(const_cast<Server_Game *>(this), *library)) {
                event.add_effect_statics(effectText.toStdString());
            }
        }
    }
}

Server_Player *Server_Game::searchControllerOf(const Server_Player *searcher) const
{
    if (!searcher || !automateCardEffects || !room || !room->getServer()) {
        return nullptr;
    }
    const rules::CardScriptLibrary *library = room->getServer()->getCardScriptLibrary();
    if (!library) {
        return nullptr;
    }
    Server_Game *self = const_cast<Server_Game *>(this);
    Server_Player *found = nullptr;
    quint64 latest = 0;
    for (Server_Player *controller : serverrules::livePlayers(self)) {
        if (controller == searcher) {
            continue; // the static affects only the controller's opponents
        }
        const Server_CardZone *table = controller->getZones().value(ZoneNames::TABLE, nullptr);
        if (!table) {
            continue;
        }
        for (const Server_Card *card : table->getCards()) {
            if (card->getFaceDown() || card->isOfferedTrigger() || !serverrules::exists(card)) {
                continue;
            }
            const rules::CardFace *printed = serverrules::textBoxFaceOf(*library, card);
            if (!printed) {
                continue;
            }
            for (const rules::ScriptAbility &ability : printed->statics) {
                if (ability.api != QLatin1String("Continuous") ||
                    rules::GameLinkSpec(ability).controlOpponentsSearchingLibrary().trimmed() != QLatin1String("You")) {
                    continue;
                }
                const QString affected = rules::GameLinkSpec(ability).affected().trimmed();
                if ((affected != QLatin1String("Opponent") && affected != QLatin1String("Player.Opponent")) ||
                    !rules::effectZoneNames(ability, QStringLiteral("Battlefield"))) {
                    continue;
                }
                if (!found || card->getTimestamp() >= latest) {
                    found = controller;
                    latest = card->getTimestamp();
                }
            }
        }
    }
    return found;
}

Event_GameStateChanged Server_Game::createGameStateChangedEvent(Server_AbstractParticipant *recipient,
                                                                bool omniscient,
                                                                bool withUserInfo) const
{
    std::optional<serverrules::BoardEvalScope> evalScope;
    if (automateCardEffects && gameStarted) {
        if (const rules::CardScriptLibrary *library =
                room && room->getServer() ? room->getServer()->getCardScriptLibrary() : nullptr) {
            evalScope.emplace(const_cast<Server_Game *>(this), *library);
        }
    }
    Event_GameStateChanged event;

    event.set_seconds_elapsed(secondsElapsed);
    if (gameStarted) {
        event.set_game_started(true);
        event.set_active_player_id(activePlayer >= 0 ? activePlayer : 0);
        event.set_active_phase(activePhase >= 0 ? activePhase : 0);
    } else {
        event.set_game_started(false);
    }
    fillRulesGameState(event, recipient, omniscient);
    commanderParty.fillState(event);

    // Emit the player list in seat order so every client (including old ones
    // that ignore Event_PlayerOrderChanged) sees the current seating. Player
    // ids are stable; only this ordering changes on shuffle/reorder.
    QList<Server_AbstractParticipant *> ordered = getParticipantsInSeatOrder();
    for (Server_AbstractParticipant *participant : ordered) {
        participant->getInfo(event.add_player_list(), recipient, omniscient, withUserInfo);
    }

    if (recipient != nullptr) {
        event.set_local_player_id(recipient->getPlayerId());
    }

    return event;
}

void Server_Game::sendGameStateToPlayers()
{
    std::optional<serverrules::BoardEvalScope> evalScope;
    if (automateCardEffects && gameStarted) {
        if (const rules::CardScriptLibrary *library =
                room && room->getServer() ? room->getServer()->getCardScriptLibrary() : nullptr) {
            evalScope.emplace(this, *library);
            syncCardEffects(this, *library, nullptr); // the states below carry these values
        }
    }
    // game state information for replay and omniscient spectators
    Event_GameStateChanged omniscientEvent = createGameStateChangedEvent(nullptr, true, true);

    GameEventContainer *replayCont = prepareGameEvent(omniscientEvent, -1);
    replayCont->set_seconds_elapsed(secondsElapsed - startTimeOfThisGame);
    replayCont->clear_game_id();
    currentReplay->add_event_list()->CopyFrom(*replayCont);
    delete replayCont;

    // If spectators are not omniscient, we need an additional createGameStateChangedEvent call, otherwise we can use
    // the data we used for the replay. All spectators are equal, so we don't need to make a createGameStateChangedEvent
    // call for each one.
    Event_GameStateChanged spectatorNormalEvent = createGameStateChangedEvent(nullptr, false, true);

    // send game state info to clients according to their role in the game
    for (auto *participant : participants.values()) {
        GameEventContainer *gec;
        if (participant->isSpectator()) {
            if (spectatorsSeeEverything || participant->isJudge()) {
                gec = prepareGameEvent(omniscientEvent, -1);
            } else {
                gec = prepareGameEvent(spectatorNormalEvent, -1);
            }
        } else {
            Event_GameStateChanged event = createGameStateChangedEvent(participant, participant->isJudge(), true);

            gec = prepareGameEvent(event, -1);
        }
        participant->sendGameEvent(*gec);
        delete gec;
    }
}

void Server_Game::flushRewindResync(GameEventStorage &ges)
{
    if (!rewindResyncPending) {
        return;
    }
    rewindResyncPending = false;
    ges.flushToGame(this);
    sendGameStateToPlayers();
}

void Server_Game::doStartGameIfReady(bool forceStartGame)
{
    QMutexLocker locker(&gameMutex);

    // A Draft Commander game waits for its draft: the host starts it once the last card is picked.
    if (draftEvent && !draftComplete) {
        return;
    }

    if (getPlayerCount() < maxPlayers && !forceStartGame) {
        return;
    }

    auto players = getPlayers();
    for (auto *player : players.values()) {
        if (!player->getReadyStart()) {
            if (forceStartGame) {
                // Player is not ready to start, so kick them
                //! \todo Move them to Spectators instead.
                kickParticipant(player->getPlayerId());
            } else {
                return;
            }
        }
    }

    // Only actual starts are timed (in beginNewGame). The early returns above are no-ops.
    if (lifecycleStrategy->onGameStarting(this) == Server_GameLifecycleStrategy::StartAction::Handled) {
        locker.unlock();
        return;
    }

    locker.unlock();
    beginNewGame(nullptr);
}

void Server_Game::beginNewGame(const RestartRequest *keep)
{
    QElapsedTimer startupTimer;
    startupTimer.start();
    Server_DatabaseInterface *databaseInterface = room->getServer()->getDatabaseInterface();
    QMutexLocker locker(&gameMutex);
    auto players = getPlayers();

    // A restart keeps the seat order whatever the game was created with.
    if (!keep && shufflePlayers && players.size() > 1) {
        shufflePlayerSeats();
        players = getPlayers();
    }

    // A new game starts the party over: fresh board, no party cards, no counters.
    commanderParty.init(this, rules::party::findRuleset(commanderPartyRuleset));

    gameStarted = false; // a restart sets the players up as a first start does: commanders are linked once, below
    for (Server_AbstractPlayer *player : players.values()) {
        // A restart runs on players still in the game: drop the old zones, counters, commanders and arrows first.
        // After an ended game this is a no-op.
        player->clearZones();
        if (!keep) {
            player->setConceded(false); // CR 727.1: a restart is for the players still in the game
        }
    }
    for (Server_AbstractPlayer *player : players.values()) {
        if (!player->getConceded()) {
            player->setupZones();
        }
    }
    QList<Server_Card *> keptCards;
    if (keep) {
        keptCards = exileKeptCards(*keep);
    }
    if (commanderRules) {
        linkCommanderDamageCounters();
    }

    gameStarted = true;
    enduringStory.clear();
    enduringStoryTracked = true;
    for (auto *player : players.values()) {
        player->setReadyStart(false);
    }

    // Before the replay snapshot and the state broadcast below, so neither carries the last game's turn or stack.
    resetRulesForNewGame();

    if (firstGameStarted) {
        currentReplay->set_duration_seconds(secondsElapsed - startTimeOfThisGame);
        replayList.append(currentReplay);
        currentReplay = new GameReplay;
        currentReplay->set_replay_id(databaseInterface->getNextReplayId());
        ServerInfo_Game *gameInfo = currentReplay->mutable_game_info();
        getInfo(*gameInfo);
        gameInfo->set_started(false);

        Event_GameStateChanged omniscientEvent = createGameStateChangedEvent(nullptr, true, true);

        GameEventContainer *replayCont = prepareGameEvent(omniscientEvent, -1);
        replayCont->set_seconds_elapsed(0);
        replayCont->clear_game_id();
        currentReplay->add_event_list()->CopyFrom(*replayCont);
        delete replayCont;

        startTimeOfThisGame = secondsElapsed;
    } else {
        firstGameStarted = true;
    }

    sendGameStateToPlayers();

    if (keep) {
        // CR 727.1: the restart's activator goes first, with no roll. The kept cards are on the battlefield before the
        // first turn begins (and before any opening hand is drawn).
        {
            GameEventStorage ges;
            Event_GameSay said;
            said.set_message("The game was restarted. The game history before it is cleared and cannot be undone.");
            ges.enqueueGameEvent(said, -1);
            ges.sendToGame(this);
        }
        enterKeptCards(keep->activatorId, keptCards);
        rolledFirstPlayer = players.contains(keep->activatorId) ? keep->activatorId : -1;
    }

    // Commander games and prerelease matches roll a d20 for the first turn (webatrice#291).
    if (!keep && (commanderRules || prereleaseEventId >= 0) && players.size() > 1) {
        QList<int> seated;
        for (int id : seatOrder) {
            if (players.contains(id)) {
                seated.append(id);
            }
        }
        for (int id : players.keys()) {
            if (!seated.contains(id)) {
                seated.append(id);
            }
        }
        GameEventStorage ges;
        rolledFirstPlayer = rollForFirstPlayer(seated, ges);
        ges.sendToGame(this);
    }
    drawTestPlayerHands();
    nextTurn();
    pregameStartingPlayerId = activePlayer; // the starting player, fixed for real once every player has kept
    if (keep) {
        GameEventStorage ges;
        if (hasPendingTriggerEvents()) {
            offerTriggers(ges); // the first untap step, which offers the kept cards' triggers, was skipped
        }
        flushRulesState(ges); // what the kept cards put on the stack: no command follows to publish it
        ges.sendToGame(this);
    }
    undoentries::captureKeyframe(this); // the first keyframe: the table as the game starts
    rules->turnStartPending = false;    // the game's first turn is not passed to: mulligans come before it runs
    room->getServer()->observeGameStartDurationMs(startupTimer.nsecsElapsed() / 1000000);

    locker.unlock();

    ServerInfo_Game gameInfo;
    gameInfo.set_room_id(room->getId());
    gameInfo.set_game_id(gameId);
    gameInfo.set_started(true);
    emit gameInfoChanged(gameInfo);
}

void Server_Game::drawTestPlayerHands()
{
    // By the command their admin would send, so clients see the usual opening hand and can still mulligan it.
    constexpr int openingHandSize = 7;
    for (Server_AbstractPlayer *player : getPlayers()) {
        if (!player->isTestPlayer() || player->getConceded()) {
            continue;
        }
        Command_Mulligan draw;
        draw.set_number(openingHandSize);
        ResponseContainer rc(-1);
        GameEventStorage ges; // one each: the mulligan context belongs to all events of a container
        player->cmdMulligan(draw, rc, ges);
        ges.sendToGame(this);
    }
}

QList<Server_Card *> Server_Game::exileKeptCards(const RestartRequest &keep)
{
    // The kept cards are in the deck lists, so the rebuilt library holds a copy of each: that copy goes to its owner's
    // exile, where the restart leaves it (a commander's from the command zone, still a commander: CR 903.3). A card no
    // deck list had is made there. A kept card whose owner has left is gone with them (CR 800.4a).
    QList<Server_Card *> exiled;
    const auto players = getPlayers();
    for (const RestartKeep &kept : keep.keep) {
        Server_AbstractPlayer *owner = players.value(kept.ownerId, nullptr);
        Server_CardZone *exile = owner ? owner->getZones().value(ZoneNames::EXILE, nullptr) : nullptr;
        if (!exile) {
            continue;
        }
        Server_Card *card = nullptr;
        for (const char *zoneName : {ZoneNames::DECK, ZoneNames::COMMAND}) {
            Server_CardZone *zone = owner->getZones().value(zoneName, nullptr);
            for (int i = 0; zone && !card && i < zone->getCards().size(); ++i) {
                if (zone->getCards().at(i)->getCardRef() == kept.card) {
                    // A hidden zone is addressed by position, a public one by card id.
                    const int at = zone->getType() == ServerInfo_Zone::HiddenZone ? i : zone->getCards().at(i)->getId();
                    card = zone->getCard(at, nullptr, true);
                }
            }
        }
        if (card) {
            card->setId(owner->newCardId()); // nobody can tell which card of the library it was
        } else {
            card = new Server_Card(kept.card, owner->newCardId(), 0, 0, exile);
            card->setOwnerPlayerId(owner->getPlayerId());
        }
        exile->insertCard(card, -1, 0);
        exiled.append(card);
    }
    return exiled;
}

void Server_Game::enterKeptCards(int activatorId, const QList<Server_Card *> &kept)
{
    // The kept cards enter the activator's battlefield together, by the ordinary move from exile.
    const auto players = getPlayers();
    Server_AbstractPlayer *activator = players.value(activatorId, nullptr);
    Server_CardZone *table = activator ? activator->getZones().value(ZoneNames::TABLE, nullptr) : nullptr;
    if (!table || kept.isEmpty()) {
        return;
    }
    GameEventStorage ges;
    SagaLoreWatch sagaLore(this);
    for (Server_Card *card : kept) {
        auto *owner = qobject_cast<Server_Player *>(card->getZone()->getPlayer());
        effectsupport::moveCards(ges, owner, card->getZone(), {card}, table, -1);
        // The owner's own move already notes the entry when the owner is the activator.
        if (automateCardEffects && card->getZone() == table && owner != activator) {
            noteEntered(card); // the watchers' and the card's own enters triggers
        }
    }
    // #3932: no command follows to do this. The enters triggers wait for the first turn, which offers them.
    offerEnterCopies(this, ges);
    applyEnterReplacements(ges);
    offerSagaEntry(this, enteredCards(), ges);
    sagaLore.offerChapters(ges);
    openDeferredEnterPrompt(ges);
    ges.sendToGame(this);
}

void Server_Game::resetRulesForNewGame()
{
    // Audit of RulesState and the Server_Game members against a new game. Reset here: the turn, extra-turn, phase-skip
    // and turn-control state, the designations, noted players, ignored effects, the resolve history, spell counts, the
    // turn history, combat, and (leaks a second start used to keep) the open resolve and splice offers, the stack
    // order, the cast choices, the per-turn spell lists and cast offers, the effect statics and their kept spell
    // copies, control effects, end-of-turn buffs, end-step duties, extra phases and the offered trigger events.
    // Also reset: the enter prompts and manual-tap marks, the play permission book (grants, cast keywords, allowances
    // and per-turn budgets), turn direction, static offer queue, sent effect lines, SBA state, state-trigger latches,
    // untap and held-hop holds, the optional untaps still to be asked, the command-zone emblems and exchanged text
    // boxes (both name cards by ids the new game gives out again), a started extra phase, combat advance, stack
    // bookkeeping, resolve depths, effect offers, saga bookkeeping, the token batch and the command journal. Also
    // reset: the active phase and the hand-size / cleanup-trigger holds, the auto-draw turn, passed moments and their
    // sweep marks, upkeep marks, sent splice offers, extra-turn flags, per-turn step flags, the server untap record and
    // the published resolve ids. Of the players: the once-per-game companion action. Match-scoped and kept on purpose:
    // the id counters (nextEffectId, nextTimestamp, nextPromptId, nextResolveRecordId), the gap recorder and the replay
    // bookkeeping.
    // #4649, also reset: the last turn's history, the command-start copy of the history and the extra-phase dirty flag.
    for (Server_AbstractPlayer *participant : getPlayers()) {
        if (auto *player = qobject_cast<Server_Player *>(participant)) {
            player->setCompanionActionUsed(false);
        }
    }
    rules->enterPrompts.clear();
    rules->manualTappedOnMove.clear();
    rules->playBook = serverrules::PlayPermissionBook();
    turnOrderReversed = false;
    staticOfferQueue.clear();
    rules->sentEffectLines.clear();
    rules->sbaState = SbaState();
    rules->stateTriggerLatches.clear();
    rules->stateTriggerResolvesSeen = 0;
    rules->untapHolds.clear();
    rules->optionalUntapAsk.clear();
    rules->abilityEmblems.clear();
    rules->textBoxSwaps.clear();
    rules->startingExtraPhase = {};
    rules->heldHopPhase = -1;
    rules->heldHopEpoch = -1;
    rules->combatAdvance.reset();
    rules->stackDirty = false;
    rules->hasLastRemovedStack = false;
    rules->resolveDepth = 0;
    rules->commandResolveDepth = 0;
    rules->resolvesRecorded = 0;
    rules->resolveEntered = false;
    rules->effectOffers.clear();
    rules->sagaReadAhead.clear();
    rules->sagaLoreWatchOpen = false;
    rules->tokenBatch = 1;
    journal.clear();
    activePlayer = -1;
    activePhase = -1;
    turnNumber = 0;
    rules->handSizeHold = -1;
    rules->handSizeHoldLimit = -1;
    rules->cleanupTriggerHold = -1;
    rules->autoDrawTurn = -1;
    rules->passedMoments.clear();
    rules->effectsNextMoment = 0;
    rules->controlNextMoment = 0;
    rules->upkeepMarks.clear();
    rules->sentSpliceOffers.clear();
    rules->spliceOfferSent = false;
    rules->spliceOfferHidden = false;
    rules->currentTurnIsExtra = false;
    rules->startingExtraTurn = false;
    rules->startingExtraTurnSkipUntap = false;
    rules->startingExtraTurnDelayed.reset();
    rules->endStepHandled = false;
    rules->offeredPhasesThisTurn = 0;
    rules->stopsNotifiedThisTurn = 0;
    rules->mainTwoEndedThisTurn = false;
    rules->beginChainHeld = false;
    rules->openingHandOffered = false;
    rules->keptPlayers.clear();
    rules->keptHandCardIds.clear();
    rules->openingHandAsk.clear();
    rules->turnStartPending = false;
    serverUntapTurn = -1;
    serverUntapKeptTapped.clear();
    rules->publishedResolveIds.clear();
    dayTime = DayTime::Neither;
    startingPlayerId = -1;
    pregameStartingPlayerId = -1;
    turnsTaken.clear();
    rolledFirstPlayer = -1;
    rules->extraTurnQueue.clear();
    rules->turnsToSkip.clear();
    rules->pendingTurnControls.clear();
    rules->turnControlledId = -1;
    rules->turnControllerId = -1;
    rules->turnControlCombatOnly = false;
    rules->phaseSkips.clear();
    rules->lastRegularTurnPlayer = -1;
    rules->monarchId = -1;
    rules->initiativeId = -1;
    rules->pendingDesignations.clear();
    rules->citysBlessingHolders.clear();
    rules->notedPlayers.clear();
    rules->ignoredEffects.clear();
    clearResolveHistory();
    rules->spellsCastThisGame.clear();
    rules->turnHistory = std::make_shared<rules::TurnHistory>(); // nothing carries over from the game before
    // #4649: nor does the last turn of the game before (CR 730.2: the first turn's day/night check reads it), nor the
    // command-start copy undo compares with.
    rules->lastTurnHistory = std::make_shared<rules::TurnHistory>();
    rules->historyAtCommandStart = rules->turnHistory;
    combat::discard(this);
    pendingTriggerEvents.clear();
    rules->pendingResolve.reset();
    rules->pendingRestart.reset();
    rules->spliceOffers.clear();
    rules->stackOrder.clear();
    rules->leftStackBatches.clear();
    rules->publishedStackResolvers.clear();
    rules->pendingCastChoices.clear();
    rules->spellsCastThisTurn.clear();
    rules->castOffers.clear();
    rules->effectStatics.clear();
    rules->keptSpellCopies.clear();
    rules->controlEffects.clear();
    rules->eotBuffs.clear();
    rules->departedTriggerBuffs.clear();
    rules->endStepDuties.clear();
    rules->departedUnearths.clear();
    rules->extraPhaseQueue.clear();
    rules->extraPhasesDirty = false; // the game-start state carries the (empty) extra phases
    rules->pendingSkippedSeats.clear();
}

void Server_Game::startGameIfReady(bool forceStartGame)
{
    emit sigStartGameIfReady(forceStartGame);
}

void Server_Game::linkCommanderDamageCounters()
{
    // Each player gets a damage counter for every opposing commander seeded from a deck banner.
    // Runs once every player's setupZones() has seeded its commanders.
    const QList<Server_AbstractPlayer *> allPlayers = getPlayers().values();
    for (Server_AbstractPlayer *ownerBase : allPlayers) {
        auto *owner = qobject_cast<Server_Player *>(ownerBase);
        if (!owner) {
            continue;
        }
        for (const Server_Card *commander : owner->getCommanders()) {
            for (Server_AbstractPlayer *victimBase : allPlayers) {
                auto *victim = qobject_cast<Server_Player *>(victimBase);
                if (victim && victim != owner) {
                    victim->addCommanderDamageCounter(commander, owner, nullptr);
                }
            }
        }
    }
}

void Server_Game::shufflePlayerSeats()
{
    QMutexLocker locker(&gameMutex);

    // Collect players in current seat order (fall back to id order for seats
    // predating seatOrder). Spectators keep their seats.
    QList<Server_AbstractParticipant *> players;
    for (int id : seatOrder) {
        auto *participant = participants.value(id, nullptr);
        if (participant && !participant->isSpectator()) {
            players.append(participant);
        }
    }
    for (auto *participant : participants.values()) {
        if (!participant->isSpectator() && !players.contains(participant)) {
            players.append(participant);
        }
    }
    QList<Server_AbstractParticipant *> spectators;
    for (auto *participant : participants.values()) {
        if (participant->isSpectator()) {
            spectators.append(participant);
        }
    }

    // Fisher-Yates shuffle of the players.
    QList<Server_AbstractParticipant *> shuffledPlayers;
    while (!players.isEmpty()) {
        shuffledPlayers.append(randompick::takeOne(players));
    }

    reseatPlayers(shuffledPlayers + spectators, true);
}

void Server_Game::reorderPlayerSeats(const QList<QString> &orderedNames)
{
    QMutexLocker locker(&gameMutex);

    // Collect players in current seat order (fall back to id order for seats
    // predating seatOrder). Spectators keep their seats.
    QList<Server_AbstractParticipant *> players;
    for (int id : seatOrder) {
        auto *participant = participants.value(id, nullptr);
        if (participant && !participant->isSpectator()) {
            players.append(participant);
        }
    }
    for (auto *participant : participants.values()) {
        if (!participant->isSpectator() && !players.contains(participant)) {
            players.append(participant);
        }
    }
    QList<Server_AbstractParticipant *> spectators;
    for (auto *participant : participants.values()) {
        if (participant->isSpectator()) {
            spectators.append(participant);
        }
    }

    // Order the players according to the given names, appending any player that
    // was not listed (should not happen) in their current seat order.
    QList<Server_AbstractParticipant *> orderedPlayers;
    QSet<Server_AbstractParticipant *> placed;
    for (const QString &name : orderedNames) {
        for (auto *participant : players) {
            if (!placed.contains(participant) && (QString::fromStdString(participant->getUserInfo()->name()) == name)) {
                orderedPlayers.append(participant);
                placed.insert(participant);
                break;
            }
        }
    }
    for (auto *participant : players) {
        if (!placed.contains(participant)) {
            orderedPlayers.append(participant);
        }
    }

    reseatPlayers(orderedPlayers + spectators, false);
}

void Server_Game::reseatPlayers(const QList<Server_AbstractParticipant *> &orderedParticipants, bool randomized)
{
    QMutexLocker locker(&gameMutex);

    // Keep player ids stable and only reorder the seating/turn order. Changing
    // ids would break old clients (stale localPlayerId from Event_GameJoined
    // duplicates their own seat as an opponent), invalidate the home-server
    // per-user game/seat mapping used for ISL command routing, and orphan the
    // host id. All of those maps stay valid because ids never change here.
    // The current host therefore keeps its id and needs no re-key tracking.
    seatOrder.clear();
    seatHistory.clear();
    for (auto *participant : orderedParticipants) {
        if (!participant->isSpectator()) {
            seatOrder.append(participant->getPlayerId());
        }
    }

    // Broadcast the new seating order so that every client can display it.
    Event_PlayerOrderChanged event;
    for (auto *participant : orderedParticipants) {
        if (!participant->isSpectator()) {
            event.add_player_names(QString::fromStdString(participant->getUserInfo()->name()).toStdString());
        }
    }
    event.set_randomized(randomized);
    sendGameEventContainer(prepareGameEvent(event, -1));
}

QByteArray Server_Game::gapSalt() const
{
    return room && room->getServer() ? room->getServer()->getGapSalt() : QByteArray();
}

void Server_Game::flushGaps(const QString &reason)
{
    rules->gapFlushDeadline = -1;
    if (!automateCardEffects || !rules->gapRecorderPtr) {
        return;
    }
    rules->gapRecorderPtr->flush(room && room->getServer() ? room->getServer()->getGapSink() : nullptr, reason);
}

void Server_Game::stopGameIfFinished()
{
    QMutexLocker locker(&gameMutex);

    int playing = 0;
    Server_AbstractPlayer *lastPlayer = nullptr;
    auto players = getPlayers();
    for (auto *player : players.values()) {
        if (!player->getConceded()) {
            ++playing;
            lastPlayer = player;
        }
    }
    if (playing > 1) {
        return;
    }

    const bool wasStarted = gameStarted;
    drawOfferedBy = -1;
    flushGaps(QStringLiteral("ended"));
    gameStarted = false;
    rules->handSizeHold = -1; // a game that ended holds no cleanup
    rules->handSizeHoldLimit = -1;
    rules->cleanupTriggerHold = -1;
    rules->monarchId = -1;
    rules->initiativeId = -1;
    rules->pendingDesignations.clear();
    rules->citysBlessingHolders.clear();
    rules->notedPlayers.clear();
    clearResolveHistory();
    combat::discard(this);

    for (auto *player : players.values()) {
        player->clearZones();
        player->setConceded(false);
    }

    sendGameStateToPlayers();

    // Only a game that was played counts toward a match (a player leaving between games doesn't).
    bool matchDecided = wasStarted && matchResultStrategy->onGameFinished(this, playing, lastPlayer);
    if (matchDecided) {
        locker.unlock();

        sendGameEventContainer(prepareGameEvent(Event_GameClosed(), -1));
        gameClosed = true;
        deleteLater();
        return;
    }

    locker.unlock();

    ServerInfo_Game gameInfo;
    gameInfo.set_room_id(room->getId());
    gameInfo.set_game_id(gameId);
    gameInfo.set_started(false);
    emit gameInfoChanged(gameInfo);
}

Response::ResponseCode Server_Game::checkJoin(ServerInfo_User *user,
                                              const QString &_password,
                                              const GameRoleInfo &roleInfo,
                                              bool overrideRestrictions)
{
    Server_DatabaseInterface *databaseInterface = room->getServer()->getDatabaseInterface();
    for (auto *participant : participants.values()) {
        if (participant->getUserInfo()->name() == user->name()) {
            return Response::RespContextError;
        }
    }

    // join_as_judge grants referee tools, so it requires the judge flag itself; the staff
    // override below deliberately does not grant it.
    if (roleInfo.isJudge && !(user->user_level() & ServerInfo_User::IsJudge)) {
        return Response::RespUserLevelTooLow;
    }

    // Moderators and judges may skip the game's entry restrictions, but only when the
    // request opts in. Seat limits below are never overridden.
    const bool isStaff = user->user_level() & (ServerInfo_User::IsModerator | ServerInfo_User::IsJudge);
    const bool staffOverridesRestrictions = overrideRestrictions && isStaff;

    if (!staffOverridesRestrictions) {
        const bool passwordNotRequired = roleInfo.isSpectator && !spectatorsNeedPassword;
        if (_password != password && !passwordNotRequired) {
            return Response::RespWrongPassword;
        }

        const bool isRegistered = user->user_level() & ServerInfo_User::IsRegistered;
        if (onlyRegistered && !isRegistered) {
            return Response::RespUserLevelTooLow;
        }

        const bool isCreator = user->name() == creatorInfo->name();
        if (onlyBuddies && !isCreator &&
            !databaseInterface->isInBuddyList(QString::fromStdString(creatorInfo->name()),
                                              QString::fromStdString(user->name()))) {
            return Response::RespOnlyBuddies;
        }

        if (databaseInterface->isInIgnoreList(QString::fromStdString(creatorInfo->name()),
                                              QString::fromStdString(user->name()))) {
            return Response::RespInIgnoreList;
        }

        if (roleInfo.isSpectator && !spectatorsAllowed) {
            return Response::RespSpectatorsNotAllowed;
        }
    }
    // A prerelease match seats only its paired players; no override.
    if (!roleInfo.isSpectator && !reservedPlayers.isEmpty() &&
        !reservedPlayers.contains(QString::fromStdString(user->name()))) {
        return Response::RespContextError;
    }
    if (!roleInfo.isSpectator && (gameStarted || (getPlayerCount() >= getMaxPlayers()))) {
        return Response::RespGameFull;
    }

    return Response::RespOk;
}

bool Server_Game::containsUser(const QString &userName) const
{
    QMutexLocker locker(&gameMutex);

    for (auto *participant : participants.values()) {
        if (participant->getUserInfo()->name() == userName.toStdString()) {
            return true;
        }
    }
    return false;
}

void Server_Game::addPlayer(Server_AbstractUserInterface *userInterface,
                            ResponseContainer &rc,
                            const GameRoleInfo &roleInfo,
                            bool broadcastUpdate)
{
    QMutexLocker locker(&gameMutex);

    Server_AbstractParticipant *newParticipant;
    if (roleInfo.isSpectator) {
        newParticipant = new Server_Spectator(this, nextPlayerId++, userInterface->copyUserInfo(true, true, true),
                                              roleInfo.isJudge, userInterface);
    } else {
        newParticipant = new Server_Player(this, nextPlayerId++, userInterface->copyUserInfo(true, true, true),
                                           roleInfo.isJudge, userInterface);
    }

    newParticipant->moveToThread(thread());

    Event_Join joinEvent;
    newParticipant->getProperties(*joinEvent.mutable_player_properties(), true);
    sendGameEventContainer(prepareGameEvent(joinEvent, -1));

    const QString playerName = QString::fromStdString(newParticipant->getUserInfo()->name());
    participants.insert(newParticipant->getPlayerId(), newParticipant);
    // Everyone already behind this address now shares it with one more client; the newcomer's own
    // count arrives with the joined event below.
    sendSharedAddressCountUpdates(participantAddress(newParticipant), newParticipant);
    if (roleInfo.isSpectator) {
        allSpectatorsEver.insert(playerName);
    } else {
        allPlayersEver.insert(playerName);
        seatOrder.append(newParticipant->getPlayerId());

        // if the original creator of the game joins, give them host status back
        //! \todo Transferring host to spectators has side effects.
        if (newParticipant->getUserInfo()->name() == creatorInfo->name()) {
            hostId = newParticipant->getPlayerId();
            sendGameEventContainer(prepareGameEvent(Event_GameHostChanged(), hostId));
        }
    }

    if (broadcastUpdate) {
        ServerInfo_Game gameInfo;
        getInfo(gameInfo);
        emit gameInfoChanged(gameInfo);
    }

    if (!roleInfo.isSpectator) {
        room->getServer()->addPersistentPlayer(playerName, room->getId(), gameId, newParticipant->getPlayerId());
    }

    userInterface->playerAddedToGame(gameId, room->getId(), newParticipant->getPlayerId());

    createGameJoinedEvent(newParticipant, rc, false);
}

bool Server_Game::testPlayerCommandAllowed(const Server_AbstractParticipant *caller, const GameEventStorage &ges) const
{
    // Checked on every add and remove: the flag can only be set in the server's own config, and admin rights come
    // from the account, never from the client.
    if (!room->getServer()->getAllowTestPlayers() || caller == nullptr || caller->isSpectator() ||
        caller->isTestPlayer() || ges.getForcedByJudge() != -1) {
        return false;
    }
    const ServerInfo_User *user = caller->getUserInfo();
    return user != nullptr && (user->user_level() & ServerInfo_User::IsAdmin);
}

Response::ResponseCode Server_Game::addTestPlayer(Server_AbstractParticipant *controller,
                                                  const Command_AddTestPlayer &cmd,
                                                  ResponseContainer &rc,
                                                  GameEventStorage &ges)
{
    QMutexLocker locker(&gameMutex);

    if (!testPlayerCommandAllowed(controller, ges)) {
        return Response::RespFunctionNotAllowed;
    }
    // Event lobbies seat their own entrants only.
    if (prereleaseEvent || draftEvent || !reservedPlayers.isEmpty()) {
        return Response::RespFunctionNotAllowed;
    }
    if (gameStarted) {
        return Response::RespContextError;
    }
    if (getPlayerCount() >= getMaxPlayers()) {
        return Response::RespGameFull;
    }
    if (!cmd.has_deck_id() || cmd.deck_id() < 0) {
        return Response::RespNameNotFound;
    }

    constexpr int kMaxTestPlayerName = 40;
    QString name = QString::fromStdString(cmd.name()).simplified();
    if (name.isEmpty()) {
        name = QStringLiteral("Test player %1").arg(testPlayersAdded + 1);
    }
    if (name.size() > kMaxTestPlayerName) {
        return Response::RespUsernameInvalid;
    }
    // Printable characters only (no format or control characters such as bidi overrides), and never a registered
    // user's name, so a test player can't pass as a real person or lock them out of the game.
    for (const QChar ch : name) {
        if (!ch.isPrint() || ch.category() == QChar::Other_Format) {
            return Response::RespUsernameInvalid;
        }
    }
    if (room->getServer()->getDatabaseInterface()->userExists(name)) {
        return Response::RespUsernameInvalid;
    }
    for (const Server_AbstractParticipant *participant : participants) {
        if (QString::fromStdString(participant->getUserInfo()->name()).compare(name, Qt::CaseInsensitive) == 0) {
            return Response::RespUsernameInvalid;
        }
    }

    // The deck comes from the controlling admin's own saved decks, the same storage Command_DeckSelect.deck_id reads.
    const int deckOwnerId = controller->getUserInfo()->id();
    DeckList *deck = nullptr;
    try {
        deck = room->getServer()->getDatabaseInterface()->getDeckFromDatabase(cmd.deck_id(), deckOwnerId);
    } catch (Response::ResponseCode &code) {
        return code;
    }
    if (deck == nullptr) {
        return Response::RespNameNotFound;
    }

    // No session, address or id of its own: only a name. It is never a registered user, so nothing that looks users
    // up (game history, replays, buddy lists) can reach a real account through it.
    ServerInfo_User testUser;
    testUser.set_name(name.toStdString());
    testUser.set_user_level(ServerInfo_User::IsNothing);
    auto *player = new Server_Player(this, nextPlayerId, testUser, false, nullptr);
    player->markAsTestPlayer(controller->getPlayerId(), deckOwnerId);
    const Response::ResponseCode verdict = player->validateDeck(deck, rc);
    if (verdict != Response::RespOk) {
        delete deck;
        delete player;
        return verdict;
    }
    ++nextPlayerId;
    ++testPlayersAdded;
    player->moveToThread(thread());

    Event_Join joinEvent;
    player->getProperties(*joinEvent.mutable_player_properties(), true);
    ges.enqueueGameEvent(joinEvent, -1);
    participants.insert(player->getPlayerId(), player);
    seatOrder.append(player->getPlayerId());

    player->installDeck(deck, ges);
    if (cmd.ready()) {
        player->setReadyStart(true);
        Event_PlayerPropertiesChanged readyEvent;
        readyEvent.mutable_player_properties()->set_ready_start(true);
        ges.enqueueGameEvent(readyEvent, player->getPlayerId());
    }

    ServerInfo_Game gameInfo;
    getInfo(gameInfo);
    emit gameInfoChanged(gameInfo);

    auto *response = new Response_AddTestPlayer;
    response->set_player_id(player->getPlayerId());
    rc.setResponseExtension(response);

    if (cmd.ready()) {
        startGameIfReady(false);
    }
    return Response::RespOk;
}

Response::ResponseCode
Server_Game::removeTestPlayer(Server_AbstractParticipant *controller, int playerId, const GameEventStorage &ges)
{
    QMutexLocker locker(&gameMutex);

    if (!testPlayerCommandAllowed(controller, ges)) {
        return Response::RespFunctionNotAllowed;
    }
    Server_AbstractParticipant *testPlayer = participants.value(playerId, nullptr);
    if (testPlayer == nullptr || testPlayer->getTestPlayerControllerId() != controller->getPlayerId()) {
        return Response::RespNameNotFound;
    }
    if (gameStarted) {
        return Response::RespContextError; // concede as it, or kick it, once the game runs
    }
    removeParticipant(testPlayer, Event_Leave::USER_LEFT);
    return Response::RespOk;
}

int Server_Game::turnControllerOf(int playerId) const
{
    if (!gameStarted || playerId < 0 || rules->turnControlledId != playerId) {
        return -1;
    }
    const Server_AbstractPlayer *controller = getPlayers().value(rules->turnControllerId, nullptr);
    return controller && !controller->getConceded() ? rules->turnControllerId : -1;
}

bool Server_Game::controlsTurnOf(const Server_AbstractParticipant *viewer, int playerId) const
{
    return viewer && !viewer->isSpectator() && viewer->getPlayerId() != playerId &&
           turnControllerOf(playerId) == viewer->getPlayerId();
}

int Server_Game::turnControlledBy(const Server_AbstractParticipant *viewer) const
{
    return viewer && controlsTurnOf(viewer, rules->turnControlledId) ? rules->turnControlledId : -1;
}

bool Server_Game::controlsSearchOf(const Server_AbstractParticipant *viewer, int playerId) const
{
    if (!gameStarted || !viewer || viewer->isSpectator() || viewer->getPlayerId() == playerId ||
        !rules->pendingResolve || rules->pendingResolve->spec.searchSearcherId != playerId) {
        return false;
    }
    const int responderId = rules->pendingResolve->responderId;
    return viewer->getPlayerId() == responderId || controlsTurnOf(viewer, responderId) ||
           controlsTestPlayer(viewer, responderId);
}

int Server_Game::searchControlledBy(const Server_AbstractParticipant *viewer) const
{
    if (!gameStarted || !viewer || viewer->isSpectator() || !rules->pendingResolve ||
        rules->pendingResolve->spec.searchSearcherId < 0) {
        return -1;
    }
    const PendingResolve &pending = *rules->pendingResolve;
    const int responderId = pending.responderId;
    return viewer->getPlayerId() == responderId || controlsTurnOf(viewer, responderId) ||
                   controlsTestPlayer(viewer, responderId)
               ? pending.spec.searchSearcherId
               : -1;
}

Server_AbstractParticipant *Server_Game::turnControlledSeat(const Server_AbstractParticipant *controller,
                                                            int playerId) const
{
    return controlsTurnOf(controller, playerId) ? participants.value(playerId, nullptr) : nullptr;
}

int Server_Game::setPendingTurnControl(int playerId, int controllerId, bool combatOnly)
{
    QMutexLocker locker(&gameMutex);
    // CR 722.1a: a combat-only control does not replace a whole-turn one waiting for the same player.
    const auto waiting = rules->pendingTurnControls.constFind(playerId);
    if (combatOnly && waiting != rules->pendingTurnControls.constEnd() && !waiting->combatOnly) {
        return waiting->serial;
    }
    const int serial = rules->nextTurnControlSerial++;
    rules->pendingTurnControls.insert(playerId, {controllerId, serial, combatOnly});
    return serial;
}

bool Server_Game::pendingTurnControlCombatOnly(int playerId) const
{
    return rules->pendingTurnControls.value(playerId).combatOnly;
}

bool Server_Game::turnControlIsCombatOnly(int playerId) const
{
    return rules->turnControlCombatOnly && turnControllerOf(playerId) >= 0;
}

int Server_Game::pendingTurnControlSerial(int playerId) const
{
    return rules->pendingTurnControls.value(playerId).serial;
}

int Server_Game::pendingTurnController(int playerId) const
{
    return rules->pendingTurnControls.value(playerId).controllerId;
}

bool Server_Game::dropTurnControlOf(int playerId)
{
    const int pendingBefore = rules->pendingTurnControls.size();
    rules->pendingTurnControls.removeIf(
        [playerId](const auto &entry) { return entry.key() == playerId || entry.value().controllerId == playerId; });
    bool changed = rules->pendingTurnControls.size() != pendingBefore;
    if (rules->turnControlledId == playerId || rules->turnControllerId == playerId) {
        rules->turnControlledId = -1;
        rules->turnControllerId = -1;
        rules->turnControlCombatOnly = false;
        changed = true;
    }
    return changed;
}

void Server_Game::restorePendingTurnControl(int playerId, int controllerId, int serial, bool combatOnly)
{
    QMutexLocker locker(&gameMutex);
    if (serial > 0) {
        rules->pendingTurnControls.insert(playerId, {controllerId, serial, combatOnly});
    } else {
        rules->pendingTurnControls.remove(playerId);
    }
}

bool Server_Game::controlsTestPlayer(const Server_AbstractParticipant *viewer, int playerId) const
{
    if (viewer == nullptr || viewer->isSpectator() || viewer->isTestPlayer() || viewer->getPlayerId() == playerId) {
        return false;
    }
    const Server_AbstractParticipant *seat = participants.value(playerId, nullptr);
    return seat != nullptr && seat->getTestPlayerControllerId() == viewer->getPlayerId();
}

Server_AbstractParticipant *Server_Game::controlledTestPlayer(const Server_AbstractParticipant *controller,
                                                              int playerId) const
{
    if (!room->getServer()->getAllowTestPlayers() || !controlsTestPlayer(controller, playerId)) {
        return nullptr;
    }
    return participants.value(playerId, nullptr);
}

void Server_Game::captureEventCardFacts(TriggerEvent &event) const
{
    if (event.facts.typesKnown || event.facts.powerKnown || event.facts.cmcKnown) {
        return;
    }
    if (!rules::triggerScopeFor(event.kind).hasTriggeredCardFacts ||
        event.kind == rules::TriggerSpec::Event::ZoneChanged || event.kind == rules::TriggerSpec::Event::SpellCast) {
        return; // a hidden move stays hidden; a cast spell carries its own SpellFacts
    }
    const auto *card = qobject_cast<const Server_Card *>(event.subject.data());
    const rules::CardScriptLibrary *library = room ? room->getServer()->getCardScriptLibrary() : nullptr;
    if (card && library) {
        serverrules::BoardEvalScope evalScope(const_cast<Server_Game *>(this), *library);
        event.facts = serverrules::factsOf(*library, card, true);
    }
}

void Server_Game::noteEntered(QObject *card)
{
    if (const auto *c = qobject_cast<const Server_Card *>(card)) {
        if (!c->getDestroyOnZoneChange() && c->getTapped()) {
            rules->manualTappedOnMove.insert({card, c->getZoneChanges()});
        }
    }
    noteCardEvent(rules::TriggerSpec::Event::Entered, card);
    noteTokenBatch(TriggerEvent(pendingTriggerEvents.last())); // a copy: the batch joins the same list
    noteDoorUnlocked(card);                                    // a Room cast as one half enters with that door unlocked
}

void Server_Game::noteTokenBatch(const TriggerEvent &entered)
{
    auto *token = qobject_cast<Server_Card *>(entered.subject.data());
    const Server_CardZone *zone = token ? token->getZone() : nullptr;
    if (!automateCardEffects || !entered.token || entered.faceDown || !zone || zone->getName() != ZoneNames::TABLE) {
        return;
    }
    // A copy of a permanent spell was moved from the stack: that move's own batch has it already.
    for (const TriggerEvent &event : std::as_const(pendingTriggerEvents)) {
        if (event.kind == rules::TriggerSpec::Event::ChangesZoneAll && event.destinationZone == ZoneNames::TABLE &&
            std::any_of(event.batch.cbegin(), event.batch.cend(),
                        [token](const ZoneBatchCard &entry) { return entry.cardKey == token->getSerial(); })) {
            return;
        }
    }
    ZoneBatchCard made;
    made.card = token;
    made.cardKey = token->getSerial();
    made.zoneChanges = token->getZoneChanges();
    serverrules::applyPublicIdentity(made, token);
    made.facts = entered.facts; // read again when the triggers are offered (offerTriggers)
    made.controllerId = entered.controllerId;
    made.ownerId = token->getOwnerPlayerId() >= 0 ? token->getOwnerPlayerId() : entered.controllerId;
    TriggerEvent batch;
    batch.kind = rules::TriggerSpec::Event::ChangesZoneAll;
    batch.destinationZone = ZoneNames::TABLE; // originZone stays empty: a created token comes from no zone
    batch.turnPlayerId = activePlayer;
    batch.batch.append(made);
    noteZoneBatch(batch); // joins the tokens this command made before, whoever controls them
}

void Server_Game::noteDoorUnlocked(QObject *cardObject)
{
    auto *card = qobject_cast<Server_Card *>(cardObject);
    const rules::CardScriptLibrary *library = room ? room->getServer()->getCardScriptLibrary() : nullptr;
    const Server_CardZone *zone = card ? card->getZone() : nullptr;
    if (!automateCardEffects || !library || !zone || zone->getName() != ZoneNames::TABLE || card->getFaceDown() ||
        card->isOfferedTrigger() || !card->getTokenScript().isEmpty() || !card->getCopyOf().isEmpty() ||
        card->getActiveFace().isEmpty() || card->getUnlockedDoors().contains(card->getActiveFace())) {
        return;
    }
    const auto lookup = library->find(card->getName());
    if (!lookup || !lookup.script->isSplit()) {
        return;
    }
    const int face = lookup.script->faceIndex(card->getActiveFace());
    if (face < 0 || !lookup.script->faces[face].types.split(QLatin1Char(' ')).contains(QStringLiteral("Room"))) {
        return;
    }
    QStringList doors = card->getUnlockedDoors();
    doors.append(card->getActiveFace());
    card->setUnlockedDoors(doors);
    serverrules::invalidateActiveEvalCache(this);
    noteCardEvent(rules::TriggerSpec::Event::DoorUnlocked, card);
}

void Server_Game::noteTransformed(QObject *cardObject, const QString &oldFace, TransformBy cause)
{
    auto *card = qobject_cast<Server_Card *>(cardObject);
    const rules::CardScriptLibrary *library = room ? room->getServer()->getCardScriptLibrary() : nullptr;
    const Server_CardZone *zone = card ? card->getZone() : nullptr;
    if (!automateCardEffects || !library || !zone || zone->getName() != ZoneNames::TABLE || card->getFaceDown() ||
        card->isOfferedTrigger() || !card->getCopyOf().isEmpty()) {
        return;
    }
    // A token made from a double-faced token script (an Incubator token) turns over like a card; any other token has
    // no face to turn to.
    const bool scriptToken = !card->getTokenScript().isEmpty();
    if (!scriptToken && card->getDestroyOnZoneChange()) {
        return;
    }
    const auto lookup = scriptToken ? rules::CardScriptLibrary::Lookup{library->findToken(card->getTokenScript())}
                                    : library->find(card->getName());
    if (!lookup) {
        return;
    }
    const rules::FaceLayout layout = rules::FaceLayout::of(*lookup.script);
    if (!layout.doubleFaced) {
        return;
    }
    // Changing a modal double-faced card's face by hand (a card placed wrongly) is not a transform, even though a
    // modal permanent with a creature back face can transform through an effect.
    if (cause == TransformBy::Hand && layout.alternateMode == QLatin1String("Modal")) {
        return;
    }
    const auto faceOf = [&](const QString &face) { return face.isEmpty() ? layout.faceNames.value(0) : face; };
    if (faceOf(oldFace) == faceOf(card->getActiveFace())) {
        return;
    }
    if (cause != TransformBy::Effect && rules->enterPrompts.holdTransform(this, card)) {
        return; // the queue notes the event once what happens as it transforms is settled
    }
    noteCardEvent(rules::TriggerSpec::Event::Transformed, card);
}

void Server_Game::noteCardEvent(rules::TriggerSpec::Event kind,
                                QObject *card,
                                int sourceControllerId,
                                QObject *sourceCard,
                                const QString &originZone,
                                const QString &counterType,
                                int amount)
{
    TriggerEvent event;
    event.kind = kind;
    event.eventAmount = amount;
    event.originZone = originZone;
    event.counterType = counterType;
    event.sourceCard = sourceCard;
    event.sourceControllerId = sourceControllerId;
    event.subject = card;
    if (const auto *c = qobject_cast<const Server_Card *>(card)) {
        event.subjectZoneChanges = c->getZoneChanges();
        serverrules::applyPublicIdentity(event, c);
        event.token = c->getDestroyOnZoneChange();
        if (const Server_CardZone *zone = c->getZone()) {
            event.controllerId = zone->getPlayer() ? zone->getPlayer()->getPlayerId() : -1;
            if (kind == rules::TriggerSpec::Event::Entered && event.token && !event.faceDown &&
                zone->getName() == ZoneNames::TABLE && !c->isOfferedTrigger() && !c->isOfferedAbility()) {
                event.ownerId = event.controllerId; // CR 111.2: the player who creates a token is its owner
                event.tokenBatch = rules->tokenBatch;
                if (automateCardEffects && event.controllerId >= 0) {
                    const auto it = rules->turnHistory->firstTokenBatch.constFind(event.controllerId);
                    if (it == rules->turnHistory->firstTokenBatch.constEnd()) {
                        editTurnHistory().firstTokenBatch.insert(event.controllerId, event.tokenBatch);
                        event.firstTokenBatch = true;
                    } else {
                        event.firstTokenBatch = (*it == event.tokenBatch);
                    }
                }
            }
        }
    }
    noteTriggerEvent(event);
}

namespace
{

/// One target of a spell or ability on a stack, as the player @p youId who chose it sees it: a player, or a permanent
/// on a battlefield. Anything else (a card in a graveyard, a spell on the stack) is not judged and leaves the trigger
/// manual.
bool recordStackTarget(const rules::CardScriptLibrary &library,
                       Server_ArrowTarget *item,
                       int youId,
                       SpellTargetRecord &out)
{
    if (auto *player = qobject_cast<Server_AbstractPlayer *>(item)) {
        out.isPlayer = true;
        out.playerId = player->getPlayerId();
        return true;
    }
    auto *card = qobject_cast<Server_Card *>(item);
    const Server_CardZone *zone = card ? card->getZone() : nullptr;
    if (!card || !zone || zone->getName() != ZoneNames::TABLE || card->isOfferedTrigger()) {
        return false;
    }
    out.card = card;
    out.controllerId = zone->getPlayer() ? zone->getPlayer()->getPlayerId() : -1;
    out.facts = serverrules::factsOf(library, card, out.controllerId == youId);
    return true;
}

/// The activation kinds of the ability @p token stands for, recomputed as the activation noted them: the cost's tap,
/// sacrifice and counter parts, a planeswalker's loyalty, {X}, and the boast / power-up / exhaust restrictions.
QStringList activationKindsOfToken(const rules::CardScriptLibrary &library, Server_Card *token)
{
    Server_Card *source = token->getOfferedTriggerSource();
    if (!source) {
        return {};
    }
    const int index = token->getOfferedAbility();
    rules::ScriptAbility ability;
    if (index == rules::kGrantedAbilityOffer) {
        // A granted token carries '<grantor face name> + U+001F + <svar>', not an SVar of the host face.
        const GrantedAbilityLine granted = grantedAbilityLineOf(library, token);
        if (!granted.face) {
            return {};
        }
        ability = granted.line;
    } else {
        const serverrules::FaceChoice choice = serverrules::chooseFace(library, source);
        if (!choice) {
            return {};
        }
        if (index < 0 || !rules::AttachSpec::activatedAbility(choice.script->faces[choice.face], index, ability)) {
            return {};
        }
    }
    if (!ability.isValid()) {
        return {};
    }
    const QString cost = rules::GameLinkSpec(ability).cost();
    QStringList kinds = activationKindsOfCost(rules::Cost::parse(cost));
    if (rules::isLoyaltyAbility(ability)) {
        kinds.append(QStringLiteral("Loyalty"));
    }
    static const QRegularExpression xInCost(QStringLiteral("(^|[ <])X([ >/]|$)"));
    if (xInCost.match(cost).hasMatch()) {
        kinds.append(QStringLiteral("XCost"));
    }
    const rules::ActivationRestriction restriction = rules::ActivationRestriction::parse(ability);
    if (restriction.boast) {
        kinds.append(QStringLiteral("Boast"));
    }
    if (restriction.powerUp) {
        kinds.append(QStringLiteral("PowerUp"));
    }
    if (restriction.exhaust) {
        kinds.append(QStringLiteral("Exhaust"));
    }
    kinds.removeDuplicates();
    return kinds;
}

/// Mode$ AbilityCast with `TargetsValid$` / `IsSingleTarget$`: @p target was just chosen for the ability @p token on
/// @p activator's stack. Noted as an AbilityActivated target event, so the trigger is judged when the target is
/// chosen, as Forge does.
void noteAbilityTargeted(Server_Game *game,
                         const rules::CardScriptLibrary &library,
                         Server_Card *token,
                         Server_Player *activator,
                         Server_ArrowTarget *target,
                         const QList<Server_ArrowTarget *> &priorTargets)
{
    Server_Card *source = token->getOfferedTriggerSource();
    if (!source || !activator) {
        return;
    }
    TriggerEvent event;
    event.kind = rules::TriggerSpec::Event::AbilityActivated;
    event.abilityToken = token;
    event.spellTargetEvent = true;
    if (!recordStackTarget(library, target, activator->getPlayerId(), event.target)) {
        return;
    }
    const int index = token->getOfferedAbility();
    const serverrules::FaceChoice choice = serverrules::chooseFace(library, source);
    // IsSingleTarget$ needs the ability to be unable to take another target; a link the face does not settle keeps
    // the answer no, so the trigger stays manual rather than guessing.
    event.spellOnlyTarget =
        index >= 0 && choice && rules::abilityTakesOneTarget(choice.script->faces[choice.face], index);
    for (Server_ArrowTarget *prior : priorTargets) {
        SpellTargetRecord earlier;
        if (recordStackTarget(library, prior, activator->getPlayerId(), earlier)) {
            event.priorTargets.append(earlier);
        }
    }
    event.subject = source;
    serverrules::applyPublicIdentity(event, source);
    event.token = source->getDestroyOnZoneChange();
    event.controllerId = activator->getPlayerId();
    event.turnPlayerId = game->getActivePlayer();
    event.originZone = source->getZone() ? source->getZone()->getName() : QString();
    event.facts = serverrules::factsOf(library, source, true);
    event.activationKinds = activationKindsOfToken(library, token);
    game->noteTriggerEvent(event);
}

} // namespace

void Server_Game::noteSpellTargeted(Server_Card *spell,
                                    Server_ArrowTarget *target,
                                    const QList<Server_ArrowTarget *> &priorTargets)
{
    const rules::CardScriptLibrary *library = room ? room->getServer()->getCardScriptLibrary() : nullptr;
    const Server_CardZone *stack = spell ? spell->getZone() : nullptr;
    auto *caster = stack ? qobject_cast<Server_Player *>(stack->getPlayer()) : nullptr;
    // An activated ability on the stack: the same target event, judged by AbilityCast's own rule.
    if (spell && spell->isOfferedAbility()) {
        if (automateCardEffects && library && caster) {
            noteAbilityTargeted(this, *library, spell, caster, target, priorTargets);
        }
        return;
    }
    const QString &origin = spell ? spell->getCastFromZone() : QString();
    // The same spells the cast event covers: cast from the caster's own hand, command zone, graveyard, library or
    // exile, face up, not an offer.
    if (!automateCardEffects || !library || !caster || stack->getName() != ZoneNames::STACK ||
        (origin != ZoneNames::HAND && origin != ZoneNames::COMMAND && origin != ZoneNames::GRAVE &&
         origin != ZoneNames::DECK && origin != ZoneNames::EXILE) ||
        spell->getFaceDown() || spell->getDestroyOnZoneChange() || spell->isOfferedTrigger()) {
        return;
    }
    serverrules::BoardEvalScope evalScope(this, *library);
    auto record = [&](Server_ArrowTarget *item, SpellTargetRecord &out) {
        return recordStackTarget(*library, item, caster->getPlayerId(), out);
    };
    TriggerEvent event;
    event.kind = rules::TriggerSpec::Event::SpellCast;
    event.spellTargetEvent = true;
    if (!record(target, event.target)) {
        return;
    }
    // Nothing says when a caster is done choosing, so "only target" is known just for a spell that can take one at
    // most.
    if (priorTargets.isEmpty()) {
        const serverrules::FaceChoice choice = serverrules::chooseFace(*library, spell);
        event.spellOnlyTarget = choice && rules::spellTakesOneTarget(choice.script->faces[choice.face]);
    }
    for (Server_ArrowTarget *prior : priorTargets) {
        SpellTargetRecord earlier;
        if (record(prior, earlier)) {
            event.priorTargets.append(earlier);
        }
    }
    event.subject = spell;
    serverrules::applyPublicIdentity(event, spell);
    event.controllerId = caster->getPlayerId();
    event.turnPlayerId = getActivePlayer();
    event.spell = serverrules::spellFactsOf(*library, spell, true);
    event.eventCmc = event.spell.card.cmcKnown ? event.spell.card.cmc : -1;
    noteTriggerEvent(event);
}

void Server_Game::noteSpellCostPaid(Server_Card *spell, GameEventStorage *freeCast)
{
    const rules::CardScriptLibrary *library = room ? room->getServer()->getCardScriptLibrary() : nullptr;
    const Server_CardZone *stack = spell ? spell->getZone() : nullptr;
    auto *caster = stack ? qobject_cast<Server_Player *>(stack->getPlayer()) : nullptr;
    // MANA-SPENT-TRIGGER (`Mode$ SpellAbilityCast`): the cost of an activated ability on the stack was paid. Only the
    // spent-mana triggers read this event; never for a mana ability (CR 605.3b).
    if (spell && spell->isOfferedAbility()) {
        if (!automateCardEffects || !library || !caster || stack->getName() != ZoneNames::STACK ||
            !spell->getSpentFrom().known) {
            return;
        }
        Server_Card *source = spell->getOfferedTriggerSource();
        const int index = spell->getOfferedAbility();
        rules::ScriptAbility line;
        const rules::CardFace *face = nullptr;
        if (index == rules::kGrantedAbilityOffer) {
            const GrantedAbilityLine granted = grantedAbilityLineOf(*library, spell);
            face = granted.face;
            line = granted.line;
        } else if (source && index >= 0) {
            const serverrules::FaceChoice choice = serverrules::chooseFace(*library, source);
            if (choice) {
                face = &choice.script->faces[choice.face];
                rules::AttachSpec::activatedAbility(*face, index, line);
            }
        }
        if (!face || !line.isValid() || rules::isManaAbility(*face, line)) {
            return;
        }
        TriggerEvent event;
        event.kind = rules::TriggerSpec::Event::SpellCast;
        event.spellPaidEvent = true;
        event.abilityPaidEvent = true;
        event.subject = spell;
        serverrules::applyPublicIdentity(event, spell);
        event.controllerId = caster->getPlayerId();
        event.turnPlayerId = getActivePlayer();
        event.spell.spentFrom = spell->getSpentFrom();
        noteTriggerEvent(event);
        return;
    }
    const QString &origin = spell ? spell->getCastFromZone() : QString();
    // The same spells the cast event covers (see noteSpellTargeted).
    if (!automateCardEffects || !library || !caster || stack->getName() != ZoneNames::STACK ||
        (origin != ZoneNames::HAND && origin != ZoneNames::COMMAND && origin != ZoneNames::GRAVE &&
         origin != ZoneNames::DECK && origin != ZoneNames::EXILE) ||
        spell->getFaceDown() || spell->getDestroyOnZoneChange() || spell->isOfferedTrigger() ||
        spell->isOfferedAbility()) {
        return;
    }
    serverrules::BoardEvalScope evalScope(this, *library);
    if (freeCast) {
        CostPayer(this, caster, library).noticeFreeCast(spell, *freeCast);
    }
    TriggerEvent event;
    event.kind = rules::TriggerSpec::Event::SpellCast;
    event.spellPaidEvent = true;
    event.subject = spell;
    serverrules::applyPublicIdentity(event, spell);
    event.originZone = origin;
    event.controllerId = caster->getPlayerId();
    event.turnPlayerId = getActivePlayer();
    event.spell = serverrules::spellFactsOf(*library, spell, true);
    event.spell.paidKnown = true;
    // The per-type list is WUBRGC: the first five are the colours (`NoColoredMana$`). Empty: a manual cast.
    const QList<int> spentTypes = spell->getManaSpent();
    event.spell.manaTypesKnown = !spentTypes.isEmpty();
    for (int i = 0; i < spentTypes.size(); ++i) {
        event.spell.manaSpent += spentTypes[i];
        if (i < 5) {
            event.spell.coloredManaSpent += spentTypes[i];
        }
    }
    event.spell.timesKicked = std::max(0, spell->getTimesKicked());
    event.spell.spentFrom = spell->getSpentFrom(); // CS8: ManaFromTreasure and kin
    event.eventCmc = event.spell.card.cmcKnown ? event.spell.card.cmc : -1;
    noteTriggerEvent(event);
}

void Server_Game::noteDiscard(QObject *card, int playerId, int causeControllerId)
{
    const auto *c = qobject_cast<const Server_Card *>(card);
    const rules::CardScriptLibrary *library = room ? room->getServer()->getCardScriptLibrary() : nullptr;
    if (!automateCardEffects || !c || c->isOfferedTrigger()) {
        return;
    }
    TriggerEvent event;
    event.kind = rules::TriggerSpec::Event::Discarded;
    event.subject = card;
    serverrules::applyPublicIdentity(event, c);
    event.token = c->getDestroyOnZoneChange();
    event.controllerId = playerId; // the discarder, who owns the card
    event.ownerId = playerId;
    event.sourceControllerId = causeControllerId;   // ValidCause$: who controlled the discarding spell or ability
    event.newCardZoneChanges = c->getZoneChanges(); // noted after the move: the card already is the new object
    event.turnPlayerId = activePlayer;
    if (library) {
        serverrules::BoardEvalScope evalScope(this, *library);
        event.facts = serverrules::factsOf(*library, c, false, false);
    }
    noteTriggerEvent(event);

    // DiscardedAll: the cards one player discards in one command are one batch.
    ZoneBatchCard entry;
    entry.card = card;
    entry.cardKey = c->getSerial();
    entry.zoneChanges = c->getZoneChanges();
    serverrules::applyPublicIdentity(entry, c);
    entry.facts = event.facts;
    entry.controllerId = playerId;
    entry.ownerId = playerId;
    for (TriggerEvent &pending : pendingTriggerEvents) {
        if (pending.kind == rules::TriggerSpec::Event::DiscardedAll && pending.controllerId == playerId) {
            pending.batch.append(entry);
            if (pending.sourceControllerId != causeControllerId) {
                pending.sourceControllerId = -1; // discards of one batch with different causes: the cause is unknown
            }
            return;
        }
    }
    TriggerEvent all;
    all.kind = rules::TriggerSpec::Event::DiscardedAll;
    all.controllerId = playerId;
    all.ownerId = playerId;
    all.turnPlayerId = activePlayer;
    all.sourceControllerId = causeControllerId; // ValidCause$: the discarding command's spell or ability
    all.batch.append(entry);
    noteTriggerEvent(all);
}

void Server_Game::noteSacrificed(QObject *card, int controllerId)
{
    const auto *c = qobject_cast<const Server_Card *>(card);
    const rules::CardScriptLibrary *library = room ? room->getServer()->getCardScriptLibrary() : nullptr;
    if (!automateCardEffects || !c || !library || c->isOfferedTrigger()) {
        return;
    }
    // CR 708.2: a face-down permanent is sacrificed all the same ("whenever a player sacrifices a permanent" fires),
    // but it carries no public name or printed identity into the event.
    TriggerEvent event;
    event.kind = rules::TriggerSpec::Event::Sacrificed;
    event.subject = card;
    serverrules::applyPublicIdentity(event, c);
    event.token = c->getDestroyOnZoneChange();
    event.controllerId = controllerId; // the sacrificer, who controls it
    event.ownerId = -1;
    event.newCardZoneChanges = c->getZoneChanges() + 1; // noted before the move: one zone change later
    event.turnPlayerId = activePlayer;
    {
        serverrules::BoardEvalScope evalScope(this, *library);
        event.facts = serverrules::factsOf(*library, c, true, true);
        event.copyOrigin = effecthandlers::recordCopyOrigin(*library, c);
    }
    noteTriggerEvent(event);
}

void Server_Game::noteTappedForMana(QObject *card, int playerId, const QString &produced, bool nonManaAbility)
{
    const auto *c = qobject_cast<const Server_Card *>(card);
    if (!automateCardEffects || !c || c->isOfferedTrigger() || c->getFaceDown()) {
        return;
    }
    // TAPPED-LAND-FOR-MANA: a land tapped for mana is recorded for `Player.TappedLandForManaThisTurn` (Desolation).
    if (const rules::CardScriptLibrary *library = room ? room->getServer()->getCardScriptLibrary() : nullptr) {
        if (const rules::CardFace *face = serverrules::printedFaceOf(*library, c);
            face && !nonManaAbility && face->types.split(QLatin1Char(' ')).contains(QStringLiteral("Land"))) {
            editTurnHistory().tappedLandForMana.insert(playerId);
        }
    }
    TriggerEvent event;
    event.kind = rules::TriggerSpec::Event::TapsForMana;
    event.subject = card;
    event.subjectZoneChanges = c->getZoneChanges(); // DR2d: Defined$ TriggeredCard is this object while it stays put
    serverrules::applyPublicIdentity(event, c);
    event.controllerId = playerId;
    event.produced = nonManaAbility ? produced + QLatin1Char('*') : produced;
    event.turnPlayerId = activePlayer;
    noteTriggerEvent(event);
}

void Server_Game::forgetActivation(const QObject *token)
{
    if (!token) {
        return;
    }
    const quintptr id = objectSerial(token);
    const auto history = getTurnHistory();
    if (!history) {
        return;
    }
    for (int i = history->activations.size() - 1; i >= 0; --i) {
        if (history->activations.at(i).token == id) {
            editTurnHistory().activations.removeAt(i);
            return;
        }
    }
}

rules::TurnHistory &Server_Game::editTurnHistory()
{
    if (rules->turnHistory.use_count() > 1) {
        rules->turnHistory = std::make_shared<rules::TurnHistory>(*rules->turnHistory); // someone holds a snapshot
    }
    return *rules->turnHistory;
}

void Server_Game::noteLifeGained(int playerId, int amount)
{
    if (automateCardEffects && amount > 0) {
        editTurnHistory().lifeGained[playerId] += amount;
    }
}

void Server_Game::noteCardsDrawn(int playerId, int count, bool undo)
{
    if (!automateCardEffects || count <= 0) {
        return;
    }
    int &drawn = editTurnHistory().drawn[playerId];
    drawn = undo ? qMax(0, drawn - count) : drawn + count;
}

void Server_Game::noteCardDrawn(const QObject *card, bool undo)
{
    if (!automateCardEffects) {
        return;
    }
    const quintptr key = objectSerial(card);
    if (undo) {
        if (rules->turnHistory && rules->turnHistory->drawnCards.contains(key)) {
            editTurnHistory().drawnCards.remove(key);
        }
    } else {
        editTurnHistory().drawnCards.insert(key);
    }
}

void Server_Game::noteSacrificed(int playerId, int ownerId, const rules::CardFacts &facts, const Server_Card *card)
{
    if (!automateCardEffects) {
        return;
    }
    rules::TurnSacrifice sac;
    sac.playerId = playerId;
    sac.ownerId = ownerId;
    sac.facts = facts;
    sac.card = {card->getSerial(), card->getZoneChanges()};
    editTurnHistory().addSacrifice(sac);
}

void Server_Game::forgetEndStepDutiesOf(const Server_Card *card)
{
    const quintptr serial = card ? card->getSerial() : 0;
    for (int i = rules->endStepDuties.size() - 1; i >= 0; --i) {
        const EndStepDuty &held = rules->endStepDuties[i];
        const bool ours =
            serial != 0 && held.cardSerial != 0 ? held.cardSerial == serial : card && held.object.data() == card;
        if (ours) {
            const EndStepDuty duty = rules->endStepDuties.takeAt(i);
            if (duty.source == QLatin1String(UNEARTH_DUTY)) {
                rules->departedUnearths.append(duty); // an undo may bring the same object back
            }
        }
    }
}

void Server_Game::noteCardEntered(const QObject *card, const QString &from)
{
    // ATEOT-LEFT: a permanent that left the battlefield is a new object when it comes back (the card keeps its id and
    // pointer within one player's zones), so the end-step duties made for it are dropped here, where every move to
    // another zone is noted. A move between two battlefields (a change of controller) is not noted, so its duty stays.
    if (from == ZoneNames::TABLE) {
        forgetEndStepDutiesOf(qobject_cast<const Server_Card *>(card));
    }
    if (automateCardEffects) {
        const quintptr key = objectSerial(card);
        rules::TurnHistory &history = editTurnHistory();
        history.entered.insert(key, from);
        history.drawnCards.remove(key); // J5d: a card that changed zone is no longer "drawn this turn"
    }
}

void Server_Game::noteTokenCreated(const Server_Card *card, const QString &zoneName, int playerId)
{
    const rules::CardScriptLibrary *library = room ? room->getServer()->getCardScriptLibrary() : nullptr;
    if (!automateCardEffects || !card->getDestroyOnZoneChange() || card->isOfferedTrigger() ||
        card->isOfferedAbility()) {
        return;
    }
    rules::TurnMove move; // from stays empty: a created token comes from no zone
    move.to = zoneName;
    move.controllerId = playerId;
    move.ownerId = playerId;
    move.card = card->getSerial();
    if (library && !card->getFaceDown()) {
        if (tokenFactsWaiting) {
            tokenFactsWaiting->append(card);
        } else {
            serverrules::BoardEvalScope evalScope(this, *library);
            move.facts = serverrules::factsOf(*library, card, true);
        }
    }
    move.facts.tokenKnown = true;
    move.facts.isToken = true;
    move.token = {card->getSerial(), card->getZoneChanges()}; // see refreshTokenMove
    editTurnHistory().addMove(move);
}

Server_Game::TokenFactsBatch::TokenFactsBatch(Server_Game *_game) : game(_game), outer(_game->tokenFactsWaiting)
{
    game->tokenFactsWaiting = &tokens;
}

Server_Game::TokenFactsBatch::~TokenFactsBatch()
{
    game->tokenFactsWaiting = outer;
    const rules::CardScriptLibrary *library = game->room ? game->room->getServer()->getCardScriptLibrary() : nullptr;
    if (!library || tokens.isEmpty()) {
        return;
    }
    serverrules::BoardEvalScope evalScope(game, *library);
    for (const QPointer<const QObject> &token : std::as_const(tokens)) {
        EnterBatch::refreshTokenHistory(game, *library, qobject_cast<const Server_Card *>(token.data()));
    }
}

void Server_Game::recordTurnHistory(const TriggerEvent &event)
{
    if (!automateCardEffects) {
        return;
    }
    switch (event.kind) {
        case rules::TriggerSpec::Event::LifeGained:
            if (event.eventAmount > 0) {
                editTurnHistory().lifeGained[event.controllerId] += event.eventAmount;
            }
            break;
        case rules::TriggerSpec::Event::LifeLost:
            if (event.eventAmount > 0) {
                editTurnHistory().lifeLost[event.controllerId] += event.eventAmount;
            }
            break;
        case rules::TriggerSpec::Event::Explores:
            editTurnHistory().explored[event.controllerId] += 1; // PlayerCountPropertyYou$ExploredThisTurn
            break;
        case rules::TriggerSpec::Event::Attacks: {
            rules::TurnHistory &history = editTurnHistory();
            ++history.attackersDeclared[event.controllerId];
            // CreaturesAttackedThisTurn: the attacker as declared, kept for a later count.
            const auto *card = qobject_cast<const Server_Card *>(event.subject.data());
            rules::TurnAttacker attacker;
            attacker.controllerId = event.controllerId;
            attacker.defenderId = event.defenderPlayerId;
            attacker.card = qMakePair(card ? card->getSerial() : quintptr(0),
                                      card ? card->getZoneChanges() : event.subjectZoneChanges);
            attacker.facts = event.facts;
            attacker.combat = history.combatsBegun;
            history.addAttacker(attacker);
            break;
        }
        case rules::TriggerSpec::Event::RolledDie:
            // Number$: the ordinal of this die among the player's rolls this turn (read before the increment
            // by noteTriggerEvent).
            ++editTurnHistory().diceRolled[event.controllerId];
            break;
        case rules::TriggerSpec::Event::Surveil:
            // YouSurveilThisTurn: the cards looked at (the handler passes how many).
            editTurnHistory().surveilled[event.controllerId] += qMax(0, event.eventAmount);
            break;
        case rules::TriggerSpec::Event::Scry:
            // YouScryThisTurn: the cards looked at (the handler passes how many).
            editTurnHistory().scried[event.controllerId] += qMax(0, event.eventAmount);
            break;
        case rules::TriggerSpec::Event::SearchedLibrary:
            // SearchedLibrary count: one search of the player's library (the search effect notes it once).
            ++editTurnHistory().searchedLibrary[event.controllerId];
            break;
        case rules::TriggerSpec::Event::Discarded: {
            rules::TurnHistory &history = editTurnHistory();
            ++history.discarded[event.controllerId];
            // KW-MAYHEM: remember which card it was, so it may be cast from a graveyard for its Mayhem cost this turn.
            if (event.subject) {
                history.discardedCards.insert(objectSerial(event.subject.data()));
            }
            break;
        }
        case rules::TriggerSpec::Event::CommitCrime:
            ++editTurnHistory().crimes[event.controllerId];
            break;
        case rules::TriggerSpec::Event::SpellCast: {
            if (event.spellTargetEvent || event.spellPaidEvent) {
                break; // a target chosen or a cost paid for a spell already counted when it was cast
            }
            rules::TurnCast cast;
            cast.casterId = event.controllerId;
            cast.spell = event.spell;
            // Q1b: the cast card's identity, so `CastSaSource` can tell it from the resolving source in this turn's
            // cast history (the card keeps its identity across the stack).
            cast.card = objectSerial(event.subject.data());
            if (const auto *spell = qobject_cast<const Server_Card *>(event.subject.data())) {
                cast.cardZoneChanges = spell->getZoneChanges();
            }
            editTurnHistory().addCast(cast);
            break;
        }
        case rules::TriggerSpec::Event::AbilityActivated: {
            if (event.spellTargetEvent) {
                break; // a target chosen for an ability already counted when it was activated
            }
            if (event.tappedCostPaid) {
                break; // the second note, made when the cost's tapped cards are known; already counted above
            }
            rules::TurnActivation activation;
            activation.playerId = event.controllerId;
            activation.fromZone = event.originZone;
            activation.kinds = event.activationKinds;
            activation.facts = event.facts;
            activation.token = objectSerial(event.abilityToken.data());
            editTurnHistory().addActivation(activation);
            break;
        }
        case rules::TriggerSpec::Event::TurnFaceUp: {
            // TURNED-FACE-UP-THIS-TURN: kept by identity and zone-change count, like the block record.
            if (const auto *turned = qobject_cast<const Server_Card *>(event.subject.data())) {
                editTurnHistory().turnedFaceUp.insert(qMakePair(turned->getSerial(), turned->getZoneChanges()));
            }
            break;
        }
        case rules::TriggerSpec::Event::LandPlayed: {
            // LANDS-PLAYED-LIST: the land play with the facts and origin zone it had before the move, for
            // `PlayerCountPropertyYou$LandsPlayed <selector>` (Card.inRealZoneExile, Card.!inRealZoneHand, ...).
            rules::TurnLandPlay play;
            play.playerId = event.controllerId;
            play.fromZone = event.originZone;
            const auto *land = qobject_cast<const Server_Card *>(event.subject.data());
            play.ownerId = land ? land->getOwnerPlayerId() : -1;
            const rules::CardScriptLibrary *library = room ? room->getServer()->getCardScriptLibrary() : nullptr;
            if (land && library) {
                serverrules::BoardEvalScope evalScope(this, *library);
                play.facts = serverrules::factsOf(*library, land, true, false, false, nullptr, false);
            }
            play.facts.zoneName = event.originZone;
            editTurnHistory().addLandPlay(play);
            break;
        }
        case rules::TriggerSpec::Event::ZoneChanged: {
            rules::TurnMove move;
            move.from = event.originZone;
            move.to = event.destinationZone;
            move.controllerId = event.controllerId;
            move.ownerId = event.ownerId;
            move.facts = event.facts; // typesKnown is false for a hidden or face-down card
            move.card = objectSerial(event.subject.data());
            editTurnHistory().addMove(move);
            break;
        }
        default:
            break;
    }
}

void Server_Game::noteTargetedPlayer(int playerId, int sourceControllerId, QObject *sourceCard)
{
    if (!automateCardEffects || playerId < 0) {
        return;
    }
    TriggerEvent event;
    event.kind = rules::TriggerSpec::Event::BecomesTarget;
    event.playerSubject = true;
    event.controllerId = playerId;
    event.sourceControllerId = sourceControllerId;
    event.sourceCard = sourceCard;
    event.turnPlayerId = activePlayer;
    noteTriggerEvent(event);
}

void Server_Game::notePlayerEvent(rules::TriggerSpec::Event kind,
                                  int playerId,
                                  int amount,
                                  int firstCardInDrawStep,
                                  int scryBottom)
{
    if (!automateCardEffects) {
        return;
    }
    TriggerEvent event;
    event.kind = kind;
    event.controllerId = playerId;
    event.eventAmount = amount;
    event.scryBottom = scryBottom;
    event.firstCardInDrawStep = firstCardInDrawStep;
    if (kind == rules::TriggerSpec::Event::LifeLost) {
        event.sourceControllerId = lifeLossCauseController; // ValidCause$: -1 unless a LoseLife effect is running
    }
    event.turnPlayerId = activePlayer;
    noteTriggerEvent(event);
}

void Server_Game::notePlayerCounterEvent(int playerId, const QString &counterType, int amount)
{
    if (!automateCardEffects || playerId < 0 || amount <= 0 || counterType.isEmpty()) {
        return;
    }
    // A player counter is noted as one event with the total amount, the player as its subject.
    TriggerEvent event;
    event.kind = rules::TriggerSpec::Event::CounterAddedOnce;
    event.playerSubject = true;
    event.controllerId = playerId;
    event.counterType = counterType;
    event.eventAmount = amount;
    event.turnPlayerId = activePlayer;
    noteTriggerEvent(event);
}

void Server_Game::notePlayerCountersRemoved(int playerId, const QString &kind, int change)
{
    if (!automateCardEffects || playerId < 0 || change == 0) {
        return;
    }
    editTurnHistory().noteCountersRemoved(playerId, kind, change);
}

void Server_Game::noteControllerChanged(QObject *card, int originalControllerId)
{
    if (!automateCardEffects || !card) {
        return;
    }
    TriggerEvent event;
    event.kind = rules::TriggerSpec::Event::ChangesController;
    event.subject = card;
    event.originalControllerId = originalControllerId;
    event.turnPlayerId = activePlayer;
    if (const auto *c = qobject_cast<const Server_Card *>(card)) {
        serverrules::applyPublicIdentity(event, c);
        event.controllerId = c->getZone() && c->getZone()->getPlayer() ? c->getZone()->getPlayer()->getPlayerId() : -1;
    }
    noteTriggerEvent(event);
}

void Server_Game::noteDayTimeChanged(DayTime before, DayTime after, int controllerId)
{
    if (!automateCardEffects || before == after || after == DayTime::Neither) {
        return;
    }
    TriggerEvent event;
    event.kind = rules::TriggerSpec::Event::DayTimeChanges;
    event.controllerId = controllerId;
    event.eventAmount = int(after); // TriggerContext::dayTime reads it
    event.turnPlayerId = activePlayer;
    noteTriggerEvent(event);
}

void Server_Game::noteVoteFinished(const QList<int> &voters, const QStringList &choices)
{
    if (!automateCardEffects || voters.isEmpty() || voters.size() != choices.size()) {
        return;
    }
    TriggerEvent event;
    event.kind = rules::TriggerSpec::Event::Vote;
    event.voteVoters = voters;
    event.voteChoices = choices;
    event.turnPlayerId = activePlayer;
    noteTriggerEvent(event);
}

void Server_Game::showDayNightBoundFaces(GameEventStorage &ges, bool noteEvents)
{
    if (!automateCardEffects || dayTime == DayTime::Neither) {
        return;
    }
    const rules::CardScriptLibrary *library = room ? room->getServer()->getCardScriptLibrary() : nullptr;
    if (!library) {
        return;
    }
    const bool night = dayTime == DayTime::Night;
    bool changed = false;
    for (Server_AbstractPlayer *participant : getPlayers()) {
        Server_CardZone *table = participant ? participant->getZones().value(ZoneNames::TABLE) : nullptr;
        if (!table) {
            continue;
        }
        for (Server_Card *card : table->getCards()) {
            // A token or copy of a double-faced card has no script of its own: leave its face to the player. A
            // phased-out permanent is treated as though it does not exist (CR 702.26b): it transforms as it phases in
            // (phasing::phaseIn runs this again).
            if (card->getFaceDown() || card->getDestroyOnZoneChange() || !card->getTokenScript().isEmpty() ||
                !card->getCopyOf().isEmpty() || card->getPhasedOut()) {
                continue;
            }
            const auto lookup = library->find(card->getName());
            if (!lookup) {
                continue;
            }
            QString wanted;
            for (const rules::CardFace &face : lookup.script->faces) {
                const rules::DayNightKeywords keywords = rules::DayNightKeywords::parse(face);
                if (night ? keywords.nightbound : keywords.daybound) {
                    wanted = face.name;
                    break;
                }
            }
            if (wanted.isEmpty()) {
                continue;
            }
            const QString shown =
                card->getActiveFace().isEmpty() ? lookup.script->faces.first().name : card->getActiveFace();
            if (shown == wanted) {
                continue;
            }
            const QString before = card->getActiveFace();
            if (participant->setCardAttrHelper(ges, participant->getPlayerId(), ZoneNames::TABLE, card->getId(),
                                               AttrActiveFace, wanted) == Response::RespOk) {
                changed = true;
                if (noteEvents) {
                    noteTransformed(card, before, TransformBy::Rules);
                }
            }
        }
    }
    if (changed) {
        serverrules::invalidateActiveEvalCache(this);
    }
}

void Server_Game::setDayTimeAndTransform(DayTime after, int controllerId, GameEventStorage &ges)
{
    const DayTime before = dayTime;
    if (before == after) {
        return;
    }
    dayTime = after;
    noteDayTimeChanged(before, after, controllerId); // Mode$ DayTimeChanges
    showDayNightBoundFaces(ges);
}

void Server_Game::noteManaSpentToCastSpell(int playerId, int amount)
{
    if (!automateCardEffects || playerId < 0 || amount <= 0) {
        return;
    }
    const int before = rules->turnHistory->manaSpentCastingSpells.value(playerId, 0);
    const int after = before + amount;
    editTurnHistory().manaSpentCastingSpells[playerId] = after;
    TriggerEvent event;
    event.kind = rules::TriggerSpec::Event::ManaExpend;
    event.controllerId = playerId;
    event.expendBefore = before;
    event.eventAmount = after;
    event.turnPlayerId = activePlayer;
    noteTriggerEvent(event);
}

QList<QPointer<QObject>> Server_Game::enteredCards() const
{
    QList<QPointer<QObject>> cards;
    for (const TriggerEvent &event : pendingTriggerEvents) {
        if (event.kind == rules::TriggerSpec::Event::Entered) {
            cards.append(event.subject);
        }
    }
    return cards;
}

std::optional<TriggerEvent> Server_Game::takeEnteredEvent(const QObject *card)
{
    // The card still enters together with the others, though its own entry goes on in a later command.
    using Member = QPair<QPointer<Server_ArrowTarget>, int>;
    const QList<QPointer<QObject>> entered = enteredCards();
    for (const QPointer<QObject> &object : entered) {
        auto *member = qobject_cast<Server_Card *>(object.data());
        if (!member) {
            continue;
        }
        // Next to the ones taken out before, which each member already remembers.
        QList<Member> batch = member->getEnteredWith();
        for (const QPointer<QObject> &other : entered) {
            if (auto *each = qobject_cast<Server_Card *>(other.data())) {
                const Member entry(QPointer<Server_ArrowTarget>(each), each->getZoneChanges());
                if (!batch.contains(entry)) {
                    batch.append(entry);
                }
            }
        }
        member->setEnteredWith(batch);
    }
    std::optional<TriggerEvent> taken;
    for (int i = pendingTriggerEvents.size() - 1; i >= 0; --i) {
        if (pendingTriggerEvents[i].kind == rules::TriggerSpec::Event::Entered &&
            pendingTriggerEvents[i].subject == card) {
            taken = pendingTriggerEvents.takeAt(i);
        }
    }
    return taken;
}

/// EntersTappedLine: does a permanent on the battlefield carry an `X enter tapped` line whose selector matches @p card?
/// MTG 614.12: a line covering a general set of permanents doesn't apply to its own card or to cards entering with it,
/// so holders in @p entering are skipped.
void Server_Game::applyEnterReplacements(GameEventStorage &ges)
{
    EnterBatch::run(this, ges, false);
    rules->advanceTokenBatchIfUsed(pendingTriggerEvents);
}

void Server_Game::refreshEnteredFacts(GameEventStorage &ges)
{
    // CR 603.6: enters triggers look at the battlefield with everything that entered on it, so the statics come
    // before the offers, and the facts noted when each card arrived are read again.
    recomputeStatics(ges);
    std::optional<serverrules::BoardEvalScope> evalScope;
    if (const rules::CardScriptLibrary *library = room ? room->getServer()->getCardScriptLibrary() : nullptr) {
        evalScope.emplace(this, *library);
    }
    for (TriggerEvent &event : pendingTriggerEvents) {
        const auto *card = event.kind == rules::TriggerSpec::Event::Entered
                               ? qobject_cast<const Server_Card *>(event.subject.data())
                               : nullptr;
        const Server_CardZone *zone = card ? card->getZone() : nullptr;
        if (!zone || zone->getName() != QLatin1String(ZoneNames::TABLE) ||
            card->getZoneChanges() != event.subjectZoneChanges) {
            continue; // gone already: what it was when it arrived stands
        }
        TriggerEvent now = event;
        now.facts = {};
        captureEventCardFacts(now);
        if (now.facts.typesKnown || now.facts.powerKnown || now.facts.cmcKnown) {
            event.facts = now.facts;
        }
    }
}

void Server_Game::openDeferredEnterPrompt(GameEventStorage &ges)
{
    rules->enterPrompts.advance(this, ges);
    openDeferredMiraclePrompt(ges); // a draw a resolve left waiting
    if (rules->pendingResolve) {
        return;
    }
    askOptionalUntaps(ges);
    if (rules->pendingResolve) {
        return;
    }
    askOpeningHand(ges);
    if (rules->pendingResolve) {
        return;
    }
    // KW-MADNESS: a madness card exiled during a resolve waits for its question until the resolve is done.
    for (Server_AbstractPlayer *each : getPlayers()) {
        if (auto *player = qobject_cast<Server_Player *>(each); player && !player->getConceded()) {
            player->askNextMadness(ges);
            break; // askNextMadness orders every player itself
        }
    }
}

void Server_Game::openDeferredMiraclePrompt(GameEventStorage &ges)
{
    if (!automateCardEffects || rules->pendingResolve) {
        return;
    }
    QList<Server_Player *> players;
    for (Server_AbstractPlayer *each : getPlayers()) {
        if (auto *player = qobject_cast<Server_Player *>(each); player && !player->getConceded()) {
            players.append(player);
        }
    }
    // APNAP: the active player's offer first, then the rest in turn order.
    for (int i = 0; i < players.size(); ++i) {
        if (players[i]->getPlayerId() == activePlayer) {
            std::rotate(players.begin(), players.begin() + i, players.end());
            break;
        }
    }
    for (Server_Player *player : players) {
        player->openDeferredMiraclePrompt(ges);
        if (rules->pendingResolve) {
            return; // one question at a time
        }
    }
}

Response::ResponseCode
Server_Game::answerEnterTapUnlessLife(const PendingResolve &pending, const QStringList &keys, GameEventStorage &ges)
{
    auto *controller = qobject_cast<Server_Player *>(getPlayers().value(pending.casterId, nullptr));
    Server_Card *card = rules->enterPrompts.cardOf(this, pending);
    if (!card || !controller) {
        closePrompt(Event_PromptClosed::STALE, QStringLiteral("the card is no longer on the battlefield"), ges);
        return Response::RespContextError;
    }
    const int playerId = controller->getPlayerId();
    if (pending.enterTapUnlessReveal) {
        // SNARL: reveal the chosen hand card if it is still there; otherwise (declined or gone) enter tapped.
        Server_CardZone *hand = controller->getZones().value(ZoneNames::HAND);
        Server_Card *shown = nullptr;
        if (hand && !keys.isEmpty() && keys.first().startsWith(QLatin1String("reveal:"))) {
            bool ok = false;
            const int handId = keys.first().mid(7).toInt(&ok);
            shown = ok ? hand->getCard(handId) : nullptr;
        }
        rules->enterPrompts.onTapUnlessAnswered(pending.promptId, shown != nullptr);
        closePrompt(Event_PromptClosed::ANSWERED, QString(), ges);
        if (shown) {
            controller->revealCards(hand, {shown}, {shown->getId()}, false, -1, false, ges);
        }
        openDeferredEnterPrompt(ges);
        return Response::RespOk;
    }
    const bool wantsPay = !keys.isEmpty() && keys.first() == QLatin1String("pay");
    const bool paid = wantsPay && controller->hasLifeCounter() &&
                      serverrules::payableLife(controller, rules::LifePayment::NotACost) >= pending.enterTapUnlessLife;
    rules->enterPrompts.onTapUnlessAnswered(pending.promptId, paid);
    closePrompt(Event_PromptClosed::ANSWERED, QString(), ges);
    if (paid) {
        ResolveRecord record;
        record.noSpell = true;
        record.spellName = card->getName();
        record.casterPlayerId = playerId;
        mutators::changeLife(controller, ges, -pending.enterTapUnlessLife, &record.steps);
        pushResolveRecord(record);
    }
    openDeferredEnterPrompt(ges);
    return Response::RespOk;
}

void Server_Game::openCastChoices(GameEventStorage &ges)
{
    const QList<QPair<int, int>> casts = rules->pendingCastChoices;
    rules->pendingCastChoices.clear();
    if (!automateCardEffects) {
        return;
    }
    for (const QPair<int, int> &cast : casts) {
        auto *player = qobject_cast<Server_Player *>(getPlayers().value(cast.first, nullptr));
        Server_CardZone *stack = player ? player->getZones().value(ZoneNames::STACK) : nullptr;
        if (Server_Card *spell = stack ? stack->getCard(cast.second) : nullptr) {
            player->openCastChoice(spell, ges);
        }
    }
}

void Server_Game::offerTriggers(GameEventStorage &ges, QList<QPair<int, int>> *created)
{
    rules->advanceTokenBatchIfUsed(pendingTriggerEvents);
    const QList<TriggerEvent> events = pendingTriggerEvents;
    pendingTriggerEvents.clear();
    rules->manualTappedOnMove.clear();
    QList<QPair<int, int>> madeHere;
    QList<QPair<int, int>> *sink = created ? created : &madeHere;
    const int offersBefore = int(sink->size());
    ::offerTriggers(this, events, ges, sink);
    // CAST-OTHERS: remember what each cast's command offered, for taking that cast back.
    const QList<QPair<int, int>> made = sink->mid(offersBefore);
    if (!made.isEmpty()) {
        for (const TriggerEvent &event : events) {
            const auto *spell = qobject_cast<const Server_Card *>(event.subject.data());
            if (event.kind == rules::TriggerSpec::Event::SpellCast && !event.spellTargetEvent &&
                !event.spellPaidEvent && spell) {
                rules->castOffers[{event.controllerId, spell->getId()}] = made;
            } else if (event.kind == rules::TriggerSpec::Event::SpellCast && event.spellPaidEvent && spell) {
                // MANA-SPENT-TRIGGER: the offers the spent mana raised are taken back with the cast.
                QList<QPair<int, int>> &kept = rules->castOffers[{event.controllerId, spell->getId()}];
                for (const QPair<int, int> &offer : made) {
                    if (!kept.contains(offer)) {
                        kept.append(offer);
                    }
                }
            }
        }
    }
    rules->departedTriggerBuffs.clear();
}

bool Server_Game::hasPendingTriggerEvents() const
{
    return !pendingTriggerEvents.isEmpty();
}

bool controlSubjectIs(const ControlEffect &entry, const Server_Card *card)
{
    return card && (entry.subjectSerial != 0 ? entry.subjectSerial == card->getSerial() : entry.subject == card);
}

void Server_Game::markLandPlayBatch(QObject *card, const QString &originZone)
{
    for (TriggerEvent &event : pendingTriggerEvents) {
        if (event.kind != rules::TriggerSpec::Event::ChangesZoneAll || event.originZone != originZone) {
            continue;
        }
        for (ZoneBatchCard &entry : event.batch) {
            if (entry.card == card) {
                entry.facts.landPlayCause = true;
            }
        }
    }
}

void Server_Game::noteZoneBatch(const TriggerEvent &batch)
{
    for (TriggerEvent &event : pendingTriggerEvents) {
        if (event.kind == rules::TriggerSpec::Event::ChangesZoneAll && event.originZone == batch.originZone &&
            event.destinationZone == batch.destinationZone) {
            event.batch.append(batch.batch);
            return;
        }
    }
    noteTriggerEvent(batch);
}

void Server_Game::offerZoneBatches(GameEventStorage &ges, QList<QPair<int, int>> *createdOut)
{
    rules->advanceTokenBatchIfUsed(pendingTriggerEvents);
    QList<TriggerEvent> events;
    for (const TriggerEvent &event : pendingTriggerEvents) {
        if (offeredByAutomation(event)) {
            events.append(event);
        }
    }
    pendingTriggerEvents.clear();
    rules->manualTappedOnMove.clear();
    ::offerTriggers(this, events, ges, createdOut);
    rules->departedTriggerBuffs.clear();
}

QList<QPair<int, int>> Server_Game::offerCastTriggers(GameEventStorage &ges, int cardId)
{
    QList<TriggerEvent> casts;
    for (int i = 0; i < pendingTriggerEvents.size();) {
        const TriggerEvent &event = pendingTriggerEvents.at(i);
        const auto *spell = qobject_cast<const Server_Card *>(event.subject.data());
        if (event.kind == rules::TriggerSpec::Event::SpellCast && !event.spellPaidEvent && !event.spellTargetEvent &&
            spell && spell->getId() == cardId) {
            casts.append(event);
            pendingTriggerEvents.removeAt(i);
        } else {
            ++i;
        }
    }
    QList<QPair<int, int>> made;
    if (!casts.isEmpty()) {
        ::offerTriggers(this, casts, ges, &made);
    }
    return made;
}

void Server_Game::removeEotBuffs(const QList<EndOfTurnBuff> &buffs)
{
    followBuffTargets(rules->eotBuffs);
    for (const EndOfTurnBuff &buff : buffs) {
        rules->eotBuffs.removeOne(buff);
    }
}

void Server_Game::pruneEotBuffsOf(int playerId, int cardId, Server_Card *card)
{
    // S5-1: the card is between zones: still the old object, with its old id and zone-change count. Where it ends up
    // (on another player's battlefield it is the same object, CR 400.7) is looked up by followBuffTargets.
    const quintptr cardKey = card ? card->getSerial() : 0;
    const auto moves = [&](int onPlayer, int withId, const QPointer<QObject> &object, int zoneChanges) {
        return zoneChanges >= 0 // it already moved once in this command, so its place is out of date
                   ? card && object == card && zoneChanges == card->getZoneChanges()
                   : onPlayer == playerId && withId == cardId;
    };
    for (int i = rules->eotBuffs.size() - 1; i >= 0; --i) {
        EndOfTurnBuff &buff = rules->eotBuffs[i];
        if (card && buff.mustBlockAttackerCardId != -1 &&
            moves(buff.mustBlockAttackerPlayerId, buff.mustBlockAttackerCardId, buff.mustBlockAttackerCard,
                  buff.mustBlockAttackerZoneChanges)) {
            if (buff.recordedAttackerCardId < 0) {
                buff.recordedAttackerPlayerId = playerId;
                buff.recordedAttackerCardId = cardId;
            }
            buff.mustBlockAttackerCard = card;
            buff.mustBlockAttackerZoneChanges = card->getZoneChanges();
            buff.mustBlockAttackerCardId = EndOfTurnBuff::kOffBattlefield;
        }
        if (!moves(buff.targetPlayerId, buff.targetCardId, buff.targetCard, buff.targetZoneChanges)) {
            continue;
        }
        buff.targetPlayerId = playerId;
        buff.targetCardId = cardId;
        if (card && !grantedLinesOf(buff, GrantedLineKind::Triggers).isEmpty() &&
            rules->departedTriggerBuffs.size() < 32) {
            rules->departedTriggerBuffs.append({cardKey, buff});
        }
        if (!card && !buff.duration.card) {
            rules->eotBuffs.removeAt(i);
            continue;
        }
        if (!buff.duration.card) {
            if (buff.recordedCardId < 0) {
                buff.recordedPlayerId = playerId;
                buff.recordedCardId = cardId;
            }
            buff.targetCard = card;
            buff.targetZoneChanges = card->getZoneChanges();
        }
        buff.targetCardId = EndOfTurnBuff::kOffBattlefield;
    }
}

void Server_Game::holdStackBuffs(int playerId, int cardId, Server_Card *card)
{
    followBuffTargets(rules->eotBuffs);
    for (EndOfTurnBuff &buff : rules->eotBuffs) {
        if (!buff.keptFromStack) {
            continue;
        }
        const bool onSpell =
            buff.keptOnZoneChanges >= 0 && buff.targetCard == card && buff.keptOnZoneChanges == card->getZoneChanges();
        const bool onPermanent =
            buff.keptOnZoneChanges < 0 && buff.targetPlayerId == playerId && buff.targetCardId == cardId;
        if (!onSpell && !onPermanent) {
            continue;
        }
        // The first place it had is how the undo step of the effect names it.
        if (buff.recordedCardId < 0) {
            buff.recordedPlayerId = playerId;
            buff.recordedCardId = cardId;
        }
        // Between zones: on no card id, so the battlefield pruning leaves it alone.
        buff.targetCard = card;
        buff.keptOnZoneChanges = card->getZoneChanges();
        buff.targetCardId = EndOfTurnBuff::kOffBattlefield;
    }
}

void Server_Game::settleStackBuffs(Server_Card *card)
{
    const Server_CardZone *zone = card->getZone();
    const bool onTable = zone->getName() == QLatin1String(ZoneNames::TABLE);
    bool moved = false;
    for (EndOfTurnBuff &buff : rules->eotBuffs) {
        // targetZoneChanges >= 0: pruned by this move (it left the battlefield), not held.
        if (!buff.keptFromStack || buff.targetCard != card || buff.targetCardId != EndOfTurnBuff::kOffBattlefield ||
            buff.targetZoneChanges >= 0) {
            continue;
        }
        buff.targetPlayerId = zone->getPlayer()->getPlayerId();
        buff.targetCardId = card->getId();
        buff.keptOnZoneChanges = onTable ? -1 : card->getZoneChanges();
        if (onTable) {
            buff.targetCard = nullptr;
        }
        moved = true;
    }
    if (moved) {
        serverrules::invalidateActiveEvalCache(this);
    }
}

void Server_Game::restampStackBuffs(const Server_Card *card)
{
    for (EndOfTurnBuff &buff : rules->eotBuffs) {
        if (buff.keptFromStack && buff.keptOnZoneChanges >= 0 && buff.targetCard == card) {
            buff.keptOnZoneChanges = card->getZoneChanges();
        }
    }
    serverrules::invalidateActiveEvalCache(this);
}

bool Server_Game::delayedOfferPending(int effectId) const
{
    for (Server_AbstractPlayer *abstractPlayer : getPlayers()) {
        auto *player = qobject_cast<Server_Player *>(abstractPlayer);
        Server_CardZone *stack = player ? player->getZones().value(ZoneNames::STACK) : nullptr;
        for (const Server_Card *card : stack ? stack->getCards() : QList<Server_Card *>()) {
            if (card->isOfferedTrigger() && rules::isEffectTriggerOffer(card->getOfferedTrigger()) &&
                rules::effectIdOfOffer(card->getOfferedTrigger()) == effectId) {
                return true;
            }
        }
    }
    return false;
}

namespace
{
int lastRecordIndex(const QList<ResolveRecord> &history);
}

void Server_Game::pruneEffectStatics(GameEventStorage &ges)
{
    // ForgetOnPhasedIn$: an effect that ends because its source is gone (a token copy that left, a controller who
    // conceded) ends its "until" duration: what it holds phases in (CR 610.3, 702.26b). The step lets an undo of the
    // resolve that did it phase them out again.
    const auto releaseHeld = [&](const EffectStatic &held, int index) {
        if (!held.forgetOnPhasedIn) {
            return;
        }
        QStringList returned;
        QStringList tapped;
        QList<Server_Card *> back;
        for (const RememberedObject &object : held.remembered) {
            Server_Card *card = serverrules::rememberedCard(this, object);
            if (!card || !serverrules::rememberedObjectPresent(this, object) || !card->getPhasedOutHeld() ||
                !card->getZone() || !card->getZone()->getPlayer()) {
                continue;
            }
            const bool indirectly = card->getPhasedOutIndirectly();
            for (Server_Card *each : phasing::phaseIn(ges, card)) {
                const Server_CardZone *zone = each->getZone();
                const int holderId = zone && zone->getPlayer() ? zone->getPlayer()->getPlayerId() : -1;
                returned.append(QStringLiteral("%1:%2:%3:%4")
                                    .arg(holderId)
                                    .arg(each->getId())
                                    .arg(each != card || indirectly ? 1 : 0)
                                    .arg(each == card ? 1 : 0));
                back.append(each);
                if (held.phaseInTapped && each == card && !each->getTapped() && zone && zone->getPlayer() &&
                    mutators::setCardTapped(zone->getPlayer(), ges, each, true, true)) {
                    tapped.append(QStringLiteral("%1:%2").arg(holderId).arg(each->getId()));
                }
            }
        }
        if (back.isEmpty()) {
            return;
        }
        if (undoentries::commandMadeResolve(this)) {
            if (const int last = lastRecordIndex(rules->resolveHistory); last >= 0) {
                ResolveUndoStep step = effecthandlers::handlerStep(QStringLiteral("Phases"), held.controllerId, -1);
                step.data.insert(QStringLiteral("returned"), returned);
                step.data.insert(QStringLiteral("tapped"), tapped);
                rules->resolveHistory[last].steps.append(step);
                // The effect ends with it: an undo of this resolve puts the effect back along with what it holds.
                rules->resolveHistory[last].steps.append(serverrules::effectEndedStep(this, held, index));
            }
        }
    };
    const rules::CardScriptLibrary *library =
        room && room->getServer() ? room->getServer()->getCardScriptLibrary() : nullptr;
    for (EffectStatic &entry : rules->effectStatics) {
        serverrules::recordObjects(this, entry); // S5-1: at the end of the command that made it
        if (entry.delayed && library) {
            serverrules::refreshSourceLki(this, *library, entry); // DELAYED-LKI
        }
    }
    for (int i = rules->effectStatics.size() - 1; i >= 0; --i) {
        if (rules->effectStatics[i].exileLink || rules->effectStatics[i].exiledWith) {
            // An empty exiledWith record is a known-empty one: the host exiled only tokens that ceased to exist
            // (CR 111.7). It stays while the host object exists so its leaves trigger resolves without a card to
            // return.
            if (rules->effectStatics[i].exiledWith && rules->effectStatics[i].remembered.isEmpty()) {
                if (rules->effectStatics[i].sourceRecorded && rules->effectStatics[i].sourceObject.isNull()) {
                    rules->effectStatics.removeAt(i);
                }
                continue;
            }
            // CHANGEZONE-DURATION: kept while the exiled card sits in exile, even once its host (or a token's object)
            // is gone; exilelinks::returnOrphaned acts on it.
            if (rules->effectStatics[i].remembered.isEmpty() ||
                !serverrules::rememberedObjectPresent(this, rules->effectStatics[i].remembered.first())) {
                rules->effectStatics.removeAt(i);
            }
            continue;
        }
        if (rules->effectStatics[i].hauntLink) {
            // KW-HAUNT: the link ends with the exiled card (here) or, after the haunted creature's death trigger has
            // been offered, with the haunted creature (offerTriggers sweeps it). A state-based death prunes before it
            // offers, so the dead host must not end it here; a controller's concession does not either (CR 800.4a).
            if (rules->effectStatics[i].remembered.isEmpty() ||
                !serverrules::rememberedObjectPresent(this, rules->effectStatics[i].remembered.first())) {
                rules->effectStatics.removeAt(i);
            }
            continue;
        }
        auto *controller =
            qobject_cast<Server_Player *>(getPlayers().value(rules->effectStatics[i].controllerId, nullptr));
        const bool delayed = rules->effectStatics[i].delayed;
        const bool hasSource =
            serverrules::effectSourceCard(this, rules->effectStatics[i]) ||
            (rules->effectStatics[i].detachedSource && !rules->effectStatics[i].sourceName.isEmpty());
        if (!controller || controller->getConceded() || !hasSource) {
            releaseHeld(rules->effectStatics[i], i);
            rules->effectStatics.removeAt(i);
            continue;
        }
        if (delayed && rules->effectStatics[i].fired && !delayedOfferPending(rules->effectStatics[i].id)) {
            rules->effectStatics.removeAt(i); // fired, and its offer has resolved or been moved away
            continue;
        }
        // FX-S4: a remembered card that has left its zone ends the effect (ExileOnMoved) or is dropped (ForgetOnMoved).
        EffectStatic &entry = rules->effectStatics[i];
        bool ended = false;
        bool watchedLeft = false;
        bool endsWhenEmpty = false;             // UntilTargetedUntaps: the effect ends with its last remembered card
        std::optional<EffectStatic> beforeDrop; // what an undo gets when the effect ends here
        QList<DroppedObject> dropped;           // what an undo gets when it goes on
        const auto drop = [&](int r) {
            if (!beforeDrop) {
                beforeDrop = entry;
            }
            dropped.append(DroppedObject{entry.id, r, entry.remembered[r]});
            entry.remembered.removeAt(r);
        };
        for (int r = entry.remembered.size() - 1; r >= 0; --r) {
            if (serverrules::rememberedObjectPresent(this, entry.remembered[r])) {
                // ForgetOnPhasedIn$: the effect held it phased out; phased in again, it is forgotten.
                if (entry.forgetOnPhasedIn) {
                    const Server_Card *held = serverrules::rememberedCard(this, entry.remembered[r]);
                    if (held && !held->getPhasedOut()) {
                        watchedLeft = true;
                        drop(r);
                        continue;
                    }
                }
                // UntilTargetedUntaps: the effect lasts while the card stays tapped; untapped, it is forgotten.
                if (entry.forgetUntapped) {
                    const Server_Card *held = serverrules::rememberedCard(this, entry.remembered[r]);
                    if (held && !held->getTapped()) {
                        endsWhenEmpty = true;
                        drop(r);
                        continue;
                    }
                }
                // ForgetCounter$: still there, but it no longer has the counter the effect depends on.
                if (!entry.forgetCounter.isEmpty()) {
                    const Server_Card *held = serverrules::rememberedCard(this, entry.remembered[r]);
                    const int id = held ? held->counterIdForType(entry.forgetCounter) : -1;
                    if (held && id >= 0 && held->getCounter(id) <= 0) {
                        drop(r);
                    }
                }
                continue;
            }
            if (entry.forgetOnMoved && serverrules::rememberedObjectCast(this, entry.remembered[r])) {
                continue; // cast from the remembered zone: kept while the spell is on the stack (it pays then)
            }
            if (entry.exileOnMoved) {
                // Only the card that left is dropped; the effect ends once none is left (Lockjaw and a Bear: the
                // Bear stays unblockable when Lockjaw dies).
                watchedLeft = true;
                drop(r);
                continue;
            }
            if (entry.forgetOnMoved) {
                // UntilTargetedUntaps: a card that left can no longer untap, so the effect ends with its last one.
                endsWhenEmpty = endsWhenEmpty || entry.forgetUntapped;
                drop(r);
            }
        }
        watchedLeft = watchedLeft || (endsWhenEmpty && entry.forgetUntapped);
        const int last =
            beforeDrop && undoentries::commandMadeResolve(this) ? lastRecordIndex(rules->resolveHistory) : -1;
        if (!(watchedLeft && entry.remembered.isEmpty())) {
            if (last >= 0) {
                rules->resolveHistory[last].droppedObjects.append(dropped);
            } else if (beforeDrop && sbaRecord) {
                sbaRecord->droppedObjects.append(dropped);
            }
        }
        if (watchedLeft && entry.remembered.isEmpty()) {
            if (last >= 0) {
                rules->resolveHistory[last].endedEffects.push_back(
                    {std::make_shared<const EffectStatic>(*beforeDrop), effectsNextMoment()});
            }
            rules->effectStatics.removeAt(i);
            ended = true;
            continue;
        }
        // `ExileOnMoved$` with nothing remembered watches the card its lines read as `EffectSource`: the effect ends
        // when that card leaves the named zone (a card that left and came back is a new object).
        if (entry.exileOnMovedSource) {
            const Server_Card *watched = serverrules::effectSourceCard(this, entry);
            const Server_CardZone *zone = watched ? watched->getZone() : nullptr;
            if (!zone || !entry.exileOnMovedSourceZones.contains(zone->getName()) ||
                (entry.watchedSourceZoneChanges >= 0 && watched->getZoneChanges() != entry.watchedSourceZoneChanges)) {
                rules->effectStatics.removeAt(i);
                continue;
            }
        }
        // CE6: an imprinted card that left ends the effect as well (a returned card is a new object: its zone-change
        // count no longer matches).
        if (!ended && entry.exileOnImprintedMoved &&
            std::any_of(entry.imprinted.cbegin(), entry.imprinted.cend(), [&](const RememberedObject &object) {
                return !serverrules::rememberedObjectPresent(this, object);
            })) {
            rules->effectStatics.removeAt(i);
        }
    }
    // T8-834: the command-zone card of an ended lasting Effect that carried abilities goes away with it (a token: it
    // just ceases to exist).
    for (int i = rules->abilityEmblems.size() - 1; i >= 0; --i) {
        const QPair<int, int> shown = rules->abilityEmblems.at(i);
        const bool live =
            std::any_of(rules->effectStatics.cbegin(), rules->effectStatics.cend(), [&](const EffectStatic &e) {
                return e.emblemCardId == shown.second && e.controllerId == shown.first;
            });
        if (live) {
            continue;
        }
        rules->abilityEmblems.removeAt(i);
        auto *owner = qobject_cast<Server_Player *>(getPlayers().value(shown.first, nullptr));
        Server_CardZone *command = owner ? owner->getZones().value(ZoneNames::COMMAND) : nullptr;
        Server_CardZone *grave = owner ? owner->getZones().value(ZoneNames::GRAVE) : nullptr;
        if (command && grave && command->getCard(shown.second)) {
            CardToMove move;
            move.set_card_id(shown.second);
            mutators::moveCard(owner, ges, command, {&move}, grave, 0, 0);
        }
    }
}

void Server_Game::eotDeltaOf(int playerId, int cardId, int &power, int &toughness) const
{
    power = 0;
    toughness = 0;
    for (const EndOfTurnBuff &buff : getEotBuffs()) {
        if (buff.targetPlayerId == playerId && buff.targetCardId == cardId) {
            power += buff.addPower;
            toughness += buff.addToughness;
        }
    }
}

QStringList Server_Game::eotKeywordsOf(int playerId, int cardId) const
{
    QStringList keywords;
    for (const EndOfTurnBuff &buff : getEotBuffs()) {
        if (buff.targetPlayerId == playerId && buff.targetCardId == cardId) {
            for (const QString &keyword : buff.addKeywords) {
                if (!keywords.contains(keyword)) {
                    keywords.append(keyword);
                }
            }
            if (activePlayer == playerId) {
                for (const QString &keyword : buff.controllerTurnKeywords) {
                    if (!keywords.contains(keyword)) {
                        keywords.append(keyword);
                    }
                }
            }
        }
    }
    return keywords;
}

int Server_Game::eotPtSwitchesOf(int playerId, int cardId) const
{
    int count = 0;
    for (const EndOfTurnBuff &buff : getEotBuffs()) {
        if (buff.targetPlayerId == playerId && buff.targetCardId == cardId &&
            buff.addKeywords.contains(QString::fromLatin1(rules::kPumpSwitchPT))) {
            ++count;
        }
    }
    return count;
}

bool Server_Game::eotSetPtOf(int playerId, int cardId, int &power, int &toughness, bool *bothSides) const
{
    bool found = false;
    bool sawPower = false;
    bool sawToughness = false;
    quint64 powerTs = 0;
    quint64 toughnessTs = 0;
    for (const EndOfTurnBuff &buff : getEotBuffs()) {
        if (buff.setsPT && buff.targetPlayerId == playerId && buff.targetCardId == cardId) {
            // A6: a live count has no stored number; recomputePtStatics reads it off the board.
            if (buff.setsPower && !buff.livePower &&
                (!sawPower || (buff.timestamp == 0 ? powerTs == 0 : buff.timestamp >= powerTs))) {
                power = buff.setPower;
                sawPower = true;
                powerTs = buff.timestamp;
            }
            if (buff.setsToughness && !buff.liveToughness &&
                (!sawToughness || (buff.timestamp == 0 ? toughnessTs == 0 : buff.timestamp >= toughnessTs))) {
                toughness = buff.setToughness;
                sawToughness = true;
                toughnessTs = buff.timestamp;
            }
            found = true;
        }
    }
    if (bothSides) {
        *bothSides = sawPower && sawToughness;
    }
    return found;
}

QStringList Server_Game::eotTypesOf(int playerId, int cardId) const
{
    QStringList types;
    for (const EndOfTurnBuff &buff : getEotBuffs()) {
        if (buff.targetPlayerId == playerId && buff.targetCardId == cardId) {
            for (const QString &type : buff.addTypes) {
                if (!types.contains(type)) {
                    types.append(type);
                }
            }
        }
    }
    return types;
}

QString Server_Game::eotSummaryOf(int playerId, int cardId) const
{
    int power = 0;
    int toughness = 0;
    eotDeltaOf(playerId, cardId, power, toughness);
    QStringList parts;
    if (power != 0 || toughness != 0) {
        parts.append(QStringLiteral("%1%2/%3%4")
                         .arg(power >= 0 ? QStringLiteral("+") : QString())
                         .arg(power)
                         .arg(toughness >= 0 ? QStringLiteral("+") : QString())
                         .arg(toughness));
    }
    int setPower = 0;
    int setToughness = 0;
    if (eotSetPtOf(playerId, cardId, setPower, setToughness)) {
        bool setsPower = false;
        bool setsToughness = false;
        for (const EndOfTurnBuff &buff : getEotBuffs()) {
            if (buff.setsPT && buff.targetPlayerId == playerId && buff.targetCardId == cardId) {
                setsPower = setsPower || (buff.setsPower && !buff.livePower);
                setsToughness = setsToughness || (buff.setsToughness && !buff.liveToughness);
            }
        }
        if (setsPower && setsToughness) {
            parts.append(QStringLiteral("becomes %1/%2").arg(setPower).arg(setToughness));
        } else if (setsPower) {
            parts.append(QStringLiteral("power becomes %1").arg(setPower));
        } else if (setsToughness) {
            parts.append(QStringLiteral("toughness becomes %1").arg(setToughness));
        }
    }
    const QStringList types = eotTypesOf(playerId, cardId);
    bool removesCardTypes = false;
    bool removesSubTypes = false;
    QStringList removedTypes;
    for (const EndOfTurnBuff &buff : getEotBuffs()) {
        if (buff.targetPlayerId == playerId && buff.targetCardId == cardId) {
            removesCardTypes = removesCardTypes || buff.removeCardTypes;
            removesSubTypes =
                removesSubTypes || buff.removeSubTypes || buff.removeCreatureTypes || buff.removeLandTypes;
            for (const QString &type : buff.removeTypes) {
                if (!removedTypes.contains(type)) {
                    removedTypes.append(type);
                }
            }
        }
    }
    if (eotAllCreatureTypesOf(playerId, cardId)) {
        parts.append(QStringLiteral("is every creature type"));
    }
    if (removesCardTypes) {
        parts.append(QStringLiteral("loses its card types"));
    } else if (removesSubTypes) {
        parts.append(QStringLiteral("loses its subtypes"));
    }
    if (!removedTypes.isEmpty()) {
        parts.append(QStringLiteral("loses ") + removedTypes.join(QLatin1Char(' ')));
    }
    if (!types.isEmpty()) {
        parts.append((removesCardTypes ? QStringLiteral("becomes ") : QStringLiteral("is also ")) +
                     types.join(QLatin1Char(' ')));
    }
    for (const EndOfTurnBuff &buff : getEotBuffs()) {
        if (buff.changesColors && buff.targetPlayerId == playerId && buff.targetCardId == cardId) {
            const QString names =
                buff.colors.isEmpty() ? QStringLiteral("colorless") : buff.colors.join(QLatin1Char(' '));
            parts.append((buff.overwriteColors ? QStringLiteral("becomes ") : QStringLiteral("is also ")) + names);
        }
    }
    parts.append(eotKeywordsOf(playerId, cardId));
    if (regenShieldsOf(playerId, cardId) > 0) {
        parts.append(QStringLiteral("regeneration shield"));
    }
    if (const int shield = preventShieldOf(playerId, cardId); shield > 0) {
        parts.append(shield >= EndOfTurnBuff::kPreventAll ? QStringLiteral("prevents all damage")
                                                          : QStringLiteral("prevents the next %1 damage").arg(shield));
    }
    if (!combatDamageStep) {
        // A combat-only shield is not counted by preventShieldOf outside the combat damage step; show it anyway.
        qint64 combatOnly = 0;
        for (const EndOfTurnBuff &buff : getEotBuffs()) {
            if (buff.preventAmount > 0 && buff.preventCombatOnly && !buff.preventAnyVictim &&
                buff.targetPlayerId == playerId && buff.targetCardId == cardId) {
                combatOnly += buff.preventAmount;
            }
        }
        if (combatOnly > 0) {
            parts.append(combatOnly >= EndOfTurnBuff::kPreventAll
                             ? QStringLiteral("prevents all combat damage")
                             : QStringLiteral("prevents the next %1 combat damage").arg(combatOnly));
        }
    }
    return parts.join(QStringLiteral(", "));
}

bool Server_Game::eotApplyTypes(int playerId, int cardId, QStringList &types) const
{
    bool changed = false;
    for (const EndOfTurnBuff &buff : getEotBuffs()) {
        if (buff.targetPlayerId != playerId || buff.targetCardId != cardId) {
            continue;
        }
        if (!buff.removeCardTypes && !buff.removeSubTypes && !buff.removeCreatureTypes && !buff.removeLandTypes &&
            buff.removeTypes.isEmpty() && buff.addTypes.isEmpty()) {
            continue;
        }
        rules::applyTypeChange(types, buff.removeCardTypes, buff.removeSubTypes, buff.removeCreatureTypes,
                               buff.addTypes, buff.removeLandTypes, buff.removeTypes);
        changed = true;
    }
    return changed;
}

bool Server_Game::eotAllCreatureTypesOf(int playerId, int cardId) const
{
    // Timestamp order (CR 613.7): a later Animate that removes the creature types (or every subtype or card type)
    // undoes an earlier "is every creature type"; within one buff the removals come first.
    bool all = false;
    for (const EndOfTurnBuff &buff : getEotBuffs()) {
        if (buff.targetPlayerId != playerId || buff.targetCardId != cardId) {
            continue;
        }
        if (buff.removeCreatureTypes || buff.removeSubTypes || buff.removeCardTypes) {
            all = false;
        }
        if (buff.allCreatureTypes) {
            all = true;
        }
    }
    return all;
}

bool Server_Game::eotApplyColors(int playerId, int cardId, QStringList &colors, bool *overwrote) const
{
    bool changed = false;
    for (const EndOfTurnBuff &buff : getEotBuffs()) {
        if (!buff.changesColors || buff.targetPlayerId != playerId || buff.targetCardId != cardId) {
            continue;
        }
        if (buff.overwriteColors) {
            colors = buff.colors;
            if (overwrote) {
                *overwrote = true;
            }
        } else {
            for (const QString &color : buff.colors) {
                if (!colors.contains(color)) {
                    colors.append(color);
                }
            }
        }
        changed = true;
    }
    return changed;
}

bool Server_Game::preventShieldFrom(const EndOfTurnBuff &buff, const Server_Card *source)
{
    if (!buff.preventsOnlyFromSource()) {
        return true;
    }
    const Server_CardZone *zone = source ? source->getZone() : nullptr;
    return source && zone && source->getId() == buff.preventSourceCardId &&
           zone->getPlayer()->getPlayerId() == buff.preventSourcePlayerId &&
           source->getZoneChanges() == buff.preventSourceZoneChanges;
}

int Server_Game::preventShieldOf(int playerId, int cardId, const Server_Card *source, bool reflectOnly) const
{
    qint64 total = 0;
    for (const EndOfTurnBuff &buff : getEotBuffs()) {
        if (buff.preventAmount > 0 && (!reflectOnly || buff.preventReflect) &&
            (combatDamageStep || !buff.preventCombatOnly) &&
            (buff.preventAnyVictim || (buff.targetPlayerId == playerId && buff.targetCardId == cardId)) &&
            (source ? preventShieldFrom(buff, source) : !(buff.preventAnyVictim && buff.preventsOnlyFromSource()))) {
            total += buff.preventAmount;
        }
    }
    return int(qMin<qint64>(total, EndOfTurnBuff::kPreventAll));
}

int Server_Game::regenShieldsOf(int playerId, int cardId) const
{
    int count = 0;
    for (const EndOfTurnBuff &buff : getEotBuffs()) {
        if (buff.regenShield && buff.targetPlayerId == playerId && buff.targetCardId == cardId) {
            ++count;
        }
    }
    return count;
}

void Server_Game::recomputeStatics(GameEventStorage &ges)
{
    if (!automateCardEffects || !gameStarted) {
        return;
    }
    rebindEndOfTurnBuffs();
    followBuffTargets(rules->eotBuffs);
    serverrules::DurationMoment sourceCheck;
    sourceCheck.kind = serverrules::DurationMoment::SourceCheck;
    sweepDurations(sourceCheck, ges); // T8-506: before the layers are computed
    // Drop buffs whose card is no longer on a live player's battlefield (concede, leave).
    const int eotBefore1 = rules->eotBuffs.size();
    for (int i = rules->eotBuffs.size() - 1; i >= 0; --i) {
        if (rules->eotBuffs[i].keptOnZoneChanges >= 0) {
            // KEPT-IN-EXILE (t8-507): a buff on a card kept outside the battlefield (exile, or a spell on the stack)
            // stays while it is the same object there, and ends as it next changes zones (CR 400.7). A spell that
            // goes to the battlefield takes its buffs with it in the move itself (settleStackBuffs).
            const EndOfTurnBuff &buff = rules->eotBuffs[i];
            const auto *kept = qobject_cast<const Server_Card *>(buff.targetCard.data());
            if (!kept || !kept->getZone() || kept->getZoneChanges() != buff.keptOnZoneChanges) {
                rules->eotBuffs.removeAt(i);
            }
            continue;
        }
        if (rules->eotBuffs[i].targetCardId == EndOfTurnBuff::kOffBattlefield) {
            if (!rules->eotBuffs[i].duration.card) {
                rules->eotBuffs.removeAt(i); // on no battlefield (a token that left)
            }
            continue;
        }
        auto *player = qobject_cast<Server_Player *>(getPlayers().value(rules->eotBuffs[i].targetPlayerId, nullptr));
        Server_CardZone *table =
            player && !player->getConceded() ? player->getZones().value(ZoneNames::TABLE) : nullptr;
        // A buff on a player (card id -1, a damage prevention shield) lives while the player does.
        if (!player || player->getConceded() ||
            (rules->eotBuffs[i].targetCardId != -1 && (!table || !table->getCard(rules->eotBuffs[i].targetCardId)))) {
            rules->eotBuffs.removeAt(i);
        }
    }
    if (rules->eotBuffs.size() != eotBefore1) {
        serverrules::invalidateActiveEvalCache(this);
    }
    // Layer 2 (control) runs BEFORE EndOfTurnBuff whileSource checks, EffectStatic pruning, Ascend, Layer 6/7 P/T,
    // and Haste so YouCtrl/OpponentCtrl queries see updated controllers in the same recompute pass.
    if (const rules::CardScriptLibrary *library = room->getServer()->getCardScriptLibrary()) {
        syncControlStatics(this, *library, ges);
    } else {
        evaluateLayer2(ges);
    }
    // PUMP-DURATIONS: buffs that last only while their source stays (tapped, under the same controller).
    const int eotBefore2 = rules->eotBuffs.size();
    for (int i = rules->eotBuffs.size() - 1; i >= 0; --i) {
        if (rules->eotBuffs[i].duration.tiedToSource() && !buffSourceHolds(rules->eotBuffs[i])) {
            rules->eotBuffs.removeAt(i);
        }
    }
    if (rules->eotBuffs.size() != eotBefore2) {
        serverrules::invalidateActiveEvalCache(this);
    }
    const int fxBefore = rules->effectStatics.size();
    pruneEffectStatics(ges);
    if (rules->effectStatics.size() != fxBefore) {
        serverrules::invalidateActiveEvalCache(this);
    }
    if (const rules::CardScriptLibrary *library = room->getServer()->getCardScriptLibrary()) {
        serverrules::BoardEvalScope evalScope(this, *library);
        serverrules::checkPermanentAscend(this, *library, ges);
        recomputePtStatics(this, *library, ges, &rules->sbaState.ptUncertain, true);
        syncCardEffects(this, *library, &ges);
        syncHasteStatics(this, *library, ges);
        exileby::sync(this, ges);
        // #1225: tell clients when the lasting effects in force (emblems, until-end-of-turn effects) change.
        const bool anyEffect =
            !rules->effectStatics.isEmpty() || !rules->endStepDuties.isEmpty() || !getEotBuffs().isEmpty();
        const QStringList lines = anyEffect ? serverrules::effectDescriptions(this, *library) : QStringList();
        if (lines != rules->sentEffectLines) {
            rules->sentEffectLines = lines;
            Event_EffectsChanged event;
            for (const QString &line : lines) {
                event.add_effects(line.toStdString());
            }
            ges.enqueueGameEvent(event, -1);
        }
    }
}

bool Server_Game::buffSourceHolds(const EndOfTurnBuff &buff) const
{
    for (Server_AbstractParticipant *participant : getPlayers().values()) {
        auto *player = qobject_cast<Server_Player *>(participant);
        Server_CardZone *table =
            player && !player->getConceded() ? player->getZones().value(ZoneNames::TABLE) : nullptr;
        for (const Server_Card *source : table ? table->getCards() : QList<Server_Card *>()) {
            if (source->getSerial() == buff.duration.sourceKey) {
                return source->getZoneChanges() == buff.duration.sourceZoneChanges &&
                       (buff.duration.sourceController < 0 ||
                        player->getPlayerId() == buff.duration.sourceController) &&
                       (!buff.duration.sourceTapped || source->getTapped());
            }
        }
    }
    return false;
}

void EndStepDuty::setCard(const Server_Card *card)
{
    object = const_cast<Server_Card *>(card);
    cardSerial = card ? card->getSerial() : 0;
    zoneChanges = card ? card->getZoneChanges() : 0;
}

EndStepDuty::What EndStepDuty::what() const
{
    using EndStep = rules::TokenEffect::EndStep;
    switch (static_cast<EndStep>(action)) {
        case EndStep::Exile:
        case EndStep::ExileCombat:
        case EndStep::YourExile:
        case EndStep::YourExileUpkeep:
            return What::Exile;
        case EndStep::Destroy:
            return What::Destroy;
        case EndStep::ReturnToHand:
            return What::ReturnToHand;
        case EndStep::RemoveP1P1Counters:
        case EndStep::RemoveM1M1Counters:
            return What::RemoveCounters;
        default:
            return What::Sacrifice;
    }
}

EndStepDuty::When EndStepDuty::when() const
{
    using EndStep = rules::TokenEffect::EndStep;
    switch (static_cast<EndStep>(action)) {
        case EndStep::ExileCombat:
        case EndStep::SacrificeCombat:
            return When::EndOfCombat;
        case EndStep::YourSacrifice:
        case EndStep::YourExile:
            return When::YourEndStep;
        case EndStep::YourSacrificeUpkeep:
        case EndStep::YourExileUpkeep:
            return When::YourUpkeep;
        case EndStep::SacrificeUpkeep:
            return When::Upkeep;
        case EndStep::SacrificeCleanup:
            return When::Cleanup;
        default:
            return When::EndStep;
    }
}

void Server_Game::addEndStepDuty(EndStepDuty duty)
{
    duty.madeInEndStep = duty.madeInEndStep || activePhase >= END_PHASE;
    if (duty.creatorId < 0) {
        duty.creatorId = duty.playerId;
    }
    if (const auto *card = qobject_cast<const Server_Card *>(duty.object.data())) {
        duty.zoneChanges = card->getZoneChanges(); // as it is now, the duty made
    }
    rules->endStepDuties.append(duty);
}

void Server_Game::reinstateEndStepDuty(const EndStepDuty &duty)
{
    EndStepDuty entry = duty;
    if (const auto *card = qobject_cast<const Server_Card *>(entry.object.data()); entry.cardSerial == 0 && card) {
        entry.cardSerial = card->getSerial();
    }
    rules->endStepDuties.append(entry);
}

void Server_Game::removeEndStepDuty(int playerId, int cardId, const QString &source)
{
    for (int i = rules->endStepDuties.size() - 1; i >= 0; --i) {
        const EndStepDuty &duty = rules->endStepDuties[i];
        if (duty.playerId == playerId && duty.cardId == cardId && (source.isEmpty() || duty.source == source)) {
            rules->endStepDuties.removeAt(i);
        }
    }
}

namespace
{
/// Whether @p duty comes due at @p moment of @p playerId's turn.
bool isDueAt(const EndStepDuty &duty, DutyMoment moment, int playerId)
{
    const bool endStep = !duty.madeInEndStep && (moment == DutyMoment::EndStep || moment == DutyMoment::TurnEnded);
    switch (duty.when()) {
        case EndStepDuty::When::EndStep:
            return endStep;
        case EndStepDuty::When::YourEndStep:
            return endStep && duty.creatorId == playerId;
        case EndStepDuty::When::EndOfCombat:
            return moment == DutyMoment::EndOfCombat; // CR 511: not held back by an end step it was made in
        case EndStepDuty::When::YourUpkeep:
            return moment == DutyMoment::Upkeep && duty.creatorId == playerId;
        case EndStepDuty::When::Upkeep:
            return moment == DutyMoment::Upkeep; // the next upkeep, whoever's it is
        case EndStepDuty::When::Cleanup:
            return moment == DutyMoment::TurnEnded; // the turn's end carries the cleanup step
    }
    return false;
}
} // namespace

int Server_Game::dutyMomentPlayer(DutyMoment moment) const
{
    // The turn-ended hooks run after activePlayer already names the next turn's player.
    return moment == DutyMoment::TurnEnded ? rules->turnChange.outgoingPlayer : activePlayer;
}

int Server_Game::nextMomentId() const
{
    return rules->nextMomentId;
}

int Server_Game::lastMomentId() const
{
    return rules->passedMoments.isEmpty() ? -1 : rules->passedMoments.last().id;
}

void Server_Game::noteMoment(PassedMoment moment)
{
    moment.id = rules->nextMomentId++;
    rules->passedMoments.append(moment);
}

int Server_Game::effectsNextMoment() const
{
    return rules->effectsNextMoment;
}

int Server_Game::controlNextMoment() const
{
    return rules->controlNextMoment;
}

void Server_Game::takeDutyMomentBack(int id)
{
    bool endStep = false;
    for (PassedMoment &moment : rules->passedMoments) {
        if (moment.id == id) {
            moment.takenBack = true;
            endStep = moment.kind == int(DutyMoment::EndStep);
        } else if (endStep && moment.isDuty && moment.kind == int(DutyMoment::EndStep)) {
            return;
        } else if (endStep && moment.isDuty && moment.kind == int(DutyMoment::TurnEnded)) {
            moment.takenBack = true;
            return;
        }
    }
}

void Server_Game::takeMomentsBack(int from, int to)
{
    for (PassedMoment &moment : rules->passedMoments) {
        moment.takenBack |= moment.id >= from && moment.id < to;
    }
}

QList<EndStepDuty> Server_Game::takeDueEndStepDuties(DutyMoment moment)
{
    QList<EndStepDuty> due;
    const int turnOf = dutyMomentPlayer(moment);
    const auto present = [this](int playerId) {
        const auto *player = qobject_cast<const Server_Player *>(getPlayers().value(playerId, nullptr));
        return player && !player->getConceded();
    };
    for (int i = 0; i < rules->endStepDuties.size();) {
        const EndStepDuty &duty = rules->endStepDuties[i];
        if (!present(duty.creatorId)) {
            rules->endStepDuties.removeAt(i); // CR 800.4a: the delayed trigger of a player who left is gone
            continue;
        }
        if (isDueAt(duty, moment, turnOf)) {
            due.append(rules->endStepDuties.takeAt(i));
        } else {
            ++i;
        }
    }
    return due;
}

Server_Card *
Server_Game::endStepDutyCard(const EndStepDuty &duty, Server_Player **controller, bool includePhasedOut) const
{
    if (duty.cardSerial == 0 && duty.object.isNull()) {
        return nullptr;
    }
    for (Server_AbstractParticipant *participant : getParticipants().values()) {
        auto *player = qobject_cast<Server_Player *>(participant);
        if (!player || player->getConceded()) {
            continue;
        }
        // PHASING: a phased-out permanent is treated as though it doesn't exist (CR 702.26b), so an end-step duty on
        // it finds nothing and is skipped rather than sacrificing it. Undo restoring an unearth duty asks for the raw
        // table so the duty returns and is then spent by the gated lookup at its due moment.
        const QList<Server_Card *> cards =
            includePhasedOut ? serverrules::tableCardsOf(player) : serverrules::permanentsOf(player);
        for (Server_Card *candidate : cards) {
            const bool same = duty.cardSerial != 0 ? candidate->getSerial() == duty.cardSerial
                                                   : static_cast<const QObject *>(candidate) == duty.object.data();
            if (same) {
                if (candidate->getZoneChanges() != duty.zoneChanges) {
                    return nullptr; // CR 400.7: it left and came back, a new object
                }
                if (controller) {
                    *controller = player;
                }
                return candidate;
            }
        }
    }
    return nullptr;
}

void Server_Game::requestRestart(const RestartRequest &request)
{
    rules->pendingRestart = request;
}

void Server_Game::cancelRestart()
{
    rules->pendingRestart.reset();
}

bool Server_Game::hasPendingRestart() const
{
    return rules->pendingRestart.has_value();
}

bool Server_Game::restartReady() const
{
    return rules->pendingRestart && gameStarted;
}

bool Server_Game::runPendingRestart(GameEventStorage &ges)
{
    if (!restartReady()) {
        return false;
    }
    // CR 727.1: the game ends here, with whatever is left on the stack. An open question goes with it, without what
    // closing it would do in the old game (asking the next one, moving a card).
    if (rules->pendingResolve) {
        Event_PromptClosed closed;
        closed.set_prompt_id(rules->pendingResolve->promptId);
        closed.set_reason(Event_PromptClosed::CANCELLED);
        ges.enqueueGameEvent(closed, rules->pendingResolve->casterId);
        rules->pendingResolve.reset();
    }
    rules->spliceOffers.clear();
    syncSpliceOffers(ges); // tells the casters that were sent one
    ges.flushToGame(this); // what the command queued belongs to the game that ends: send it before the new one starts
    // Take the request first: beginNewGame resets the rules state, and the request must run exactly once.
    const RestartRequest request = *rules->pendingRestart;
    rules->pendingRestart.reset();
    beginNewGame(&request); // clears the resolve history and takes a fresh keyframe
    return true;
}

void Server_Game::applyAdvisorySbas(GameEventStorage &ges, bool afterUndo)
{
    if (!automateCardEffects || !gameStarted) {
        if (gameStarted && !afterUndo) {
            enduringStoryTracked = false; // a check was skipped: a player without the latch is Unknown, not "no"
        }
        return;
    }
    if (const rules::CardScriptLibrary *library = room->getServer()->getCardScriptLibrary()) {
        if (!afterUndo) {
            // Storied: three or more artifacts, legendaries and/or Sagas a player controls give them an enduring
            // story for the rest of the game. An undo restores the latch with the rest of the scalars.
            for (Server_AbstractPlayer *player : getPlayers()) {
                const Server_CardZone *table = player->getZones().value(ZoneNames::TABLE);
                if (!table || player->getConceded() || enduringStory.contains(player->getPlayerId())) {
                    continue;
                }
                // #3911: one view of the board per player.
                const serverrules::BoardEvalScope evalScope(this, *library);
                int story = 0;
                bool unreadable = false;
                for (const Server_Card *card : table->getCards()) {
                    // CR 702.26b: a phased-out permanent is treated as though it doesn't exist.
                    if (!serverrules::exists(card) || card->getFaceDown()) {
                        continue;
                    }
                    const rules::CardFacts facts = serverrules::factsOf(*library, card, true);
                    if (!facts.typesKnown) {
                        unreadable = true; // the count may be short: "no" would be a guess
                        continue;
                    }
                    story += facts.types.contains(QLatin1String("Artifact")) ||
                                     facts.types.contains(QLatin1String("Legendary")) ||
                                     facts.types.contains(QLatin1String("Saga"))
                                 ? 1
                                 : 0;
                }
                if (story >= 3) {
                    enduringStory.insert(player->getPlayerId());
                } else if (unreadable) {
                    enduringStoryTracked = false;
                }
            }
        }
        runAdvisorySbas(this, *library, ges, afterUndo);
    }
    if (!afterUndo && restartReady()) {
        return; // the restart runs when the command ends (runPendingRestart): no trigger of this game is offered
    }
    if (afterUndo) {
        rules->stateTriggerResolvesSeen = rules->resolvesRecorded; // an undo never offers
    } else {
        offerStateTriggers(ges);
    }
}

namespace
{
/// Whether @p step moved the permanent @p cardId of @p playerId's battlefield; null when it didn't.
const ResolveSnapshotCard *leftIn(const ResolveUndoStep &step, int playerId, int cardId)
{
    if (step.kind == ResolveUndoStep::LeaveBattlefield) {
        for (const ResolveSnapshotCard &snap : step.leftBattlefield) {
            if (snap.playerId == playerId && snap.cardId == cardId) {
                return &snap;
            }
        }
    }
    return nullptr;
}

/// Whether @p a and @p b are the same effect on the same permanent, whatever happened to what else they name.
bool sameMade(const EndOfTurnBuff &a, const EndOfTurnBuff &b)
{
    return a.timestamp == b.timestamp && a.sameSubjectAs(b) && a.sourceName == b.sourceName &&
           a.addPower == b.addPower && a.addToughness == b.addToughness && a.addKeywords == b.addKeywords &&
           a.controllerTurnKeywords == b.controllerTurnKeywords;
}

/// Whether @p duration ended at one of the @p moments since number @p from.
bool lapsedSince(const serverrules::Duration &duration, const QList<PassedMoment> &moments, int from)
{
    using serverrules::DurationMoment;
    return std::any_of(moments.cbegin(), moments.cend(), [&](const PassedMoment &at) {
        return at.id >= from && !at.isDuty && !at.takenBack &&
               serverrules::expiredAt(duration, {static_cast<DurationMoment::Kind>(at.kind), at.playerId, at.turn});
    });
}

/// The same for a duty that came due. One made in an end step waits for the next: the turn's end clears that mark.
bool wasDueSince(EndStepDuty &duty, const QList<PassedMoment> &moments, int from)
{
    for (const PassedMoment &at : moments) {
        if (at.id < from || at.takenBack) {
            continue;
        }
        duty.madeInEndStep = duty.madeInEndStep && !at.again;
        if (at.isDuty && isDueAt(duty, static_cast<DutyMoment>(at.kind), at.playerId)) {
            return true;
        }
        if (!at.isDuty && at.kind == serverrules::DurationMoment::TurnEnd) {
            duty.madeInEndStep = false;
        }
    }
    return false;
}

/// Points @p object at the token undo made again when it names one @p step moved. Whether it did.
bool nameTokenAgain(Server_Game *game, const ResolveUndoStep &step, RememberedObject &object)
{
    if (step.kind != ResolveUndoStep::LeaveBattlefield || object.zone != QLatin1String(ZoneNames::TABLE)) {
        return false;
    }
    for (const ResolveSnapshotCard &snap : step.leftBattlefield) {
        if (!snap.wasToken || snap.tokenSerial == 0) {
            continue;
        }
        const bool same = object.serial != 0 ? object.serial == snap.tokenSerial
                                             : snap.tokenObject && snap.tokenObject.data() == object.card &&
                                                   snap.cardId == object.cardId;
        if (!same) {
            continue;
        }
        // It is back under a fresh Server_Card that took over the old object's serial (effectsupport::recreateToken).
        Server_Card *card = serverrules::findCardBySerial(game, snap.tokenSerial);
        if (!card) {
            Server_AbstractPlayer *player = game->getPlayers().value(snap.playerId, nullptr);
            Server_CardZone *table = player ? player->getZones().value(ZoneNames::TABLE) : nullptr;
            card = table ? table->getCard(snap.cardId) : nullptr;
        }
        if (card) {
            object = recordObject(card);
            return true;
        }
    }
    return false;
}

bool nameTokenAgain(Server_Game *game, const ResolveUndoStep &step, EffectStatic &effect)
{
    bool changed = false;
    for (QList<RememberedObject> *list : {&effect.remembered, &effect.imprinted}) {
        for (RememberedObject &object : *list) {
            changed = nameTokenAgain(game, step, object) || changed;
        }
    }
    return changed;
}
} // namespace

void Server_Game::nameTokensAgain(const ResolveUndoStep &step)
{
    if (std::none_of(step.leftBattlefield.cbegin(), step.leftBattlefield.cend(),
                     [](const ResolveSnapshotCard &snap) { return snap.wasToken && snap.tokenSerial != 0; })) {
        return;
    }
    for (EffectStatic &effect : rules->effectStatics) {
        nameTokenAgain(this, step, effect);
    }
    for (ResolveRecord &record : rules->resolveHistory) {
        for (auto &ended : record.endedEffects) {
            EffectStatic effect = *ended.effect;
            if (nameTokenAgain(this, step, effect)) {
                ended.effect = std::make_shared<const EffectStatic>(effect);
            }
        }
        for (DroppedObject &dropped : record.droppedObjects) {
            nameTokenAgain(this, step, dropped.object);
        }
        if (record.advance) {
            for (CombatAdvance::ExpiredStatic &expired : record.advance->statics) {
                nameTokenAgain(this, step, expired.entry);
            }
        }
    }
    serverrules::invalidateActiveEvalCache(this);
}

std::shared_ptr<EffectsBeforeDeaths> Server_Game::effectsBeforeDeaths()
{
    auto before = std::make_shared<EffectsBeforeDeaths>();
    before->buffs = getEotBuffs();
    before->effects = rules->effectStatics;
    before->effectsNextMoment = effectsNextMoment();
    return before;
}

std::shared_ptr<const LeftEffects> Server_Game::effectsLeavingWith(const Server_Card *card, int playerId) const
{
    LeftEffects left;
    left.nextMoment = nextMomentId();
    left.returnsBefore = int(returnedAs.size());
    const auto key = card->getSerial();
    const bool token = card->getDestroyOnZoneChange();
    for (const EndOfTurnBuff &buff : getEotBuffs()) {
        // A perpetual effect stays with its card, unless that is a token.
        if (buff.targetPlayerId == playerId && buff.targetCardId == card->getId() &&
            (token || buff.duration.kind != serverrules::Duration::Kind::Perpetual)) {
            left.buffs.append(buff);
        }
        if (buff.mustBlockAttackerPlayerId == playerId && buff.mustBlockAttackerCardId == card->getId()) {
            left.attacker.append(buff);
        }
        if (buff.duration.sourceKey == key && buff.duration.sourceZoneChanges == card->getZoneChanges()) {
            left.source.append(buff);
        }
    }
    for (const EndStepDuty &duty : rules->endStepDuties) {
        // The exile of an unearthed card is kept in departedUnearths, and finds the card again by itself.
        if (endStepDutyCard(duty) == card && (token || duty.source != QLatin1String(UNEARTH_DUTY))) {
            left.duties.append(duty);
        }
    }
    if (left.buffs.isEmpty() && left.attacker.isEmpty() && left.source.isEmpty() && left.duties.isEmpty()) {
        return nullptr;
    }
    return std::make_shared<const LeftEffects>(left);
}

void Server_Game::noteReturned(const ResolveSnapshotCard &snap, Server_Card *card)
{
    const auto key = card->getSerial();
    const auto keyBefore = snap.wasToken && snap.tokenSerial != 0 ? snap.tokenSerial : key;
    if (!snap.wasToken && snap.cardId == card->getId()) {
        return; // the same object under the same id
    }
    if (snap.wasToken && snap.tokenObject.data() == card && snap.cardId == card->getId()) {
        return; // the same object under the same id
    }
    // What this object was before is the new one now, too.
    for (ReturnedAs &each : returnedAs) {
        if (each.nowKey == keyBefore && each.nowCardId == snap.cardId) {
            each.now = card;
            each.nowKey = key;
            each.nowCardId = card->getId();
        }
    }
    returnedAs.append(
        ReturnedAs{snap.playerId, snap.cardId, keyBefore, card->getZoneChanges(), card, key, card->getId()});
}

void Server_Game::nameReturned(EndOfTurnBuff &buff, int returnsBefore) const
{
    const auto end = returnedAs.crend() - returnsBefore;
    const auto onTable = [](const ReturnedAs &each) -> Server_Card * {
        auto *card = qobject_cast<Server_Card *>(each.now.data());
        const Server_CardZone *zone = card ? card->getZone() : nullptr;
        return zone && zone->getPlayer() && zone->getName() == QLatin1String(ZoneNames::TABLE) ? card : nullptr;
    };
    for (auto it = returnedAs.crbegin(); buff.duration.sourceKey != 0 && it != end; ++it) {
        if (it->key == buff.duration.sourceKey && it->zoneChanges == buff.duration.sourceZoneChanges) {
            if (const Server_Card *card = onTable(*it)) {
                buff.duration.sourceKey = card->getSerial();
                buff.duration.sourceZoneChanges = card->getZoneChanges();
                break;
            }
        }
    }
    for (auto it = returnedAs.crbegin(); buff.mustBlockAttackerCardId >= 0 && it != end; ++it) {
        if (it->playerId == buff.mustBlockAttackerPlayerId && it->cardId == buff.mustBlockAttackerCardId) {
            if (const Server_Card *card = onTable(*it)) {
                if (buff.recordedAttackerCardId < 0) {
                    buff.recordedAttackerPlayerId = buff.mustBlockAttackerPlayerId;
                    buff.recordedAttackerCardId = buff.mustBlockAttackerCardId;
                }
                buff.mustBlockAttackerPlayerId = card->getZone()->getPlayer()->getPlayerId();
                buff.mustBlockAttackerCardId = card->getId();
                break;
            }
        }
    }
}

void Server_Game::restoreLeftEffects(const QList<QPair<const ResolveSnapshotCard *, Server_Card *>> &cards)
{
    if (cards.isEmpty()) {
        return;
    }
    const auto stillLasts = [this](const LeftEffects &left, const EndOfTurnBuff &buff) {
        return !::lapsedSince(buff.duration, rules->passedMoments, left.nextMoment);
    };
    followBuffTargets(rules->eotBuffs);
    for (const auto &[snap, card] : cards) {
        for (EndOfTurnBuff buff : snap->leftEffects->buffs) {
            if (!stillLasts(*snap->leftEffects, buff)) {
                continue;
            }
            if (card->getId() != snap->cardId) {
                // The step that made the effect still names the permanent by its old id.
                if (buff.recordedCardId < 0) {
                    buff.recordedPlayerId = snap->playerId;
                    buff.recordedCardId = snap->cardId;
                }
                buff.targetCardId = card->getId();
            }
            buff.targetPlayerId = card->getZone() ? card->getZone()->getPlayer()->getPlayerId() : snap->playerId;
            buff.targetCardId = card->getId();
            buff.targetSerial = card->getSerial();
            buff.targetCard.clear();
            buff.targetZoneChanges = -1;
            if (buff.duration.kind == serverrules::Duration::Kind::Perpetual) {
                buff.duration.card = card; // a token is a new object
            }
            nameReturned(buff, snap->leftEffects->returnsBefore);
            putEotBuffBack(buff);
        }
        for (EndStepDuty duty : snap->leftEffects->duties) {
            if (wasDueSince(duty, rules->passedMoments, snap->leftEffects->nextMoment)) {
                continue;
            }
            duty.playerId = snap->playerId;
            duty.cardId = card->getId();
            duty.setCard(card);
            reinstateEndStepDuty(duty);
        }
    }
    // Once all of them are back: what runs on another permanent names or needs one of these.
    for (const auto &[snap, card] : cards) {
        for (const EndOfTurnBuff &named : snap->leftEffects->attacker) {
            for (EndOfTurnBuff &buff : rules->eotBuffs) {
                if (!sameMade(buff, named) || (buff.mustBlockAttackerCardId != EndOfTurnBuff::kOffBattlefield &&
                                               buff.mustBlockAttackerCardId != snap->cardId)) {
                    continue;
                }
                if (card->getId() != snap->cardId && buff.recordedAttackerCardId < 0) {
                    buff.recordedAttackerPlayerId = snap->playerId;
                    buff.recordedAttackerCardId = snap->cardId;
                }
                buff.mustBlockAttackerPlayerId = snap->playerId;
                buff.mustBlockAttackerCardId = card->getId();
                buff.mustBlockAttackerCard.clear();
                buff.mustBlockAttackerZoneChanges = -1;
            }
        }
        for (EndOfTurnBuff tied : snap->leftEffects->source) {
            const auto running = std::find_if(rules->eotBuffs.begin(), rules->eotBuffs.end(),
                                              [&tied](const EndOfTurnBuff &buff) { return sameMade(buff, tied); });
            tied.duration.sourceKey = card->getSerial();
            tied.duration.sourceZoneChanges = card->getZoneChanges();
            if (running != rules->eotBuffs.end()) {
                running->duration = tied.duration;
                continue;
            }
            // It ended with its source. One on a permanent that isn't back yet comes with that permanent.
            const auto end = returnedAs.crend() - snap->leftEffects->returnsBefore;
            for (auto it = returnedAs.crbegin(); it != end; ++it) {
                const auto *target = qobject_cast<const Server_Card *>(it->now.data());
                if (it->playerId == tied.targetPlayerId && it->cardId == tied.targetCardId && target &&
                    target->getZone() && target->getZone()->getPlayer()) {
                    if (tied.recordedCardId < 0) {
                        tied.recordedPlayerId = tied.targetPlayerId;
                        tied.recordedCardId = tied.targetCardId;
                    }
                    tied.targetPlayerId = target->getZone()->getPlayer()->getPlayerId();
                    tied.targetCardId = target->getId();
                    break;
                }
            }
            // Its source is @c card already. A token returned in the same undo can have had the address card has now.
            const serverrules::Duration duration = tied.duration;
            nameReturned(tied, snap->leftEffects->returnsBefore);
            tied.duration = duration;
            Server_AbstractPlayer *holder = getPlayers().value(tied.targetPlayerId, nullptr);
            Server_CardZone *table = holder ? holder->getZones().value(ZoneNames::TABLE) : nullptr;
            if (stillLasts(*snap->leftEffects, tied) &&
                (tied.targetCardId == -1 || (table && table->getCard(tied.targetCardId)))) {
                putEotBuffBack(tied);
            }
        }
    }
    serverrules::invalidateActiveEvalCache(this);
}

Server_Game::EndedEffectNotes Server_Game::endedEffectNotes() const
{
    EndedEffectNotes notes;
    const int last = lastRecordIndex(rules->resolveHistory);
    if (last >= 0) {
        const ResolveRecord &record = rules->resolveHistory.at(last);
        notes.recordId = record.id;
        notes.endedEffects = int(record.endedEffects.size());
        notes.droppedObjects = int(record.droppedObjects.size());
    }
    return notes;
}

void Server_Game::moveEndedEffectNotes(const EndedEffectNotes &mark, ResolveRecord &record)
{
    const int index = mark.recordId >= 0 ? findResolveRecord(mark.recordId) : -1;
    if (index < 0) {
        return;
    }
    ResolveRecord &noted = rules->resolveHistory[index];
    const int firstEnded = qBound(0, mark.endedEffects, int(noted.endedEffects.size()));
    record.endedEffects.insert(record.endedEffects.end(), noted.endedEffects.begin() + firstEnded,
                               noted.endedEffects.end());
    const int firstDropped = qBound(0, mark.droppedObjects, int(noted.droppedObjects.size()));
    record.droppedObjects.append(noted.droppedObjects.mid(firstDropped));
    noted.endedEffects.resize(std::size_t(firstEnded));
    while (noted.droppedObjects.size() > firstDropped) {
        noted.droppedObjects.removeLast();
    }
}

bool Server_Game::endedEffectNoted(const ResolveRecord &record, int effectId) const
{
    const auto on = [effectId](const ResolveRecord &at) {
        return std::any_of(at.endedEffects.cbegin(), at.endedEffects.cend(),
                           [effectId](const auto &ended) { return ended.effect->id == effectId; });
    };
    if (on(record)) {
        return true;
    }
    const int index = record.id >= 0 ? findResolveRecord(record.id) : -1;
    for (int i = index + 1; index >= 0 && i < int(rules->resolveHistory.size()); ++i) {
        if (on(rules->resolveHistory.at(i))) {
            return true;
        }
    }
    return false;
}

int Server_Game::droppedObjectCount(const ResolveRecord &record, int effectId) const
{
    const auto on = [effectId](const ResolveRecord &at) {
        return int(std::count_if(at.droppedObjects.cbegin(), at.droppedObjects.cend(),
                                 [effectId](const DroppedObject &dropped) { return dropped.effectId == effectId; }));
    };
    int count = on(record);
    const int index = record.id >= 0 ? findResolveRecord(record.id) : -1;
    for (int i = index + 1; index >= 0 && i < int(rules->resolveHistory.size()); ++i) {
        count += on(rules->resolveHistory.at(i));
    }
    return count;
}

void Server_Game::keepEndedEffects(ResolveRecord &record, const EffectsBeforeDeaths &before)
{
    for (const EffectStatic &effect : before.effects) {
        const bool running = std::any_of(rules->effectStatics.cbegin(), rules->effectStatics.cend(),
                                         [&effect](const EffectStatic &now) { return now.id == effect.id; });
        const bool kept = endedEffectNoted(record, effect.id);
        // Without its source an effect can't run. A token's is gone for good, so that one is left to the check below.
        const bool hasSource =
            !effect.sourceCard || effect.detachedSource || serverrules::findEffectSource(this, effect);
        if (!running && !kept && hasSource) {
            record.endedEffects.push_back({std::make_shared<const EffectStatic>(effect), before.effectsNextMoment});
        }
    }
}

void Server_Game::watchEffectsOfDeal(const std::shared_ptr<EffectsBeforeDeaths> &before)
{
    before->recordId = lastResolveRecord().id;
    effectsBeforeDeal = before;
}

void Server_Game::settleEffectsOfDeal()
{
    const auto before = std::exchange(effectsBeforeDeal, {});
    const int index = before ? findResolveRecord(before->recordId) : -1;
    if (index < 0) {
        return;
    }
    ResolveRecord &record = rules->resolveHistory[index];
    keepEndedEffects(record, *before);
    if (record.undoBlockedBy.isEmpty()) {
        record.undoBlockedBy = endedForGoodWith(record, {}, before->effects);
    }
}

void Server_Game::applySbasAfterStepChange(GameEventStorage &ges)
{
    if (!automateCardEffects || !gameStarted || rules->pendingResolve) {
        return; // no state-based action in the middle of a resolve (CR 704.4)
    }
    const auto offersOnStacks = [this]() {
        QList<QPair<int, int>> offers;
        for (Server_AbstractPlayer *player : getPlayers()) {
            const Server_CardZone *stack = player->getZones().value(ZoneNames::STACK);
            for (const Server_Card *card : stack ? stack->getCards() : QList<Server_Card *>()) {
                if (card->isOfferedTrigger()) {
                    offers.append({player->getPlayerId(), card->getId()});
                }
            }
        }
        return offers;
    };
    const QList<QPair<int, int>> offersBefore = offersOnStacks();
    const int resolvesBefore = rules->resolvesRecorded;
    const std::shared_ptr<const rules::TurnHistory> historyBefore = getTurnHistory();
    recomputeStatics(ges);
    applyAdvisorySbas(ges);
    if (rules->resolvesRecorded != resolvesBefore) {
        ResolveRecord &record = rules->resolveHistory.last();
        // Undoing only the deaths keeps what the command itself did this turn, such as the combat damage.
        record.turnHistoryBefore = historyBefore;
        // The triggers these deaths offered are withdrawn when the deaths are undone.
        QList<QPair<int, int>> offered = offersOnStacks();
        offered.removeIf([&](const QPair<int, int> &offer) {
            return offersBefore.contains(offer) || lastResolveRecord().offeredTokens.contains(offer);
        });
        addOffersToLastResolve(offered);
    }
    effectsupport::refreshOfferNames(this, ges);
    serverrules::flushPlayState(this, ges);

    const int size = int(rules->resolveHistory.size());
    if (rules->resolvesRecorded == resolvesBefore + 1 && size >= 2) {
        ResolveRecord deaths = rules->resolveHistory.at(size - 1);
        const ResolveRecord &before = rules->resolveHistory.at(size - 2);
        if (combatadvance::canJoin(before, deaths)) {
            const std::shared_ptr<CombatAdvance> advance = before.advance;
            // One undo now takes back the end of combat too, so an effect that ended with it on a creature that died
            // right after comes back with that creature.
            for (ResolveUndoStep &step : deaths.steps) {
                for (ResolveSnapshotCard &snap : step.leftBattlefield) {
                    LeftEffects left = snap.leftEffects ? *snap.leftEffects : LeftEffects();
                    left.nextMoment = nextMomentId();
                    left.returnsBefore = int(returnedAs.size());
                    const auto onIt = [&snap](const EndOfTurnBuff &buff) {
                        return buff.targetPlayerId == snap.playerId && buff.targetCardId == snap.cardId;
                    };
                    std::copy_if(advance->buffs.cbegin(), advance->buffs.cend(), std::back_inserter(left.buffs), onIt);
                    if (advance->buffs.removeIf(onIt) > 0) {
                        snap.leftEffects = std::make_shared<const LeftEffects>(left);
                    }
                }
            }
            rules->resolveHistory.removeLast();
            --rules->resolveDepth;
            joinToLastResolve(deaths);
            combatadvance::noteDeaths(this, *advance, deaths);
        }
    }
    flushRulesState(ges);
}

QString Server_Game::endedForGoodWith(const ResolveRecord &deaths,
                                      const QList<EndOfTurnBuff> &buffs,
                                      const QList<EffectStatic> &effects)
{
    const QString reason = QStringLiteral("an effect that ended with these deaths can't be put back exactly");
    const auto left = [&deaths](int playerId, int cardId) -> const ResolveSnapshotCard * {
        for (const ResolveUndoStep &step : deaths.steps) {
            if (const ResolveSnapshotCard *snap = leftIn(step, playerId, cardId)) {
                return snap;
            }
        }
        return nullptr;
    };
    for (const EndOfTurnBuff &buff : buffs) {
        // Only these come back under a new id, which a shield against that source doesn't know.
        const ResolveSnapshotCard *source = left(buff.preventSourcePlayerId, buff.preventSourceCardId);
        if (source && !source->wasToken &&
            (source->playerId != source->ownerId || source->destinationZone == QLatin1String(ZoneNames::DECK))) {
            return reason;
        }
    }
    // An effect that went on without a card gets it back (#3541).
    for (const EffectStatic &effect : effects) {
        const bool running =
            std::any_of(rules->effectStatics.cbegin(), rules->effectStatics.cend(), [&](const EffectStatic &now) {
                return now.id == effect.id &&
                       now.remembered.size() + droppedObjectCount(deaths, effect.id) == effect.remembered.size();
            });
        if (!running && !endedEffectNoted(deaths, effect.id)) {
            return reason;
        }
    }
    return {};
}

void Server_Game::offerStateTriggers(GameEventStorage &ges)
{
    const rules::CardScriptLibrary *library = room->getServer()->getCardScriptLibrary();
    if (!library || rules->pendingResolve) {
        return; // no priority while a resolve waits for an answer
    }
    // Building the watcher list is not free: only do it when something on a battlefield, or an effect or a buff,
    // could carry a Mode$ Always line.
    bool possible = !serverrules::effectTriggerSources(this, *library).isEmpty() ||
                    hasAnyGrantedLines(this, GrantedLineKind::Triggers);
    // #4649: look each permanent up by every name its trigger watchers use (offerTriggers): its own, the card it is a
    // copy of, the cards merged into it and a text box it reads by exchange. By its own name alone, a clone of a
    // card with a state trigger was never checked.
    const auto hasAlways = [](const rules::CardFace &face) {
        for (const rules::ScriptAbility &trigger : face.triggers) {
            if (trigger.api == QLatin1String("Always")) {
                return true;
            }
        }
        for (const QString &svar : face.svars) {
            if (svar.startsWith(QLatin1String("Mode$ Always "))) {
                return true;
            }
        }
        return false;
    };
    const auto scriptHasAlways = [&](const QString &name) {
        const auto lookup = library->find(name);
        for (int f = 0; lookup && f < lookup.script->faces.size(); ++f) {
            if (hasAlways(lookup.script->faces[f])) {
                return true;
            }
        }
        return false;
    };
    for (Server_AbstractPlayer *player : getPlayers()) {
        const Server_CardZone *table = player->getZones().value(ZoneNames::TABLE);
        for (int c = 0; table && !possible && c < table->getCards().size(); ++c) {
            Server_Card *card = table->getCards()[c];
            possible = scriptHasAlways(card->getName()) ||
                       (!card->getCopyOf().isEmpty() && scriptHasAlways(card->getCopyOf()));
            for (int m = 0; !possible && card->isMerged() && m < card->getMergedCards().size(); ++m) {
                possible = scriptHasAlways(card->getMergedCards()[m]->getName());
            }
            if (!possible) {
                const rules::CardFace *swapped = serverrules::swappedTextBoxFaceOf(this, card);
                possible = swapped && hasAlways(*swapped);
            }
        }
    }
    QList<QPair<int, int>> created;
    if (possible) {
        TriggerEvent event;
        event.kind = rules::TriggerSpec::Event::State;
        event.turnPlayerId = activePlayer;
        event.controllerId = activePlayer;
        ::offerTriggers(this, {event}, ges, &created);
    }
    // Offers the last resolve brought about are withdrawn with it if it is undone.
    if (!created.isEmpty()) {
        serverrules::invalidateActiveEvalCache(this);
        if (rules->resolvesRecorded > rules->stateTriggerResolvesSeen) {
            addOffersToLastResolve(created);
        }
    }
    rules->stateTriggerResolvesSeen = rules->resolvesRecorded;
}

void Server_Game::removeParticipant(Server_AbstractParticipant *participant, Event_Leave::LeaveReason reason)
{
    // #2325: the test players an admin controls leave with them; nobody else could act for them.
    if (!participant->isSpectator() && !participant->isTestPlayer()) {
        QList<Server_AbstractParticipant *> controlled;
        for (Server_AbstractParticipant *other : participants) {
            if (other->getTestPlayerControllerId() == participant->getPlayerId()) {
                controlled.append(other);
            }
        }
        ++testPlayerCascade;
        for (Server_AbstractParticipant *testPlayer : controlled) {
            resolvepause::playerLeaving(this, testPlayer); // F1-6, as for any leaving seat
            removeParticipant(testPlayer, Event_Leave::USER_LEFT);
        }
        --testPlayerCascade;
    }
    const QString leavingName = QString::fromStdString(participant->getUserInfo()->name());
    pendingTriggerEvents.clear();
    room->getServer()->removePersistentPlayer(QString::fromStdString(participant->getUserInfo()->name()), room->getId(),
                                              gameId, participant->getPlayerId());
    const QString leavingAddress = participantAddress(participant);
    GameEventStorage ges;
    if (!participant->isSpectator()) {
        // UNDO-S4: while they are still seated, so a rewind this settles (they were the last player asked) restores a
        // state that includes them.
        rewindvote::playerLeft(this, participant->getPlayerId(), ges);
    }
    participants.remove(participant->getPlayerId());
    if (!participant->isSpectator()) {
        // CR 800.4m: the seat stays in turn order for effects that wait for that player's turn.
        for (int id : seatOrder) {
            if (!seatHistory.contains(id)) {
                seatHistory.append(id);
            }
        }
        // Seats that were never ordered take turns by id (see nextTurn).
        QList<int> unordered = getPlayers().keys();
        unordered.append(participant->getPlayerId());
        std::sort(unordered.begin(), unordered.end());
        for (int id : unordered) {
            if (!seatHistory.contains(id)) {
                seatHistory.append(id);
            }
        }
    }
    seatOrder.removeAll(participant->getPlayerId());
    rules->extraTurnQueue.removeIf(
        [id = participant->getPlayerId()](const RulesState::PendingExtraTurn &entry) { return entry.playerId == id; });
    rules->turnsToSkip.remove(participant->getPlayerId());
    if (dropTurnControlOf(participant->getPlayerId())) {
        rewindResyncPending = true; // what each seat may see changed: the flush after the leave event resends it
    }
    rules->phaseSkips.removeIf(
        [id = participant->getPlayerId()](const RulesState::PhaseSkipEntry &entry) { return entry.playerId == id; });

    bool spectator = participant->isSpectator();
    cancelPromptFor(participant->getPlayerId(), ges);
    if (!spectator) {
        auto *player = static_cast<Server_AbstractPlayer *>(participant);
        if (automateCardEffects) {
            returnCardsFromPlayer(ges, player);
        }
        removeArrowsRelatedToPlayer(ges, player);
        unattachCards(ges, player);
        passDesignationsFrom(participant->getPlayerId(), ges);
        // Their statics stop applying now that they are out of `participants`.
        recomputeStatics(ges);
        openDeferredEnterPrompt(ges); // what they were still asked is settled; the others' questions go on
    }

    Event_Leave event;
    event.set_reason(reason);
    ges.enqueueGameEvent(event, participant->getPlayerId());
    // UNDO-S5: a rewind that ran because the last asked player left (not through a command) resyncs the clients left
    // behind, after the leave event.
    flushRewindResync(ges);
    ges.sendToGame(this);

    // The clients left behind that address get their share of the request budget back.
    sendSharedAddressCountUpdates(leavingAddress);

    bool playerActive = activePlayer == participant->getPlayerId();
    bool playerHost = hostId == participant->getPlayerId();
    participant->prepareDestroy();
    if (!spectator) {
        undoentries::forgetHistory(this);
    }
    flushRulesState();

    if (playerHost) {
        // Pass host to the next player in seat order so the game always keeps
        // a host while players remain.
        int newHostId = -1;
        // A test player (#2325) has no session to use host commands with, so it never becomes host.
        for (int id : seatOrder) {
            if (participants.contains(id) && !participants.value(id)->isTestPlayer()) {
                newHostId = id;
                break;
            }
        }
        if (newHostId == -1) {
            for (auto *otherPlayer : getPlayers().values()) {
                if (!otherPlayer->isTestPlayer()) {
                    newHostId = otherPlayer->getPlayerId();
                    break;
                }
            }
        }
        if (newHostId != -1) {
            hostId = newHostId;
            sendGameEventContainer(prepareGameEvent(Event_GameHostChanged(), hostId));
            // The event lobby's host follows the game's, or its host commands would stop working.
            // Queued: this runs under the game's locks and the event takes its own.
            if ((prereleaseEvent || draftEvent) && participants.value(newHostId)) {
                const QString newHostName =
                    QString::fromStdString(participants.value(newHostId)->getUserInfo()->name());
                QMetaObject::invokeMethod(
                    room,
                    [room = room, id = gameId, newHostName] {
                        if (QSharedPointer<Server_PrereleaseEvent> event = room->getPrereleaseEvent(id)) {
                            event->setHostName(newHostName);
                        }
                        if (QSharedPointer<Server_DraftEvent> draftEvent = room->getDraftEvent(id)) {
                            draftEvent->setHostName(newHostName);
                        }
                    },
                    Qt::QueuedConnection);
            }
        } else {
            gameClosed = true;
            deleteLater();
            return;
        }
    }
    // A test player leaving with its admin (#2325): the admin's own removal right after settles the game.
    if (!spectator) {
        if (testPlayerCascade == 0) {
            stopGameIfFinished();
        }
        if (gameStarted && playerActive) {
            nextTurn();
        }
        if (gameStarted && finishPregameIfReady()) {
            GameEventStorage offerGes;
            offerOpeningHandEffects(offerGes);
            offerGes.sendToGame(this);
        }
    }

    ServerInfo_Game gameInfo;
    getInfo(gameInfo);
    emit gameInfoChanged(gameInfo);

    // A Draft Commander lobby: resolve the leaving player's pending pick once this command is done.
    if (draftEvent) {
        QMetaObject::invokeMethod(
            room,
            [room = room, id = gameId, leavingName] {
                if (const QSharedPointer<Server_DraftEvent> event = room->getDraftEvent(id)) {
                    event->playerLeft(leavingName);
                }
            },
            Qt::QueuedConnection);
    }
}

void Server_Game::removeArrowsRelatedToPlayer(GameEventStorage &ges, Server_AbstractPlayer *player)
{
    QMutexLocker locker(&gameMutex);

    combat::playerLeft(this, ges, player->getPlayerId());

    // Remove all arrows of other players pointing to the player being removed or to one of his cards.
    // Also remove all arrows starting at one of his cards. This is necessary since players can create
    // arrows that start at another person's cards.
    for (Server_AbstractPlayer *anyPlayer : getPlayers().values()) {
        QList<Server_Arrow *> toDelete;
        for (auto *arrow : anyPlayer->getArrows().values()) {
            auto *targetCard = qobject_cast<Server_Card *>(arrow->getTargetItem());
            if (targetCard) {
                if (targetCard->getZone() != nullptr && targetCard->getZone()->getPlayer() == player) {
                    toDelete.append(arrow);
                    // The target leaves with its controller: the stack object remembers it had one (CR 608.2b).
                    Server_Card *start = arrow->getStartCard();
                    if (start && start != targetCard && arrow->countsWhenTargetLeaves() && start->getZone() &&
                        start->getZone()->getName() == ZoneNames::STACK) {
                        serverrules::noteTargetVanished(this, arrow);
                    }
                }
            } else if (arrow->getTargetItem() == player) {
                toDelete.append(arrow);
                // The targeted player leaves the game: the stack object remembers it had that target (CR 608.2b).
                Server_Card *start = arrow->getStartCard();
                if (start && arrow->countsWhenTargetLeaves() && start->getZone() &&
                    start->getZone()->getName() == ZoneNames::STACK) {
                    serverrules::noteTargetVanished(this, arrow);
                }
            }

            // Don't use else here! It has to happen regardless of whether targetCard == 0.
            if (arrow->getStartCard()->getZone() != nullptr &&
                arrow->getStartCard()->getZone()->getPlayer() == player) {
                toDelete.append(arrow);
            }
        }
        for (auto *arrow : toDelete) {
            Event_DeleteArrow event;
            event.set_arrow_id(arrow->getId());
            ges.enqueueGameEvent(event, anyPlayer->getPlayerId());

            anyPlayer->deleteArrow(arrow->getId());
        }
    }
}

void Server_Game::unattachCards(GameEventStorage &ges, Server_AbstractPlayer *player)
{
    QMutexLocker locker(&gameMutex);

    for (auto zone : player->getZones()) {
        for (auto card : zone->getCards()) {
            // Make a copy of the list because the original one gets modified during the loop
            QList<Server_Card *> attachedCards = card->getAttachedCards();
            for (Server_Card *attachedCard : attachedCards) {
                auto otherPlayer = attachedCard->getZone()->getPlayer();
                // do not modify the current player's zone!
                // this would cause the current card iterator to be invalidated!
                // we only have to return cards owned by other players
                // because the current player is leaving the game anyway
                if (otherPlayer != player) {
                    otherPlayer->unattachCard(ges, attachedCard);
                }
            }
        }
    }
}

bool Server_Game::kickParticipant(int playerId)
{
    QMutexLocker locker(&gameMutex);

    auto *participant = participants.value(playerId);
    if (!participant) {
        return false;
    }

    GameEventContainer *gec = prepareGameEvent(Event_Kicked(), -1);
    participant->sendGameEvent(*gec);
    delete gec;

    removeParticipant(participant, Event_Leave::USER_KICKED);

    return true;
}

namespace
{
struct UnspentManaSummary
{
    int retainedMask = 0;
    bool manaBurn = false;
    const Server_Card *unreadableSource = nullptr;
    QString unreadableDetail;
};

UnspentManaSummary
unspentManaFor(Server_Game *game, const rules::CardScriptLibrary &library, const Server_Player *target)
{
    UnspentManaSummary out;
    const serverrules::BoardEvalScope evalScope(game, library); // read-only: ends before any pool is emptied
    const auto consider = [&](const rules::ScriptAbility &ability, const Server_Player *controller,
                              const Server_Card *card) {
        if (ability.api == QLatin1String("ManaBurn")) {
            // Only the bare shape applies to everyone; any other param stays manual, as in script_support.
            QStringList extra;
            for (const auto &[key, value] : ability.params) {
                if (key != QLatin1String("Mode") && key != QLatin1String("Secondary") &&
                    !key.startsWith(QLatin1String("AI")) && !key.endsWith(QLatin1String("Description"))) {
                    extra << key;
                }
            }
            if (extra.isEmpty()) {
                out.manaBurn = true;
            } else if (!out.unreadableSource) {
                out.unreadableSource = card;
                out.unreadableDetail = extra.join(QStringLiteral(", "));
            }
            return;
        }
        if (ability.api != QLatin1String("UnspentMana")) {
            return;
        }
        enum class Scope
        {
            Everyone,
            You,
            Opponent,
        } scope = Scope::Everyone;
        bool supported = true;
        int typeMask = 0x3F;
        QStringList unsupportedReasons;
        for (const auto &[key, value] : ability.params) {
            if (key == QLatin1String("ValidPlayer")) {
                if (value == QLatin1String("You")) {
                    scope = Scope::You;
                } else if (value == QLatin1String("Opponent")) {
                    scope = Scope::Opponent;
                    supported = false;
                    unsupportedReasons << QStringLiteral("ValidPlayer$ Opponent");
                } else if (value != QLatin1String("Player")) {
                    supported = false;
                    unsupportedReasons << QStringLiteral("ValidPlayer$ ") + value;
                }
            } else if (key == QLatin1String("ManaType")) {
                const auto index = rules::wubrgColorlessNames().indexOf(value);
                if (index >= 0) {
                    typeMask = (1 << index);
                } else {
                    supported = false;
                    unsupportedReasons << QStringLiteral("ManaType$ ") + value;
                }
            } else if (key != QLatin1String("Mode") && key != QLatin1String("Secondary") &&
                       !key.startsWith(QLatin1String("AI")) && !key.endsWith(QLatin1String("Description"))) {
                supported = false;
                unsupportedReasons << key;
            }
        }
        const bool applies = scope == Scope::Everyone || (scope == Scope::You && target == controller) ||
                             (scope == Scope::Opponent && target != controller);
        if (!applies) {
            return;
        }
        if (supported) {
            out.retainedMask |= typeMask;
        } else if (!out.unreadableSource) {
            out.unreadableSource = card;
            out.unreadableDetail = unsupportedReasons.join(QStringLiteral(", "));
        }
    };
    for (const auto &[controller, card] : serverrules::permanentsInPlay(game)) {
        if (card->getFaceDown() || card->isOfferedTrigger()) {
            continue;
        }
        // faceOf also looks for ability loss, which reads the whole board: only a card with such a line asks.
        const rules::CardFace *printed = serverrules::textBoxFaceOf(library, card);
        if (!printed ||
            std::none_of(printed->statics.cbegin(), printed->statics.cend(), [](const rules::ScriptAbility &ability) {
                return ability.api == QLatin1String("UnspentMana") || ability.api == QLatin1String("ManaBurn");
            })) {
            continue;
        }
        const rules::CardFace *face = serverrules::faceOf(library, card);
        if (!face) {
            continue;
        }
        for (const rules::ScriptAbility &ability : face->statics) {
            consider(ability, controller, card);
        }
    }
    for (const serverrules::EffectStaticSource &effect : serverrules::effectStaticSources(game, library)) {
        consider(effect.ability, effect.controller, effect.card);
    }
    return out;
}

/// The mana type a player's LoseMana replacement turns unspent mana into (Horizon Stone, Kruphix, Omnath, Ozai), or
/// -1. Exactly one applied `ReplaceMana` line must cover @p target: several different types are the affected
/// player's choice, which the server does not ask, so @p ambiguous is set, @p ambiguousCard names the replacement
/// whose line conflicts, and the pool stays as it is.
int loseManaConvertFor(Server_Game *game,
                       const rules::CardScriptLibrary &library,
                       const Server_Player *target,
                       bool &ambiguous,
                       QString *ambiguousCard = nullptr)
{
    int type = -1;
    ambiguous = false;
    std::optional<serverrules::BoardEvalScope> evalScope;
    evalScope.emplace(game, library);
    for (const auto &[controller, card] : serverrules::permanentsInPlay(game)) {
        if (card->getFaceDown() || card->isOfferedTrigger()) {
            continue;
        }
        const rules::CardFace *printed = serverrules::textBoxFaceOf(library, card);
        if (!printed || printed->replacements.isEmpty()) {
            continue;
        }
        const rules::CardFace *face = serverrules::faceOf(library, card);
        if (!face) {
            continue;
        }
        for (const rules::ScriptAbility &line : face->replacements) {
            const rules::ReplacementSpec spec = rules::cachedReplacementSpec(*face, line);
            if (spec.kind != rules::ReplacementSpec::LoseManaConvertLine ||
                !(spec.events & rules::ReplacementSpec::LoseManaEvent) ||
                (!spec.loseManaConvert.anyPlayer && controller != target)) {
                continue;
            }
            if (type >= 0 && type != spec.loseManaConvert.type) {
                ambiguous = true;
                if (ambiguousCard) {
                    *ambiguousCard = card->getName();
                }
                return -1;
            }
            type = spec.loseManaConvert.type;
        }
    }
    return type;
}

void emptyManaPools(Server_Game *game)
{
    if (!game->getAutomateCardEffects() || !game->getGameStarted()) {
        return;
    }
    const rules::CardScriptLibrary *library = game->getRoom() && game->getRoom()->getServer()
                                                  ? game->getRoom()->getServer()->getCardScriptLibrary()
                                                  : nullptr;
    const QList<Server_Player *> live = serverrules::livePlayers(game);
    std::optional<bool> loseManaBlocked;
    GameEventStorage ges;
    for (Server_Player *player : live) {
        if (!player->hasManaToEmpty(0)) {
            continue; // nothing to lose even if no static kept it: the board isn't read
        }
        const UnspentManaSummary retention = library ? unspentManaFor(game, *library, player) : UnspentManaSummary{};
        if (!player->hasManaToEmpty(retention.retainedMask)) {
            continue;
        }
        if (retention.unreadableSource) {
            gaplog::noteResolveGap(game, QStringLiteral("manual:unspent-mana"), retention.unreadableSource->getName(),
                                   {}, QStringLiteral("UnspentMana"), retention.unreadableDetail,
                                   QStringLiteral("emptyManaPools"));
            continue;
        }
        int convertTo = -1;
        if (library) {
            if (!loseManaBlocked.has_value()) {
                loseManaBlocked = !effectsupport::eventGate(
                                       game, *library, live, rules::ReplacementSpec::LoseManaEvent, nullptr, {}, {},
                                       false, false, {}, QStringLiteral("LoseMana"), QStringLiteral("emptyManaPools"))
                                       .allowed();
            }
            if (*loseManaBlocked) {
                continue;
            }
            bool ambiguous = false;
            QString ambiguousCard;
            convertTo = loseManaConvertFor(game, *library, player, ambiguous, &ambiguousCard);
            if (ambiguous) {
                // Name the replacement that conflicts with the one already seen, since a record without a card is
                // not written.
                gaplog::noteResolveGap(game, QStringLiteral("manual:lose-mana"), ambiguousCard, {},
                                       QStringLiteral("LoseMana"),
                                       QStringLiteral("several LoseMana replacements apply and the player chooses one"),
                                       QStringLiteral("emptyManaPools"));
                continue;
            }
        }
        player->emptyManaPool(retention.retainedMask, ges, retention.manaBurn, convertTo);
    }
    ges.sendToGame(game);
}
} // namespace

void Server_Game::registerTurnHooks()
{
    // Order matters: phase triggers are offered before phase stops are announced, as before the hook list existed.
    // D4: an end step that never came (the turn went straight on) still does what it was due to do, once. Before
    // the sweep lets what was made during the end step wait for the next one.
    rules->turnHooks.addTurnEnded([](Server_Game &game) { game.runDuties(DutyMoment::TurnEnded); });
    // D5: what lasted until the end of the turn that is over, then what lasted until the turn that begins.
    rules->turnHooks.addTurnEnded([](Server_Game &game) {
        GameEventStorage ges;
        game.sweepDurations({serverrules::DurationMoment::TurnEnd, game.rules->turnChange.outgoingPlayer,
                             game.rules->turnChange.outgoingTurn},
                            ges);
        game.sweepDurations({serverrules::DurationMoment::TurnStart, game.activePlayer}, ges);
    });
    // CR 500.4 / 514.2: PersistentMana$ True ("until end of turn") expires as the turn ends, then unspent pools empty.
    rules->turnHooks.addTurnEnded([](Server_Game &game) {
        for (Server_Player *player : serverrules::livePlayers(&game)) {
            player->clearPersistentMana();
        }
        emptyManaPools(&game);
    });
    rules->turnHooks.addPhaseBegan([](Server_Game &game, int fromPhase, int toPhase) {
        game.offerPhaseTriggers(fromPhase, toPhase, game.activePlayer);
    });
    rules->turnHooks.addPhaseBegan(
        [](Server_Game &game, int fromPhase, int toPhase) { game.notifyPhaseStops(fromPhase, toPhase); });
}

void Server_Game::runDuties(DutyMoment moment, bool begins, bool again)
{
    if (!automateCardEffects || !gameStarted) {
        return;
    }
    // A step that was on already has nothing new to do, unless an undo took back what it did.
    const PassedMoment last = rules->passedMoments.isEmpty() ? PassedMoment() : rules->passedMoments.last();
    if (begins || last.takenBack || !last.isDuty || last.kind != int(moment)) {
        noteMoment({.isDuty = true, .kind = int(moment), .playerId = dutyMomentPlayer(moment), .again = again});
    }
    // An unearthed permanent that left and was put back by an undo is the same object: its exile is still to come.
    // Include a phased-out card here so its duty returns to the list and the normal gate skips and spends it at the
    // due moment rather than leaving it waiting in departedUnearths.
    for (int i = rules->departedUnearths.size() - 1; i >= 0; --i) {
        const EndStepDuty &duty = rules->departedUnearths[i];
        if (endStepDutyCard(duty, nullptr, /*includePhasedOut=*/true)) {
            rules->endStepDuties.append(rules->departedUnearths.takeAt(i));
        } else if (duty.object.isNull()) {
            rules->departedUnearths.removeAt(i);
        }
    }
    if (rules->endStepDuties.isEmpty()) {
        return;
    }
    // ALT-S2: the exile of an unearthed permanent is announced as such. Who was waiting for one is noted first, because
    // the card has a new id, and perhaps another player's zone, once it is exiled.
    struct Unearthed
    {
        QPointer<Server_Card> card;
        int controllerId;
        int cardId;
        QString name;
    };
    QList<Unearthed> unearthed;
    for (const EndStepDuty &duty : rules->endStepDuties) {
        Server_Player *controller = nullptr;
        Server_Card *card = duty.source == QLatin1String(UNEARTH_DUTY) ? endStepDutyCard(duty, &controller) : nullptr;
        if (card) {
            unearthed.append({card, controller->getPlayerId(), card->getId(), effecthandlers::sourceLabelOf(card)});
        }
    }
    GameEventStorage ges;
    runEndStepDuties(this, ges, moment);
    for (const Unearthed &entry : unearthed) {
        const Server_CardZone *zone = entry.card ? entry.card->getZone() : nullptr;
        if (!zone || zone->getName() != QLatin1String(ZoneNames::EXILE)) {
            continue; // not due yet, or left to the player
        }
        Event_GameLogNotice notice;
        notice.set_notice_type(Event_GameLogNotice::ALT_CAST_EXILED);
        notice.set_card_id(entry.cardId);
        notice.set_card_name(entry.name.toStdString());
        notice.set_zone_name(ZoneNames::EXILE);
        notice.set_reason(UNEARTH_DUTY);
        ges.enqueueGameEvent(notice, entry.controllerId);
    }
    ges.sendToGame(this);
}

void Server_Game::sweepDurations(const serverrules::DurationMoment &moment, GameEventStorage &ges)
{
    using serverrules::DurationMoment;
    const auto lapsesAt = [](const serverrules::Duration &duration, const QList<DurationMoment> &moments) {
        return std::any_of(moments.begin(), moments.end(),
                           [&duration](const DurationMoment &when) { return serverrules::expiredAt(duration, when); });
    };
    // ANIM-S2: a permanent animation stays until its permanent leaves the battlefield.
    const auto dropBuffs = [&](const QList<DurationMoment> &moments) {
        followBuffTargets(rules->eotBuffs); // what left is not counted as ending now
        const int before = int(rules->eotBuffs.size());
        rules->eotBuffs.erase(
            std::remove_if(rules->eotBuffs.begin(), rules->eotBuffs.end(),
                           [&](const EndOfTurnBuff &buff) { return lapsesAt(buff.duration, moments); }),
            rules->eotBuffs.end());
        return before - int(rules->eotBuffs.size());
    };
    // One notice for everything that ended together, then the board without it. Sent before the next group ends.
    const auto announce = [&](Event_GameLogNotice::NoticeType type, int count) {
        if (count == 0) {
            return;
        }
        Event_GameLogNotice notice;
        notice.set_notice_type(type);
        notice.set_value(count);
        ges.enqueueGameEvent(notice, -1);
        recomputeStatics(ges);
        if (moment.kind != DurationMoment::EndOfCombat || !passingSteps) {
            // An Effect that ends with a creature that dies now comes back with it.
            const std::shared_ptr<EffectsBeforeDeaths> before = effectsBeforeDeaths();
            const int resolvesBefore = rules->resolvesRecorded;
            applyAdvisorySbas(ges);
            if (rules->resolvesRecorded != resolvesBefore && !rules->resolveHistory.isEmpty()) {
                keepEndedEffects(rules->resolveHistory.last(), *before);
            }
        }
        ges.flushToGame(this);
    };

    // Temporary copies last by a serverrules::Duration too: every sweep checks expiredAt() and, for a copy tied to its
    // source, whether the source still holds. What ended goes back to what the card was before the copy.
    const auto sweepTempCopies = [&](const QList<DurationMoment> &moments) {
        QHash<quintptr, const Server_Card *> onTable;
        for (const auto &[player, card] : serverrules::permanentsInPlay(this, serverrules::Scan::Physical)) {
            onTable.insert(card->getSerial(), card);
        }
        int ended = 0;
        for (Server_AbstractPlayer *abstractPlayer : getPlayers().values()) {
            auto *player = qobject_cast<Server_Player *>(abstractPlayer);
            const Server_CardZone *table = player ? player->getZones().value(ZoneNames::TABLE) : nullptr;
            for (Server_Card *card : table ? table->getCards() : QList<Server_Card *>()) {
                if (!card->isTempCopy()) {
                    continue;
                }
                const serverrules::Duration duration = card->getTempCopyDuration();
                bool expired = false;
                for (const DurationMoment &when : moments) {
                    if (when.kind == DurationMoment::FaceDown && when.subject && when.subject != card) {
                        continue;
                    }
                    if (serverrules::expiredAt(duration, when)) {
                        expired = true;
                        break;
                    }
                }
                if (!expired && duration.tiedToSource()) {
                    DurationMoment sourceCheck;
                    sourceCheck.kind = DurationMoment::SourceCheck;
                    const Server_Card *source = onTable.value(duration.sourceKey, nullptr);
                    sourceCheck.sourceHolds = source && source->getZoneChanges() == duration.sourceZoneChanges &&
                                              (!duration.sourceAttached || source->getParentCard() == card);
                    expired = serverrules::expiredAt(duration, sourceCheck);
                }
                if (!expired) {
                    continue;
                }
                const QString beforeCopy = card->getTempBeforeCopyOf();
                const CardRulesState::CopyMods beforeMods = card->getTempBeforeMods();
                const QString beforeNote = card->getTempBeforeNote();
                std::optional<ResolveUndoStep> undoStep;
                if (!isUndoingResolve() && (activeResolveRecord || undoentries::commandMadeResolve(this))) {
                    undoStep = effecthandlers::makeTempCopyEndedStep(card, player->getPlayerId());
                }
                card->clearTempCopy();
                card->setCopyOf(beforeCopy);
                card->setCopyMods(beforeMods);
                player->setCardAttrHelper(ges, player->getPlayerId(), ZoneNames::TABLE, card->getId(), AttrAnnotation,
                                          beforeNote);
                if (undoStep) {
                    if (activeResolveRecord) {
                        activeResolveRecord->steps.append(*undoStep);
                    } else if (const int last = lastRecordIndex(rules->resolveHistory); last >= 0) {
                        rules->resolveHistory[last].steps.append(*undoStep);
                    }
                }
                ++ended;
            }
        }
        return ended;
    };

    const QList<DurationMoment> passing = moment.kind == DurationMoment::TurnEnd     ? turnEndMoments()
                                          : moment.kind == DurationMoment::TurnStart ? turnStartMoments()
                                                                                     : QList<DurationMoment>{moment};
    if (moment.kind != DurationMoment::FaceDown && moment.kind != DurationMoment::SourceCheck) {
        for (const DurationMoment &when : passing) {
            noteMoment({.kind = int(when.kind), .playerId = when.activePlayer, .turn = when.turn});
        }
    }

    switch (moment.kind) {
        case DurationMoment::TurnEnd: {
            for (EndStepDuty &duty : rules->endStepDuties) {
                duty.madeInEndStep = false; // the end step it was made in is over; the next one is its
            }
            const QList<DurationMoment> &ends = passing;
            const int buffsEnded = dropBuffs(ends);
            // A Clone `Duration$ UntilEndOfTurn` ends with the turn: each such permanent goes back to what it was.
            if (sweepTempCopies(ends) > 0) {
                recomputeStatics(ges);
                ges.flushToGame(this);
            }
            if (automateCardEffects) {
                announce(Event_GameLogNotice::EOT_BUFFS_CLEARED, buffsEnded);
            }
            int staticsEnded = 0;
            for (int i = rules->effectStatics.size() - 1; i >= 0; --i) {
                EffectStatic &entry = rules->effectStatics[i];
                const bool lapses = lapsesAt(entry.duration, ends);
                if (entry.delayed) {
                    // DELAY-S1: a delayed trigger outlives the turn unless it was for this turn only or has fired and
                    // been dealt with.
                    if ((entry.fired && !delayedOfferPending(entry.id)) || (lapses && entry.armed)) {
                        rules->effectStatics.removeAt(i);
                    } else {
                        entry.armed = true;
                    }
                } else if (lapses) { // emblems and until-next-turn effects stay
                    rules->effectStatics.removeAt(i);
                    ++staticsEnded;
                }
            }
            rules->effectsNextMoment = nextMomentId();
            if (automateCardEffects && gameStarted) {
                announce(Event_GameLogNotice::EFFECT_STATICS_ENDED, staticsEnded);
            }
            break;
        }
        case DurationMoment::TurnStart: {
            // DURATIONS: `UntilYourNextTurn` ends at its controller's next untap. CR 800.4m: so does what a player who
            // has left made, when the turn of their seat would have begun.
            const QList<DurationMoment> &starts = passing;
            // A Clone `Duration$ UntilYourNextTurn` ends as its controller's turn begins.
            if (sweepTempCopies(starts) > 0) {
                recomputeStatics(ges);
                ges.flushToGame(this);
            }
            int ended = 0;
            for (int i = rules->effectStatics.size() - 1; i >= 0; --i) {
                if (lapsesAt(rules->effectStatics[i].duration, starts)) {
                    rules->effectStatics.removeAt(i);
                    ++ended;
                }
            }
            ended += dropBuffs(starts);
            rules->effectsNextMoment = nextMomentId();
            if (automateCardEffects && gameStarted) {
                announce(Event_GameLogNotice::EFFECT_STATICS_ENDED, ended);
            }
            // Last of the whole change of turn: permanents taken for the turn that ended go back.
            effecthandlers::returnGainedControl(*this);
            break;
        }
        case DurationMoment::UpkeepStart:
        case DurationMoment::UpkeepEnd: {
            // R1: `UntilYourNextUpkeep` ends as its owner's upkeep begins. That hop (untap to upkeep) has no undo of
            // its own, like the turn change before it.
            if (sweepTempCopies({moment}) > 0) {
                recomputeStatics(ges);
                ges.flushToGame(this);
            }
            int ended = 0;
            for (int i = rules->effectStatics.size() - 1; i >= 0; --i) {
                if (lapsesAt(rules->effectStatics[i].duration, {moment})) {
                    rules->effectStatics.removeAt(i);
                    ++ended;
                }
            }
            ended += dropBuffs({moment});
            rules->effectsNextMoment = nextMomentId();
            if (automateCardEffects && gameStarted) {
                announce(Event_GameLogNotice::EFFECT_STATICS_ENDED, ended);
            }
            break;
        }
        case DurationMoment::EndOfCombat: {
            if (sweepTempCopies({moment}) > 0) {
                recomputeStatics(ges);
                ges.flushToGame(this);
            }
            if (expireControlEffects({moment})) {
                // `LoseControl$ EndOfCombat`: the permanent goes back as the combat phase ends.
                evaluateLayer2(ges, "returned");
                recomputeStatics(ges);
                ges.flushToGame(this);
            }
            QList<int> ids;
            for (const EffectStatic &entry : rules->effectStatics) {
                if (lapsesAt(entry.duration, {moment})) {
                    ids.append(entry.id);
                }
            }
            rules->effectsNextMoment = nextMomentId();
            QList<EndOfTurnBuff> buffs; // PUMP-DURATIONS
            for (const EndOfTurnBuff &buff : rules->eotBuffs) {
                if (lapsesAt(buff.duration, {moment})) {
                    buffs.append(buff);
                }
            }
            if (ids.isEmpty() && buffs.isEmpty()) {
                return;
            }
            if (CombatAdvance *advance = activeCombatAdvance()) {
                combatadvance::noteExpired(this, *advance, ids, buffs); // COMBAT-UNDO: the hop can be taken back
            }
            for (int id : ids) {
                removeEffectStaticById(id);
            }
            removeEotBuffs(buffs);
            announce(Event_GameLogNotice::EFFECT_STATICS_ENDED, int(ids.size() + buffs.size()));
            break;
        }
        case DurationMoment::FaceDown: {
            if (sweepTempCopies({moment}) > 0) {
                recomputeStatics(ges);
                ges.flushToGame(this);
            }
            break;
        }
        case DurationMoment::SourceCheck: {
            sweepTempCopies({moment}); // recomputeStatics is already running: the layers follow
            break;
        }
    }
}

void Server_Game::setActiveResolveRecord(ResolveRecord *record)
{
    activeResolveRecord = record;
}

ResolveRecord *Server_Game::getActiveResolveRecord() const
{
    return activeResolveRecord;
}

void Server_Game::setActivePlayer(int _activePlayer)
{
    QMutexLocker locker(&gameMutex);

    rules->handSizeHold = -1; // whichever way the turn changes, a cleanup that was waiting is over
    rules->handSizeHoldLimit = -1;
    rules->cleanupTriggerHold = -1;
    removeArrows(0, true);

    releaseUntapHolds();
    // The turn-ended hooks below see the player and turn that are ending through turnChange: by then activePlayer
    // and turnNumber already name the next turn.
    rules->turnChange.outgoingPlayer = activePlayer;
    rules->turnChange.outgoingTurn = turnNumber;
    rules->turnChange.skippedSeats = rules->pendingSkippedSeats;
    rules->pendingSkippedSeats.clear();
    activePlayer = _activePlayer;
    ++turnNumber;
    ++turnsTaken[_activePlayer]; // S2a2: Count$YourTurns
    // CR 722: control of a turn ends with it; what waits for the new active player starts. A skipped turn never gets
    // here, so the effect waits for the turn that is actually taken.
    const bool wasControlled = rules->turnControlledId >= 0;
    const int endingControlled = rules->turnControlledId;
    const int endingController = rules->turnControllerId;
    // A combat-only control waits for that player's begin combat step (setActivePhase), however many turns that takes.
    RulesState::TurnControl control;
    if (!rules->pendingTurnControls.value(_activePlayer).combatOnly) {
        control = rules->pendingTurnControls.take(_activePlayer);
    }
    rules->turnControlCombatOnly = false;
    rules->turnControlledId = control.controllerId >= 0 && control.controllerId != _activePlayer ? _activePlayer : -1;
    rules->turnControllerId = rules->turnControlledId >= 0 ? control.controllerId : -1;
    if (wasControlled || rules->turnControlledId >= 0) {
        rewindResyncPending = true; // what each seat may see changed: send everyone their state again
    }
    if (wasControlled || rules->turnControlledId >= 0) {
        // The table is told when control of a turn ends and when the next one starts; the player is the controlled one,
        // value the controller's seat.
        GameEventStorage controlGes;
        if (wasControlled) {
            Event_GameLogNotice ended;
            ended.set_notice_type(Event_GameLogNotice::TURN_CONTROL_ENDED);
            ended.set_value(endingController);
            controlGes.enqueueGameEvent(ended, endingControlled);
        }
        if (rules->turnControlledId >= 0) {
            Event_GameLogNotice started;
            started.set_notice_type(Event_GameLogNotice::TURN_CONTROL_STARTED);
            started.set_value(rules->turnControllerId);
            controlGes.enqueueGameEvent(started, rules->turnControlledId);
        }
        controlGes.sendToGame(this);
    }
    rules->currentTurnIsExtra = rules->startingExtraTurn;
    if (!rules->startingExtraTurn) {
        rules->lastRegularTurnPlayer = _activePlayer;
    }
    // Rule 302.6: what the new active player controls now has been under their control since their turn began.
    if (Server_AbstractPlayer *active = getPlayers().value(activePlayer, nullptr)) {
        if (Server_CardZone *table = active->getZones().value(ZoneNames::TABLE)) {
            GameEventStorage sickGes;
            for (Server_Card *c : table->getCards()) {
                if (c->getSummoningSick()) {
                    active->setCardAttrHelper(sickGes, activePlayer, ZoneNames::TABLE, c->getId(), AttrSummoningSick,
                                              QStringLiteral("0"));
                }
            }
            sickGes.sendToGame(this);
        }
    }
    rules->endStepHandled = false;
    rules->mainTwoEndedThisTurn = false;
    rules->offeredPhasesThisTurn = 0;
    rules->stopsNotifiedThisTurn = 0;
    if (!rules->extraPhaseQueue.isEmpty()) {
        rules->extraPhaseQueue
            .clear(); // EXTRA-PHASES: an AddPhase insertion only applies within the turn that queued it
        rules->extraPhasesDirty = true;
    }
    turnOverPhaseSkips();
    rules->spellsCastThisTurn.clear();
    rules->castOffers.clear();
    rules->lastTurnHistory = rules->turnHistory;
    rules->turnHistory = std::make_shared<rules::TurnHistory>();
    rules->turnHistory->monarchAtTurnStart = getDesignationHolder(Command_SetDesignation::MONARCH);
    rules->turnHistory->combatLog = rules->lastTurnHistory->combatLog;
    rules->turnHistory->carryDamageDealers(*rules->lastTurnHistory);
    // CR 730.2: as a turn begins, day and night follow from what the previous turn's active player cast during it:
    // no spell while it is day makes it night, two or more while it is night make it day. Every Daybound or
    // Nightbound permanent then shows the face for the new state.
    if (automateCardEffects && dayTime != DayTime::Neither) {
        const int outgoing = rules->turnChange.outgoingPlayer;
        int casts = 0;
        if (rules->lastTurnHistory->castsTruncated) {
            casts = 2; // the history dropped entries: there were many casts, never none
        } else {
            for (const rules::TurnCast &cast : rules->lastTurnHistory->casts) {
                casts += cast.casterId == outgoing ? 1 : 0;
            }
        }
        if ((dayTime == DayTime::Day && casts == 0) || (dayTime == DayTime::Night && casts >= 2)) {
            GameEventStorage dayGes;
            setDayTimeAndTransform(dayTime == DayTime::Day ? DayTime::Night : DayTime::Day, outgoing, dayGes);
            dayGes.sendToGame(this);
        }
    }
    // CastSinceBeginningOfYourLastTurn: each player's window carries over, also as their own turn begins: until that
    // turn ends, their last turn is the one before it. The turn that just ended is now its player's last turn, so only
    // what was cast during it stays in theirs. A player who has not finished a turn yet keeps every cast of the game.
    rules->turnHistory->castsSinceLastTurn = rules->lastTurnHistory->castsSinceLastTurn;
    if (rules->turnChange.outgoingPlayer >= 0) {
        rules->turnHistory->castsSinceLastTurn[rules->turnChange.outgoingPlayer] = {
            rules->lastTurnHistory->casts, rules->lastTurnHistory->castsTruncated};
    }
    for (Server_AbstractPlayer *participant : getPlayers()) {
        if (participant && !rules->turnHistory->castsSinceLastTurn.contains(participant->getPlayerId())) {
            rules->turnHistory->castsSinceLastTurn.insert(participant->getPlayerId(), rules::TurnCastWindow());
        }
    }
    // LifeStartedThisTurnWith: every player's life as this turn began, kept on the turn history so it survives
    // a player leaving the game and is restored with the rest of the history when a resolve is undone.
    for (Server_AbstractPlayer *participant : getPlayers()) {
        auto *player = qobject_cast<Server_Player *>(participant);
        if (!player) {
            continue;
        }
        if (player->hasLifeCounter()) {
            rules->turnHistory->lifeStarted[player->getPlayerId()] = player->getLifeTotal();
        }
        const Server_CardZone *hand = player->getZones().value(ZoneNames::HAND);
        rules->turnHistory->handStarted[player->getPlayerId()] = hand ? hand->getCards().size() : 0;
    }
    rules->turnHistory->lifeLostLastTurn = rules->lastTurnHistory->lifeLost;
    rules->turnHistory->damageTakenLastTurn = rules->lastTurnHistory->damageTaken;
    rules->turnHistory->combatDamageTakenLastTurn = rules->lastTurnHistory->combatDamageTaken;
    rules->turnHistory->drawnLastTurn = rules->lastTurnHistory->drawn;
    // LastTurnEntered: the moves of the turn that just ended.
    rules->turnHistory->movesLastTurn = rules->lastTurnHistory->moves;
    rules->turnHistory->movesTruncatedLastTurn = rules->lastTurnHistory->movesTruncated;
    // attackedYouTheirLastTurn: the outgoing player's attacks are now their last turn's; every other player keeps
    // what their own last turn left.
    rules->turnHistory->attackedPlayersLastTurn = rules->lastTurnHistory->attackedPlayersLastTurn;
    // blockedSinceUpkeep: each player's window runs from the end of their own last upkeep, kept across turns.
    rules->turnHistory->blockedSinceUpkeep = rules->lastTurnHistory->blockedSinceUpkeep;
    // BeenDealtCombatDamageSinceLastTurn: each player's window runs to the end of their own next turn, so the
    // outgoing player's mark is dropped as their turn ends and every other player keeps theirs.
    rules->turnHistory->playersDealtCombatDamageSinceLastTurn =
        rules->lastTurnHistory->playersDealtCombatDamageSinceLastTurn;
    if (rules->turnChange.outgoingPlayer >= 0) {
        rules->turnHistory->playersDealtCombatDamageSinceLastTurn.remove(rules->turnChange.outgoingPlayer);
    }
    // attackedLastTurn: the outgoing player's attackers are now their last turn's; every other player keeps what their
    // own last turn left.
    rules->turnHistory->attackersLastTurnByController = rules->lastTurnHistory->attackersLastTurnByController;
    rules->turnHistory->attackersLastTurnTruncated = rules->lastTurnHistory->attackersLastTurnTruncated;
    if (rules->turnChange.outgoingPlayer >= 0) {
        QSet<QPair<quintptr, int>> attackedWith;
        for (const rules::TurnAttacker &attacker : rules->lastTurnHistory->attackers) {
            if (attacker.controllerId == rules->turnChange.outgoingPlayer) {
                attackedWith.insert(attacker.card);
            }
        }
        rules->turnHistory->attackersLastTurnByController[rules->turnChange.outgoingPlayer] = attackedWith;
        if (rules->lastTurnHistory->attackersTruncated) {
            rules->turnHistory->attackersLastTurnTruncated = true;
        }
    }
    if (rules->turnChange.outgoingPlayer >= 0) {
        QSet<int> defenders;
        const auto &byDefender =
            rules->lastTurnHistory->attackedDirectlyByPlayer.value(rules->turnChange.outgoingPlayer);
        for (auto it = byDefender.cbegin(); it != byDefender.cend(); ++it) {
            if (!it.value().isEmpty()) {
                defenders.insert(it.key());
            }
        }
        rules->turnHistory->attackedPlayersLastTurn[rules->turnChange.outgoingPlayer] = defenders;
    }
    rules->historyAtCommandStart = rules->turnHistory;
    ++rules->turnHistoryEpoch;
    dropCombatAdvances(); // COMBAT-UNDO: a snapshot of an earlier turn is of no use

    // Damage wears off at the end of every turn; with card effects automated the server clears it here.
    if (automateCardEffects) {
        GameEventStorage damageGes;
        for (Server_AbstractPlayer *p : getPlayers()) {
            Server_CardZone *table = p->getZones().value(ZoneNames::TABLE);
            for (Server_Card *c : table ? table->getCards() : QList<Server_Card *>()) {
                if (c->getDamage() > 0) {
                    mutators::setCardDamage(p, damageGes, c->getId(), 0);
                }
            }
        }
        damageGes.sendToGame(this);
    }

    rules->turnHooks.runTurnEnded(*this);

    // EXTRA-TURN-DELAYED: register the extra turn's delayed trigger after the previous turn's EndOfTurn effects
    // have been swept so it lives for this extra turn only.
    if (rules->startingExtraTurn && rules->startingExtraTurnDelayed) {
        addEffectStatic(*rules->startingExtraTurnDelayed);
    }

    Event_SetActivePlayer event;
    event.set_active_player_id(activePlayer);
    event.set_turn_number(turnNumber);
    sendGameEventContainer(prepareGameEvent(event, -1));

    // The turn begins before its untap step: Mode$ TurnBegin triggers (and static reset lines) are offered first.
    offerTurnBeginTriggers();

    if (!rules->pendingDesignations.isEmpty()) {
        GameEventStorage ges;
        for (int designation : rules->pendingDesignations.values()) {
            // A CantBecomeMonarch static naming the active player leaves the monarch unclaimed (it stays pending).
            if (designation == int(Command_SetDesignation::MONARCH) &&
                !serverrules::canBecomeMonarch(
                    qobject_cast<Server_Player *>(getPlayers().value(activePlayer, nullptr)))) {
                continue;
            }
            setDesignationHolder(designation, activePlayer, ges);
        }
        ges.sendToGame(this);
    }

    // NumPowerSurgeLands: the untapped lands the active player controlled as the turn began, before the untap step
    // (phased-out permanents do not exist; types come from the current facts so type changes count). Nobody else
    // has an entry (they read 0).
    rules->turnHistory->untappedLandsAtTurnStart.clear();
    if (const rules::CardScriptLibrary *library = room ? room->getServer()->getCardScriptLibrary() : nullptr) {
        auto *active = qobject_cast<Server_Player *>(getPlayers().value(activePlayer, nullptr));
        const Server_CardZone *table = active ? active->getZones().value(ZoneNames::TABLE) : nullptr;
        if (table) {
            // One read-only scope for the count; it ends here, before phasing and the untap step change the board.
            const serverrules::BoardEvalScope evalScope(this, *library);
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
            rules->turnHistory->untappedLandsAtTurnStart[activePlayer] = lands;
        }
    }

    // SKIP-PHASE: a skipped untap step does none of its work (phasing in, untap holds, its triggers), and the turn
    // goes straight on to upkeep. `AddTurn | SkipUntap$ True` starts an extra turn that way too.
    const bool skipQueuedUntap = takeUntapStepSkip();
    const bool skipUntap = skipQueuedUntap || rules->startingExtraTurnSkipUntap;
    if (!skipUntap) {
        phaseInActivePlayer();
        holdUntapRestricted();
    }
    {
        // #4783: a permanent day or night has just turned asks now, before the upkeep looks at what it became.
        GameEventStorage transformGes;
        rules->enterPrompts.advance(this, transformGes);
        transformGes.sendToGame(this);
    }
    setActivePhase(skipUntap ? UPKEEP_PHASE : 0, /*turnChange=*/true);
    if (!skipUntap) {
        untapActivePlayer();
        untapForOtherPlayerStatics();
        GameEventStorage askGes;
        askOptionalUntaps(askGes);
        askGes.sendToGame(this);
    }
    rules->turnStartPending = true;
}

bool Server_Game::takeTurnStart()
{
    return std::exchange(rules->turnStartPending, false);
}

void Server_Game::phaseInActivePlayer()
{
    if (!automateCardEffects || !gameStarted) {
        return;
    }
    // PHASING: the active player's phased-out permanents phase in before they untap (CR 502.1).
    auto *player = qobject_cast<Server_Player *>(getPlayers().value(activePlayer, nullptr));
    if (!player || player->getConceded()) {
        return;
    }
    GameEventStorage ges;
    // The Phasing keyword: the permanents that have it phase out in the same step, simultaneously with the others
    // phasing in (so what phases in now stays in); the set is read before anything phases in.
    const QList<Server_Card *> keywordOut = phasing::keywordPhasingOut(this, player);
    phasing::phaseInForPlayer(this, player, ges);
    phasing::phaseOutKeywordForPlayer(this, player, keywordOut, ges);
    ges.sendToGame(this);
}

void Server_Game::untapActivePlayer()
{
    // #2013: with automation on, the server untaps the active player's permanents in the untap step (CR 502.3), after
    // phasing in and the untap holds and while the holds still stand (they are released when the step ends), so upkeep
    // triggers and their intervening-if checks see the untapped board. It is
    // the same untap-all a player sends: held and "doesn't untap" permanents stay tapped, and a one-shot mark is spent.
    // CapTurnStartSteps tells clients not to send their own untap-all after Command_NextTurn.
    if (!automateCardEffects || !gameStarted) {
        return;
    }
    auto *player = qobject_cast<Server_Player *>(getPlayers().value(activePlayer, nullptr));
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
    effectsupport::refreshOfferNames(this, ges);
    undoentries::Scope undoScope(this, undoentries::SYSTEM_ACTOR, QStringLiteral("Untap step"),
                                 undoentries::ScopeKind::Pacing);
    serverUntapTurn = -1; // the helper below must not see last turn's kept set
    serverUntapKeptTapped.clear();
    if (player->setCardAttrHelper(ges, activePlayer, ZoneNames::TABLE, -1, AttrTapped, QStringLiteral("0")) ==
        Response::RespOk) {
        // #3911: everything has untapped by now and noting an event changes nothing on the board, so the facts of all
        // of them are read from one view of it.
        std::optional<serverrules::BoardEvalScope> evalScope;
        if (const rules::CardScriptLibrary *library = room ? room->getServer()->getCardScriptLibrary() : nullptr) {
            evalScope.emplace(this, *library);
        }
        for (Server_Card *card : candidates) {
            if (!card->getTapped()) {
                noteCardEvent(rules::TriggerSpec::Event::Untaps, card);
            }
        }
    }
    // What stayed tapped stays tapped against an old client's untap-all echo (keptTappedByServerUntap).
    for (Server_Card *card : player->getZones().value(ZoneNames::TABLE)->getCards()) {
        if (card->getTapped()) {
            serverUntapKeptTapped.insert(card->getId());
        }
    }
    serverUntapTurn = turnNumber;
    // UntilTargetedUntaps: an effect that lasts while its remembered cards stay tapped ends as they untap.
    if (std::any_of(rules->effectStatics.cbegin(), rules->effectStatics.cend(),
                    [](const EffectStatic &e) { return e.forgetUntapped; })) {
        recomputeStatics(ges);
    }
    // Offered now: Command_NextTurn's own tail does not offer, and clears what is still pending.
    offerTriggers(ges);
    flushRulesState(ges);
    ges.sendToGame(this);
    undoScope.finish(); // its own entry unless the turn's command covers it
}

bool Server_Game::keptTappedByServerUntap(int playerId, const Server_Card *card) const
{
    return serverUntapTurn == turnNumber && playerId == activePlayer && activePhase <= UPKEEP_PHASE + 2 &&
           serverUntapKeptTapped.contains(card->getId());
}

void Server_Game::forgetServerUntapKeep(int playerId)
{
    if (playerId == activePlayer) {
        serverUntapKeptTapped.clear();
    }
}

/// REPL-STUN: whether a face-up permanent's `Event$ RemoveCounter | ValidCounterType$ STUN | Layer$ CantHappen` line
/// (rules::ReplacementSpec::StunRemovalPrevention) keeps @p card, controlled by @p cardController, from losing a stun
/// counter.
static bool stunRemovalBlocked(Server_Game *game,
                               const rules::CardScriptLibrary &library,
                               const Server_Card *card,
                               const Server_Player *cardController)
{
    serverrules::BoardEvalScope evalScope(game, library);
    for (Server_AbstractPlayer *each : game->getPlayers()) {
        auto *holderPlayer = qobject_cast<Server_Player *>(each);
        Server_CardZone *table =
            (holderPlayer && !holderPlayer->getConceded()) ? holderPlayer->getZones().value(ZoneNames::TABLE) : nullptr;
        for (const Server_Card *holder : table ? table->getCards() : QList<Server_Card *>()) {
            if (holder->getFaceDown() || holder->isOfferedTrigger() || !serverrules::exists(holder)) {
                continue;
            }
            const rules::CardFace *face = serverrules::faceOf(library, holder);
            for (const rules::ScriptAbility &line : face ? face->replacements : QList<rules::ScriptAbility>()) {
                const rules::ReplacementSpec spec = rules::cachedReplacementSpec(*face, line);
                if (spec.kind != rules::ReplacementSpec::StunRemovalPrevention) {
                    continue;
                }
                if (spec.stunRemovalBlock.condition.conditional &&
                    serverrules::gateConditionHolds(game, library, spec.stunRemovalBlock.condition, *face, holderPlayer,
                                                    holder) != rules::Match::Yes) {
                    continue;
                }
                const rules::CardFacts facts =
                    serverrules::factsOf(library, card, holderPlayer == cardController, card == holder,
                                         holder->getParentCard() == card, holder);
                if (spec.stunRemovalBlock.validCard.matches(facts) == rules::Match::Yes) {
                    return true;
                }
            }
        }
    }
    return false;
}

void Server_Game::holdUntapRestricted()
{
    if (!automateCardEffects || !gameStarted) {
        return;
    }
    const rules::CardScriptLibrary *library = room->getServer()->getCardScriptLibrary();
    if (!library) {
        return;
    }
    GameEventStorage ges;
    // A mana ability marked these permanents to return to their owner's hand as their controller untaps (Undiscovered
    // Paradise): a turn-based action of the untap step (CR 502.3), so they leave instead of untapping.
    if (auto *active = qobject_cast<Server_Player *>(getPlayers().value(activePlayer, nullptr))) {
        Server_CardZone *activeTable = active->getZones().value(ZoneNames::TABLE);
        QList<Server_Card *> marked;
        for (Server_Card *card : activeTable ? activeTable->getCards() : QList<Server_Card *>()) {
            // One that is still phased out doesn't exist for this step (CR 702.26): it stays and keeps its mark.
            if (card->getReturnAtUntap() && serverrules::exists(card)) {
                marked.append(card);
            }
        }
        for (Server_Card *card : marked) {
            card->setReturnAtUntap(false);
            Server_Player *owner = effectsupport::cardOwner(this, card, active);
            if (owner) {
                // The owner may be another player: this move is allowed to reach their hand.
                effectsupport::leaveBattlefield(ges, active, owner, {card}, QString(ZoneNames::HAND), 0);
            }
        }
    }
    // OPT-ATTACK-COST: an exerted permanent skips its controller's next untap step; the mark is spent here.
    if (auto *active = qobject_cast<Server_Player *>(getPlayers().value(activePlayer, nullptr))) {
        Server_CardZone *activeTable = active->getZones().value(ZoneNames::TABLE);
        for (Server_Card *card : activeTable ? activeTable->getCards() : QList<Server_Card *>()) {
            if (!card->getExerted()) {
                continue;
            }
            card->setExerted(false);
            if (!card->getDoesntUntap()) {
                active->setCardAttrHelper(ges, activePlayer, ZoneNames::TABLE, card->getId(), AttrDoesntUntap,
                                          QStringLiteral("1"));
                rules->untapHolds.append({activePlayer, card->getId()});
            }
        }
    }
    // CR 122.1d: a tapped permanent with a stun counter doesn't untap; it loses one stun counter instead.
    if (auto *active = qobject_cast<Server_Player *>(getPlayers().value(activePlayer, nullptr))) {
        Server_CardZone *activeTable = active->getZones().value(ZoneNames::TABLE);
        for (Server_Card *card : activeTable ? activeTable->getCards() : QList<Server_Card *>()) {
            const int stun = card->getCounter(Server_Card::canonicalCounterId(QStringLiteral("stun")));
            if (stun <= 0 || !card->getTapped() || !serverrules::exists(card)) {
                continue;
            }
            if (!card->getDoesntUntap()) {
                active->setCardAttrHelper(ges, activePlayer, ZoneNames::TABLE, card->getId(), AttrDoesntUntap,
                                          QStringLiteral("1"));
                rules->untapHolds.append({activePlayer, card->getId()});
            }
            if (stunRemovalBlocked(this, *library, card, active)) {
                continue; // the stun counter can't be removed: the permanent stays tapped and keeps it
            }
            (void)effecthandlers::removeCounters(ges, active, activeTable, card, QStringLiteral("stun"), 1);
        }
    }
    for (const auto &[ownerId, cardId] : effectsupport::untapRestrictedCards(this, *library, activePlayer)) {
        Server_AbstractPlayer *owner = getPlayers().value(ownerId, nullptr);
        Server_CardZone *table = owner ? owner->getZones().value(ZoneNames::TABLE) : nullptr;
        Server_Card *card = table ? table->getCard(cardId) : nullptr;
        if (!card || card->getDoesntUntap()) {
            continue;
        }
        owner->setCardAttrHelper(ges, ownerId, ZoneNames::TABLE, cardId, AttrDoesntUntap, QStringLiteral("1"));
        rules->untapHolds.append({ownerId, cardId});
    }
    // UNTAP-HOLD: `AddHiddenKeyword$ This card doesn't untap during your next untap step.` (printed, or hosted by an
    // Effect: Exhaustion, Imaginary Threats, Icebreaker Kraken) holds the active player's matching permanents for this
    // untap step. The hold is released after the step like the replacement holds above, so it lasts exactly one step
    // and expires with the Effect's own duration.
    if (auto *active = qobject_cast<Server_Player *>(getPlayers().value(activePlayer, nullptr))) {
        Server_CardZone *activeTable = active->getZones().value(ZoneNames::TABLE);
        QList<Server_Card *> held;
        if (activeTable) {
            serverrules::BoardEvalScope evalScope(this, *library);
            // Cheap pre-scan: without a single hold line on the board no permanent is walked.
            bool anyHold = false;
            const auto holds = [&anyHold](const rules::ScriptAbility &line, const QMap<QString, QString> &svars) {
                anyHold = anyHold || rules::UntapHoldStatic::parse(line, svars).present;
            };
            for (const auto &[holderPlayer, holder] : serverrules::permanentsInPlay(this)) {
                const rules::CardFace *printed =
                    holder->getFaceDown() ? nullptr : serverrules::printedFaceOf(*library, holder);
                for (const rules::ScriptAbility &line : printed ? printed->statics : QList<rules::ScriptAbility>()) {
                    holds(line, printed->svars);
                }
            }
            for (const serverrules::EffectStaticSource &effect : serverrules::effectStaticSources(this, *library)) {
                if (effect.face) {
                    holds(effect.ability, effect.face->svars);
                }
            }
            if (anyHold) {
                for (Server_Card *card : activeTable->getCards()) {
                    if (!card->getTapped() || card->getFaceDown() || card->isOfferedTrigger() ||
                        !serverrules::exists(card) || card->getDoesntUntap()) {
                        continue;
                    }
                    ContinuousWalk walk(this, *library, card);
                    bool hold = false;
                    walk.forEach([&](const ContinuousStatic &line) {
                        if (hold) {
                            return;
                        }
                        const rules::UntapHoldStatic spec =
                            rules::UntapHoldStatic::parse(*line.ability, line.face->svars);
                        if (!spec.isSupported()) {
                            return;
                        }
                        if (spec.condition.conditional && walk.gate(line, spec.condition) != rules::Match::Yes) {
                            return;
                        }
                        hold = walk.affects(line, spec.affected) == rules::Match::Yes;
                    });
                    if (hold) {
                        held.append(card);
                    }
                }
            }
        }
        for (Server_Card *card : held) {
            active->setCardAttrHelper(ges, activePlayer, ZoneNames::TABLE, card->getId(), AttrDoesntUntap,
                                      QStringLiteral("1"));
            rules->untapHolds.append({activePlayer, card->getId()});
        }
    }
    // REPL-UNTAP-COUNTER: a permanent whose untap a line replaces with taking counters off stays tapped and loses
    // them; with the untap-if-removed tail it untaps when at least one came off.
    if (auto *active = qobject_cast<Server_Player *>(getPlayers().value(activePlayer, nullptr))) {
        Server_CardZone *activeTable = active->getZones().value(ZoneNames::TABLE);
        for (const effectsupport::UntapCounterTake &take :
             effectsupport::untapCounterTakes(this, *library, activePlayer)) {
            Server_Card *card = activeTable ? activeTable->getCard(take.cardId) : nullptr;
            if (!card || card->getDoesntUntap()) {
                continue; // already held (exert, stun, static or effect hold): it doesn't untap, so nothing is replaced
            }
            const int counterId = card->counterIdForType(take.counterType);
            const int have = counterId >= 0 ? card->getCounter(counterId) : 0;
            const int removed = take.amount == 0 ? have : qMin(have, take.amount);
            if (removed > 0) {
                (void)effecthandlers::removeCounters(ges, active, activeTable, card, take.counterType, removed);
            }
            if (take.untapIfRemoved && removed > 0) {
                continue;
            }
            active->setCardAttrHelper(ges, activePlayer, ZoneNames::TABLE, card->getId(), AttrDoesntUntap,
                                      QStringLiteral("1"));
            rules->untapHolds.append({activePlayer, card->getId()});
        }
    }
    // PLAYER-UNTAP-ADJUST: `AddKeyword$ UntapAdjust:<sel>:<n>` on a player. When more than <n> matching permanents
    // of the active player are tapped, all of them are held through the step; that player untaps the <n> they
    // choose by hand (the choice is theirs, so the server does not pick).
    {
        serverrules::BoardEvalScope evalScope(this, *library);
        const QList<Server_Player *> players = serverrules::livePlayers(this);
        Server_Player *active = qobject_cast<Server_Player *>(getPlayers().value(activePlayer, nullptr));
        Server_CardZone *activeTable =
            (active && !active->getConceded()) ? active->getZones().value(ZoneNames::TABLE) : nullptr;
        for (Server_Player *holderPlayer : activeTable ? players : QList<Server_Player *>()) {
            Server_CardZone *table = holderPlayer->getZones().value(ZoneNames::TABLE);
            for (const Server_Card *holder : table ? table->getCards() : QList<Server_Card *>()) {
                if (holder->getFaceDown() || holder->isOfferedTrigger() || !serverrules::exists(holder)) {
                    continue;
                }
                const rules::CardFace *printed = serverrules::printedFaceOf(*library, holder);
                if (!printed || printed->statics.isEmpty()) {
                    continue;
                }
                const rules::CardFace *face = serverrules::faceOf(*library, holder);
                for (const rules::ScriptAbility &line : face ? face->statics : QList<rules::ScriptAbility>()) {
                    const rules::PlayerUntapAdjust spec = rules::PlayerUntapAdjust::parse(line);
                    if (!spec.supported() || !spec.appliesTo(holderPlayer == active)) {
                        continue;
                    }
                    if (spec.condition.conditional) {
                        if (!spec.condition.measurable(face->svars)) {
                            continue;
                        }
                        rules::BoardView board =
                            serverrules::buildBoard(players, *library, holderPlayer, holder,
                                                    serverrules::anyTypeChangingStatic(players, *library));
                        board.yourTurn = activePlayer == holderPlayer->getPlayerId();
                        if (spec.condition.evaluate(spec.condition.measure(board, face->svars)) != rules::Match::Yes) {
                            continue;
                        }
                    }
                    QList<Server_Card *> held;
                    for (Server_Card *card : activeTable->getCards()) {
                        if (!card->getTapped() || card->getFaceDown() || card->isOfferedTrigger() ||
                            !serverrules::exists(card)) {
                            continue;
                        }
                        const rules::CardFacts facts =
                            serverrules::factsOf(*library, card, holderPlayer == active, card == holder,
                                                 holder->getParentCard() == card, holder);
                        if (spec.valid.matches(facts) == rules::Match::Yes) {
                            held.append(card);
                        }
                    }
                    if (held.size() <= spec.limit) {
                        continue;
                    }
                    for (Server_Card *card : held) {
                        if (card->getDoesntUntap()) {
                            continue;
                        }
                        active->setCardAttrHelper(ges, activePlayer, ZoneNames::TABLE, card->getId(), AttrDoesntUntap,
                                                  QStringLiteral("1"));
                        rules->untapHolds.append({activePlayer, card->getId()});
                    }
                }
            }
        }
    }
    // OPTIONAL-UNTAP: a tapped permanent that "may choose not to untap" is held through the step like the ones above
    // and its controller is asked afterwards; one already held (Time Vault style, exert, stun) is left alone.
    rules->optionalUntapAsk.clear();
    if (auto *active = qobject_cast<Server_Player *>(getPlayers().value(activePlayer, nullptr))) {
        Server_CardZone *activeTable = active->getZones().value(ZoneNames::TABLE);
        for (Server_Card *card : activeTable ? activeTable->getCards() : QList<Server_Card *>()) {
            if (!card->getTapped() || card->getFaceDown() || card->isOfferedTrigger() || !serverrules::exists(card) ||
                card->getDoesntUntap()) {
                continue;
            }
            // The text box is cheap to read; faceOf also looks for ability loss (Layer 6), which walks the whole board,
            // so only a card with the keyword asks for it.
            const auto mayStayTapped = [](const rules::CardFace *face) {
                return face && face->keywords.contains(
                                   QStringLiteral("You may choose not to untap CARDNAME during your untap step."));
            };
            if (!mayStayTapped(serverrules::textBoxFaceOf(*library, card)) ||
                !mayStayTapped(serverrules::faceOf(*library, card))) {
                continue;
            }
            active->setCardAttrHelper(ges, activePlayer, ZoneNames::TABLE, card->getId(), AttrDoesntUntap,
                                      QStringLiteral("1"));
            rules->untapHolds.append({activePlayer, card->getId()});
            rules->optionalUntapAsk.append(card->getId());
        }
    }
    ges.sendToGame(this);
}

namespace
{
/// KW-OPENING-HAND: what a MayEffectFromOpeningHand keyword line asks of the owner.
struct OpeningHandForm
{
    enum Kind
    {
        Unreadable,
        Begin,    ///< the Leyline form: begin the game on the battlefield
        NotFirst, ///< !PlayFirst, then a counter on it and a mandatory exile of one card from the hand (Gemstone)
    } kind = Unreadable;
    QString counterType;
    int counterNum = 0;
};

OpeningHandForm readOpeningHandForm(const rules::CardFace &face, const QString &line)
{
    OpeningHandForm form;
    const QString condition = line.section(QLatin1Char(':'), 2);
    const bool notFirst = condition == QLatin1String("!PlayFirst");
    if (!condition.isEmpty() && !notFirst) {
        return form;
    }
    const rules::ScriptAbility effect =
        rules::ScriptAbility::parse(face.svars.value(line.section(QLatin1Char(':'), 1, 1)));
    if (!effect.isValid() || effect.api != QLatin1String("ChangeZone") ||
        rules::GameLinkSpec(effect).destination().trimmed() != QLatin1String("Battlefield") ||
        rules::GameLinkSpec(effect).origin().trimmed() != QLatin1String("Hand")) {
        return form;
    }
    const QString next = rules::GameLinkSpec(effect).subAbility().trimmed();
    if (!notFirst) {
        if (next.isEmpty()) {
            form.kind = OpeningHandForm::Begin;
        }
        return form;
    }
    if (rules::GameLinkSpec(effect).defined().trimmed() != QLatin1String("Self") || next.isEmpty()) {
        return form;
    }
    const rules::ScriptAbility put = rules::ScriptAbility::parse(face.svars.value(next));
    bool numOk = false;
    const int num = rules::GameLinkSpec(put).counterNum().trimmed().toInt(&numOk);
    const QString type = rules::GameLinkSpec(put).counterType().trimmed();
    const QString exileName = rules::GameLinkSpec(put).subAbility().trimmed();
    if (!put.isValid() || put.api != QLatin1String("PutCounter") ||
        rules::GameLinkSpec(put).defined().trimmed() != QLatin1String("Self") || !numOk || num < 1 || type.isEmpty() ||
        exileName.isEmpty()) {
        return form;
    }
    const rules::ScriptAbility exile = rules::ScriptAbility::parse(face.svars.value(exileName));
    if (!exile.isValid() || exile.api != QLatin1String("ChangeZone") ||
        rules::GameLinkSpec(exile).origin().trimmed() != QLatin1String("Hand") ||
        rules::GameLinkSpec(exile).destination().trimmed() != QLatin1String("Exile") ||
        rules::GameLinkSpec(exile).changeNum().trimmed() != QLatin1String("1") ||
        rules::GameLinkSpec(exile).mandatory().trimmed() != QLatin1String("True") ||
        rules::GameLinkSpec(exile).hasSubAbility() || rules::GameLinkSpec(exile).hasDefined()) {
        return form;
    }
    form.kind = OpeningHandForm::NotFirst;
    form.counterType = type;
    form.counterNum = num;
    return form;
}
} // namespace

QList<QPair<int, int>> Server_Game::openingHandAsksForOwner(int ownerId) const
{
    QList<QPair<int, int>> asks;
    const rules::CardScriptLibrary *library =
        room && room->getServer() ? room->getServer()->getCardScriptLibrary() : nullptr;
    const Server_AbstractPlayer *owner = getPlayers().value(ownerId, nullptr);
    const Server_CardZone *hand = owner ? owner->getZones().value(ZoneNames::HAND, nullptr) : nullptr;
    if (!library || !owner || !hand) {
        return asks;
    }
    const QSet<int> openingHandCards = rules->keptHandCardIds.value(ownerId);
    for (const Server_Card *card : hand->getCards()) {
        if (!openingHandCards.contains(card->getId())) {
            continue; // not in the hand this player kept: a later draw does not count as an opening-hand card
        }
        const rules::CardFace *face = serverrules::faceOf(*library, card);
        for (const QString &line : face ? face->keywords : QStringList()) {
            if (!line.startsWith(QLatin1String("MayEffectFromOpeningHand:"))) {
                continue;
            }
            // The Leyline form ("you may begin the game with it on the battlefield") and Gemstone Caverns' form
            // (not for the starting player, CR 103.8; a counter on it, then exile a card from the hand). Other
            // forms (reveal it, an effect at the first upkeep) stay manual.
            const OpeningHandForm form = readOpeningHandForm(*face, line);
            if (form.kind == OpeningHandForm::Unreadable) {
                gaplog::noteResolveGap(this, QStringLiteral("manual:opening-hand-effect"), card->getName(), {}, {},
                                       QStringLiteral("only the begin-on-the-battlefield form is automated"));
            } else if (form.kind != OpeningHandForm::NotFirst || ownerId != startingPlayerId) {
                asks.append({ownerId, card->getId()});
            }
            break;
        }
    }
    return asks;
}

void Server_Game::offerOpeningHandEffects(GameEventStorage &ges)
{
    if (rules->openingHandOffered || !gameStarted) {
        return;
    }
    rules->openingHandOffered = true;
    if (!automateCardEffects || startingPlayerId < 0) {
        return;
    }
    const rules::CardScriptLibrary *library = room->getServer()->getCardScriptLibrary();
    if (!library) {
        return;
    }
    // CR 103.6a: starting with the fixed starting player and going in turn order.
    const int startingPlayer = startingPlayerId;
    QList<int> order = seatOrder;
    if (turnOrderReversed) {
        std::reverse(order.begin(), order.end());
    }
    const int startAt = order.indexOf(startingPlayer);
    if (startAt > 0) {
        std::rotate(order.begin(), order.begin() + startAt, order.end());
    }
    for (const int ownerId : order) {
        Server_AbstractPlayer *owner = getPlayers().value(ownerId, nullptr);
        // The pre-game forms that run before the opening hand is drawn (a reveal from the deck, a choice made
        // before the draw, a starting hand size) are not automated: on record rather than silent.
        for (const char *zoneName : {ZoneNames::DECK, ZoneNames::COMMAND, ZoneNames::HAND, ZoneNames::SIDEBOARD}) {
            Server_CardZone *pregame = owner ? owner->getZones().value(zoneName, nullptr) : nullptr;
            for (Server_Card *card : pregame ? pregame->getCards() : QList<Server_Card *>()) {
                const rules::CardFace *face = serverrules::faceOf(*library, card);
                for (const QString &line : face ? face->keywords : QStringList()) {
                    const bool deckEffect = line.startsWith(QLatin1String("MayEffectFromOpeningDeck:"));
                    const bool preDraw = line.startsWith(QLatin1String("Before drawing your opening hand"));
                    const bool handSize = line.startsWith(QLatin1String("Your starting hand size is"));
                    if (deckEffect || preDraw || handSize) {
                        gaplog::noteResolveGap(this,
                                               deckEffect ? QStringLiteral("manual:opening-deck-effect")
                                               : preDraw  ? QStringLiteral("manual:pre-draw-choice")
                                                          : QStringLiteral("manual:starting-hand-size"),
                                               card->getName(), {}, {},
                                               QStringLiteral("the pre-game step is not automated"));
                    }
                }
            }
        }
        for (const QPair<int, int> &ask : openingHandAsksForOwner(ownerId)) {
            rules->openingHandAsk.append(ask);
        }
    }
    askOpeningHand(ges);
}

void Server_Game::askOpeningHand(GameEventStorage &ges)
{
    while (!rules->openingHandAsk.isEmpty() && !rules->pendingResolve) {
        // One question for all of a player's cards: a question for each would tell the others how many there are.
        const int ownerId = rules->openingHandAsk.first().first;
        auto *owner = qobject_cast<Server_Player *>(getPlayers().value(ownerId, nullptr));
        Server_CardZone *hand = owner ? owner->getZones().value(ZoneNames::HAND) : nullptr;
        QList<Server_Card *> cards;
        if (rules->openingHandAsk.first().second < 0) {
            // A Gemstone Caverns that came in: the mandatory exile of one card from the hand.
            rules->openingHandAsk.removeFirst();
            if (owner && !owner->getConceded() && hand && !hand->getCards().isEmpty()) {
                openOpeningHandExile(owner, hand, ges);
                return;
            }
            continue;
        }
        while (!rules->openingHandAsk.isEmpty() && rules->openingHandAsk.first().first == ownerId &&
               rules->openingHandAsk.first().second >= 0) {
            const int cardId = rules->openingHandAsk.takeFirst().second;
            if (Server_Card *card = hand ? hand->getCard(cardId) : nullptr) {
                cards.append(card);
            }
        }
        if (cards.isEmpty() || owner->getConceded()) {
            continue;
        }
        PendingResolve pending;
        pending.promptId = newPromptId();
        pending.casterId = ownerId;
        pending.responderId = ownerId;
        if (cards.size() == 1) {
            pending.cardId = cards.first()->getId();
            pending.cardName = cards.first()->getName();
        } else {
            pending.cardName = QStringLiteral("Opening hand");
        }
        pending.openingHand = true;
        pending.deadline = promptDeadline();
        pending.spec.kind = PromptSpec::PickCards;
        pending.spec.responderId = ownerId;
        pending.spec.min = 0;
        pending.spec.max = int(cards.size());
        pending.spec.text = QStringLiteral("Choose any cards from your opening hand to begin the game with on the "
                                           "battlefield. The others stay in your hand.");
        // The cards are in a hand: the others only learn that this player is deciding.
        pending.spec.hidesSource = true;
        pending.spec.hidesAmounts = true;
        for (const Server_Card *card : cards) {
            PromptOption option;
            option.key = effectsupport::cardOptionKey(card);
            option.label = card->getName();
            option.playerId = ownerId;
            option.zoneName = ZoneNames::HAND;
            option.cardId = card->getId();
            pending.spec.options.append(option);
        }
        openPrompt(pending, ges);
        return;
    }
}

void Server_Game::openOpeningHandExile(Server_Player *owner, Server_CardZone *hand, GameEventStorage &ges)
{
    PendingResolve pending;
    pending.promptId = newPromptId();
    pending.casterId = owner->getPlayerId();
    pending.responderId = owner->getPlayerId();
    pending.cardName = QStringLiteral("Opening hand");
    pending.openingHand = true;
    pending.openingHandExile = true;
    pending.deadline = promptDeadline();
    pending.spec.kind = PromptSpec::PickCards;
    pending.spec.responderId = owner->getPlayerId();
    pending.spec.min = 1;
    pending.spec.max = 1;
    pending.spec.text = QStringLiteral("Exile a card from your hand.");
    // The cards are in a hand: the others only learn that this player is deciding.
    pending.spec.hidesSource = true;
    pending.spec.hidesAmounts = true;
    for (const Server_Card *card : hand->getCards()) {
        PromptOption option;
        option.key = effectsupport::cardOptionKey(card);
        option.label = card->getName();
        option.playerId = owner->getPlayerId();
        option.zoneName = ZoneNames::HAND;
        option.cardId = card->getId();
        pending.spec.options.append(option);
    }
    openPrompt(pending, ges);
}

void Server_Game::exileFromOpeningHand(int ownerId, const QString &key, GameEventStorage &ges)
{
    auto *owner = qobject_cast<Server_Player *>(getPlayers().value(ownerId, nullptr));
    Server_CardZone *hand = owner ? owner->getZones().value(ZoneNames::HAND) : nullptr;
    Server_CardZone *exile = owner ? owner->getZones().value(ZoneNames::EXILE) : nullptr;
    if (!hand || !exile || owner->getConceded()) {
        return;
    }
    if (const Server_Card *card = effectsupport::cardOfOptionKey(this, key, ZoneNames::HAND)) {
        CardToMove move;
        move.set_card_id(card->getId());
        owner->moveCard(ges, hand, {&move}, exile, 0, 0);
    }
}

Response::ResponseCode
Server_Game::answerOpeningHand(const PendingResolve &pending, const QStringList &keys, GameEventStorage &ges)
{
    closePrompt(Event_PromptClosed::ANSWERED, QString(), ges);
    if (pending.openingHandExile) {
        // Mandatory: the pick is one card from the hand; an empty answer is not an answer.
        const QString key = !keys.isEmpty()                  ? keys.first()
                            : pending.spec.options.isEmpty() ? QString()
                                                             : pending.spec.options.first().key;
        exileFromOpeningHand(pending.casterId, key, ges);
        askOpeningHand(ges);
        return Response::RespOk;
    }
    auto *owner = qobject_cast<Server_Player *>(getPlayers().value(pending.casterId, nullptr));
    Server_CardZone *hand = owner ? owner->getZones().value(ZoneNames::HAND) : nullptr;
    Server_CardZone *table = owner ? owner->getZones().value(ZoneNames::TABLE) : nullptr;
    if (!hand || !table) {
        return Response::RespOk;
    }
    const rules::CardScriptLibrary *library = room->getServer()->getCardScriptLibrary();
    QList<CardToMove> moves;
    QList<OpeningHandForm> forms; ///< the Gemstone form of each, in the same order (a counter, then an exile)
    QStringList names;            ///< and the name of each
    for (const QString &key : keys) {
        if (const Server_Card *card = effectsupport::cardOfOptionKey(this, key, ZoneNames::HAND)) {
            CardToMove move;
            move.set_card_id(card->getId());
            moves.append(move);
            OpeningHandForm form;
            const rules::CardFace *face = library ? serverrules::faceOf(*library, card) : nullptr;
            for (const QString &line : face ? face->keywords : QStringList()) {
                if (line.startsWith(QLatin1String("MayEffectFromOpeningHand:"))) {
                    form = readOpeningHandForm(*face, line);
                    break;
                }
            }
            forms.append(form);
            names.append(card->getName());
        }
    }
    QList<const CardToMove *> chosen;
    for (const CardToMove &move : std::as_const(moves)) {
        chosen.append(&move);
    }
    if (!chosen.isEmpty()) {
        QSet<int> before;
        for (const Server_Card *c : table->getCards()) {
            before.insert(c->getId());
        }
        owner->moveCard(ges, hand, chosen, table, 0, 0);
        // The Gemstone form: the counter goes on each as it enters, then each makes the owner exile a card.
        const QList<Server_Card *> now = table->getCards();
        QList<Server_Card *> arrived;
        for (Server_Card *c : now) {
            if (!before.contains(c->getId())) {
                arrived.append(c);
            }
        }
        QList<std::pair<int, int>> exiles;
        for (int i = 0; i < int(forms.size()); ++i) {
            const OpeningHandForm &form = forms.at(i);
            if (form.kind != OpeningHandForm::NotFirst) {
                continue;
            }
            // Lines the card that arrived up with the one chosen by its name (copies of a name are alike).
            Server_Card *landed = nullptr;
            for (int j = 0; j < arrived.size() && !landed; ++j) {
                if (arrived.at(j)->getName() == names.at(i)) {
                    landed = arrived.takeAt(j);
                }
            }
            if (!landed) {
                continue;
            }
            Event_SetCardCounter event;
            event.set_zone_name(ZoneNames::TABLE);
            event.set_card_id(landed->getId());
            if (landed->setCounterByType(form.counterType, form.counterNum, &event)) {
                ges.enqueueGameEvent(event, owner->getPlayerId());
            }
            exiles.append({owner->getPlayerId(), -1});
        }
        for (int i = int(exiles.size()) - 1; i >= 0; --i) {
            rules->openingHandAsk.prepend(exiles.at(i));
        }
        // Enter replacements and triggers run in processGameCommand; openDeferredEnterPrompt asks the next player.
    }
    return Response::RespOk;
}

void Server_Game::askOptionalUntaps(GameEventStorage &ges)
{
    if (!automateCardEffects || !gameStarted || rules->pendingResolve) {
        return;
    }
    auto *active = qobject_cast<Server_Player *>(getPlayers().value(activePlayer, nullptr));
    Server_CardZone *table = active ? active->getZones().value(ZoneNames::TABLE) : nullptr;
    while (table && !active->getConceded() && !rules->optionalUntapAsk.isEmpty()) {
        Server_Card *card = table->getCard(rules->optionalUntapAsk.takeFirst());
        if (!card || !card->getTapped() || !card->getDoesntUntap()) {
            continue; // gone, or it is no longer held
        }
        PendingResolve pending;
        pending.promptId = newPromptId();
        pending.casterId = activePlayer;
        pending.responderId = activePlayer;
        pending.cardId = card->getId();
        pending.cardName = card->getName();
        pending.optionalUntap = true;
        pending.deadline = promptDeadline();
        pending.spec =
            twoOptionPrompt(PromptSpec::PickMode, activePlayer, QStringLiteral("Untap %1?").arg(card->getName()),
                            QStringLiteral("untap"), QStringLiteral("keep"), QStringLiteral("Untap it"),
                            QStringLiteral("Keep it tapped"));
        pending.spec.min = 1;
        pending.spec.max = 1;
        openPrompt(pending, ges);
        return;
    }
}

void Server_Game::untapOptionalCard(const PendingResolve &pending, GameEventStorage &ges)
{
    auto *owner = qobject_cast<Server_Player *>(getPlayers().value(pending.casterId, nullptr));
    Server_CardZone *table = owner ? owner->getZones().value(ZoneNames::TABLE) : nullptr;
    Server_Card *card = table ? table->getCard(pending.cardId) : nullptr;
    if (!card || owner->getConceded() || !card->getTapped() || !card->getDoesntUntap()) {
        return;
    }
    owner->setCardAttrHelper(ges, pending.casterId, ZoneNames::TABLE, card->getId(), AttrDoesntUntap,
                             QStringLiteral("0"));
    owner->setCardAttrHelper(ges, pending.casterId, ZoneNames::TABLE, card->getId(), AttrTapped, QStringLiteral("0"));
    serverUntapKeptTapped.remove(card->getId());
    if (!card->getTapped()) {
        noteCardEvent(rules::TriggerSpec::Event::Untaps, card);
        offerTriggers(ges);
    }
}

Response::ResponseCode
Server_Game::answerOptionalUntap(const PendingResolve &pending, const QStringList &keys, GameEventStorage &ges)
{
    closePrompt(Event_PromptClosed::ANSWERED, QString(), ges);
    if (keys.isEmpty() || keys.first() != QLatin1String("keep")) {
        untapOptionalCard(pending, ges);
    }
    askOptionalUntaps(ges);
    return Response::RespOk;
}

void Server_Game::releaseUntapHolds()
{
    if (rules->untapHolds.isEmpty()) {
        return;
    }
    GameEventStorage ges;
    // OPTIONAL-UNTAP: the step is over with questions still open; no answer means the permanent untaps as usual, so
    // settle the open one and the queued ones before the holds are cleared (untapOptionalCard needs the hold).
    const QList<int> queued = rules->optionalUntapAsk;
    rules->optionalUntapAsk.clear();
    if (rules->pendingResolve && rules->pendingResolve->optionalUntap) {
        closePrompt(Event_PromptClosed::STALE, QStringLiteral("the untap step is over"), ges);
    }
    for (const int cardId : queued) {
        PendingResolve settle;
        settle.casterId = activePlayer;
        settle.cardId = cardId;
        untapOptionalCard(settle, ges);
    }
    for (const auto &[ownerId, cardId] : rules->untapHolds) {
        Server_AbstractPlayer *owner = getPlayers().value(ownerId, nullptr);
        Server_CardZone *table = owner ? owner->getZones().value(ZoneNames::TABLE) : nullptr;
        Server_Card *card = table ? table->getCard(cardId) : nullptr;
        if (card && card->getDoesntUntap()) {
            owner->setCardAttrHelper(ges, ownerId, ZoneNames::TABLE, cardId, AttrDoesntUntap, QStringLiteral("0"));
        }
    }
    rules->untapHolds.clear();
    ges.sendToGame(this);
}

void Server_Game::untapForOtherPlayerStatics()
{
    if (!automateCardEffects || !gameStarted) {
        return;
    }
    const rules::CardScriptLibrary *library = room->getServer()->getCardScriptLibrary();
    if (!library) {
        return;
    }
    const QList<Server_Player *> players = serverrules::livePlayers(this);
    // Collect first, then untap: an untap can raise triggers that change the board.
    QList<std::pair<Server_Player *, Server_Card *>> toUntap;
    {
        serverrules::BoardEvalScope evalScope(this, *library);
        // GRANT-STATIC: a granted UntapOtherPlayer line (an Aura's "enchanted land has ...") is the holder's own.
        const StaticGrants grants(this, *library);
        for (Server_Player *source : players) {
            if (source->getPlayerId() == activePlayer) {
                continue; // "each other player's untap step": not the source controller's own
            }
            const Server_CardZone *sourceTable = source->getZones().value(ZoneNames::TABLE);
            if (!sourceTable) {
                continue;
            }
            const auto untapMatching = [&](const rules::UntapOtherStatic &spec, const Server_Card *holder,
                                           const Server_Player *controller, const rules::CardFace *face) {
                // UNTAP-OTHER-GATE: an `IsPresent$` gate ("as long as CARDNAME has four quest counters") is judged on
                // the board now; a gate that doesn't provably hold untaps nothing.
                if (spec.condition.conditional &&
                    (!face || serverrules::gateConditionHolds(this, *library, spec.condition, *face, controller,
                                                              holder) != rules::Match::Yes)) {
                    return;
                }
                for (Server_Player *owner : players) {
                    const Server_CardZone *table = owner->getZones().value(ZoneNames::TABLE);
                    if (!table) {
                        continue;
                    }
                    for (Server_Card *card : table->getCards()) {
                        if (!card->getTapped() || card->getFaceDown() || card->isOfferedTrigger() ||
                            !serverrules::exists(card)) {
                            continue;
                        }
                        const rules::CardFacts facts =
                            serverrules::factsOf(*library, card, owner == source, card == holder, false, holder);
                        if (spec.valid.matches(facts) != rules::Match::Yes) {
                            continue;
                        }
                        const std::pair<Server_Player *, Server_Card *> entry{owner, card};
                        if (!toUntap.contains(entry)) {
                            toUntap.append(entry);
                        }
                    }
                }
            };
            for (const Server_Card *holder : sourceTable->getCards()) {
                if (holder->getFaceDown() || holder->isOfferedTrigger() || !serverrules::exists(holder)) {
                    continue;
                }
                if (const rules::CardFace *face = serverrules::faceOf(*library, holder)) {
                    for (const rules::ScriptAbility &ability : face->statics) {
                        const rules::UntapOtherStatic spec = rules::UntapOtherStatic::parse(ability);
                        if (spec.isSupported()) {
                            untapMatching(spec, holder, source, face);
                        }
                    }
                }
                for (const GrantedStatic &granted : grants.of(holder)) {
                    const rules::UntapOtherStatic spec = rules::UntapOtherStatic::parse(granted.ability);
                    if (spec.isSupported()) {
                        untapMatching(spec, holder, source, granted.face);
                    }
                }
            }
        }
        // An Effect (an emblem) may host the same static: "untap all permanents you control during each
        // opponent's untap step" (Teferi, Who Slows the Sunset).
        for (const serverrules::EffectStaticSource &effect : serverrules::effectStaticSources(this, *library)) {
            const rules::UntapOtherStatic spec = rules::UntapOtherStatic::parse(effect.ability);
            if (!effect.controller || !spec.isSupported() || effect.controller->getPlayerId() == activePlayer) {
                continue; // "each other player's untap step": not the source controller's own
            }
            if (spec.condition.conditional &&
                (!effect.face ||
                 serverrules::gateConditionHolds(this, *library, spec.condition, *effect.face, effect.controller,
                                                 effect.card) != rules::Match::Yes)) {
                continue; // the gate doesn't provably hold
            }
            for (Server_Player *owner : players) {
                const Server_CardZone *table = owner->getZones().value(ZoneNames::TABLE);
                if (!table) {
                    continue;
                }
                for (Server_Card *card : table->getCards()) {
                    if (!card->getTapped() || card->getFaceDown() || card->isOfferedTrigger() ||
                        !serverrules::exists(card)) {
                        continue;
                    }
                    rules::CardFacts facts = serverrules::factsOf(*library, card, owner == effect.controller,
                                                                  card == effect.card, false, effect.card);
                    serverrules::markRemembered(facts, effect, card);
                    if (spec.valid.matches(facts) != rules::Match::Yes) {
                        continue;
                    }
                    const std::pair<Server_Player *, Server_Card *> entry{owner, card};
                    if (!toUntap.contains(entry)) {
                        toUntap.append(entry);
                    }
                }
            }
        }
    }
    if (toUntap.isEmpty()) {
        return;
    }
    GameEventStorage ges;
    for (const auto &[owner, card] : toUntap) {
        if (!card->getTapped()) {
            continue;
        }
        owner->setCardAttrHelper(ges, owner->getPlayerId(), ZoneNames::TABLE, card->getId(), AttrTapped,
                                 QStringLiteral("0"));
        noteCardEvent(rules::TriggerSpec::Event::Untaps, card);
    }
    offerTriggers(ges); // #2013: as untapActivePlayer; the turn's command would clear them unoffered
    flushRulesState(ges);
    ges.sendToGame(this);
}

void Server_Game::beginCombatAdvance()
{
    if (!rules->combatAdvance) {
        rules->combatAdvance = combatadvance::begin(this);
    }
}

void Server_Game::finishCombatAdvance()
{
    if (const auto advance = std::exchange(rules->combatAdvance, {})) {
        combatadvance::finish(this, *advance);
    }
}

void Server_Game::rewindStep(int phase,
                             int offeredPhases,
                             int stopsNotified,
                             const QList<PhaseSkipState> &phaseSkips,
                             GameEventStorage &ges)
{
    QMutexLocker locker(&gameMutex);

    activePhase = phase;
    rules->offeredPhasesThisTurn = offeredPhases;
    rules->stopsNotifiedThisTurn = stopsNotified;
    rules->heldHopPhase = -1; // nothing advances again by itself after an undo
    restorePhaseSkips(phaseSkips);
    Event_SetActivePhase event;
    event.set_phase(activePhase);
    ges.enqueueGameEvent(event, -1);
}

QList<PhaseSkipState> Server_Game::phaseSkipsSnapshot() const
{
    QList<PhaseSkipState> entries;
    for (const RulesState::PhaseSkipEntry &entry : rules->phaseSkips) {
        entries.append({entry.id, entry.playerId, entry.phaseMask, int(entry.span), entry.live, entry.used});
    }
    return entries;
}

void Server_Game::restorePhaseSkips(const QList<PhaseSkipState> &entries)
{
    rules->phaseSkips.clear();
    for (const PhaseSkipState &state : entries) {
        RulesState::PhaseSkipEntry entry;
        entry.id = state.id;
        entry.playerId = state.playerId;
        entry.phaseMask = state.phaseMask;
        entry.span = PhaseSkipSpan(state.span);
        entry.live = state.live;
        entry.used = state.used;
        rules->phaseSkips.append(entry);
    }
}

QString Server_Game::stepBookkeepingDigest() const
{
    QStringList parts;
    parts << QString::number(rules->extraPhaseQueue.size()) << QString::number(rules->extraPhasesDirty)
          << QString::number(pendingTriggerEvents.size()) << QString::number(rules->pendingResolve.has_value())
          << QString::number(rules->resolvesRecorded) << QString::number(rules->monarchId)
          << QString::number(rules->initiativeId) << QString::number(rules->endStepHandled);
    for (const RulesState::PhaseSkipEntry &skip : rules->phaseSkips) {
        parts << QStringLiteral("s%1:%2:%3:%4").arg(skip.id).arg(skip.phaseMask).arg(skip.live).arg(skip.used);
    }
    for (const StackRef &ref : rules->stackOrder) {
        parts << QStringLiteral("t%1.%2").arg(ref.playerId).arg(ref.cardId);
    }
    return parts.join(QLatin1Char('|'));
}

namespace
{
/// BEGINPHASE-SKIP: the gate for steps and phases that begin by themselves. Like effectsupport::eventGate for
/// BeginPhaseEvent, except a permanent's "skip your draw step" line (rules::BeginPhaseSkip) is applied by
/// Server_Game::takePhaseSkip and so never blocks. Any other BeginPhase line still refuses and records a gap.
bool beginPhaseAllowed(Server_Game *game, const rules::CardScriptLibrary &library, const QString &site)
{
    const auto refuse = [&](const Server_Card *holder) {
        if (!gaplog::QuietProbe::active()) {
            gaplog::noteResolveGap(
                game, QStringLiteral("refused:replacement"), holder->getName(), {}, QStringLiteral("BeginPhase"),
                QStringLiteral("%1 changes how this happens; resolve it by hand").arg(holder->getName()), site);
        }
        return false;
    };
    serverrules::BoardEvalScope evalScope(game, library);
    for (const auto &[p, permanent] : serverrules::permanentsInPlay(game)) {
        if (permanent->getFaceDown()) {
            continue;
        }
        const rules::CardFace *printed = serverrules::textBoxFaceOf(library, permanent);
        if (!printed || printed->replacements.isEmpty()) {
            continue;
        }
        const rules::CardFace *face = serverrules::faceOf(library, permanent);
        for (const rules::ScriptAbility &r : face ? face->replacements : QList<rules::ScriptAbility>()) {
            const rules::ReplacementSpec spec = rules::cachedReplacementSpec(*face, r);
            if ((spec.events & rules::ReplacementSpec::BeginPhaseEvent) && !spec.selfOnly &&
                spec.kind == rules::ReplacementSpec::Unsupported && !rules::BeginPhaseSkip::parse(r).supported &&
                !rules::BeginPhaseOptional::parse(r, *face).supported) {
                return refuse(permanent);
            }
        }
    }
    for (const serverrules::EffectReplacementSource &source : serverrules::effectReplacementSources(game, library)) {
        for (const rules::ScriptAbility &r : source.lines) {
            const rules::ReplacementSpec spec = rules::cachedReplacementSpec(*source.face, r);
            if ((spec.events & rules::ReplacementSpec::BeginPhaseEvent) && !spec.selfOnly && !spec.isApplied() &&
                !spec.isInert()) {
                return refuse(source.card);
            }
        }
    }
    return true;
}
} // namespace

void Server_Game::setActivePhase(int newPhase, bool turnChange)
{
    QMutexLocker locker(&gameMutex);

    const int requestedPhase = newPhase;
    bool beginPhaseAllowed = true;
    if (automateCardEffects && gameStarted && newPhase != activePhase) {
        if (const rules::CardScriptLibrary *library =
                room && room->getServer() ? room->getServer()->getCardScriptLibrary() : nullptr) {
            beginPhaseAllowed = ::beginPhaseAllowed(this, *library, QStringLiteral("setActivePhase"));
        }
    }
    if (beginPhaseAllowed) {
        newPhase = redirectPhase(newPhase);
    }

    removeArrows(newPhase);
    // CR 511: what is due at the end of combat is done at the beginning of that step. A jump out of combat past the
    // step still has it happen, and before combat::reset forgets the combat so the triggers see it. So does a combat
    // nobody attacked in (CR 508.8), but not going back from its beginning.
    if ((activePhase >= combat::FIRST_PHASE && activePhase < combat::LAST_PHASE &&
         (newPhase < combat::FIRST_PHASE || newPhase > combat::LAST_PHASE)) ||
        (activePhase == combat::FIRST_PHASE - 1 && (newPhase > combat::LAST_PHASE || turnChange))) {
        runDuties(DutyMoment::EndOfCombat);
    }
    if ((rules->combatState.isActive() ||
         (getAutomateCardEffects() && activePhase >= combat::FIRST_PHASE && activePhase <= combat::LAST_PHASE)) &&
        (newPhase < combat::FIRST_PHASE || newPhase > combat::LAST_PHASE)) {
        // Combat lives from declare attackers to end of combat; leaving that window forgets it. With automation an
        // attacking flag set by hand goes too when the turn leaves the combat steps (not on the way in, where a flag
        // set by hand before combat is kept), so a later turn's gates (ActivationAfterBlockers$) never see it.
        GameEventStorage ges;
        combat::reset(this, ges);
        ges.sendToGame(this);
    }
    serverrules::expireEndOfCombatEffects(this, activePhase, newPhase);
    const int previousPhase = activePhase;
    // An extra copy of the step just left (the extra end step) sends a forward move back to the same number: the step
    // still ended and a new one begins, so it empties mana (CR 500.4) and starts its bookkeeping over like any change.
    const bool reenteredPhase = newPhase == previousPhase && requestedPhase > previousPhase;
    if (newPhase != previousPhase || reenteredPhase) {
        emptyManaPools(this);
    }
    if (reenteredPhase && previousPhase == END_PHASE) {
        rules->endStepHandled = false;
        for (EndStepDuty &duty : rules->endStepDuties) {
            duty.madeInEndStep = false; // made in the end step just over: it waits for this one
        }
    }
    activePhase = newPhase;
    // CR 722.1: a combat-only control starts as its player's begin combat step does and ends with the combat phase.
    if (gameStarted && !turnChange && newPhase != previousPhase) {
        const int beginCombat = combat::FIRST_PHASE - 1;
        const bool inCombat = newPhase >= beginCombat && newPhase <= combat::LAST_PHASE;
        const bool wasInCombat = previousPhase >= beginCombat && previousPhase <= combat::LAST_PHASE;
        // A combat phase begins when combat is entered from outside it (Beginning of Combat may have been skipped) or
        // when an extra combat phase follows the end of combat.
        const bool newCombat = inCombat && (!wasInCombat || newPhase <= previousPhase);
        const bool combatControlEnds =
            rules->turnControlCombatOnly && rules->turnControlledId >= 0 && (!inCombat || newCombat);
        const bool combatControlStarts = newCombat && (rules->turnControlledId < 0 || combatControlEnds) &&
                                         rules->pendingTurnControls.value(activePlayer).combatOnly;
        if (combatControlEnds || combatControlStarts) {
            GameEventStorage controlGes;
            if (combatControlEnds) {
                Event_GameLogNotice ended;
                ended.set_notice_type(Event_GameLogNotice::TURN_CONTROL_ENDED);
                ended.set_value(rules->turnControllerId);
                controlGes.enqueueGameEvent(ended, rules->turnControlledId);
                rules->turnControlledId = -1;
                rules->turnControllerId = -1;
                rules->turnControlCombatOnly = false;
            }
            if (combatControlStarts) {
                const RulesState::TurnControl control = rules->pendingTurnControls.take(activePlayer);
                if (control.controllerId >= 0 && control.controllerId != activePlayer) {
                    rules->turnControlledId = activePlayer;
                    rules->turnControllerId = control.controllerId;
                    rules->turnControlCombatOnly = true;
                    Event_GameLogNotice started;
                    started.set_notice_type(Event_GameLogNotice::TURN_CONTROL_STARTED);
                    started.set_value(control.controllerId);
                    controlGes.enqueueGameEvent(started, activePlayer);
                }
            }
            rewindResyncPending = true;
            controlGes.sendToGame(this);
        }
    }
    if (turnChange) {
        rules->mainTwoEndedThisTurn = false;
    } else if (previousPhase == 9 && newPhase != 9) {
        rules->mainTwoEndedThisTurn = true;
    }
    // blockedSinceUpkeep: a player's window runs from the end of their last upkeep (the upkeep trigger still reads
    // it), so their record is dropped as the upkeep step ends. A turn change has already made the incoming player
    // active, so the upkeep that ends is the outgoing one's.
    if (gameStarted && newPhase != previousPhase && previousPhase == 1 && newPhase != 1) {
        const int upkeepPlayer = turnChange ? rules->turnChange.outgoingPlayer : activePlayer;
        if (upkeepPlayer >= 0) {
            editTurnHistory().blockedSinceUpkeep.remove(upkeepPlayer);
            serverrules::invalidateActiveEvalCache(this);
        }
    }
    // The draw step's first card (`FirstCardInDrawStep$`): snapshot every player's draw count as it begins, so a draw
    // made earlier in the turn (an upkeep draw) does not hide the step's own first card.
    if (gameStarted && newPhase != previousPhase) {
        if (newPhase == 2) {
            auto &history = editTurnHistory();
            history.drawnAtDrawStepStart.clear();
            for (auto it = participants.constBegin(); it != participants.constEnd(); ++it) {
                history.drawnAtDrawStepStart.insert(it.key(), history.drawn.value(it.key(), 0));
            }
        } else if (previousPhase == 2) {
            editTurnHistory().drawnAtDrawStepStart.clear();
        }
    }
    // A combat begins at its beginning of combat step, or by a jump straight into the later combat steps.
    if (gameStarted && newPhase != previousPhase &&
        (newPhase == combat::FIRST_PHASE - 1 ||
         (newPhase >= combat::FIRST_PHASE && newPhase <= combat::LAST_PHASE &&
          (previousPhase < combat::FIRST_PHASE - 1 || previousPhase > combat::LAST_PHASE)))) {
        auto &history = editTurnHistory();
        ++history.combatsBegun;
        rules->combatSerial = ++rules->lastCombatSerial;
        QList<QPair<int, int>> &log = history.combatLog[activePlayer];
        log.append({rules->turnHistoryEpoch, history.combatsBegun});
        while (log.size() > 2) {
            log.removeFirst();
        }
    }
    if (previousPhase == 0 && newPhase != 0) {
        releaseUntapHolds(); // REPL-UNTAP: the untap step is over
    }

    Event_SetActivePhase event;
    event.set_phase(activePhase);
    sendGameEventContainer(prepareGameEvent(event, -1));
    if (rules->extraPhasesDirty) {
        flushRulesState();
    }

    // A static delayed trigger of the extra phase that just began applies before anything triggers off the step.
    if (const auto onStart = std::exchange(rules->startingExtraPhase, {});
        onStart && automateCardEffects && gameStarted) {
        onStart();
    }
    if (commanderRules && gameStarted && activePhase == END_PHASE && !rules->endStepHandled) {
        runEndStepHooks();
    }
    if (activePhase == combat::LAST_PHASE && previousPhase != combat::LAST_PHASE) {
        runDuties(DutyMoment::EndOfCombat); // the beginning of the end of combat step; its effects end with the phase
    }
    if (gameStarted && previousPhase < UPKEEP_PHASE && newPhase >= UPKEEP_PHASE) {
        GameEventStorage upkeepGes;
        sweepDurations({serverrules::DurationMoment::UpkeepStart, activePlayer, turnNumber}, upkeepGes); // R1
        upkeepGes.sendToGame(this);
    }
    if (gameStarted && previousPhase == UPKEEP_PHASE && newPhase > UPKEEP_PHASE) {
        GameEventStorage upkeepEndGes; // t8-836: "until the end of your next upkeep"
        sweepDurations({serverrules::DurationMoment::UpkeepEnd, activePlayer, turnNumber}, upkeepEndGes);
        upkeepEndGes.sendToGame(this);
    }
    if (activePhase == UPKEEP_PHASE && previousPhase != UPKEEP_PHASE) {
        runDuties(DutyMoment::Upkeep);
    }
    if (activePhase == END_PHASE) {
        runDuties(DutyMoment::EndStep, newPhase != previousPhase || reenteredPhase, reenteredPhase);
    }
    rules->turnHooks.runPhaseBegan(*this, previousPhase, newPhase);
    if (gameStarted && previousPhase != newPhase && activePhase == combat::DECLARE_ATTACKERS_PHASE) {
        GameEventStorage attackGes;
        combat::attackStepBegan(this, attackGes);
        attackGes.sendToGame(this);
    }
}

void Server_Game::autoPassSteps(GameEventStorage &ges, bool handDraw, bool combatConfirmed, bool turnStart)
{
    QMutexLocker locker(&gameMutex);

    if (!automateCardEffects || !gameStarted || activePlayer == -1 || undoentries::autoAdvanceHeld(this)) {
        return;
    }
    // Outside a command (nothing open) the pacing still records its steps; inside one it is a child of the command.
    undoentries::Scope pacing(this, undoentries::SYSTEM_ACTOR, QStringLiteral("Turn start"),
                              undoentries::ScopeKind::Pacing);
    struct PacingEnd
    {
        undoentries::Scope &scope;
        ~PacingEnd()
        {
            scope.finish();
        }
    } pacingEnd{pacing};
    const auto hasStop = [this](int phase) {
        for (auto it = rules->phaseStops.constBegin(); it != rules->phaseStops.constEnd(); ++it) {
            if ((it.value() & (1u << phase)) && participants.contains(it.key())) {
                return true;
            }
        }
        return false;
    };
    // "T5 � Upkeep (Alice)": the step the server is leaving, for the rewind list.
    const auto stepLabel = [this](int phase) {
        static const char *const names[] = {"Untap",
                                            "Upkeep",
                                            "Draw",
                                            "Main 1",
                                            "Beginning of combat",
                                            "Declare attackers",
                                            "Declare blockers",
                                            "Combat damage",
                                            "End of combat",
                                            "Main 2",
                                            "End step",
                                            "Cleanup"};
        const QString step = phase >= 0 && phase < int(sizeof(names) / sizeof(names[0]))
                                 ? QString::fromLatin1(names[phase])
                                 : QStringLiteral("Phase %1").arg(phase);
        const auto *player = qobject_cast<Server_Player *>(getPlayers().value(activePlayer, nullptr));
        const QString who = player ? player->getPlayerName() : QString();
        return QStringLiteral("T%1 \u00b7 %2 (%3)").arg(turnNumber).arg(step, who);
    };
    // The command's own events (the draw, the confirm, the damage) go out before the step changes.
    const auto advance = [this, &ges, &stepLabel](int phase) {
        if (const rules::CardScriptLibrary *library =
                room && room->getServer() ? room->getServer()->getCardScriptLibrary() : nullptr) {
            if (!beginPhaseAllowed(this, *library, QStringLiteral("autoPassSteps"))) {
                return false;
            }
        }
        ges.flushToGame(this);
        undoentries::sealRecordCapture(this);
        beginCombatAdvance(); // COMBAT-UNDO: remember what the hops change
        const int leaving = activePhase;
        setActivePhase(phase);
        undoentries::closeStep(this, stepLabel(leaving)); // every step the server passes is a rewind point
        return true;
    };
    struct AdvanceEnd
    {
        Server_Game *game;
        ~AdvanceEnd()
        {
            game->passingSteps = false;
            game->finishCombatAdvance();
        }
    } advanceEnd{this};
    passingSteps = true;
    // Remembers the step a hop waits in, so clearing what waits by any command (moving a trigger off the stack
    // included) finishes the hop later.
    const auto hold = [this]() {
        rules->heldHopPhase = activePhase;
        rules->heldHopEpoch = rules->turnHistoryEpoch;
    };
    constexpr int drawPhase = 2;
    constexpr int main1Phase = 3;
    // A beginning-phase hop a trigger or prompt held back, whatever still waits (checked again below).
    const bool resumedBeginning = rules->beginChainHeld && rules->heldHopPhase >= 0 &&
                                  rules->heldHopPhase == activePhase &&
                                  rules->heldHopEpoch == rules->turnHistoryEpoch && activePhase <= drawPhase;
    rules->heldHopPhase = -1;
    rules->beginChainHeld = false;
    constexpr int combatDamagePhase = combat::DECLARE_BLOCKERS_PHASE + 1;
    constexpr int endOfCombatPhase = combat::LAST_PHASE;
    constexpr int main2Phase = 9;
    const CombatState &state = rules->combatState;

    // Unconfirming reopens the earlier step, so what the command was waiting for works again.
    if (combatConfirmed) {
        if (activePhase == combat::DECLARE_BLOCKERS_PHASE && !state.getAttackersConfirmed()) {
            advance(combat::DECLARE_ATTACKERS_PHASE);
            return;
        }
        if (activePhase == combatDamagePhase && state.getAttackersConfirmed() && !state.getBlockersConfirmed() &&
            state.getDamageStep() == 0) {
            advance(combat::DECLARE_BLOCKERS_PHASE);
            return;
        }
    }

    // The server draws the turn's card when the draw step begins (a hand draw in the step is the player's own, extra).
    // CR 103.8a: in a two-player game the player who goes first skips the first draw.
    const auto drawDue = [this, drawPhase]() {
        if (activePhase != drawPhase || rules->autoDrawTurn == turnNumber) {
            return false;
        }
        const auto history = getTurnHistory();
        return !history ||
               history->drawn.value(activePlayer, 0) <= history->drawnAtDrawStepStart.value(activePlayer, 0);
    };
    const auto drawTurnCard = [this, &ges, &drawDue]() {
        if (!drawDue()) {
            return;
        }
        rules->autoDrawTurn = turnNumber;
        auto *player = qobject_cast<Server_Player *>(getPlayers().value(activePlayer, nullptr));
        if (!player || player->getConceded() || (turnNumber == 1 && getPlayers().size() == 2)) {
            return;
        }
        undoentries::Scope undoScope(this, undoentries::SYSTEM_ACTOR, QStringLiteral("Turn draw"),
                                     undoentries::ScopeKind::Pacing);
        player->drawCardsWithUndo(ges, 1, nullptr, &ges);
        offerTriggers(ges); // the draw's own triggers, as a hand draw offers them
        undoScope.finish();
    };
    // Untap, upkeep and draw run by themselves up to the first main phase. Each step entered is re-checked for what
    // waits on a player (its phase hooks offer triggers) and for a stop; a wait is resumed by whatever clears it.
    if (!handDraw && activePhase <= drawPhase && (turnStart || resumedBeginning || drawDue())) {
        while (activePhase <= drawPhase) {
            drawTurnCard();
            if (stepsWaitOnPlayer()) {
                hold();
                rules->beginChainHeld = true;
                return;
            }
            if (hasStop(activePhase)) {
                return;
            }
            const int before = activePhase;
            if (!advance(activePhase + 1) || activePhase == before) {
                return;
            }
        }
        return;
    }
    if (stepsWaitOnPlayer()) {
        hold();
        return;
    }
    // Each hop is re-checked after the phase hooks ran: a phase trigger offered by the step just entered holds the
    // next hop back.
    if (handDraw && activePhase == drawPhase && !hasStop(drawPhase)) {
        advance(main1Phase);
        return;
    }
    if (!state.isActive()) {
        return;
    }
    if (activePhase == combat::DECLARE_ATTACKERS_PHASE && state.getAttackersConfirmed() &&
        !state.getAttacks().isEmpty() && !state.getBlockersConfirmed() && state.getBlockConfirmedBy().isEmpty() &&
        state.getDamageStep() == 0) {
        // ATTACK-REQ: an unmet goad / must-attack requirement holds the step so the player sees it and confirms.
        const rules::CardScriptLibrary *library =
            room && room->getServer() ? room->getServer()->getCardScriptLibrary() : nullptr;
        if (!library ||
            combat::attackRequirementWarning(this, *library, activePhase, combat::DECLARE_BLOCKERS_PHASE, false)
                .isEmpty()) {
            advance(combat::DECLARE_BLOCKERS_PHASE);
        }
        return;
    }
    if (activePhase == combat::DECLARE_BLOCKERS_PHASE && state.getAttackersConfirmed() &&
        state.getBlockersConfirmed() && state.getDamageStep() == 0) {
        advance(combatDamagePhase);
        return;
    }
    if (activePhase == combatDamagePhase && state.getDamageStep() >= 2) {
        if (!advance(endOfCombatPhase)) {
            return;
        }
    }
    // End of combat passes to the second main phase once it offered nothing, unless someone stops there.
    if (activePhase == endOfCombatPhase && state.isActive() && state.getDamageStep() >= 2 &&
        !hasStop(endOfCombatPhase)) {
        if (stepsWaitOnPlayer()) {
            hold(); // an end-of-combat trigger holds the hop to main 2
        } else {
            advance(main2Phase);
        }
    }
}

void Server_Game::setPhaseStops(int playerId, quint32 mask)
{
    QMutexLocker locker(&gameMutex);
    mask &= (1u << (END_PHASE + 1)) - 1;
    if (mask) {
        rules->phaseStops.insert(playerId, mask);
    } else {
        rules->phaseStops.remove(playerId);
    }
}

void Server_Game::notifyPhaseStops(int fromPhase, int toPhase)
{
    if (!gameStarted || activePlayer == -1 || rules->phaseStops.isEmpty()) {
        return;
    }
    for (int phase = 0; phase <= END_PHASE; ++phase) {
        const bool reached = fromPhase < toPhase ? (phase > fromPhase && phase <= toPhase) : phase == toPhase;
        if (!reached || (rules->stopsNotifiedThisTurn & (1 << phase))) {
            continue;
        }
        rules->stopsNotifiedThisTurn |= 1 << phase;
        for (auto it = rules->phaseStops.constBegin(); it != rules->phaseStops.constEnd(); ++it) {
            if (!(it.value() & (1u << phase)) || !participants.contains(it.key())) {
                continue;
            }
            Event_GameLogNotice notice;
            notice.set_notice_type(Event_GameLogNotice::PHASE_STOP);
            notice.set_value(phase);
            // One container for the stopper and the active player (one notice if they are the same), the stopper's id
            // on it; the replay records it once.
            GameEventContainer *cont = prepareGameEvent(notice, it.key());
            cont->set_game_id(gameId);
            for (auto *participant : participants.values()) {
                if (canSeePrivateEventsFor(participant, it.key()) ||
                    canSeePrivateEventsFor(participant, activePlayer)) {
                    participant->sendGameEvent(*cont);
                }
            }
            cont->set_seconds_elapsed(secondsElapsed - startTimeOfThisGame);
            cont->clear_game_id();
            currentReplay->add_event_list()->CopyFrom(*cont);
            delete cont;
        }
    }
}

void Server_Game::offerPhaseTriggers(int fromPhase, int toPhase, int turnPlayerId)
{
    if (!automateCardEffects || !gameStarted || turnPlayerId == -1) {
        return;
    }
    // The phases a Forge Phase$ can name. Untap (0) and Cleanup (CLEANUP_PHASE) have no priority, so only a `Static$
    // True` line or an Effect that ends itself reads them (M1-3). A judge can send any number, so the list is walked
    // rather than shifting by it.
    static constexpr int phases[] = {0, 1, 2, 3, 4, 8, 9, END_PHASE, CLEANUP_PHASE};
    QList<TriggerEvent> events;
    for (const int phase : phases) {
        // Skipping ahead still passes through the phases in between (0 to 3 is upkeep, draw and main).
        const bool reached = fromPhase < toPhase ? (phase > fromPhase && phase <= toPhase) : phase == toPhase;
        if (!reached || (rules->offeredPhasesThisTurn & (1 << phase))) {
            continue;
        }
        rules->offeredPhasesThisTurn |= 1 << phase;
        TriggerEvent event;
        event.kind = rules::TriggerSpec::Event::Phase;
        event.phase = phase;
        event.turnPlayerId = turnPlayerId;
        event.controllerId = turnPlayerId;
        // FirstCombat$: the combat window (beginning of combat through end of combat) of the turn's first combat.
        event.firstCombat = phase >= combat::FIRST_PHASE - 1 && phase <= combat::LAST_PHASE && rules->turnHistory &&
                            rules->turnHistory->combatsBegun <= 1;
        events.append(event);
    }
    if (events.isEmpty()) {
        return;
    }
    for (const TriggerEvent &event : events) {
        if (event.phase == 1) {
            // ECHO: this upkeep starts now; what came under the player's control since the one before is due.
            auto &marks = rules->upkeepMarks[turnPlayerId];
            marks = {marks.second, nextTimestamp()};
        }
    }
    GameEventStorage ges;
    ::offerTriggers(this, events, ges);
    runStaticOffers(ges, false); // M1-2: phase offers are made outside any command's own resolve
    for (const TriggerEvent &event : events) {
        if (event.phase == 1 && rules->initiativeId == turnPlayerId) {
            if (auto *holder = qobject_cast<Server_Player *>(getPlayers().value(turnPlayerId, nullptr));
                holder && !holder->getConceded()) {
                effecthandlers::offerInitiativeUpkeepVenture(this, holder, ges);
            }
        }
        if (event.phase == 3) {
            offerSagaDrawLore(this, turnPlayerId, ges); // after the draw step: the first main phase
        }
    }
    flushRulesState(ges);
    ges.sendToGame(this);
}

void Server_Game::offerTurnBeginTriggers()
{
    if (!automateCardEffects || !gameStarted || activePlayer == -1) {
        return;
    }
    TriggerEvent event;
    event.kind = rules::TriggerSpec::Event::TurnBegin;
    event.turnPlayerId = activePlayer;
    event.controllerId = activePlayer;
    GameEventStorage ges;
    ::offerTriggers(this, {event}, ges);
    runStaticOffers(ges, false); // a `Static$ True` TurnBegin line runs without the stack
    flushRulesState(ges);
    ges.sendToGame(this);
}

int Server_Game::getDesignationHolder(int designation) const
{
    switch (designation) {
        case Command_SetDesignation::MONARCH:
            return rules->monarchId;
        case Command_SetDesignation::INITIATIVE:
            return rules->initiativeId;
        default:
            return -1;
    }
}

void Server_Game::setDesignationHolder(int designation, int playerId, GameEventStorage &ges)
{
    QMutexLocker locker(&gameMutex);

    int *holder = designation == Command_SetDesignation::MONARCH      ? &rules->monarchId
                  : designation == Command_SetDesignation::INITIATIVE ? &rules->initiativeId
                                                                      : nullptr;
    if (!holder) {
        return;
    }
    rules->pendingDesignations.remove(designation);
    const int previous = *holder;
    if (previous == playerId) {
        return;
    }
    *holder = playerId;

    for (int id : {previous, playerId}) {
        if (id == -1 || !participants.contains(id)) {
            continue;
        }
        Event_PlayerPropertiesChanged event;
        auto *properties = event.mutable_player_properties();
        if (designation == Command_SetDesignation::MONARCH) {
            properties->set_monarch(id == playerId);
        } else {
            properties->set_initiative(id == playerId);
        }
        ges.enqueueGameEvent(event, id);
    }
}

void Server_Game::passDesignationsFrom(int playerId, GameEventStorage &ges)
{
    QMutexLocker locker(&gameMutex);

    if (rules->citysBlessingHolders.contains(playerId)) {
        setCitysBlessing(playerId, false, ges); // non-exclusive: leaves the game with the player
    }

    for (int designation : {int(Command_SetDesignation::MONARCH), int(Command_SetDesignation::INITIATIVE)}) {
        if (getDesignationHolder(designation) != playerId) {
            continue;
        }
        // Rule 800.4a: the active player takes it; if the leaver was active, the next active player does.
        // A CantBecomeMonarch static naming the successor leaves the monarch unclaimed.
        const bool blocked =
            designation == int(Command_SetDesignation::MONARCH) && activePlayer != -1 && activePlayer != playerId &&
            !serverrules::canBecomeMonarch(qobject_cast<Server_Player *>(getPlayers().value(activePlayer, nullptr)));
        if (activePlayer != -1 && activePlayer != playerId && !blocked) {
            setDesignationHolder(designation, activePlayer, ges);
        } else {
            setDesignationHolder(designation, -1, ges);
            rules->pendingDesignations.insert(designation);
        }
    }
}

bool Server_Game::hasCitysBlessing(int playerId) const
{
    QMutexLocker locker(&gameMutex);
    return rules->citysBlessingHolders.contains(playerId);
}

QSet<int> Server_Game::getCitysBlessingHolders() const
{
    QMutexLocker locker(&gameMutex);
    return rules->citysBlessingHolders;
}

void Server_Game::setCitysBlessing(int playerId, bool has, GameEventStorage &ges)
{
    QMutexLocker locker(&gameMutex);
    if (has == rules->citysBlessingHolders.contains(playerId)) {
        return;
    }
    if (has) {
        rules->citysBlessingHolders.insert(playerId);
    } else {
        rules->citysBlessingHolders.remove(playerId);
    }
    if (!participants.contains(playerId)) {
        return;
    }
    Event_PlayerPropertiesChanged event;
    event.mutable_player_properties()->set_citys_blessing(has);
    ges.enqueueGameEvent(event, playerId);
}

void Server_Game::clearAllCitysBlessing(GameEventStorage &ges)
{
    QMutexLocker locker(&gameMutex);
    const QList<int> holders = rules->citysBlessingHolders.values();
    for (int id : holders) {
        setCitysBlessing(id, false, ges);
    }
}

namespace
{
/// The entry of @p list for @p playerId and the object @p source is now, this turn; -1 when there is none.
template <class List> int ignoredEffectIndex(const List &list, int playerId, const Server_Card *source, int turnEpoch)
{
    for (int i = 0; source && i < list.size(); ++i) {
        if (list[i].playerId == playerId && list[i].sourceSerial == source->getSerial() &&
            list[i].timestamp == source->getTimestamp() && list[i].turnEpoch == turnEpoch) {
            return i;
        }
    }
    return -1;
}
} // namespace

bool Server_Game::ignoresEffect(int playerId, const Server_Card *source) const
{
    return ignoredEffectIndex(rules->ignoredEffects, playerId, source, rules->turnHistoryEpoch) >= 0;
}

void Server_Game::ignoreEffect(int playerId, const Server_Card *source)
{
    rules->ignoredEffects.append({playerId, source->getSerial(), source->getTimestamp(), rules->turnHistoryEpoch, -1});
}

void Server_Game::noteIgnoredEffectUsed(int playerId, const Server_Card *source)
{
    const int i = ignoredEffectIndex(rules->ignoredEffects, playerId, source, rules->turnHistoryEpoch);
    if (i >= 0 && ignoredEffectUnused(playerId, source)) {
        rules->ignoredEffects[i].usedAtRecord = rules->nextResolveRecordId;
    }
}

bool Server_Game::ignoredEffectUnused(int playerId, const Server_Card *source) const
{
    const int i = ignoredEffectIndex(rules->ignoredEffects, playerId, source, rules->turnHistoryEpoch);
    if (i < 0) {
        return false;
    }
    const int usedAt = rules->ignoredEffects[i].usedAtRecord;
    return usedAt < 0 || (!getPendingResolve() && findResolveRecord(usedAt) < 0);
}

bool Server_Game::undoIgnoredEffect(int playerId, const Server_Card *source)
{
    if (!ignoredEffectUnused(playerId, source)) {
        return false;
    }
    rules->ignoredEffects.removeAt(
        ignoredEffectIndex(rules->ignoredEffects, playerId, source, rules->turnHistoryEpoch));
    return true;
}

QSet<int> Server_Game::notedPlayers(const QString &name) const
{
    QMutexLocker locker(&gameMutex);
    return rules->notedPlayers.value(name);
}

QHash<QString, QSet<int>> Server_Game::allNotedPlayers() const
{
    QMutexLocker locker(&gameMutex);
    return rules->notedPlayers;
}

void Server_Game::notePlayer(const QString &name, int playerId)
{
    QMutexLocker locker(&gameMutex);
    rules->notedPlayers[name].insert(playerId);
}

void Server_Game::clearNotedPlayers(const QString &name)
{
    QMutexLocker locker(&gameMutex);
    rules->notedPlayers.remove(name);
}

namespace
{

/// Sends the notice for an effect that may replace a loss but whose condition or body the server can't read or run.
class LossUnknownNoticeEffect : public PlannedEffect
{
public:
    LossUnknownNoticeEffect(Server_Game *_game, int _playerId, QString _playerName, const Server_Card *_card)
        : game(_game), playerId(_playerId), playerName(std::move(_playerName)), card(_card)
    {
    }
    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &) override;

private:
    Server_Game *game;
    int playerId;
    QString playerName;
    const Server_Card *card;
};

QString lossCardName(const Server_Card *card)
{
    if (!card) {
        return QStringLiteral("An effect");
    }
    if (card->getFaceDown()) {
        return QStringLiteral("a face-down card");
    }
    return card->getName();
}

Event_GameLogNotice lossUnknownNotice(Server_Game *game, const QString &playerName, const Server_Card *card)
{
    const QString name = lossCardName(card);
    const QString why = QStringLiteral("%1 may replace the loss of %2; resolve it by hand")
                            .arg(name, playerName.isEmpty() ? QStringLiteral("a player") : playerName);
    gaplog::noteResolveGap(game, QStringLiteral("partial:loss-replacement"), name, {}, QStringLiteral("GameLoss"), why,
                           QStringLiteral("playerWouldLose"));
    Event_GameLogNotice notice;
    notice.set_notice_type(Event_GameLogNotice::CARD_PARTIALLY_RESOLVED);
    if (card) {
        notice.set_card_id(card->getId());
    }
    notice.set_card_name(name.toStdString());
    notice.set_reason(why.toStdString());
    return notice;
}

void LossUnknownNoticeEffect::execute(GameEventStorage &ges, QList<ResolveUndoStep> &)
{
    ges.enqueueGameEvent(lossUnknownNotice(game, playerName, card), playerId);
}

/// An unparsed or unsupported GameLoss line that could still shield/replace a loss for @p player: the caller tells
/// the players which card may replace it instead of sending the plain loss notice.
bool lossLineMayApply(const rules::ScriptAbility &line,
                      const Server_Player *holder,
                      const Server_Player *player,
                      const QString &reasonText,
                      bool heldEffect)
{
    if (line.api != QLatin1String("GameLoss")) {
        return false;
    }
    if (!rules::GameLinkSpec(line).hasReplaceWith() &&
        rules::GameLinkSpec(line).layer().trimmed() != QLatin1String("CantHappen")) {
        return false;
    }
    const QString zones = rules::GameLinkSpec(line).activeZones().trimmed();
    if (!zones.isEmpty()) {
        bool active = false;
        for (const QString &trimmed : rules::splitTrimmed(zones, QLatin1Char(','))) {
            if ((heldEffect && trimmed == QLatin1String("Command")) ||
                (!heldEffect && trimmed == QLatin1String("Battlefield"))) {
                active = true;
                break;
            }
        }
        if (!active) {
            return false;
        }
    } else if (heldEffect) {
        return false;
    }
    const QString who = rules::GameLinkSpec(line).validPlayer().trimmed();
    if (who == QLatin1String("You") && holder != player) {
        return false;
    }
    if (who == QLatin1String("Opponent") && holder == player) {
        return false;
    }
    const QString why = rules::GameLinkSpec(line).validLoseReason().trimmed();
    return why.isEmpty() || why == reasonText;
}

/// Whether a reason noted while an event was being applied still means the player would lose at the event's end
/// (CR 704.5a/c: a lifelink gain can take life back above 0 before state-based actions are checked).
bool lossReasonStillApplies(const Server_Player *player, Server_Game::GameLossReason reason)
{
    if (!player) {
        return false;
    }
    switch (reason) {
        case Server_Game::GameLossReason::LifeReachedZero:
            return player->getLifeTotal() <= 0;
        case Server_Game::GameLossReason::Poisoned: {
            const Server_Counter *poison = player->getCounters().value(player->getPoisonCounterId(), nullptr);
            return poison && poison->getCount() >= Server_Player::POISON_LETHAL;
        }
        default:
            return true;
    }
}

} // namespace

QString Server_Game::gameLossReasonName(GameLossReason reason)
{
    switch (reason) {
        case GameLossReason::LifeReachedZero:
            return QStringLiteral("LifeReachedZero");
        case GameLossReason::Poisoned:
            return QStringLiteral("Poisoned");
        case GameLossReason::CommanderDamage:
            return QStringLiteral("CommanderDamage");
        case GameLossReason::Milled:
            return QStringLiteral("Milled");
        case GameLossReason::SpellEffect:
            return QStringLiteral("SpellEffect");
    }
    return {};
}

Server_Game::UndoStepsScope::UndoStepsScope(Server_Game *_game, QList<ResolveUndoStep> *_steps)
    : game(_game), previous(_game ? _game->activeUndoSteps : nullptr)
{
    if (game) {
        game->activeUndoSteps = _steps;
    }
}

Server_Game::UndoStepsScope::~UndoStepsScope()
{
    if (game) {
        game->activeUndoSteps = previous;
    }
}

Server_Game::LossBatchScope::LossBatchScope(Server_Game *_game, GameEventStorage *_ges) : game(_game), ges(_ges)
{
    if (game) {
        game->beginLossBatch();
    }
}

Server_Game::LossBatchScope::~LossBatchScope()
{
    finish();
}

void Server_Game::LossBatchScope::finish()
{
    if (!game || !ges) {
        return;
    }
    Server_Game *const ending = game;
    GameEventStorage *const endingGes = ges;
    game = nullptr;
    ges = nullptr;
    ending->endLossBatch(*endingGes);
}

Server_Game::GameEndShieldResult
Server_Game::checkGameEndShield(const Server_Player *player, const QString &reason, bool win)
{
    GameEndShieldResult result;
    if (!player) {
        return result;
    }
    const rules::CardScriptLibrary *library =
        room && room->getServer() ? room->getServer()->getCardScriptLibrary() : nullptr;
    if (!library) {
        return result;
    }
    const QList<Server_Player *> live = serverrules::livePlayers(this);
    const auto shieldMatches = [&](const rules::ReplacementSpec::GameEndShield &shield, const rules::CardFace &face,
                                   const Server_Player *holder, const Server_Card *source) {
        if (!shield.present || !shield.shields(player->getPlayerId(), holder ? holder->getPlayerId() : -1, reason)) {
            return false;
        }
        if (!shield.condition.conditional) {
            result.shielded = true;
            return true;
        }
        const rules::Match match =
            effectsupport::lifeReplacementCondition(shield.condition, face, live, holder, source, *library);
        if (match == rules::Match::Yes) {
            result.shielded = true;
            return true;
        }
        if (match == rules::Match::Unknown && !result.unknown) {
            result.unknown = source;
        }
        return false;
    };
    const rules::ReplacementSpec::Kind shieldKind =
        win ? rules::ReplacementSpec::GameWinShieldLine : rules::ReplacementSpec::GameLossShieldLine;
    for (Server_Player *holder : live) {
        for (const Server_Card *permanent : serverrules::permanentsOf(holder)) {
            if (permanent->getFaceDown() || permanent->isOfferedTrigger()) {
                continue;
            }
            const rules::CardFace *face = serverrules::faceOf(*library, permanent);
            if (!face) {
                continue;
            }
            for (const rules::ScriptAbility &line : face->replacements) {
                const rules::ReplacementSpec spec = rules::cachedReplacementSpec(*face, line);
                if (spec.kind == shieldKind) {
                    if (shieldMatches(win ? spec.gameWin : spec.gameLoss, *face, holder, permanent)) {
                        return result;
                    }
                } else if (!win && spec.kind != rules::ReplacementSpec::GameLossShieldLine &&
                           lossLineMayApply(line, holder, player, reason, false) && !result.unknown) {
                    result.unknown = permanent;
                }
            }
        }
    }
    for (const EndOfTurnBuff &buff : getEotBuffs()) {
        if (!buff.cantLoseShield || buff.targetCardId < 0 || buff.targetPlayerId < 0 || buff.keptOnZoneChanges >= 0 ||
            (buff.targetPlayerId == player->getPlayerId()) == win) {
            continue;
        }
        const Server_Card *holder = nullptr;
        for (const Server_Player *candidate : live) {
            if (candidate->getPlayerId() != buff.targetPlayerId) {
                continue;
            }
            const Server_CardZone *table = candidate->getZones().value(ZoneNames::TABLE);
            for (const Server_Card *card : table ? table->getCards() : QList<Server_Card *>()) {
                if (card->getId() == buff.targetCardId) {
                    holder = card;
                    break;
                }
            }
        }
        if (!holder || !serverrules::exists(holder) || holder->getFaceDown()) {
            continue;
        }
        const AbilityLoss loss = abilityLossOf(this, *library, holder);
        if (grantedSurvives(loss, buff.timestamp, buff.removeAllAbilities) == GrantedSurvival::Survives) {
            result.shielded = true;
            return result;
        }
    }
    for (const serverrules::EffectReplacementSource &source : serverrules::effectReplacementSources(this, *library)) {
        if (!source.face) {
            continue;
        }
        for (const rules::ScriptAbility &line : source.lines) {
            const rules::ReplacementSpec spec = rules::cachedReplacementSpec(*source.face, line);
            if (spec.kind == shieldKind) {
                if (source.controller &&
                    shieldMatches(win ? spec.gameWin : spec.gameLoss, *source.face, source.controller, source.card)) {
                    return result;
                }
            } else if (!win && spec.kind != rules::ReplacementSpec::GameLossShieldLine && source.controller &&
                       lossLineMayApply(line, source.controller, player, reason, true) && !result.unknown) {
                result.unknown = source.card;
            }
        }
    }
    return result;
}

bool Server_Game::gameEndShielded(const Server_Player *player, const QString &reason, bool win)
{
    return checkGameEndShield(player, reason, win).shielded;
}

Server_Game::LossPlan
Server_Game::planPlayerWouldLose(Server_Player *player, GameLossReason reason, const EffectPlanContext *ctx)
{
    return planPlayerWouldLose(player, QList<GameLossReason>{reason}, ctx);
}

Server_Game::LossPlan Server_Game::planPlayerWouldLose(Server_Player *player,
                                                       const QList<GameLossReason> &reasons,
                                                       const EffectPlanContext *ctx)
{
    LossPlan plan;
    if (!player) {
        return plan;
    }
    QList<GameLossReason> uniqueReasons;
    for (GameLossReason reason : reasons) {
        if (!uniqueReasons.contains(reason)) {
            uniqueReasons.append(reason);
        }
    }
    plan.lostReasons = uniqueReasons;
    const rules::CardScriptLibrary *library =
        room && room->getServer() ? room->getServer()->getCardScriptLibrary() : nullptr;
    if (!library || !getAutomateCardEffects()) {
        return plan;
    }
    const QList<Server_Player *> live = serverrules::livePlayers(this);
    const Server_Card *unknown = nullptr;
    QList<GameLossReason> unshielded;

    // 1. Can't-lose shields: battlefield permanents, Animate-granted shields and Effect-held lines.
    for (GameLossReason reason : uniqueReasons) {
        const GameEndShieldResult shield = checkGameEndShield(player, gameLossReasonName(reason), false);
        if (shield.shielded) {
            continue;
        }
        if (shield.unknown && !unknown) {
            unknown = shield.unknown;
        }
        unshielded.append(reason);
    }
    if (unshielded.isEmpty()) {
        if (unknown) {
            plan.outcome = LossOutcome::Unknown;
            plan.unknownCard = unknown;
            plan.unknownNotice = std::make_shared<LossUnknownNoticeEffect>(this, player->getPlayerId(),
                                                                           player->getPlayerName(), unknown);
            return plan;
        }
        plan.outcome = LossOutcome::Shielded;
        plan.lostReasons.clear();
        return plan;
    }

    // 2. Held "the next time you would lose the game, instead ..." bodies.
    for (const serverrules::EffectReplacementSource &held : serverrules::effectReplacementSources(this, *library)) {
        if (!held.face || !held.controller) {
            continue;
        }
        for (qsizetype i = 0; i < held.lines.size(); ++i) {
            const rules::ScriptAbility &line = held.lines.at(i);
            if (line.api != QLatin1String("GameLoss")) {
                continue;
            }
            const rules::ReplacementSpec spec = rules::cachedReplacementSpec(*held.face, line);
            if (spec.kind == rules::ReplacementSpec::GameLossShieldLine) {
                continue;
            }
            const bool heldShape = rules::GameLinkSpec(line).activeZones().trimmed() == QLatin1String("Command") &&
                                   rules::GameLinkSpec(line).validPlayer().trimmed() == QLatin1String("You") &&
                                   rules::GameLinkSpec(line).hasReplaceWith() && !rules::GameLinkSpec(line).hasLayer();
            if (!heldShape || held.controller != player) {
                continue;
            }
            const bool runnable = spec.runChain.has_value() && (spec.events & rules::ReplacementSpec::GameLossEvent) &&
                                  held.retiresEffect.value(i) && spec.bodySupported(*held.face);
            if (!runnable) {
                if (!unknown) {
                    unknown = held.card;
                }
                continue;
            }
            EffectPlanContext ownCtx;
            const EffectPlanContext *outer = ctx;
            PromptCursor cursor;
            if (!outer) {
                ownCtx =
                    effectsupport::makePlanContext(this, *library, held.controller, nullptr, nullptr, nullptr, live);
                ownCtx.ask = [&cursor](const PromptSpec &spec, QStringList &keys) { return cursor.ask(spec, keys); };
                outer = &ownCtx;
            }
            effecthandlers::ReplacementBodyRequest request{
                *outer, const_cast<Server_Card *>(held.card), held.controller, player, *held.face, spec};
            request.enforceAllowList = false; // bodySupported was checked just above
            request.retireEffectId = held.effectId;
            request.effectRetiredByCaller = true;
            request.heldEffectId = held.effectId;
            request.hasRemembered = true;
            request.rememberedPlayers = held.rememberedPlayers;
            for (const Server_Card *card : held.remembered) {
                request.rememberedCards.append(const_cast<Server_Card *>(card));
            }
            request.seededChosenNumber = held.chosenNumber;
            QList<std::shared_ptr<PlannedEffect>> body;
            const QString why = effecthandlers::planReplacementBody(request, body);
            const bool unanswered = !ctx && (cursor.needed.valid || !cursor.refusal.isEmpty());
            if (!why.isEmpty() || unanswered) {
                if (!unknown) {
                    unknown = held.card;
                }
                continue;
            }
            plan.outcome = LossOutcome::Replaced;
            plan.retireEffectId = held.effectId;
            plan.effects = body;
            plan.lostReasons.clear();
            return plan;
        }
    }

    if (unknown) {
        plan.outcome = LossOutcome::Unknown;
        plan.unknownCard = unknown;
        plan.unknownNotice =
            std::make_shared<LossUnknownNoticeEffect>(this, player->getPlayerId(), player->getPlayerName(), unknown);
        return plan;
    }
    plan.lostReasons = unshielded;
    return plan;
}

void Server_Game::beginLossBatch()
{
    ++lossBatchDepth;
}

void Server_Game::endLossBatch(GameEventStorage &ges)
{
    if (lossBatchDepth <= 0) {
        return;
    }
    --lossBatchDepth;
    if (lossBatchDepth == 0) {
        flushPendingLossReasons(ges);
    }
}

void Server_Game::flushPendingLossReasons(GameEventStorage &ges)
{
    if (pendingLossReasons.isEmpty()) {
        return;
    }
    const QList<QPair<const Server_Player *, GameLossReason>> pending = std::exchange(pendingLossReasons, {});
    QList<const Server_Player *> order;
    QHash<const Server_Player *, QList<GameLossReason>> byPlayer;
    for (const auto &[player, reason] : pending) {
        if (!byPlayer.contains(player)) {
            order.append(player);
        }
        QList<GameLossReason> &list = byPlayer[player];
        if (!list.contains(reason)) {
            list.append(reason);
        }
    }
    for (const Server_Player *constPlayer : order) {
        auto *player = const_cast<Server_Player *>(constPlayer);
        if (!getPlayer(player->getPlayerId())) {
            continue;
        }
        QList<GameLossReason> stillLosing;
        for (GameLossReason reason : byPlayer.value(player)) {
            if (lossReasonStillApplies(player, reason)) {
                stillLosing.append(reason);
            }
        }
        if (!stillLosing.isEmpty()) {
            playerWouldLose(player, stillLosing, ges);
        }
    }
}

Server_Game::LossOutcome
Server_Game::playerWouldLose(Server_Player *player, GameLossReason reason, GameEventStorage &ges)
{
    return playerWouldLose(player, QList<GameLossReason>{reason}, ges);
}

Server_Game::LossOutcome
Server_Game::playerWouldLose(Server_Player *player, const QList<GameLossReason> &reasons, GameEventStorage &ges)
{
    if (!player || reasons.isEmpty()) {
        return LossOutcome::Lost;
    }
    QList<GameLossReason> uniqueReasons;
    for (GameLossReason reason : reasons) {
        if (!uniqueReasons.contains(reason)) {
            uniqueReasons.append(reason);
        }
    }
    // A body that replaces a loss may itself make the player draw from an empty library or lose life: remember
    // those new reasons and run them through the loss point once the body has finished.
    const auto active = resolvingLossReplacement.find(player);
    if (active != resolvingLossReplacement.end()) {
        for (GameLossReason reason : uniqueReasons) {
            if (!active.value().contains(reason)) {
                active.value().append(reason);
            }
        }
        return LossOutcome::Lost;
    }
    // All combat damage is applied as one event (CR 510.2) and the loss is checked afterwards (CR 704.3/704.5a).
    if (lossBatchDepth > 0) {
        for (GameLossReason reason : uniqueReasons) {
            const QPair<const Server_Player *, GameLossReason> entry{player, reason};
            if (!pendingLossReasons.contains(entry)) {
                pendingLossReasons.append(entry);
            }
        }
        return LossOutcome::Lost;
    }
    return resolveLossNow(player, uniqueReasons, ges);
}

Server_Game::LossOutcome
Server_Game::resolveLossNow(Server_Player *player, const QList<GameLossReason> &reasons, GameEventStorage &ges)
{
    LossPlan plan = planPlayerWouldLose(player, reasons, nullptr);
    if (plan.outcome == LossOutcome::Shielded) {
        return LossOutcome::Shielded;
    }
    if (plan.outcome == LossOutcome::Unknown) {
        ges.enqueueGameEvent(lossUnknownNotice(this, player->getPlayerName(), plan.unknownCard), player->getPlayerId());
        return LossOutcome::Unknown;
    }
    if (plan.outcome == LossOutcome::Replaced) {
        resolvingLossReplacement.insert(player, {});
        QList<ResolveUndoStep> scratch;
        QList<ResolveUndoStep> *steps = activeUndoSteps ? activeUndoSteps : &scratch;
        if (plan.retireEffectId >= 0) {
            ResolveUndoStep step;
            if (effectsupport::retireEffectStatic(this, plan.retireEffectId, step)) {
                steps->append(step);
            }
        }
        for (const auto &effect : plan.effects) {
            effect->execute(ges, *steps);
        }
        for (const auto &effect : plan.effects) {
            effect->finish();
        }
        if (!activeUndoSteps && undoState().scopeDepth == 0 && !scratch.isEmpty()) {
            ResolveRecord record;
            record.noSpell = true;
            record.casterPlayerId = player->getPlayerId();
            record.spellName = QStringLiteral("Loss replacement");
            record.steps = scratch;
            pushResolveRecord(record);
        }
        const QList<GameLossReason> nested = resolvingLossReplacement.take(player);
        if (!nested.isEmpty()) {
            playerWouldLose(player, nested, ges);
        }
        return LossOutcome::Replaced;
    }

    for (GameLossReason reason : plan.lostReasons) {
        Event_GameLogNotice notice;
        switch (reason) {
            case GameLossReason::LifeReachedZero:
                notice.set_notice_type(Event_GameLogNotice::LIFE_LETHAL);
                notice.set_value(player->getLifeTotal());
                break;
            case GameLossReason::Poisoned: {
                notice.set_notice_type(Event_GameLogNotice::POISON_LETHAL);
                const Server_Counter *poison = player->getCounters().value(player->getPoisonCounterId(), nullptr);
                notice.set_value(poison ? poison->getCount() : 0);
                break;
            }
            case GameLossReason::CommanderDamage:
                notice.set_notice_type(Event_GameLogNotice::COMMANDER_DAMAGE_LETHAL);
                break;
            case GameLossReason::Milled:
                notice.set_notice_type(Event_GameLogNotice::EMPTY_LIBRARY_DRAW);
                break;
            case GameLossReason::SpellEffect:
                notice.set_notice_type(Event_GameLogNotice::GAME_END_EFFECT);
                notice.set_reason("loses");
                break;
        }
        ges.enqueueGameEvent(notice, player->getPlayerId());
    }
    return LossOutcome::Lost;
}

Server_Game::LossOutcome
Server_Game::playerWouldLose(Server_Player *player, const QString &reason, GameEventStorage &ges)
{
    static const QHash<QString, GameLossReason> reasons = {
        {QStringLiteral("LifeReachedZero"), GameLossReason::LifeReachedZero},
        {QStringLiteral("Poisoned"), GameLossReason::Poisoned},
        {QStringLiteral("CommanderDamage"), GameLossReason::CommanderDamage},
        {QStringLiteral("Milled"), GameLossReason::Milled},
        {QStringLiteral("SpellEffect"), GameLossReason::SpellEffect},
    };
    const auto it = reasons.constFind(reason.trimmed());
    return it == reasons.cend() ? LossOutcome::Lost : playerWouldLose(player, it.value(), ges);
}

void Server_Game::runEndStepHooks()
{
    rules->endStepHandled = true;
    if (rules->monarchId == -1 || rules->monarchId != activePlayer) {
        return;
    }
    auto *monarch = qobject_cast<Server_Player *>(getPlayers().value(rules->monarchId));
    if (!monarch || monarch->getConceded()) {
        return;
    }
    Server_CardZone *deck = monarch->getZones().value(ZoneNames::DECK);
    if (!deck) {
        return;
    }
    GameEventStorage ges;
    // F2-8 / CR 121.6, 614.11, 726: the monarch's end-step draw goes through the shared draw replacement check.
    int draws = 1;
    int loseLife = 0;
    if (automateCardEffects) {
        if (const rules::CardScriptLibrary *library = room->getServer()->getCardScriptLibrary()) {
            const effectsupport::OutsideDraw plan = effectsupport::planDrawOutside(this, *library, monarch, {});
            if (plan.kind == effectsupport::OutsideDraw::Refused) {
                gaplog::noteResolveGap(this, QStringLiteral("refused:monarch-draw"), plan.cardName, {}, plan.api,
                                       plan.reason, QStringLiteral("monarch"));
                ges.enqueueGameEvent(
                    gaplog::resolveRefusedNotice(-1, QStringLiteral("Monarch draw"), {}, plan.reason, true),
                    rules->monarchId);
                ges.sendToGame(this);
                return;
            }
            if (plan.kind == effectsupport::OutsideDraw::OnStack) {
                // CY2: a replacement body changes the draw, so it waits on the stack and resolves through the Draw arm.
                effecthandlers::offerMonarchEndStepDraw(this, monarch, ges);
                ges.sendToGame(this);
                return;
            }
            draws = plan.draws;
            loseLife = plan.loseLife;
        }
    }
    if (deck->getCards().isEmpty()) {
        // Rule 704.5b / 724.2: attempting the monarch's end-step draw from an empty library loses the game. Every
        // loss route goes through the one loss point (see Server_Game::playerWouldLose).
        playerWouldLose(monarch, GameLossReason::Milled, ges);
        if (loseLife > 0) {
            mutators::changeLife(monarch, ges, -loseLife);
        }
        ges.sendToGame(this);
        return;
    }
    // The monarch draws a card at the beginning of their end step.
    if (draws > 0) {
        Event_GameLogNotice notice;
        notice.set_notice_type(Event_GameLogNotice::MONARCH_DRAW);
        ges.enqueueGameEvent(notice, rules->monarchId);
        monarch->drawCardsWithUndo(ges, draws);
    }
    if (loseLife > 0) {
        mutators::changeLife(monarch, ges, -loseLife);
    }
    offerTriggers(ges); // the draw's own triggers, as a hand draw offers them
    ges.sendToGame(this);
}

bool Server_Game::runCleanupHooks(GameEventStorage &ges)
{
    auto *player = qobject_cast<Server_Player *>(getPlayers().value(activePlayer));
    if (!player || player->getConceded()) {
        return false;
    }
    // M1-3: the cleanup step began; `Static$ True` lines of Phase$ Cleanup run (their own undo record) before it acts.
    // CLEANUP-WAIT (CR 514.3a): an ordinary cleanup trigger is offered too, and nextTurn holds the turn for it.
    // An offered trigger waits on its controller's stack for an answer; a `Static$ True` line has already run (its
    // token is gone), and an offer from another step was not made here and does not hold the cleanup.
    const auto offeredTriggers = [this]() {
        int count = 0;
        for (const Server_AbstractPlayer *each : getPlayers()) {
            const Server_CardZone *stack = each ? each->getZones().value(ZoneNames::STACK) : nullptr;
            for (const Server_Card *card : stack ? stack->getCards() : QList<Server_Card *>()) {
                count += card->isOfferedTrigger() ? 1 : 0;
            }
        }
        return count;
    };
    const int offersBefore = offeredTriggers();
    offerPhaseTriggers(END_PHASE, CLEANUP_PHASE, activePlayer);
    if (offeredTriggers() > offersBefore) {
        rules->cleanupTriggerHold = activePlayer;
        return false; // the hand-size check runs when the trigger is dealt with: cleanup runs again
    }
    if (!commanderRules) {
        return false;
    }
    return announceHandSize(player, ges);
}

int Server_Game::handSizeLimit(Server_Player *player)
{
    int maxHandSize = MAXIMUM_HAND_SIZE;
    bool unlimitedHandSize = false;
    if (automateCardEffects) {
        if (const rules::CardScriptLibrary *library = room->getServer()->getCardScriptLibrary()) {
            serverrules::BoardEvalScope evalScope(this, *library); // read-only: every permanent is asked below
            std::optional<int> fixed;
            int delta = 0;
            const QList<Server_Player *> players = serverrules::livePlayers(this);
            std::optional<bool> typesMutable;
            // A dynamic amount (`SetMaxHandSize$ X`) is counted with the static's own card as the source: its
            // counters and the rest of its facts. An amount that can't be known now is not applied (never guessed).
            const auto boardOf = [&](const Server_Player *controller, const Server_Card *card) {
                if (!typesMutable) {
                    typesMutable = serverrules::anyTypeChangingStatic(players, *library);
                }
                rules::BoardView board = serverrules::buildBoard(players, *library, controller, card, *typesMutable);
                if (card) {
                    const rules::CardFacts own = serverrules::factsOf(*library, card, true, true);
                    if (own.countersKnown) {
                        board.sourceCounters = own.counters;
                    }
                }
                board.yourTurn = controller && getActivePlayer() == controller->getPlayerId();
                return board;
            };
            const auto amountOf = [&](const rules::HandSizeStatic &hs, const Server_Player *controller,
                                      const Server_Card *card) -> std::optional<int> {
                return hs.amount ? hs.amount->evaluate(boardOf(controller, card)) : std::optional<int>(hs.value);
            };
            // A gate (`Condition$ Delirium`) is measured for the static's controller; one that can't be told is off.
            const auto gateHolds = [&](const rules::HandSizeStatic &hs, const rules::CardFace &face,
                                       const Server_Player *controller, const Server_Card *card) {
                return !hs.condition.conditional ||
                       hs.condition.evaluate(hs.condition.measure(boardOf(controller, card), face.svars)) ==
                           rules::Match::Yes;
            };
            for (Server_Player *controller : players) {
                const bool isSelf = controller == player;
                for (const Server_Card *card : serverrules::permanentsOf(controller)) {
                    if (card->getFaceDown() || card->isOfferedTrigger()) {
                        continue;
                    }
                    const rules::CardFace *face = serverrules::faceOf(*library, card);
                    if (!face) {
                        continue;
                    }
                    for (const rules::ScriptAbility &ability : face->statics) {
                        const rules::HandSizeStatic hs = rules::HandSizeStatic::parse(ability, face->svars);
                        if (!hs.isSupported()) {
                            continue;
                        }
                        const bool affects = (hs.target == rules::HandSizeStatic::Player) ||
                                             (hs.target == rules::HandSizeStatic::You && isSelf) ||
                                             (hs.target == rules::HandSizeStatic::Opponent && !isSelf) ||
                                             (hs.target == rules::HandSizeStatic::Chosen &&
                                              card->getChosenPlayerId() == player->getPlayerId());
                        if (!affects || !gateHolds(hs, *face, controller, card)) {
                            continue;
                        }
                        if (hs.kind == rules::HandSizeStatic::SetUnlimited) {
                            unlimitedHandSize = true;
                            continue;
                        }
                        const std::optional<int> value = amountOf(hs, controller, card);
                        if (!value) {
                            continue;
                        }
                        if (hs.kind == rules::HandSizeStatic::SetFixed) {
                            fixed = *value;
                        } else if (hs.kind == rules::HandSizeStatic::Raise) {
                            delta += *value;
                        }
                    }
                }
            }
            // The statics of an Effect (an emblem, or one lasting a turn), read after the battlefield ones.
            for (const serverrules::EffectStaticSource &effect : serverrules::effectStaticSources(this, *library)) {
                if (!effect.controller || !effect.face) {
                    continue;
                }
                const rules::HandSizeStatic hs = rules::HandSizeStatic::parse(effect.ability, effect.face->svars);
                if (!hs.isSupported()) {
                    continue;
                }
                const bool isSelf = effect.controller == player;
                const bool affects = (hs.target == rules::HandSizeStatic::Player) ||
                                     (hs.target == rules::HandSizeStatic::You && isSelf) ||
                                     (hs.target == rules::HandSizeStatic::Opponent && !isSelf) ||
                                     (hs.target == rules::HandSizeStatic::Chosen && effect.card &&
                                      effect.card->getChosenPlayerId() == player->getPlayerId());
                if (!affects || !gateHolds(hs, *effect.face, effect.controller, effect.card)) {
                    continue;
                }
                if (hs.kind == rules::HandSizeStatic::SetUnlimited) {
                    unlimitedHandSize = true;
                    continue;
                }
                const std::optional<int> value = amountOf(hs, effect.controller, effect.card);
                if (!value) {
                    continue;
                }
                if (hs.kind == rules::HandSizeStatic::SetFixed) {
                    fixed = *value;
                } else if (hs.kind == rules::HandSizeStatic::Raise) {
                    delta += *value;
                }
            }
            if (!unlimitedHandSize) {
                maxHandSize = qMax(0, fixed.value_or(MAXIMUM_HAND_SIZE) + delta);
            }
        }
    }
    return unlimitedHandSize ? -1 : maxHandSize;
}

bool Server_Game::announceHandSize(Server_Player *player, GameEventStorage &ges)
{
    const int maxHandSize = handSizeLimit(player);
    if (maxHandSize < 0) {
        return false;
    }
    const Server_CardZone *hand = player->getZones().value(ZoneNames::HAND);
    const int handSize = hand ? hand->getCards().size() : 0;
    if (handSize <= maxHandSize) {
        return false;
    }
    Event_GameLogNotice notice;
    notice.set_notice_type(Event_GameLogNotice::HAND_SIZE_EXCEEDED);
    notice.set_value(handSize);
    notice.set_limit(maxHandSize);
    ges.enqueueGameEvent(notice, player->getPlayerId());
    rules->handSizeHoldLimit = maxHandSize;
    return true;
}

qint64 Server_Game::generateArrowId()
{
    return nextArrowId++;
}

void Server_Game::removeArrows(int newPhase, bool force)
{
    QMutexLocker locker(&gameMutex);

    for (auto *anyPlayer : getPlayers().values()) {
        for (auto *arrowToDelete : anyPlayer->getArrows().values()) { // values creates a copy
            if (force || arrowToDelete->checkPhaseDeletion(newPhase)) {
                Event_DeleteArrow event;
                event.set_arrow_id(arrowToDelete->getId());
                sendGameEventContainer(prepareGameEvent(event, anyPlayer->getPlayerId()));

                anyPlayer->deleteArrow(arrowToDelete->getId());
            }
        }
    }
}

QList<const Server_Card *> Server_Game::waitingTriggers(bool abilities) const
{
    QList<const Server_Card *> waiting;
    for (const Server_AbstractPlayer *player : getPlayers()) {
        const Server_CardZone *stack =
            player && !player->getConceded() ? player->getZones().value(ZoneNames::STACK) : nullptr;
        for (const Server_Card *card : stack ? stack->getCards() : QList<Server_Card *>()) {
            if (card->isOfferedTrigger() && (abilities || !card->isOfferedAbility())) {
                waiting.append(card);
            }
        }
    }
    return waiting;
}

bool Server_Game::refusePass(const Server_AbstractParticipant *asker, GameEventStorage &ges) const
{
    QMutexLocker locker(&gameMutex);

    if (asker->isJudge() || ges.getForcedByJudge() != -1) {
        return false;
    }
    // A held cleanup also waits for an activated ability (see releaseCleanupTriggerHoldIfMet).
    const QList<const Server_Card *> waiting = waitingTriggers(rules->cleanupTriggerHold != -1);
    if (waiting.isEmpty()) {
        return false;
    }
    // One of the asker's own first: that is the one they can clear themselves.
    const auto ownerOf = [](const Server_Card *card) {
        return card->getZone() ? card->getZone()->getPlayer() : nullptr;
    };
    const auto own = std::find_if(waiting.cbegin(), waiting.cend(), [&](const Server_Card *card) {
        const Server_AbstractPlayer *owner = ownerOf(card);
        return owner && owner->getPlayerId() == asker->getPlayerId();
    });
    const Server_Card *card = own != waiting.cend() ? *own : waiting.first();
    const Server_AbstractPlayer *ownerPlayer = ownerOf(card);
    const QString rawOwner = (ownerPlayer && ownerPlayer->getUserInfo())
                                 ? QString::fromStdString(ownerPlayer->getUserInfo()->name())
                                 : QString();
    const QString owner = !rawOwner.isEmpty()
                              ? rawOwner
                              : (ownerPlayer ? QStringLiteral("Player %1").arg(ownerPlayer->getPlayerId())
                                             : QStringLiteral("that player"));
    QString whatWaits =
        QStringLiteral("it waits on %1's stack, and the step or turn can't end before it is cleared. %1 can "
                       "resolve it, or move it off the stack to skip it or once it is done by hand")
            .arg(owner);
    if (own == waiting.cend()) {
        whatWaits += QStringLiteral(". If %1 is away, a judge can pass anyway or the host can remove %1 from the game")
                         .arg(owner);
    }
    if (waiting.size() > 1) {
        whatWaits += QStringLiteral(". Waiting in all: %1").arg(waiting.size());
    }
    // Sent as it is: the token is on a stack, so its name is public, and the reason names no card. No card id, as
    // the server did not refuse to resolve this trigger.
    ges.enqueueGameEvent(gaplog::resolveRefusedNotice(-1, effecthandlers::nameOf(card), {}, whatWaits, true),
                         asker->getPlayerId());
    return true;
}

bool Server_Game::passTurn(bool force)
{
    QMutexLocker locker(&gameMutex);

    // A held cleanup is not a phase to stop at: the pass either finishes it (forced, or what it waits for is
    // dealt with) or re-sends it.
    if ((rules->handSizeHold != -1 || rules->cleanupTriggerHold != -1) &&
        (rules->handSizeHold == activePlayer || rules->cleanupTriggerHold == activePlayer)) {
        nextTurn(force);
        return false;
    }

    // A pass-turn halts at the first phase it would skip on which another player has a stop. Each phase halts at
    // most once per turn (stopsNotifiedThisTurn), so the next pass goes through. Independent of automateCardEffects:
    // a stop is something a player turned on.
    if (gameStarted && activePlayer != -1) {
        const auto players = getPlayers();
        const Server_AbstractPlayer *outgoing = players.value(activePlayer);
        const auto othersStopAt = [this, &players](int phase) {
            for (auto it = rules->phaseStops.constBegin(); it != rules->phaseStops.constEnd(); ++it) {
                if (it.key() == activePlayer || !(it.value() & (1u << phase))) {
                    continue;
                }
                const Server_AbstractPlayer *stopper = players.value(it.key());
                if (participants.contains(it.key()) && !(stopper && stopper->getConceded())) {
                    return true;
                }
            }
            return false;
        };
        // G3: a phase trigger due in a phase the pass would skip stops it there too, so the offer is dealt with in that
        // phase. Only phases a Forge Phase$ can name, and only while automation offers them.
        const auto offeredTriggers = [&players]() {
            int count = 0;
            for (const Server_AbstractPlayer *player : players) {
                if (const Server_CardZone *stack = player ? player->getZones().value(ZoneNames::STACK) : nullptr) {
                    for (const Server_Card *card : stack->getCards()) {
                        count += card->isOfferedTrigger() ? 1 : 0;
                    }
                }
            }
            return count;
        };
        // The phases a face-up permanent's printed Phase trigger names, read once per pass so that a large board with
        // no phase trigger costs one scan and no hops. A trigger a static grants is read through grantedTriggersOf; an
        // Animate-granted one sets every phase below.
        quint32 phaseTriggerMask = 0;
        if (automateCardEffects) {
            const rules::CardScriptLibrary *library =
                room && room->getServer() ? room->getServer()->getCardScriptLibrary() : nullptr;
            const auto addSpec = [&phaseTriggerMask](const rules::TriggerSpec &spec) {
                if (spec.event != rules::TriggerSpec::Event::Phase) {
                    return;
                }
                for (const int named : {spec.phase, spec.secondPhase}) {
                    if (named >= 0 && named < 32) {
                        phaseTriggerMask |= 1u << named;
                    }
                }
                if (spec.phase < 0) {
                    phaseTriggerMask = ~0u;
                }
            };
            std::optional<serverrules::BoardEvalScope> evalScope; // read-only: nothing moves while the masks are built
            if (library) {
                evalScope.emplace(this, *library);
            }
            for (const Server_AbstractPlayer *player : players) {
                const Server_CardZone *table = player ? player->getZones().value(ZoneNames::TABLE) : nullptr;
                if (!library || !table || player->getConceded()) {
                    continue;
                }
                for (const Server_Card *card : table->getCards()) {
                    if (card->getFaceDown()) {
                        continue;
                    }
                    const auto lookup =
                        library->find(card->getCopyOf().isEmpty() ? card->getName() : card->getCopyOf());
                    if (lookup) {
                        for (const rules::CardFace &face : lookup.script->faces) { // either half of a double-faced card
                            for (const rules::ScriptAbility &line : face.triggers) {
                                addSpec(rules::cachedTriggerSpec(face, line));
                            }
                        }
                    }
                    // CONT-ADDTRIGGER: a Phase trigger a static grants this permanent (the index short-circuits a
                    // board with no grant).
                    for (const GrantedTriggerSet::Line &grant : grantedTriggersOf(this, *library, card).lines) {
                        for (const QString &name : grant.svars) {
                            addSpec(rules::TriggerSpec::parse(grantedTriggerLineOf(*grant.face, name)));
                        }
                    }
                }
            }
            // An Effect's trigger (an emblem, a delayed or until-end-of-turn trigger) lives with the game, not a card.
            if (library) {
                for (const serverrules::EffectTriggerSource &source :
                     serverrules::effectTriggerSources(this, *library)) {
                    for (const QString &name : source.triggers) {
                        addSpec(rules::TriggerSpec::parse(
                            source.extraTurnDelayed ? rules::extraTurnDelayedTriggerLine(source.face->svars.value(name),
                                                                                         source.delayedExecute)
                                                    : rules::effectTriggerLine(source.face->svars.value(name), true)));
                    }
                }
            }
            if (!getEotBuffs().isEmpty()) {
                phaseTriggerMask = ~0u; // an Animate may have granted one
            }
        }
        const auto offersTriggersAt = [this, phaseTriggerMask](int phase) {
            static constexpr int phases[] = {1, 2, 3, 4, 8, 9, END_PHASE};
            if (!(phaseTriggerMask & (1u << phase)) || (rules->offeredPhasesThisTurn & (1 << phase))) {
                return false;
            }
            return std::find(std::begin(phases), std::end(phases), phase) != std::end(phases);
        };
        if (outgoing && !outgoing->getConceded()) {
            for (int phase = activePhase + 1; phase <= END_PHASE; ++phase) {
                const bool stopHere = !(rules->stopsNotifiedThisTurn & (1 << phase)) && othersStopAt(phase);
                if (!stopHere && !offersTriggersAt(phase)) {
                    continue;
                }
                const int offersBefore = offeredTriggers();
                setActivePhase(phase);
                const bool redirected = activePhase > phase;
                const bool stops = stopHere && !(redirected && !othersStopAt(activePhase));
                if (stops || offeredTriggers() > offersBefore) {
                    return true;
                }
                if (redirected) {
                    phase = activePhase; // SKIP-PHASE: the phase with the stop is skipped, so the pass goes on
                }
            }
        }
    }
    // Passing out of the end step: an extra end step queued after it (Y'shtola Rhul) starts here and the turn waits in
    // it. Only a pass gets here, so a concession or a departure (which call nextTurn() directly) never starts one.
    if (gameStarted && activePlayer != -1 && !force && beginExtraEndStep()) {
        return false;
    }
    nextTurn();
    return false;
}

void Server_Game::endTurnToCleanup()
{
    QMutexLocker locker(&gameMutex);

    // Every phase up to the end step is past: nothing is offered or stopped at for it, and the end-step hooks are done.
    constexpr int passed = (1 << (END_PHASE + 1)) - 1;
    rules->endStepHandled = true;
    rules->offeredPhasesThisTurn |= passed;
    rules->stopsNotifiedThisTurn |= passed;
    nextTurn();
}

int Server_Game::handSizeHeldPlayer() const
{
    return rules->handSizeHold;
}

bool Server_Game::hasKeptOpeningHand(int playerId) const
{
    return rules->keptPlayers.contains(playerId);
}

bool Server_Game::canMulligan(int playerId) const
{
    return gameStarted && !rules->keptPlayers.contains(playerId);
}

bool Server_Game::allPlayersKept() const
{
    const auto players = getPlayers();
    int seated = 0;
    for (const Server_AbstractPlayer *player : players) {
        if (!player || player->getConceded()) {
            continue;
        }
        ++seated;
        if (!rules->keptPlayers.contains(player->getPlayerId())) {
            return false;
        }
    }
    return seated > 0;
}

bool Server_Game::keepOpeningHand(int playerId, GameEventStorage &ges)
{
    QMutexLocker locker(&gameMutex);
    if (!gameStarted) {
        return false;
    }
    const auto players = getPlayers();
    const Server_AbstractPlayer *player = players.value(playerId, nullptr);
    if (!player || player->getConceded()) {
        return false;
    }
    if (rules->keptPlayers.contains(playerId)) {
        return true;
    }
    if (!rules->keptHandCardIds.contains(playerId)) {
        QSet<int> openingHandCards;
        if (const Server_CardZone *hand = player->getZones().value(ZoneNames::HAND, nullptr)) {
            for (const Server_Card *card : hand->getCards()) {
                openingHandCards.insert(card->getId());
            }
        }
        rules->keptHandCardIds.insert(playerId, openingHandCards);
    }
    rules->keptPlayers.insert(playerId);
    Event_PlayerPropertiesChanged event;
    event.mutable_player_properties()->set_kept_opening_hand(true);
    ges.enqueueGameEvent(event, playerId);
    finishPregameIfReady();
    return true;
}

void Server_Game::fixOpeningHandsAtStepOrTurn()
{
    QMutexLocker locker(&gameMutex);
    if (!gameStarted || startingPlayerId >= 0) {
        return;
    }
    const auto players = getPlayers();
    for (const Server_AbstractPlayer *player : players) {
        if (!player || player->getConceded() || rules->keptPlayers.contains(player->getPlayerId()) ||
            rules->keptHandCardIds.contains(player->getPlayerId())) {
            continue;
        }
        QSet<int> openingHandCards;
        if (const Server_CardZone *hand = player->getZones().value(ZoneNames::HAND, nullptr)) {
            for (const Server_Card *card : hand->getCards()) {
                openingHandCards.insert(card->getId());
            }
        }
        rules->keptHandCardIds.insert(player->getPlayerId(), openingHandCards);
    }
    startingPlayerId = pregameStartingPlayerId;
    const Server_AbstractPlayer *startingPlayer = players.value(startingPlayerId, nullptr);
    if (startingPlayerId < 0 || !startingPlayer || startingPlayer->getConceded()) {
        startingPlayerId = activePlayer;
    }
    if (startingPlayerId < 0) {
        for (int seat : seatOrder) {
            const Server_AbstractPlayer *candidate = players.value(seat, nullptr);
            if (candidate && !candidate->getConceded()) {
                startingPlayerId = seat;
                break;
            }
        }
    }
}

void Server_Game::suspendOpeningHandQuestionForMulligan(int playerId, GameEventStorage &ges)
{
    QMutexLocker locker(&gameMutex);
    rules->openingHandAsk.removeIf([playerId](const QPair<int, int> &ask) { return ask.first == playerId; });
    if (rules->pendingResolve && rules->pendingResolve->openingHand && rules->pendingResolve->casterId == playerId) {
        closePrompt(Event_PromptClosed::CANCELLED, QStringLiteral("the player took a mulligan"), ges);
    }
    rules->keptHandCardIds.remove(playerId);
}

void Server_Game::refreshOpeningHandQuestionAfterMulligan(int playerId, GameEventStorage &ges)
{
    QMutexLocker locker(&gameMutex);
    if (!gameStarted || !rules->openingHandOffered || rules->keptPlayers.contains(playerId)) {
        return;
    }
    QSet<int> openingHandCards;
    if (const Server_AbstractPlayer *player = getPlayers().value(playerId, nullptr)) {
        if (const Server_CardZone *hand = player->getZones().value(ZoneNames::HAND, nullptr)) {
            for (const Server_Card *card : hand->getCards()) {
                openingHandCards.insert(card->getId());
            }
        }
    }
    rules->keptHandCardIds.insert(playerId, openingHandCards);
    if (!automateCardEffects) {
        return;
    }
    const QList<QPair<int, int>> asks = openingHandAsksForOwner(playerId);
    if (!asks.isEmpty()) {
        QList<int> order = seatOrder;
        if (turnOrderReversed) {
            std::reverse(order.begin(), order.end());
        }
        const int startAt = order.indexOf(startingPlayerId);
        if (startAt > 0) {
            std::rotate(order.begin(), order.begin() + startAt, order.end());
        }
        const auto rankOf = [&order](int ownerId) {
            const int index = order.indexOf(ownerId);
            return index < 0 ? (1 << 30) : index;
        };
        const int myRank = rankOf(playerId);
        int insertAt = rules->openingHandAsk.size();
        for (int i = 0; i < rules->openingHandAsk.size(); ++i) {
            const int ownerId = rules->openingHandAsk.at(i).first;
            if (ownerId != playerId && rankOf(ownerId) > myRank) {
                insertAt = i;
                break;
            }
        }
        for (const QPair<int, int> &ask : asks) {
            rules->openingHandAsk.insert(insertAt++, ask);
        }
    }
    askOpeningHand(ges);
}

bool Server_Game::finishPregameIfReady()
{
    QMutexLocker locker(&gameMutex);
    if (!gameStarted || startingPlayerId >= 0 || !allPlayersKept()) {
        return false;
    }
    // All kept: the opening hands are fixed and so is the starting player, before any turn pass can move activePlayer.
    const auto players = getPlayers();
    startingPlayerId = pregameStartingPlayerId;
    const Server_AbstractPlayer *startingPlayer = players.value(startingPlayerId, nullptr);
    if (startingPlayerId < 0 || !startingPlayer || startingPlayer->getConceded()) {
        startingPlayerId = activePlayer;
    }
    if (startingPlayerId < 0) {
        for (int seat : seatOrder) {
            const Server_AbstractPlayer *candidate = players.value(seat, nullptr);
            if (candidate && !candidate->getConceded()) {
                startingPlayerId = seat;
                break;
            }
        }
    }
    return true;
}

bool Server_Game::keepHandSize(int playerId, GameEventStorage &ges)
{
    QMutexLocker locker(&gameMutex);
    if (rules->handSizeHold == -1 || rules->handSizeHold != playerId || playerId != activePlayer) {
        return false;
    }
    const auto *hand =
        getPlayers().value(playerId) ? getPlayers().value(playerId)->getZones().value(ZoneNames::HAND) : nullptr;
    Event_GameLogNotice notice;
    notice.set_notice_type(Event_GameLogNotice::HAND_SIZE_KEPT);
    notice.set_value(hand ? hand->getCards().size() : 0);
    notice.set_limit(rules->handSizeHoldLimit);
    ges.enqueueGameEvent(notice, playerId);
    ges.flushToGame(this);
    nextTurn(true);
    return true;
}

bool Server_Game::releaseHandSizeHoldIfMet(GameEventStorage &ges)
{
    QMutexLocker locker(&gameMutex);
    if (rules->handSizeHold == -1 || !gameStarted) {
        return false;
    }
    auto *player = qobject_cast<Server_Player *>(getPlayers().value(rules->handSizeHold));
    if (!player || player->getConceded() || rules->handSizeHold != activePlayer) {
        nextTurn(); // clears the hold and goes on
        return true;
    }
    const int limit = handSizeLimit(player);
    const Server_CardZone *hand = player->getZones().value(ZoneNames::HAND);
    if (limit >= 0 && hand && hand->getCards().size() > limit) {
        return false; // still over (the limit may have changed: the next notice names it)
    }
    if (!waitingTriggers().isEmpty()) {
        return false; // #3313: a trigger of the discard is dealt with first; the command that clears it comes back here
    }
    ges.flushToGame(this);
    nextTurn();
    return true;
}

int Server_Game::cleanupTriggerHeldPlayer() const
{
    return rules->cleanupTriggerHold;
}

bool Server_Game::releaseCleanupTriggerHoldIfMet(GameEventStorage &ges)
{
    QMutexLocker locker(&gameMutex);
    if (rules->cleanupTriggerHold == -1 || !gameStarted) {
        return false;
    }
    // The offered trigger is dealt with once nothing is left on any stack (resolved, declined or moved away).
    if (!waitingTriggers(/*abilities=*/true).isEmpty()) {
        return false;
    }
    ges.flushToGame(this);
    nextTurn(); // cleanup runs again, then the turn goes on
    return true;
}

namespace
{
/// BEGIN-TURN-SKIP: whether a permanent on the board skips @p turnPlayerId's extra turn
/// (rules::ReplacementSpec::ExtraTurnSkip: "if a player would begin an extra turn, that player skips that turn
/// instead"). The line's controller may be that player, an opponent, or (unnamed) every player.
bool standingSkipsExtraTurn(const Server_Game &game, const rules::CardScriptLibrary *library, int turnPlayerId)
{
    if (!library) {
        return false;
    }
    for (Server_AbstractPlayer *each : game.getPlayers()) {
        const auto *player = qobject_cast<const Server_Player *>(each);
        const Server_CardZone *table =
            (player && !player->getConceded()) ? player->getZones().value(ZoneNames::TABLE) : nullptr;
        for (const Server_Card *permanent : table ? table->getCards() : QList<Server_Card *>()) {
            if (permanent->getFaceDown() || permanent->isOfferedTrigger() || !serverrules::exists(permanent)) {
                continue;
            }
            const auto skips = [&](const rules::CardFace *face) {
                return face && std::any_of(face->replacements.cbegin(), face->replacements.cend(),
                                           [&](const rules::ScriptAbility &r) {
                                               const auto spec = rules::cachedReplacementSpec(*face, r);
                                               return spec.kind == rules::ReplacementSpec::ExtraTurnSkipLine &&
                                                      spec.extraTurnSkip.appliesTo(turnPlayerId, player->getPlayerId());
                                           });
            };
            // faceOf also looks for ability loss, which reads the whole board: only a card with such a line asks.
            if (skips(serverrules::textBoxFaceOf(*library, permanent)) &&
                skips(serverrules::faceOf(*library, permanent))) {
                return true;
            }
        }
    }
    return false;
}
} // namespace

namespace
{
/// Whether @p id is a player still in the game (not conceded).
bool livePlayerId(const QMap<int, Server_AbstractPlayer *> &players, int id)
{
    const Server_AbstractPlayer *p = players.value(id, nullptr);
    return p && !p->getConceded();
}
} // namespace

QList<int> Server_Game::liveSeatOrder() const
{
    if (seatOrder.isEmpty()) {
        return {};
    }
    const QMap<int, Server_AbstractPlayer *> players = getPlayers();
    QList<int> seats;
    for (int id : seatOrder) {
        if (livePlayerId(players, id)) {
            seats.append(id);
        }
    }
    // A live player without a seat follows the seated ones by id, as nextTurn() does.
    for (auto it = players.cbegin(); it != players.cend(); ++it) {
        if (it.value() && !it.value()->getConceded() && !seats.contains(it.key())) {
            seats.append(it.key());
        }
    }
    return seats;
}

QList<int> Server_Game::seatsFrom(int fromId, int step) const
{
    if (seatOrder.isEmpty() || (step != SEAT_STEP_LEFT && step != SEAT_STEP_RIGHT)) {
        return {};
    }
    const QMap<int, Server_AbstractPlayer *> players = getPlayers();
    // The seat history still places a player who just left (CR 800.4m); otherwise the seat order does.
    QList<int> base = seatOrder;
    if (!base.contains(fromId) && seatHistory.contains(fromId)) {
        base = seatHistory;
    }
    for (auto it = players.cbegin(); it != players.cend(); ++it) {
        if (it.value() && !it.value()->getConceded() && !base.contains(it.key())) {
            base.append(it.key());
        }
    }
    const qsizetype count = base.size();
    const qsizetype anchor = base.indexOf(fromId);
    if (count == 0 || anchor < 0) {
        return {};
    }
    const bool anchorLive = livePlayerId(players, fromId);
    QList<int> out;
    for (qsizetype offset = anchorLive ? 0 : 1; offset < count + (anchorLive ? 0 : 1); ++offset) {
        const qsizetype at = ((anchor + step * offset) % count + count) % count;
        const int id = base.at(at);
        if (livePlayerId(players, id)) {
            out.append(id);
        }
    }
    return out;
}

int Server_Game::nextSeatFrom(int fromId, int step) const
{
    const QList<int> seats = seatsFrom(fromId, step);
    if (seats.isEmpty()) {
        return -1;
    }
    if (seats.first() == fromId) {
        return seats.size() > 1 ? seats.at(1) : -1;
    }
    return seats.first();
}

void Server_Game::nextTurn(bool force)
{
    QMutexLocker locker(&gameMutex);

    if (participants.isEmpty()) {
        qWarning() << "Server_Game::nextTurn was called while players is empty; gameId = " << gameId;
        return;
    }

    auto players = getPlayers();
    // A held cleanup resumes here: the end step and the cleanup hooks ran when it began and do not run again.
    const bool resumingHandHold = rules->handSizeHold != -1;
    const bool resumingTriggerHold = rules->cleanupTriggerHold != -1;
    const bool resumingCleanup = resumingHandHold || resumingTriggerHold;
    if (resumingCleanup) {
        const int heldId = resumingHandHold ? rules->handSizeHold : rules->cleanupTriggerHold;
        Server_AbstractPlayer *held = players.value(heldId);
        if (!gameStarted || heldId != activePlayer || !held || held->getConceded()) {
            rules->handSizeHold = -1; // the held player conceded or left, or the game moved on: nothing to wait for
            rules->handSizeHoldLimit = -1;
            rules->cleanupTriggerHold = -1;
        }
    }
    // CLEANUP-WAIT: a trigger offered in the cleanup step and still on the stack keeps the turn there (CR 514.3a).
    // A pass only re-sends the cleanup; releaseCleanupTriggerHoldIfMet() comes back once nothing is offered.
    if (rules->cleanupTriggerHold != -1 && !force && !waitingTriggers(/*abilities=*/true).isEmpty()) {
        return;
    }
    const bool resuming = rules->handSizeHold != -1 || rules->cleanupTriggerHold != -1;
    if (gameStarted && activePlayer != -1 && !resuming) {
        undoentries::captureKeyframe(this); // the table as this turn ends: a rewind to the Next turn entry restores it
    }

    // A turn passed before its end step still had one: offer the phases it skipped, for the outgoing player.
    // Game start (no active player), leaving and conceding don't get here with a live outgoing player.
    if (gameStarted && activePlayer != -1 && !resuming) {
        Server_AbstractPlayer *outgoing = players.value(activePlayer);
        if (outgoing && !outgoing->getConceded()) {
            offerPhaseTriggers(activePhase, END_PHASE, activePlayer);
            // Stops for the phases it skips too (the end step); Cockatrice has no phase number for cleanup.
            notifyPhaseStops(activePhase, END_PHASE);
        }
    }

    // Finish the outgoing turn (end step if it was skipped, then cleanup) before the next one starts, so the log
    // reads in order. Commander rules also hold the turn while the active player's hand is over its limit; every
    // ruleset holds it while a trigger offered in the cleanup step is still to be dealt with (CR 514.3a). A
    // conceding player's zones are already gone, so skip them.
    if (gameStarted && activePlayer != -1) {
        Server_AbstractPlayer *outgoing = players.value(activePlayer);
        if (outgoing && !outgoing->getConceded()) {
            GameEventStorage ges;
            bool held = false;
            if (resuming) {
                // The held cleanup runs again: nothing new is offered (the phase was offered once this turn), and
                // the hand is judged against the limit as it is now.
                rules->cleanupTriggerHold = -1;
                auto *player = qobject_cast<Server_Player *>(outgoing);
                const int limit = player ? handSizeLimit(player) : -1;
                const Server_CardZone *hand = outgoing->getZones().value(ZoneNames::HAND);
                held = commanderRules && !force && limit >= 0 && hand && hand->getCards().size() > limit;
                if (held) {
                    announceHandSize(player, ges);
                    rules->handSizeHold = activePlayer;
                }
            } else {
                if (commanderRules && !rules->endStepHandled) {
                    runEndStepHooks();
                }
                held = runCleanupHooks(ges) && !force;
                if (!force && rules->cleanupTriggerHold != -1) {
                    held = true; // the offered cleanup trigger waits on the stack
                }
            }
            if (held) {
                // Cockatrice has no cleanup phase: the turn waits at its last one (the end step).
                if (activePhase != END_PHASE) {
                    activePhase = END_PHASE;
                    Event_SetActivePhase phaseEvent;
                    phaseEvent.set_phase(activePhase);
                    ges.enqueueGameEvent(phaseEvent, -1);
                }
                if (rules->cleanupTriggerHold == -1) {
                    rules->handSizeHold = activePlayer;
                }
                ges.sendToGame(this);
                return;
            }
            ges.sendToGame(this);
        }
    }
    rules->handSizeHold = -1;
    rules->handSizeHoldLimit = -1;
    rules->cleanupTriggerHold = -1;

    // Advance in seat order, not id order, so shuffles/reorders change the
    // turn sequence while ids stay stable.
    QList<int> keys;
    keys.reserve(players.size());
    for (int id : seatOrder) {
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
        room && room->getServer() ? room->getServer()->getCardScriptLibrary() : nullptr;
    // Whether an extra or a skipped turn of this player can be handled here: false when a line the server can't apply
    // may change how their turn begins.
    const auto turnAllowed = [this, &players, standingLibrary](int playerId) {
        const effectsupport::EventSubject whose{qobject_cast<Server_Player *>(players.value(playerId)), {}};
        return !automateCardEffects || !gameStarted || !standingLibrary ||
               effectsupport::eventGate(this, *standingLibrary, serverrules::livePlayers(this),
                                        rules::ReplacementSpec::BeginTurnEvent, nullptr, {}, {}, false, false, {},
                                        QStringLiteral("BeginTurn"), QStringLiteral("nextTurn"), nullptr, whose)
                   .allowed();
    };
    // CR 500.7: extra turns go first, the most recently added one before the others. A turn its player skips
    // (500.11) is not taken, and the next one in the queue is.
    while (!rules->extraTurnQueue.isEmpty() && turnAllowed(rules->extraTurnQueue.constLast().playerId)) {
        const RulesState::PendingExtraTurn extraTurn = rules->extraTurnQueue.takeLast();
        const int extraPlayer = extraTurn.playerId;
        Server_AbstractPlayer *extra = players.value(extraPlayer);
        // BEGIN-TURN-SKIP: a standing "that player skips that turn instead" line drops the extra turn.
        if (standingSkipsExtraTurn(*this, standingLibrary, extraPlayer) || !extra || extra->getConceded() ||
            takeSkippedTurn(extraPlayer)) {
            continue;
        }
        rolledFirstPlayer = -1;
        rules->startingExtraTurn = true;
        rules->startingExtraTurnSkipUntap = extraTurn.skipUntap;
        rules->startingExtraTurnDelayed = extraTurn.delayedTrigger;
        setActivePlayer(extraPlayer);
        rules->startingExtraTurn = false;
        rules->startingExtraTurnSkipUntap = false;
        rules->startingExtraTurnDelayed.reset();
        return;
    }
    int listPos = -1;
    if (activePlayer != -1) {
        // The seat order resumes after the last regular turn, not after an extra turn.
        const int fromSeat = rules->lastRegularTurnPlayer != -1 ? rules->lastRegularTurnPlayer : activePlayer;
        listPos = keys.indexOf(fromSeat);
        if (listPos < 0) {
            // The seat left the game: continue from the next remaining seat after it, in the turn direction.
            const int leftAt = seatHistory.indexOf(fromSeat);
            for (int step = 1; leftAt >= 0 && step < seatHistory.size(); ++step) {
                const int at = turnOrderReversed ? (leftAt + seatHistory.size() - step) % seatHistory.size()
                                                 : (leftAt + step) % seatHistory.size();
                const int target = keys.indexOf(seatHistory.at(at));
                if (target >= 0) {
                    // Step from the seat before it so the loop below lands on it.
                    listPos = target + (turnOrderReversed ? 1 : -1);
                    break;
                }
            }
        }
    } else if (keys.contains(rolledFirstPlayer)) {
        // Step from the seat before the roll-off winner so the loop below lands on them.
        listPos = keys.indexOf(rolledFirstPlayer) + (turnOrderReversed ? 1 : -1);
    }
    rolledFirstPlayer = -1;
    do {
        if (turnOrderReversed) {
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
    } while (players.value(keys[listPos])->getConceded() ||
             (getTurnsToSkip(keys[listPos]) > 0 && turnAllowed(keys[listPos]) && takeSkippedTurn(keys[listPos])));

    // CR 800.4m: the seats of players who left (or conceded) between the last turn and this one are passed over, but
    // their turns would have begun: effects waiting for them end there, in turn order.
    rules->pendingSkippedSeats.clear();
    const QList<int> &history = seatHistory.isEmpty() ? keys : seatHistory;
    const int from = rules->lastRegularTurnPlayer != -1 ? rules->lastRegularTurnPlayer : activePlayer;
    int pos = history.indexOf(from);
    if (activePlayer != -1 && pos >= 0 && history.contains(keys[listPos])) {
        for (int step = 0; step < history.size(); ++step) {
            pos = turnOrderReversed ? (pos + history.size() - 1) % history.size() : (pos + 1) % history.size();
            const int seat = history.at(pos);
            if (seat == keys[listPos]) {
                break;
            }
            const Server_AbstractPlayer *there = players.value(seat, nullptr);
            if (!there || there->getConceded()) {
                rules->pendingSkippedSeats.append(seat);
            }
        }
    }

    setActivePlayer(keys[listPos]);
}

void Server_Game::addExtraTurns(int playerId, int count, bool skipUntap, const EffectStatic *delayedTrigger)
{
    QMutexLocker locker(&gameMutex);
    const std::optional<EffectStatic> entry =
        delayedTrigger ? std::optional<EffectStatic>(*delayedTrigger) : std::nullopt;
    for (int i = 0; i < count; ++i) {
        rules->extraTurnQueue.append({playerId, skipUntap, entry});
    }
}

bool Server_Game::removeExtraTurns(int playerId, int count)
{
    QMutexLocker locker(&gameMutex);
    int matching = 0;
    for (const RulesState::PendingExtraTurn &entry : rules->extraTurnQueue) {
        matching += entry.playerId == playerId ? 1 : 0;
    }
    if (matching < count) {
        return false;
    }
    for (int i = 0; i < count; ++i) {
        for (int index = rules->extraTurnQueue.size() - 1; index >= 0; --index) {
            if (rules->extraTurnQueue.at(index).playerId == playerId) {
                rules->extraTurnQueue.removeAt(index);
                break;
            }
        }
    }
    return true;
}

void Server_Game::addTurnsToSkip(int playerId, int count)
{
    QMutexLocker locker(&gameMutex);
    rules->turnsToSkip[playerId] += count;
}

bool Server_Game::removeTurnsToSkip(int playerId, int count)
{
    QMutexLocker locker(&gameMutex);
    const int left = rules->turnsToSkip.value(playerId, 0);
    if (left < count) {
        return false;
    }
    if (left == count) {
        rules->turnsToSkip.remove(playerId);
    } else {
        rules->turnsToSkip[playerId] = left - count;
    }
    return true;
}

bool Server_Game::takeSkippedTurn(int playerId)
{
    const int left = rules->turnsToSkip.value(playerId, 0);
    if (left <= 0) {
        return false;
    }
    removeTurnsToSkip(playerId, 1);
    return true;
}

int Server_Game::addExtraPhase(int afterPhase,
                               int startPhase,
                               int exitPhase,
                               int followedByPhase,
                               int count,
                               std::function<void()> onStart)
{
    QMutexLocker locker(&gameMutex);
    RulesState::ExtraPhaseEntry entry;
    entry.id = rules->nextExtraPhaseId++;
    entry.afterPhase = afterPhase;
    entry.startPhase = startPhase;
    entry.exitPhase = exitPhase;
    entry.followedByPhase = followedByPhase;
    entry.remaining = count;
    entry.onStart = std::move(onStart);
    rules->extraPhaseQueue.append(entry);
    rules->extraPhasesDirty = true;
    return entry.id;
}

bool Server_Game::beginExtraEndStep()
{
    QMutexLocker locker(&gameMutex);
    if (!gameStarted || activePlayer == -1 || activePhase != END_PHASE) {
        return false;
    }
    bool owed = false;
    for (const RulesState::ExtraPhaseEntry &entry : rules->extraPhaseQueue) {
        owed = owed || (entry.remaining > 0 && ((!entry.active && entry.afterPhase == END_PHASE) ||
                                                (entry.active && entry.exitPhase == END_PHASE)));
    }
    if (!owed) {
        return false;
    }
    // A replacement that stops the phase from beginning leaves the queue to the turn change, which clears it.
    if (automateCardEffects) {
        if (const rules::CardScriptLibrary *library =
                room && room->getServer() ? room->getServer()->getCardScriptLibrary() : nullptr) {
            if (!::beginPhaseAllowed(this, *library, QStringLiteral("beginExtraEndStep"))) {
                return false;
            }
        }
    }
    ++editTurnHistory().endStepsFinished;
    // Leaving the end step forward: the queue sends the game back to the start of the extra end step, and
    // setActivePhase treats that as leaving and entering a step (mana empties, end-step bookkeeping starts over).
    setActivePhase(END_PHASE + 1);
    if (activePhase != END_PHASE) {
        return false; // a skip or a replacement moved it elsewhere: carry on from where it is
    }
    offerPhaseTriggers(END_PHASE, END_PHASE, activePlayer);
    return true;
}

bool Server_Game::removeExtraPhase(int id)
{
    QMutexLocker locker(&gameMutex);
    for (int i = 0; i < rules->extraPhaseQueue.size(); ++i) {
        if (rules->extraPhaseQueue.at(i).id != id) {
            continue;
        }
        if (rules->extraPhaseQueue.at(i).active) {
            return false;
        }
        rules->extraPhaseQueue.removeAt(i);
        rules->extraPhasesDirty = true;
        return true;
    }
    return false;
}

bool Server_Game::extraPhaseStarted(int id) const
{
    for (const RulesState::ExtraPhaseEntry &entry : rules->extraPhaseQueue) {
        if (entry.id == id) {
            return entry.active;
        }
    }
    return true; // gone: every copy already ran
}

void Server_Game::forgetPhasesReached(int firstPhase, int lastPhase)
{
    // An extra phase is a new step of its own (CR 500.8): its "at the beginning of" triggers and phase stops happen
    // again, though the same step earlier this turn already used them.
    for (int phase = qMax(0, firstPhase); phase <= lastPhase && phase < 31; ++phase) {
        rules->offeredPhasesThisTurn &= ~(1 << phase);
        rules->stopsNotifiedThisTurn &= ~(1 << phase);
    }
}

int Server_Game::addPhaseSkip(int playerId, int firstPhase, int lastPhase, PhaseSkipSpan span)
{
    quint32 mask = 0;
    for (int phase = qMax(0, firstPhase); phase <= lastPhase && phase < 31; ++phase) {
        mask |= 1u << phase;
    }
    return addPhaseSkip(playerId, mask, span);
}

int Server_Game::addPhaseSkip(int playerId, quint32 phaseMask, PhaseSkipSpan span)
{
    QMutexLocker locker(&gameMutex);
    RulesState::PhaseSkipEntry entry;
    entry.id = rules->nextPhaseSkipId++;
    entry.playerId = playerId;
    entry.phaseMask = phaseMask;
    entry.span = span;
    entry.live = span != PhaseSkipSpan::WholeNextTurn;
    rules->phaseSkips.append(entry);
    return entry.id;
}

bool Server_Game::removePhaseSkip(int id)
{
    QMutexLocker locker(&gameMutex);
    return rules->phaseSkips.removeIf(
               [id](const RulesState::PhaseSkipEntry &entry) { return entry.id == id && !entry.used; }) > 0;
}

bool Server_Game::phaseSkipUnused(int id) const
{
    for (const RulesState::PhaseSkipEntry &entry : rules->phaseSkips) {
        if (entry.id == id) {
            return !entry.used;
        }
    }
    return false; // used up, or over with its turn
}

int Server_Game::getPhaseSkipCount(int playerId) const
{
    int count = 0;
    for (const RulesState::PhaseSkipEntry &entry : rules->phaseSkips) {
        count += entry.playerId == playerId ? 1 : 0;
    }
    return count;
}

void Server_Game::turnOverPhaseSkips()
{
    rules->phaseSkips.removeIf(
        [](const RulesState::PhaseSkipEntry &entry) { return entry.live && entry.span != PhaseSkipSpan::NextOne; });
    for (RulesState::PhaseSkipEntry &entry : rules->phaseSkips) {
        entry.live = entry.live || entry.playerId == activePlayer;
    }
}

namespace
{
/// BEGINPHASE-SKIP: whether a permanent on the board skips @p phase of the active player's turn
/// (rules::BeginPhaseSkip): the line's controller may be that player, an opponent, or (unnamed) every player.
bool standingSkipsPhase(const Server_Game &game, const rules::CardScriptLibrary *library, int phase)
{
    const auto *active = qobject_cast<const Server_Player *>(game.getPlayers().value(game.getActivePlayer(), nullptr));
    if (!library || !active) {
        return false;
    }
    const Server_CardZone *activeHand = active->getZones().value(ZoneNames::HAND);
    const bool activeHellbent = !activeHand || activeHand->getCards().isEmpty();
    for (Server_AbstractPlayer *each : game.getPlayers()) {
        const auto *player = qobject_cast<const Server_Player *>(each);
        const Server_CardZone *table =
            (player && !player->getConceded()) ? player->getZones().value(ZoneNames::TABLE) : nullptr;
        for (const Server_Card *permanent : table ? table->getCards() : QList<Server_Card *>()) {
            if (permanent->getFaceDown() || permanent->isOfferedTrigger() || !serverrules::exists(permanent)) {
                continue;
            }
            const auto skips = [&](const rules::CardFace *face) {
                return face && std::any_of(face->replacements.cbegin(), face->replacements.cend(),
                                           [&](const rules::ScriptAbility &r) {
                                               const auto skip = rules::BeginPhaseSkip::parse(r);
                                               return skip.phase == phase &&
                                                      skip.appliesTo(active->getPlayerId(), player->getPlayerId(),
                                                                     activeHellbent);
                                           });
            };
            // faceOf also looks for ability loss, which reads the whole board: only a card with such a line asks.
            if (skips(serverrules::textBoxFaceOf(*library, permanent)) &&
                skips(serverrules::faceOf(*library, permanent))) {
                return true;
            }
        }
    }
    return false;
}
} // namespace

int Server_Game::takePhaseSkip(int origin, int newPhase, bool *redirect)
{
    if (redirect) {
        *redirect = false;
    }
    if (!automateCardEffects || !gameStarted) {
        return -1;
    }
    // BEGINPHASE-SKIP: a permanent's "skip your draw step" line skips that step of the matching player's turn every
    // time and is never used up, so it goes before the queued skips (which stay for a later turn). Any step or phase
    // may be skipped (`Phase$ Untap`, `Upkeep`, ...); a move that lands in one is redirected past it.
    const rules::CardScriptLibrary *standingLibrary =
        room && room->getServer() ? room->getServer()->getCardScriptLibrary() : nullptr;
    if (newPhase > origin || origin < 0) {
        if (standingSkipsPhase(*this, standingLibrary, newPhase)) {
            rules->offeredPhasesThisTurn |= 1 << newPhase;
            rules->stopsNotifiedThisTurn |= 1 << newPhase;
            if (redirect) {
                *redirect = true;
            }
            return newPhase;
        }
    }
    QList<phasetrack::Skip> view;
    for (const RulesState::PhaseSkipEntry &entry : rules->phaseSkips) {
        const bool applies = entry.live && entry.playerId == activePlayer;
        view.append({applies ? entry.phaseMask : 0u, int(entry.span)});
    }
    // One skip is used per step or phase skipped (CR 614.10a: two "skip your next" effects skip the next two). A move
    // that passes a skipped one without landing in it still uses it up: a manual jump past draw or combat spends it.
    const phasetrack::SkipMatch match = phasetrack::matchSkip(view, origin, newPhase);
    if (match.index == -1) {
        return -1;
    }
    const RulesState::PhaseSkipEntry taken = rules->phaseSkips.at(match.index);
    if (taken.span == PhaseSkipSpan::NextOne || taken.span == PhaseSkipSpan::NextOneThisTurn) {
        rules->phaseSkips.removeAt(match.index);
    } else {
        rules->phaseSkips[match.index].used = true;
    }
    // Nothing happens in a skipped step: no "at the beginning of" offers and no stop notices for it.
    for (int phase = match.runStart; phase <= match.runEnd; ++phase) {
        rules->offeredPhasesThisTurn |= 1 << phase;
        rules->stopsNotifiedThisTurn |= 1 << phase;
    }
    if (redirect) {
        *redirect = match.redirect;
    }
    return match.redirect ? match.runEnd : newPhase;
}

bool Server_Game::takeUntapStepSkip()
{
    if (!automateCardEffects || !gameStarted) {
        return false;
    }
    // A turn's untap step is entered from no phase (the previous turn's last phase is not "before" it), so a skip for
    // it is read from -1 rather than from the phase the game was left in.
    return takePhaseSkip(-1, 0) != -1;
}

int Server_Game::redirectPhase(int intendedPhase)
{
    // Extra phases come first: one inserted before the regular phase is the next one, so it is what a pending skip
    // skips. A skipped phase is then left at its end like one that was played, which brings the next inserted phase
    // or the place the game was headed to; that one may be skipped too. Each round uses up a skip or an inserted copy.
    int fromPhase = activePhase;
    while (true) {
        RulesState::ExtraPhaseRedirect redirect;
        redirect.origin = fromPhase;
        const int newPhase = rules->takeExtraPhaseRedirect(*this, fromPhase, intendedPhase, redirect);
        bool skipRedirect = false;
        const int skippedTo = takePhaseSkip(redirect.origin, newPhase, &skipRedirect);
        if (skippedTo == -1 || !skipRedirect) {
            return newPhase;
        }
        rules->startingExtraPhase = {}; // a skipped extra phase never begins
        fromPhase = redirect.began ? qMin(redirect.exitPhase, skippedTo) : skippedTo;
        intendedPhase = fromPhase + 1;
    }
}

int Server_Game::RulesState::takeExtraPhaseRedirect(Server_Game &game,
                                                    int fromPhase,
                                                    int intendedPhase,
                                                    ExtraPhaseRedirect &redirect)
{
    const auto begin = [this, &game, &redirect](const ExtraPhaseEntry &entry) {
        redirect.began = true;
        redirect.exitPhase = entry.exitPhase;
        redirect.origin = -1;
        extraPhasesDirty = true;
        startingExtraPhase = entry.onStart;
        game.forgetPhasesReached(entry.startPhase, entry.exitPhase);
        return entry.startPhase;
    };
    for (int i = 0; i < extraPhaseQueue.size(); ++i) {
        ExtraPhaseEntry &entry = extraPhaseQueue[i];
        // Leaving the insertion point forward, with a copy still owed: jump to the extra phase's start instead,
        // remembering what the game was headed to so a later default resume can go there instead of wherever the
        // inserted phase's own normal successor would otherwise be.
        if (!entry.active && entry.afterPhase == fromPhase && intendedPhase > fromPhase && entry.remaining > 0) {
            entry.capturedResumePhase = intendedPhase;
            --entry.remaining;
            entry.active = true;
            return begin(entry);
        }
        // Leaving the inserted phase(s) forward: another copy if one is still owed, else resume and drop the entry.
        if (entry.active && entry.exitPhase == fromPhase && intendedPhase > fromPhase) {
            if (entry.remaining > 0) {
                --entry.remaining;
                return begin(entry);
            }
            const int resumePhase = entry.followedByPhase != -1 ? entry.followedByPhase : entry.capturedResumePhase;
            redirect.origin = entry.followedByPhase != -1 ? -1 : entry.afterPhase;
            const int finishedAfter = entry.afterPhase;
            const int finishedExit = entry.exitPhase;
            const bool followedBySomething = entry.followedByPhase != -1;
            extraPhaseQueue.removeAt(i);
            extraPhasesDirty = true;
            // Another copy queued at the same insertion point (a copied trigger) starts now, resuming where this
            // one would have gone, instead of being dropped.
            if (finishedExit == fromPhase && !followedBySomething) {
                for (ExtraPhaseEntry &next : extraPhaseQueue) {
                    if (!next.active && next.afterPhase == finishedAfter && next.remaining > 0) {
                        next.capturedResumePhase = resumePhase;
                        --next.remaining;
                        next.active = true;
                        return begin(next);
                    }
                }
            }
            return resumePhase;
        }
    }
    return intendedPhase;
}

int Server_Game::rollForFirstPlayer(const QList<int> &seatedIds, GameEventStorage &ges)
{
    QList<int> contenders = seatedIds;
    for (int round = 0; contenders.size() > 1 && round < MAX_FIRST_PLAYER_ROLLS; ++round) {
        int best = 0;
        QList<int> leaders;
        for (int id : contenders) {
            const int roll = static_cast<int>(rng->rand(1, 20));
            Event_RollDie event;
            event.set_sides(20);
            event.set_value(roll);
            event.add_values(roll);
            ges.enqueueGameEvent(event, id);
            if (roll > best) {
                best = roll;
                leaders = {id};
            } else if (roll == best) {
                leaders.append(id);
            }
        }
        contenders = leaders;
    }
    return contenders.value(0, -1);
}

void Server_Game::stackCardAdded(int playerId, int cardId)
{
    StackRef ref{playerId, cardId, rules->commandSerial};
    rules->stackOrder.removeAll(ref);
    if (rules->hasLastRemovedStack && rules->lastRemovedStack == ref) {
        // Same card re-entering a stack in this command (an owner reordering): keep its slot.
        ref.batch = rules->lastRemovedStack.batch;
        rules->stackOrder.insert(qBound(0, rules->lastRemovedStackIndex, int(rules->stackOrder.size())), ref);
    } else {
        rules->stackOrder.append(ref);
    }
    rules->hasLastRemovedStack = false;
    rules->stackDirty = true;
}

void Server_Game::stackCardRemoved(int playerId, int cardId)
{
    const StackRef ref{playerId, cardId};
    const int index = int(rules->stackOrder.indexOf(ref));
    if (index < 0) {
        return;
    }
    rules->hasLastRemovedStack = true;
    rules->lastRemovedStack = rules->stackOrder.takeAt(index);
    rules->lastRemovedStackIndex = index;
    rules->stackDirty = true;
    rules->leftStackBatches.insert({playerId, cardId}, rules->lastRemovedStack.batch);
}

void Server_Game::stackPurgePlayer(int playerId)
{
    const qsizetype before = rules->stackOrder.size();
    rules->stackOrder.removeIf([playerId](const StackRef &ref) { return ref.playerId == playerId; });
    rules->hasLastRemovedStack = false;
    if (rules->stackOrder.size() != before) {
        rules->stackDirty = true;
    }
}

void Server_Game::setStackSlot(int playerId, int cardId, int index)
{
    const StackRef ref{playerId, cardId};
    if (index < 0 || !rules->stackOrder.contains(ref)) {
        return;
    }
    StackRef entry = rules->stackOrder.takeAt(rules->stackOrder.indexOf(ref));
    // An undo puts an object back: it is still simultaneous with what it was put on the stack with (CR 603.3b).
    entry.batch = rules->leftStackBatches.value({playerId, cardId}, entry.batch);
    rules->stackOrder.insert(qBound(0, index, int(rules->stackOrder.size())), entry);
    rules->stackDirty = true;
}

void Server_Game::renameStackCard(int playerId, int oldCardId, int newCardId)
{
    if (oldCardId == newCardId) {
        return;
    }
    const StackRef oldRef{playerId, oldCardId};
    const int index = int(rules->stackOrder.indexOf(oldRef));
    if (index < 0) {
        return;
    }
    const StackRef newRef{playerId, newCardId, rules->stackOrder[index].batch};
    rules->stackOrder[index] = newRef;
    if (rules->hasLastRemovedStack && rules->lastRemovedStack == oldRef) {
        rules->lastRemovedStack = newRef;
    }
    rules->stackDirty = true;
}

int Server_Game::globalStackIndexOf(int playerId, int cardId) const
{
    return int(rules->stackOrder.indexOf(StackRef{playerId, cardId}));
}

bool Server_Game::resolveHistoryChanged() const
{
    if (rules->resolveHistory.size() != rules->publishedResolveIds.size()) {
        return true;
    }
    for (int i = 0; i < rules->resolveHistory.size(); ++i) {
        if (rules->resolveHistory.at(i).id != rules->publishedResolveIds.at(i)) {
            return true;
        }
    }
    return false;
}

void Server_Game::flushRulesState(GameEventStorage &ges)
{
    rules->hasLastRemovedStack = false;
    if (resolveHistoryChanged()) {
        rules->publishedResolveIds.clear();
        for (const ResolveRecord &record : rules->resolveHistory) {
            rules->publishedResolveIds.append(record.id);
        }
        // #2088: a face-down spell is named only for its controller and a judge (CR 708.6), so each viewer gets an
        // event with their own label. Without a hidden record one event serves everyone.
        const bool anyHidden = std::any_of(rules->resolveHistory.cbegin(), rules->resolveHistory.cend(),
                                           [](const ResolveRecord &record) { return record.spellNameHidden; });
        if (!anyHidden) {
            Event_ResolveHistoryChanged event;
            fillResolveHistoryEntries(rules->resolveHistory, event.mutable_entries(), -1, true);
            ges.enqueueGameEvent(event, -1);
        } else {
            QList<int> omniscientIds;
            for (Server_AbstractParticipant *participant : participants) {
                if (!participant) {
                    continue;
                }
                if (participant->isJudge() || (participant->isSpectator() && spectatorsSeeEverything)) {
                    omniscientIds.append(participant->getPlayerId()); // the full event below, after everyone else's
                    continue;
                }
                if (participant->isTestPlayer()) {
                    continue; // #2325: no session to send to, and its controller keeps their own view
                }
                Event_ResolveHistoryChanged event;
                fillResolveHistoryEntries(rules->resolveHistory, event.mutable_entries(), participant->getPlayerId(),
                                          false);
                ges.enqueueGameEvent(event, participant->getPlayerId(), GameEventStorageItem::SendToPrivate,
                                     participant->getPlayerId());
            }
            // One full-view event per omniscient participant, addressed to each of them in turn.
            Event_ResolveHistoryChanged fullView;
            fillResolveHistoryEntries(rules->resolveHistory, fullView.mutable_entries(), -1, true);
            for (int omniscientId : omniscientIds) {
                ges.enqueueGameEvent(fullView, omniscientId, GameEventStorageItem::SendToPrivate, omniscientId);
            }
        }
    }
    const QList<int> resolvers = stackResolvers();
    if (rules->stackDirty || resolvers != rules->publishedStackResolvers) {
        rules->stackDirty = false;
        rules->publishedStackResolvers = resolvers;
        Event_StackChanged event;
        fillStackOrder(rules->stackOrder, resolvers, event.mutable_stack_order());
        ges.enqueueGameEvent(event, -1);
    }
    if (rules->extraPhasesDirty) {
        rules->extraPhasesDirty = false;
        Event_GameStateChanged stateEvent;
        stateEvent.set_turn_order_reversed(turnOrderReversed);
        for (int i = rules->extraTurnQueue.size() - 1; i >= 0; --i) {
            stateEvent.add_extra_turn_players(rules->extraTurnQueue.at(i).playerId);
        }
        for (auto it = rules->turnsToSkip.constBegin(); it != rules->turnsToSkip.constEnd(); ++it) {
            for (int n = 0; n < it.value(); ++n) {
                stateEvent.add_skip_turn_players(it.key());
            }
        }
        for (const RulesState::ExtraPhaseEntry &entry : rules->extraPhaseQueue) {
            for (int n = 0; n < entry.remaining; ++n) {
                stateEvent.add_extra_phases(entry.startPhase);
            }
        }
        ges.enqueueGameEvent(stateEvent, -1);
    }
}

void Server_Game::flushRulesState()
{
    if (!rules->stackDirty && !rules->extraPhasesDirty && !resolveHistoryChanged()) {
        rules->hasLastRemovedStack = false;
        return;
    }
    GameEventStorage ges;
    flushRulesState(ges);
    ges.sendToGame(this);
}

void Server_Game::createGameJoinedEvent(Server_AbstractParticipant *joiningParticipant,
                                        ResponseContainer &rc,
                                        bool resuming)
{
    Event_GameJoined event1;
    getInfo(*event1.mutable_game_info());
    event1.set_host_id(hostId);
    event1.set_player_id(joiningParticipant->getPlayerId());
    event1.set_spectator(joiningParticipant->isSpectator());
    event1.set_judge(joiningParticipant->isJudge());
    event1.set_resuming(resuming);
    if (resuming) {
        const QStringList &allGameTypes = room->getGameTypes();
        for (int i = 0; i < allGameTypes.size(); ++i) {
            ServerInfo_GameType *newGameType = event1.add_game_types();
            newGameType->set_game_type_id(i);
            newGameType->set_description(allGameTypes[i].toStdString());
        }
    }
    rc.enqueuePostResponseItem(ServerMessage::SESSION_EVENT, Server_AbstractUserInterface::prepareSessionEvent(event1));

    Event_GameStateChanged event2;
    event2.set_seconds_elapsed(secondsElapsed);
    event2.set_game_started(gameStarted);
    event2.set_active_player_id(activePlayer);
    event2.set_active_phase(activePhase);

    bool omniscient = (joiningParticipant->isSpectator() && spectatorsSeeEverything) || joiningParticipant->isJudge();
    {
        std::optional<serverrules::BoardEvalScope> evalScope;
        if (const rules::CardScriptLibrary *library =
                room && room->getServer() ? room->getServer()->getCardScriptLibrary() : nullptr) {
            evalScope.emplace(this, *library);
        }
        fillRulesGameState(event2, joiningParticipant, omniscient);
        for (auto *participant : getParticipantsInSeatOrder()) {
            participant->getInfo(event2.add_player_list(), joiningParticipant, omniscient, true);
        }
    }

    rc.enqueuePostResponseItem(ServerMessage::GAME_EVENT_CONTAINER, prepareGameEvent(event2, -1));

    // A static that shows a hand to everyone (Telepathy) sends each card once, so someone who joins or reconnects gets
    // the ones already shown.
    for (Server_AbstractPlayer *owner : getPlayers()) {
        Server_CardZone *hand = owner->getZones().value(ZoneNames::HAND, nullptr);
        if (!hand || owner == joiningParticipant || omniscient) {
            continue;
        }
        const QSet<int> &shown = hand->staticRevealedCardIds();
        Event_RevealCards reveal;
        for (Server_Card *card : hand->getCards()) {
            if (shown.contains(card->getId())) {
                reveal.add_card_id(card->getId());
                card->getInfo(reveal.add_cards());
            }
        }
        if (reveal.card_id_size() > 0) {
            reveal.set_zone_name(hand->getName().toStdString());
            rc.enqueuePostResponseItem(ServerMessage::GAME_EVENT_CONTAINER,
                                       prepareGameEvent(reveal, owner->getPlayerId()));
        }
    }

    // A prerelease event lobby: someone joining or reconnecting after round 1 started gets the current pairings and
    // standings, which were only broadcast when they changed (webatrice: the lobby showed "waiting for round 1").
    if (prereleaseEvent) {
        if (const auto event = room->getPrereleaseEvent(gameId)) {
            Event_PrereleasePairings pairings;
            Event_PrereleaseStandings standings;
            if (event->lastSent(pairings, standings)) {
                rc.enqueuePostResponseItem(ServerMessage::GAME_EVENT_CONTAINER, prepareGameEvent(pairings, -1));
                rc.enqueuePostResponseItem(ServerMessage::GAME_EVENT_CONTAINER, prepareGameEvent(standings, -1));
            }
        }
    }

    // A newly joined player never saw the "Player X has loaded a deck" messages
    // (they are only broadcast when a deck is selected), so replay a deck-select
    // context for every player that already has a deck loaded. It is delivered
    // privately to the joining participant, whose client renders it as a log
    // entry in the same way as a fresh deck selection. Skipped on reconnect
    // (resuming) — the player already saw these — and once the game has started,
    // when the message is no longer useful and would only spam the log.
    if (!resuming && !gameStarted) {
        for (auto *participant : participants.values()) {
            if (participant == joiningParticipant) {
                continue;
            }
            auto *deckOwner = qobject_cast<Server_Player *>(participant);
            if (deckOwner == nullptr) {
                continue;
            }
            const DeckList *deckList = deckOwner->getDeckList();
            if (deckList == nullptr) {
                continue;
            }

            Event_PlayerPropertiesChanged event;
            event.mutable_player_properties()->set_sideboard_locked(deckOwner->getSideboardLocked());
            event.mutable_player_properties()->set_deck_hash(deckList->getDeckHash().toStdString());

            Context_DeckSelect deckSelect;
            deckSelect.set_deck_hash(deckList->getDeckHash().toStdString());
            deckSelect.set_sideboard_size(deckList->getSideboardSize());
            if (getShareDecklistsOnLoad()) {
                deckSelect.set_deck_list(deckList->writeToString_Native().toStdString());
            }

            GameEventContext context;
            context.GetReflection()
                ->MutableMessage(&context, deckSelect.GetDescriptor()->FindExtensionByName("ext"))
                ->CopyFrom(deckSelect);

            rc.enqueuePostResponseItem(ServerMessage::GAME_EVENT_CONTAINER,
                                       prepareGameEvent(event, deckOwner->getPlayerId(), &context));
        }
    }
}

bool Server_Game::canSeePrivateEventsFor(const Server_AbstractParticipant *participant, int privatePlayerId) const
{
    return participant->getPlayerId() == privatePlayerId              // same player
           || participant->isJudge()                                  // judges see everything
           || (participant->isSpectator() && spectatorsSeeEverything) // spectators see everything
           || controlsTurnOf(participant, privatePlayerId)            // CR 722
           || controlsSearchOf(participant, privatePlayerId)          // CR 722.2: controller of a search
           || controlsTestPlayer(participant, privatePlayerId);       // #2325: the admin controlling a test player
}

void Server_Game::sendGameEventContainer(GameEventContainer *cont,
                                         GameEventStorageItem::EventRecipients recipients,
                                         int privatePlayerId)
{
    QMutexLocker locker(&gameMutex);

    cont->set_game_id(gameId);
    for (auto *participant : participants.values()) {
        const bool playerPrivate = canSeePrivateEventsFor(participant, privatePlayerId);
        if ((recipients.testFlag(GameEventStorageItem::SendToPrivate) && playerPrivate) ||
            (recipients.testFlag(GameEventStorageItem::SendToOthers) && !playerPrivate)) {
            participant->sendGameEvent(*cont);
        }
    }
    if (recipients.testFlag(GameEventStorageItem::SendToPrivate)) {
        cont->set_seconds_elapsed(secondsElapsed - startTimeOfThisGame);
        cont->clear_game_id();
        currentReplay->add_event_list()->CopyFrom(*cont);
    }

    delete cont;
}

GameEventContainer *
Server_Game::prepareGameEvent(const ::google::protobuf::Message &gameEvent, int playerId, GameEventContext *context)
{
    auto *cont = new GameEventContainer;
    cont->set_game_id(gameId);
    if (context) {
        cont->mutable_context()->CopyFrom(*context);
    }
    GameEvent *event = cont->add_event_list();
    if (playerId != -1) {
        event->set_player_id(playerId);
    }
    event->GetReflection()
        ->MutableMessage(event, gameEvent.GetDescriptor()->FindExtensionByName("ext"))
        ->CopyFrom(gameEvent);
    return cont;
}

void Server_Game::getInfo(ServerInfo_Game &result) const
{
    QMutexLocker locker(&gameMutex);

    result.set_room_id(room->getId());
    result.set_game_id(gameId);
    if (gameClosed) {
        result.set_closed(true);
    } else {
        for (auto type : gameTypes) {
            result.add_game_types(type);
        }

        result.set_max_players(getMaxPlayers());
        result.set_description(getDescription().toStdString());
        result.set_with_password(!getPassword().isEmpty());
        result.set_player_count(getPlayerCount());
        result.set_started(gameStarted);
        result.mutable_creator_info()->CopyFrom(*getCreatorInfo());
        const Server_AbstractParticipant *host = participants.value(hostId, nullptr);
        if (host != nullptr) {
            host->copyUserInfo(*result.mutable_host_info(), false);
        } else {
            result.mutable_host_info()->CopyFrom(*getCreatorInfo());
        }
        result.set_only_buddies(onlyBuddies);
        result.set_only_registered(onlyRegistered);
        result.set_spectators_allowed(getSpectatorsAllowed());
        result.set_spectators_need_password(getSpectatorsNeedPassword());
        result.set_spectators_can_chat(spectatorsCanTalk);
        result.set_spectators_omniscient(spectatorsSeeEverything);
        result.set_share_decklists_on_load(shareDecklistsOnLoad);
        result.set_shuffle_players(shufflePlayers);
        result.set_commander_rules(commanderRules);
        result.set_automate_card_effects(automateCardEffects);
        if (prereleaseEvent) {
            result.set_prerelease_event(true);
            result.set_sealed_commander(sealedCommander);
            if (!prereleaseCode.isEmpty()) {
                result.set_prerelease_event_code(prereleaseCode.toStdString());
            }
        }
        if (draftEvent) {
            result.set_draft_event(true);
        }
        if (prereleaseEventId >= 0) {
            result.set_prerelease_event_id(prereleaseEventId);
        }
        result.set_commander_party_ruleset(commanderPartyRuleset.toStdString());
        result.set_rules_capabilities(
            serverrules::rulesCapabilities(room->getServer()->getCardScriptLibrary(), automateCardEffects));
        result.set_spectators_count(getSpectatorCount());
        result.set_start_time(startTime.toSecsSinceEpoch());
    }
}

namespace
{
QString playerNameOf(const Server_AbstractPlayer *player)
{
    if (!player || !player->getUserInfo()) {
        return {};
    }
    return QString::fromStdString(player->getUserInfo()->name()).trimmed();
}

QString ownerNameInAnnotation(const QString &annotation)
{
    static const QRegularExpression ownerRegex{QStringLiteral("Owner: ?([^\n]+)")};
    const QRegularExpressionMatch match = ownerRegex.match(annotation);
    return match.hasMatch() ? match.captured(1).trimmed() : QString();
}

bool cardOwnedByPlayer(const Server_Card *card,
                       const Server_AbstractPlayer *holder,
                       const Server_AbstractPlayer *targetOwner)
{
    if (!card || !targetOwner) {
        return false;
    }
    const QString recordedOwner = ownerNameInAnnotation(card->getAnnotation());
    if (recordedOwner.isEmpty()) {
        return holder == targetOwner;
    }
    const QString targetName = playerNameOf(targetOwner);
    return !targetName.isEmpty() && QString::compare(recordedOwner, targetName, Qt::CaseInsensitive) == 0;
}

Server_Player *ownerPlayerOfCard(Server_Game *game, const Server_Card *card, Server_AbstractPlayer *holder)
{
    if (!game || !card) {
        return nullptr;
    }
    const QString recordedOwner = ownerNameInAnnotation(card->getAnnotation());
    if (recordedOwner.isEmpty()) {
        return qobject_cast<Server_Player *>(holder);
    }
    for (Server_AbstractPlayer *p : game->getPlayers()) {
        auto *player = qobject_cast<Server_Player *>(p);
        const QString name = playerNameOf(player);
        if (player && !name.isEmpty() && QString::compare(name, recordedOwner, Qt::CaseInsensitive) == 0) {
            return player;
        }
    }
    return nullptr;
}

void removeCardFromGameZone(Server_Game *game,
                            GameEventStorage &ges,
                            Server_AbstractPlayer *holder,
                            Server_CardZone *zone,
                            Server_Card *card,
                            const Server_AbstractPlayer *leavingOwner = nullptr)
{
    if (!game || !holder || !zone || !card) {
        return;
    }
    const QList<Server_Card *> attachedCards = card->getAttachedCards();
    for (Server_Card *attached : attachedCards) {
        if (!attached) {
            continue;
        }
        Server_CardZone *attachedZone = attached->getZone();
        Server_AbstractPlayer *attachedHolder = attachedZone ? attachedZone->getPlayer() : nullptr;
        if (leavingOwner && cardOwnedByPlayer(attached, attachedHolder, leavingOwner)) {
            attached->setParentCard(nullptr);
        } else if (attachedHolder) {
            attachedHolder->unattachCard(ges, attached);
        } else {
            attached->setParentCard(nullptr);
        }
    }
    if (Server_Card *parent = card->getParentCard()) {
        card->setParentCard(nullptr);
        Event_AttachCard unattachEvent;
        unattachEvent.set_start_zone(zone->getName().toStdString());
        unattachEvent.set_card_id(card->getId());
        ges.enqueueGameEvent(unattachEvent, holder->getPlayerId());
        if (parent->getZone()) {
            parent->getZone()->updateCardCoordinates(parent, parent->getX(), parent->getY());
        }
    }
    for (Server_AbstractPlayer *p : game->getPlayers().values()) {
        QList<int> arrowsToDelete;
        for (Server_Arrow *arrow : p->getArrows()) {
            if (arrow->getStartCard() == card || arrow->getTargetItem() == card) {
                arrowsToDelete.append(arrow->getId());
                if (arrow->getTargetItem() == card && arrow->getStartCard() != card && arrow->getStartCard() &&
                    arrow->countsWhenTargetLeaves() && arrow->getStartCard()->getZone() &&
                    arrow->getStartCard()->getZone()->getName() == ZoneNames::STACK) {
                    serverrules::noteTargetVanished(game, arrow, zone);
                }
            }
        }
        for (int arrowId : arrowsToDelete) {
            Event_DeleteArrow event;
            event.set_arrow_id(arrowId);
            ges.enqueueGameEvent(event, p->getPlayerId());
            p->deleteArrow(arrowId);
        }
    }
    if (zone->getName() == ZoneNames::TABLE) {
        if (game->getCombat().isActive()) {
            combat::cardLeft(game, ges, holder->getPlayerId(), card->getId());
        }
        game->pruneEotBuffsOf(holder->getPlayerId(), card->getId(), card);
    }
    zone->removeCard(card);
    Event_DestroyCard event;
    event.set_zone_name(zone->getName().toStdString());
    event.set_card_id(static_cast<google::protobuf::uint32>(card->getId()));
    if (card->isOfferedTrigger()) {
        event.set_ability_token(true);
    }
    ges.enqueueGameEvent(event, holder->getPlayerId());
    SnapshotRegistry::retire(game, card);
    if (zone->hasCoords()) {
        zone->fixFreeSpaces(ges);
    }
}
} // namespace

void Server_Game::returnCardsFromPlayer(GameEventStorage &ges, Server_AbstractPlayer *player)
{
    QMutexLocker locker(&gameMutex);
    if (!player) {
        return;
    }

    if (!automateCardEffects) {
        // Return cards to their rightful owners before conceding the game
        static const QRegularExpression ownerRegex{"Owner: ?([^\n]+)"};
        const auto &playerTable = player->getZones().value(ZoneNames::TABLE);
        if (!playerTable) {
            return;
        }
        // A copy: moving a card below removes it from the zone's own list. QPointer because
        // moving/unattaching can destroy a token.
        QList<QPointer<Server_Card>> tableCards;
        for (Server_Card *tableCard : playerTable->getCards()) {
            tableCards.append(tableCard);
        }
        for (const QPointer<Server_Card> &card : tableCards) {
            if (!card) {
                continue;
            }

            const auto &regexResult = ownerRegex.match(card->getAnnotation());
            if (!regexResult.hasMatch()) {
                continue;
            }

            CardToMove cardToMove;
            cardToMove.set_card_id(card->getId());

            for (const auto *otherPlayer : getPlayers()) {
                if (otherPlayer == nullptr || otherPlayer->getUserInfo() == nullptr) {
                    continue;
                }

                const auto &ownerToReturnTo = regexResult.captured(1);
                const auto &correctOwner = QString::compare(QString::fromStdString(otherPlayer->getUserInfo()->name()),
                                                            ownerToReturnTo, Qt::CaseInsensitive) == 0;
                if (!correctOwner) {
                    continue;
                }

                const auto &targetZone = otherPlayer->getZones().value(ZoneNames::TABLE);

                if (targetZone == nullptr) {
                    continue;
                }

                ScopedAutomatedControlChange automatedMove(this);
                mutators::moveCard(player, ges, playerTable, QList<const CardToMove *>() << &cardToMove, targetZone, 0,
                                   0, false);
                break;
            }
        }
        return;
    }

    // CR 800.4a (1): remove every object owned by the leaving player from all other players' zones,
    // detach any of the leaving player's own cards attached to other permanents, and drop ControlEffects
    // targeting objects owned by the leaving player.
    for (Server_AbstractPlayer *otherPlayer : getPlayers().values()) {
        if (!otherPlayer || otherPlayer == player) {
            continue;
        }
        for (Server_CardZone *zone : otherPlayer->getZones()) {
            if (!zone) {
                continue;
            }
            const QList<Server_Card *> cards = zone->getCards();
            for (Server_Card *card : cards) {
                if (card && cardOwnedByPlayer(card, otherPlayer, player)) {
                    for (int i = rules->controlEffects.size() - 1; i >= 0; --i) {
                        if (rules->controlEffects[i].subject == card) {
                            rules->controlEffects.removeAt(i);
                        }
                    }
                    removeCardFromGameZone(this, ges, otherPlayer, zone, card, player);
                }
            }
        }
    }

    for (Server_CardZone *zone : player->getZones()) {
        if (!zone) {
            continue;
        }
        for (Server_Card *card : zone->getCards()) {
            if (!card || !cardOwnedByPlayer(card, player, player)) {
                continue;
            }
            if (Server_Card *parent = card->getParentCard()) {
                card->setParentCard(nullptr);
                if (parent->getZone()) {
                    parent->getZone()->updateCardCoordinates(parent, parent->getX(), parent->getY());
                }
            }
            for (int i = rules->controlEffects.size() - 1; i >= 0; --i) {
                if (rules->controlEffects[i].subject == card) {
                    rules->controlEffects.removeAt(i);
                }
            }
        }
    }

    // CR 800.4a (2): remove every ControlEffect giving the leaving player control.
    const int leavingId = player->getPlayerId();
    for (int i = rules->controlEffects.size() - 1; i >= 0; --i) {
        if (rules->controlEffects[i].controllerId == leavingId) {
            rules->controlEffects.removeAt(i);
        }
    }

    // CR 800.4a / 800.4c (3): re-evaluate Layer 2 on remaining permanents and the leaving player's table.
    {
        struct ScopedLeavingPlayer
        {
            QPointer<Server_AbstractPlayer> &slot;
            QPointer<Server_AbstractPlayer> prev;
            ScopedLeavingPlayer(QPointer<Server_AbstractPlayer> &_slot, Server_AbstractPlayer *next)
                : slot(_slot), prev(_slot)
            {
                slot = next;
            }
            ~ScopedLeavingPlayer()
            {
                slot = prev;
            }
        } leavingGuard(rules->leavingPlayer, player);

        if (const rules::CardScriptLibrary *library =
                room && room->getServer() ? room->getServer()->getCardScriptLibrary() : nullptr) {
            syncControlStatics(this, *library, ges);
        } else {
            evaluateLayer2(ges);
        }
    }

    // CR 800.4a: exile any remaining non-token objects owned by other live players from the leaving player's
    // non-table zones (e.g., borrowed spells on the stack).
    for (Server_CardZone *zone : player->getZones()) {
        if (!zone || zone->getName() == ZoneNames::TABLE) {
            continue;
        }
        const QList<Server_Card *> cards = zone->getCards();
        for (Server_Card *card : cards) {
            if (!card || cardOwnedByPlayer(card, player, player) || card->getDestroyOnZoneChange()) {
                continue;
            }
            Server_Player *owner = ownerPlayerOfCard(this, card, nullptr);
            Server_CardZone *ownerExile =
                owner && !owner->getConceded() ? owner->getZones().value(ZoneNames::EXILE) : nullptr;
            if (!ownerExile) {
                continue;
            }
            CardToMove cardToMove;
            cardToMove.set_card_id(card->getId());
            const Server_AbstractPlayer::CrossOwnerMoves cross(player);
            mutators::moveCard(player, ges, zone, {&cardToMove}, ownerExile, 0, 0);
        }
    }
}

void Server_Game::setDeckValidationStrategy(Server_DeckValidationStrategy *strategy)
{
    deckValidationStrategy.reset(strategy);
}

void Server_Game::setMatchResultStrategy(Server_MatchResultStrategy *strategy)
{
    matchResultStrategy.reset(strategy);
}

Response::ResponseCode Server_Game::drawVoteRefusal(int playerId) const
{
    // Between the games of a match the players may still agree to a draw; before the first game they may not.
    if (!firstGameStarted) {
        return Response::RespGameNotStarted;
    }
    const Server_AbstractPlayer *player = getPlayer(playerId);
    return player && !player->getConceded() ? Response::RespOk : Response::RespContextError;
}

Response::ResponseCode Server_Game::offerDraw(int playerId, GameEventStorage &ges)
{
    QMutexLocker locker(&gameMutex);
    auto *match = dynamic_cast<Server_PrereleaseMatchResult *>(matchResultStrategy.data());
    auto *pod = dynamic_cast<Server_CommanderPodMatchResult *>(matchResultStrategy.data());
    if ((!match && !pod) || (match && match->isDecided()) || (pod && pod->isDecided())) {
        return Response::RespFunctionNotAllowed;
    }
    if (const Response::ResponseCode verdict = drawVoteRefusal(playerId); verdict != Response::RespOk) {
        return verdict;
    }
    if (drawOfferedBy == playerId) {
        return Response::RespOk;
    }
    drawOfferedBy = playerId;
    drawAcceptedBy.clear();
    Event_DrawOffer offer;
    offer.set_player_id(playerId);
    ges.enqueueGameEvent(offer, playerId);
    return Response::RespOk;
}

Response::ResponseCode Server_Game::acceptDraw(int playerId, GameEventStorage &ges)
{
    QMutexLocker locker(&gameMutex);
    auto *match = dynamic_cast<Server_PrereleaseMatchResult *>(matchResultStrategy.data());
    auto *pod = dynamic_cast<Server_CommanderPodMatchResult *>(matchResultStrategy.data());
    if ((!match && !pod) || (match && match->isDecided()) || (pod && pod->isDecided())) {
        return Response::RespFunctionNotAllowed;
    }
    if (const Response::ResponseCode verdict = drawVoteRefusal(playerId); verdict != Response::RespOk) {
        return verdict;
    }
    if (drawOfferedBy < 0 || drawOfferedBy == playerId) {
        return Response::RespContextError; // nothing to accept, or your own offer
    }
    if (drawVoteRefusal(drawOfferedBy) != Response::RespOk) {
        return Response::RespContextError; // the player who offered is out of the game since
    }
    if (pod) {
        // A pod draw needs every remaining player: each accepts once, and the last acceptance ends it.
        if (drawAcceptedBy.contains(playerId)) {
            return Response::RespContextError;
        }
        drawAcceptedBy.insert(playerId);
        const auto seated = getPlayers();
        for (auto it = seated.constBegin(); it != seated.constEnd(); ++it) {
            if (it.key() != drawOfferedBy && !it.value()->getConceded() && !drawAcceptedBy.contains(it.key())) {
                return Response::RespOk; // still waiting for someone
            }
        }
        drawOfferedBy = -1;
        drawAcceptedBy.clear();
        Event_DrawOffer cleared;
        ges.enqueueGameEvent(cleared, playerId);
        pod->agreeDraw(this);
        sendGameEventContainer(prepareGameEvent(Event_GameClosed(), -1));
        gameClosed = true;
        deleteLater();
        return Response::RespOk;
    }
    drawOfferedBy = -1;
    drawAcceptedBy.clear();
    Event_DrawOffer cleared;
    ges.enqueueGameEvent(cleared, playerId);
    match->agreeDraw(this);
    // The match is over: close it like a decided match (stopGameIfFinished).
    sendGameEventContainer(prepareGameEvent(Event_GameClosed(), -1));
    gameClosed = true;
    deleteLater();
    return Response::RespOk;
}

void Server_Game::withdrawDrawOffer(GameEventStorage &ges)
{
    QMutexLocker locker(&gameMutex);
    if (drawOfferedBy < 0) {
        return;
    }
    const int offeredBy = drawOfferedBy;
    drawOfferedBy = -1;
    drawAcceptedBy.clear();
    Event_DrawOffer cleared;
    ges.enqueueGameEvent(cleared, offeredBy);
}

void Server_Game::forceClose()
{
    QMutexLocker locker(&gameMutex);
    if (gameClosed) {
        return;
    }
    sendGameEventContainer(prepareGameEvent(Event_GameClosed(), -1));
    gameClosed = true;
    gameStarted = false;
    deleteLater();
}

void Server_Game::setPrereleaseMatch(int eventId,
                                     const QStringList &players,
                                     bool commanderSealed,
                                     bool draftEvent,
                                     const CommanderLimitedConfig &rules)
{
    prereleaseEventId = eventId;
    sealedCommander = commanderSealed;
    reservedPlayers = players;
    if (draftEvent) {
        // A regular draft event's match: the deck still comes from the drafted pool, not from the deck itself.
        deckValidationStrategy.reset(new Server_DraftDeckValidation(eventId, commanderSealed));
    } else {
        deckValidationStrategy.reset(new Server_PrereleaseDeckValidation(
            eventId, Server_PrereleaseDeckValidation::fromConfig(commanderSealed, rules)));
    }
}

void Server_Game::setDraftComplete(bool complete)
{
    QMutexLocker locker(&gameMutex);
    draftComplete = complete;
}

void Server_Game::setDraftSeats(const QStringList &seats)
{
    QMutexLocker locker(&gameMutex);
    draftSeats = seats;
}

gaplog::GapRecorder &Server_Game::gapRecorder() const
{
    if (!rules->gapRecorderPtr) {
        rules->gapRecorderPtr = std::make_unique<gaplog::GapRecorder>();
    }
    return *rules->gapRecorderPtr;
}

namespace
{
bool enterWorkEmpty(const ResolveRecord &work)
{
    return work.steps.isEmpty() && work.endedEffects.empty() && work.droppedObjects.isEmpty() &&
           work.offeredTokens.isEmpty() && work.resolvedLimitUses.isEmpty() && work.citysBlessingGrantedTo.isEmpty();
}

void appendEnterWork(ResolveRecord &into, const ResolveRecord &work)
{
    into.steps.append(work.steps);
    into.endedEffects.insert(into.endedEffects.end(), work.endedEffects.begin(), work.endedEffects.end());
    into.droppedObjects.append(work.droppedObjects);
    into.offeredTokens.append(work.offeredTokens);
    into.resolvedLimitUses.append(work.resolvedLimitUses);
    into.citysBlessingGrantedTo.append(work.citysBlessingGrantedTo);
}

void prependEnterWork(ResolveRecord &into, const ResolveRecord &work)
{
    if (into.steps.isEmpty()) {
        into.steps = work.steps;
    } else if (!work.steps.isEmpty()) {
        QList<ResolveUndoStep> steps = work.steps;
        steps.append(into.steps);
        into.steps = std::move(steps);
    }
    into.endedEffects.insert(into.endedEffects.begin(), work.endedEffects.begin(), work.endedEffects.end());
    into.droppedObjects.append(work.droppedObjects);
    into.offeredTokens.append(work.offeredTokens);
    into.resolvedLimitUses.append(work.resolvedLimitUses);
    into.citysBlessingGrantedTo.append(work.citysBlessingGrantedTo);
}
} // namespace

void Server_Game::clearPendingEnterWork()
{
    pendingEnterWork.reset();
}

void Server_Game::recordEnterWork(const ResolveRecord &work)
{
    if (enterWorkEmpty(work)) {
        return;
    }
    if (enterWorkCollectorPtr) {
        appendEnterWork(*enterWorkCollectorPtr, work);
        return;
    }
    if (activeResolveRecord) {
        appendEnterWork(*activeResolveRecord, work);
        return;
    }
    if (undoentries::scopeActive(this)) {
        if (undoentries::commandMadeResolve(this) && hasResolveHistory()) {
            joinToLastResolve(work);
            return;
        }
        if (!pendingEnterWork) {
            pendingEnterWork = std::make_unique<ResolveRecord>(work);
        } else {
            appendEnterWork(*pendingEnterWork, work);
        }
        return;
    }
    pushResolveRecord(work);
}

void Server_Game::pushResolveRecord(const ResolveRecord &record)
{
    ResolveRecord merged = record;
    if (pendingEnterWork) {
        prependEnterWork(merged, *pendingEnterWork);
        pendingEnterWork.reset();
    }
    ++rules->resolvesRecorded;
    ++rules->resolveDepth;
    ResolveRecord entry = std::move(merged);
    entry.id = rules->nextResolveRecordId++;
    entry.activePlayerId = activePlayer;
    entry.turn = turnNumber;
    entry.phase = activePhase;
    if (!entry.turnHistoryBefore) {
        entry.turnHistoryBefore = rules->historyAtCommandStart;
        entry.turnHistoryEpoch = rules->turnHistoryEpoch;
    }
    undoentries::noteRecordPushed(this, entry);
    if (entry.delta) {
        snapshotRegistry().hold(entry.delta.get(), entry.kind == ResolveRecord::Snapshot
                                                       ? entry.delta->referencedCards()
                                                       : entry.delta->recordReferencedCards());
    }
    rules->resolveHistory.append(entry);
    trimResolveHistory();
}

namespace
{
/// Index of the newest entry that is a record (spell, combat damage), or -1.
int lastRecordIndex(const QList<ResolveRecord> &history)
{
    for (int i = int(history.size()) - 1; i >= 0; --i) {
        if (history.at(i).kind != ResolveRecord::Snapshot) {
            return i;
        }
    }
    return -1;
}
} // namespace

void Server_Game::releaseEntry(const ResolveRecord &entry)
{
    if (entry.delta && snapshotRegistryPtr) {
        snapshotRegistryPtr->release(entry.delta.get());
    }
    for (const ResolveRecord &member : entry.members) {
        releaseEntry(member);
    }
}

void Server_Game::trimResolveHistory()
{
    const auto records = [this]() {
        int n = 0;
        for (const ResolveRecord &entry : std::as_const(rules->resolveHistory)) {
            n += entry.kind != ResolveRecord::Snapshot ? 1 : 0;
        }
        return n;
    };
    // Step entries are rewind points, not actions: they do not count toward the cap.
    const auto actions = [this]() {
        int n = 0;
        for (const ResolveRecord &entry : std::as_const(rules->resolveHistory)) {
            n += entry.step ? 0 : 1;
        }
        return n;
    };
    // Step entries older than the previous turn go, oldest first, while they lead the history (a rewind to a pruned
    // point goes to the nearest remaining entry).
    while (!rules->resolveHistory.isEmpty() && rules->resolveHistory.first().step &&
           rules->resolveHistory.first().turn < turnNumber - 1) {
        releaseEntry(rules->resolveHistory.first());
        rules->resolveHistory.removeFirst();
    }
    // The oldest entry goes first: undo takes entries newest first, so a gap in the middle is never needed.
    while (!rules->resolveHistory.isEmpty() && (actions() > MAX_UNDO_ENTRIES || records() > MAX_RESOLVE_HISTORY)) {
        releaseEntry(rules->resolveHistory.first());
        rules->resolveHistory.removeFirst();
    }
}

void Server_Game::replaceLastSnapshotDelta(std::shared_ptr<const gamestate::GameStateDelta> delta)
{
    ResolveRecord &entry = rules->resolveHistory.last();
    auto previous = entry.delta;
    if (delta) {
        snapshotRegistry().hold(delta.get(), delta->referencedCards());
    }
    entry.delta = std::move(delta);
    if (previous && previous.get() != entry.delta.get()) {
        snapshotRegistry().release(previous.get());
    }
}

void Server_Game::replaceResolveDelta(int id, std::shared_ptr<const gamestate::GameStateDelta> delta)
{
    for (ResolveRecord &entry : rules->resolveHistory) {
        if (entry.id != id) {
            continue;
        }
        auto previous = entry.delta;
        if (delta) {
            snapshotRegistry().hold(delta.get(), entry.kind == ResolveRecord::Snapshot
                                                     ? delta->referencedCards()
                                                     : delta->recordReferencedCards());
        }
        entry.delta = std::move(delta);
        if (previous && previous.get() != entry.delta.get()) {
            snapshotRegistry().release(previous.get());
        }
        return;
    }
}

void Server_Game::pushSnapshotEntry(int actorId,
                                    const QString &label,
                                    std::shared_ptr<const gamestate::GameStateDelta> delta,
                                    bool step,
                                    bool nameHidden,
                                    const QString &cardName,
                                    const QString &cardProviderId)
{
    ResolveRecord entry;
    entry.kind = ResolveRecord::Snapshot;
    entry.step = step;
    entry.activePlayerId = activePlayer;
    entry.casterPlayerId = actorId;
    entry.spellName = label;
    entry.spellNameHidden = nameHidden; // the label names a card from a hidden zone: only the actor and a judge see it
    entry.entryCardName = cardName;
    entry.entryCardProviderId = cardProviderId;
    entry.noSpell = false;
    entry.delta = std::move(delta);
    snapshotRegistry().hold(entry.delta.get(), entry.delta->referencedCards());
    entry.id = rules->nextResolveRecordId++;
    entry.turn = turnNumber;
    entry.phase = activePhase;
    // The turn history and its epoch are part of the delta's rules state, so the entry needs no copy of its own.
    rules->resolveHistory.append(entry);
    trimResolveHistory();
}

bool Server_Game::hasUndoEntries() const
{
    return !rules->resolveHistory.isEmpty();
}

const ResolveRecord &Server_Game::lastUndoEntry() const
{
    return rules->resolveHistory.last();
}

int Server_Game::nextUndoEntryId() const
{
    return rules->nextResolveRecordId;
}

undoentries::State &Server_Game::undoState()
{
    if (!undoStatePtr) {
        undoStatePtr = new undoentries::State;
    }
    return *undoStatePtr;
}

const PendingResolve *Server_Game::getPendingResolve() const
{
    return rules->pendingResolve ? &*rules->pendingResolve : nullptr;
}

int Server_Game::newPromptId()
{
    return rules->nextPromptId++;
}

CombatState &Server_Game::getCombat()
{
    return rules->combatState;
}

const CombatState &Server_Game::getCombat() const
{
    return rules->combatState;
}

QHash<QString, int> &Server_Game::getStateTriggerLatches()
{
    return rules->stateTriggerLatches;
}

int Server_Game::getResolvesRecorded() const
{
    return rules->resolvesRecorded;
}

void Server_Game::addOffersToLastResolve(const QList<QPair<int, int>> &offers)
{
    if (const int last = lastRecordIndex(rules->resolveHistory); last >= 0) {
        rules->resolveHistory[last].offeredTokens.append(offers);
    }
}

void Server_Game::queueStaticOffer(int playerId, int cardId)
{
    staticOfferQueue.append({playerId, cardId});
}

void Server_Game::joinToLastResolve(const ResolveRecord &extra)
{
    const int lastIndex = lastRecordIndex(rules->resolveHistory);
    if (lastIndex < 0) {
        return;
    }
    ResolveRecord &last = rules->resolveHistory[lastIndex];
    last.steps.append(extra.steps);
    last.endedEffects.insert(last.endedEffects.end(), extra.endedEffects.begin(), extra.endedEffects.end());
    last.droppedObjects.append(extra.droppedObjects);
    last.offeredTokens.append(extra.offeredTokens);
    last.resolvedLimitUses.append(extra.resolvedLimitUses);
    last.citysBlessingGrantedTo.append(extra.citysBlessingGrantedTo);
}

int Server_Game::getResolveDepth() const
{
    return rules->resolveDepth;
}

int Server_Game::getCommandResolveDepth() const
{
    return rules->resolveDepth > rules->commandResolveDepth ? rules->resolveDepth : 0;
}

bool Server_Game::addToResolve(int number, const QList<QPair<int, int>> &offers, const QList<ResolveUndoStep> &steps)
{
    // Record number N is the (resolveDepth - N)th record back from the newest; Snapshot entries between don't count.
    int index = int(rules->resolveHistory.size()) - 1;
    int back = rules->resolveDepth - number;
    for (; index >= 0; --index) {
        if (rules->resolveHistory.at(index).kind != ResolveRecord::Snapshot) {
            if (back == 0) {
                break;
            }
            --back;
        }
    }
    if (number > 0 && index >= 0 && index < rules->resolveHistory.size()) {
        rules->resolveHistory[index].offeredTokens.append(offers);
        rules->resolveHistory[index].steps.append(steps);
        undoentries::noteJoinedRecord(this, rules->resolveHistory[index].id);
        return true;
    }
    return false;
}

bool Server_Game::hasResolveHistory() const
{
    return lastRecordIndex(rules->resolveHistory) >= 0;
}

void Server_Game::foldResolveRecords(int count)
{
    count = qMin(count, int(rules->resolveHistory.size()));
    if (count < 2) {
        return;
    }
    const int first = int(rules->resolveHistory.size()) - count;
    ResolveRecord merged = rules->resolveHistory.last();
    for (int i = first; i < rules->resolveHistory.size() - 1; ++i) {
        merged.members.push_back(rules->resolveHistory[i]);
    }
    // Undoing the unit takes back the turn history as it was before its first resolve.
    merged.turnHistoryBefore = rules->resolveHistory[first].turnHistoryBefore;
    merged.turnHistoryEpoch = rules->resolveHistory[first].turnHistoryEpoch;
    merged.id = rules->resolveHistory[first].id; // the unit is listed under its oldest member's id
    merged.turn = rules->resolveHistory[first].turn;
    merged.phase = rules->resolveHistory[first].phase;
    rules->resolveHistory.erase(rules->resolveHistory.begin() + first, rules->resolveHistory.end());
    rules->resolveHistory.append(merged);
    rules->resolveDepth -= count - 1;
}

const ResolveRecord &Server_Game::lastResolveRecord() const
{
    return rules->resolveHistory.at(lastRecordIndex(rules->resolveHistory));
}

int Server_Game::resolveRecordCount() const
{
    return int(rules->resolveHistory.size());
}

int Server_Game::findResolveRecord(int id) const
{
    for (int i = 0; i < rules->resolveHistory.size(); ++i) {
        if (rules->resolveHistory.at(i).id == id) {
            return i;
        }
    }
    return -1;
}

const ResolveRecord &Server_Game::resolveRecordAt(int index) const
{
    return rules->resolveHistory.at(index);
}

void Server_Game::popResolveRecord()
{
    if (!rules->resolveHistory.isEmpty()) {
        releaseEntry(takeResolveRecord());
    }
}

ResolveRecord Server_Game::takeResolveRecord()
{
    // Undoing a resolve takes back what it did to this turn's history, when the turn is still the same.
    const ResolveRecord last = rules->resolveHistory.takeLast();
    // A record with its own delta already had the turn history put back by reconciling against it (#4364).
    if (!last.delta && last.turnHistoryBefore && last.turnHistoryEpoch == rules->turnHistoryEpoch) {
        auto restored = std::make_shared<rules::TurnHistory>(*last.turnHistoryBefore);
        restored->keepAttackersOf(*rules->turnHistory);
        rules->turnHistory = std::move(restored);
    }
    if (last.kind != ResolveRecord::Snapshot) {
        --rules->resolveDepth;
    }
    rules->enterPrompts.dropUndone(this);
    return last;
}

void Server_Game::releaseTakenRecords(const QList<ResolveRecord> &taken)
{
    for (const ResolveRecord &entry : taken) {
        releaseEntry(entry);
    }
}

struct KeptUndoHistory
{
    QList<ResolveRecord> entries;
    int resolveDepth = 0;
    QList<Server_Game::ReturnedAs> returnedAs;
    QStringList sentEffectLines;
    /// The entries share these and an undo changes them in place, so what they held is kept too.
    QList<QPair<std::shared_ptr<CombatAdvance>, CombatAdvance>> advances;
};

std::shared_ptr<const KeptUndoHistory> Server_Game::keepUndoHistory() const
{
    auto kept = std::make_shared<KeptUndoHistory>();
    kept->entries = rules->resolveHistory;
    kept->resolveDepth = rules->resolveDepth;
    kept->returnedAs = returnedAs;
    kept->sentEffectLines = rules->sentEffectLines;
    for (const ResolveRecord &entry : std::as_const(rules->resolveHistory)) {
        if (entry.advance) {
            kept->advances.append({entry.advance, *entry.advance});
        }
    }
    return kept;
}

void Server_Game::putBackUndoHistory(const KeptUndoHistory &kept)
{
    rules->resolveHistory = kept.entries;
    rules->resolveDepth = kept.resolveDepth;
    returnedAs = kept.returnedAs;
    rules->sentEffectLines = kept.sentEffectLines;
    for (const auto &[advance, held] : kept.advances) {
        *advance = held;
    }
}

const QList<StackRef> &Server_Game::getStackOrder() const
{
    return rules->stackOrder;
}

void Server_Game::clearResolveHistory()
{
    for (const ResolveRecord &entry : std::as_const(rules->resolveHistory)) {
        releaseEntry(entry);
    }
    rules->resolveHistory.clear();
    pendingEnterWork.reset();
    undoentries::clearKeyframes(this); // they name entries that are gone
}

void Server_Game::noteCastForChoice(int playerId, int cardId)
{
    rules->pendingCastChoices.append({playerId, cardId});
}

void Server_Game::noteTriggerEvent(const TriggerEvent &event)
{
    pendingTriggerEvents.append(event);
    captureEventCardFacts(pendingTriggerEvents.last());
    TriggerEvent &noted = pendingTriggerEvents.last();
    noted.subjectKey = objectSerial(noted.subject.data());
    noted.damagedBy = rules->turnHistory->damagedBy.value({noted.subjectKey, noted.subjectZoneChanges});
    if (noted.kind == rules::TriggerSpec::Event::CounterAddedOnce ||
        noted.kind == rules::TriggerSpec::Event::CounterAdded) {
        noted.counterPutter = rules->counterActor >= 0 ? rules->counterActor : noted.controllerId;
    }
    if (noted.kind == rules::TriggerSpec::Event::LifeGained) {
        noted.priorThisTurn = rules->turnHistory->lifeGained.value(noted.controllerId, 0);
    }
    if (noted.kind == rules::TriggerSpec::Event::RolledDie) {
        noted.rollNumber = rules->turnHistory->diceRolled.value(noted.controllerId, 0) + 1;
    }
    recordTurnHistory(event);
}

std::shared_ptr<const rules::TurnHistory> Server_Game::getTurnHistory() const
{
    return rules->turnHistory;
}

serverrules::PlayPermissionBook &Server_Game::getPlayBook()
{
    return rules->playBook;
}

int Server_Game::noteLandPlayed(int playerId)
{
    return automateCardEffects ? ++editTurnHistory().landPlays[playerId] : 0;
}

void Server_Game::forgetLandPlayed(int playerId)
{
    rules::TurnHistory &history = editTurnHistory();
    if (history.landPlays.value(playerId, 0) > 0) {
        --history.landPlays[playerId];
    }
    history.forgetLandPlay(playerId);
}

void Server_Game::noteDamagedBy(QPair<quintptr, int> victim, QPair<quintptr, int> source)
{
    if (!rules->turnHistory->damagedBy.value(victim).contains(source)) {
        editTurnHistory().damagedBy[victim].append(source);
    }
}

void Server_Game::noteDamageTally(const TriggerEvent &event)
{
    rules::TurnHistory &history = editTurnHistory();
    // The damage record: one entry per damage event, with both sides as they are now (a source's controller and
    // facts at damage time survive it changing controller or leaving). The counts that look back over damage read it.
    rules::TurnDamageEvent damage;
    if (const QObject *source = event.subject.data()) {
        damage.source = {objectSerial(source), event.damageSourceZoneChanges};
    }
    damage.sourceControllerId = event.controllerId;
    damage.sourceFacts = event.facts;
    damage.combat = event.combatDamage;
    damage.amount = event.eventAmount;
    if (event.damageToPlayer) {
        damage.recipientPlayerId = event.damagedPlayerId;
    } else {
        if (const QObject *victim = event.damagedCard.data()) {
            damage.recipient = {objectSerial(victim), event.damagedZoneChanges};
        }
        damage.recipientControllerId = event.damagedPlayerId;
        damage.recipientFacts = event.damagedFacts;
        // How much of this was excess (CR 120.4a): the marked damage is on the card by now, so what this event added
        // past the damage still needed for lethal is excess. Only creatures have a toughness the facts read.
        const rules::CardScriptLibrary *library =
            room && room->getServer() ? room->getServer()->getCardScriptLibrary() : nullptr;
        if (const auto *victim = qobject_cast<const Server_Card *>(event.damagedCard.data());
            victim && event.damagedFacts.powerKnown && library) {
            const bool deathtouchSource =
                event.facts.keywordsKnown && effectsupport::keywordDamageOf(event.facts.keywords).deathtouch;
            const int before = qMax(0, victim->getDamage() - event.eventAmount);
            const creaturedamage::LethalLeft lethal =
                creaturedamage::lethalLeft(*library, victim, deathtouchSource, before, 0, false, &event.damagedFacts);
            if (lethal.status == creaturedamage::LethalLeftStatus::Known) {
                damage.excess = qMax(0, event.eventAmount - lethal.left);
                damage.excessKnown = true;
            }
        }
    }
    history.addDamageEvent(damage);
    if (const QObject *source = event.subject.data()) {
        const auto key = qMakePair(objectSerial(source), event.damageSourceZoneChanges);
        history.damageDoneBy[key] += event.eventAmount;
        // COMPAT-DAMAGE: the combat part, and whether it hit a creature (Thirsting Axe, Ruric Thar).
        if (event.combatDamage && event.eventAmount > 0) {
            history.combatDamageDoneBy[key] += event.eventAmount;
            if (event.damageToPlayer) {
                // Combat damage to a player is not damage to a creature.
            } else if (!event.damagedFacts.typesKnown) {
                history.combatDamageRecipientUnknown = true;
            } else if (event.damagedFacts.types.contains(QStringLiteral("Creature"))) {
                history.combatDamageToCreatureBy.insert(key);
            }
        }
    }
    if (event.damageToPlayer) {
        notePlayerDamage(event.damagedPlayerId, event.eventAmount, event.combatDamage);
        if (event.combatDamage && event.eventAmount > 0) {
            // KW-PROWL: remember which creature types dealt combat damage to this player.
            rules::TurnCombatHit hit;
            hit.controllerId = event.controllerId;
            hit.playerId = event.damagedPlayerId;
            hit.commanderKnown = event.facts.commanderKnown;
            hit.isCommander = event.facts.isCommander;
            QSet<QString> &types = hit.types;
            if (!event.facts.typesKnown || event.facts.typesMutable) {
                types.insert(rules::kProwlUnknownType);
            } else if (event.facts.types.contains(QStringLiteral("Creature"))) {
                if (event.facts.changeling) {
                    types.insert(rules::kProwlAnyType);
                }
                types.unite(rules::creatureTypeWords(event.facts));
            }
            if (history.combatDamageSources.size() < 512) {
                history.combatDamageSources.append(hit);
            }
        }
    } else if (const QObject *victim = event.damagedCard.data()) {
        history.damageReceived[{objectSerial(victim), event.damagedZoneChanges}] += event.eventAmount;
    }
}

void Server_Game::notePlayerDamage(int playerId, int amount, bool combat)
{
    rules::TurnHistory &history = editTurnHistory();
    history.damageTaken[playerId] += amount;
    if (combat) {
        history.combatDamageTaken[playerId] += amount;
        if (amount > 0) {
            // The window for `BeenDealtCombatDamageSinceLastTurn` runs to the end of this player's own next turn.
            history.playersDealtCombatDamageSinceLastTurn.insert(playerId);
            serverrules::invalidateActiveEvalCache(this);
        }
    }
}

void Server_Game::notePlayerDamagePrevented(int playerId, int amount)
{
    if (amount > 0 && playerId >= 0) {
        notePlayerEvent(rules::TriggerSpec::Event::DamagePrevented, playerId, amount);
    }
}

void Server_Game::noteCountersAdded(const rules::TurnCounters &counters)
{
    editTurnHistory().addCounters(counters);
}

int Server_Game::setCounterActor(int playerId)
{
    const int before = rules->counterActor;
    rules->counterActor = playerId;
    return before;
}

void Server_Game::noteNonCombatDamage(const rules::TurnDamage &damage)
{
    editTurnHistory().addNonCombatDamage(damage);
}

bool Server_Game::noteAttackedPlayer(QPair<quintptr, int> source,
                                     int playerId,
                                     bool attacked,
                                     int attackerPlayerId,
                                     bool playerItself)
{
    bool forgotDirect = false;
    rules::TurnHistory &history = editTurnHistory();
    if (attacked) {
        ++history.attacksDeclaredBySource[source];
        history.attackedPlayersBySource[source].insert(playerId);
        if (attackerPlayerId >= 0 && attackerPlayerId != playerId) {
            history.attackedOpponentsByPlayer[attackerPlayerId][playerId].insert(source);
            if (playerItself) {
                history.attackedDirectlyByPlayer[attackerPlayerId][playerId].insert(source);
            }
        }
    } else {
        // Taking an attack back lowers the declaration count; the entry goes at zero so a re-declare starts fresh.
        auto count = history.attacksDeclaredBySource.find(source);
        if (count != history.attacksDeclaredBySource.end() && --count.value() <= 0) {
            history.attacksDeclaredBySource.erase(count);
        }
        history.attackedPlayersBySource[source].remove(playerId);
        if (attackerPlayerId >= 0) {
            auto &byDefender = history.attackedOpponentsByPlayer[attackerPlayerId];
            auto it = byDefender.find(playerId);
            if (it != byDefender.end()) {
                it->remove(source);
                if (it->isEmpty()) {
                    byDefender.erase(it);
                }
            }
            auto &direct = history.attackedDirectlyByPlayer[attackerPlayerId];
            auto directIt = direct.find(playerId);
            if (directIt != direct.end()) {
                forgotDirect = directIt->remove(source);
                if (directIt->isEmpty()) {
                    direct.erase(directIt);
                }
            }
        }
    }
    return forgotDirect;
}

void Server_Game::noteRegenerated(QPair<quintptr, int> source)
{
    ++editTurnHistory().regeneratedThisTurn[source];
}

void Server_Game::noteAttackDeclared(const TriggerEvent &event)
{
    if (!automateCardEffects) {
        return;
    }
    const auto *card = qobject_cast<const Server_Card *>(event.subject.data());
    if (!card) {
        return;
    }
    // Declared again after an unconfirm, having left the combat in between: still the one attack.
    const QPair<quintptr, int> key(card->getSerial(), card->getZoneChanges());
    for (const rules::TurnAttacker &known : rules->turnHistory->attackers) {
        if (known.combat == rules->turnHistory->combatsBegun && known.card == key) {
            return;
        }
    }
    recordTurnHistory(event);
    serverrules::invalidateActiveEvalCache(this);
}

void Server_Game::forgetDeclaredAttackers()
{
    if (!automateCardEffects) {
        return;
    }
    // The attackers of this combat were unconfirmed: a re-confirm offers their Attacks events again, so the count
    // starts over instead of adding a second time.
    rules::TurnHistory &history = editTurnHistory();
    history.attackersByCombat.remove(history.combatsBegun);
    for (const CombatAttack &attack : getCombat().getAttacks()) {
        Server_AbstractPlayer *player = getPlayers().value(attack.attackerPlayerId, nullptr);
        Server_CardZone *table = player ? player->getZones().value(ZoneNames::TABLE) : nullptr;
        const Server_Card *card = table ? table->getCard(attack.attackerCardId) : nullptr;
        if (!card || attack.enteredAttacking) {
            continue;
        }
        const QPair<quintptr, int> key(card->getSerial(), card->getZoneChanges());
        for (int i = int(history.attackers.size()) - 1; i >= 0; --i) {
            const rules::TurnAttacker &known = history.attackers.at(i);
            if (known.combat == history.combatsBegun && known.card == key) {
                --history.attackersDeclared[known.controllerId];
                history.attackers.removeAt(i);
            }
        }
    }
    serverrules::invalidateActiveEvalCache(this);
}

void Server_Game::noteAttackersConfirmed(int count)
{
    if (!automateCardEffects) {
        return;
    }
    rules::TurnHistory &history = editTurnHistory();
    if (count > 0) {
        history.attackersByCombat[history.combatsBegun] = count;
    } else {
        history.attackersByCombat.remove(history.combatsBegun);
    }
    serverrules::invalidateActiveEvalCache(this);
}

void Server_Game::noteBlocksLocked(bool locked)
{
    rules::TurnHistory &history = editTurnHistory();
    const int combat = history.combatsBegun;
    auto onTable = [this](int playerId, int cardId) -> Server_Card * {
        Server_AbstractPlayer *owner = getPlayers().value(playerId, nullptr);
        Server_CardZone *table = owner ? owner->getZones().value(ZoneNames::TABLE) : nullptr;
        return table ? table->getCard(cardId) : nullptr;
    };
    // BLOCKED-SINCE-UPKEEP: both parties of a block, each under its own controller.
    auto eachBlocked = [&](auto &&visit) {
        for (const CombatAttack &attack : getCombat().getAttacks()) {
            if (attack.blockers.isEmpty()) {
                continue;
            }
            if (Server_Card *attacker = onTable(attack.attackerPlayerId, attack.attackerCardId)) {
                visit(attack.attackerPlayerId, qMakePair(attacker->getSerial(), attacker->getZoneChanges()));
            }
            for (const auto &entry : attack.blockers) {
                if (Server_Card *blocker = onTable(entry.first, entry.second)) {
                    visit(entry.first, qMakePair(blocker->getSerial(), blocker->getZoneChanges()));
                }
            }
        }
    };
    if (!locked) {
        history.blockersByCombat.remove(combat);
        eachBlocked([&history](int playerId, QPair<quintptr, int> key) {
            auto it = history.blockedSinceUpkeep.find(playerId);
            if (it != history.blockedSinceUpkeep.end()) {
                it->remove(key);
                if (it->isEmpty()) {
                    history.blockedSinceUpkeep.erase(it);
                }
            }
        });
        serverrules::invalidateActiveEvalCache(this);
        return;
    }
    // Union, never shrink: a blocker that leaves combat still blocked this turn (rule 509.1h).
    QSet<QPair<quintptr, int>> &blockers = history.blockersByCombat[combat];
    for (const auto &attack : getCombat().getAttacks()) {
        for (const auto &entry : attack.blockers) {
            if (Server_Card *blocker = onTable(entry.first, entry.second)) {
                blockers.insert(qMakePair(blocker->getSerial(), blocker->getZoneChanges()));
            }
        }
    }
    eachBlocked(
        [&history](int playerId, QPair<quintptr, int> key) { history.blockedSinceUpkeep[playerId].insert(key); });
    serverrules::invalidateActiveEvalCache(this);
}

int Server_Game::getCombatSerial() const
{
    return rules->combatSerial;
}

void Server_Game::forgetTurnedFaceUp(const Server_Card *card)
{
    const auto key = qMakePair(card->getSerial(), card->getZoneChanges());
    if (rules->turnHistory && rules->turnHistory->turnedFaceUp.contains(key)) {
        editTurnHistory().turnedFaceUp.remove(key);
    }
}

int Server_Game::getTurnHistoryEpoch() const
{
    return rules->turnHistoryEpoch;
}

void Server_Game::restoreTurnHistory(const std::shared_ptr<const rules::TurnHistory> &snapshot, int epoch)
{
    if (snapshot && epoch == rules->turnHistoryEpoch) {
        auto restored = std::make_shared<rules::TurnHistory>(*snapshot);
        // A payment can be undone after a later combat began and its attackers were confirmed or unconfirmed.
        restored->keepAttackersOf(*rules->turnHistory);
        restored->combatsBegun = rules->turnHistory->combatsBegun;
        restored->combatLog = rules->turnHistory->combatLog;
        rules->turnHistory = std::move(restored);
    }
    rules->enterPrompts.dropUndone(this);
}

void Server_Game::markCommandStart()
{
    rules->historyAtCommandStart = rules->turnHistory;
    rules->commandResolveDepth = rules->resolveDepth;
    ++rules->commandSerial;
}

QList<rules::SpellFacts> Server_Game::recordSpellCast(int playerId, const rules::SpellFacts &spell)
{
    ++rules->spellsCastThisGame[playerId];
    QList<rules::SpellFacts> &history = rules->spellsCastThisTurn[playerId];
    if (history.size() < MAX_TURN_CAST_HISTORY) {
        history.append(spell);
    }
    return history;
}

QList<QPair<int, int>> Server_Game::takeCastOffers(int casterId, int spellCardId)
{
    return rules->castOffers.take({casterId, spellCardId});
}

void Server_Game::noteCastKicks(int casterId, const Server_Card *spell, int timesKicked)
{
    editTurnHistory().setCastKicks(casterId, spell->getSerial(), timesKicked);
}

bool Server_Game::forgetLastCast(int playerId)
{
    QList<rules::SpellFacts> &mine = rules->spellsCastThisTurn[playerId];
    if (rules->turnHistory->castsTruncated || rules->turnHistory->casts.isEmpty() ||
        rules->turnHistory->casts.last().casterId != playerId) {
        return false;
    }
    int &castsThisGame = rules->spellsCastThisGame[playerId];
    castsThisGame = std::max(0, castsThisGame - 1);
    editTurnHistory().forgetLastCast(playerId);
    if (!mine.isEmpty()) {
        mine.removeLast();
    }
    return true;
}

int Server_Game::spellsCastThisGame(int playerId) const
{
    return rules->spellsCastThisGame.value(playerId, 0);
}

bool Server_Game::noSpellsCastLastTurn() const
{
    return rules->lastTurnHistory->casts.isEmpty() && !rules->lastTurnHistory->castsTruncated;
}

bool Server_Game::aPlayerCastTwoSpellsLastTurn() const
{
    if (rules->lastTurnHistory->castsTruncated) {
        return true; // hundreds of casts: some player cast two
    }
    QHash<int, int> perPlayer;
    for (const rules::TurnCast &cast : rules->lastTurnHistory->casts) {
        if (++perPlayer[cast.casterId] >= 2) {
            return true;
        }
    }
    return false;
}

void Server_Game::clearTriggerEvents()
{
    rules->advanceTokenBatchIfUsed(pendingTriggerEvents);
    pendingTriggerEvents.clear();
    rules->manualTappedOnMove.clear();
    rules->enterPrompts.clearRefusedPlans();
    staticOfferQueue.clear();
}

QList<TriggerEvent> Server_Game::takeTriggerEvents()
{
    QList<TriggerEvent> events;
    events.swap(pendingTriggerEvents);
    return events;
}

void Server_Game::setTriggerEvents(const QList<TriggerEvent> &events)
{
    pendingTriggerEvents = events;
}

void Server_Game::noteSagaReadAhead(const QObject *saga, int firstChapter)
{
    rules->sagaReadAhead.insert(saga, firstChapter);
}

int Server_Game::sagaReadAheadOf(const QObject *saga) const
{
    return rules->sagaReadAhead.value(saga, 0);
}

void Server_Game::clearSagaReadAhead()
{
    rules->sagaReadAhead.clear();
}

void Server_Game::setSagaLoreWatchOpen(bool open)
{
    rules->sagaLoreWatchOpen = open;
}

bool Server_Game::getSagaLoreWatchOpen() const
{
    return rules->sagaLoreWatchOpen;
}

bool Server_Game::wasManuallyTappedOnMove(const QObject *card, int zoneChanges) const
{
    return rules->manualTappedOnMove.contains({card, zoneChanges});
}

EnterPromptQueue &Server_Game::getEnterPrompts()
{
    return rules->enterPrompts;
}

void Server_Game::noteResolveEntered()
{
    rules->resolveEntered = true;
}

bool Server_Game::takeResolveEntered()
{
    return std::exchange(rules->resolveEntered, false);
}

SbaState &Server_Game::getSbaState()
{
    return rules->sbaState;
}

const QList<EndStepDuty> &Server_Game::getEndStepDuties() const
{
    return rules->endStepDuties;
}

const QList<EndOfTurnBuff> &Server_Game::getEotBuffs() const
{
    followBuffTargets(rules->eotBuffs); // S5-1: a card may have moved earlier in this command
    return rules->eotBuffs;
}

quint64 Server_Game::nextTimestamp()
{
    return ++rules->nextTimestamp;
}

quint64 Server_Game::nextChoiceSequence()
{
    return ++rules->nextChoiceSequence;
}

const QList<ControlEffect> &Server_Game::getControlEffects() const
{
    return rules->controlEffects;
}

int Server_Game::addControlEffect(ControlEffect entry)
{
    entry.effectId = rules->nextControlEffectId++;
    if (entry.timestamp == 0) {
        entry.timestamp = nextTimestamp();
    }
    rules->controlEffects.append(entry);
    return entry.effectId;
}

bool Server_Game::removeControlEffect(int effectId)
{
    for (int i = rules->controlEffects.size() - 1; i >= 0; --i) {
        if (rules->controlEffects[i].effectId == effectId) {
            rules->controlEffects.removeAt(i);
            return true;
        }
    }
    return false;
}

void Server_Game::restoreControlEffects(Server_Card *card, const QList<ControlEffect> &effects, int from)
{
    for (ControlEffect entry : effects) {
        removeControlEffect(entry.effectId);
        if (::lapsedSince(entry.duration, rules->passedMoments, from)) {
            continue;
        }
        entry.subject = card;
        entry.subjectZoneChanges = card->getZoneChanges();
        entry.subjectSerial = card->getSerial();
        rules->controlEffects.append(entry);
    }
    // The undo goes back to a moment when these effects were running, so a source that is on a battlefield is the one
    // they were tied to, even if it left and returned with a new zone-change count.
    for (ControlEffect &entry : rules->controlEffects) {
        if (!entry.whileSource) {
            continue;
        }
        const bool restoredNow = controlSubjectIs(entry, card);
        for (const auto &[player, source] : serverrules::permanentsInPlay(this, serverrules::Scan::Physical)) {
            if ((restoredNow || source == card) && source->getSerial() == entry.duration.sourceKey &&
                source->getName() == entry.sourceName) {
                entry.duration.sourceZoneChanges = source->getZoneChanges();
            }
        }
    }
}

void Server_Game::syncStaticControlEffects(const QList<ControlEffect> &activeAuras)
{
    QList<ControlEffect> next;
    for (const ControlEffect &entry : rules->controlEffects) {
        if (entry.kind != ControlEffect::Kind::StaticAura) {
            next.append(entry);
        }
    }
    for (ControlEffect aura : activeAuras) {
        aura.kind = ControlEffect::Kind::StaticAura;
        int matchedId = 0;
        for (const ControlEffect &existing : rules->controlEffects) {
            if (existing.kind == ControlEffect::Kind::StaticAura && existing.staticSourceKey == aura.staticSourceKey &&
                existing.staticSourceZc == aura.staticSourceZc && existing.subjectSerial == aura.subjectSerial &&
                existing.subjectZoneChanges == aura.subjectZoneChanges) {
                matchedId = existing.effectId;
                break;
            }
        }
        aura.effectId = matchedId > 0 ? matchedId : rules->nextControlEffectId++;
        if (aura.timestamp == 0) {
            aura.timestamp = nextTimestamp();
        }
        next.append(aura);
    }
    rules->controlEffects = next;
}

bool Server_Game::expireControlEffects(const QList<serverrules::DurationMoment> &moments)
{
    bool removed = false;
    for (int i = rules->controlEffects.size() - 1; i >= 0; --i) {
        const ControlEffect &entry = rules->controlEffects[i];
        const bool expired =
            std::any_of(moments.begin(), moments.end(), [&entry](const serverrules::DurationMoment &m) {
                return serverrules::expiredAt(entry.duration, m);
            });
        if (expired) {
            rules->controlEffects.removeAt(i);
            removed = true;
        }
    }
    rules->controlNextMoment = nextMomentId();
    return removed;
}

void Server_Game::noteManualControlOverride(Server_Card *card, int controllerId)
{
    if (!card || controllerId < 0) {
        return;
    }
    const int zc = card->getZoneChanges();
    for (int i = rules->controlEffects.size() - 1; i >= 0; --i) {
        const ControlEffect &existing = rules->controlEffects[i];
        if (existing.kind == ControlEffect::Kind::ManualOverride && controlSubjectIs(existing, card) &&
            existing.subjectZoneChanges == zc) {
            rules->controlEffects.removeAt(i);
        }
    }
    ControlEffect entry;
    entry.effectId = rules->nextControlEffectId++;
    entry.subject = card;
    entry.subjectZoneChanges = zc;
    entry.subjectSerial = card->getSerial();
    entry.timestamp = nextTimestamp();
    entry.controllerId = controllerId;
    entry.kind = ControlEffect::Kind::ManualOverride;
    entry.duration = serverrules::Duration::permanent();
    rules->controlEffects.append(entry);
}

bool Server_Game::isAutomatedControlChange() const
{
    return rules->automatedControlChangeDepth > 0;
}

bool Server_Game::isEvaluatingLayer2() const
{
    return rules->evaluatingLayer2;
}

Server_Game::ScopedAutomatedControlChange::ScopedAutomatedControlChange(Server_Game *_game) : game(_game)
{
    if (game && game->rules) {
        ++game->rules->automatedControlChangeDepth;
    }
}

Server_Game::ScopedAutomatedControlChange::~ScopedAutomatedControlChange()
{
    if (game && game->rules && game->rules->automatedControlChangeDepth > 0) {
        --game->rules->automatedControlChangeDepth;
    }
}

bool Server_Game::evaluateLayer2(GameEventStorage &ges, const char *noticeReason)
{
    if (!automateCardEffects || !gameStarted) {
        return false;
    }
    if (rules->evaluatingLayer2) {
        return false;
    }
    rules->evaluatingLayer2 = true;
    struct GuardReset
    {
        Server_Game *game;
        ~GuardReset()
        {
            game->rules->evaluatingLayer2 = false;
        }
    } guardReset{this};

    const QList<Server_Player *> players = serverrules::livePlayers(this);
    QHash<int, Server_Player *> liveById;
    QList<Server_Card *> permanents;
    for (Server_Player *player : players) {
        liveById.insert(player->getPlayerId(), player);
        Server_CardZone *table = player->getZones().value(ZoneNames::TABLE);
        for (Server_Card *card : table ? table->getCards() : QList<Server_Card *>()) {
            permanents.append(card);
        }
    }
    if (Server_AbstractPlayer *leaving = rules->leavingPlayer.data();
        leaving && !liveById.contains(leaving->getPlayerId())) {
        Server_CardZone *table = leaving->getZones().value(ZoneNames::TABLE);
        for (Server_Card *card : table ? table->getCards() : QList<Server_Card *>()) {
            permanents.append(card);
        }
    }

    auto whileSourceEnded = [&players](const ControlEffect &entry) {
        const Server_Card *source = nullptr;
        Server_Player *sourceController = nullptr;
        for (Server_Player *player : players) {
            Server_CardZone *zone = player->getZones().value(ZoneNames::TABLE);
            for (const Server_Card *candidate : zone ? zone->getCards() : QList<Server_Card *>()) {
                if (entry.duration.sourceKey != 0 && candidate->getSerial() == entry.duration.sourceKey) {
                    source = candidate;
                    sourceController = player;
                }
            }
        }
        const bool sameObject = source && source->getZoneChanges() == entry.duration.sourceZoneChanges &&
                                source->getName() == entry.sourceName && sourceController &&
                                !sourceController->getConceded();
        return !sameObject ||
               (entry.duration.sourceController >= 0 &&
                sourceController->getPlayerId() != entry.duration.sourceController) ||
               (entry.duration.sourceTapped && !source->getTapped());
    };

    QSet<const Server_Card *> whileSourceEndedSubjects;
    for (int i = rules->controlEffects.size() - 1; i >= 0; --i) {
        const ControlEffect &entry = rules->controlEffects[i];
        Server_Card *card = entry.subject.data();
        if (entry.subjectSerial != 0 &&
            (!card || !card->getZone() || card->getSerial() != entry.subjectSerial || !controlSubjectIs(entry, card))) {
            if (Server_Card *moved = serverrules::findCardBySerial(this, entry.subjectSerial)) {
                card = moved;
            }
        }
        Server_CardZone *zone = card ? card->getZone() : nullptr;
        Server_AbstractPlayer *holder = zone ? zone->getPlayer() : nullptr;
        if (!card || !zone || zone->getName() != ZoneNames::TABLE || !holder ||
            (holder->getConceded() && holder != rules->leavingPlayer.data()) || !controlSubjectIs(entry, card) ||
            card->getZoneChanges() != entry.subjectZoneChanges || !liveById.contains(entry.controllerId)) {
            rules->controlEffects.removeAt(i);
            continue;
        }
        if (entry.whileSource && whileSourceEnded(entry)) {
            whileSourceEndedSubjects.insert(card);
            rules->controlEffects.removeAt(i);
        }
    }

    bool moved = false;
    for (Server_Card *card : permanents) {
        Server_CardZone *zone = card ? card->getZone() : nullptr;
        Server_AbstractPlayer *holder = zone ? zone->getPlayer() : nullptr;
        if (!card || !zone || zone->getName() != ZoneNames::TABLE || !holder) {
            continue;
        }
        const bool holderLive = liveById.contains(holder->getPlayerId());
        if (!holderLive && cardOwnedByPlayer(card, holder, holder)) {
            continue;
        }
        // CR 702.26 / 502.1: a phased-out permanent stays where it is until it phases in; its control and Aura
        // effects are kept. A borrowed one whose holder leaves still goes back to its owner.
        if (card->getPhasedOut() && holderLive) {
            continue;
        }
        const ControlEffect *winner = nullptr;
        for (const ControlEffect &entry : rules->controlEffects) {
            if (controlSubjectIs(entry, card) && entry.subjectZoneChanges == card->getZoneChanges()) {
                if (!winner || entry.timestamp >= winner->timestamp) {
                    winner = &entry;
                }
            }
        }
        const int rawDefaultId = card->getDefaultControllerId();
        const int effectiveId =
            winner ? winner->controllerId : (rawDefaultId >= 0 ? rawDefaultId : holder->getPlayerId());
        Server_Player *targetPlayer = liveById.value(effectiveId, nullptr);
        if (!targetPlayer) {
            // CR 800.4a / 800.4c: permanent has no live controller (e.g., defaultControllerId already left).
            Server_Player *owner = ownerPlayerOfCard(this, card, holder);
            Server_CardZone *ownerExile =
                owner && liveById.contains(owner->getPlayerId()) ? owner->getZones().value(ZoneNames::EXILE) : nullptr;
            if (ownerExile) {
                CardToMove cardToMove;
                cardToMove.set_card_id(card->getId());
                const Server_AbstractPlayer::CrossOwnerMoves cross(holder);
                if (mutators::moveCard(holder, ges, zone, {&cardToMove}, ownerExile, 0, 0) == Response::RespOk) {
                    moved = true;
                }
            } else {
                removeCardFromGameZone(this, ges, holder, zone, card);
                moved = true;
            }
            continue;
        }
        if (targetPlayer == holder) {
            continue;
        }
        ScopedAutomatedControlChange autoGuard(this);
        if (serverrules::changeController(this, card, targetPlayer, ges)) {
            moved = true;
            if (noticeReason != nullptr || whileSourceEndedSubjects.contains(card)) {
                Event_GameLogNotice notice;
                notice.set_notice_type(Event_GameLogNotice::CONTROL_CHANGED);
                notice.set_card_id(card->getId());
                const QString displayName = effecthandlers::nameOf(card);
                notice.set_card_name(displayName.toStdString());
                notice.set_value(effectiveId);
                notice.set_reason(noticeReason ? noticeReason : "returned");
                ges.enqueueGameEvent(notice, effectiveId);
            }
        }
    }
    return moved;
}

void Server_Game::addEotBuffs(const QList<EndOfTurnBuff> &buffs)
{
    quint64 stamp = 0;
    for (EndOfTurnBuff buff : buffs) {
        if (buff.timestamp == 0) {
            if (stamp == 0) {
                stamp = nextTimestamp();
            }
            buff.timestamp = stamp;
        }
        if (buff.targetSerial == 0) {
            if (const auto *held = qobject_cast<const Server_Card *>(buff.targetCard.data())) {
                buff.targetSerial = held->getSerial();
            } else if (buff.targetCardId >= 0) {
                auto *holder = qobject_cast<Server_Player *>(getPlayers().value(buff.targetPlayerId, nullptr));
                Server_CardZone *table = holder ? holder->getZones().value(ZoneNames::TABLE) : nullptr;
                if (const Server_Card *card = table ? table->getCard(buff.targetCardId) : nullptr) {
                    buff.targetSerial = card->getSerial();
                }
            }
        }
        if (buff.mustBlockAttackerSerial == 0) {
            if (const auto *held = qobject_cast<const Server_Card *>(buff.mustBlockAttackerCard.data())) {
                buff.mustBlockAttackerSerial = held->getSerial();
            } else if (buff.mustBlockAttackerCardId >= 0) {
                auto *holder =
                    qobject_cast<Server_Player *>(getPlayers().value(buff.mustBlockAttackerPlayerId, nullptr));
                Server_CardZone *table = holder ? holder->getZones().value(ZoneNames::TABLE) : nullptr;
                if (const Server_Card *card = table ? table->getCard(buff.mustBlockAttackerCardId) : nullptr) {
                    buff.mustBlockAttackerSerial = card->getSerial();
                }
            }
        }
        rules->eotBuffs.append(buff);
    }
}

void Server_Game::rebindEndOfTurnBuffs() const
{
    if (rules->eotBuffs.isEmpty()) {
        return;
    }
    // One pass over the live zones per recompute, not one scan per buff.
    QHash<quintptr, const Server_Card *> onTable;
    for (Server_AbstractPlayer *abstractPlayer : getPlayers()) {
        auto *player = qobject_cast<Server_Player *>(abstractPlayer);
        if (!player || player->getConceded()) {
            continue;
        }
        const Server_CardZone *table = player->getZones().value(ZoneNames::TABLE);
        for (const Server_Card *card : table ? table->getCards() : QList<Server_Card *>()) {
            onTable.insert(card->getSerial(), card);
        }
    }
    const auto find = [&onTable](quintptr serial) -> const Server_Card * {
        return serial == 0 ? nullptr : onTable.value(serial, nullptr);
    };
    for (EndOfTurnBuff &buff : rules->eotBuffs) {
        if (buff.targetSerial != 0 && buff.targetCardId >= 0) {
            const Server_Card *card = find(buff.targetSerial);
            if (card) {
                const Server_CardZone *zone = card->getZone();
                const int newPlayer = zone->getPlayer()->getPlayerId();
                const int newCard = card->getId();
                if (buff.targetPlayerId != newPlayer || buff.targetCardId != newCard) {
                    if (buff.recordedCardId < 0) {
                        buff.recordedPlayerId = buff.targetPlayerId;
                        buff.recordedCardId = buff.targetCardId;
                    }
                    buff.targetPlayerId = newPlayer;
                    buff.targetCardId = newCard;
                }
            }
        }
        if (buff.mustBlockAttackerSerial != 0 && buff.mustBlockAttackerCardId >= 0) {
            const Server_Card *card = find(buff.mustBlockAttackerSerial);
            if (card) {
                const Server_CardZone *zone = card->getZone();
                const int newPlayer = zone->getPlayer()->getPlayerId();
                const int newCard = card->getId();
                if (buff.mustBlockAttackerPlayerId != newPlayer || buff.mustBlockAttackerCardId != newCard) {
                    if (buff.recordedAttackerCardId < 0) {
                        buff.recordedAttackerPlayerId = buff.mustBlockAttackerPlayerId;
                        buff.recordedAttackerCardId = buff.mustBlockAttackerCardId;
                    }
                    buff.mustBlockAttackerPlayerId = newPlayer;
                    buff.mustBlockAttackerCardId = newCard;
                }
            }
        }
    }
}

const QList<QPair<quintptr, EndOfTurnBuff>> &Server_Game::getDepartedTriggerBuffs() const
{
    return rules->departedTriggerBuffs;
}

void Server_Game::clearDepartedTriggerBuffs()
{
    rules->departedTriggerBuffs.clear();
}

const QList<EffectStatic> &Server_Game::getEffectStatics() const
{
    return rules->effectStatics;
}

void Server_Game::noteLeftCopyOrigin(const Server_Card *card, const CopyOriginPtr &origin)
{
    for (EffectStatic &entry : rules->effectStatics) {
        if (entry.replacements.isEmpty() || entry.remembered.size() != 1) {
            continue;
        }
        const RememberedObject &object = entry.remembered.first();
        if (object.zone == ZoneNames::TABLE && object.zoneChanges == card->getZoneChanges() &&
            serverrules::isRememberedCard(object, card)) {
            entry.leftCopyOrigin = origin;
        }
    }
}

QList<TextBoxSwap> &Server_Game::textBoxSwaps()
{
    return rules->textBoxSwaps;
}

const QList<TextBoxSwap> &Server_Game::textBoxSwaps() const
{
    return rules->textBoxSwaps;
}

void Server_Game::keepSpellCopy(const std::shared_ptr<Server_Card> &card)
{
    rules->keptSpellCopies.append(card);
}

int Server_Game::addEffectStatic(EffectStatic entry)
{
    entry.id = rules->nextEffectId++;
    if (entry.timestamp == 0) {
        entry.timestamp = nextTimestamp();
    }
    if (entry.sourceSerial == 0 && entry.sourceCard && (!entry.sourceRecorded || !entry.sourceObject.isNull())) {
        // The address is only a hint: read the serial off the card found in a live zone, never off the pointer.
        if (const Server_Card *source = serverrules::findCardByObject(this, entry.sourceCard)) {
            entry.sourceSerial = source->getSerial();
        }
    }
    rules->effectStatics.append(entry);
    if (entry.emblemCardId >= 0 && !entry.isPermanent()) {
        rules->abilityEmblems.append({entry.controllerId, entry.emblemCardId});
    }
    return entry.id;
}

void Server_Game::removeEffectStatic(const EffectStatic &entry)
{
    rules->effectStatics.removeOne(entry);
}

void Server_Game::markEffectStaticFired(int id, const QString &triggerSvar)
{
    for (EffectStatic &entry : rules->effectStatics) {
        if (entry.id != id) {
            continue;
        }
        if (entry.delayed) {
            entry.fired = true; // offered once, then lapses
            return;
        }
        if (entry.boon) {
            // A boon offers BoonAmount$ times (once without it): this offer spends one use and the last one closes
            // it. The Effect is retired when that last offer resolves (BOON in server_card_effects).
            entry.fired = entry.boonRemaining <= 1;
            if (entry.boonRemaining > 0) {
                --entry.boonRemaining;
            }
            return;
        }
        if (!entry.oneOffTriggers.contains(triggerSvar)) {
            return;
        }
        // OneOff$ is per trigger: spend this one only, the entry's other triggers keep running. The trigger stays
        // in the list so a pending offer keeps its ordinal.
        entry.spentTriggers.insert(triggerSvar);
        const bool anyLeft = std::any_of(entry.triggers.cbegin(), entry.triggers.cend(),
                                         [&entry](const QString &name) { return !entry.spentTriggers.contains(name); });
        if (!anyLeft) {
            entry.fired = true;
        }
        return;
    }
}

void Server_Game::removeEffectStaticById(int id)
{
    for (int i = rules->effectStatics.size() - 1; i >= 0; --i) {
        if (rules->effectStatics[i].id == id) {
            rules->effectStatics.removeAt(i);
        }
    }
}

void Server_Game::restampExiledWithRecords(const Server_Card *card, int from, int to)
{
    for (EffectStatic &entry : rules->effectStatics) {
        if (entry.exiledWith && serverrules::isEffectSource(entry, card) && entry.sourceZoneChanges == from) {
            entry.sourceZoneChanges = to;
        }
    }
}

QList<serverrules::DurationMoment> Server_Game::turnEndMoments() const
{
    QList<serverrules::DurationMoment> moments{
        {serverrules::DurationMoment::TurnEnd, rules->turnChange.outgoingPlayer, rules->turnChange.outgoingTurn}};
    for (int seat : rules->turnChange.skippedSeats) {
        moments.append({serverrules::DurationMoment::TurnEnd, seat, turnNumber, true});
    }
    return moments;
}

QList<serverrules::DurationMoment> Server_Game::turnStartMoments() const
{
    QList<serverrules::DurationMoment> moments;
    for (int seat : rules->turnChange.skippedSeats) {
        moments.append({serverrules::DurationMoment::TurnStart, seat});
    }
    moments.append({serverrules::DurationMoment::TurnStart, activePlayer});
    return moments;
}

bool Server_Game::isExtraTurn() const
{
    return rules->currentTurnIsExtra;
}

QPair<quint64, quint64> Server_Game::getUpkeepMarks(int playerId) const
{
    return rules->upkeepMarks.value(playerId);
}

int Server_Game::getTurnEpoch() const
{
    return rules->turnHistoryEpoch;
}

int Server_Game::effectOfferCount(const QString &key, int epoch) const
{
    const auto it = rules->effectOffers.constFind(key);
    return it != rules->effectOffers.constEnd() && it->first == epoch ? it->second : 0;
}

void Server_Game::addEffectOffer(const QString &key, int epoch)
{
    auto &entry = rules->effectOffers[key];
    entry = {epoch, (entry.first == epoch ? entry.second : 0) + 1};
}

void Server_Game::removeEffectOffer(const QString &key, int epoch)
{
    auto it = rules->effectOffers.find(key);
    if (it != rules->effectOffers.end() && it->first == epoch && it->second > 0) {
        --it->second;
    }
}

CombatAdvance *Server_Game::activeCombatAdvance() const
{
    return rules->combatAdvance.get();
}

void Server_Game::attachCombatAdvance(const std::shared_ptr<CombatAdvance> &advance)
{
    if (const int last = lastRecordIndex(rules->resolveHistory); last >= 0) {
        rules->resolveHistory[last].advance = advance;
    }
}

void Server_Game::dropCombatAdvances()
{
    for (ResolveRecord &record : rules->resolveHistory) {
        record.advance.reset();
    }
    rules->combatAdvance.reset();
}

bool Server_Game::turnHistoryChangedSince(const std::shared_ptr<const rules::TurnHistory> &snapshot) const
{
    return rules->turnHistory.get() != snapshot.get();
}

int Server_Game::getOfferedPhasesThisTurn() const
{
    return rules->offeredPhasesThisTurn;
}

int Server_Game::getStopsNotifiedThisTurn() const
{
    return rules->stopsNotifiedThisTurn;
}

void Server_Game::insertEffectStaticAt(int index, const EffectStatic &entry)
{
    rules->effectStatics.insert(qBound(0, index, int(rules->effectStatics.size())), entry);
}

bool Server_Game::lapsedSince(EffectStatic &effect, int from) const
{
    using serverrules::DurationMoment;
    bool turnEnds = false; // one change of turn can end the turns of skipped seats too
    for (const PassedMoment &at : rules->passedMoments) {
        if (at.id < from || at.isDuty || at.takenBack) {
            continue;
        }
        const auto kind = static_cast<DurationMoment::Kind>(at.kind);
        effect.armed = effect.armed || (effect.delayed && turnEnds && kind != DurationMoment::TurnEnd);
        turnEnds = kind == DurationMoment::TurnEnd;
        if ((!turnEnds || !effect.delayed || effect.armed) &&
            serverrules::expiredAt(effect.duration, {kind, at.playerId, at.turn})) {
            return true;
        }
    }
    effect.armed = effect.armed || (effect.delayed && turnEnds);
    return false;
}

void Server_Game::restoreEndedEffects(const ResolveRecord &record, Server_Card *spellBack, GameEventStorage &ges)
{
    // Points @p object at its card again when that is back in the zone it was watched in.
    const auto cameBack = [&](RememberedObject &object) {
        if (serverrules::rememberedObjectPresent(this, object)) {
            return true;
        }
        // The card came back to the zone it was watched in, with a new zone-change count.
        const Server_Card *card = serverrules::rememberedCard(this, object);
        if (!card && record.spellWasToken && spellBack && object.cardId == record.spellCardId &&
            object.zone == QLatin1String(ZoneNames::STACK)) {
            card = spellBack; // a copy of a spell is made again as a new object
            object.card = spellBack;
            if (object.recorded) {
                object.object = spellBack;
            }
        }
        const Server_CardZone *zone = card ? card->getZone() : nullptr;
        if (!zone || zone->getName() != object.zone) {
            return false;
        }
        object.cardId = card->getId();
        if (object.zoneChanges >= 0) {
            object.zoneChanges = card->getZoneChanges();
        }
        return true;
    };
    for (const auto &ended : record.endedEffects) {
        EffectStatic entry = *ended.effect;
        // With its host gone, a link would return the exiled card once more right after this undo.
        if (lapsedSince(entry, ended.nextMoment) || (entry.exileLink && !exilelinks::hostStays(this, entry))) {
            continue;
        }
        for (const ResolveUndoStep &step : record.steps) {
            nameTokenAgain(this, step, entry); // the record may have left the history already
        }
        bool whole = true;
        for (RememberedObject &object : entry.remembered) {
            whole = whole && cameBack(object);
        }
        const bool running = std::any_of(rules->effectStatics.cbegin(), rules->effectStatics.cend(),
                                         [&entry](const EffectStatic &other) { return other.id == entry.id; });
        if (whole && !running) {
            // T8-834: pruneEffectStatics took the command-zone card of an ability-carrying effect away when it ended;
            // make it again (with the id it had when that is free) so the carried abilities are offered once more.
            if (entry.emblemCardId >= 0 && !entry.isPermanent() && !entry.emblemName.isEmpty()) {
                auto *owner = qobject_cast<Server_Player *>(getPlayers().value(entry.controllerId, nullptr));
                Server_CardZone *command = owner ? owner->getZones().value(ZoneNames::COMMAND) : nullptr;
                if (command && !command->getCard(entry.emblemCardId)) {
                    owner->setNextTokenId(entry.emblemCardId);
                    Server_Card *emblem =
                        owner->createTokenCard(command, {entry.emblemName, QString()}, int(command->getCards().size()),
                                               0, entry.emblemText, true, ges, false);
                    entry.emblemCardId = emblem ? emblem->getId() : -1;
                    if (emblem && (entry.remembers || entry.remembersPlayer)) {
                        QList<Server_Card *> rememberedCards;
                        for (const RememberedObject &object : entry.remembered) {
                            if (Server_Card *found = serverrules::rememberedCard(this, object)) {
                                rememberedCards.append(found);
                            }
                        }
                        emblem->setRemembered(rememberedCards, entry.rememberedPlayers, true);
                    }
                }
            }
            rules->effectStatics.append(entry);
            if (entry.emblemCardId >= 0 && !entry.isPermanent()) {
                const QPair<int, int> shown{entry.controllerId, entry.emblemCardId};
                if (!rules->abilityEmblems.contains(shown)) {
                    rules->abilityEmblems.append(shown);
                }
            }
        }
    }
    // Newest first, so that every index is the place the card had. An effect that has ended since stays ended.
    for (auto it = record.droppedObjects.crbegin(); it != record.droppedObjects.crend(); ++it) {
        const auto entry = std::find_if(rules->effectStatics.begin(), rules->effectStatics.end(),
                                        [&it](const EffectStatic &running) { return running.id == it->effectId; });
        RememberedObject object = it->object;
        for (const ResolveUndoStep &step : record.steps) {
            nameTokenAgain(this, step, object);
        }
        if (entry == rules->effectStatics.end() || !cameBack(object) ||
            std::any_of(entry->remembered.cbegin(), entry->remembered.cend(), [&object](const RememberedObject &held) {
                return held.serial != 0 && object.serial != 0 ? held.serial == object.serial : held.card == object.card;
            })) {
            continue;
        }
        entry->remembered.insert(qBound(0, it->index, int(entry->remembered.size())), object);
    }
}

void Server_Game::putEotBuffBack(const EndOfTurnBuff &buff)
{
    int at = int(rules->eotBuffs.size());
    while (at > 0 && rules->eotBuffs.at(at - 1).timestamp > buff.timestamp) {
        --at;
    }
    rules->eotBuffs.insert(at, buff);
}

bool Server_Game::heldHopReady() const
{
    return rules->heldHopPhase >= 0 && rules->heldHopPhase == activePhase &&
           rules->heldHopEpoch == rules->turnHistoryEpoch && !stepsWaitOnPlayer();
}

bool Server_Game::stepsWaitOnPlayer() const
{
    return rules->pendingResolve.has_value() || !rules->stackOrder.isEmpty() || !pendingTriggerEvents.isEmpty();
}

quint32 Server_Game::getPhaseStops(int playerId) const
{
    return rules->phaseStops.value(playerId, 0);
}

QList<int> Server_Game::getExtraTurnQueue() const
{
    QList<int> players;
    for (const RulesState::PendingExtraTurn &entry : rules->extraTurnQueue) {
        players.append(entry.playerId);
    }
    return players;
}

int Server_Game::getTurnsToSkip(int playerId) const
{
    return rules->turnsToSkip.value(playerId, 0);
}

bool Server_Game::hasMainTwoEndedThisTurn() const
{
    return rules->mainTwoEndedThisTurn;
}

int Server_Game::getExtraPhaseQueueSize() const
{
    return rules->extraPhaseQueue.size();
}
