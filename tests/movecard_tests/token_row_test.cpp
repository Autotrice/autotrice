/** @file token_row_test.cpp
 *  @brief TOKEN-PLACEMENT: permanents the rules engine puts onto the battlefield sit in the row a player would
 *         use (creatures 0, noncreature nonland 1, lands 2): tokens, copies, library/hand moves and resolving spells.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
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
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/rules/script_support.h>
#include <QFile>
#include <QProcessEnvironment>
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
    {"clue", "Name:Test Clue Maker\nManaCost:2 U\nTypes:Sorcery\nA:SP$ Token | TokenScript$ c_a_clue_draw | TokenAmount$ 1\n"},
    {"saps", "Name:Test Saprolings\nManaCost:2 G\nTypes:Sorcery\nA:SP$ Token | TokenScript$ g_1_1_saproling | TokenAmount$ 2\n"},
    {"dup", "Name:Test Duplicate\nManaCost:1 U\nTypes:Instant\nA:SP$ CopyPermanent | ValidTgts$ Creature | NumCopies$ 1\n"},
    {"dupart", "Name:Test Duplicate Artifact\nManaCost:1 U\nTypes:Instant\nA:SP$ CopyPermanent | ValidTgts$ Artifact | NumCopies$ 1\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"rock", "Name:Test Rock\nManaCost:1\nTypes:Artifact\n"},
    {"forest", "Name:Test Forest\nTypes:Land\n"},
    {"aura", "Name:Test Charm\nManaCost:1 W\nTypes:Enchantment\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Clue Maker", "Test Saprolings", "Test Duplicate", "Test Duplicate Artifact",
                             "Test Rock", "Test Forest", "Test Charm"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class TokenRowTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};

    void SetUp() override
    {
        rng = &testRng;
        server.library.addTokenScript("c_a_clue_draw",
                                      "Name:Clue Token\nManaCost:no cost\nTypes:Artifact Clue\n"
                                      "Oracle:{2}, Sacrifice this artifact: Draw a card.\n");
        server.library.addTokenScript("g_1_1_saproling",
                                      "Name:Saproling Token\nManaCost:no cost\nTypes:Creature Saproling\nPT:1/1\n");
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
        }
        for (int i = 0; i < 2; ++i) {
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
                          .maxPlayers = 2,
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
        ResponseContainer rc(0);
        for (auto *ui : uis) {
            game->addPlayer(ui, rc, GameRoleInfo{}, false);
        }
        const auto all = game->getPlayers();
        for (int i = 0; i < 2; ++i) {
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

    /// Moves the first card called @p name from the library to @p zone.
    static Server_Card *put(Server_Player *player, const QString &name, const char *zone)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *to = player->getZones().value(zone);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
                return to->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    static int tokenCount(Server_Player *player, const char *script = "c_a_clue_draw")
    {
        int n = 0;
        for (const Server_Card *card : player->getZones().value(ZoneNames::TABLE)->getCards()) {
            n += card->getTokenScript() == QLatin1String(script) ? 1 : 0;
        }
        return n;
    }

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(player->getPlayerId());
        cmd.set_start_zone(spell->getZone()->getName().toStdString());
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    static Server_Card *only(Server_Player *player)
    {
        const QList<Server_Card *> cards = player->getZones().value(ZoneNames::TABLE)->getCards();
        return cards.isEmpty() ? nullptr : cards.last();
    }
};

} // namespace

TEST_F(TokenRowTest, SaprolingTokensGoInTheCreatureRow)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Saprolings", ZoneNames::STACK);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    Server_CardZone *table = players[0]->getZones().value(ZoneNames::TABLE);
    ASSERT_EQ(table->getCards().size(), 2);
    for (const Server_Card *token : table->getCards()) {
        EXPECT_EQ(token->getY(), 0);
    }
}

TEST_F(TokenRowTest, ClueTokenGoesInTheNoncreatureRow)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Clue Maker", ZoneNames::STACK);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    ASSERT_NE(only(players[0]), nullptr);
    EXPECT_EQ(only(players[0])->getY(), 1);
}

TEST_F(TokenRowTest, AutomatedMovesOntoTheBattlefieldPickTheRowByType)
{
    startGame();
    Server_CardZone *deck = players[0]->getZones().value(ZoneNames::DECK);
    Server_CardZone *table = players[0]->getZones().value(ZoneNames::TABLE);
    const QPair<const char *, int> cases[] = {{"Test Forest", 2}, {"Test Rock", 1}, {"Test Bear", 0}, {"Test Charm", 1}};
    for (const auto &[name, row] : cases) {
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == QLatin1String(name)) {
                CardToMove move;
                move.set_card_id(i);
                GameEventStorage ges;
                ASSERT_EQ(players[0]->moveCard(ges, deck, {&move}, table, 0, kAutoTableRow), Response::RespOk);
                EXPECT_EQ(table->getCards().last()->getY(), row) << name;
                break;
            }
        }
    }
}

TEST_F(TokenRowTest, ResolvingPermanentSpellsLandInTheirRow)
{
    startGame();
    for (const auto &[name, row] : {QPair<const char *, int>{"Test Bear", 0}, {"Test Rock", 1}, {"Test Charm", 1}}) {
        Server_Card *spell = put(players[0], name, ZoneNames::STACK);
        ASSERT_EQ(resolve(players[0], spell), Response::RespOk) << name;
        EXPECT_EQ(only(players[0])->getY(), row) << name;
    }
}

TEST_F(TokenRowTest, ManualMovesKeepTheRowTheClientAsked)
{
    startGame();
    Server_Card *forest = put(players[0], "Test Forest", ZoneNames::TABLE); // put() asks for y 0
    EXPECT_EQ(forest->getY(), 0);
}

TEST_F(TokenRowTest, CopyOfACreatureGoesInTheCreatureRowAndOfAnArtifactInTheNoncreatureRow)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[1], "Test Duplicate", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[1], spell, bear), Response::RespOk);
    ASSERT_EQ(resolve(players[1], spell), Response::RespOk);
    ASSERT_NE(only(players[1]), nullptr);
    EXPECT_EQ(only(players[1])->getCopyOf(), QString("Test Bear"));
    EXPECT_EQ(only(players[1])->getY(), 0);

    Server_Card *rock = put(players[0], "Test Rock", ZoneNames::TABLE);
    Server_Card *spell2 = put(players[1], "Test Duplicate Artifact", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[1], spell2, rock), Response::RespOk);
    ASSERT_EQ(resolve(players[1], spell2), Response::RespOk);
    EXPECT_EQ(only(players[1])->getCopyOf(), QString("Test Rock"));
    EXPECT_EQ(only(players[1])->getY(), 1);
}
