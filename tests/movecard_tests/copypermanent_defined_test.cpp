/** @file copypermanent_defined_test.cpp
 *  @brief CopyPermanent: Defined Targeted copies the permanents an earlier link targeted.
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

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
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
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
    {"cloner", "Name:Test Cloner\nManaCost:2 U\nTypes:Creature Wizard\nPT:1/1\n"
               "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | "
               "Execute$ TrigTap | TriggerDescription$ Tap and copy it.\n"
               "SVar:TrigTap:DB$ Tap | ValidTgts$ Creature.Other | SubAbility$ DBCopy\n"
               "SVar:DBCopy:DB$ CopyPermanent | Defined$ Targeted\n"},
    {"cloner2", "Name:Test Cloner Two\nManaCost:2 U\nTypes:Creature Wizard\nPT:1/1\n"
                "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | "
                "Execute$ TrigTap | TriggerDescription$ Tap two and copy them.\n"
                "SVar:TrigTap:DB$ Tap | ValidTgts$ Creature.Other | TargetMin$ 0 | TargetMax$ 2 | SubAbility$ DBCopy\n"
                "SVar:DBCopy:DB$ CopyPermanent | Defined$ Targeted\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 15; ++i) {
        deck.addCard("Test Bear", "main");
        deck.addCard("Test Cloner", "main");
        deck.addCard("Test Cloner Two", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class CopypermanentDefinedTest : public ::testing::Test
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

    Server_Card *put(Server_Player *player, const QString &name, const char *to = ZoneNames::TABLE)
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
                    game->offerTriggers(ges);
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

    static QString noticeText(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                return QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        return {};
    }
};

static int tokensOf(Server_Player *player, const QString &copied)
{
    int n = 0;
    for (const Server_Card *card : player->getZones().value(ZoneNames::TABLE)->getCards()) {
        n += card->getCopyOf() == copied ? 1 : 0;
    }
    return n;
}

TEST_F(CopypermanentDefinedTest, CopiesTheCardAnEarlierLinkTargetedAndUndoRemovesIt)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear");
    ASSERT_NE(bear, nullptr);
    put(players[0], "Test Cloner");
    const auto stack = zone(players[0], ZoneNames::STACK)->getCards();
    ASSERT_FALSE(stack.isEmpty());
    Server_Card *trigger = stack.last();
    Command_CreateArrow arrow;
    arrow.set_start_player_id(players[0]->getPlayerId());
    arrow.set_start_zone(ZoneNames::STACK);
    arrow.set_start_card_id(trigger->getId());
    arrow.set_target_player_id(players[1]->getPlayerId());
    arrow.set_target_zone(ZoneNames::TABLE);
    arrow.set_target_card_id(bear->getId());
    ResponseContainer rc(0);
    GameEventStorage arrowGes;
    ASSERT_EQ(players[0]->cmdCreateArrow(arrow, rc, arrowGes), Response::RespOk);

    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], trigger, ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_EQ(tokensOf(players[0], "Test Bear"), 1);
    EXPECT_EQ(tokensOf(players[1], "Test Bear"), 0);
    EXPECT_TRUE(bear->getTapped());

    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(tokensOf(players[0], "Test Bear"), 0);
    EXPECT_FALSE(bear->getTapped());
}


// Arrows the trigger on top of @p player's stack to each of @p cards.
static void aim(Server_Player *player, Server_Card *trigger, const QList<Server_Card *> &cards,
                const QList<Server_Player *> &owners)
{
    for (int i = 0; i < cards.size(); ++i) {
        Command_CreateArrow arrow;
        arrow.set_start_player_id(player->getPlayerId());
        arrow.set_start_zone(ZoneNames::STACK);
        arrow.set_start_card_id(trigger->getId());
        arrow.set_target_player_id(owners[i]->getPlayerId());
        arrow.set_target_zone(ZoneNames::TABLE);
        arrow.set_target_card_id(cards[i]->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(player->cmdCreateArrow(arrow, rc, ges), Response::RespOk);
    }
}

TEST_F(CopypermanentDefinedTest, CopiesEveryCardAnEarlierLinkTargetedAndUndoRemovesAll)
{
    startGame();
    Server_Card *bearA = put(players[1], "Test Bear");
    Server_Card *bearB = put(players[2], "Test Bear");
    ASSERT_NE(bearA, nullptr);
    ASSERT_NE(bearB, nullptr);
    put(players[0], "Test Cloner Two");
    const auto stack = zone(players[0], ZoneNames::STACK)->getCards();
    ASSERT_FALSE(stack.isEmpty());
    Server_Card *trigger = stack.last();
    aim(players[0], trigger, {bearA, bearB}, {players[1], players[2]});

    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], trigger, ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_EQ(tokensOf(players[0], "Test Bear"), 2);
    EXPECT_TRUE(bearA->getTapped());
    EXPECT_TRUE(bearB->getTapped());

    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(tokensOf(players[0], "Test Bear"), 0);
    EXPECT_FALSE(bearA->getTapped());
    EXPECT_FALSE(bearB->getTapped());
}

// No earlier target was chosen: the copy has nothing to copy, so nothing is made and nothing else changes.
TEST_F(CopypermanentDefinedTest, RefusesWhenTheEarlierLinkChoseNoTarget)
{
    startGame();
    put(players[1], "Test Bear");
    put(players[0], "Test Cloner Two");
    const auto stack = zone(players[0], ZoneNames::STACK)->getCards();
    ASSERT_FALSE(stack.isEmpty());
    Server_Card *trigger = stack.last();

    GameEventStorage ges;
    resolve(players[0], trigger, ges);
    EXPECT_EQ(tokensOf(players[0], "Test Bear"), 0);
    EXPECT_EQ(tokensOf(players[1], "Test Bear"), 0);
}

// A target that left the battlefield loses its arrow (CR 608.2b): only the remaining target is copied.
TEST_F(CopypermanentDefinedTest, SkipsATargetThatHasLeftTheBattlefield)
{
    startGame();
    Server_Card *bearA = put(players[1], "Test Bear");
    Server_Card *bearB = put(players[2], "Test Bear");
    ASSERT_NE(bearA, nullptr);
    ASSERT_NE(bearB, nullptr);
    put(players[0], "Test Cloner Two");
    const auto stack = zone(players[0], ZoneNames::STACK)->getCards();
    ASSERT_FALSE(stack.isEmpty());
    Server_Card *trigger = stack.last();
    aim(players[0], trigger, {bearA, bearB}, {players[1], players[2]});
    {
        CardToMove move;
        move.set_card_id(bearB->getId());
        GameEventStorage moveGes;
        ASSERT_EQ(players[2]->moveCard(moveGes, zone(players[2], ZoneNames::TABLE), {&move},
                                       zone(players[2], ZoneNames::GRAVE), 0, 0),
                  Response::RespOk);
    }

    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], trigger, ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_EQ(tokensOf(players[0], "Test Bear"), 1);
}

} // namespace
