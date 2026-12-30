/** @file rebound_test.cpp
 *  @brief Rebound keyword: Rebound keyword
 *         Uses made-up scripts only.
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

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).

namespace
{

class QuietRng : public RNG_Abstract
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
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"rebound",
     "Name:Test Rebound\nManaCost:1 U\nTypes:Sorcery\nK:Rebound\nA:SP$ GainLife | LifeAmount$ 2 | Defined$ You\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 30; ++i) {
        deck.addCard(i < 15 ? "Test Bear" : "Test Rebound", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ReboundTest : public ::testing::Test
{
protected:
    QuietRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};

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

    void startGame(bool commander = false, bool automate = true)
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
        ResponseContainer rc(0);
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
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    static Server_Card *put(Server_Player *player, const QString &name, const char *to = ZoneNames::TABLE)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() == name) {
                    const QList<Server_Card *> before = zone(player, to)->getCards();
                    CardToMove move;
                    move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0),
                              Response::RespOk);
                    for (Server_Card *moved : zone(player, to)->getCards()) {
                        if (!before.contains(moved)) {
                            return moved;
                        }
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        ResponseContainer rc(0);
        GameEventStorage ges;
        passAsJudge(command, ges);
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    /// Passes the turn round the table to player 0's next upkeep.
    void toNextUpkeepOfPlayerZero()
    {
        for (int i = 0; i < 3; ++i) {
            GameCommand next;
            next.MutableExtension(Command_NextTurn::ext);
            ASSERT_EQ(send(players[game->getActivePlayer()], next), Response::RespOk);
        }
        ASSERT_EQ(game->getActivePlayer(), players[0]->getPlayerId());
        GameCommand phase;
        phase.MutableExtension(Command_SetActivePhase::ext)->set_phase(1);
        ASSERT_EQ(send(players[0], phase), Response::RespOk);
    }

    static Server_Card *offerOf(Server_Player *player, const Server_Card *source)
    {
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger() && card->getOfferedTriggerSource() == source) {
                return card;
            }
        }
        return nullptr;
    }

    static Server_Card *find(Server_Player *player, const char *zoneName, const QString &name)
    {
        for (Server_Card *card : zone(player, zoneName)->getCards()) {
            if (card->getName() == name) {
                return card;
            }
        }
        return nullptr;
    }

    static int reboundOf(const Server_Card *card)
    {
        const int id = card ? card->counterIdForType(QStringLiteral("REBOUND")) : -1;
        return id >= 0 ? card->getCounter(id) : 0;
    }

    void confirm(Server_Player *player, int option)
    {
        const PendingResolve *pending = game->getPendingResolve();
        ASSERT_NE(pending, nullptr);
        Command_PromptResponse response;
        response.set_prompt_id(pending->promptId);
        response.add_option(option);
        GameEventStorage ges;
        ResponseContainer rc(0);
        ASSERT_EQ(player->cmdPromptResponse(response, rc, ges), Response::RespOk);
        ges.sendToGame(game);
    }

    /// Casts a Test Rebound from player 0's hand: hand -> stack. Resolution is left to the caller.
    Server_Card *castFromHand()
    {
        GameCommand main;
        main.MutableExtension(Command_SetActivePhase::ext)->set_phase(3);
        EXPECT_EQ(send(players[0], main), Response::RespOk);
        put(players[0], "Test Rebound", ZoneNames::HAND);
        return put(players[0], "Test Rebound", ZoneNames::STACK);
    }
};

TEST_F(ReboundTest, ASpellCastFromHandIsExiledWithAReboundMarkerAsItResolves)
{
    startGame();
    Server_Card *spell = castFromHand();
    ASSERT_NE(spell, nullptr);
    EXPECT_EQ(spell->getCastFromZone(), QString(ZoneNames::HAND));
    const int life = players[0]->getCounters().value(0)->getCount();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(players[0]->getCounters().value(0)->getCount(), life + 2) << "the spell's own effect happened";
    EXPECT_EQ(find(players[0], ZoneNames::GRAVE, "Test Rebound"), nullptr);
    Server_Card *exiled = find(players[0], ZoneNames::EXILE, "Test Rebound");
    ASSERT_NE(exiled, nullptr);
    EXPECT_EQ(reboundOf(exiled), 1);
}

TEST_F(ReboundTest, UndoPutsTheSpellBackOnTheStackAndUndoesTheEffect)
{
    startGame();
    Server_Card *spell = castFromHand();
    ASSERT_NE(spell, nullptr);
    const int life = players[0]->getCounters().value(0)->getCount();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(find(players[0], ZoneNames::EXILE, "Test Rebound"), nullptr);
    EXPECT_NE(find(players[0], ZoneNames::STACK, "Test Rebound"), nullptr);
    EXPECT_EQ(players[0]->getCounters().value(0)->getCount(), life);
}

TEST_F(ReboundTest, NextUpkeepOffersAFreeCastAndThatCastGoesToTheGraveyard)
{
    startGame();
    Server_Card *spell = castFromHand();
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    Server_Card *exiled = find(players[0], ZoneNames::EXILE, "Test Rebound");
    ASSERT_NE(exiled, nullptr);
    const int life = players[0]->getCounters().value(0)->getCount();

    toNextUpkeepOfPlayerZero();
    Server_Card *offer = offerOf(players[0], exiled);
    ASSERT_NE(offer, nullptr) << "the upkeep trigger is offered from exile";
    GameEventStorage offerGes;
    ASSERT_EQ(resolve(players[0], offer, offerGes), Response::RespOk);
    confirm(players[0], 0);
    EXPECT_EQ(find(players[0], ZoneNames::EXILE, "Test Rebound"), nullptr);
    Server_Card *recast = find(players[0], ZoneNames::STACK, "Test Rebound");
    ASSERT_NE(recast, nullptr);
    EXPECT_FALSE(recast->isOfferedTrigger());

    GameEventStorage second;
    ASSERT_EQ(resolve(players[0], recast, second), Response::RespOk);
    EXPECT_EQ(players[0]->getCounters().value(0)->getCount(), life + 2);
    EXPECT_EQ(find(players[0], ZoneNames::EXILE, "Test Rebound"), nullptr) << "cast from exile: no second rebound";
    EXPECT_NE(find(players[0], ZoneNames::GRAVE, "Test Rebound"), nullptr);
}

TEST_F(ReboundTest, DecliningLeavesTheCardInExileAndOffersNothingLater)
{
    startGame();
    Server_Card *spell = castFromHand();
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    Server_Card *exiled = find(players[0], ZoneNames::EXILE, "Test Rebound");
    ASSERT_NE(exiled, nullptr);

    toNextUpkeepOfPlayerZero();
    Server_Card *offer = offerOf(players[0], exiled);
    ASSERT_NE(offer, nullptr);
    GameEventStorage offerGes;
    ASSERT_EQ(resolve(players[0], offer, offerGes), Response::RespOk);
    confirm(players[0], 1);
    Server_Card *still = find(players[0], ZoneNames::EXILE, "Test Rebound");
    ASSERT_NE(still, nullptr);
    EXPECT_EQ(reboundOf(still), 0);
    EXPECT_EQ(find(players[0], ZoneNames::STACK, "Test Rebound"), nullptr);

    toNextUpkeepOfPlayerZero();
    EXPECT_EQ(offerOf(players[0], still), nullptr) << "rebound is once: only the next upkeep";
}

TEST_F(ReboundTest, ASpellNotCastFromHandGoesToTheGraveyard)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Rebound", ZoneNames::STACK); // from the library, not hand
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(find(players[0], ZoneNames::EXILE, "Test Rebound"), nullptr);
    EXPECT_NE(find(players[0], ZoneNames::GRAVE, "Test Rebound"), nullptr);
}

TEST_F(ReboundTest, AutomationOffMovesNothingByRule)
{
    startGame(false, false);
    Server_Card *spell = castFromHand();
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    (void)resolve(players[0], spell, ges);
    EXPECT_EQ(find(players[0], ZoneNames::EXILE, "Test Rebound"), nullptr) << "no rebound exile without automation";
}

} // namespace
