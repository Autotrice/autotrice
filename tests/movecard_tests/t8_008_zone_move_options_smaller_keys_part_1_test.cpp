/** @file t8_008_zone_move_options_smaller_keys_part_1_test.cpp
 *  @brief ZONE-MOVE-OPTIONS: `ExileFaceDown$ True` is a shared ZoneMoveSpec option (ChangeZoneAll here), and the
 *         ChangeZoneAll resolver exiles the moved cards face down from every origin it reads. Made-up cards.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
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
    {"exiledown", "Name:Test Exile Down\nManaCost:1 B\nTypes:Sorcery\nA:SP$ ChangeZoneAll | ChangeType$ Card.YouOwn | "
                  "Origin$ Hand | Destination$ Exile | ExileFaceDown$ True\n"},
    {"exileup", "Name:Test Exile Up\nManaCost:1 B\nTypes:Sorcery\nA:SP$ ChangeZoneAll | ChangeType$ Card.YouOwn | "
                "Origin$ Hand | Destination$ Exile\n"},
    {"gravedown", "Name:Test Grave Down\nManaCost:1 B\nTypes:Sorcery\nA:SP$ ChangeZoneAll | ChangeType$ Card.YouOwn | "
                  "Origin$ Graveyard | Destination$ Exile | ExileFaceDown$ True\n"},
    {"fielddown", "Name:Test Field Down\nManaCost:1 W\nTypes:Sorcery\nA:SP$ ChangeZoneAll | ValidTgts$ Player | "
                  "ChangeType$ Creature | Origin$ Battlefield | Destination$ Exile | ExileFaceDown$ True\n"},
    {"libdown", "Name:Test Library Down\nManaCost:1 U\nTypes:Sorcery\nA:SP$ ChangeZoneAll | ValidTgts$ Player | "
                "ChangeType$ Card | Origin$ Library | Destination$ Exile | ExileFaceDown$ True\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Exile Down", "Test Exile Up", "Test Grave Down", "Test Field Down",
                             "Test Library Down"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ZoneMoveOptionsTest : public ::testing::Test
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
                const QList<Server_Card *> before = to->getCards();
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
                for (Server_Card *moved : to->getCards()) {
                    if (!before.contains(moved)) {
                        return moved;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static int count(Server_Player *player, const char *zone)
    {
        return player->getZones().value(zone)->getCards().size();
    }

    static int countFaceDown(Server_Player *player, const char *zone)
    {
        int n = 0;
        for (const Server_Card *card : player->getZones().value(zone)->getCards()) {
            n += card->getFaceDown() ? 1 : 0;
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

    /// Points the stack card at @p target.
    static void target(Server_Player *caster, Server_Card *spell, Server_Player *target)
    {
        Command_CreateArrow arrow;
        arrow.set_start_player_id(caster->getPlayerId());
        arrow.set_start_zone(ZoneNames::STACK);
        arrow.set_start_card_id(spell->getId());
        arrow.set_target_player_id(target->getPlayerId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(caster->cmdCreateArrow(arrow, rc, ges), Response::RespOk);
    }
};

// The shared ZoneMoveSpec reads `ExileFaceDown$ True` for ChangeZoneAll too; a value other than True, or a move that
// does not end in exile, stays manual.
TEST_F(ZoneMoveOptionsTest, ExileFaceDownIsSharedWithChangeZoneAll)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    const QString hand = "SP$ ChangeZoneAll | ChangeType$ Card | Origin$ Hand | ";
    for (const QString &ok : {hand + "Destination$ Exile | ExileFaceDown$ True",
                              QString("SP$ ChangeZoneAll | ChangeType$ Card | Origin$ Graveyard | Destination$ "
                                      "Exile | ExileFaceDown$ True")}) {
        EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(ok)), QStringList{}) << ok.toStdString();
    }
    for (const QString &manual : {hand + "Destination$ Exile | ExileFaceDown$ False",
                                  hand + "Destination$ Hand | ExileFaceDown$ True",
                                  hand + "Destination$ Graveyard | ExileFaceDown$ True"}) {
        EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse(manual)).isEmpty()) << manual.toStdString();
    }
}

TEST_F(ZoneMoveOptionsTest, HandCardsAreExiledFaceDownAndUndoBringsThemBackFaceUp)
{
    startGame();
    put(players[0], "Test Bear", ZoneNames::HAND);
    put(players[0], "Test Bear", ZoneNames::HAND);
    Server_Card *spell = put(players[0], "Test Exile Down", ZoneNames::STACK);
    const int hand = count(players[0], ZoneNames::HAND);
    const int exile = count(players[0], ZoneNames::EXILE);
    ASSERT_GT(hand, 0);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::HAND), 0);
    ASSERT_EQ(count(players[0], ZoneNames::EXILE), exile + hand);
    EXPECT_EQ(countFaceDown(players[0], ZoneNames::EXILE), exile + hand);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::HAND), hand);
    EXPECT_EQ(count(players[0], ZoneNames::EXILE), exile);
    EXPECT_EQ(countFaceDown(players[0], ZoneNames::HAND), 0) << "undo turns the cards back up";
}

TEST_F(ZoneMoveOptionsTest, WithoutExileFaceDownTheExiledCardsStayFaceUp)
{
    startGame();
    put(players[0], "Test Bear", ZoneNames::HAND);
    Server_Card *spell = put(players[0], "Test Exile Up", ZoneNames::STACK);
    const int hand = count(players[0], ZoneNames::HAND);
    const int exile = count(players[0], ZoneNames::EXILE);
    ASSERT_TRUE(hand > 0 && exile == 0);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::EXILE), exile + hand);
    EXPECT_EQ(countFaceDown(players[0], ZoneNames::EXILE), 0);
}

TEST_F(ZoneMoveOptionsTest, GraveyardCardsAreExiledFaceDown)
{
    startGame();
    put(players[0], "Test Bear", ZoneNames::GRAVE);
    put(players[0], "Test Bear", ZoneNames::GRAVE);
    Server_Card *spell = put(players[0], "Test Grave Down", ZoneNames::STACK);
    const int grave = count(players[0], ZoneNames::GRAVE);
    const int exile = count(players[0], ZoneNames::EXILE);
    ASSERT_EQ(grave, 2);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE), 1); // the resolved spell itself
    ASSERT_EQ(count(players[0], ZoneNames::EXILE), exile + grave);
    EXPECT_EQ(countFaceDown(players[0], ZoneNames::EXILE), exile + grave);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE), grave);
    EXPECT_EQ(count(players[0], ZoneNames::EXILE), exile);
}

TEST_F(ZoneMoveOptionsTest, BattlefieldCreaturesAreExiledFaceDownAndUndoReturnsThem)
{
    startGame();
    put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Field Down", ZoneNames::STACK);
    target(players[0], spell, players[0]);
    ASSERT_EQ(count(players[0], ZoneNames::TABLE), 1);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE), 0);
    ASSERT_EQ(count(players[0], ZoneNames::EXILE), 1);
    EXPECT_TRUE(players[0]->getZones().value(ZoneNames::EXILE)->getCards().first()->getFaceDown());
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    ASSERT_EQ(count(players[0], ZoneNames::TABLE), 1);
    EXPECT_FALSE(players[0]->getZones().value(ZoneNames::TABLE)->getCards().first()->getFaceDown());
    EXPECT_EQ(count(players[0], ZoneNames::EXILE), 0);
}

TEST_F(ZoneMoveOptionsTest, LibraryCardsAreExiledFaceDown)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Library Down", ZoneNames::STACK);
    target(players[0], spell, players[1]);
    const int library = count(players[1], ZoneNames::DECK);
    const int exile = count(players[1], ZoneNames::EXILE);
    ASSERT_GT(library, 0);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::DECK), 0);
    ASSERT_EQ(count(players[1], ZoneNames::EXILE), exile + library);
    EXPECT_EQ(countFaceDown(players[1], ZoneNames::EXILE), exile + library);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::DECK), library);
    EXPECT_EQ(count(players[1], ZoneNames::EXILE), exile);
}

} // namespace
