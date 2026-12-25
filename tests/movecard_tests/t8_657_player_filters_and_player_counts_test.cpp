/** @file t8_657_player_filters_and_player_counts_test.cpp
 *  @brief T8-657: `EachExistingCounter$` aimed at a permanent-or-player target: a player target gets one more of
 *         each player counter kind it holds, and the resolve undoes as one unit. Made-up scripts only.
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
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_create_counter.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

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
    {"booster", "Name:Test Booster\nManaCost:G\nTypes:Sorcery\n"
                "A:SP$ PutCounter | ValidTgts$ Permanent,Player | CounterType$ ExistingCounter | "
                "EachExistingCounter$ True | CounterNum$ 1\n"},
    {"remover", "Name:Test Remover\nManaCost:B\nTypes:Sorcery\n"
                "A:SP$ RemoveCounter | ValidTgts$ Creature,Opponent | CounterType$ Any | CounterNum$ 2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    deck.addCard("Test Booster", "main");
    deck.addCard("Test Booster", "main");
    deck.addCard("Test Remover", "main");
    deck.addCard("Test Remover", "main");
    return deck.writeToString_Native().toStdString();
}

class T8657PlayerFiltersAndPlayerCountsTest : public ::testing::Test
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

    static void setCounter(Server_Player *controller, Server_Card *card, const char *type, int value)
    {
        Command_SetCardCounter cmd;
        cmd.set_zone(ZoneNames::TABLE);
        cmd.set_card_id(card->getId());
        cmd.set_counter_type(type);
        cmd.set_counter_value(value);
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(controller->cmdSetCardCounter(cmd, rc, ges), Response::RespOk);
    }

    static int countOf(const Server_Card *card, const char *type)
    {
        return card->getCounter(card->counterIdForType(QString::fromLatin1(type)));
    }

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *from, const Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(from->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(from->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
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

    static QString refusalOf(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                const Event_GameLogNotice notice = event.GetExtension(Event_GameLogNotice::ext);
                if (notice.notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {
                    return QString::fromStdString(notice.reason());
                }
            }
        }
        return {};
    }
};

Response::ResponseCode arrowToPlayer(Server_Player *player, const Server_Card *spell, Server_Player *target)
{
    Command_CreateArrow cmd;
    cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
    cmd.set_start_zone(ZoneNames::STACK);
    cmd.set_start_card_id(spell->getId());
    cmd.set_target_player_id(target->getPlayerId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    return player->cmdCreateArrow(cmd, rc, ges);
}

void setPlayerCounter(Server_Player *p, const QString &name, int value)
{
    Command_CreateCounter create;
    create.set_counter_name(name.toStdString());
    create.mutable_counter_color()->set_r(1);
    create.mutable_counter_color()->set_g(1);
    create.mutable_counter_color()->set_b(1);
    create.set_radius(20);
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(p->cmdCreateCounter(create, rc, ges), Response::RespOk);
    for (const Server_Counter *counter : p->getCounters()) {
        if (counter->getName() == name) {
            p->changeCounter(counter->getId(), value, ges);
        }
    }
}

int playerCounterValue(const Server_Player *p, const QString &name)
{
    for (const Server_Counter *counter : p->getCounters()) {
        if (counter->getName() == name) {
            return counter->getCount();
        }
    }
    return -1;
}

TEST(T8657PlayerFiltersAndPlayerCountsSupport, PermanentOrPlayerEachExistingCounterIsSupported)
{
    EXPECT_EQ(rules::checkAbilityLink(rules::ScriptAbility::parse(
                  QStringLiteral("SP$ PutCounter | ValidTgts$ Permanent,Player | CounterType$ ExistingCounter | "
                                 "EachExistingCounter$ True | CounterNum$ 1"))),
              QStringList{});
}

TEST(T8657PlayerFiltersAndPlayerCountsSupport, RemoveAnyKindFromPermanentOrOpponentIsSupported)
{
    EXPECT_EQ(rules::checkAbilityLink(rules::ScriptAbility::parse(QStringLiteral(
                  "SP$ RemoveCounter | ValidTgts$ Artifact,Creature,Planeswalker,Opponent | CounterType$ Any | "
                  "CounterNum$ 5 | UpTo$ True"))),
              QStringList{});
    EXPECT_EQ(rules::checkAbilityLink(rules::ScriptAbility::parse(QStringLiteral(
                  "DB$ RemoveCounter | ValidTgts$ Permanent.Other,Opponent | CounterType$ Any | CounterNum$ 1"))),
              QStringList{});
}

TEST(T8657PlayerFiltersAndPlayerCountsSupport, RemoveFromPlayerStillRefusesMultipleTargets)
{
    EXPECT_NE(rules::checkAbilityLink(rules::ScriptAbility::parse(QStringLiteral(
                  "SP$ RemoveCounter | ValidTgts$ Creature,Opponent | CounterType$ Any | CounterNum$ 2 | "
                  "TargetMax$ 2"))),
              QStringList{});
}

TEST_F(T8657PlayerFiltersAndPlayerCountsTest, TargetedPlayerGetsOneMoreOfEachCounterKindAndUndoes)
{
    startGame();
    setPlayerCounter(players[1], QStringLiteral("energy"), 2);
    setPlayerCounter(players[1], QStringLiteral("experience"), 1);
    Server_Card *spell = put(players[0], "Test Booster", ZoneNames::STACK);
    ASSERT_EQ(arrowToPlayer(players[0], spell, players[1]), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(playerCounterValue(players[1], QStringLiteral("energy")), 3);
    EXPECT_EQ(playerCounterValue(players[1], QStringLiteral("experience")), 2);
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(playerCounterValue(players[1], QStringLiteral("energy")), 2);
    EXPECT_EQ(playerCounterValue(players[1], QStringLiteral("experience")), 1);
}

TEST_F(T8657PlayerFiltersAndPlayerCountsTest, TargetedPlayerWithoutCountersDoesNothing)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Booster", ZoneNames::STACK);
    ASSERT_EQ(arrowToPlayer(players[0], spell, players[1]), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(playerCounterValue(players[1], QStringLiteral("energy")), -1);
}

TEST_F(T8657PlayerFiltersAndPlayerCountsTest, TargetedPermanentStillGetsOneMoreOfEachKind)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    setCounter(players[0], bear, "+1/+1", 2);
    Server_Card *spell = put(players[0], "Test Booster", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(countOf(bear, "+1/+1"), 3);
}

TEST_F(T8657PlayerFiltersAndPlayerCountsTest, TargetedPlayerGetsOneMorePoisonCounterCreatedByName)
{
    startGame();
    // The poison counter is made by cmdCreateCounter, which never updates poisonCounterId.
    setPlayerCounter(players[1], QStringLiteral("poison"), 2);
    Server_Card *spell = put(players[0], "Test Booster", ZoneNames::STACK);
    ASSERT_EQ(arrowToPlayer(players[0], spell, players[1]), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(playerCounterValue(players[1], QStringLiteral("poison")), 3);
}

TEST_F(T8657PlayerFiltersAndPlayerCountsTest, AnyKindRemovalTakesFromTargetedOpponentAndUndoes)
{
    startGame();
    setPlayerCounter(players[1], QStringLiteral("energy"), 5);
    Server_Card *spell = put(players[0], "Test Remover", ZoneNames::STACK);
    ASSERT_EQ(arrowToPlayer(players[0], spell, players[1]), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(playerCounterValue(players[1], QStringLiteral("energy")), 3);
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(playerCounterValue(players[1], QStringLiteral("energy")), 5);
}

TEST_F(T8657PlayerFiltersAndPlayerCountsTest, AnyKindRemovalTakesOnlyWhatThePlayerHolds)
{
    startGame();
    setPlayerCounter(players[1], QStringLiteral("energy"), 1);
    Server_Card *spell = put(players[0], "Test Remover", ZoneNames::STACK);
    ASSERT_EQ(arrowToPlayer(players[0], spell, players[1]), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(playerCounterValue(players[1], QStringLiteral("energy")), 0);
}

TEST_F(T8657PlayerFiltersAndPlayerCountsTest, AnyKindRemovalRefusesTargetingYourself)
{
    startGame();
    setPlayerCounter(players[0], QStringLiteral("energy"), 5);
    Server_Card *spell = put(players[0], "Test Remover", ZoneNames::STACK);
    ASSERT_EQ(arrowToPlayer(players[0], spell, players[0]), Response::RespOk);
    GameEventStorage ges;
    resolve(players[0], spell, ges);
    EXPECT_EQ(playerCounterValue(players[0], QStringLiteral("energy")), 5);
}

TEST_F(T8657PlayerFiltersAndPlayerCountsTest, AnyKindRemovalStillTakesFromATargetedPermanent)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    setCounter(players[1], bear, "+1/+1", 3);
    Server_Card *spell = put(players[0], "Test Remover", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(countOf(bear, "+1/+1"), 1);
}

} // namespace
