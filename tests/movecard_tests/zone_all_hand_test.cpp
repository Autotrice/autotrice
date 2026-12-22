/** @file zone_all_hand_test.cpp
 *  @brief ChangeZoneAll from the hand (Origin$ Hand, and Hand,Graveyard with UseAllOriginZones). Made-up cards.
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
    {"dump", "Name:Test Dump\nManaCost:1 B\nTypes:Sorcery\nA:SP$ ChangeZoneAll | ChangeType$ Card.YouOwn | Origin$ "
             "Hand | Destination$ Graveyard\n"},
    {"twist", "Name:Test Twist\nManaCost:2 U\nTypes:Sorcery\nA:SP$ ChangeZoneAll | ChangeType$ Card | Origin$ "
              "Hand,Graveyard | Destination$ Library | Shuffle$ True | UseAllOriginZones$ True | SubAbility$ DBDraw\n"
              "SVar:DBDraw:DB$ Draw\n"},
    {"recall", "Name:Test Recall\nManaCost:1 U\nTypes:Instant\n"
               "A:SP$ ChangeZoneAll | ValidTgts$ Player | ChangeType$ Creature | UseAllOriginZones$ True | "
               "Origin$ Battlefield | Destination$ Hand\n"},
    {"falseorigin", "Name:Test False Origin\nManaCost:1 U\nTypes:Sorcery\n"
                    "A:SP$ ChangeZoneAll | ChangeType$ Creature.YouOwn | UseAllOriginZones$ False | "
                    "Origin$ Battlefield | Destination$ Hand\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Dump", "Test Twist"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (const char *name : {"Test Recall", "Test False Origin"}) {
        deck.addCard(name, "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ZoneAllHandTest : public ::testing::Test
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

TEST_F(ZoneAllHandTest, SupportCheck)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    const QString hand = "SP$ ChangeZoneAll | ChangeType$ Card | Origin$ Hand | ";
    for (const QString &ok : {hand + "Destination$ Graveyard", hand + "Destination$ Exile",
                              hand + "Destination$ Exile | ExileFaceDown$ True",
                              hand + "Destination$ Library", hand + "Destination$ Library | Shuffle$ True",
                              hand + "Destination$ Library | Shuffle$ True | UseAllOriginZones$ True",
                              QString("SP$ ChangeZoneAll | ChangeType$ Card | Origin$ Hand,Graveyard | "
                                      "Destination$ Library | Shuffle$ True | UseAllOriginZones$ True")}) {
        EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(ok)), QStringList{}) << ok.toStdString();
    }
    for (const QString &manual :
         {hand + "Destination$ Hand",
          hand + "Destination$ Exile | ExileFaceDown$ False",
          hand + "Destination$ Hand | ExileFaceDown$ True",
          QString(
              "SP$ ChangeZoneAll | ChangeType$ Card | Origin$ Hand,Graveyard | Destination$ Library | Shuffle$ True"),
          QString("SP$ ChangeZoneAll | ChangeType$ Card | Origin$ Hand,Graveyard | Destination$ Exile | "
                  "UseAllOriginZones$ True"),
          QString("SP$ ChangeZoneAll | ChangeType$ Card | Origin$ Hand,Library | Destination$ Graveyard | "
                  "UseAllOriginZones$ True"),
          hand + "Destination$ Graveyard | UseAllOriginZones$ False"}) {
        EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse(manual)).isEmpty()) << manual.toStdString();
    }
}

TEST_F(ZoneAllHandTest, OwnHandGoesToTheGraveyardAndUndoPutsItBack)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Dump", ZoneNames::STACK);
    put(players[0], "Test Bear", ZoneNames::HAND);
    const int hand = count(players[0], ZoneNames::HAND);
    const int grave = count(players[0], ZoneNames::GRAVE);
    const int otherHand = count(players[1], ZoneNames::HAND);
    ASSERT_GT(hand, 0);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::HAND), 0);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE), grave + hand + 1); // the spell too
    EXPECT_EQ(count(players[1], ZoneNames::HAND), otherHand);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::HAND), hand);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE), grave);
}

TEST_F(ZoneAllHandTest, EveryHandAndGraveyardIsShuffledIntoTheirLibrariesThenDraws)
{
    startGame();
    put(players[0], "Test Bear", ZoneNames::GRAVE);
    put(players[1], "Test Bear", ZoneNames::GRAVE);
    put(players[1], "Test Bear", ZoneNames::HAND);
    put(players[2], "Test Bear", ZoneNames::HAND);
    Server_Card *spell = put(players[0], "Test Twist", ZoneNames::STACK);
    int total[3];
    for (int i = 0; i < 3; ++i) {
        total[i] = count(players[i], ZoneNames::DECK) + count(players[i], ZoneNames::HAND) +
                   count(players[i], ZoneNames::GRAVE);
    }
    QList<int> orderBefore[3];
    int handBefore[3];
    int graveBefore[3];
    for (int i = 0; i < 3; ++i) {
        handBefore[i] = count(players[i], ZoneNames::HAND);
        graveBefore[i] = count(players[i], ZoneNames::GRAVE);
        for (const Server_Card *card : players[i]->getZones().value(ZoneNames::DECK)->getCards()) {
            orderBefore[i].append(card->getId());
        }
    }
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE), 1); // the resolved spell itself
    EXPECT_EQ(count(players[0], ZoneNames::HAND), 1);  // then it draws one
    for (int i = 1; i < 3; ++i) {
        EXPECT_EQ(count(players[i], ZoneNames::HAND), 0) << i;
        EXPECT_EQ(count(players[i], ZoneNames::GRAVE), 0) << i;
        EXPECT_EQ(count(players[i], ZoneNames::DECK), total[i]) << i;
    }
    EXPECT_EQ(count(players[0], ZoneNames::DECK), total[0] - 1); // everything went in, one card was drawn
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);        // the shuffles and the draw are taken back
    for (int i = 0; i < 3; ++i) {
        EXPECT_EQ(count(players[i], ZoneNames::HAND), handBefore[i]) << i;
        EXPECT_EQ(count(players[i], ZoneNames::GRAVE), graveBefore[i]) << i;
        QList<int> orderAfter;
        for (const Server_Card *card : players[i]->getZones().value(ZoneNames::DECK)->getCards()) {
            orderAfter.append(card->getId());
        }
        EXPECT_EQ(orderAfter, orderBefore[i]) << i << ": the order the shuffle replaced is back";
    }
}

TEST_F(ZoneAllHandTest, SingleOriginUseAllOriginZonesExecutesAndUndoesAndFalseStaysRefused)
{
    startGame();
    put(players[0], "Test Bear", ZoneNames::TABLE);
    put(players[1], "Test Bear", ZoneNames::TABLE);
    const int p1HandBefore = count(players[1], ZoneNames::HAND);

    Server_Card *spell = put(players[0], "Test Recall", ZoneNames::STACK);
    {
        Command_CreateArrow arrow;
        arrow.set_start_player_id(players[0]->getPlayerId());
        arrow.set_start_zone(ZoneNames::STACK);
        arrow.set_start_card_id(spell->getId());
        arrow.set_target_player_id(players[1]->getPlayerId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdCreateArrow(arrow, rc, ges), Response::RespOk);
    }

    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE), 1); // caster's creature untouched
    EXPECT_EQ(count(players[1], ZoneNames::TABLE), 0); // target player's creature bounced
    EXPECT_EQ(count(players[1], ZoneNames::HAND), p1HandBefore + 1);

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE), 1);
    EXPECT_EQ(count(players[1], ZoneNames::HAND), p1HandBefore);

    // UseAllOriginZones$ False stays refused cleanly without moving anything.
    Server_Card *bad = put(players[0], "Test False Origin", ZoneNames::STACK);
    EXPECT_NE(resolve(players[0], bad), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE), 1);
}

} // namespace
