/** @file targets_none_core_test.cpp
 *  @brief A1: PutCounter/RemoveCounter with no ValidTgts$ (missing Defined$, Targeted, Remembered)
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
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
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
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
    // Neither ValidTgts$ nor Defined$: the counters go on the ability's own permanent.
    {"grower", "Name:Test Grower\nManaCost:1 G\nTypes:Creature Plant\nPT:1/1\n"
               "A:AB$ PutCounter | Cost$ 0 | CounterType$ P1P1 | CounterNum$ 2\n"
               "A:AB$ RemoveCounter | Cost$ 0 | CounterType$ P1P1 | CounterNum$ 1\n"},
    // Neither ValidTgts$ nor Defined$: Destroy takes the ability's own permanent, DealDamage hurts it.
    {"doomed", "Name:Test Doomed\nManaCost:1 B\nTypes:Creature Imp\nPT:1/5\n"
               "A:AB$ Destroy | Cost$ 0\n"},
    {"burner", "Name:Test Burner\nManaCost:1 R\nTypes:Creature Imp\nPT:1/5\n"
               "A:AB$ DealDamage | Cost$ 0 | NumDmg$ 2\n"},
    // Defined$ Remembered: the permanent an earlier link remembered.
    {"echo", "Name:Test Echo\nManaCost:1 G\nTypes:Sorcery\n"
             "A:SP$ PutCounter | ValidTgts$ Creature | CounterType$ P1P1 | CounterNum$ 1 | RememberCards$ True | "
             "SubAbility$ DBMore\n"
             "SVar:DBMore:DB$ PutCounter | Defined$ Remembered | CounterType$ P1P1 | CounterNum$ 2\n"},
};

std::string makeDeck(bool withSelfCards = false)
{
    DeckList deck;
    for (int i = 0; i < 30; ++i) {
        deck.addCard(i % 2 ? "Test Bear" : "Test Grower", "main");
        deck.addCard("Test Echo", "main");
        if (withSelfCards) {
            deck.addCard(i % 3 ? "Test Doomed" : "Test Burner", "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class TargetsNoneCoreTest : public ::testing::Test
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

    bool withSelfCards = false; // the Doomed/Burner cards stay out of every other test's deck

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
            cmd.set_deck(makeDeck(withSelfCards));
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

    static Server_Card *activate(Server_Player *player, Server_Card *card, int index)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(card->getId());
        cmd.set_ability_index(index);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->cmdActivateAbility(cmd, rc, ges), Response::RespOk);
        return zone(player, ZoneNames::STACK)->getCards().last();
    }

    static Response::ResponseCode arrow(Server_Player *player, Server_Card *from, Server_Card *to)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(player->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(from->getId());
        cmd.set_target_player_id(to->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(to->getZone()->getName().toStdString());
        cmd.set_target_card_id(to->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    static int plusOnes(const Server_Card *card)
    {
        return card->getCounter(card->counterIdForType(QStringLiteral("+1/+1")));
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
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {
                return QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        return {};
    }
};

TEST_F(TargetsNoneCoreTest, PutCounterWithNoSubjectLandsOnItsOwnPermanentAndUndoes)
{
    startGame();
    Server_Card *grower = put(players[0], "Test Grower");
    ASSERT_NE(grower, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], activate(players[0], grower, 0), ges), Response::RespOk);
    EXPECT_EQ(plusOnes(grower), 2);
    ASSERT_EQ(undoResolve(players[0], ges), Response::RespOk);
    EXPECT_EQ(plusOnes(grower), 0);
}

TEST_F(TargetsNoneCoreTest, RemoveCounterWithNoSubjectTakesFromItsOwnPermanentAndUndoes)
{
    startGame();
    Server_Card *grower = put(players[0], "Test Grower");
    ASSERT_NE(grower, nullptr);
    GameEventStorage first;
    ASSERT_EQ(resolve(players[0], activate(players[0], grower, 0), first), Response::RespOk);
    GameEventStorage second;
    ASSERT_EQ(resolve(players[0], activate(players[0], grower, 1), second), Response::RespOk);
    EXPECT_EQ(plusOnes(grower), 1);
    ASSERT_EQ(undoResolve(players[0], second), Response::RespOk);
    EXPECT_EQ(plusOnes(grower), 2);
}

TEST_F(TargetsNoneCoreTest, DefinedRememberedPutsMoreCountersOnTheRememberedPermanentAndUndoesAsOne)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear");
    Server_Card *echo = put(players[0], "Test Echo", ZoneNames::STACK);
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(echo, nullptr);
    ASSERT_EQ(arrow(players[0], echo, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], echo, ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_EQ(plusOnes(bear), 3);
    ASSERT_EQ(undoResolve(players[0], ges), Response::RespOk);
    EXPECT_EQ(plusOnes(bear), 0);
}

TEST_F(TargetsNoneCoreTest, DestroyWithNoSubjectDestroysItsOwnPermanentAndUndoes)
{
    withSelfCards = true;
    startGame();
    Server_Card *doomed = put(players[0], "Test Doomed");
    ASSERT_NE(doomed, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], activate(players[0], doomed, 0), ges), Response::RespOk)
        << noticeText(ges).toStdString();
    EXPECT_EQ(doomed->getZone()->getName(), QString(ZoneNames::GRAVE));
    ASSERT_EQ(undoResolve(players[0], ges), Response::RespOk);
    EXPECT_EQ(doomed->getZone()->getName(), QString(ZoneNames::TABLE));
}

TEST_F(TargetsNoneCoreTest, DealDamageWithNoSubjectHurtsItsOwnPermanentAndUndoes)
{
    withSelfCards = true;
    startGame();
    Server_Card *burner = put(players[0], "Test Burner");
    ASSERT_NE(burner, nullptr);
    const int life = players[0]->getLifeTotal();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], activate(players[0], burner, 0), ges), Response::RespOk)
        << noticeText(ges).toStdString();
    EXPECT_EQ(burner->getDamage(), 2);
    EXPECT_EQ(players[0]->getLifeTotal(), life); // the default is Self, not You
    ASSERT_EQ(undoResolve(players[0], ges), Response::RespOk);
    EXPECT_EQ(burner->getDamage(), 0);
}

TEST_F(TargetsNoneCoreTest, AutomationOffLeavesTheCountersAlone)
{
    startGame(false, false);
    Server_Card *bear = put(players[1], "Test Bear");
    Server_Card *echo = put(players[0], "Test Echo", ZoneNames::STACK);
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(echo, nullptr);
    GameEventStorage ges;
    // Automation off: the server declines the card as a plain spell (not a refusal), so nothing resolves.
    const Response::ResponseCode rc = resolve(players[0], echo, ges);
    EXPECT_NE(rc, Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_EQ(plusOnes(bear), 0);
}

} // namespace
