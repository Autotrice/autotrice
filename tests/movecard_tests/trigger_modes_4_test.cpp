/** @file trigger_modes_4_test.cpp
 *  @brief TRIGGER-MODES-4: UnlockDoor (Room door state), AttackersDeclaredOneTarget and ValidAttackersAmount.
 *         Has its own scripts and deck; scripts are made-up cards in Forge syntax.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_card_effects.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QList>
#include <QProcessEnvironment>
#include <QString>
#include <gtest/gtest.h>
#include <iostream>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deal_combat_damage.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_draw_cards.pb.h>
#include <libcockatrice/protocol/pb/command_flip_card.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_set_designation.pb.h>
#include <libcockatrice/protocol/pb/command_set_phase_stops.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

class LowestRng : public RNG_Abstract
{
public:
    unsigned int rand(int min, int) override
    {
        return static_cast<unsigned int>(min);
    }
};

class QuietUserInterface : public Server_AbstractUserInterface
{
public:
    QuietUserInterface(Server *_server, const ServerInfo_User &_userInfo) : Server_AbstractUserInterface(_server)
    {
        setUserInfo(_userInfo);
    }
    int getLastCommandTime() const override
    {
        return 0;
    }
    bool addSaidMessageSize(int) override
    {
        return true;
    }
    void sendProtocolItem(const Response &) override
    {
    }
    void sendProtocolItem(const SessionEvent &) override
    {
    }
    void sendProtocolItem(const GameEventContainer &container) override
    {
        for (const GameEvent &event : container.event_list()) {
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                notices.append(event.GetExtension(Event_GameLogNotice::ext).notice_type());
            }
        }
    }
    QList<int> notices;
    void sendProtocolItem(const RoomEvent &) override
    {
    }
};

/// A server with a card script library, as Servatrice has when game/forge_cardsfolder is set.
class ScriptedServer : public FakeServer
{
public:
    rules::CardScriptLibrary library;
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return &library;
    }
};

const char *kScripts[][2] = {
    {"lobby", "Name:Test Lobby\nManaCost:1 W\nTypes:Enchantment Room\n"
              "T:Mode$ UnlockDoor | ValidPlayer$ You | ValidCard$ Card.Self | ThisDoor$ True | Execute$ TrigLife\n"
              "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"
              "AlternateMode:Split\n\nALTERNATE\n\nName:Test Cellar\nManaCost:2 B\nTypes:Enchantment Room\n"
              "T:Mode$ UnlockDoor | ValidPlayer$ You | ValidCard$ Card.Self | ThisDoor$ True | Execute$ TrigLife\n"
              "SVar:TrigLife:DB$ GainLife | LifeAmount$ 2\n"},
    {"pursuer", "Name:Test Pursuer\nManaCost:2\nTypes:Artifact\n"
                "T:Mode$ AttackersDeclaredOneTarget | AttackingPlayer$ You | TriggerZones$ Battlefield | "
                "Execute$ TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"horde", "Name:Test Horde\nManaCost:2\nTypes:Artifact\n"
              "T:Mode$ AttackersDeclared | ValidAttackers$ Creature | ValidAttackersAmount$ GE3 | AttackingPlayer$ "
              "You | TriggerZones$ Battlefield | Execute$ TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    // P5d trigger modes (train-p5d-trigger-modes-batch-a).
    {"crewer_watcher", "Name:Test Crewer Watcher\nManaCost:2\nTypes:Artifact\n"
                       "T:Mode$ Crewed | ValidCrew$ Creature.YouCtrl | TriggerZones$ Battlefield | Execute$ TrigLife\n"
                       "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"human_crewer_watcher",
     "Name:Test Human Crewer Watcher\nManaCost:2\nTypes:Artifact\n"
     "T:Mode$ Crewed | ValidCrew$ Human.YouCtrl | TriggerZones$ Battlefield | Execute$ TrigLife\n"
     "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"crew_rover", "Name:Test Crew Rover\nManaCost:2\nTypes:Artifact Vehicle\nPT:3/3\nK:Crew:1\n"
                   "T:Mode$ BecomesCrewed | ValidCard$ Card.Self | TriggerZones$ Battlefield | Execute$ TrigLife\n"
                   "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"first_crew_rover", "Name:Test First Crew Rover\nManaCost:2\nTypes:Artifact Vehicle\nPT:3/3\nK:Crew:1\n"
                         "T:Mode$ BecomesCrewed | ValidCard$ Card.Self | FirstTimeCrewed$ True | ValidCrewAmount$ 2 | "
                         "TriggerZones$ Battlefield | Execute$ TrigLife\n"
                         "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"exert_watcher", "Name:Test Exert Watcher\nManaCost:2\nTypes:Artifact\n"
                      "T:Mode$ Exerted | ValidCard$ Creature.YouCtrl | TriggerZones$ Battlefield | Execute$ TrigLife\n"
                      "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"exert_creature", "Name:Test Exert Creature\nManaCost:1 G\nTypes:Creature Elf\nPT:1/1\n"
                       "A:AB$ Mana | Cost$ T Exert<1/CARDNAME> | Produced$ G\n"},
    {"explore_watcher",
     "Name:Test Explore Watcher\nManaCost:2\nTypes:Artifact\n"
     "T:Mode$ Explores | ValidCard$ Creature.YouCtrl | TriggerZones$ Battlefield | Execute$ TrigLife\n"
     "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"explore_land_watcher",
     "Name:Test Explore Land Watcher\nManaCost:2\nTypes:Artifact\n"
     "T:Mode$ Explores | ValidCard$ Creature.YouCtrl | ValidExplored$ Land | TriggerZones$ Battlefield | "
     "Execute$ TrigLife\n"
     "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"explore_nonland_watcher",
     "Name:Test Explore Nonland Watcher\nManaCost:2\nTypes:Artifact\n"
     "T:Mode$ Explores | ValidCard$ Creature.YouCtrl | ValidExplored$ Card.nonLand | TriggerZones$ Battlefield | "
     "Execute$ TrigLife\n"
     "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"explorer", "Name:Test Explorer\nManaCost:1 G\nTypes:Creature Scout\nPT:1/1\n"
                 "A:AB$ Explore | Cost$ 0 | Defined$ Self\n"},
    {"prolif_watcher", "Name:Test Prolif Watcher\nManaCost:2\nTypes:Artifact\n"
                       "T:Mode$ Proliferate | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigLife\n"
                       "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"prolif_opp_watcher", "Name:Test Prolif Opp Watcher\nManaCost:2\nTypes:Artifact\n"
                           "T:Mode$ Proliferate | ValidPlayer$ Opponent | TriggerZones$ Battlefield | Execute$ "
                           "TrigLife\n"
                           "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"proliferate", "Name:Test Proliferate\nManaCost:U\nTypes:Sorcery\nA:SP$ Proliferate\n"},
    {"prolif2", "Name:Test Prolif Twice\nManaCost:U\nTypes:Sorcery\nA:SP$ Proliferate | Amount$ 2\n"},
    {"monarch_watcher", "Name:Test Monarch Watcher\nManaCost:2\nTypes:Artifact\n"
                        "T:Mode$ BecomeMonarch | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigLife\n"
                        "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"monarch_opp_watcher", "Name:Test Monarch Opp Watcher\nManaCost:2\nTypes:Artifact\n"
                            "T:Mode$ BecomeMonarch | ValidPlayer$ Opponent | TriggerZones$ Battlefield | Execute$ "
                            "TrigLife\n"
                            "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"crown", "Name:Test Crown\nManaCost:2 W\nTypes:Sorcery\nA:SP$ BecomeMonarch | Defined$ You\n"},
    {"rival_crown", "Name:Test Rival Crown\nManaCost:2 W\nTypes:Sorcery\nA:SP$ BecomeMonarch | ValidTgts$ Opponent\n"},
    {"adapt_watcher", "Name:Test Adapt Watcher\nManaCost:2\nTypes:Artifact\n"
                      "T:Mode$ Adapt | ValidCard$ Creature.YouCtrl | TriggerZones$ Battlefield | Execute$ TrigLife\n"
                      "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"adapter", "Name:Test Adapter\nManaCost:1 G\nTypes:Creature Beast\nPT:1/1\n"
                "A:AB$ PutCounter | Cost$ 2 G | Defined$ Self | Adapt$ 2\n"},
    {"renown_watcher",
     "Name:Test Renown Watcher\nManaCost:2\nTypes:Artifact\n"
     "T:Mode$ BecomeRenowned | ValidCard$ Creature.YouCtrl | TriggerZones$ Battlefield | Execute$ TrigLife\n"
     "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"renown_hero", "Name:Test Renown Hero\nManaCost:1 W\nTypes:Creature Human Warrior\nPT:2/2\nK:Renown:1\n"},
    {"renown_solemnity", "Name:Test Renown Solemnity\nManaCost:2\nTypes:Artifact\n"
                         "S:Mode$ CantPutCounter | ValidCard$ Creature.YouCtrl | CounterType$ P1P1 | Description$ no "
                         "counters\n"},
    {"renown_doubler", "Name:Test Renown Doubler\nManaCost:2 G\nTypes:Enchantment\n"
                       "R:Event$ AddCounter | ActiveZones$ Battlefield | ValidCard$ Permanent.YouCtrl | "
                       "ValidCounterType$ P1P1 | ReplaceWith$ DoubleCounters | Description$ twice\n"
                       "SVar:DoubleCounters:DB$ ReplaceCounter | ValidCounterType$ P1P1 | Amount$ X\n"
                       "SVar:X:ReplaceCount$CounterNum/Twice\n"},
    {"renown_opaque", "Name:Test Renown Opaque\nManaCost:2\nTypes:Artifact\n"
                      "R:Event$ AddCounter | ActiveZones$ Battlefield | ValidCard$ Permanent.YouCtrl | "
                      "ReplaceWith$ Mystery | Description$ unreadable\n"
                      "SVar:Mystery:DB$ Draw | NumCards$ 1\n"},
    {"copy_watcher", "Name:Test Copy Watcher\nManaCost:2\nTypes:Artifact\n"
                     "T:Mode$ SpellCopy | ValidActivatingPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigLife\n"
                     "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"copy_target", "Name:Test Copy Target\nManaCost:U\nTypes:Instant\n"},
    {"copier", "Name:Test Copier\nManaCost:2 U\nTypes:Instant\n"
               "A:SP$ CopySpellAbility | ValidTgts$ Instant | TargetType$ Spell | MayChooseTarget$ True\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Lobby",
                             "Test Pursuer",
                             "Test Horde",
                             "Test Crewer Watcher",
                             "Test Human Crewer Watcher",
                             "Test Crew Rover",
                             "Test First Crew Rover",
                             "Test Exert Watcher",
                             "Test Exert Creature",
                             "Test Explore Watcher",
                             "Test Explore Land Watcher",
                             "Test Explore Nonland Watcher",
                             "Test Explorer",
                             "Test Prolif Watcher",
                             "Test Prolif Opp Watcher",
                             "Test Proliferate",
                             "Test Prolif Twice",
                             "Test Monarch Watcher",
                             "Test Monarch Opp Watcher",
                             "Test Crown",
                             "Test Rival Crown",
                             "Test Adapt Watcher",
                             "Test Adapter",
                             "Test Renown Watcher",
                             "Test Renown Hero",
                             "Test Renown Solemnity",
                             "Test Renown Doubler",
                             "Test Renown Opaque",
                             "Test Copy Watcher",
                             "Test Copy Target",
                             "Test Copier"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 14; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class TriggerModes4Test : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};
    ResponseContainer rc{0};

    void dealRenownCombat(Server_Card *hero)
    {
        game->setActivePhase(kDeclareAttackers);
        ASSERT_EQ(declare(players[0], hero, 1), Response::RespOk);
        ASSERT_EQ(confirm(players[0]), Response::RespOk);
        game->setActivePhase(6); // declare blockers
        ASSERT_EQ(confirmBlocks(players[1]), Response::RespOk);
        GameCommand command;
        command.MutableExtension(Command_DealCombatDamage::ext);
        GameEventStorage dealGes;
        ASSERT_EQ(players[0]->processGameCommand(command, rc, dealGes), Response::RespOk);
        dealGes.sendToGame(game);
    }

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        for (int i = 0; i < 3; ++i) {
            users[i].set_name(std::string(1, char('A' + i)));
            users[i].set_user_level(ServerInfo_User::IsRegistered);
            uis[i] = new QuietUserInterface(&server, users[i]);
        }
    }

    void TearDown() override
    {
        delete game;
        for (auto *ui : uis) {
            delete ui;
        }
        rng = nullptr;
    }

    void startGame(bool automate = true, bool commander = false)
    {
        GameConfig config{.creatorInfo = users[0],
                          .gameId = 1,
                          .description = QString(),
                          .password = QString(),
                          .maxPlayers = 3,
                          .gameTypes = QList<int>(),
                          .onlyBuddies = false,
                          .onlyRegistered = false,
                          .spectatorsAllowed = false,
                          .spectatorsNeedPassword = false,
                          .spectatorsCanTalk = false,
                          .spectatorsSeeEverything = false,
                          .startingLifeTotal = 40,
                          .shareDecklistsOnLoad = false,
                          .shufflePlayers = false,
                          .commanderRules = commander,
                          .automateCardEffects = automate};
        game = new Server_Game(config, &room);
        for (auto *ui : uis) {
            game->addPlayer(ui, rc, GameRoleInfo{}, false);
        }
        const auto all = game->getPlayers();
        for (int i = 0; i < 3; ++i) {
            players[i] = qobject_cast<Server_Player *>(all.value(i));
            ASSERT_NE(players[i], nullptr);
            Command_DeckSelect cmd;
            cmd.set_deck(makeDeck());
            GameEventStorage ges;
            ASSERT_EQ(players[i]->cmdDeckSelect(cmd, rc, ges), Response::RespOk);
            players[i]->setReadyStart(true);
        }
        QMetaObject::invokeMethod(game, "doStartGameIfReady", Qt::DirectConnection, Q_ARG(bool, false));
        ASSERT_TRUE(game->getGameStarted());
        keepAllOpeningHands(game);
        ASSERT_EQ(game->getActivePlayer(), players[0]->getPlayerId());
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from the library to @p to (a zone name) outside any command.
    static Server_Card *place(Server_Player *player, const QString &name, const char *to)
    {
        for (const char *from : {ZoneNames::DECK, ZoneNames::HAND}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int index = 0; index < cards.size(); ++index) {
                if (cards[index]->getName() != name || from == to) {
                    continue;
                }
                const QList<Server_Card *> before = zone(player, to)->getCards();
                CardToMove move;
                move.set_card_id(index); // hidden zones address a card by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0), Response::RespOk);
                for (Server_Card *card : zone(player, to)->getCards()) {
                    if (!before.contains(card)) {
                        return card;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// A client's Command_MoveCard of @p card from @p from to the same player's @p to.
    Response::ResponseCode
    moveCmd(Server_Player *player, Server_Card *card, const char *from, const char *to, int faceDown = -1)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(from);
        CardToMove *item = cmd->mutable_cards_to_move()->add_card();
        item->set_card_id(card->getId());
        if (faceDown >= 0) {
            item->set_face_down(faceDown != 0);
        }
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(to);
        cmd->set_x(0);
        cmd->set_y(0);
        GameEventStorage ges;
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    /// Draws @p name into @p player's hand and casts it.
    Response::ResponseCode cast(Server_Player *player, const QString &name, int faceDown = -1)
    {
        Server_Card *card = place(player, name, ZoneNames::HAND);
        return card ? moveCmd(player, card, ZoneNames::HAND, ZoneNames::STACK, faceDown) : Response::RespNameNotFound;
    }

    static Server_Card *stackTop(Server_Player *player)
    {
        const QList<Server_Card *> cards = zone(player, ZoneNames::STACK)->getCards();
        return cards.isEmpty() ? nullptr : cards.last();
    }

    /// The private prompt request of a command's events (the one only its responder got).
    static Event_PromptRequest requestOf(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_PromptRequest::ext) &&
                !item->getRecipients().testFlag(GameEventStorageItem::SendToOthers)) {
                return event.GetExtension(Event_PromptRequest::ext);
            }
        }
        return {};
    }

    /// Answers an open prompt through the ordinary command path, so its offers are made as usual.
    Response::ResponseCode
    answer(Server_Player *player, const Event_PromptRequest &request, std::initializer_list<unsigned> options)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_PromptResponse::ext);
        cmd->set_prompt_id(request.prompt().prompt_id());
        for (unsigned option : options) {
            cmd->add_option(option);
        }
        return send(player, command);
    }

    /// Activates ability @p index of @p card, keeping the events (the cost question, if any).
    Response::ResponseCode activate(Server_Player *player, Server_Card *card, int index, GameEventStorage &ges)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_ActivateAbility::ext);
        cmd->set_card_id(card->getId());
        cmd->set_ability_index(index);
        return player->processGameCommand(command, rc, ges);
    }

    /// Resolves @p card, keeping the events (a prompt it asks, if any).
    Response::ResponseCode resolveWithEvents(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
        return player->processGameCommand(command, rc, ges);
    }

    void activateAndResolve(Server_Player *player, Server_Card *card, int index)
    {
        GameEventStorage act;
        ASSERT_EQ(activate(player, card, index, act), Response::RespOk);
        act.sendToGame(game);
        ASSERT_EQ(resolveCmd(player, stackTop(player)), Response::RespOk);
    }

    Response::ResponseCode undoManaCmd(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_UndoMana::ext);
        return send(player, command);
    }

    /// An arrow from @p source on @p from's stack to a card (on whatever zone it is in) or, with no card, to @p to.
    Response::ResponseCode arrowTo(Server_Player *from, Server_Card *source, Server_Player *to, Server_Card *target)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_CreateArrow::ext);
        cmd->set_start_player_id(from->getPlayerId());
        cmd->set_start_zone(ZoneNames::STACK);
        cmd->set_start_card_id(source->getId());
        cmd->set_target_player_id(to->getPlayerId());
        if (target) {
            cmd->set_target_zone(target->getZone()->getName().toStdString());
            cmd->set_target_card_id(target->getId());
        }
        return send(from, command);
    }

    /// Puts the first library card called @p name on top of the library.
    static void toTop(Server_Player *player, const QString &name)
    {
        Server_CardZone *deck = zone(player, ZoneNames::DECK);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i);
                GameEventStorage ges;
                ASSERT_EQ(player->moveCard(ges, deck, {&move}, deck, 0, 0), Response::RespOk);
                return;
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
    }

    static int life(Server_Player *player)
    {
        return player->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
    }

    static QList<Server_Card *> offers(Server_Player *player)
    {
        QList<Server_Card *> result;
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                result.append(card);
            }
        }
        return result;
    }

    /// The offered triggers only (not an activated ability token, which isOfferedTrigger too).
    static QList<Server_Card *> triggerOffers(Server_Player *player)
    {
        QList<Server_Card *> result;
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger() && !card->isOfferedAbility()) {
                result.append(card);
            }
        }
        return result;
    }

    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        GameEventStorage ges;
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode resolveCmd(Server_Player *player, Server_Card *card)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
        return send(player, command);
    }

    Response::ResponseCode undoCmd(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
        return send(player, command);
    }

    Response::ResponseCode tapCmd(Server_Player *player, Server_Card *card)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_TapForMana::ext);
        cmd->set_card_id(card->getId());
        cmd->set_ability_index(0);
        return send(player, command);
    }

    /// G1a: how many triggers @p player's offers stand for (identical ones from one event share a token).
    static int memberCount(Server_Player *player)
    {
        int members = 0;
        for (const Server_Card *offer : offers(player)) {
            members += offer->getOfferCount();
        }
        return members;
    }

    int noticeCount(Event_GameLogNotice::NoticeType type) const
    {
        return int(uis[0]->notices.count(int(type)));
    }

    static constexpr int kDeclareAttackers = 5;

    Response::ResponseCode declare(Server_Player *player, const Server_Card *card, int defender, int defenderCard = -1)
    {
        Command_DeclareAttacker cmd;
        cmd.set_card_id(card->getId());
        cmd.set_defender_player_id(defender);
        cmd.set_defender_card_id(defenderCard);
        GameEventStorage ges;
        const Response::ResponseCode response = player->cmdDeclareAttacker(cmd, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode confirm(Server_Player *player, bool unconfirm = false)
    {
        Command_ConfirmCombat cmd;
        cmd.set_step(Command_ConfirmCombat::ATTACKERS);
        cmd.set_unconfirm(unconfirm);
        GameEventStorage ges;
        const Response::ResponseCode response = player->cmdConfirmCombat(cmd, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode confirmBlocks(Server_Player *player)
    {
        Command_ConfirmCombat cmd;
        cmd.set_step(Command_ConfirmCombat::BLOCKERS);
        GameEventStorage ges;
        const Response::ResponseCode response = player->cmdConfirmCombat(cmd, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    /// Puts @p name on player 0's battlefield and declares it against @p defender.
    Server_Card *attacker(const QString &name, int defender = 1, int defenderCard = -1)
    {
        Server_Card *card = place(players[0], name, ZoneNames::TABLE);
        EXPECT_EQ(declare(players[0], card, defender, defenderCard), Response::RespOk);
        return card;
    }
};

/// Helpers for the Room tests.
class RoomTest : public TriggerModes4Test
{
protected:
    /// Casts "Test Lobby" as @p face (stack, then resolve) and returns the permanent on the battlefield.
    Server_Card *castRoom(const char *face)
    {
        Server_Card *card = place(players[0], "Test Lobby", ZoneNames::HAND);
        GameCommand cast;
        auto *move = cast.MutableExtension(Command_MoveCard::ext);
        move->set_start_player_id(players[0]->getPlayerId());
        move->set_start_zone(ZoneNames::HAND);
        CardToMove *item = move->mutable_cards_to_move()->add_card();
        item->set_card_id(card->getId());
        item->set_active_face(face); // the client names the half it casts
        move->set_target_player_id(players[0]->getPlayerId());
        move->set_target_zone(ZoneNames::STACK);
        move->set_x(0);
        move->set_y(0);
        GameEventStorage castGes;
        EXPECT_EQ(players[0]->processGameCommand(cast, rc, castGes), Response::RespOk);
        castGes.sendToGame(game);
        GameCommand resolve;
        auto *cmd = resolve.MutableExtension(Command_ResolveCard::ext);
        cmd->set_card_id(card->getId());
        cmd->set_face_name(face);
        GameEventStorage ges;
        EXPECT_EQ(players[0]->processGameCommand(resolve, rc, ges), Response::RespOk);
        ges.sendToGame(game);
        return zone(players[0], ZoneNames::TABLE)->getCards().isEmpty()
                   ? nullptr
                   : zone(players[0], ZoneNames::TABLE)->getCards().last();
    }

    Response::ResponseCode setFace(Server_Card *card, const char *face)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_SetCardAttr::ext);
        cmd->set_zone(ZoneNames::TABLE);
        cmd->set_card_id(card->getId());
        cmd->set_attribute(AttrActiveFace);
        cmd->set_attr_value(face);
        GameEventStorage ges;
        const Response::ResponseCode response = players[0]->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode undoCmd()
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
        GameEventStorage ges;
        const Response::ResponseCode response = players[0]->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    static QStringList infoDoors(Server_Card *card)
    {
        ServerInfo_Card info;
        card->getInfo(&info);
        QStringList doors;
        for (const std::string &door : info.unlocked_doors()) {
            doors.append(QString::fromStdString(door));
        }
        return doors;
    }
};

TEST_F(RoomTest, CastingARoomUnlocksTheHalfItWasCastAsAndOffersTheTrigger)
{
    startGame();
    Server_Card *door = castRoom("Test Lobby");
    ASSERT_NE(door, nullptr);
    EXPECT_EQ(door->getUnlockedDoors(), QStringList{"Test Lobby"});
    EXPECT_EQ(offers(players[0]).size(), 1) << "when you unlock this door";
}

TEST_F(RoomTest, SwitchingToTheLockedHalfUnlocksItOnce)
{
    startGame();
    Server_Card *door = castRoom("Test Lobby");
    ASSERT_NE(door, nullptr);
    ASSERT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(setFace(door, "Test Cellar"), Response::RespOk);
    EXPECT_EQ(door->getUnlockedDoors(), (QStringList{"Test Lobby", "Test Cellar"}));
    EXPECT_EQ(offers(players[0]).size(), 2) << "the second door's own trigger";
    ASSERT_EQ(setFace(door, "Test Lobby"), Response::RespOk);
    ASSERT_EQ(setFace(door, "Test Cellar"), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 2) << "an unlocked door does not unlock again";
}

TEST_F(RoomTest, DoorStateIsSentToAReconnectingClient)
{
    startGame();
    Server_Card *door = castRoom("Test Lobby");
    ASSERT_NE(door, nullptr);
    EXPECT_EQ(infoDoors(door), QStringList{"Test Lobby"});
    ASSERT_EQ(setFace(door, "Test Cellar"), Response::RespOk);
    EXPECT_EQ(infoDoors(door), (QStringList{"Test Lobby", "Test Cellar"}));
}

TEST_F(RoomTest, UndoingTheResolveClearsTheDoorsAndWithdrawsTheOffer)
{
    startGame();
    Server_Card *door = castRoom("Test Lobby");
    ASSERT_NE(door, nullptr);
    ASSERT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(undoCmd(), Response::RespOk);
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().isEmpty()) << "the Room is back on the stack";
    EXPECT_TRUE(door->getUnlockedDoors().isEmpty());
    EXPECT_TRUE(offers(players[0]).isEmpty());
}

TEST_F(RoomTest, LeavingTheBattlefieldLocksTheDoorsAgain)
{
    startGame();
    Server_Card *door = castRoom("Test Lobby");
    ASSERT_NE(door, nullptr);
    ASSERT_EQ(moveCmd(players[0], door, ZoneNames::TABLE, ZoneNames::HAND), Response::RespOk);
    EXPECT_TRUE(door->getUnlockedDoors().isEmpty());
}

TEST_F(RoomTest, AutomationOffTracksNothing)
{
    startGame(false);
    Server_Card *door = place(players[0], "Test Lobby", ZoneNames::TABLE);
    ASSERT_NE(door, nullptr);
    ASSERT_EQ(setFace(door, "Test Lobby"), Response::RespOk);
    EXPECT_TRUE(door->getUnlockedDoors().isEmpty());
    EXPECT_TRUE(offers(players[0]).isEmpty());
}

TEST_F(TriggerModes4Test, OneTargetOffersOncePerDefender)
{
    startGame();
    place(players[0], "Test Pursuer", ZoneNames::TABLE);
    game->setActivePhase(kDeclareAttackers);
    attacker("Test Bear", 1);
    attacker("Test Bear", 1);
    ASSERT_EQ(confirm(players[0]), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 1) << "two attackers at one player: one trigger";
    ASSERT_EQ(confirm(players[0], true), Response::RespOk);
    attacker("Test Bear", 2);
    ASSERT_EQ(confirm(players[0]), Response::RespOk);
    EXPECT_EQ(memberCount(players[0]), 2) << "a second defender: a second trigger";
}

TEST_F(TriggerModes4Test, AmountGateNeedsThreeAttackers)
{
    startGame();
    place(players[0], "Test Horde", ZoneNames::TABLE);
    game->setActivePhase(kDeclareAttackers);
    attacker("Test Bear", 1);
    attacker("Test Bear", 2);
    ASSERT_EQ(confirm(players[0]), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "two attackers";
    ASSERT_EQ(confirm(players[0], true), Response::RespOk);
    attacker("Test Bear", 1);
    ASSERT_EQ(confirm(players[0]), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 1) << "three attackers";
}

// P5d trigger modes (train-p5d-trigger-modes-batch-a).

TEST_F(TriggerModes4Test, AdaptOffersToTheAdaptingPermanentAndUndoes)
{
    startGame();
    place(players[0], "Test Adapt Watcher", ZoneNames::TABLE);
    Server_Card *adapter = place(players[0], "Test Adapter", ZoneNames::TABLE);
    const int before = life(players[0]);
    activateAndResolve(players[0], adapter, 0);
    const int plus = Server_Card::canonicalCounterId("+1/+1");
    EXPECT_EQ(adapter->getCounter(plus), 2);
    const auto held = triggerOffers(players[0]);
    ASSERT_EQ(held.size(), 1) << "the Adapt trigger is offered";
    ASSERT_EQ(resolveCmd(players[0], held[0]), Response::RespOk);
    EXPECT_EQ(life(players[0]), before + 1);
    // A permanent that already has +1/+1 counters does not adapt again.
    activateAndResolve(players[0], adapter, 0);
    EXPECT_EQ(adapter->getCounter(plus), 2);
    EXPECT_TRUE(triggerOffers(players[0]).isEmpty());
}

TEST_F(TriggerModes4Test, AdaptWatcherIgnoresAnotherPlayersCreature)
{
    startGame();
    place(players[0], "Test Adapt Watcher", ZoneNames::TABLE);
    Server_Card *adapter = place(players[1], "Test Adapter", ZoneNames::TABLE);
    activateAndResolve(players[1], adapter, 0);
    EXPECT_TRUE(triggerOffers(players[0]).isEmpty()) << "ValidCard$ Creature.YouCtrl";
}

TEST_F(TriggerModes4Test, ExertingAManaSourceOffersExerted)
{
    startGame();
    place(players[0], "Test Exert Watcher", ZoneNames::TABLE);
    Server_Card *elf = place(players[0], "Test Exert Creature", ZoneNames::TABLE);
    elf->setSummoningSick(false);
    ASSERT_EQ(tapCmd(players[0], elf), Response::RespOk);
    EXPECT_TRUE(elf->getExerted());
    EXPECT_EQ(triggerOffers(players[0]).size(), 1);
}

TEST_F(TriggerModes4Test, UndoManaTakesTheExertBackAndWithdrawsTheOffer)
{
    startGame();
    place(players[0], "Test Exert Watcher", ZoneNames::TABLE);
    Server_Card *elf = place(players[0], "Test Exert Creature", ZoneNames::TABLE);
    elf->setSummoningSick(false);
    ASSERT_EQ(tapCmd(players[0], elf), Response::RespOk);
    ASSERT_EQ(triggerOffers(players[0]).size(), 1);
    ASSERT_EQ(undoManaCmd(players[0]), Response::RespOk);
    EXPECT_FALSE(elf->getExerted());
    EXPECT_TRUE(triggerOffers(players[0]).isEmpty());
}

TEST_F(TriggerModes4Test, ExploringALandOffersTheLandWatcherOnly)
{
    startGame();
    place(players[0], "Test Explore Watcher", ZoneNames::TABLE);
    place(players[0], "Test Explore Land Watcher", ZoneNames::TABLE);
    place(players[0], "Test Explore Nonland Watcher", ZoneNames::TABLE);
    Server_Card *scout = place(players[0], "Test Explorer", ZoneNames::TABLE);
    toTop(players[0], "Forest");
    activateAndResolve(players[0], scout, 0);
    EXPECT_EQ(triggerOffers(players[0]).size(), 2) << "the any-reveal watcher and the land watcher";
}

TEST_F(TriggerModes4Test, ExploringANonlandOffersTheNonlandWatcher)
{
    startGame();
    place(players[0], "Test Explore Land Watcher", ZoneNames::TABLE);
    place(players[0], "Test Explore Nonland Watcher", ZoneNames::TABLE);
    Server_Card *scout = place(players[0], "Test Explorer", ZoneNames::TABLE);
    toTop(players[0], "Test Bear");
    GameEventStorage act;
    ASSERT_EQ(activate(players[0], scout, 0, act), Response::RespOk);
    act.sendToGame(game);
    Server_Card *ability = stackTop(players[0]);
    GameEventStorage res;
    ASSERT_EQ(resolveWithEvents(players[0], ability, res), Response::RespOk);
    const Event_PromptRequest prompt = requestOf(res);
    ASSERT_NE(prompt.prompt().prompt_id(), 0u) << "a nonland asks to stay on top or go to the graveyard";
    res.sendToGame(game);
    ASSERT_EQ(answer(players[0], prompt, {0}), Response::RespOk); // leave it on top
    EXPECT_EQ(triggerOffers(players[0]).size(), 1) << "only ValidExplored$ Card.nonLand";
}

TEST_F(TriggerModes4Test, ProliferateOffersOnceAndUndoRestoresTheCounter)
{
    startGame();
    place(players[0], "Test Prolif Watcher", ZoneNames::TABLE);
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::TABLE);
    const int plus = Server_Card::canonicalCounterId("+1/+1");
    ASSERT_TRUE(bear->setCounterByType("+1/+1", 1));
    Server_Card *spell = place(players[0], "Test Proliferate", ZoneNames::STACK);
    GameEventStorage res;
    ASSERT_EQ(resolveWithEvents(players[0], spell, res), Response::RespOk);
    const Event_PromptRequest prompt = requestOf(res);
    ASSERT_GT(prompt.prompt().options_size(), 0);
    res.sendToGame(game);
    ASSERT_EQ(answer(players[0], prompt, {0}), Response::RespOk); // the bear
    EXPECT_EQ(bear->getCounter(plus), 2);
    EXPECT_EQ(triggerOffers(players[0]).size(), 1);
    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    EXPECT_EQ(bear->getCounter(plus), 1);
    EXPECT_TRUE(triggerOffers(players[0]).isEmpty());
}

TEST_F(TriggerModes4Test, ProliferateWatcherFiltersByPlayer)
{
    startGame();
    place(players[0], "Test Prolif Watcher", ZoneNames::TABLE);     // ValidPlayer$ You
    place(players[0], "Test Prolif Opp Watcher", ZoneNames::TABLE); // ValidPlayer$ Opponent
    Server_Card *bear = place(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_TRUE(bear->setCounterByType("+1/+1", 1));
    Server_Card *spell = place(players[1], "Test Proliferate", ZoneNames::STACK);
    GameEventStorage res;
    ASSERT_EQ(resolveWithEvents(players[1], spell, res), Response::RespOk);
    const Event_PromptRequest prompt = requestOf(res);
    ASSERT_GT(prompt.prompt().options_size(), 0);
    res.sendToGame(game);
    ASSERT_EQ(answer(players[1], prompt, {0}), Response::RespOk);
    EXPECT_EQ(triggerOffers(players[0]).size(), 1) << "only the opponent watcher";
}

// Amount$ N proliferates N times, and each action is its own trigger event (CR 701.34).
TEST_F(TriggerModes4Test, ProliferateTwiceOffersTheWatcherOncePerAction)
{
    startGame();
    place(players[0], "Test Prolif Watcher", ZoneNames::TABLE);
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::TABLE);
    const int plus = Server_Card::canonicalCounterId("+1/+1");
    ASSERT_TRUE(bear->setCounterByType("+1/+1", 1));
    Server_Card *spell = place(players[0], "Test Prolif Twice", ZoneNames::STACK);
    GameEventStorage res;
    ASSERT_EQ(resolveWithEvents(players[0], spell, res), Response::RespOk);
    const Event_PromptRequest prompt = requestOf(res);
    ASSERT_GT(prompt.prompt().options_size(), 0);
    res.sendToGame(game);
    ASSERT_EQ(answer(players[0], prompt, {0}), Response::RespOk); // round 1: the bear
    ASSERT_NE(game->getPendingResolve(), nullptr) << "the second proliferate asks again";
    Event_PromptRequest second;
    second.mutable_prompt()->set_prompt_id(game->getPendingResolve()->promptId);
    ASSERT_EQ(answer(players[0], second, {0}), Response::RespOk); // round 2: the bear
    EXPECT_EQ(bear->getCounter(plus), 3);
    int offered = 0;
    for (const Server_Card *offer : triggerOffers(players[0])) {
        offered += offer->getOfferCount();
    }
    EXPECT_EQ(offered, 2) << "one Mode$ Proliferate trigger per action";
}

TEST_F(TriggerModes4Test, BecomingMonarchOffersTheYouWatcherOnly)
{
    startGame(true, true); // designations need Commander rules
    place(players[0], "Test Monarch Watcher", ZoneNames::TABLE);
    place(players[0], "Test Monarch Opp Watcher", ZoneNames::TABLE);
    Server_Card *crown = place(players[0], "Test Crown", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolveWithEvents(players[0], crown, ges), Response::RespOk);
    ges.sendToGame(game);
    EXPECT_EQ(game->getDesignationHolder(Command_SetDesignation::MONARCH), players[0]->getPlayerId());
    EXPECT_EQ(triggerOffers(players[0]).size(), 1);
}

TEST_F(TriggerModes4Test, AnOpponentBecomingMonarchByEffectOffersTheOpponentWatcherOnly)
{
    startGame(true, true);
    Server_Card *you = place(players[0], "Test Monarch Watcher", ZoneNames::TABLE);
    Server_Card *opp = place(players[0], "Test Monarch Opp Watcher", ZoneNames::TABLE);
    Server_Card *crown = place(players[0], "Test Rival Crown", ZoneNames::STACK);
    ASSERT_EQ(arrowTo(players[0], crown, players[1], nullptr), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolveWithEvents(players[0], crown, ges), Response::RespOk);
    ges.sendToGame(game);
    EXPECT_EQ(game->getDesignationHolder(Command_SetDesignation::MONARCH), players[1]->getPlayerId());
    const auto offers = triggerOffers(players[0]);
    ASSERT_EQ(offers.size(), 1);
    EXPECT_EQ(offers.first()->getName(), opp->getName()) << "offered " << offers.first()->getName().toStdString();
    EXPECT_NE(offers.first()->getName(), you->getName());
}

TEST_F(TriggerModes4Test, SettingMonarchOnAnotherPlayerOffersTheOpponentWatcher)
{
    startGame(true, true);
    place(players[0], "Test Monarch Opp Watcher", ZoneNames::TABLE);
    GameCommand command;
    auto *cmd = command.MutableExtension(Command_SetDesignation::ext);
    cmd->set_designation(Command_SetDesignation::MONARCH);
    cmd->set_player_id(players[1]->getPlayerId());
    ASSERT_EQ(send(players[0], command), Response::RespOk);
    EXPECT_EQ(game->getDesignationHolder(Command_SetDesignation::MONARCH), players[1]->getPlayerId());
    EXPECT_EQ(triggerOffers(players[0]).size(), 1);
}

TEST_F(TriggerModes4Test, CopyingASpellOffersSpellCopyToTheCopier)
{
    startGame();
    place(players[0], "Test Copy Watcher", ZoneNames::TABLE);
    Server_Card *target = place(players[0], "Test Copy Target", ZoneNames::HAND);
    Server_Card *copier = place(players[0], "Test Copier", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[0], target, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(moveCmd(players[0], copier, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[0], copier, players[0], target), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], copier), Response::RespOk);
    EXPECT_EQ(triggerOffers(players[0]).size(), 1);
}

TEST_F(TriggerModes4Test, CrewingOffersCrewedToTheCrewer)
{
    startGame();
    place(players[0], "Test Crewer Watcher", ZoneNames::TABLE);       // ValidCrew$ Creature.YouCtrl
    place(players[0], "Test Human Crewer Watcher", ZoneNames::TABLE); // ValidCrew$ Human.YouCtrl
    Server_Card *rover = place(players[0], "Test Crew Rover", ZoneNames::TABLE);
    place(players[0], "Test Bear", ZoneNames::TABLE);
    GameEventStorage act;
    ASSERT_EQ(activate(players[0], rover, 0, act), Response::RespOk);
    const Event_PromptRequest prompt = requestOf(act);
    ASSERT_NE(prompt.prompt().prompt_id(), 0u);
    act.sendToGame(game);
    ASSERT_EQ(answer(players[0], prompt, {0}), Response::RespOk); // the bear crews
    EXPECT_EQ(triggerOffers(players[0]).size(), 1) << "the creature watcher matches, the human one does not";
}

TEST_F(TriggerModes4Test, BecomesCrewedReadsFirstTimeAndCrewAmount)
{
    startGame();
    Server_Card *rover = place(players[0], "Test First Crew Rover", ZoneNames::TABLE);
    for (int i = 0; i < 4; ++i) {
        place(players[0], "Test Bear", ZoneNames::TABLE);
    }
    // First crew of the turn, by two creatures.
    GameEventStorage act;
    ASSERT_EQ(activate(players[0], rover, 0, act), Response::RespOk);
    Server_Card *ability = stackTop(players[0]);
    const Event_PromptRequest prompt = requestOf(act);
    ASSERT_NE(prompt.prompt().prompt_id(), 0u);
    act.sendToGame(game);
    ASSERT_EQ(answer(players[0], prompt, {0, 1}), Response::RespOk);
    GameEventStorage res;
    ASSERT_EQ(resolveWithEvents(players[0], ability, res), Response::RespOk);
    res.sendToGame(game);
    const auto held = triggerOffers(players[0]);
    ASSERT_EQ(held.size(), 1) << "FirstTimeCrewed$ True and exactly two crewers";
    ASSERT_EQ(resolveCmd(players[0], held[0]), Response::RespOk);
    // A second crew of the turn is not the first one any more.
    GameEventStorage act2;
    ASSERT_EQ(activate(players[0], rover, 0, act2), Response::RespOk);
    Server_Card *ability2 = stackTop(players[0]);
    const Event_PromptRequest prompt2 = requestOf(act2);
    ASSERT_NE(prompt2.prompt().prompt_id(), 0u);
    act2.sendToGame(game);
    ASSERT_EQ(answer(players[0], prompt2, {0, 1}), Response::RespOk);
    GameEventStorage res2;
    ASSERT_EQ(resolveWithEvents(players[0], ability2, res2), Response::RespOk);
    res2.sendToGame(game);
    EXPECT_TRUE(triggerOffers(players[0]).isEmpty());
}

TEST_F(TriggerModes4Test, RenownCombatDamageMakesTheCreatureRenownedAndOffers)
{
    startGame();
    place(players[0], "Test Renown Watcher", ZoneNames::TABLE);
    Server_Card *hero = place(players[0], "Test Renown Hero", ZoneNames::TABLE);
    hero->setPT(QStringLiteral("2/2")); // the server only knows P/T from the client's card database; tests set it
    game->setActivePhase(kDeclareAttackers);
    ASSERT_EQ(declare(players[0], hero, 1), Response::RespOk);
    ASSERT_EQ(confirm(players[0]), Response::RespOk);
    game->setActivePhase(6); // declare blockers
    ASSERT_EQ(confirmBlocks(players[1]), Response::RespOk);
    GameCommand command;
    command.MutableExtension(Command_DealCombatDamage::ext);
    GameEventStorage dealGes;
    const Response::ResponseCode dealt = players[0]->processGameCommand(command, rc, dealGes);
    QString refusal;
    for (const auto *item : dealGes.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_GameLogNotice::ext) &&
            event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::COMBAT_REFUSED) {
            refusal = QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
        }
    }
    dealGes.sendToGame(game);
    ASSERT_EQ(dealt, Response::RespOk) << refusal.toStdString();
    EXPECT_TRUE(hero->isRenowned());
    EXPECT_EQ(hero->getCounter(Server_Card::canonicalCounterId("+1/+1")), 1);
    EXPECT_EQ(triggerOffers(players[0]).size(), 1) << "Mode$ BecomeRenowned";
    int renownedSteps = 0;
    if (game->hasResolveHistory()) {
        for (const ResolveUndoStep &step : game->lastResolveRecord().steps) {
            renownedSteps += step.kind == ResolveUndoStep::Renowned ? 1 : 0;
        }
    }
    EXPECT_EQ(renownedSteps, 1) << "the resolve records the renowned flag for undo";
    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    EXPECT_FALSE(hero->isRenowned());
    EXPECT_EQ(hero->getCounter(Server_Card::canonicalCounterId("+1/+1")), 0);
}

TEST_F(TriggerModes4Test, RenownCountersGoThroughCounterReplacementsAndStillRenown)
{
    // CR 614.5: a doubler applies to the renown counters.
    startGame();
    place(players[0], "Test Renown Doubler", ZoneNames::TABLE);
    Server_Card *hero = place(players[0], "Test Renown Hero", ZoneNames::TABLE);
    hero->setPT(QStringLiteral("2/2"));
    dealRenownCombat(hero);
    EXPECT_TRUE(hero->isRenowned());
    EXPECT_EQ(hero->getCounter(Server_Card::canonicalCounterId("+1/+1")), 2);
}

TEST_F(TriggerModes4Test, RenownStillBecomesRenownedWhenTheCountersAreReducedToZero)
{
    // CR 702.112a / CR 609.3: no counters land (can't be put), yet the creature becomes renowned and triggers.
    startGame();
    place(players[0], "Test Renown Watcher", ZoneNames::TABLE);
    place(players[0], "Test Renown Solemnity", ZoneNames::TABLE);
    Server_Card *hero = place(players[0], "Test Renown Hero", ZoneNames::TABLE);
    hero->setPT(QStringLiteral("2/2"));
    dealRenownCombat(hero);
    EXPECT_TRUE(hero->isRenowned());
    EXPECT_EQ(hero->getCounter(Server_Card::canonicalCounterId("+1/+1")), 0);
    EXPECT_EQ(triggerOffers(players[0]).size(), 1) << "Mode$ BecomeRenowned";
    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    EXPECT_FALSE(hero->isRenowned());
}

TEST_F(TriggerModes4Test, RenownLeavesAnUnreadableCounterReplacementToThePlayers)
{
    startGame();
    place(players[0], "Test Renown Opaque", ZoneNames::TABLE);
    Server_Card *hero = place(players[0], "Test Renown Hero", ZoneNames::TABLE);
    hero->setPT(QStringLiteral("2/2"));
    dealRenownCombat(hero);
    EXPECT_FALSE(hero->isRenowned());
    EXPECT_EQ(hero->getCounter(Server_Card::canonicalCounterId("+1/+1")), 0);
}

} // namespace
