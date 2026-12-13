/** @file crime_trigger_test.cpp
 *  @brief W20-14 CRIME-UNLOCK: Mode$ CommitCrime is offered once per spell when its controller targets an opponent,
 * something an opponent controls or a card in an opponent's graveyard. Made-up cards in Forge syntax.
 *  @ingroup Tests
 */

#include "game/effect_support.h"
#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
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
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_draw_cards.pb.h>
#include <libcockatrice/protocol/pb/command_flip_card.pb.h>
#include <libcockatrice/protocol/pb/command_inc_counter.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_set_phase_stops.pb.h>
#include <libcockatrice/protocol/pb/command_undo_draw.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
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
    {"watch",
     "Name:Test Watch\nManaCost:2\nTypes:Artifact\n"
     "T:Mode$ CommitCrime | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigLife\n"
     "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"limit",
     "Name:Test Limit\nManaCost:2\nTypes:Artifact\n"
     "T:Mode$ CommitCrime | ValidPlayer$ You | TriggerZones$ Battlefield | ActivationLimit$ 1 | Execute$ TrigLife\n"
     "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"foe",
     "Name:Test Foe\nManaCost:2\nTypes:Artifact\n"
     "T:Mode$ CommitCrime | ValidPlayer$ Opponent | TriggerZones$ Battlefield | Execute$ TrigLife\n"
     "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"turn",
     "Name:Test Turn\nManaCost:2\nTypes:Artifact\n"
     "T:Mode$ CommitCrime | ValidPlayer$ You | PlayerTurn$ True | TriggerZones$ Battlefield | Execute$ TrigLife\n"
     "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"odd",
     "Name:Test Odd\nManaCost:2\nTypes:Artifact\n"
     "T:Mode$ CommitCrime | ValidPlayer$ You | ValidCause$ Card | TriggerZones$ Battlefield | Execute$ TrigLife\n"
     "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"bolt", "Name:Test Bolt\nManaCost:R\nTypes:Instant\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Watch", "Test Limit", "Test Foe", "Test Turn", "Test Odd", "Test Bear", "Test Bear"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 12; ++i) {
        deck.addCard("Test Bolt", "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class CrimeTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[4];
    QuietUserInterface *uis[4] = {};
    Server_Game *game = nullptr;
    Server_Player *players[4] = {};
    ResponseContainer rc{0};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        for (int i = 0; i < 4; ++i) {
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

    void startGame(bool automate = true)
    {
        GameConfig config{.creatorInfo = users[0],
                          .gameId = 1,
                          .description = QString(),
                          .password = QString(),
                          .maxPlayers = 4,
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
                          .commanderRules = false,
                          .automateCardEffects = automate};
        game = new Server_Game(config, &room);
        for (auto *ui : uis) {
            game->addPlayer(ui, rc, GameRoleInfo{}, false);
        }
        const auto all = game->getPlayers();
        for (int i = 0; i < 4; ++i) {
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

    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        GameEventStorage ges;
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode drawCmd(Server_Player *player, int number)
    {
        GameCommand command;
        command.MutableExtension(Command_DrawCards::ext)->set_number(number);
        return send(player, command);
    }

    Response::ResponseCode tapCmd(Server_Player *player, Server_Card *card, bool tapped)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_SetCardAttr::ext);
        cmd->set_zone(ZoneNames::TABLE);
        cmd->set_card_id(card ? card->getId() : -1);
        cmd->set_attribute(AttrTapped);
        cmd->set_attr_value(tapped ? "1" : "0");
        return send(player, command);
    }

    Response::ResponseCode activateCmd(Server_Player *player, Server_Card *card, int index = 0)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_ActivateAbility::ext);
        cmd->set_card_id(card->getId());
        cmd->set_ability_index(index);
        return send(player, command);
    }

    Response::ResponseCode undoCmd(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
        return send(player, command);
    }

    /// A client's Command_MoveCard of @p cards in one command, from @p from to the same player's @p to.
    Response::ResponseCode
    moveCmd(Server_Player *player, const QList<Server_Card *> &cards, const char *from, const char *to)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(from);
        for (const Server_Card *card : cards) {
            cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        }
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(to);
        cmd->set_x(0);
        cmd->set_y(0);
        return send(player, command);
    }

    Response::ResponseCode resolveCmd(Server_Player *player, Server_Card *card)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_ResolveCard::ext);
        cmd->set_card_id(card->getId());
        return send(player, command);
    }

    Response::ResponseCode nextTurnCmd(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_NextTurn::ext);
        return send(player, command);
    }

    Response::ResponseCode lifeCmd(Server_Player *player, int delta)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_IncCounter::ext);
        cmd->set_counter_id(0);
        cmd->set_delta(delta);
        return send(player, command);
    }

    /// `sender` (default `from`) is the player who draws the arrow; `from` owns the stack the source sits on.
    /// A null @p target is a player target; @p zoneName is where the target card sits.
    Response::ResponseCode arrowCmd(Server_Player *from,
                                    Server_Card *source,
                                    Server_Player *to,
                                    Server_Card *target,
                                    const char *zoneName = ZoneNames::TABLE,
                                    Server_Player *sender = nullptr)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_CreateArrow::ext);
        cmd->set_start_player_id(from->getPlayerId());
        cmd->set_start_zone(ZoneNames::STACK);
        cmd->set_start_card_id(source->getId());
        cmd->set_target_player_id(to->getPlayerId());
        if (target) {
            cmd->set_target_zone(zoneName);
            cmd->set_target_card_id(target->getId());
        }
        return send(sender ? sender : from, command);
    }

    Response::ResponseCode deleteArrows(Server_Player *player)
    {
        Response::ResponseCode last = Response::RespOk;
        for (Server_Arrow *arrow : player->getArrows().values()) {
            GameCommand command;
            command.MutableExtension(Command_DeleteArrow::ext)->set_arrow_id(arrow->getId());
            last = send(player, command);
        }
        return last;
    }

    int life(Server_Player *player)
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

    /// A fresh bolt of @p player's on the stack.
    Server_Card *bolt(Server_Player *player)
    {
        return place(player, "Test Bolt", ZoneNames::STACK);
    }
};

TEST_F(CrimeTest, TwoOpposingTargetsCommitOneCrime)
{
    startGame();
    place(players[0], "Test Watch", ZoneNames::TABLE);
    Server_Card *bear = place(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = bolt(players[0]);
    ASSERT_EQ(arrowCmd(players[0], spell, players[1], bear), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    EXPECT_EQ(offers(players[0])[0]->getOfferedEventPlayer(), players[0]->getPlayerId()) << "the committer is named";
    ASSERT_EQ(arrowCmd(players[0], spell, players[2], nullptr), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 1) << "a second opposing target of the same spell is no second crime";
}

TEST_F(CrimeTest, OwnThingsAndExileAreNoCrime)
{
    startGame();
    place(players[0], "Test Watch", ZoneNames::TABLE);
    Server_Card *mine = place(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *inGrave = place(players[0], "Test Bear", ZoneNames::GRAVE);
    Server_Card *theirExiled = place(players[1], "Test Bear", ZoneNames::EXILE);
    Server_Card *spell = bolt(players[0]);
    ASSERT_EQ(arrowCmd(players[0], spell, players[0], mine), Response::RespOk);
    ASSERT_EQ(arrowCmd(players[0], spell, players[0], inGrave, ZoneNames::GRAVE), Response::RespOk);
    ASSERT_EQ(arrowCmd(players[0], spell, players[0], nullptr), Response::RespOk);
    ASSERT_EQ(arrowCmd(players[0], spell, players[1], theirExiled, ZoneNames::EXILE), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty());
}

TEST_F(CrimeTest, ACardInAnOpponentsGraveyardIsACrime)
{
    startGame();
    place(players[0], "Test Watch", ZoneNames::TABLE);
    Server_Card *dead = place(players[2], "Test Bear", ZoneNames::GRAVE);
    ASSERT_EQ(arrowCmd(players[0], bolt(players[0]), players[2], dead, ZoneNames::GRAVE), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 1);
}

TEST_F(CrimeTest, AnOpposingPlayerIsACrime)
{
    startGame();
    place(players[0], "Test Watch", ZoneNames::TABLE);
    ASSERT_EQ(arrowCmd(players[0], bolt(players[0]), players[3], nullptr), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 1) << "four players: any other player is an opponent";
}

TEST_F(CrimeTest, AnOpponentsSpellOnTheStackIsACrime)
{
    startGame();
    place(players[0], "Test Watch", ZoneNames::TABLE);
    Server_Card *theirs = bolt(players[1]);
    ASSERT_EQ(arrowCmd(players[0], bolt(players[0]), players[1], theirs, ZoneNames::STACK), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 1);
}

TEST_F(CrimeTest, AnArrowAnotherPlayerDrawsFromMySpellIsNoCrime)
{
    startGame();
    place(players[0], "Test Watch", ZoneNames::TABLE);
    Server_Card *bear = place(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_EQ(arrowCmd(players[0], bolt(players[0]), players[1], bear, ZoneNames::TABLE, players[2]),
              Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty());
}

TEST_F(CrimeTest, AnArrowFromAPermanentIsJustAPointer)
{
    startGame();
    place(players[0], "Test Watch", ZoneNames::TABLE);
    Server_Card *mine = place(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *theirs = place(players[1], "Test Bear", ZoneNames::TABLE);
    GameCommand command;
    auto *cmd = command.MutableExtension(Command_CreateArrow::ext);
    cmd->set_start_player_id(players[0]->getPlayerId());
    cmd->set_start_zone(ZoneNames::TABLE);
    cmd->set_start_card_id(mine->getId());
    cmd->set_target_player_id(players[1]->getPlayerId());
    cmd->set_target_zone(ZoneNames::TABLE);
    cmd->set_target_card_id(theirs->getId());
    ASSERT_EQ(send(players[0], command), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty());
}

TEST_F(CrimeTest, RemovingAndRedrawingAnArrowIsNoSecondCrime)
{
    startGame();
    place(players[0], "Test Watch", ZoneNames::TABLE);
    Server_Card *bear = place(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = bolt(players[0]);
    ASSERT_EQ(arrowCmd(players[0], spell, players[1], bear), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(deleteArrows(players[0]), Response::RespOk);
    ASSERT_TRUE(players[0]->getArrows().isEmpty());
    ASSERT_EQ(arrowCmd(players[0], spell, players[1], bear), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(arrowCmd(players[0], spell, players[2], nullptr), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 1);
    EXPECT_EQ(arrowCmd(players[0], bolt(players[0]), players[1], bear), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 2) << "another spell is another crime";
}

TEST_F(CrimeTest, ActivationLimitOneHoldsAcrossTwoSpells)
{
    startGame();
    place(players[0], "Test Limit", ZoneNames::TABLE);
    ASSERT_EQ(arrowCmd(players[0], bolt(players[0]), players[1], nullptr), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(arrowCmd(players[0], bolt(players[0]), players[1], nullptr), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 1) << "ActivationLimit$ 1 is spent";
}

TEST_F(CrimeTest, ValidPlayerOpponentWatchesOtherPlayersCrimes)
{
    startGame();
    place(players[0], "Test Foe", ZoneNames::TABLE);
    place(players[1], "Test Foe", ZoneNames::TABLE);
    place(players[2], "Test Watch", ZoneNames::TABLE);
    ASSERT_EQ(arrowCmd(players[0], bolt(players[0]), players[3], nullptr), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "my own crime is not an opponent's";
    EXPECT_EQ(offers(players[1]).size(), 1);
    EXPECT_TRUE(offers(players[2]).isEmpty()) << "ValidPlayer$ You watches only its controller";
}

TEST_F(CrimeTest, PlayerTurnTrueIsOnlyOnMyTurn)
{
    startGame();
    place(players[0], "Test Turn", ZoneNames::TABLE);
    place(players[1], "Test Turn", ZoneNames::TABLE);
    ASSERT_EQ(arrowCmd(players[0], bolt(players[0]), players[2], nullptr), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(arrowCmd(players[1], bolt(players[1]), players[2], nullptr), Response::RespOk);
    EXPECT_TRUE(offers(players[1]).isEmpty()) << "player 0's turn";
}

TEST_F(CrimeTest, AnUnsupportedFormStaysManual)
{
    startGame();
    place(players[0], "Test Odd", ZoneNames::TABLE);
    ASSERT_EQ(arrowCmd(players[0], bolt(players[0]), players[1], nullptr), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty());
}

TEST_F(CrimeTest, AutomationOffNotesNothing)
{
    startGame(false);
    place(players[0], "Test Watch", ZoneNames::TABLE);
    ASSERT_EQ(arrowCmd(players[0], bolt(players[0]), players[1], nullptr), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty());
}

TEST_F(CrimeTest, ResolvingTheOfferRunsItAndUndoRestoresIt)
{
    startGame();
    place(players[0], "Test Watch", ZoneNames::TABLE);
    ASSERT_EQ(arrowCmd(players[0], bolt(players[0]), players[1], nullptr), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    const int before = life(players[0]);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    EXPECT_EQ(life(players[0]), before + 1);
    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    EXPECT_EQ(life(players[0]), before) << "one undo reverts the whole resolve";
}

} // namespace
