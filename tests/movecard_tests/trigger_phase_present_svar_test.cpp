/** @file trigger_phase_present_svar_test.cpp
 *  @brief Phase triggers: remaining IsPresent gate forms (mixed-case counter kinds, isDamaged, power vs
 * toughness). Uses made-up scripts only. Phase.CheckSVar forms are out of scope for this slice and stay manual.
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
#include <functional>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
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
constexpr int UPKEEP_PHASE = 1;    ///< phase index the upkeep triggers fire on
constexpr int LIFE_COUNTER_ID = 0; ///< the life counter's id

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
    {"flier", "Name:Test Flier Gate\nManaCost:2\nTypes:Creature Bear\nPT:2/2\n"
              "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ Battlefield | "
              "IsPresent$ Creature.Self+counters_GE1_Flying | Execute$ TrigLife\n"
              "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"hurt", "Name:Test Hurt Gate\nManaCost:2\nTypes:Creature Bear\nPT:1/3\n"
             "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ Battlefield | "
             "IsPresent$ Creature.Self+isDamaged+powerLTtoughness | Execute$ TrigLife\n"
             "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"bearer", "Name:Test Bearer Gate\nManaCost:2\nTypes:Creature Bear\nPT:2/2\n"
               "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ Battlefield | "
               "IsPresent$ Card.YouCtrl+IsRingbearer | PresentCompare$ EQ0 | Execute$ TrigLife\n"
               "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bear", "Test Flier Gate", "Test Hurt Gate", "Test Bearer Gate"}) {
        for (int i = 0; i < 10; ++i) {
            deck.addCard(name, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class TriggerPhasePresentSvarTest : public ::testing::Test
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
};

/// Offers made when player 0's upkeep begins.
static int offersAtUpkeep(Server_Game *game, Server_Player *p0, const std::function<void()> &beforeUpkeep = {})
{
    const auto count = [&] {
        int n = 0;
        for (Server_Card *card : p0->getZones().value(ZoneNames::STACK)->getCards()) {
            n += card->isOfferedTrigger() ? 1 : 0;
        }
        return n;
    };
    game->nextTurn();
    while (game->getActivePlayer() != p0->getPlayerId()) {
        game->nextTurn();
    }
    if (beforeUpkeep) {
        beforeUpkeep(); // damage wears off as turns end, so it is marked once the turn has begun
    }
    const int before = count();
    game->setActivePhase(UPKEEP_PHASE);
    return count() - before;
}

TEST_F(TriggerPhasePresentSvarTest, MixedCaseCounterGateOffersOnlyWithTheCounter)
{
    startGame();
    Server_Card *card = put(players[0], "Test Flier Gate");
    ASSERT_NE(card, nullptr);
    EXPECT_EQ(offersAtUpkeep(game, players[0]), 0) << "no counter";
    ASSERT_TRUE(card->setCounterByType(QStringLiteral("Flying"), 1));
    EXPECT_EQ(offersAtUpkeep(game, players[0]), 1);
}

TEST_F(TriggerPhasePresentSvarTest, DamagedAndPowerBelowToughnessGate)
{
    startGame();
    Server_Card *card = put(players[0], "Test Hurt Gate");
    ASSERT_NE(card, nullptr);
    EXPECT_EQ(offersAtUpkeep(game, players[0]), 0) << "undamaged";
    EXPECT_EQ(offersAtUpkeep(game, players[0], [&] { card->setDamage(1); }), 1);
}

TEST_F(TriggerPhasePresentSvarTest, RingbearerGateOffersOnlyWithoutABearer)
{
    startGame();
    Server_Card *card = put(players[0], "Test Bearer Gate");
    ASSERT_NE(card, nullptr);
    EXPECT_EQ(offersAtUpkeep(game, players[0]), 1) << "no Ring-bearer yet";
    card->setRingBearer(true);
    EXPECT_EQ(offersAtUpkeep(game, players[0]), 0) << "the gate is false while you have a Ring-bearer";
}

TEST_F(TriggerPhasePresentSvarTest, ResolvedOfferUndoesAsOneUnit)
{
    startGame();
    Server_Card *card = put(players[0], "Test Flier Gate");
    ASSERT_NE(card, nullptr);
    ASSERT_TRUE(card->setCounterByType(QStringLiteral("Flying"), 1));
    ASSERT_EQ(offersAtUpkeep(game, players[0]), 1);
    const int life = players[0]->getCounters().value(LIFE_COUNTER_ID)->getCount();
    Server_Card *offer = nullptr;
    for (Server_Card *c : zone(players[0], ZoneNames::STACK)->getCards()) {
        if (c->isOfferedTrigger()) {
            offer = c;
        }
    }
    ASSERT_NE(offer, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offer, ges), Response::RespOk);
    EXPECT_EQ(players[0]->getCounters().value(LIFE_COUNTER_ID)->getCount(), life + 1);
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_EQ(players[0]->getCounters().value(LIFE_COUNTER_ID)->getCount(), life);
}

TEST_F(TriggerPhasePresentSvarTest, AutomationOffOffersNothing)
{
    startGame(false, false);
    Server_Card *card = put(players[0], "Test Flier Gate");
    ASSERT_NE(card, nullptr);
    ASSERT_TRUE(card->setCounterByType(QStringLiteral("Flying"), 1));
    EXPECT_EQ(offersAtUpkeep(game, players[0]), 0);
}

} // namespace
