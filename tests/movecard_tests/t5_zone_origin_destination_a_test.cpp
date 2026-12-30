/** @file t5_zone_origin_destination_a_test.cpp
 *  @brief ChangeZone with `Origin$ Exile`: a targeted exiled card moves to a hand, a graveyard or a library,
 *         with undo. Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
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
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_query_valid_targets.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/response_valid_targets.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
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
    {"rock", "Name:Test Rock\nManaCost:1\nTypes:Artifact\n"},
    {"recall", "Name:Test Recall\nManaCost:1 U\nTypes:Sorcery\n"
               "A:SP$ ChangeZone | Origin$ Exile | Destination$ Hand | ValidTgts$ Card | "
               "TgtPrompt$ Select target card in exile\n"},
    {"purge", "Name:Test Purge\nManaCost:B\nTypes:Sorcery\n"
              "A:SP$ ChangeZone | Origin$ Exile | Destination$ Graveyard | ValidTgts$ Card | TgtZone$ Exile | "
              "TgtPrompt$ Select target card in exile\n"},
    {"tuck", "Name:Test Tuck\nManaCost:U\nTypes:Sorcery\n"
             "A:SP$ ChangeZone | Origin$ Exile | Destination$ Library | LibraryPosition$ -1 | ValidTgts$ Card | "
             "TgtPrompt$ Select target card in exile\n"},
    {"restock", "Name:Test Restock\nManaCost:U\nTypes:Sorcery\n"
                "A:SP$ ChangeZone | Origin$ Exile | Destination$ Library | Shuffle$ True | ValidTgts$ Card | "
                "TgtPrompt$ Select target card in exile\n"},
    {"revive", "Name:Test Revive\nManaCost:1 W\nTypes:Sorcery\n"
               "A:SP$ ChangeZone | Origin$ Exile | Destination$ Battlefield | ValidTgts$ Card | "
               "TgtPrompt$ Select target card in exile\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Recall", "Test Purge", "Test Tuck", "Test Restock", "Test Revive", "Test Rock"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ZoneOriginDestinationTest : public ::testing::Test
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

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    static Response::ResponseCode
    queryTargets(Server_Player *player, const Server_Card *spell, Response_ValidTargets &out)
    {
        Command_QueryValidTargets cmd;
        cmd.set_card_id(spell->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        const auto code = player->cmdQueryValidTargets(cmd, rc, ges);
        if (code == Response::RespOk) {
            if (const auto *re = dynamic_cast<const Response_ValidTargets *>(rc.getResponseExtension())) {
                out = *re;
            }
        }
        return code;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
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

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name);
    }

    int count(int player, const char *zoneName) const
    {
        return zone(players[player], zoneName)->getCards().size();
    }
};

} // namespace

TEST_F(ZoneOriginDestinationTest, SupportCheck)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    for (const char *ok :
         {"SP$ ChangeZone | Origin$ Exile | Destination$ Hand | ValidTgts$ Card",
          "SP$ ChangeZone | Origin$ Exile | Destination$ Graveyard | ValidTgts$ Card",
          "SP$ ChangeZone | Origin$ Exile | Destination$ Library | LibraryPosition$ -1 | ValidTgts$ Card",
          "SP$ ChangeZone | Origin$ Exile | Destination$ Library | Shuffle$ True | ValidTgts$ Card",
          "SP$ ChangeZone | Origin$ Exile | Destination$ Battlefield | ValidTgts$ Card"}) {
        EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(ok)), QStringList{}) << ok;
    }
    for (const char *manual :
         {"SP$ ChangeZone | Origin$ Exile | Destination$ Exile | ValidTgts$ Card",
          "SP$ ChangeZone | Origin$ Exile | Destination$ Hand | ValidTgts$ Card | GainControl$ True"}) {
        EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse(manual)).isEmpty()) << manual;
    }
}

TEST_F(ZoneOriginDestinationTest, TargetQueryListsOnlyExiledCards)
{
    startGame();
    Server_Card *onTable = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *inGrave = put(players[1], "Test Bear", ZoneNames::GRAVE);
    Server_Card *inExile = put(players[1], "Test Bear", ZoneNames::EXILE);
    Server_Card *spell = put(players[0], "Test Recall", ZoneNames::STACK);
    Response_ValidTargets out;
    ASSERT_EQ(queryTargets(players[0], spell, out), Response::RespOk);
    ASSERT_EQ(out.legal_cards_size(), 1);
    EXPECT_EQ(out.legal_cards(0).card_id(), inExile->getId());
    (void)onTable;
    (void)inGrave;
}

TEST_F(ZoneOriginDestinationTest, ExiledCardReturnsToItsOwnersHandAndUndoes)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::EXILE);
    ASSERT_NE(bear, nullptr);
    const int hand = count(1, ZoneNames::HAND);
    Server_Card *spell = put(players[0], "Test Recall", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    EXPECT_EQ(count(1, ZoneNames::EXILE), 0);
    EXPECT_EQ(count(1, ZoneNames::HAND), hand + 1);
    EXPECT_EQ(zone(players[1], ZoneNames::HAND)->getCards().last()->getName(), QStringLiteral("Test Bear"));
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(1, ZoneNames::EXILE), 1);
    EXPECT_EQ(count(1, ZoneNames::HAND), hand);
}

TEST_F(ZoneOriginDestinationTest, ExiledCardGoesToTheGraveyardWithATgtZone)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::EXILE);
    ASSERT_NE(bear, nullptr);
    const int grave = count(1, ZoneNames::GRAVE);
    Server_Card *spell = put(players[0], "Test Purge", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    EXPECT_EQ(count(1, ZoneNames::EXILE), 0);
    EXPECT_EQ(count(1, ZoneNames::GRAVE), grave + 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(1, ZoneNames::EXILE), 1);
    EXPECT_EQ(count(1, ZoneNames::GRAVE), grave);
}

TEST_F(ZoneOriginDestinationTest, ExiledCardGoesToTheBottomOfItsOwnersLibraryAndUndoes)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::EXILE);
    ASSERT_NE(bear, nullptr);
    const int deck = count(1, ZoneNames::DECK);
    Server_Card *spell = put(players[0], "Test Tuck", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    EXPECT_EQ(count(1, ZoneNames::EXILE), 0);
    ASSERT_EQ(count(1, ZoneNames::DECK), deck + 1);
    EXPECT_EQ(zone(players[1], ZoneNames::DECK)->getCards().last()->getName(), QStringLiteral("Test Bear"));
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(1, ZoneNames::EXILE), 1);
    EXPECT_EQ(count(1, ZoneNames::DECK), deck);
}

TEST_F(ZoneOriginDestinationTest, ExiledCardIsShuffledIntoItsOwnersLibrary)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::EXILE);
    ASSERT_NE(bear, nullptr);
    const int deck = count(1, ZoneNames::DECK);
    Server_Card *spell = put(players[0], "Test Restock", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    EXPECT_EQ(count(1, ZoneNames::EXILE), 0);
    EXPECT_EQ(count(1, ZoneNames::DECK), deck + 1);
}

TEST_F(ZoneOriginDestinationTest, ExiledCardReturnsToTheBattlefieldAndUndoes)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::EXILE);
    ASSERT_NE(bear, nullptr);
    const int table = count(1, ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Revive", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    EXPECT_EQ(count(1, ZoneNames::EXILE), 0);
    EXPECT_EQ(count(1, ZoneNames::TABLE), table + 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(1, ZoneNames::EXILE), 1);
    EXPECT_EQ(count(1, ZoneNames::TABLE), table);
}
