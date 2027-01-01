#include "server_abstract_participant.h"

#include "../server.h"
#include "../server_abstractuserinterface.h"
#include "../server_database_interface.h"
#include "../server_room.h"
#include "effect_handler.h"
#include "effect_support_card_snapshot.h"
#include "effect_support_offer_lifecycle.h"
#include "game/server_abstract_player.h"
#include "libcockatrice/protocol/pb/command_test_player.pb.h"
#include "libcockatrice/protocol/pb/event_leave.pb.h"
#include "libcockatrice/protocol/pb/game_commands.pb.h"
#include "libcockatrice/protocol/pb/serverinfo_playerproperties.pb.h"
#include "resolve_pause.h"
#include "rewind_vote.h"
#include "server_abilities.h"
#include "server_card.h"
#include "server_card_effects.h"
#include "server_cardzone.h"
#include "server_cost_info.h"
#include "server_enter_copy.h"
#include "server_eval_cache.h"
#include "server_game.h"
#include "server_journal.h"
#include "server_keyword_statics.h"
#include "server_play_permissions.h"
#include "server_player.h"
#include "server_response_containers.h"
#include "server_rules_capabilities.h"
#include "server_rules_support.h"
#include "server_saga.h"
#include "server_shortcut.h"
#include "server_top_card_statics.h"
#include "serverinfo_user_container.h"
#include "undo_entries.h"

#include <QDebug>
#include <QElapsedTimer>
#include <QMutexLocker>
#include <QString>
#include <algorithm>
#include <libcockatrice/protocol/get_pb_extension.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_change_zone_properties.pb.h>
#include <libcockatrice/protocol/pb/command_commander_party.pb.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_create_counter.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deal_combat_damage.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_declare_blocker.pb.h>
#include <libcockatrice/protocol/pb/command_del_counter.pb.h>
#include <libcockatrice/protocol/pb/command_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_draw_cards.pb.h>
#include <libcockatrice/protocol/pb/command_dump_zone.pb.h>
#include <libcockatrice/protocol/pb/command_flip_card.pb.h>
#include <libcockatrice/protocol/pb/command_game_say.pb.h>
#include <libcockatrice/protocol/pb/command_inc_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_inc_counter.pb.h>
#include <libcockatrice/protocol/pb/command_keep_hand.pb.h>
#include <libcockatrice/protocol/pb/command_keep_hand_size.pb.h>
#include <libcockatrice/protocol/pb/command_kick_from_game.pb.h>
#include <libcockatrice/protocol/pb/command_leave_game.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_mulligan.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_propose_shortcut.pb.h>
#include <libcockatrice/protocol/pb/command_query_card_support.pb.h>
#include <libcockatrice/protocol/pb/command_query_valid_targets.pb.h>
#include <libcockatrice/protocol/pb/command_ready_start.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_reveal_cards.pb.h>
#include <libcockatrice/protocol/pb/command_reverse_turn.pb.h>
#include <libcockatrice/protocol/pb/command_rewind_vote.pb.h>
#include <libcockatrice/protocol/pb/command_roll_die.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_printing.pb.h>
#include <libcockatrice/protocol/pb/command_set_counter.pb.h>
#include <libcockatrice/protocol/pb/command_set_designation.pb.h>
#include <libcockatrice/protocol/pb/command_set_freeform_battlefield.pb.h>
#include <libcockatrice/protocol/pb/command_set_phase_stops.pb.h>
#include <libcockatrice/protocol/pb/command_set_player_order.pb.h>
#include <libcockatrice/protocol/pb/command_set_playmat.pb.h>
#include <libcockatrice/protocol/pb/command_set_sideboard_lock.pb.h>
#include <libcockatrice/protocol/pb/command_set_sideboard_plan.pb.h>
#include <libcockatrice/protocol/pb/command_shuffle.pb.h>
#include <libcockatrice/protocol/pb/command_stop_shortcut.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_draw.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/context_connection_state_changed.pb.h>
#include <libcockatrice/protocol/pb/event_game_say.pb.h>
#include <libcockatrice/protocol/pb/event_player_properties_changed.pb.h>
#include <libcockatrice/protocol/pb/event_reverse_turn.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_card_support.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_player.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rules/alt_cast_spec.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/string_limits.h>
#include <libcockatrice/utility/zone_names.h>
#include <optional>
#include <string>

Server_AbstractParticipant::Server_AbstractParticipant(Server_Game *_game,
                                                       int _playerId,
                                                       const ServerInfo_User &_userInfo,
                                                       const GameRoleInfo &_roleInfo,
                                                       Server_AbstractUserInterface *_userInterface)
    : ServerInfo_User_Container(_userInfo), game(_game), userInterface(_userInterface), pingTime(0),
      playerId(_playerId), roleInfo(_roleInfo)
{
}

Server_AbstractParticipant::~Server_AbstractParticipant() = default;

void Server_AbstractParticipant::removeFromGame()
{
    QMutexLocker locker(&playerMutex);
    if (userInterface) {
        userInterface->playerRemovedFromGame(game);
    }
}

bool Server_AbstractParticipant::updatePingTime() // returns true if ping time changed
{
    QMutexLocker locker(&playerMutex);

    int oldPingTime = pingTime;
    if (userInterface) {
        pingTime = userInterface->getLastCommandTime();
    } else {
        pingTime = -1;
    }

    return pingTime != oldPingTime;
}

void Server_AbstractParticipant::getProperties(ServerInfo_PlayerProperties &result, bool withUserInfo)
{
    result.set_player_id(playerId);
    if (withUserInfo) {
        copyUserInfo(*(result.mutable_user_info()), true);
    }
    result.set_spectator(isSpectator());
    result.set_judge(isJudge());
    result.set_ping_seconds(pingTime);
    if (isTestPlayer()) {
        result.set_test_player(true);
        result.set_test_player_controller_id(testPlayerControllerId);
    }
    if (const int controller = game->turn().turnControllerOf(playerId); controller >= 0) {
        result.set_turn_controller_id(controller);
        if (game->turn().turnControlIsCombatOnly(playerId)) {
            result.set_turn_control_combat_only(true);
        }
    }
    getPlayerProperties(result);
}

void Server_AbstractParticipant::getPlayerProperties(ServerInfo_PlayerProperties & /*result*/)
{
}

Response::ResponseCode Server_AbstractParticipant::cmdLeaveGame(const Command_LeaveGame & /*cmd*/,
                                                                ResponseContainer & /*rc*/,
                                                                GameEventStorage & /*ges*/)
{
    Server_Game *const g = game;
    resolvepause::playerLeaving(g, this); // F1-6
    g->removeParticipant(this, Event_Leave::USER_LEFT);
    GameEventStorage closing;
    resolvepause::closeIfGameEnded(g, closing);
    closing.sendToGame(g);
    return Response::RespOk;
}

Response::ResponseCode Server_AbstractParticipant::cmdKickFromGame(const Command_KickFromGame &cmd,
                                                                   ResponseContainer & /*rc*/,
                                                                   GameEventStorage & /*ges*/)
{
    if ((game->getHostId() != playerId) && !(userInfo->user_level() & ServerInfo_User::IsModerator)) {
        return Response::RespFunctionNotAllowed;
    }

    Server_Game *const g = game; // kicking yourself is possible
    if (Server_AbstractParticipant *kicked = g->getParticipants().value(cmd.player_id(), nullptr)) {
        resolvepause::playerLeaving(g, kicked); // F1-6
    }
    if (!g->kickParticipant(cmd.player_id())) {
        return Response::RespNameNotFound;
    }
    GameEventStorage closing;
    resolvepause::closeIfGameEnded(g, closing);
    closing.sendToGame(g);

    return Response::RespOk;
}

Response::ResponseCode Server_AbstractParticipant::cmdDeckSelect(const Command_DeckSelect & /*cmd*/,
                                                                 ResponseContainer & /*rc*/,
                                                                 GameEventStorage & /*ges*/)
{
    return Response::RespFunctionNotAllowed;
}

Response::ResponseCode Server_AbstractParticipant::cmdSetSideboardPlan(const Command_SetSideboardPlan & /*cmd*/,
                                                                       ResponseContainer & /*rc*/,
                                                                       GameEventStorage & /*ges*/)
{
    return Response::RespFunctionNotAllowed;
}

Response::ResponseCode Server_AbstractParticipant::cmdSetDesignation(const Command_SetDesignation & /*cmd*/,
                                                                     ResponseContainer & /*rc*/,
                                                                     GameEventStorage & /*ges*/)
{
    return Response::RespFunctionNotAllowed;
}

Response::ResponseCode Server_AbstractParticipant::cmdCommanderParty(const Command_CommanderParty & /*cmd*/,
                                                                     ResponseContainer & /*rc*/,
                                                                     GameEventStorage & /*ges*/)
{
    return Response::RespFunctionNotAllowed;
}

Response::ResponseCode Server_AbstractParticipant::cmdResolveCard(const Command_ResolveCard & /*cmd*/,
                                                                  ResponseContainer & /*rc*/,
                                                                  GameEventStorage & /*ges*/)
{
    return Response::RespFunctionNotAllowed;
}

Response::ResponseCode Server_AbstractParticipant::cmdQueryValidTargets(const Command_QueryValidTargets & /*cmd*/,
                                                                        ResponseContainer & /*rc*/,
                                                                        GameEventStorage & /*ges*/)
{
    return Response::RespFunctionNotAllowed;
}

namespace
{
/// CYCLE-OFFER: the Cycling a battlefield static gives a card in the asker's own hand. Anything else (no library, not a
/// player, an id outside the asker's hand, a different name) leaves @p out as the by-name answer. The entry is the one
/// checkCycling would run for ability_index 0, so the listed entry and the accepted command agree.
void appendGrantedCycling(Server_Game *game,
                          const Server_AbstractParticipant *participant,
                          const Command_QueryCardSupport &cmd,
                          const rules::CardScriptLibrary *library,
                          Response_CardSupport &out)
{
    auto *asker = dynamic_cast<const Server_AbstractPlayer *>(participant);
    if (!library || !asker) {
        return;
    }
    Server_CardZone *hand = asker->getZones().value(ZoneNames::HAND, nullptr);
    Server_Card *card = hand ? hand->getCard(static_cast<int>(cmd.card_id())) : nullptr;
    if (!card || card->getFaceDown() || card->getName() != QString::fromStdString(cmd.card_name())) {
        return;
    }
    bool plainListed = false;
    int typeListed = 0;
    for (const auto &ability : out.abilities()) {
        if (ability.is_cycling() && ability.ability_index() == 0) {
            plainListed = true; // a printed plain Cycling is already listed
        } else if (ability.is_cycling()) {
            ++typeListed;
        }
    }
    const GrantedKeywords granted = grantedHandKeywordsOf(game, *library, card);
    // A TypeCycling a static gave the card follows the printed ones; checkCycling numbers them the same way.
    for (const QString &line : granted.keywords) {
        const rules::AltCastSpec spec = rules::AltCastSpec::parse(line);
        if (spec.kind != rules::AltCastSpec::TypeCycling) {
            continue;
        }
        const int index = ++typeListed;
        const CyclingCheck typeCheck = checkCycling(*library, card, index);
        if (index > rules::kTypeCyclingOfferLimit - rules::kTypeCyclingOfferBase || !spec.isSupported() ||
            !typeCheck.reason.isEmpty()) {
            continue;
        }
        const QString cost = line.section(QLatin1Char(':'), 2).trimmed();
        QStringList costLabel;
        for (const QString &token : cost.split(QLatin1Char(' '), Qt::SkipEmptyParts)) {
            costLabel << (token.contains(QLatin1Char('<')) ? token : QStringLiteral("{%1}").arg(token));
        }
        Response_CardSupport::Ability *entry = out.add_abilities();
        entry->set_ability_index(static_cast<quint32>(index));
        entry->set_zone(ZoneNames::HAND);
        entry->set_text(QStringLiteral("%1cycling %2")
                            .arg(spec.cardType.left(1).toUpper() + spec.cardType.mid(1), costLabel.join(QString()))
                            .left(MAX_TEXT_LENGTH)
                            .toStdString());
        entry->set_cost(cost.left(MAX_TEXT_LENGTH).toStdString());
        entry->set_is_mana_ability(false);
        entry->set_is_cycling(true);
        entry->set_automated(true);
    }
    if (plainListed) {
        return;
    }
    bool grantsPlain = false;
    for (const QString &line : granted.keywords) {
        grantsPlain = grantsPlain || rules::AltCastSpec::parse(line).kind == rules::AltCastSpec::Cycling;
    }
    if (!grantsPlain) {
        return;
    }
    // checkCycling reads the printed keywords first, then the grants, and takes the first readable plain Cycling.
    const CyclingCheck check = checkCycling(*library, card, 0);
    if (!check.reason.isEmpty() || check.search) {
        return;
    }
    QString cost;
    for (const QString &line : granted.keywords) {
        const rules::AltCastSpec spec = rules::AltCastSpec::parse(line);
        if (spec.kind == rules::AltCastSpec::Cycling && spec.isSupported()) {
            cost = line.split(QLatin1Char(':')).value(1).trimmed();
            break;
        }
    }
    QStringList label;
    for (const QString &token : cost.split(QLatin1Char(' '), Qt::SkipEmptyParts)) {
        label << (token.contains(QLatin1Char('<')) ? token : QStringLiteral("{%1}").arg(token));
    }
    Response_CardSupport::Ability *entry = out.add_abilities();
    entry->set_ability_index(0);
    entry->set_zone(ZoneNames::HAND);
    entry->set_text(QStringLiteral("Cycling %1").arg(label.join(QString())).left(MAX_TEXT_LENGTH).toStdString());
    entry->set_cost(cost.left(MAX_TEXT_LENGTH).toStdString());
    entry->set_is_mana_ability(false);
    entry->set_is_cycling(true);
    entry->set_automated(true);
}
} // namespace

Response::ResponseCode Server_AbstractParticipant::cmdQueryCardSupport(const Command_QueryCardSupport &cmd,
                                                                       ResponseContainer &rc)
{
    if (!cmd.has_card_name() || cmd.card_name().empty() || cmd.card_name().size() > MAX_TEXT_LENGTH ||
        cmd.face_name().size() > MAX_TEXT_LENGTH) {
        return Response::RespInvalidData;
    }
    const rules::CardScriptLibrary *library = game->getRoom()->getServer()->getCardScriptLibrary();
    auto *re = new Response_CardSupport;
    // The card the id names among the asker's own cards, when the name matches too. The command zone is where an
    // Effect's emblem card (and a commander) keeps its activated abilities, so it is asked like the battlefield; a
    // card kept in exile can hold abilities an Animate granted it (t8-507).
    const auto *asker = dynamic_cast<const Server_AbstractPlayer *>(this);
    Server_Card *ownCard = nullptr;
    if (cmd.has_card_id() && asker) {
        for (const char *zoneName : {ZoneNames::TABLE, ZoneNames::COMMAND, ZoneNames::EXILE}) {
            Server_CardZone *zone = asker->getZones().value(zoneName, nullptr);
            Server_Card *card = zone ? zone->getCard(static_cast<int>(cmd.card_id())) : nullptr;
            if (card && !card->getFaceDown() && card->getName() == QString::fromStdString(cmd.card_name())) {
                ownCard = card;
                break;
            }
        }
    }
    // cockatrice-commander#1199: a token on the table made from a script is described by that script, not its name.
    std::shared_ptr<const rules::CardScript> tokenScript;
    if (ownCard && library && !ownCard->getTokenScript().isEmpty()) {
        tokenScript = library->findToken(ownCard->getTokenScript());
    }
    const bool known = serverrules::describeCardSupport(library, QString::fromStdString(cmd.card_name()),
                                                        QString::fromStdString(cmd.face_name()), *re, tokenScript);
    if (!known) {
        delete re;
        return Response::RespNameNotFound;
    }
    if (cmd.has_card_id()) {
        appendGrantedCycling(game, this, cmd, library, *re);
        if (ownCard) {
            serverrules::appendGrantedAbilities(game, getPlayerId(), ownCard, *re);
        }
        if (asker) {
            Server_Card *castCard = nullptr;
            QString castZone;
            const QString wanted = QString::fromStdString(cmd.card_name());
            const int id = static_cast<int>(cmd.card_id());
            for (const char *zoneName : {ZoneNames::HAND, ZoneNames::GRAVE, ZoneNames::EXILE, ZoneNames::TABLE,
                                         ZoneNames::COMMAND, ZoneNames::STACK}) {
                Server_CardZone *zone = asker->getZones().value(zoneName, nullptr);
                Server_Card *card = zone ? zone->getCard(id) : nullptr;
                if (card && !card->getFaceDown() && card->getName() == wanted) {
                    castCard = card;
                    castZone = card->getZone() && card->getZone()->getName() == QLatin1String(ZoneNames::STACK) &&
                                       !card->getCastFromZone().isEmpty()
                                   ? card->getCastFromZone()
                                   : QString::fromLatin1(zoneName);
                    break;
                }
            }
            if (castCard) {
                serverrules::appendCastOptions(game, getPlayerId(), castCard, castZone, *re);
            }
        }
    }
    // CARDNAME in a script is the face's own name. A token keeps the name it has on the table.
    const bool oneFace = !tokenScript && re->face_names_size() == 1;
    costinfo::finishCardSupport(*re, QString::fromStdString(oneFace ? re->face_names(0) : cmd.card_name()));
    rc.setResponseExtension(re);
    return Response::RespOk;
}

Response::ResponseCode Server_AbstractParticipant::cmdUndoResolve(const Command_UndoResolve & /*cmd*/,
                                                                  ResponseContainer & /*rc*/,
                                                                  GameEventStorage & /*ges*/)
{
    return Response::RespFunctionNotAllowed;
}

Response::ResponseCode Server_AbstractParticipant::cmdRewindVote(const Command_RewindVote &cmd,
                                                                 ResponseContainer & /*rc*/,
                                                                 GameEventStorage &ges)
{
    if (!game->getAutomateCardEffects()) {
        return Response::RespFunctionNotAllowed;
    }
    if (isSpectator()) {
        return Response::RespFunctionNotAllowed;
    }
    if (const auto *voter = qobject_cast<Server_AbstractPlayer *>(this); voter && voter->getConceded()) {
        return Response::RespContextError;
    }
    return rewindvote::vote(game, playerId, cmd.vote(), cmd.request_id(), ges);
}

Response::ResponseCode Server_AbstractParticipant::cmdKeepHandSize(const Command_KeepHandSize & /*cmd*/,
                                                                   ResponseContainer & /*rc*/,
                                                                   GameEventStorage &ges)
{
    if (isSpectator() || !game->getGameStarted()) {
        return Response::RespFunctionNotAllowed;
    }
    if (game->handSizeHeldPlayer() == playerId && game->refusePass(this, ges)) {
        return Response::RespContextError; // keeping the hand passes the turn
    }
    return game->keepHandSize(playerId, ges) ? Response::RespOk : Response::RespContextError;
}

Response::ResponseCode Server_AbstractParticipant::cmdPromptResponse(const Command_PromptResponse & /*cmd*/,
                                                                     ResponseContainer & /*rc*/,
                                                                     GameEventStorage & /*ges*/)
{
    return Response::RespFunctionNotAllowed;
}

Response::ResponseCode Server_AbstractParticipant::cmdDeclareAttacker(const Command_DeclareAttacker & /*cmd*/,
                                                                      ResponseContainer & /*rc*/,
                                                                      GameEventStorage & /*ges*/)
{
    return Response::RespFunctionNotAllowed;
}

Response::ResponseCode Server_AbstractParticipant::cmdDeclareBlocker(const Command_DeclareBlocker & /*cmd*/,
                                                                     ResponseContainer & /*rc*/,
                                                                     GameEventStorage & /*ges*/)
{
    return Response::RespFunctionNotAllowed;
}

Response::ResponseCode Server_AbstractParticipant::cmdConfirmCombat(const Command_ConfirmCombat & /*cmd*/,
                                                                    ResponseContainer & /*rc*/,
                                                                    GameEventStorage & /*ges*/)
{
    return Response::RespFunctionNotAllowed;
}

Response::ResponseCode Server_AbstractParticipant::cmdActivateAbility(const Command_ActivateAbility & /*cmd*/,
                                                                      ResponseContainer & /*rc*/,
                                                                      GameEventStorage & /*ges*/)
{
    return Response::RespFunctionNotAllowed;
}

Response::ResponseCode Server_AbstractParticipant::cmdTapForMana(const Command_TapForMana & /*cmd*/,
                                                                 ResponseContainer & /*rc*/,
                                                                 GameEventStorage & /*ges*/)
{
    return Response::RespFunctionNotAllowed;
}

Response::ResponseCode Server_AbstractParticipant::cmdUndoMana(const Command_UndoMana & /*cmd*/,
                                                               ResponseContainer & /*rc*/,
                                                               GameEventStorage & /*ges*/)
{
    return Response::RespFunctionNotAllowed;
}

Response::ResponseCode Server_AbstractParticipant::cmdSetPhaseStops(const Command_SetPhaseStops &cmd,
                                                                    ResponseContainer & /*rc*/,
                                                                    GameEventStorage & /*ges*/)
{
    // A convenience for players, not automation: it works with automation off and needs no started game.
    if (isSpectator()) {
        return Response::RespFunctionNotAllowed;
    }
    game->setPhaseStops(playerId, cmd.phase_mask());
    return Response::RespOk;
}

Response::ResponseCode
Server_AbstractParticipant::cmdSetFreeformBattlefield(const Command_SetFreeformBattlefield & /*cmd*/,
                                                      ResponseContainer & /*rc*/,
                                                      GameEventStorage & /*ges*/)
{
    return Response::RespFunctionNotAllowed;
}

Response::ResponseCode Server_AbstractParticipant::cmdSetCardPrinting(const Command_SetCardPrinting & /*cmd*/,
                                                                      ResponseContainer & /*rc*/,
                                                                      GameEventStorage & /*ges*/)
{
    return Response::RespFunctionNotAllowed;
}

Response::ResponseCode Server_AbstractParticipant::cmdPayCost(const Command_PayCost & /*cmd*/,
                                                              ResponseContainer & /*rc*/,
                                                              GameEventStorage & /*ges*/)
{
    return Response::RespFunctionNotAllowed;
}

Response::ResponseCode Server_AbstractParticipant::cmdDealCombatDamage(const Command_DealCombatDamage & /*cmd*/,
                                                                       ResponseContainer & /*rc*/,
                                                                       GameEventStorage & /*ges*/)
{
    return Response::RespFunctionNotAllowed;
}

Response::ResponseCode Server_AbstractParticipant::cmdSetSideboardLock(const Command_SetSideboardLock & /*cmd*/,
                                                                       ResponseContainer & /*rc*/,
                                                                       GameEventStorage & /*ges*/)
{
    return Response::RespFunctionNotAllowed;
}

Response::ResponseCode Server_AbstractParticipant::cmdSetPlaymat(const Command_SetPlaymat & /*cmd*/,
                                                                 ResponseContainer & /*rc*/,
                                                                 GameEventStorage & /*ges*/)
{
    return Response::RespFunctionNotAllowed;
}

Response::ResponseCode Server_AbstractParticipant::cmdConcede(const Command_Concede & /*cmd*/,
                                                              ResponseContainer & /*rc*/,
                                                              GameEventStorage & /*ges*/)
{
    return Response::RespFunctionNotAllowed;
}

Response::ResponseCode Server_AbstractParticipant::cmdUnconcede(const Command_Unconcede & /*cmd*/,
                                                                ResponseContainer & /*rc*/,
                                                                GameEventStorage & /*ges*/)
{
    return Response::RespFunctionNotAllowed;
}

Response::ResponseCode
Server_AbstractParticipant::cmdJudge(const Command_Judge &cmd, ResponseContainer &rc, GameEventStorage &ges)
{
    if (!isJudge()) {
        return Response::RespFunctionNotAllowed;
    }

    if (cmd.game_command_size() > MaxGameCommandsPerContainer) {
        return Response::RespInvalidCommand; // #4662
    }

    auto *player = this->game->getPlayer(cmd.target_id());

    ges.setForcedByJudge(playerId);
    if (player == nullptr) {
        return Response::RespContextError;
    }

    // #4681: a judge changes the game through the target's seat, never who sits in it. Checked before any runs.
    for (const GameCommand &nested : cmd.game_command()) {
        if (changesSeating(nested)) {
            return Response::RespFunctionNotAllowed;
        }
    }

    for (int i = 0; i < cmd.game_command_size(); ++i) {
        // #4662: a player the judge removed has no zones left for the commands after it.
        if (!player->isSeatedInGame() || !isSeatedInGame()) {
            break;
        }
        player->processGameCommand(cmd.game_command(i), rc, ges);
    }

    return Response::RespOk;
}

bool Server_AbstractParticipant::changesSeating(const GameCommand &command)
{
    switch (static_cast<GameCommand::GameCommandType>(getPbExtension(command))) {
        case GameCommand::LEAVE_GAME:
        case GameCommand::KICK_FROM_GAME:
        case GameCommand::JUDGE:
        case GameCommand::ADD_TEST_PLAYER:
        case GameCommand::REMOVE_TEST_PLAYER:
            return true;
        default:
            return false;
    }
}

bool Server_AbstractParticipant::isSeatedInGame() const
{
    return game && !game->isGameClosed() && game->getParticipants().value(playerId) == this;
}

Response::ResponseCode Server_AbstractParticipant::cmdAddTestPlayer(const Command_AddTestPlayer &cmd,
                                                                    ResponseContainer &rc,
                                                                    GameEventStorage &ges)
{
    return game->addTestPlayer(this, cmd, rc, ges);
}

Response::ResponseCode Server_AbstractParticipant::cmdRemoveTestPlayer(const Command_RemoveTestPlayer &cmd,
                                                                       ResponseContainer & /*rc*/,
                                                                       GameEventStorage &ges)
{
    return game->removeTestPlayer(this, cmd.player_id(), ges);
}

Response::ResponseCode Server_AbstractParticipant::cmdReadyStart(const Command_ReadyStart & /*cmd*/,
                                                                 ResponseContainer & /*rc*/,
                                                                 GameEventStorage & /*ges*/)
{
    return Response::RespFunctionNotAllowed;
}

Response::ResponseCode
Server_AbstractParticipant::cmdGameSay(const Command_GameSay &cmd, ResponseContainer & /*rc*/, GameEventStorage &ges)
{
    if (isSpectator()) {
        /* Spectators can only talk if:
         * (a) the game creator allows it
         * (b) the spectator is a moderator/administrator
         * (c) the spectator is a judge
         */
        bool isModOrJudge = (userInfo->user_level() & (ServerInfo_User::IsModerator | ServerInfo_User::IsJudge));
        if (!isModOrJudge && !game->getSpectatorsCanTalk()) {
            return Response::RespFunctionNotAllowed;
        }
    }

    // A test player (#2325) has no session: its controlling admin speaks for it, on the admin's flood budget and
    // under the admin's name in the chat log.
    const Server_AbstractParticipant *speaker = this;
    if (isTestPlayer()) {
        speaker = game->getParticipants().value(testPlayerControllerId, nullptr);
        if (speaker == nullptr) {
            return Response::RespContextError;
        }
    }
    Server_AbstractUserInterface *speakerInterface = speaker->getUserInterface();
    if (speakerInterface && !speakerInterface->addSaidMessageSize(static_cast<int>(cmd.message().size()))) {
        return Response::RespChatFlood;
    }
    Event_GameSay event;
    event.set_message(textFromStdString(cmd.message()).toStdString()); // #4682
    ges.enqueueGameEvent(event, playerId);

    const ServerInfo_User *speakerInfo = speaker->getUserInfo();
    QString loggedName = QString::fromStdString(speakerInfo->name());
    if (speaker != this) {
        loggedName += QStringLiteral(" as ") + QString::fromStdString(userInfo->name());
    }
    game->getRoom()->getServer()->getDatabaseInterface()->logMessage(
        speakerInfo->id(), loggedName, QString::fromStdString(speakerInfo->address()), textFromStdString(cmd.message()),
        Server_DatabaseInterface::MessageTargetGame, game->getGameId(), game->getDescription());

    return Response::RespOk;
}

Response::ResponseCode Server_AbstractParticipant::cmdShuffle(const Command_Shuffle & /*cmd*/,
                                                              ResponseContainer & /*rc*/,
                                                              GameEventStorage & /*ges*/)
{
    return Response::RespFunctionNotAllowed;
}

Response::ResponseCode Server_AbstractParticipant::cmdKeepHand(const Command_KeepHand & /*cmd*/,
                                                               ResponseContainer & /*rc*/,
                                                               GameEventStorage & /*ges*/)
{
    return Response::RespFunctionNotAllowed;
}

Response::ResponseCode Server_AbstractParticipant::cmdMulligan(const Command_Mulligan & /*cmd*/,
                                                               ResponseContainer & /*rc*/,
                                                               GameEventStorage & /*ges*/)
{
    return Response::RespFunctionNotAllowed;
}

Response::ResponseCode Server_AbstractParticipant::cmdRollDie(const Command_RollDie & /*cmd*/,
                                                              ResponseContainer & /*rc*/,
                                                              GameEventStorage & /*ges*/) const
{
    return Response::RespFunctionNotAllowed;
}

Response::ResponseCode Server_AbstractParticipant::cmdDrawCards(const Command_DrawCards & /*cmd*/,
                                                                ResponseContainer & /*rc*/,
                                                                GameEventStorage & /*ges*/)
{
    return Response::RespFunctionNotAllowed;
}

Response::ResponseCode Server_AbstractParticipant::cmdUndoDraw(const Command_UndoDraw & /*cmd*/,
                                                               ResponseContainer & /*rc*/,
                                                               GameEventStorage & /*ges*/)
{
    return Response::RespFunctionNotAllowed;
}

Response::ResponseCode Server_AbstractParticipant::cmdMoveCard(const Command_MoveCard & /*cmd*/,
                                                               ResponseContainer & /*rc*/,
                                                               GameEventStorage & /*ges*/)
{
    return Response::RespFunctionNotAllowed;
}

Response::ResponseCode Server_AbstractParticipant::cmdFlipCard(const Command_FlipCard & /*cmd*/,
                                                               ResponseContainer & /*rc*/,
                                                               GameEventStorage & /*ges*/)
{
    return Response::RespFunctionNotAllowed;
}

Response::ResponseCode Server_AbstractParticipant::cmdAttachCard(const Command_AttachCard & /*cmd*/,
                                                                 ResponseContainer & /*rc*/,
                                                                 GameEventStorage & /*ges*/)
{
    return Response::RespFunctionNotAllowed;
}

Response::ResponseCode Server_AbstractParticipant::cmdCreateToken(const Command_CreateToken & /*cmd*/,
                                                                  ResponseContainer & /*rc*/,
                                                                  GameEventStorage & /*ges*/)
{
    return Response::RespFunctionNotAllowed;
}

Response::ResponseCode Server_AbstractParticipant::cmdCreateArrow(const Command_CreateArrow & /*cmd*/,
                                                                  ResponseContainer & /*rc*/,
                                                                  GameEventStorage & /*ges*/)
{
    return Response::RespFunctionNotAllowed;
}

Response::ResponseCode Server_AbstractParticipant::cmdDeleteArrow(const Command_DeleteArrow & /*cmd*/,
                                                                  ResponseContainer & /*rc*/,
                                                                  GameEventStorage & /*ges*/)
{
    return Response::RespFunctionNotAllowed;
}

Response::ResponseCode Server_AbstractParticipant::cmdSetCardAttr(const Command_SetCardAttr & /*cmd*/,
                                                                  ResponseContainer & /*rc*/,
                                                                  GameEventStorage & /*ges*/)
{
    return Response::RespFunctionNotAllowed;
}

Response::ResponseCode Server_AbstractParticipant::cmdSetCardCounter(const Command_SetCardCounter & /*cmd*/,
                                                                     ResponseContainer & /*rc*/,
                                                                     GameEventStorage & /*ges*/)
{
    return Response::RespFunctionNotAllowed;
}

Response::ResponseCode Server_AbstractParticipant::cmdIncCardCounter(const Command_IncCardCounter & /*cmd*/,
                                                                     ResponseContainer & /*rc*/,
                                                                     GameEventStorage & /*ges*/)
{
    return Response::RespFunctionNotAllowed;
}

Response::ResponseCode Server_AbstractParticipant::cmdIncCounter(const Command_IncCounter & /*cmd*/,
                                                                 ResponseContainer & /*rc*/,
                                                                 GameEventStorage & /*ges*/)
{
    return Response::RespFunctionNotAllowed;
}

Response::ResponseCode Server_AbstractParticipant::cmdCreateCounter(const Command_CreateCounter & /*cmd*/,
                                                                    ResponseContainer & /*rc*/,
                                                                    GameEventStorage & /*ges*/)
{
    return Response::RespFunctionNotAllowed;
}

Response::ResponseCode Server_AbstractParticipant::cmdSetCounter(const Command_SetCounter & /*cmd*/,
                                                                 ResponseContainer & /*rc*/,
                                                                 GameEventStorage & /*ges*/)
{
    return Response::RespFunctionNotAllowed;
}

Response::ResponseCode Server_AbstractParticipant::cmdDelCounter(const Command_DelCounter & /*cmd*/,
                                                                 ResponseContainer & /*rc*/,
                                                                 GameEventStorage & /*ges*/)
{
    return Response::RespFunctionNotAllowed;
}

Response::ResponseCode Server_AbstractParticipant::cmdNextTurn(const Command_NextTurn & /*cmd*/,
                                                               ResponseContainer & /*rc*/,
                                                               GameEventStorage & /*ges*/)
{
    if (!game->getGameStarted()) {
        return Response::RespGameNotStarted;
    }

    if (!isJudge()) {
        return Response::RespFunctionNotAllowed;
    }

    game->passTurn(true); // a judge's pass is forced: it does not wait on a hand over its limit
    return Response::RespOk;
}

Response::ResponseCode Server_AbstractParticipant::cmdSetActivePhase(const Command_SetActivePhase &cmd,
                                                                     ResponseContainer & /*rc*/,
                                                                     GameEventStorage & /*ges*/)
{
    if (!game->getGameStarted()) {
        return Response::RespGameNotStarted;
    }

    if (!isJudge()) {
        return Response::RespFunctionNotAllowed;
    }

    if (cmd.phase() > static_cast<quint32>(Server_Game::END_PHASE)) {
        return Response::RespContextError;
    }

    game->turn().setActivePhase(cmd.phase());

    return Response::RespOk;
}

Response::ResponseCode Server_AbstractParticipant::cmdDumpZone(const Command_DumpZone & /*cmd*/,
                                                               ResponseContainer & /*rc*/,
                                                               GameEventStorage & /*ges*/)
{
    return Response::RespFunctionNotAllowed;
}

Response::ResponseCode Server_AbstractParticipant::cmdRevealCards(const Command_RevealCards & /*cmd*/,
                                                                  ResponseContainer & /*rc*/,
                                                                  GameEventStorage & /*ges*/)
{
    return Response::RespFunctionNotAllowed;
}

Response::ResponseCode Server_AbstractParticipant::cmdRevealRandomCards(const Command_RevealRandomCards & /*cmd*/,
                                                                        ResponseContainer & /*rc*/,
                                                                        GameEventStorage & /*ges*/)
{
    return Response::RespFunctionNotAllowed;
}

Response::ResponseCode Server_AbstractParticipant::cmdChangeZoneProperties(const Command_ChangeZoneProperties & /*cmd*/,
                                                                           ResponseContainer & /*rc*/,
                                                                           GameEventStorage & /*ges*/)
{
    return Response::RespFunctionNotAllowed;
}

Response::ResponseCode Server_AbstractParticipant::cmdReverseTurn(const Command_ReverseTurn & /*cmd*/,
                                                                  ResponseContainer & /*rc*/,
                                                                  GameEventStorage &ges)
{
    if (!isJudge()) {
        if (isSpectator()) {
            return Response::RespFunctionNotAllowed;
        }

        if (!game->getGameStarted()) {
            return Response::RespGameNotStarted;
        }
    }

    // With the rules on, the turn order is the table's: the active player or a judge turns it round.
    if (!isJudge() && ges.getForcedByJudge() == -1 && (game->getCommanderRules() || game->getAutomateCardEffects()) &&
        game->turn().getActivePlayer() != playerId) {
        return Response::RespContextError;
    }

    bool reversedTurn = game->reverseTurnOrder();

    Event_ReverseTurn event;
    event.set_reversed(reversedTurn);
    ges.enqueueGameEvent(event, playerId);

    return Response::RespOk;
}

Response::ResponseCode Server_AbstractParticipant::cmdSetPlayerOrder(const Command_SetPlayerOrder &cmd,
                                                                     ResponseContainer & /*rc*/,
                                                                     GameEventStorage & /*ges*/)
{
    if ((game->getHostId() != playerId) && !(userInfo->user_level() & ServerInfo_User::IsModerator)) {
        return Response::RespFunctionNotAllowed;
    }

    if (game->getGameStarted()) {
        return Response::RespContextError;
    }

    if (cmd.randomize()) {
        game->shufflePlayerSeats();
    } else {
        QList<QString> playerNames;
        for (int i = 0; i < cmd.player_names_size(); ++i) {
            playerNames.append(QString::fromStdString(cmd.player_names(i)));
        }
        game->reorderPlayerSeats(playerNames);
    }

    // Clients learn the new seating from the Event_PlayerOrderChanged that
    // reseatPlayers broadcasts; no full game state resend is needed for it.
    return Response::RespOk;
}

namespace
{
/// Commands whose events may offer triggers. Everything else (resolves, undos, judge commands) clears the queue.
bool commandOffersTriggers(GameCommand::GameCommandType type)
{
    // Manual play only: a hand-made draw, tap, life change, attach or targeting arrow offers what a script waits for.
    return type == GameCommand::MOVE_CARD || type == GameCommand::DRAW_CARDS || type == GameCommand::SET_CARD_ATTR ||
           type == GameCommand::INC_COUNTER || type == GameCommand::SET_COUNTER || type == GameCommand::CREATE_ARROW ||
           type == GameCommand::FLIP_CARD || type == GameCommand::ATTACH_CARD ||
           type == GameCommand::SHUFFLE; // P5e: Mode$ Shuffled
}

/// Commands whose automated moves offer ChangesZoneAll triggers (and nothing else): a resolve, an ability's effect,
/// a prompt answer, a paid cost and combat damage. Undos and judge commands offer nothing.
bool commandOffersZoneBatches(GameCommand::GameCommandType type)
{
    return type == GameCommand::RESOLVE_CARD || type == GameCommand::ACTIVATE_ABILITY ||
           type == GameCommand::PROMPT_RESPONSE || type == GameCommand::PAY_COST || type == GameCommand::TAP_FOR_MANA ||
           type == GameCommand::DEAL_COMBAT_DAMAGE || type == GameCommand::CREATE_TOKEN ||
           type == GameCommand::SET_DESIGNATION; // P5d: a judge-set monarch sets BecomeMonarch off
}

bool isReadOnlyOrUiPrefCommand(GameCommand::GameCommandType type, const GameCommand &command)
{
    if (type == GameCommand::PAY_COST && command.HasExtension(Command_PayCost::ext) &&
        command.GetExtension(Command_PayCost::ext).preview()) {
        return true;
    }
    return type == GameCommand::QUERY_CARD_SUPPORT || type == GameCommand::QUERY_VALID_TARGETS ||
           type == GameCommand::SET_PHASE_STOPS || type == GameCommand::SET_PLAYMAT ||
           type == GameCommand::SET_FREEFORM_BATTLEFIELD || type == GameCommand::SET_SIDEBOARD_PLAN ||
           type == GameCommand::SET_SIDEBOARD_LOCK || type == GameCommand::SET_CARD_PRINTING;
}

/// The released web client draws its opening hand with Command_DrawCards 7 from an empty hand. That is part of the
/// pregame and does not count as keeping.
bool isOpeningHandDraw(Server_Game *game, int playerId, const Command_DrawCards &draw)
{
    if (draw.number() != 7 || game->hasKeptOpeningHand(playerId)) {
        return false;
    }
    const auto players = game->getPlayers();
    const Server_AbstractPlayer *player = players.value(playerId, nullptr);
    const Server_CardZone *hand = player ? player->getZones().value(ZoneNames::HAND, nullptr) : nullptr;
    return player && !player->getConceded() && hand && hand->getCards().isEmpty();
}

/// The London mulligan puts cards on the bottom with Command_MoveCard from hand to library (confirmDiscard). That is
/// still part of mulliganing and does not count as keeping.
bool isOpeningHandBottomMove(Server_Game *game, int playerId, const Command_MoveCard &move)
{
    if (game->hasKeptOpeningHand(playerId)) {
        return false;
    }
    const int from = move.has_start_player_id() ? move.start_player_id() : playerId;
    const int to = move.has_target_player_id() ? move.target_player_id() : playerId;
    return from == playerId && to == playerId && move.start_zone() == ZoneNames::HAND &&
           move.target_zone() == ZoneNames::DECK && move.cards_to_move().card_size() > 0;
}

/// Before every player has kept: mulligan, keep, concede, opening-hand draw, mulligan bottom move and non-game
/// commands are allowed without recording a keep.
bool isAllowedBeforePregameEnds(Server_Game *game,
                                int playerId,
                                GameCommand::GameCommandType type,
                                const GameCommand &command)
{
    switch (type) {
        case GameCommand::MULLIGAN:
        case GameCommand::KEEP_HAND:
        case GameCommand::CONCEDE:
        case GameCommand::UNCONCEDE:
        case GameCommand::GAME_SAY:
            return true;
        case GameCommand::DRAW_CARDS:
            return isOpeningHandDraw(game, playerId, command.GetExtension(Command_DrawCards::ext));
        case GameCommand::MOVE_CARD:
            return isOpeningHandBottomMove(game, playerId, command.GetExtension(Command_MoveCard::ext));
        default:
            return false;
    }
}

qint64 slowCommandThresholdMs()
{
    static const qint64 threshold = []() -> qint64 {
        bool ok = false;
        const qint64 val = qEnvironmentVariableIntValue("SERVATRICE_SLOW_CMD_MS", &ok);
        return ok && val >= 0 ? val : 50;
    }();
    return threshold;
}

/// Whether @p card is a permanent spell: a creature, artifact, enchantment, planeswalker or battle with a script. A
/// copy (a token), a land and a card the library doesn't know are not.
bool isPermanentSpell(Server_Game *game, const Server_Card *card)
{
    const rules::CardScriptLibrary *library = game->getRoom()->getServer()->getCardScriptLibrary();
    if (!library || card->getDestroyOnZoneChange() || card->isOfferedTrigger()) {
        return false;
    }
    const serverrules::FaceChoice choice = serverrules::chooseFace(*library, card);
    if (!choice) {
        return false;
    }
    const QStringList types = choice.script->faces[choice.face].types.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    return !types.contains(QLatin1String("Land")) &&
           (types.contains(QLatin1String("Creature")) || types.contains(QLatin1String("Artifact")) ||
            types.contains(QLatin1String("Enchantment")) || types.contains(QLatin1String("Planeswalker")) ||
            types.contains(QLatin1String("Battle")));
}

/// A permanent spell a command moves from the mover's own stack onto a battlefield (any player's, wherever it is
/// placed): the move runs exactly as asked, and afterwards it is recorded like a resolve.
struct MovedPermanentSpell
{
    Server_Card *card = nullptr;
    int stackIndex = 0;
    int globalIndex = -1;
    QString name;
    ResolveSnapshotCard snapshot;
};

MovedPermanentSpell movedPermanentSpell(Server_Game *game, int playerId, const GameCommand &command)
{
    MovedPermanentSpell moved;
    if (!game->getAutomateCardEffects() || !command.HasExtension(Command_MoveCard::ext)) {
        return moved;
    }
    const Command_MoveCard &move = command.GetExtension(Command_MoveCard::ext);
    const int startId = move.has_start_player_id() ? move.start_player_id() : playerId;
    if (startId != playerId || move.start_zone() != ZoneNames::STACK || move.target_zone() != ZoneNames::TABLE ||
        move.cards_to_move().card_size() != 1) {
        return moved;
    }
    Server_AbstractPlayer *player = game->getPlayer(playerId);
    Server_CardZone *stack = player ? player->getZones().value(ZoneNames::STACK, nullptr) : nullptr;
    Server_Card *card = stack ? stack->getCard(move.cards_to_move().card(0).card_id()) : nullptr;
    if (!card || !isPermanentSpell(game, card)) {
        return moved;
    }
    moved.card = card;
    moved.stackIndex = qMax(0, int(stack->getCards().indexOf(card)));
    moved.globalIndex = game->stack().globalStackIndexOf(playerId, card->getId());
    // #2017: the history is published to every player; a face-down spell stays nameless (CR 708.5).
    const serverrules::CardPublicIdentity identity =
        serverrules::publicIdentityOf(card, move.cards_to_move().card(0).face_down());
    moved.name = identity.faceDown ? QStringLiteral("a face-down spell") : identity.name;
    moved.snapshot = effectsupport::snapshotCard(card, playerId, playerId, ZoneNames::TABLE, 0);
    return moved;
}

/// Records a moved permanent spell that sits on a battlefield now, so undo can return it to the stack.
void recordMovedPermanentSpell(Server_Game *game, int playerId, const MovedPermanentSpell &moved)
{
    const Server_CardZone *zone = moved.card->getZone();
    if (!zone || zone->getName() != QLatin1String(ZoneNames::TABLE)) {
        return; // the move was refused or sent the card elsewhere
    }
    ResolveRecord record;
    record.casterPlayerId = playerId;
    record.spellCardId = moved.snapshot.cardId;
    record.spellName = moved.name;
    record.spellPlaced = true;
    record.originalStackIndex = moved.stackIndex;
    record.globalStackIndex = moved.globalIndex;
    record.spellSnapshot = moved.snapshot;
    record.steps.append(
        effecthandlers::movedPermanentSpellStep(game, playerId, moved.card, moved.stackIndex, moved.globalIndex));
    game->pushResolveRecord(record);
}

/// The ability token (an activated ability or a trigger offer, ServerInfo_Card.ability_token) that @p command plays
/// from @p playerId's own stack onto a battlefield, or -1. An ability is never a permanent: a client that plays one
/// like a spell (e.g. one that takes the source's name for a permanent card) means "resolve it".
int abilityPlayedToTable(Server_Game *game, int playerId, const GameCommand &command)
{
    if (!game->getAutomateCardEffects() || !command.HasExtension(Command_MoveCard::ext)) {
        return -1;
    }
    const Command_MoveCard &move = command.GetExtension(Command_MoveCard::ext);
    const int startId = move.has_start_player_id() ? move.start_player_id() : playerId;
    if (startId != playerId || move.start_zone() != ZoneNames::STACK || move.target_zone() != ZoneNames::TABLE ||
        move.cards_to_move().card_size() != 1) {
        return -1;
    }
    Server_AbstractPlayer *player = game->getPlayer(playerId);
    Server_CardZone *stack = player ? player->getZones().value(ZoneNames::STACK, nullptr) : nullptr;
    const Server_Card *card = stack ? stack->getCard(move.cards_to_move().card(0).card_id()) : nullptr;
    if (!card) {
        return -1;
    }
    if (card->isOfferedTrigger()) {
        return card->getId();
    }
    return -1;
}
} // namespace

Response::ResponseCode Server_AbstractParticipant::resolveForOpponent(const Command_ResolveCard &cmd,
                                                                      ResponseContainer &rc,
                                                                      GameEventStorage &ges)
{
    if (!game->getAutomateCardEffects()) {
        return Response::RespFunctionNotAllowed;
    }
    if (!game->getGameStarted()) {
        return Response::RespGameNotStarted;
    }
    if (const auto *sender = qobject_cast<Server_AbstractPlayer *>(this); sender && sender->getConceded()) {
        return Response::RespContextError;
    }
    const rules::CardScriptLibrary *library =
        game->getRoom() ? game->getRoom()->getServer()->getCardScriptLibrary() : nullptr;
    auto *controller = qobject_cast<Server_Player *>(game->getPlayer(cmd.player_id()));
    Server_CardZone *stack = controller ? controller->getZones().value(ZoneNames::STACK, nullptr) : nullptr;
    Server_Card *card = stack ? stack->getCard(cmd.card_id()) : nullptr;
    if (!library || !card) {
        return Response::RespNameNotFound; // also a click that came after the controller's own
    }
    if (cmd.merge() || serverrules::opponentWhoMayResolve(game, *library, controller, card) != playerId) {
        return Response::RespFunctionNotAllowed;
    }
    if (game->getPendingResolve() || (card->getOfferCount() > 1 && !cmd.has_expected_offer_count())) {
        return Response::RespContextError; // an open question is its players' to answer, never ours to replace
    }
    // From here it is the controller's resolve: who is asked, what is undone and who may undo it.
    GameCommand theirs;
    Command_ResolveCard *resolve = theirs.MutableExtension(Command_ResolveCard::ext);
    resolve->CopyFrom(cmd);
    resolve->clear_player_id();
    resolve->clear_face_name();
    controller->setResolvePressedBy(playerId); // what the log and the undo history say (resolved_by_player_id)
    const Response::ResponseCode result = controller->processGameCommand(theirs, rc, ges);
    controller->setResolvePressedBy(-1); // when it was refused before it got there
    return result;
}

Response::ResponseCode Server_AbstractParticipant::processGameCommand(const GameCommand &original,
                                                                      ResponseContainer &rc,
                                                                      GameEventStorage &ges)
{
    GameCommand rewritten;
    const GameCommand *effective = &original;
    if (const int abilityId = abilityPlayedToTable(game, getPlayerId(), original); abilityId >= 0) {
        rewritten.MutableExtension(Command_ResolveCard::ext)->set_card_id(abilityId);
        effective = &rewritten;
    }
    const GameCommand &command = *effective;
    const auto type = (GameCommand::GameCommandType)getPbExtension(command);
    if (type == GameCommand::RESOLVE_CARD) {
        const Command_ResolveCard &resolve = command.GetExtension(Command_ResolveCard::ext);
        if (resolve.player_id() != -1 && resolve.player_id() != playerId) {
            return resolveForOpponent(resolve, rc, ges);
        }
    }
    if (type == GameCommand::LEAVE_GAME || type == GameCommand::KICK_FROM_GAME ||
        type == GameCommand::PROPOSE_SHORTCUT || type == GameCommand::STOP_SHORTCUT ||
        type == GameCommand::ADD_TEST_PLAYER || type == GameCommand::REMOVE_TEST_PLAYER) {
        return dispatchGameCommand(command, rc, ges); // a shortcut's repeats are processGameCommand calls of their own
    }
    if (type == GameCommand::PROMPT_RESPONSE) {
        // Turning a splice offer down changes nothing the others may see, so it runs none of a command's visible
        // follow-ups (an undo entry in the history, a rewind request or draw offer called off).
        const Command_PromptResponse &answer = command.GetExtension(Command_PromptResponse::ext);
        const PendingResolve *offer = game->spliceOfferById(int(answer.prompt_id()));
        if (offer && (offer->responderId == playerId || isJudge()) && (answer.cancel() || answer.option_size() == 0)) {
            const Response::ResponseCode response = cmdPromptResponse(answer, rc, ges);
            game->syncSpliceOffers(ges);
            return response;
        }
    }
    QElapsedTimer totalTimer;
    totalTimer.start();
    if (isReadOnlyOrUiPrefCommand(type, command)) {
        // Read-only commands share one board view for the whole command. State-changing commands cannot take one
        // root scope here because not every mutation calls invalidateActiveEvalCache; their read-only passes open
        // their own scopes and end them before the first change.
        const rules::CardScriptLibrary *library =
            game->getRoom() ? game->getRoom()->getServer()->getCardScriptLibrary() : nullptr;
        std::optional<serverrules::BoardEvalScope> evalScope;
        if (library) {
            evalScope.emplace(game, *library);
        }
        const Response::ResponseCode response = dispatchGameCommand(command, rc, ges);
        const double totalMs = static_cast<double>(totalTimer.nsecsElapsed()) / 1e6;
        if (totalMs >= static_cast<double>(slowCommandThresholdMs())) {
            qWarning().nospace() << "[perf] slow game command game=" << game->getGameId() << " player=" << playerId
                                 << " cmd=" << static_cast<int>(type)
                                 << " readOnly=1 totalMs=" << QString::number(totalMs, 'f', 2);
        }
        return response;
    }
    // KW-OPENING-HAND: opening-hand draws and mulligan bottom moves run without recording a keep. A player's first
    // other game action records their keep (for clients without an explicit keep command) and is carried out. A kept
    // player may keep acting. The first step change or turn pass fixes the hands and asks opening-hand effects, while
    // unkept players may still mulligan until their own keep or first action.
    if (game->getGameStarted() && !isSpectator()) {
        if (!isAllowedBeforePregameEnds(game, playerId, type, command) && !game->hasKeptOpeningHand(playerId)) {
            game->keepOpeningHand(playerId, ges);
            if (game->isPregameComplete()) {
                game->offerOpeningHandEffects(ges); // opening hands are fixed before the action changes them
            }
        }
        // Legacy clients never send Command_KeepHand. The first step change or turn pass fixes the hands (empty hands
        // included) and asks opening-hand effects then, as on develop; unkept players may still mulligan until their
        // own keep or first action.
        if (!game->isPregameComplete() && (type == GameCommand::SET_ACTIVE_PHASE || type == GameCommand::NEXT_TURN)) {
            game->fixOpeningHandsAtStepOrTurn();
            if (game->isPregameComplete()) {
                game->offerOpeningHandEffects(ges);
            }
        }
    }
    // UNDO-S4: any other state-changing command cancels a pending rewind request.
    const bool isUndo = type == GameCommand::UNDO_RESOLVE || type == GameCommand::REWIND_VOTE;
    if (!isUndo && type != GameCommand::GAME_SAY && !isSpectator()) {
        rewindvote::cancelOnAction(game, playerId, ges);
    }
    QElapsedTimer stageTimer;
    stageTimer.start();
    Server_Game *const g = game;
    g->clearTriggerEvents(); // only events of this command may be offered triggers
    if (type != GameCommand::DRAW_CARDS && type != GameCommand::UNDO_DRAW) {
        // Only a draw right before its undo may withdraw offers: another command makes the kept ones stale.
        for (Server_AbstractPlayer *p : g->getPlayers()) {
            if (auto *player = qobject_cast<Server_Player *>(p)) {
                player->clearDrawOffers();
            }
        }
    }
    g->markCommandStart();
    g->clearSagaReadAhead();
    SagaLoreWatch sagaLore(g); // lore counters before the command, whoever changes them
    g->takeResolveEntered();
    const int resolvesBefore = g->getResolvesRecorded();
    const int manaBefore = getManaActionsRecorded();
    QList<QPair<int, int>> sagaOffers; // offers made after a resolve or mana tap; undo withdraws them with the rest
    const serverrules::PlayCheck playCheck = serverrules::beginManualPlay(g, getPlayerId(), command);
    const ServerJournal::Pending journaled = ServerJournal::begin(g, getPlayerId(), command);
    // UNDO-S3: a command that pushes no record of its own is undone from the difference it made. An undo, a mana tap
    // and the mana undo have their own stacks.
    const bool promptWasOpen = undoentries::promptMakesRecord(g);
    std::optional<undoentries::Scope> undoScope;
    // #2445: chat changes nothing on the board; an entry for its post-command recompute would make Undo take back the
    // chat instead of the last action.
    if (!isUndo && type != GameCommand::UNDO_MANA && type != GameCommand::TAP_FOR_MANA &&
        type != GameCommand::GAME_SAY && type != GameCommand::KEEP_HAND) {
        bool labelHidden = false;
        undoentries::CardIdentity card;
        const QString label = undoentries::labelForCommand(g, getPlayerId(), command, &labelHidden, &card);
        undoScope.emplace(g, getPlayerId(), label, undoentries::ScopeKind::Command, labelHidden, card);
        if (type == GameCommand::PROMPT_RESPONSE) {
            undoentries::notePromptAnswerCommand(g);
        }
    }
    const MovedPermanentSpell movedSpell = movedPermanentSpell(g, getPlayerId(), command);
    auto *drawingPlayer = qobject_cast<Server_Player *>(g->getPlayers().value(getPlayerId()));
    const int drawnBefore = drawingPlayer ? drawingPlayer->getLastDrawList().size() : 0;
    const Response::ResponseCode response = dispatchGameCommand(command, rc, ges);
    if (movedSpell.card && response == Response::RespOk && g->getResolvesRecorded() == resolvesBefore) {
        recordMovedPermanentSpell(g, getPlayerId(), movedSpell); // a move that recorded nothing itself
    }
    const bool recordedMove = g->getResolvesRecorded() > resolvesBefore;
    const qint64 dispatchNs = stageTimer.nsecsElapsed();
    stageTimer.restart();
    resolvepause::closeIfGameEnded(g, ges); // F1-6: the last opponent conceded
    if (response == Response::RespOk && type == GameCommand::MOVE_CARD) {
        serverrules::finishManualPlay(g, getPlayerId(), playCheck,
                                      ges); // lands played, before triggers clear the entered list
    }
    if (response == Response::RespOk && !isUndo) {
        offerEnterCopies(g, ges); // a card entering as a copy becomes one before its replacements and triggers
    }
    if (response == Response::RespOk) {
        g->openCastChoices(ges); // MODES-AT-CAST: the modes of a Charm spell cast by this command
    }
    const bool justPaused = response == Response::RespOk && resolvepause::justPaused(g);
    if (justPaused) {
        // F1-6: the resolve stopped for its last pick. What entered gets its enters replacements now; what triggered
        // waits until the resolve has finished.
        g->takeResolveEntered();
        g->applyEnterReplacements(ges);
        offerSagaEntry(g, g->enteredCards(), ges, nullptr, &g->getPendingResolve()->paused->heldSagas);
        resolvepause::holdTriggers(g);
    } else if (commandOffersTriggers(type) && response == Response::RespOk) {
        g->applyEnterReplacements(ges); // the card is tapped before any trigger is offered
        offerSagaEntry(g, g->enteredCards(), ges, &sagaOffers);
        // A command that paid for itself (turning a morph face up, foretelling) is undone as a whole with its payment,
        // so its offers are kept with the payment.
        QList<QPair<int, int>> made;
        const bool withdrawable = getManaActionsRecorded() > manaBefore || (movedSpell.card && recordedMove);
        g->offerTriggers(ges, withdrawable ? &sagaOffers : &made);
        // Only a draw that really drew exactly one card keeps its offers: a multi-card (or failed) draw cannot say
        // which offer belonged to the card an undo takes back.
        if (drawingPlayer && type == GameCommand::DRAW_CARDS &&
            drawingPlayer->getLastDrawList().size() == drawnBefore + 1) {
            drawingPlayer->rememberDrawOffers(drawingPlayer->getLastDrawList().last(), made); // for its undo (CR 603.2)
        }
    } else if (commandOffersZoneBatches(type) && response == Response::RespOk) {
        // A Resolve of a permanent spell is a card entering by the same move Play makes: its enters replacements
        // and triggers apply (a copy or choice it is waiting on has already held its enters event back).
        const bool permanentEntered = type == GameCommand::RESOLVE_CARD && g->takeResolveEntered();
        // Cards and tokens an effect put onto the battlefield enter like any other (tapped, with counters).
        g->applyEnterReplacements(ges);
        if (!isUndo) {
            offerSagaEntry(g, g->enteredCards(), ges, &sagaOffers); // a Saga a resolve put onto the battlefield
        }
        if (permanentEntered) {
            g->offerTriggers(ges, &sagaOffers); // withdrawn with the resolve if it is undone
        } else {
            g->offerZoneBatches(ges, &sagaOffers); // automated moves, life loss, untaps, cards and tokens entering
        }
    } else {
        if (response == Response::RespOk && !isUndo) {
            // A resolve that put a Saga onto the battlefield: its controller still gets the entry offer.
            offerSagaEntry(g, g->enteredCards(), ges, &sagaOffers);
        }
        g->clearTriggerEvents(); // undos and other commands that move cards never offer
    }
    if (justPaused) {
        sagaLore.holdChapters(g->getPendingResolve()->paused->heldSagas);
    } else if (response == Response::RespOk && !isUndo) {
        sagaLore.offerChapters(ges, &sagaOffers);
    }
    g->openDeferredEnterPrompt(ges); // any answer path may have closed the prompt that kept one waiting
    if (!sagaOffers.isEmpty() && g->getResolvesRecorded() > resolvesBefore) {
        g->addOffersToLastResolve(sagaOffers);
    } else if (!sagaOffers.isEmpty() && getManaActionsRecorded() > manaBefore) {
        addOffersToLastMana(sagaOffers);
    }
    // M1-2: `Static$ True` offers resolve now, with this command's own resolve record when it made one
    if (response == Response::RespOk && !justPaused) {
        g->runStaticOffers(ges, g->getResolvesRecorded() > resolvesBefore);
    }
    // Leaving removes this participant and may close the game; removeParticipant recomputes and flushes for itself.
    const qint64 triggersNs = stageTimer.nsecsElapsed();
    stageTimer.restart();
    const rules::CardScriptLibrary *perfLib =
        g->getRoom() ? g->getRoom()->getServer()->getCardScriptLibrary() : nullptr;
    std::optional<serverrules::BoardEvalScope> postCmdScope;
    const auto openPostCmdScope = [&]() {
        if (perfLib && g->getAutomateCardEffects() && g->getGameStarted()) {
            postCmdScope.emplace(g, *perfLib);
        }
    };
    openPostCmdScope();
    g->recomputeStatics(ges);
    if (response == Response::RespOk && !isUndo && !justPaused &&
        (commandOffersTriggers(type) || commandOffersZoneBatches(type))) {
        // What the recompute itself did (a held permanent phasing in tapped as its holder left) raised events after the
        // offers above; they are offered with this command, not left to the next one's clear.
        g->offerTriggers(ges);
    }
    const qint64 recomputeNs = stageTimer.nsecsElapsed();
    stageTimer.restart();
    serverrules::applyTopCardStatics(g, ges, type == GameCommand::CHANGE_ZONE_PROPERTIES);
    const qint64 topCardNs = stageTimer.nsecsElapsed();
    stageTimer.restart();
    if (response == Response::RespOk && !justPaused &&
        ((type == GameCommand::SET_CARD_ATTR && command.GetExtension(Command_SetCardAttr::ext).attribute() == AttrPT) ||
         type == GameCommand::SET_CARD_COUNTER || type == GameCommand::INC_CARD_COUNTER ||
         undoentries::keepsEntry(g))) {
        // #3230: a creature this kills below is a record of its own, so the change gets its entry before that.
        undoentries::closeSegment(g);
    }
    if (!justPaused) { // no state-based action in the middle of a resolve (CR 704.4); a later hand move runs its own
        g->applyAdvisorySbas(ges, isUndo);
    }
    g->settleEffectsOfDeal(); // before the step advance below, which makes its own changes
    // HAND-SIZE-HOLD: a discard (or any change) that brings the held hand within its limit lets the turn go on.
    // CLEANUP-WAIT: the same once an offered cleanup trigger is dealt with.
    bool cleanupHoldReleased = false;
    if (response == Response::RespOk && type != GameCommand::NEXT_TURN && type != GameCommand::KEEP_HAND_SIZE &&
        (g->handSizeHeldPlayer() != -1 || g->cleanupTriggerHeldPlayer() != -1)) {
        // #3903: a release changes the turn, and the view of the board read above belongs to the turn that ends. The
        // steps of the new turn open their own, as they do for a passed turn.
        postCmdScope.reset();
        if (g->handSizeHeldPlayer() != -1) {
            cleanupHoldReleased = g->releaseHandSizeHoldIfMet(ges);
        }
        if (g->cleanupTriggerHeldPlayer() != -1) {
            cleanupHoldReleased = g->releaseCleanupTriggerHoldIfMet(ges) || cleanupHoldReleased;
        }
        openPostCmdScope();
    }
    const qint64 sbaNs = stageTimer.nsecsElapsed();
    stageTimer.restart();
    // Before the step advance below, which closes this command's undo entry: a later change would get one of its own.
    effectsupport::refreshOfferNames(g, ges);
    serverrules::flushPlayState(g, ges);
    postCmdScope.reset();
    const qint64 playStateNs = stageTimer.nsecsElapsed();
    stageTimer.restart();
    g->flushRulesState(ges);
    const qint64 flushNs = stageTimer.nsecsElapsed();
    if (response == Response::RespOk) {
        // KW-OPENING-HAND: once every player has kept, the opening hands and the starting player are fixed and the
        // opening-hand effects are asked in turn order from the starting player (once per game).
        if (g->isPregameComplete()) {
            g->offerOpeningHandEffects(ges);
        }
        // Step auto-advance, once this command's offers and prompts are in place so "nothing waits" is accurate.
        const bool handDraw = type == GameCommand::DRAW_CARDS && g->turn().getActivePlayer() == getPlayerId();
        const bool combatConfirmed = type == GameCommand::CONFIRM_COMBAT;
        // A hand draw that a waiting trigger held back is finished by whoever resolves or declines what waits (the
        // move that declines an offered trigger counts too), as long as the draw step is still the current step.
        constexpr int drawPhase = 2;
        Server_AbstractParticipant *const active = g->getParticipants().value(g->turn().getActivePlayer(), nullptr);
        const bool drawHopPending = !handDraw && active && active->pendingDrawHopEpoch == g->getTurnHistoryEpoch() &&
                                    g->turn().getActivePhase() == drawPhase;
        const bool turnStart = g->takeTurnStart() && (type == GameCommand::NEXT_TURN ||
                                                      type == GameCommand::KEEP_HAND_SIZE || cleanupHoldReleased);
        // A rewind holds the server's step advance until a player acts; an undo itself is not that action.
        if (type != GameCommand::UNDO_RESOLVE && type != GameCommand::UNDO_MANA) {
            undoentries::releaseAutoAdvanceHold(g);
        }
        if (turnStart || type == GameCommand::SET_ACTIVE_PHASE || handDraw || combatConfirmed ||
            type == GameCommand::DEAL_COMBAT_DAMAGE || type == GameCommand::RESOLVE_CARD ||
            type == GameCommand::PROMPT_RESPONSE || (drawHopPending && type == GameCommand::MOVE_CARD) ||
            g->heldHopReady()) {
            const int phaseBefore = g->turn().getActivePhase();
            g->autoPassSteps(ges, handDraw || drawHopPending, combatConfirmed, turnStart);
            if (g->turn().getActivePhase() != phaseBefore) {
                g->applySbasAfterStepChange(ges); // the checks above ran before the step changed
            }
        }
        if (active && (handDraw || drawHopPending || active->pendingDrawHopEpoch >= 0)) {
            const bool stillWaiting = g->turn().getActivePhase() == drawPhase && g->turn().getActivePlayer() >= 0;
            active->pendingDrawHopEpoch =
                (stillWaiting && (handDraw || drawHopPending)) ? g->getTurnHistoryEpoch() : -1;
        }
    }
    g->syncSpliceOffers(ges);
    if (undoScope) {
        // Not while a resolve waits on a prompt (its own paused record is what undo takes back), nor after a mana
        // action
        // A refused command is kept when it changed something anyway (finish pushes nothing for an empty delta): a
        // half-done command's changes must stay undoable.
        // #3313: a refused pass changed nothing, while the comparison takes a waiting trigger for a change (#4364).
        const bool refusedPass =
            response != Response::RespOk && (type == GameCommand::NEXT_TURN || type == GameCommand::SET_ACTIVE_PHASE ||
                                             type == GameCommand::KEEP_HAND_SIZE);
        // A question this command opened that isn't a paused resolve: its record starts after what the command did (a
        // draw by hand that asks about miracle), so that is an entry of its own if it moved anything.
        const bool questionOpen = undoentries::promptMakesRecord(g);
        const bool asked = questionOpen && (!promptWasOpen || type == GameCommand::PROMPT_RESPONSE);
        undoScope->finish(!refusedPass && !justPaused && !(questionOpen && undoentries::promptPaused(g)) &&
                              (getManaActionsRecorded() == manaBefore || undoentries::keepsEntry(g)),
                          asked);
        // finish() may have pushed this command's entry after the flush above: publish it now, not with the next
        // command.
        g->flushRulesState(ges);
    }
    if (response == Response::RespOk && journaled.gated && g->getGameStarted()) {
        g->getJournal().record(g, getPlayerId(), command, journaled); // L1: after this command's own offers and prompts
    }
    g->flushRewindResync(ges); // UNDO-S5: after every event this command queued
    if (!isUndo) {
        undoScope.reset(); // finished above: the restart starts a new game's history, no scope may diff across it
        g->runPendingRestart(ges);
    }
    const qint64 totalNs = totalTimer.nsecsElapsed();
    const double totalMs = static_cast<double>(totalNs) / 1e6;
    if (totalMs >= static_cast<double>(slowCommandThresholdMs())) {
        int permCount = 0;
        int gyCount = 0;
        int exileCount = 0;
        for (const Server_Player *pl : serverrules::livePlayers(g)) {
            if (const auto *z = pl->getZones().value(ZoneNames::TABLE, nullptr)) {
                permCount += static_cast<int>(z->getCards().size());
            }
            if (const auto *z = pl->getZones().value(ZoneNames::GRAVE, nullptr)) {
                gyCount += static_cast<int>(z->getCards().size());
            }
            if (const auto *z = pl->getZones().value(ZoneNames::EXILE, nullptr)) {
                exileCount += static_cast<int>(z->getCards().size());
            }
        }
        qWarning().nospace() << "[perf] slow game command game=" << g->getGameId() << " player=" << playerId
                             << " cmd=" << static_cast<int>(type) << " totalMs=" << QString::number(totalMs, 'f', 2)
                             << " dispatchMs=" << QString::number(static_cast<double>(dispatchNs) / 1e6, 'f', 2)
                             << " triggersMs=" << QString::number(static_cast<double>(triggersNs) / 1e6, 'f', 2)
                             << " recomputeMs=" << QString::number(static_cast<double>(recomputeNs) / 1e6, 'f', 2)
                             << " topCardMs=" << QString::number(static_cast<double>(topCardNs) / 1e6, 'f', 2)
                             << " sbaMs=" << QString::number(static_cast<double>(sbaNs) / 1e6, 'f', 2)
                             << " playStateMs=" << QString::number(static_cast<double>(playStateNs) / 1e6, 'f', 2)
                             << " flushMs=" << QString::number(static_cast<double>(flushNs) / 1e6, 'f', 2)
                             << " permanents=" << permCount << " grave=" << gyCount << " exile=" << exileCount;
    }
    return response;
}

Response::ResponseCode Server_AbstractParticipant::dispatchGameCommand(const GameCommand &command,
                                                                       ResponseContainer &rc,
                                                                       GameEventStorage &ges)
{
    const auto commandType = (GameCommand::GameCommandType)getPbExtension(command);
    const bool drawCommand = commandType == GameCommand::OFFER_DRAW || commandType == GameCommand::ACCEPT_DRAW;
    if (!drawCommand && commandType != GameCommand::GAME_SAY && !isSpectator()) {
        game->withdrawDrawOffer(ges); // a pending draw offer lasts until the next game action
    }
    if (drawCommand) {
        if (isSpectator() || ges.getForcedByJudge() != -1) {
            return Response::RespFunctionNotAllowed;
        }
        return commandType == GameCommand::OFFER_DRAW ? game->offerDraw(playerId, ges)
                                                      : game->acceptDraw(playerId, ges);
    }
    switch (commandType) {
        case GameCommand::KICK_FROM_GAME:
            return cmdKickFromGame(command.GetExtension(Command_KickFromGame::ext), rc, ges);
            break;
        case GameCommand::LEAVE_GAME:
            return cmdLeaveGame(command.GetExtension(Command_LeaveGame::ext), rc, ges);
            break;
        case GameCommand::GAME_SAY:
            return cmdGameSay(command.GetExtension(Command_GameSay::ext), rc, ges);
            break;
        case GameCommand::SHUFFLE:
            return cmdShuffle(command.GetExtension(Command_Shuffle::ext), rc, ges);
            break;
        case GameCommand::MULLIGAN:
            return cmdMulligan(command.GetExtension(Command_Mulligan::ext), rc, ges);
            break;
        case GameCommand::KEEP_HAND:
            return cmdKeepHand(command.GetExtension(Command_KeepHand::ext), rc, ges);
            break;
        case GameCommand::ROLL_DIE:
            return cmdRollDie(command.GetExtension(Command_RollDie::ext), rc, ges);
            break;
        case GameCommand::DRAW_CARDS:
            return cmdDrawCards(command.GetExtension(Command_DrawCards::ext), rc, ges);
            break;
        case GameCommand::UNDO_DRAW:
            return cmdUndoDraw(command.GetExtension(Command_UndoDraw::ext), rc, ges);
            break;
        case GameCommand::FLIP_CARD:
            return cmdFlipCard(command.GetExtension(Command_FlipCard::ext), rc, ges);
            break;
        case GameCommand::ATTACH_CARD:
            return cmdAttachCard(command.GetExtension(Command_AttachCard::ext), rc, ges);
            break;
        case GameCommand::CREATE_TOKEN:
            return cmdCreateToken(command.GetExtension(Command_CreateToken::ext), rc, ges);
            break;
        case GameCommand::CREATE_ARROW:
            return cmdCreateArrow(command.GetExtension(Command_CreateArrow::ext), rc, ges);
            break;
        case GameCommand::DELETE_ARROW:
            return cmdDeleteArrow(command.GetExtension(Command_DeleteArrow::ext), rc, ges);
            break;
        case GameCommand::SET_CARD_ATTR:
            return cmdSetCardAttr(command.GetExtension(Command_SetCardAttr::ext), rc, ges);
            break;
        case GameCommand::SET_CARD_COUNTER:
            return cmdSetCardCounter(command.GetExtension(Command_SetCardCounter::ext), rc, ges);
            break;
        case GameCommand::INC_CARD_COUNTER:
            return cmdIncCardCounter(command.GetExtension(Command_IncCardCounter::ext), rc, ges);
            break;
        case GameCommand::READY_START:
            return cmdReadyStart(command.GetExtension(Command_ReadyStart::ext), rc, ges);
            break;
        case GameCommand::CONCEDE:
            return cmdConcede(command.GetExtension(Command_Concede::ext), rc, ges);
            break;
        case GameCommand::INC_COUNTER:
            return cmdIncCounter(command.GetExtension(Command_IncCounter::ext), rc, ges);
            break;
        case GameCommand::CREATE_COUNTER:
            return cmdCreateCounter(command.GetExtension(Command_CreateCounter::ext), rc, ges);
            break;
        case GameCommand::SET_COUNTER:
            return cmdSetCounter(command.GetExtension(Command_SetCounter::ext), rc, ges);
            break;
        case GameCommand::DEL_COUNTER:
            return cmdDelCounter(command.GetExtension(Command_DelCounter::ext), rc, ges);
            break;
        case GameCommand::NEXT_TURN:
            return cmdNextTurn(command.GetExtension(Command_NextTurn::ext), rc, ges);
            break;
        case GameCommand::SET_ACTIVE_PHASE:
            return cmdSetActivePhase(command.GetExtension(Command_SetActivePhase::ext), rc, ges);
            break;
        case GameCommand::DUMP_ZONE:
            return cmdDumpZone(command.GetExtension(Command_DumpZone::ext), rc, ges);
            break;
        case GameCommand::REVEAL_CARDS:
            return cmdRevealCards(command.GetExtension(Command_RevealCards::ext), rc, ges);
            break;
        case GameCommand::REVEAL_RANDOM_CARDS:
            return cmdRevealRandomCards(command.GetExtension(Command_RevealRandomCards::ext), rc, ges);
            break;
        case GameCommand::MOVE_CARD:
            return cmdMoveCard(command.GetExtension(Command_MoveCard::ext), rc, ges);
            break;
        case GameCommand::SET_SIDEBOARD_PLAN:
            return cmdSetSideboardPlan(command.GetExtension(Command_SetSideboardPlan::ext), rc, ges);
            break;
        case GameCommand::DECK_SELECT:
            return cmdDeckSelect(command.GetExtension(Command_DeckSelect::ext), rc, ges);
            break;
        case GameCommand::SET_SIDEBOARD_LOCK:
            return cmdSetSideboardLock(command.GetExtension(Command_SetSideboardLock::ext), rc, ges);
            break;
        case GameCommand::SET_DESIGNATION:
            return cmdSetDesignation(command.GetExtension(Command_SetDesignation::ext), rc, ges);
            break;
        case GameCommand::COMMANDER_PARTY:
            return cmdCommanderParty(command.GetExtension(Command_CommanderParty::ext), rc, ges);
            break;
        case GameCommand::RESOLVE_CARD:
            return cmdResolveCard(command.GetExtension(Command_ResolveCard::ext), rc, ges);
            break;
        case GameCommand::QUERY_VALID_TARGETS:
            return cmdQueryValidTargets(command.GetExtension(Command_QueryValidTargets::ext), rc, ges);
            break;
        case GameCommand::QUERY_CARD_SUPPORT:
            return cmdQueryCardSupport(command.GetExtension(Command_QueryCardSupport::ext), rc);
        case GameCommand::UNDO_RESOLVE:
            return cmdUndoResolve(command.GetExtension(Command_UndoResolve::ext), rc, ges);
            break;
        case GameCommand::ADD_TEST_PLAYER:
            return cmdAddTestPlayer(command.GetExtension(Command_AddTestPlayer::ext), rc, ges);
        case GameCommand::REMOVE_TEST_PLAYER:
            return cmdRemoveTestPlayer(command.GetExtension(Command_RemoveTestPlayer::ext), rc, ges);
        case GameCommand::KEEP_HAND_SIZE:
            return cmdKeepHandSize(command.GetExtension(Command_KeepHandSize::ext), rc, ges);
        case GameCommand::REWIND_VOTE:
            return cmdRewindVote(command.GetExtension(Command_RewindVote::ext), rc, ges);
        case GameCommand::PROMPT_RESPONSE:
            return cmdPromptResponse(command.GetExtension(Command_PromptResponse::ext), rc, ges);
            break;
        case GameCommand::PROPOSE_SHORTCUT:
            return shortcut::propose(this, command.GetExtension(Command_ProposeShortcut::ext), rc, ges);
        case GameCommand::STOP_SHORTCUT:
            return shortcut::stop(this, command.GetExtension(Command_StopShortcut::ext), ges);
        case GameCommand::DECLARE_ATTACKER:
            return cmdDeclareAttacker(command.GetExtension(Command_DeclareAttacker::ext), rc, ges);
            break;
        case GameCommand::DECLARE_BLOCKER:
            return cmdDeclareBlocker(command.GetExtension(Command_DeclareBlocker::ext), rc, ges);
        case GameCommand::CONFIRM_COMBAT:
            return cmdConfirmCombat(command.GetExtension(Command_ConfirmCombat::ext), rc, ges);
            break;
        case GameCommand::ACTIVATE_ABILITY:
            return cmdActivateAbility(command.GetExtension(Command_ActivateAbility::ext), rc, ges);
        case GameCommand::TAP_FOR_MANA:
            return cmdTapForMana(command.GetExtension(Command_TapForMana::ext), rc, ges);
            break;
        case GameCommand::UNDO_MANA:
            return cmdUndoMana(command.GetExtension(Command_UndoMana::ext), rc, ges);
        case GameCommand::SET_CARD_PRINTING:
            return cmdSetCardPrinting(command.GetExtension(Command_SetCardPrinting::ext), rc, ges);
        case GameCommand::SET_FREEFORM_BATTLEFIELD:
            return cmdSetFreeformBattlefield(command.GetExtension(Command_SetFreeformBattlefield::ext), rc, ges);
        case GameCommand::SET_PHASE_STOPS:
            return cmdSetPhaseStops(command.GetExtension(Command_SetPhaseStops::ext), rc, ges);
        case GameCommand::PAY_COST:
            return cmdPayCost(command.GetExtension(Command_PayCost::ext), rc, ges);
            break;
        case GameCommand::DEAL_COMBAT_DAMAGE:
            return cmdDealCombatDamage(command.GetExtension(Command_DealCombatDamage::ext), rc, ges);
            break;
        case GameCommand::CHANGE_ZONE_PROPERTIES:
            return cmdChangeZoneProperties(command.GetExtension(Command_ChangeZoneProperties::ext), rc, ges);
            break;
        case GameCommand::UNCONCEDE:
            return cmdUnconcede(command.GetExtension(Command_Unconcede::ext), rc, ges);
            break;
        case GameCommand::JUDGE:
            return cmdJudge(command.GetExtension(Command_Judge::ext), rc, ges);
            break;
        case GameCommand::REVERSE_TURN:
            return cmdReverseTurn(command.GetExtension(Command_ReverseTurn::ext), rc, ges);
            break;
        case GameCommand::SET_PLAYMAT:
            return cmdSetPlaymat(command.GetExtension(Command_SetPlaymat::ext), rc, ges);
            break;
        case GameCommand::SET_PLAYER_ORDER:
            return cmdSetPlayerOrder(command.GetExtension(Command_SetPlayerOrder::ext), rc, ges);
            break;
        default:
            return Response::RespInvalidCommand;
    }
}

void Server_AbstractParticipant::sendGameEvent(const GameEventContainer &cont)
{
    QMutexLocker locker(&playerMutex);

    if (userInterface) {
        userInterface->sendProtocolItem(cont);
    }
}

void Server_AbstractParticipant::setUserInterface(Server_AbstractUserInterface *_userInterface)
{
    playerMutex.lock();
    userInterface = _userInterface;
    playerMutex.unlock();

    pingTime = _userInterface ? 0 : -1;

    Event_PlayerPropertiesChanged event;
    event.mutable_player_properties()->set_ping_seconds(pingTime);

    GameEventStorage ges;
    ges.setGameEventContext(Context_ConnectionStateChanged());
    ges.enqueueGameEvent(event, playerId);
    ges.sendToGame(game);
}

void Server_AbstractParticipant::disconnectClient(Server_AbstractUserInterface *expectedUi)
{
    {
        QMutexLocker locker(&playerMutex);
        if (expectedUi != nullptr && userInterface != expectedUi) {
            // A newer session has already reclaimed this seat; do not detach it.
            return;
        }
    }
    if (isSpectator()) {
        game->removeParticipant(this, Event_Leave::USER_DISCONNECTED);
    } else {
        setUserInterface(nullptr);
    }
}

void Server_AbstractParticipant::getInfo(ServerInfo_Player *info,
                                         Server_AbstractParticipant *recipient,
                                         bool /* omniscient */,
                                         bool withUserInfo)
{
    getProperties(*info->mutable_properties(), withUserInfo);
    // Only the recipient learns its own sharing factor: everyone else's entry stays untouched, so
    // no client can tell who shares an address with whom.
    if (recipient == this) {
        const int sharedAddressCount = game->getSharedAddressCount(this);
        if (sharedAddressCount > 1) {
            info->mutable_properties()->set_shared_address_count(sharedAddressCount);
        }
    }
}
