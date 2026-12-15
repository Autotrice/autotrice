/** @file zone_all_shuffle_test.cpp
 *  @brief ChangeZoneAll into libraries with Shuffle$ True: the support check, who shuffles, the following links and
 *         the refused undo. Scripts are made-up cards.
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
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).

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
    {"renew", "Name:Test Renew\nManaCost:1 G\nTypes:Sorcery\nA:SP$ ChangeZoneAll | ChangeType$ Card.YouOwn | Origin$ "
              "Graveyard | Destination$ Library | Shuffle$ True | SubAbility$ DBDraw\nSVar:DBDraw:DB$ Draw\n"},
    {"tide", "Name:Test Tide\nManaCost:3 U\nTypes:Sorcery\nA:SP$ ChangeZoneAll | ChangeType$ Creature | Origin$ "
             "Battlefield | Destination$ Library | Shuffle$ True\n"},
    {"reset", "Name:Test Reset\nManaCost:2 U\nTypes:Sorcery\nA:SP$ ChangeZoneAll | ValidTgts$ Player | ChangeType$ "
              "Card | Origin$ Graveyard | Destination$ Library | Shuffle$ True\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"ench", "Name:Test Enchantment\nManaCost:1 W\nTypes:Enchantment\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Renew", "Test Tide", "Test Reset", "Test Enchantment"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ZoneAllShuffleTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};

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

    static int count(Server_Player *player, const char *zone)
    {
        return player->getZones().value(zone)->getCards().size();
    }

    static int countNamed(Server_Player *player, const char *zone, const QString &name)
    {
        int n = 0;
        for (const Server_Card *card : player->getZones().value(zone)->getCards()) {
            n += card->getName() == name ? 1 : 0;
        }
        return n;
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
};

TEST_F(ZoneAllShuffleTest, SupportCheck)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    const QString base = "SP$ ChangeZoneAll | ChangeType$ Card.YouOwn | Origin$ Graveyard | Destination$ Library";
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(base + " | Shuffle$ True")), QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(base)), QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(base + " | LibraryPosition$ -1")), QStringList{});
    // Shuffle$ False into a library, a shuffle elsewhere, or a following library-reading link: manual.
    for (const QString &manual :
         {base + " | Shuffle$ False", base + " | Shuffle$ True | SubAbility$ DBMill",
          QString("SP$ ChangeZoneAll | ChangeType$ Card | Origin$ Graveyard | Destination$ Hand | Shuffle$ True")}) {
        EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse(manual)).isEmpty()) << manual.toStdString();
    }
}

TEST_F(ZoneAllShuffleTest, OwnGraveyardGoesIntoTheLibraryThenDrawsAndUndoIsRefused)
{
    startGame();
    put(players[0], "Test Bear", ZoneNames::GRAVE);
    put(players[0], "Test Enchantment", ZoneNames::GRAVE);
    put(players[1], "Test Bear", ZoneNames::GRAVE);
    Server_Card *spell = put(players[0], "Test Renew", ZoneNames::STACK);
    const int deck = count(players[0], ZoneNames::DECK);
    const int hand = count(players[0], ZoneNames::HAND);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::DECK), deck + 2 - 1);
    EXPECT_EQ(count(players[0], ZoneNames::HAND), hand + 1);
    EXPECT_EQ(countNamed(players[0], ZoneNames::GRAVE, "Test Enchantment"), 0);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE), 1);
    EXPECT_EQ(undoResolve(players[0]), Response::RespContextError);
    EXPECT_EQ(count(players[0], ZoneNames::DECK), deck + 1);
}

TEST_F(ZoneAllShuffleTest, CreaturesGoIntoTheirOwnersLibraries)
{
    startGame();
    put(players[1], "Test Bear", ZoneNames::TABLE);
    put(players[2], "Test Bear", ZoneNames::TABLE);
    put(players[2], "Test Enchantment", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Tide", ZoneNames::STACK);
    const int deck1 = count(players[1], ZoneNames::DECK);
    const int deck2 = count(players[2], ZoneNames::DECK);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::DECK), deck1 + 1);
    EXPECT_EQ(count(players[2], ZoneNames::DECK), deck2 + 1);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE), 0);
    EXPECT_EQ(count(players[2], ZoneNames::TABLE), 1);
}

TEST_F(ZoneAllShuffleTest, TargetedPlayersGraveyardOnly)
{
    startGame();
    put(players[0], "Test Bear", ZoneNames::GRAVE);
    put(players[1], "Test Bear", ZoneNames::GRAVE);
    Server_Card *spell = put(players[0], "Test Reset", ZoneNames::STACK);
    const int deck = count(players[1], ZoneNames::DECK);
    Command_CreateArrow arrow;
    arrow.set_start_player_id(players[0]->getPlayerId());
    arrow.set_start_zone(ZoneNames::STACK);
    arrow.set_start_card_id(spell->getId());
    arrow.set_target_player_id(players[1]->getPlayerId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdCreateArrow(arrow, rc, ges), Response::RespOk);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::DECK), deck + 1);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE), 0);
    EXPECT_EQ(countNamed(players[0], ZoneNames::GRAVE, "Test Bear"), 1);
}

} // namespace
