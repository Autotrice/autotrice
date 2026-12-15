/** @file multiply_counter_group_test.cpp
 *  @brief Pins MultiplyCounter over a Defined$ Valid group as SP$, DB$ and AB$, over creatures and other
 *         permanents, and the gap record left by an unreadable selector. Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_gap_recorder.h"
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
    {"groupall", "Name:Test Group All\nManaCost:3 G\nTypes:Sorcery\n"
                 "A:SP$ MultiplyCounter | Defined$ Valid Creature.YouCtrl\n"},
    {"grouptype", "Name:Test Group Type\nManaCost:3 G\nTypes:Sorcery\n"
                  "A:SP$ MultiplyCounter | Defined$ Valid Creature.YouCtrl | CounterType$ P1P1\n"},
    {"groupdb", "Name:Test Group Db\nManaCost:3 G\nTypes:Sorcery\n"
                "A:SP$ GainLife | LifeAmount$ 1 | SubAbility$ DBDouble\n"
                "SVar:DBDouble:DB$ MultiplyCounter | Defined$ Valid Creature.YouCtrl | CounterType$ P1P1\n"},
    {"groupab", "Name:Test Group Ab\nManaCost:2 G\nTypes:Artifact\n"
                "A:AB$ MultiplyCounter | Cost$ 0 | Defined$ Valid Permanent.YouCtrl | CounterType$ Charge\n"},
    {"groupbad", "Name:Test Group Bad\nManaCost:3 G\nTypes:Sorcery\n"
                 "A:SP$ MultiplyCounter | Defined$ Valid Creature.NoSuchProperty\n"},
    {"idol", "Name:Test Idol\nManaCost:2\nTypes:Artifact\n"},
    {"doubler", "Name:Test Doubler\nManaCost:2 G\nTypes:Creature Elf\nPT:2/2\n"
                "R:Event$ AddCounter | ActiveZones$ Battlefield | ValidCard$ Creature.inZoneBattlefield | "
                "ValidCounterType$ P1P1 | ReplaceWith$ DoubleCounters | Description$ twice\n"
                "SVar:DoubleCounters:DB$ ReplaceCounter | ValidCounterType$ P1P1 | Amount$ X\n"
                "SVar:X:ReplaceCount$CounterNum/Twice\n"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Test Group All", "main");
    deck.addCard("Test Group Type", "main");
    deck.addCard("Test Doubler", "main");
    deck.addCard("Test Group Db", "main");
    deck.addCard("Test Group Ab", "main");
    deck.addCard("Test Group Bad", "main");
    deck.addCard("Test Idol", "main");
    for (int i = 0; i < 40; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class MultiplyCounterGroupTest : public ::testing::Test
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

    static QString noticeText(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                const auto &notice = event.GetExtension(Event_GameLogNotice::ext);
                return QString::fromStdString(notice.reason());
            }
        }
        return {};
    }
};

TEST_F(MultiplyCounterGroupTest, GroupWithoutCounterTypeDoublesEveryKindAndUndoes)
{
    startGame();
    Server_Card *a = put(players[0], "Test Bear");
    Server_Card *b = put(players[0], "Test Bear");
    Server_Card *opp = put(players[1], "Test Bear");
    setCounter(players[0], a, "+1/+1", 3);
    setCounter(players[0], a, "charge", 2);
    setCounter(players[0], b, "+1/+1", 1);
    setCounter(players[1], opp, "+1/+1", 5);
    Server_Card *spell = put(players[0], "Test Group All", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_EQ(countOf(a, "+1/+1"), 6);
    EXPECT_EQ(countOf(a, "charge"), 4);
    EXPECT_EQ(countOf(b, "+1/+1"), 2);
    EXPECT_EQ(countOf(opp, "+1/+1"), 5);
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(countOf(a, "+1/+1"), 3);
    EXPECT_EQ(countOf(a, "charge"), 2);
    EXPECT_EQ(countOf(b, "+1/+1"), 1);
}

TEST_F(MultiplyCounterGroupTest, GroupWithCounterTypeLeavesOtherKinds)
{
    startGame();
    Server_Card *a = put(players[0], "Test Bear");
    setCounter(players[0], a, "+1/+1", 2);
    setCounter(players[0], a, "charge", 2);
    Server_Card *spell = put(players[0], "Test Group Type", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_EQ(countOf(a, "+1/+1"), 4);
    EXPECT_EQ(countOf(a, "charge"), 2);
}

TEST_F(MultiplyCounterGroupTest, GroupAddedCountersPassTheReplacementLayer)
{
    startGame();
    // A "twice as many counters" static doubles the added amount: 3 + 6 = 9 on each creature that had 3.
    Server_Card *a = put(players[0], "Test Bear");
    put(players[0], "Test Doubler");
    setCounter(players[0], a, "+1/+1", 3);
    Server_Card *spell = put(players[0], "Test Group Type", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_EQ(countOf(a, "+1/+1"), 9);
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(countOf(a, "+1/+1"), 3);
}

TEST_F(MultiplyCounterGroupTest, SubAbilityFormDoublesTheGroupAndUndoes)
{
    startGame();
    Server_Card *a = put(players[0], "Test Bear");
    Server_Card *opp = put(players[1], "Test Bear");
    setCounter(players[0], a, "+1/+1", 2);
    setCounter(players[0], a, "charge", 2);
    setCounter(players[1], opp, "+1/+1", 5);
    Server_Card *spell = put(players[0], "Test Group Db", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_EQ(countOf(a, "+1/+1"), 4);
    EXPECT_EQ(countOf(a, "charge"), 2);
    EXPECT_EQ(countOf(opp, "+1/+1"), 5);
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(countOf(a, "+1/+1"), 2);
}

TEST_F(MultiplyCounterGroupTest, ActivatedFormDoublesNonCreaturePermanentsToo)
{
    startGame();
    Server_Card *source = put(players[0], "Test Group Ab");
    Server_Card *idol = put(players[0], "Test Idol");
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *oppIdol = put(players[1], "Test Idol");
    setCounter(players[0], idol, "charge", 3);
    setCounter(players[0], source, "charge", 1);
    setCounter(players[0], bear, "charge", 2);
    setCounter(players[0], bear, "+1/+1", 2);
    setCounter(players[1], oppIdol, "charge", 4);
    Server_Card *token = activate(players[0], source, 0);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], token, ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_EQ(countOf(idol, "charge"), 6);
    EXPECT_EQ(countOf(source, "charge"), 2);
    EXPECT_EQ(countOf(bear, "charge"), 4);
    EXPECT_EQ(countOf(bear, "+1/+1"), 2);
    EXPECT_EQ(countOf(oppIdol, "charge"), 4);
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(countOf(idol, "charge"), 3);
    EXPECT_EQ(countOf(bear, "charge"), 2);
}

TEST_F(MultiplyCounterGroupTest, UnreadableSelectorChangesNothingAndRecordsAGap)
{
    startGame();
    Server_Card *a = put(players[0], "Test Bear");
    setCounter(players[0], a, "+1/+1", 3);
    Server_Card *spell = put(players[0], "Test Group Bad", ZoneNames::STACK);
    GameEventStorage ges;
    resolve(players[0], spell, ges);
    EXPECT_EQ(countOf(a, "+1/+1"), 3);
    int hits = 0;
    for (const gaplog::GapRecord &gap : game->gapRecorder().snapshot().gaps) {
        if (gap.card == QLatin1String("Test Group Bad")) {
            hits += gap.count;
        }
    }
    EXPECT_GE(hits, 1);
}

} // namespace
