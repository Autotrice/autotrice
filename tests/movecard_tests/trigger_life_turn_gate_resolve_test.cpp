/** @file trigger_life_turn_gate_resolve_test.cpp
 *  @brief Phase `LifeTotal$ You | LifeAmount$ <op><n>` gates and SpellCast `ValidActivatingPlayer$ <who>.!Active`
 *         on the server: offers, the intervening-if recheck on resolution, and undo. Made-up cards in Forge syntax.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>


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
    void sendProtocolItem(const GameEventContainer &) override
    {
    }
    void sendProtocolItem(const RoomEvent &) override
    {
    }
};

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
    {"life40", "Name:Test Life Ward\nManaCost:2\nTypes:Artifact\n"
               "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigLife | "
               "LifeTotal$ You | LifeAmount$ GE40\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"life5", "Name:Test Life Hook\nManaCost:2\nTypes:Artifact\n"
              "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigLife | "
              "LifeTotal$ You | LifeAmount$ LE5\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"notactive", "Name:Test Quiet Bell\nManaCost:2\nTypes:Artifact\n"
                  "T:Mode$ SpellCast | ValidCard$ Card | ValidActivatingPlayer$ Player.!Active | "
                  "TriggerZones$ Battlefield | Execute$ TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"oppnotactive", "Name:Test Off Turn Bell\nManaCost:2\nTypes:Artifact\n"
                     "T:Mode$ SpellCast | ValidCard$ Card | ValidActivatingPlayer$ Opponent.!Active | "
                     "TriggerZones$ Battlefield | Execute$ TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"bolt", "Name:Test Bolt\nManaCost:R\nTypes:Instant\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Life Ward", "Test Life Hook", "Test Quiet Bell", "Test Off Turn Bell"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 6; ++i) {
        deck.addCard("Test Bolt", "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Bolt", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class TriggerLifeTurnGateTest : public ::testing::Test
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

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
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

    void startGame()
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
                          .commanderRules = false,
                          .automateCardEffects = true};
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

    /// Moves the first card called @p name from the library or hand to @p to outside any command.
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
                move.set_card_id(index);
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

    Response::ResponseCode cast(Server_Player *player, const QString &name)
    {
        Server_Card *card = place(player, name, ZoneNames::HAND);
        if (!card) {
            return Response::RespNameNotFound;
        }
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(ZoneNames::HAND);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(ZoneNames::STACK);
        cmd->set_x(0);
        cmd->set_y(0);
        GameEventStorage ges;
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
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

    static int life(Server_Player *player)
    {
        return player->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
    }

    static void setLife(Server_Player *player, int value)
    {
        player->getCounters().value(Server_Player::LIFE_COUNTER_ID)->setCount(value);
    }

    Response::ResponseCode resolve(Server_Player *player, Server_Card *card)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        GameEventStorage ges;
        return player->cmdResolveCard(cmd, rc, ges);
    }

    Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    void upkeepOf(int player)
    {
        game->setActivePlayer(player);
        game->setActivePhase(1);
    }
};

TEST_F(TriggerLifeTurnGateTest, LifeGateOffersAtFortyButNotAtThirtyNine)
{
    startGame();
    place(players[0], "Test Life Ward", ZoneNames::TABLE);
    upkeepOf(0);
    EXPECT_EQ(offers(players[0]).size(), 1) << "GE40 holds at 40 life";

    setLife(players[0], 39);
    const int before = static_cast<int>(zone(players[0], ZoneNames::STACK)->getCards().size());
    upkeepOf(0);
    EXPECT_EQ(static_cast<int>(zone(players[0], ZoneNames::STACK)->getCards().size()), before) << "not at 39";
}

TEST_F(TriggerLifeTurnGateTest, LifeGateIsRecheckedOnResolutionAndUndoRestoresLife)
{
    startGame();
    place(players[0], "Test Life Ward", ZoneNames::TABLE);
    upkeepOf(0);
    ASSERT_EQ(offers(players[0]).size(), 1);
    Server_Card *offer = offers(players[0]).last();

    ASSERT_EQ(resolve(players[0], offer), Response::RespOk);
    EXPECT_EQ(life(players[0]), 41);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(life(players[0]), 40);

    // The same offer, with the life dropping below the gate before it resolves: it does nothing.
    upkeepOf(0);
    ASSERT_FALSE(offers(players[0]).isEmpty());
    setLife(players[0], 39);
    ASSERT_EQ(resolve(players[0], offers(players[0]).last()), Response::RespOk);
    EXPECT_EQ(life(players[0]), 39);
}

TEST_F(TriggerLifeTurnGateTest, LowLifeGateOffersOnlyWhenLow)
{
    startGame();
    place(players[0], "Test Life Hook", ZoneNames::TABLE);
    upkeepOf(0);
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "LE5 does not hold at 40";
    setLife(players[0], 5);
    upkeepOf(0);
    EXPECT_EQ(offers(players[0]).size(), 1) << "LE5 holds at 5";
}

TEST_F(TriggerLifeTurnGateTest, NotActiveCasterOnTheWatchersControllersTurn)
{
    startGame();
    place(players[0], "Test Quiet Bell", ZoneNames::TABLE);
    place(players[0], "Test Off Turn Bell", ZoneNames::TABLE);

    ASSERT_EQ(cast(players[0], "Test Bolt"), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "the active player cast it";

    ASSERT_EQ(cast(players[1], "Test Bolt"), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 2) << "an opponent cast on the watcher's controller's turn";
}

TEST_F(TriggerLifeTurnGateTest, NotActiveCasterOnAnotherPlayersTurn)
{
    startGame();
    place(players[0], "Test Quiet Bell", ZoneNames::TABLE);
    place(players[0], "Test Off Turn Bell", ZoneNames::TABLE);
    game->setActivePlayer(1);

    // The controller casts while another player has the turn: Player.!Active holds, Opponent.!Active does not.
    ASSERT_EQ(cast(players[0], "Test Bolt"), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    EXPECT_EQ(offers(players[0]).first()->getName(), "Test Quiet Bell");

    // The turn player casting on their own turn is the active player: nothing more.
    ASSERT_EQ(cast(players[1], "Test Bolt"), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 1);

    // A third player casting on that other player's turn is not the turn player either: both watchers offer.
    ASSERT_EQ(cast(players[2], "Test Bolt"), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 3);
}

TEST_F(TriggerLifeTurnGateTest, OpponentCastingOnAnotherOpponentsTurnOffersBothWatchers)
{
    startGame();
    place(players[2], "Test Quiet Bell", ZoneNames::TABLE);
    place(players[2], "Test Off Turn Bell", ZoneNames::TABLE);
    game->setActivePlayer(1);

    // Player A casts on player B's turn: neither is the watcher's controller C.
    ASSERT_EQ(cast(players[0], "Test Bolt"), Response::RespOk);
    EXPECT_EQ(offers(players[2]).size(), 2);

    // B casting on B's turn is the active player: no more offers.
    ASSERT_EQ(cast(players[1], "Test Bolt"), Response::RespOk);
    EXPECT_EQ(offers(players[2]).size(), 2);
}

} // namespace
