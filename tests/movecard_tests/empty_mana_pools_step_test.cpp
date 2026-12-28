/** @file empty_mana_pools_step_test.cpp
 *  @brief Tests for emptying unspent mana pools at step and phase transitions (CR 106.4 / 500.4),
 *         Mode$ UnspentMana retention, PersistentMana$ True, gap logging on unsupported statics,
 *         manual adjustments, and undo symmetry. Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_gap_recorder.h"
#include "game/server_mana.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_del_counter.pb.h>
#include <libcockatrice/protocol/pb/command_inc_counter.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_counter.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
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
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"mountain", "Name:Mountain\nTypes:Basic Land Mountain\n"},
    {"ritual", "Name:Test Ritual\nManaCost:R\nTypes:Instant\nA:SP$ Mana | Produced$ R | Amount$ 3\n"},
    {"lasting", "Name:Test Lasting\nManaCost:R\nTypes:Instant\n"
                "A:SP$ Mana | Produced$ R | Amount$ 2 | PersistentMana$ True\n"},
    {"bolt", "Name:Test Bolt\nManaCost:R\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Player | NumDmg$ 1\n"},
    {"creature_land",
     "Name:Test Creature Land\nTypes:Land\nA:AB$ Mana | Cost$ T | Produced$ G | RestrictValid$ Spell.Creature\n"},
    {"keep_you", "Name:Test Keep You\nManaCost:2 G\nTypes:Artifact\n"
                 "S:Mode$ UnspentMana | ValidPlayer$ You | Description$ You don't lose unspent mana.\n"},
    {"keep_red",
     "Name:Test Keep Red\nManaCost:2 R\nTypes:Artifact\n"
     "S:Mode$ UnspentMana | ValidPlayer$ You | ManaType$ Red | Description$ You don't lose unspent red mana.\n"},
    {"keep_all", "Name:Test Keep All\nManaCost:4\nTypes:Artifact\n"
                 "S:Mode$ UnspentMana | Description$ Players don't lose unspent mana.\n"},
    {"keep_green_all", "Name:Test Keep Green All\nManaCost:3\nTypes:Artifact\n"
                       "S:Mode$ UnspentMana | ValidPlayer$ Player | ManaType$ Green | Description$ Players don't lose "
                       "unspent green mana.\n"},
    {"keep_cond_bad",
     "Name:Test Keep Conditional\nManaCost:2 R\nTypes:Artifact\n"
     "S:Mode$ UnspentMana | ValidPlayer$ You | ManaType$ Red | IsPresent$ Card | Description$ Conditional.\n"},
    {"mana_burn_bad", "Name:Test Burn Bad\nManaCost:2\nTypes:Artifact\n"
                      "S:Mode$ ManaBurn | ValidPlayer$ You | Description$ Only you burn.\n"},
    {"mana_burn", "Name:Test Burn\nManaCost:2\nTypes:Artifact\n"
                  "S:Mode$ ManaBurn | Description$ Losing unspent mana causes life loss.\n"},
    {"keep_opp_bad", "Name:Test Keep Opponent\nManaCost:2 R\nTypes:Artifact\n"
                     "S:Mode$ UnspentMana | ValidPlayer$ Opponent | Description$ Opponents don't lose unspent mana.\n"},
    {"lose_colorless", "Name:Test Lose Colorless\nManaCost:3\nTypes:Artifact\n"
                       "R:Event$ LoseMana | ValidPlayer$ You | ActiveZones$ Battlefield | ReplaceWith$ ToC\n"
                       "SVar:ToC:DB$ ReplaceMana | ReplaceType$ Colorless\n"},
    {"lose_black", "Name:Test Lose Black\nManaCost:2\nTypes:Artifact\n"
                   "R:Event$ LoseMana | ValidPlayer$ You | ActiveZones$ Battlefield | ReplaceWith$ ToB\n"
                   "SVar:ToB:DB$ ReplaceMana | ReplaceType$ B\n"},
    // Horizon Stone and the like name ReplacementResult$ Replaced on the line.
    {"lose_colorless_replaced", "Name:Test Lose Colorless Replaced\nManaCost:3\nTypes:Artifact\n"
                                "R:Event$ LoseMana | ValidPlayer$ You | ReplacementResult$ Replaced | "
                                "ActiveZones$ Battlefield | ReplaceWith$ ToC\n"
                                "SVar:ToC:DB$ ReplaceMana | ReplaceType$ Colorless\n"},
    {"bloodletter", "Name:Test Bloodletter\nManaCost:2 B\nTypes:Enchantment\n"
                    "R:Event$ LifeReduced | ValidPlayer$ Opponent | PlayerTurn$ True | ReplaceWith$ LoseTwice | "
                    "ActiveZones$ Battlefield | Description$ x\n"
                    "SVar:LoseTwice:DB$ ReplaceEffect | VarName$ Amount | VarValue$ ReplaceCount$Amount/Twice\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 4; ++i) {
        deck.addCard("Forest", "main");
        deck.addCard("Mountain", "main");
    }
    for (const char *name : {"Test Ritual", "Test Lasting", "Test Lasting", "Test Bolt", "Test Creature Land",
                             "Test Keep You", "Test Keep Red", "Test Keep All", "Test Keep Green All",
                             "Test Keep Conditional", "Test Keep Opponent", "Test Lose Colorless", "Test Lose Black",
                             "Test Lose Colorless Replaced"}) {
        deck.addCard(name, "main");
    }
    for (const char *name : {"Test Burn", "Test Burn Bad", "Test Bloodletter"}) {
        deck.addCard(name, "main");
    }
    return deck.writeToString_Native().toStdString();
}

class EmptyManaPoolsStepTest : public ::testing::Test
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

    static Response::ResponseCode tap(Server_Player *player, Server_Card *card)
    {
        Command_TapForMana cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdTapForMana(cmd, rc, ges);
    }

    static Response::ResponseCode undoMana(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoMana cmd;
        ResponseContainer rc(0);
        return player->cmdUndoMana(cmd, rc, ges);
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

    static Response::ResponseCode payCost(Server_Player *player, Server_Card *spell)
    {
        Command_PayCost cmd;
        cmd.set_card_id(spell->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdPayCost(cmd, rc, ges);
    }

    static Response::ResponseCode incCounter(Server_Player *player, const QString &name, int delta)
    {
        for (const Server_Counter *c : player->getCounters()) {
            if (c->getName() == name) {
                Command_IncCounter cmd;
                cmd.set_counter_id(c->getId());
                cmd.set_delta(delta);
                ResponseContainer rc(0);
                GameEventStorage ges;
                return player->cmdIncCounter(cmd, rc, ges);
            }
        }
        ADD_FAILURE() << "no counter " << name.toStdString();
        return Response::RespNameNotFound;
    }

    static int pool(Server_Player *player, const QString &counterName)
    {
        for (const Server_Counter *c : player->getCounters()) {
            if (c->getName() == counterName) {
                return c->getCount();
            }
        }
        return 0;
    }

    static int totalPool(Server_Player *player)
    {
        int sum = 0;
        for (const char *name : {"w", "u", "b", "r", "g", "x"}) {
            sum += pool(player, QString::fromLatin1(name));
        }
        return sum;
    }
};

TEST_F(EmptyManaPoolsStepTest, EmptiesAllManaAtStepPhaseAndTurnTransitions)
{
    startGame();
    game->setActivePhase(3); // main 1
    Server_Card *forest = put(players[0], "Forest");
    Server_Card *mountain = put(players[0], "Mountain");
    ASSERT_EQ(tap(players[0], forest), Response::RespOk);
    ASSERT_EQ(tap(players[0], mountain), Response::RespOk);
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Ritual", ZoneNames::STACK)), Response::RespOk);
    ASSERT_EQ(incCounter(players[1], "w", 2), Response::RespOk);
    ASSERT_EQ(pool(players[0], "g"), 1);
    ASSERT_EQ(pool(players[0], "r"), 4);
    ASSERT_EQ(pool(players[1], "w"), 2);

    // Same-phase call does not empty.
    game->setActivePhase(3);
    EXPECT_EQ(pool(players[0], "g"), 1);
    EXPECT_EQ(pool(players[0], "r"), 4);
    EXPECT_EQ(pool(players[1], "w"), 2);

    // Step/phase transition empties all players' unspent mana.
    game->setActivePhase(4);
    EXPECT_EQ(totalPool(players[0]), 0);
    EXPECT_EQ(totalPool(players[1]), 0);

    // Turn transition empties even when activePhase is already 0 (untap -> next player's untap).
    game->setActivePhase(0);
    ASSERT_EQ(incCounter(players[0], "u", 2), Response::RespOk);
    ASSERT_EQ(pool(players[0], "u"), 2);
    game->nextTurn();
    EXPECT_EQ(totalPool(players[0]), 0);
}

TEST_F(EmptyManaPoolsStepTest, AutomationOffDoesNotEmptyManaPools)
{
    startGame(false, false);
    game->setActivePhase(3);
    ASSERT_EQ(incCounter(players[0], "g", 3), Response::RespOk);
    ASSERT_EQ(incCounter(players[1], "r", 2), Response::RespOk);

    game->setActivePhase(4);
    game->setActivePhase(9);
    game->nextTurn();

    EXPECT_EQ(pool(players[0], "g"), 3);
    EXPECT_EQ(pool(players[1], "r"), 2);
}

TEST_F(EmptyManaPoolsStepTest, UnspentManaStaticRetainsAllOrSpecificColor)
{
    startGame();
    game->setActivePhase(3);

    // ValidPlayer$ You: only controller retains all mana.
    Server_Card *keepYou = put(players[0], "Test Keep You");
    ASSERT_EQ(incCounter(players[0], "g", 2), Response::RespOk);
    ASSERT_EQ(incCounter(players[0], "r", 1), Response::RespOk);
    ASSERT_EQ(incCounter(players[1], "g", 2), Response::RespOk);

    game->setActivePhase(4);
    EXPECT_EQ(pool(players[0], "g"), 2);
    EXPECT_EQ(pool(players[0], "r"), 1);
    EXPECT_EQ(totalPool(players[1]), 0);

    // Phased out or face down retention static does not retain mana.
    keepYou->setFaceDown(true);
    game->setActivePhase(5);
    EXPECT_EQ(totalPool(players[0]), 0);
    keepYou->setFaceDown(false);
    keepYou->setPhasedOut(true);
    ASSERT_EQ(incCounter(players[0], "g", 1), Response::RespOk);
    game->setActivePhase(6);
    EXPECT_EQ(totalPool(players[0]), 0);
    // Remove keepYou before next check.
    CardToMove toGrave;
    toGrave.set_card_id(keepYou->getId());
    GameEventStorage moveGes;
    ASSERT_EQ(players[0]->moveCard(moveGes, zone(players[0], ZoneNames::TABLE), {&toGrave},
                                   zone(players[0], ZoneNames::GRAVE), 0, 0),
              Response::RespOk);

    // ValidPlayer$ You | ManaType$ Red: only controller's red stays; green empties.
    Server_Card *keepRed = put(players[0], "Test Keep Red");
    ASSERT_EQ(incCounter(players[0], "r", 2), Response::RespOk);
    ASSERT_EQ(incCounter(players[0], "g", 1), Response::RespOk);
    game->setActivePhase(7);
    EXPECT_EQ(pool(players[0], "r"), 2);
    EXPECT_EQ(pool(players[0], "g"), 0);
    toGrave.set_card_id(keepRed->getId());
    ASSERT_EQ(players[0]->moveCard(moveGes, zone(players[0], ZoneNames::TABLE), {&toGrave},
                                   zone(players[0], ZoneNames::GRAVE), 0, 0),
              Response::RespOk);

    // Absent ValidPlayer$: every player keeps all mana.
    Server_Card *keepAll = put(players[0], "Test Keep All");
    ASSERT_EQ(incCounter(players[0], "u", 1), Response::RespOk);
    ASSERT_EQ(incCounter(players[1], "b", 1), Response::RespOk);
    game->setActivePhase(8);
    EXPECT_EQ(pool(players[0], "u"), 1);
    EXPECT_EQ(pool(players[1], "b"), 1);
    toGrave.set_card_id(keepAll->getId());
    ASSERT_EQ(players[0]->moveCard(moveGes, zone(players[0], ZoneNames::TABLE), {&toGrave},
                                   zone(players[0], ZoneNames::GRAVE), 0, 0),
              Response::RespOk);

    // ValidPlayer$ Player | ManaType$ Green: every player keeps green, loses other colours.
    put(players[0], "Test Keep Green All");
    ASSERT_EQ(incCounter(players[1], "g", 2), Response::RespOk);
    game->setActivePhase(9);
    EXPECT_EQ(pool(players[0], "u"), 0);
    EXPECT_EQ(pool(players[1], "b"), 0);
    EXPECT_EQ(pool(players[1], "g"), 2);
}

TEST_F(EmptyManaPoolsStepTest, UnsupportedUnspentManaStaticRecordsGapAndSkipsPlayer)
{
    startGame();
    game->setActivePhase(3);
    put(players[0], "Test Keep Conditional");
    ASSERT_EQ(incCounter(players[0], "g", 2), Response::RespOk);
    ASSERT_EQ(incCounter(players[1], "g", 2), Response::RespOk);

    game->setActivePhase(4);
    EXPECT_EQ(pool(players[0], "g"), 2) << "unsupported static skips auto-emptying for controller";
    EXPECT_EQ(pool(players[1], "g"), 0) << "ValidPlayer$ You only applies to controller, so opponent still empties";

    const auto gaps = game->gapRecorder().snapshot().gaps;
    ASSERT_FALSE(gaps.isEmpty());
    bool found = false;
    for (const auto &g : gaps) {
        if (g.card == QLatin1String("Test Keep Conditional") && g.api == QLatin1String("UnspentMana")) {
            found = true;
        }
    }
    EXPECT_TRUE(found);
}

TEST_F(EmptyManaPoolsStepTest, UnsupportedOpponentUnspentManaSkipsOpponentOnly)
{
    startGame();
    game->setActivePhase(3);
    put(players[0], "Test Keep Opponent");
    ASSERT_EQ(incCounter(players[0], "r", 2), Response::RespOk);
    ASSERT_EQ(incCounter(players[1], "r", 2), Response::RespOk);

    game->setActivePhase(4);
    EXPECT_EQ(pool(players[0], "r"), 0) << "controller is not an opponent, so controller empties";
    EXPECT_EQ(pool(players[1], "r"), 2) << "opponent is covered by unsupported static, so opponent skips";
    EXPECT_FALSE(game->gapRecorder().empty());
}

TEST_F(EmptyManaPoolsStepTest, PersistentManaStaysAcrossStepsUntilEndOfTurnAndUndoesSymmetrically)
{
    startGame();
    game->setActivePhase(3);
    Server_Card *lasting = put(players[0], "Test Lasting", ZoneNames::STACK);
    ASSERT_EQ(resolve(players[0], lasting), Response::RespOk);
    ASSERT_EQ(pool(players[0], "r"), 2);

    // Undo resolve removes persistent mana too.
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(pool(players[0], "r"), 0);
    ASSERT_EQ(incCounter(players[0], "r", 1), Response::RespOk);
    game->setActivePhase(4);
    EXPECT_EQ(pool(players[0], "r"), 0) << "undone persistent mana did not linger";

    // Re-resolve Test Lasting alongside a regular Mountain tap.
    Server_Card *lasting2 = put(players[0], "Test Lasting", ZoneNames::STACK);
    ASSERT_EQ(resolve(players[0], lasting2), Response::RespOk);
    Server_Card *mountain = put(players[0], "Mountain");
    ASSERT_EQ(tap(players[0], mountain), Response::RespOk);
    ASSERT_EQ(pool(players[0], "r"), 3);

    // Step change drops only the 1 non-persistent red mana; 2 persistent red remain.
    game->setActivePhase(5);
    EXPECT_EQ(pool(players[0], "r"), 2);

    // Spend 1 persistent red, then undoMana: persistent tracking stays intact through another step change.
    Server_Card *bolt = put(players[0], "Test Bolt", ZoneNames::STACK);
    ASSERT_EQ(payCost(players[0], bolt), Response::RespOk);
    EXPECT_EQ(pool(players[0], "r"), 1);
    GameEventStorage undoPay;
    ASSERT_EQ(undoMana(players[0], undoPay), Response::RespOk);
    EXPECT_EQ(pool(players[0], "r"), 2);
    game->setActivePhase(6);
    EXPECT_EQ(pool(players[0], "r"), 2);

    // PersistentMana$ True is "until end of turn": turn change expires it and empties the pool.
    game->nextTurn();
    EXPECT_EQ(pool(players[0], "r"), 0);
}

TEST_F(EmptyManaPoolsStepTest, UndoSymmetryAfterPoolEmptiedRestoresCountersAndRestrictedLots)
{
    startGame();
    game->setActivePhase(3);
    Server_Card *forest = put(players[0], "Forest");
    Server_Card *restricted = put(players[0], "Test Creature Land");
    ASSERT_EQ(tap(players[0], forest), Response::RespOk);
    ASSERT_EQ(tap(players[0], restricted), Response::RespOk);
    ASSERT_EQ(pool(players[0], "g"), 2);
    ASSERT_EQ(players[0]->restrictedMana().total(rules::ManaPool::indexOf(QLatin1Char('G'))), 1);

    // Step transition empties both free and restricted mana.
    game->setActivePhase(4);
    EXPECT_EQ(pool(players[0], "g"), 0);
    EXPECT_EQ(players[0]->restrictedMana().total(rules::ManaPool::indexOf(QLatin1Char('G'))), 0);

    // First undoMana reverses PoolEmptied (restoring 2 G and the 1 restricted lot).
    GameEventStorage undoEmpty;
    ASSERT_EQ(undoMana(players[0], undoEmpty), Response::RespOk);
    EXPECT_EQ(pool(players[0], "g"), 2);
    EXPECT_EQ(players[0]->restrictedMana().total(rules::ManaPool::indexOf(QLatin1Char('G'))), 1);

    // Next two undoMana reverse the two land taps in LIFO order.
    GameEventStorage undoRestricted;
    ASSERT_EQ(undoMana(players[0], undoRestricted), Response::RespOk);
    EXPECT_FALSE(restricted->getTapped());
    EXPECT_EQ(pool(players[0], "g"), 1);
    EXPECT_EQ(players[0]->restrictedMana().total(rules::ManaPool::indexOf(QLatin1Char('G'))), 0);

    GameEventStorage undoForest;
    ASSERT_EQ(undoMana(players[0], undoForest), Response::RespOk);
    EXPECT_FALSE(forest->getTapped());
    EXPECT_EQ(pool(players[0], "g"), 0);
}

TEST_F(EmptyManaPoolsStepTest, UndoPoolEmptiedRefusesCleanlyIfCounterDeleted)
{
    startGame();
    game->setActivePhase(3);
    ASSERT_EQ(incCounter(players[0], "g", 1), Response::RespOk);
    game->setActivePhase(4);
    ASSERT_EQ(pool(players[0], "g"), 0);

    const int gId = ManaTapper::counterIdFor(players[0], QLatin1Char('G'));
    ASSERT_GE(gId, 0);
    Command_DelCounter del;
    del.set_counter_id(gId);
    ResponseContainer rc(0);
    GameEventStorage delGes;
    ASSERT_EQ(players[0]->cmdDelCounter(del, rc, delGes), Response::RespOk);

    GameEventStorage undoGes;
    EXPECT_EQ(undoMana(players[0], undoGes), Response::RespContextError);
}

TEST_F(EmptyManaPoolsStepTest, ManaBurnLosesLifeForEachManaEmptied)
{
    startGame();
    game->setActivePhase(3);
    ASSERT_EQ(incCounter(players[1], "g", 2), Response::RespOk);
    ASSERT_EQ(incCounter(players[1], "r", 1), Response::RespOk);
    const int before = players[1]->getLifeTotal();
    game->setActivePhase(4);
    EXPECT_EQ(players[1]->getLifeTotal(), before);

    Server_Card *burn = put(players[0], "Test Burn");
    ASSERT_NE(burn, nullptr);
    ASSERT_EQ(incCounter(players[1], "g", 2), Response::RespOk);
    ASSERT_EQ(incCounter(players[1], "r", 1), Response::RespOk);
    game->setActivePhase(5);
    EXPECT_EQ(totalPool(players[1]), 0);
    EXPECT_EQ(players[1]->getLifeTotal(), before - 3);
}

TEST_F(EmptyManaPoolsStepTest, ManaBurnSkipsRetainedManaAndEmptyPools)
{
    startGame();
    game->setActivePhase(3);
    ASSERT_NE(put(players[0], "Test Burn"), nullptr);
    ASSERT_NE(put(players[0], "Test Keep Red"), nullptr);
    const int before = players[0]->getLifeTotal();
    game->setActivePhase(4); // empty pools: no life change
    EXPECT_EQ(players[0]->getLifeTotal(), before);

    ASSERT_EQ(incCounter(players[0], "g", 2), Response::RespOk);
    ASSERT_EQ(incCounter(players[0], "r", 1), Response::RespOk);
    game->setActivePhase(5);
    EXPECT_EQ(pool(players[0], "r"), 1) << "retained red stays";
    EXPECT_EQ(players[0]->getLifeTotal(), before - 2) << "only the emptied green costs life";
}

TEST_F(EmptyManaPoolsStepTest, ManaBurnLifeLossUndoesWithPoolEmptied)
{
    startGame();
    game->setActivePhase(3);
    ASSERT_NE(put(players[0], "Test Burn"), nullptr);
    ASSERT_EQ(incCounter(players[1], "g", 2), Response::RespOk);
    ASSERT_EQ(incCounter(players[1], "r", 1), Response::RespOk);
    const int before = players[1]->getLifeTotal();
    game->setActivePhase(4);
    ASSERT_EQ(players[1]->getLifeTotal(), before - 3);

    GameEventStorage undoGes;
    ASSERT_EQ(undoMana(players[1], undoGes), Response::RespOk);
    EXPECT_EQ(pool(players[1], "g"), 2);
    EXPECT_EQ(pool(players[1], "r"), 1);
    EXPECT_EQ(players[1]->getLifeTotal(), before);
}

TEST_F(EmptyManaPoolsStepTest, DoubledManaBurnUndoesInFull)
{
    // #1976: the burn record keeps what the loss really took, so a doubler's extra is given back too.
    startGame();
    game->setActivePhase(3);
    ASSERT_NE(put(players[0], "Test Burn"), nullptr);
    ASSERT_NE(put(players[0], "Test Bloodletter"), nullptr);
    game->setActivePlayer(players[0]->getPlayerId());
    ASSERT_EQ(incCounter(players[1], "g", 2), Response::RespOk);
    const int before = players[1]->getLifeTotal();
    game->setActivePhase(4);
    ASSERT_EQ(players[1]->getLifeTotal(), before - 4); // 2 mana burned, doubled

    GameEventStorage undoGes;
    ASSERT_EQ(undoMana(players[1], undoGes), Response::RespOk);
    EXPECT_EQ(pool(players[1], "g"), 2);
    EXPECT_EQ(players[1]->getLifeTotal(), before);
}

TEST_F(EmptyManaPoolsStepTest, ManaBurnWithExtraParamStaysManual)
{
    startGame();
    game->setActivePhase(3);
    ASSERT_NE(put(players[0], "Test Burn Bad"), nullptr);
    ASSERT_EQ(incCounter(players[1], "g", 2), Response::RespOk);
    const int before = players[1]->getLifeTotal();
    game->setActivePhase(4);
    EXPECT_EQ(pool(players[1], "g"), 2) << "unreadable ManaBurn leaves the pool alone";
    EXPECT_EQ(players[1]->getLifeTotal(), before);
}

TEST_F(EmptyManaPoolsStepTest, LoseManaReplacementConvertsUnspentManaToColorless)
{
    startGame();
    game->setActivePhase(3);
    ASSERT_NE(put(players[0], "Test Lose Colorless"), nullptr);
    ASSERT_EQ(incCounter(players[0], "r", 2), Response::RespOk);
    ASSERT_EQ(incCounter(players[0], "g", 1), Response::RespOk);
    ASSERT_EQ(incCounter(players[1], "u", 2), Response::RespOk);

    game->setActivePhase(4);
    EXPECT_EQ(pool(players[0], "x"), 3);
    EXPECT_EQ(totalPool(players[0]), 3);
    EXPECT_EQ(pool(players[0], "r"), 0);
    EXPECT_EQ(totalPool(players[1]), 0) << "ValidPlayer$ You covers only the converter's controller";
}

TEST_F(EmptyManaPoolsStepTest, LoseManaReplacementConvertsUnspentManaToBlack)
{
    startGame();
    game->setActivePhase(3);
    ASSERT_NE(put(players[0], "Test Lose Black"), nullptr);
    ASSERT_EQ(incCounter(players[0], "g", 2), Response::RespOk);

    game->setActivePhase(4);
    EXPECT_EQ(pool(players[0], "b"), 2);
    EXPECT_EQ(pool(players[0], "g"), 0);
}

TEST_F(EmptyManaPoolsStepTest, SeveralLoseManaReplacementsRecordAGapWithoutThePlayersName)
{
    startGame();
    game->setActivePhase(3);
    ASSERT_NE(put(players[0], "Test Lose Colorless"), nullptr);
    ASSERT_NE(put(players[0], "Test Lose Black"), nullptr);
    ASSERT_EQ(incCounter(players[0], "g", 2), Response::RespOk);

    game->setActivePhase(4);
    EXPECT_EQ(pool(players[0], "g"), 2) << "the player chooses, so the mana stays";
    int found = 0;
    const auto gaps = game->gapRecorder().snapshot().gaps;
    for (const gaplog::GapRecord &gap : gaps) {
        if (gap.code == QLatin1String("manual:lose-mana")) {
            ++found;
            // A record always names a card: the conflicting replacement, never the player.
            EXPECT_TRUE(gap.card == QLatin1String("Test Lose Colorless") ||
                        gap.card == QLatin1String("Test Lose Black"))
                << gap.card.toStdString();
        }
    }
    EXPECT_EQ(found, 1);
}

TEST_F(EmptyManaPoolsStepTest, LoseManaReplacementReadsReplacementResult)
{
    startGame();
    game->setActivePhase(3);
    ASSERT_NE(put(players[0], "Test Lose Colorless Replaced"), nullptr);
    ASSERT_EQ(incCounter(players[0], "r", 2), Response::RespOk);

    game->setActivePhase(4);
    EXPECT_EQ(pool(players[0], "x"), 2) << "ReplacementResult$ Replaced is not a reason to leave it manual";
    EXPECT_EQ(pool(players[0], "r"), 0);
}

TEST_F(EmptyManaPoolsStepTest, LoseManaConversionMovesRestrictedManaAndUndoesExactly)
{
    startGame();
    game->setActivePhase(3);
    ASSERT_NE(put(players[0], "Test Lose Colorless"), nullptr);
    Server_Card *forest = put(players[0], "Forest");
    Server_Card *restricted = put(players[0], "Test Creature Land");
    ASSERT_EQ(tap(players[0], forest), Response::RespOk);
    ASSERT_EQ(tap(players[0], restricted), Response::RespOk);
    const int g = rules::ManaPool::indexOf(QLatin1Char('G'));
    const int c = rules::ManaPool::indexOf(QLatin1Char('C'));
    ASSERT_EQ(pool(players[0], "g"), 2);
    ASSERT_EQ(players[0]->restrictedMana().total(g), 1);

    game->setActivePhase(4);
    EXPECT_EQ(pool(players[0], "g"), 0);
    EXPECT_EQ(pool(players[0], "x"), 2);
    EXPECT_EQ(players[0]->restrictedMana().total(g), 0);
    EXPECT_EQ(players[0]->restrictedMana().total(c), 1) << "the converted lot stays restricted";

    GameEventStorage undoEmpty;
    ASSERT_EQ(undoMana(players[0], undoEmpty), Response::RespOk);
    EXPECT_EQ(pool(players[0], "g"), 2);
    EXPECT_EQ(pool(players[0], "x"), 0);
    EXPECT_EQ(players[0]->restrictedMana().total(g), 1);
    EXPECT_EQ(players[0]->restrictedMana().total(c), 0);
}

TEST_F(EmptyManaPoolsStepTest, LoseManaConversionCausesNoManaBurn)
{
    startGame();
    game->setActivePhase(3);
    ASSERT_NE(put(players[0], "Test Burn"), nullptr);
    ASSERT_NE(put(players[0], "Test Lose Colorless"), nullptr);
    const int before = players[0]->getLifeTotal();
    ASSERT_EQ(incCounter(players[0], "g", 2), Response::RespOk);

    game->setActivePhase(4);
    EXPECT_EQ(pool(players[0], "x"), 2);
    EXPECT_EQ(players[0]->getLifeTotal(), before) << "converted mana is not lost, so it does not burn";
}

} // namespace
