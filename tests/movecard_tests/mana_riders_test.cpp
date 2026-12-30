/** @file mana_riders_test.cpp
 *  @brief W19-1: Mana ability riders and restricted spend riders.
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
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
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/response_tap_for_mana.pb.h>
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
    {"bear", "Name:Test Bear\nManaCost:W U\nTypes:Creature Bear\nPT:2/2\n"},
    {"walker", "Name:Test Walker\nManaCost:W U\nTypes:Planeswalker Test\nLoyalty:3\n"},
    {"marsh",
     "Name:Test Marsh\nTypes:Land\n"
     "A:AB$ Mana | Cost$ T | Produced$ C\n"
     "A:AB$ Mana | Cost$ T | Produced$ Combo B R | SubAbility$ DBStayTapped\n"
     "SVar:DBStayTapped:DB$ Effect | ReplacementEffects$ DontUntap | RememberObjects$ Self | "
     "ExileOnMoved$ Battlefield | Duration$ UntilTheEndOfYourNextUntap\n"
     "SVar:DontUntap:Event$ Untap | ValidCard$ Card.IsRemembered | ValidStepTurnToController$ Player.Activator | "
     "Layer$ CantHappen | Description$ EFFECTSOURCE doesn't untap during your next untap step.\n"},
    {"battery", "Name:Test Battery\nManaCost:4\nTypes:Artifact\n"
                "A:AB$ PutCounter | Cost$ 2 T | CounterType$ CHARGE | CounterNum$ 1\n"
                "A:AB$ Mana | Cost$ T SubCounter<X/CHARGE> | Produced$ B | SubAbility$ DBMana\n"
                "SVar:DBMana:DB$ Mana | Produced$ B | Amount$ X\n"
                "SVar:X:Count$xPaid\n"},
    {"temple", "Name:Test Temple\nTypes:Land\n"
               "A:AB$ Mana | Cost$ T | Produced$ U | SubAbility$ DBSub\n"
               "SVar:DBSub:DB$ RemoveCounter | Defined$ Self | CounterType$ TIME | CounterNum$ 1\n"},
    {"agent", "Name:Test Agent\nManaCost:1 G W U\nTypes:Creature\nPT:4/4\n"
              "A:AB$ Mana | Cost$ T | Produced$ C | SubAbility$ DBImm\n"
              "SVar:DBImm:DB$ ImmediateTrigger | Execute$ TrigMill\n"
              "SVar:TrigMill:DB$ Mill | NumCards$ 2\n"},
    {"miller", "Name:Test Miller\nManaCost:2\nTypes:Artifact\n"
               "A:AB$ Mana | Cost$ T | Produced$ C | SubAbility$ DBMill\n"
               "SVar:DBMill:DB$ Mill | NumCards$ 2\n"},
    {"vessel", "Name:Test Vessel\nManaCost:4\nTypes:Artifact\n"
               "A:AB$ Mana | Cost$ T | Amount$ 2 | Produced$ Combo AnyDifferent\n"},
    {"beacon",
     "Name:Test Beacon\nTypes:Land\n"
     "A:AB$ Mana | Cost$ T | Produced$ C\n"
     "A:AB$ Mana | Cost$ 1 T | Produced$ Combo AnyDifferent | Amount$ 2 | RestrictValid$ Spell.Planeswalker\n"},
    {"twinbloom", "Name:Test Twinbloom\nManaCost:2\nTypes:Artifact\n"
                  "A:AB$ Mana | Cost$ T | Produced$ Combo G W | Each$ 2\n"},
    {"cube", "Name:Test Cube\nManaCost:2\nTypes:Artifact\n"
             "A:AB$ Mana | Cost$ 3 T | Produced$ Special DoubleManaInPool\n"},
    {"bazaar", "Name:Test Bazaar\nTypes:Land\n"
               "A:AB$ Mana | Cost$ T | Produced$ Chosen | SubAbility$ Reroll\n"
               "SVar:Reroll:DB$ ChooseColor | Random$ True\n"},
    {"ziggurat", "Name:Test Ziggurat\nTypes:Land\n"
                 "A:AB$ Mana | Cost$ T | Produced$ U | RestrictValid$ Spell.Creature\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Bear", "Test Walker", "Test Marsh", "Test Battery", "Test Temple", "Test Agent", "Test Miller",
          "Test Vessel", "Test Twinbloom", "Test Beacon", "Test Cube", "Test Ziggurat", "Test Bazaar"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ManaRidersTest : public ::testing::Test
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

    static int pool(Server_Player *player, const QString &counterName)
    {
        for (const Server_Counter *c : player->getCounters()) {
            if (c->getName() == counterName) {
                return c->getCount();
            }
        }
        return -1;
    }

    struct Tapped
    {
        Response::ResponseCode code = Response::RespOk;
        Response_TapForMana response;
        bool hasResponse = false;
    };

    static Tapped tap(Server_Player *player,
                      const Server_Card *card,
                      GameEventStorage &ges,
                      int ability = 0,
                      const QStringList &choice = {})
    {
        Command_TapForMana cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        cmd.set_ability_index(ability);
        for (const QString &c : choice) {
            cmd.add_choice(c.toStdString());
        }
        ResponseContainer rc(0);
        Tapped result;
        result.code = player->cmdTapForMana(cmd, rc, ges);
        if (auto *re = dynamic_cast<Response_TapForMana *>(rc.getResponseExtension())) {
            result.response = *re;
            result.hasResponse = true;
        }
        return result;
    }

    static Response::ResponseCode undoMana(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoMana cmd;
        ResponseContainer rc(0);
        return player->cmdUndoMana(cmd, rc, ges);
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

    static Response_PayCost pay(Server_Player *player, Server_Card *spell, GameEventStorage &ges)
    {
        Command_PayCost cmd;
        cmd.set_card_id(spell->getId());
        cmd.set_understands_restriction_refusal(true);
        ResponseContainer rc(0);
        EXPECT_EQ(player->cmdPayCost(cmd, rc, ges), Response::RespOk);
        auto *re = dynamic_cast<Response_PayCost *>(rc.getResponseExtension());
        EXPECT_NE(re, nullptr);
        return re ? *re : Response_PayCost{};
    }
};

TEST_F(ManaRidersTest, DontUntapRiderHoldsThroughControllersNextUntapAndUndoes)
{
    startGame();
    game->setActivePlayer(players[0]->getPlayerId());
    Server_Card *marsh = put(players[0], "Test Marsh");

    // checkAny offers {C}, {B}, and {R}; auto-payer offers only {C}.
    GameEventStorage ask;
    const Tapped asked = tap(players[0], marsh, ask, -1);
    ASSERT_EQ(asked.code, Response::RespOk);
    EXPECT_TRUE(asked.response.needs_choice());
    ASSERT_EQ(asked.response.options_size(), 3);
    const QList<ManaSource> autoSources = ManaTapper(game, players[0], server.library).sources();
    ASSERT_EQ(autoSources.size(), 1);
    EXPECT_EQ(autoSources[0].abilityIndex, 0);

    // Tap for {B} with the doesn't-untap rider and undo.
    GameEventStorage ges;
    ASSERT_EQ(tap(players[0], marsh, ges, 1, {"B"}).code, Response::RespOk);
    EXPECT_TRUE(marsh->getTapped());
    EXPECT_TRUE(marsh->getExerted());
    EXPECT_EQ(pool(players[0], "b"), 1);

    GameEventStorage undone;
    ASSERT_EQ(undoMana(players[0], undone), Response::RespOk);
    EXPECT_FALSE(marsh->getTapped());
    EXPECT_FALSE(marsh->getExerted());
    EXPECT_EQ(pool(players[0], "b"), 0);

    // If already exerted before tapping, undo leaves the earlier exert intact.
    marsh->setExerted(true);
    GameEventStorage exertedGes;
    ASSERT_EQ(tap(players[0], marsh, exertedGes, 1, {"B"}).code, Response::RespOk);
    GameEventStorage exertedUndo;
    ASSERT_EQ(undoMana(players[0], exertedUndo), Response::RespOk);
    EXPECT_TRUE(marsh->getExerted());
    marsh->setExerted(false);

    // Tap again and step through turns: opponent's untap preserves the hold; controller's untap spends it.
    GameEventStorage ges2;
    ASSERT_EQ(tap(players[0], marsh, ges2, 1, {"R"}).code, Response::RespOk);
    EXPECT_EQ(pool(players[0], "r"), 1);
    game->setActivePlayer(players[1]->getPlayerId());
    EXPECT_TRUE(marsh->getExerted());
    EXPECT_FALSE(marsh->getDoesntUntap());
    game->setActivePlayer(players[0]->getPlayerId());
    EXPECT_FALSE(marsh->getExerted());
    EXPECT_TRUE(marsh->getDoesntUntap());
    game->setActivePlayer(players[1]->getPlayerId());
    EXPECT_FALSE(marsh->getDoesntUntap());
}

TEST_F(ManaRidersTest, ManaBatteryZeroAndPositiveCountersAndUndoSymmetry)
{
    startGame();
    Server_Card *battery = put(players[0], "Test Battery");
    EXPECT_TRUE(ManaTapper(game, players[0], server.library).sources().isEmpty());

    // 0 counters: adds 1 base mana without asking; undo takes it back.
    GameEventStorage zeroTap;
    ASSERT_EQ(tap(players[0], battery, zeroTap, 0).code, Response::RespOk);
    EXPECT_TRUE(battery->getTapped());
    EXPECT_EQ(pool(players[0], "b"), 1);
    GameEventStorage zeroUndo;
    ASSERT_EQ(undoMana(players[0], zeroUndo), Response::RespOk);
    EXPECT_FALSE(battery->getTapped());
    EXPECT_EQ(pool(players[0], "b"), 0);

    // 3 counters: asks when no choice given, rejects out-of-range, supports 0 or N, undoes cleanly.
    battery->setCounterByType(QStringLiteral("CHARGE"), 3, nullptr);
    GameEventStorage ask;
    const Tapped asked = tap(players[0], battery, ask, 0);
    EXPECT_TRUE(asked.response.needs_choice());
    EXPECT_FALSE(battery->getTapped());

    GameEventStorage tooHigh;
    EXPECT_EQ(tap(players[0], battery, tooHigh, 0, {"4"}).code, Response::RespContextError);
    EXPECT_FALSE(battery->getTapped());
    EXPECT_EQ(battery->getCounters().value(battery->counterIdForType(QStringLiteral("CHARGE")), 0), 3);

    GameEventStorage pickZero;
    ASSERT_EQ(tap(players[0], battery, pickZero, 0, {"0"}).code, Response::RespOk);
    EXPECT_EQ(pool(players[0], "b"), 1);
    EXPECT_EQ(battery->getCounters().value(battery->counterIdForType(QStringLiteral("CHARGE")), 0), 3);
    GameEventStorage undoZeroPick;
    ASSERT_EQ(undoMana(players[0], undoZeroPick), Response::RespOk);
    EXPECT_EQ(pool(players[0], "b"), 0);
    EXPECT_EQ(battery->getCounters().value(battery->counterIdForType(QStringLiteral("CHARGE")), 0), 3);

    GameEventStorage pickTwo;
    ASSERT_EQ(tap(players[0], battery, pickTwo, 0, {"2"}).code, Response::RespOk);
    EXPECT_EQ(pool(players[0], "b"), 3);
    EXPECT_EQ(battery->getCounters().value(battery->counterIdForType(QStringLiteral("CHARGE")), 0), 1);
    GameEventStorage undoTwo;
    ASSERT_EQ(undoMana(players[0], undoTwo), Response::RespOk);
    EXPECT_FALSE(battery->getTapped());
    EXPECT_EQ(pool(players[0], "b"), 0);
    EXPECT_EQ(battery->getCounters().value(battery->counterIdForType(QStringLiteral("CHARGE")), 0), 3);

    // One colour letter takes all remaining counters + base mana.
    GameEventStorage pickAll;
    ASSERT_EQ(tap(players[0], battery, pickAll, 0, {"B"}).code, Response::RespOk);
    EXPECT_EQ(pool(players[0], "b"), 4);
    EXPECT_EQ(battery->getCounters().value(battery->counterIdForType(QStringLiteral("CHARGE")), 0), 0);
    GameEventStorage undoAll;
    ASSERT_EQ(undoMana(players[0], undoAll), Response::RespOk);
    EXPECT_EQ(pool(players[0], "b"), 0);
    EXPECT_EQ(battery->getCounters().value(battery->counterIdForType(QStringLiteral("CHARGE")), 0), 3);
}

TEST_F(ManaRidersTest, RemoveCounterImmediateTriggerAndMillRidersUndoCleanly)
{
    startGame();
    Server_Card *temple = put(players[0], "Test Temple");
    temple->setCounterByType(QStringLiteral("TIME"), 2, nullptr);
    GameEventStorage templeGes;
    ASSERT_EQ(tap(players[0], temple, templeGes, 0).code, Response::RespOk);
    EXPECT_EQ(pool(players[0], "u"), 1);
    EXPECT_EQ(temple->getCounters().value(temple->counterIdForType(QStringLiteral("TIME")), 0), 1);
    GameEventStorage templeUndo;
    ASSERT_EQ(undoMana(players[0], templeUndo), Response::RespOk);
    EXPECT_EQ(pool(players[0], "u"), 0);
    EXPECT_EQ(temple->getCounters().value(temple->counterIdForType(QStringLiteral("TIME")), 0), 2);

    // ImmediateTrigger rider puts reflexive trigger on the stack; undoMana withdraws it.
    Server_Card *agent = put(players[0], "Test Agent");
    agent->setSummoningSick(false);
    ASSERT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 0);
    GameEventStorage agentGes;
    ASSERT_EQ(tap(players[0], agent, agentGes, 0).code, Response::RespOk);
    EXPECT_EQ(pool(players[0], "x"), 1);
    EXPECT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 1);
    GameEventStorage agentUndo;
    ASSERT_EQ(undoMana(players[0], agentUndo), Response::RespOk);
    EXPECT_EQ(pool(players[0], "x"), 0);
    EXPECT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 0);

    // Direct Mill rider mills and undoMana restores milled cards to library.
    Server_Card *miller = put(players[0], "Test Miller");
    const int deckBefore = zone(players[0], ZoneNames::DECK)->getCards().size();
    const int graveBefore = zone(players[0], ZoneNames::GRAVE)->getCards().size();
    GameEventStorage millerGes;
    ASSERT_EQ(tap(players[0], miller, millerGes, 0).code, Response::RespOk);
    EXPECT_EQ(pool(players[0], "x"), 1);
    EXPECT_EQ(zone(players[0], ZoneNames::DECK)->getCards().size(), deckBefore - 2);
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), graveBefore + 2);
    GameEventStorage millerUndo;
    ASSERT_EQ(undoMana(players[0], millerUndo), Response::RespOk);
    EXPECT_EQ(pool(players[0], "x"), 0);
    EXPECT_EQ(zone(players[0], ZoneNames::DECK)->getCards().size(), deckBefore);
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), graveBefore);
}

TEST_F(ManaRidersTest, RandomColorRerollRiderAddsTheChosenColorThenRedrawsAndUndoes)
{
    startGame();
    Server_Card *bazaar = put(players[0], "Test Bazaar");
    bazaar->setChosenColor(QStringLiteral("Green"));
    GameEventStorage ges;
    ASSERT_EQ(tap(players[0], bazaar, ges, 0).code, Response::RespOk);
    EXPECT_EQ(pool(players[0], "g"), 1);                          // the colour chosen before the tap
    EXPECT_NE(bazaar->getChosenColor(), QStringLiteral("Green")); // then the game rolled a new one (QuietRng: first)
    GameEventStorage undo;
    ASSERT_EQ(undoMana(players[0], undo), Response::RespOk);
    EXPECT_EQ(pool(players[0], "g"), 0);
    EXPECT_EQ(bazaar->getChosenColor(), QStringLiteral("Green"));
}

TEST_F(ManaRidersTest, ComboEachIsOneColourForAllTheMana)
{
    startGame();
    Server_Card *bloom = put(players[0], "Test Twinbloom");
    // The auto-payer would pick each mana's colour freely, so it never spends this source.
    EXPECT_TRUE(ManaTapper(game, players[0], server.library).sources().isEmpty());

    GameEventStorage mixed;
    EXPECT_EQ(tap(players[0], bloom, mixed, 0, {"G", "W"}).code, Response::RespContextError);
    EXPECT_FALSE(bloom->getTapped());

    GameEventStorage good;
    ASSERT_EQ(tap(players[0], bloom, good, 0, {"W", "W"}).code, Response::RespOk);
    EXPECT_EQ(pool(players[0], "w"), 2);
    EXPECT_EQ(pool(players[0], "g"), 0);
}

TEST_F(ManaRidersTest, ComboAnyDifferentRequiresDistinctColorsAndTracksRestrictions)
{
    startGame();
    Server_Card *vessel = put(players[0], "Test Vessel");
    EXPECT_TRUE(ManaTapper(game, players[0], server.library).sources().isEmpty());

    GameEventStorage badSingle;
    EXPECT_EQ(tap(players[0], vessel, badSingle, 0, {"R"}).code, Response::RespContextError);
    EXPECT_FALSE(vessel->getTapped());

    GameEventStorage badSame;
    EXPECT_EQ(tap(players[0], vessel, badSame, 0, {"R", "R"}).code, Response::RespContextError);
    EXPECT_FALSE(vessel->getTapped());

    GameEventStorage good;
    ASSERT_EQ(tap(players[0], vessel, good, 0, {"W", "U"}).code, Response::RespOk);
    EXPECT_EQ(pool(players[0], "w"), 1);
    EXPECT_EQ(pool(players[0], "u"), 1);
    GameEventStorage undone;
    ASSERT_EQ(undoMana(players[0], undone), Response::RespOk);
    EXPECT_EQ(pool(players[0], "w"), 0);
    EXPECT_EQ(pool(players[0], "u"), 0);

    // Restricted Combo AnyDifferent: feeds {C} to pay {1}, creates restricted lots enforced by CostPayer.
    game->setActivePlayer(players[0]->getPlayerId());
    game->setActivePhase(3); // main phase so sorcery-speed spells on the stack can be paid
    Server_Card *beacon = put(players[0], "Test Beacon");
    Server_Card *marsh = put(players[0], "Test Marsh");
    GameEventStorage tapC;
    ASSERT_EQ(tap(players[0], marsh, tapC, 0).code, Response::RespOk); // +1 C
    GameEventStorage tapBeacon;
    ASSERT_EQ(tap(players[0], beacon, tapBeacon, 1, {"W", "U"}).code, Response::RespOk);
    EXPECT_EQ(pool(players[0], "x"), 0);
    EXPECT_EQ(pool(players[0], "w"), 1);
    EXPECT_EQ(pool(players[0], "u"), 1);

    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::STACK);
    GameEventStorage payBearGes;
    const Response_PayCost bearPay = pay(players[0], bear, payBearGes);
    EXPECT_FALSE(bearPay.paid());
    EXPECT_FALSE(bearPay.restriction_refusals().empty());

    CardToMove moveBear;
    moveBear.set_card_id(bear->getId());
    GameEventStorage clearStackGes;
    ASSERT_EQ(players[0]->moveCard(clearStackGes, zone(players[0], ZoneNames::STACK), {&moveBear},
                                   zone(players[0], ZoneNames::HAND), 0, 0),
              Response::RespOk);

    Server_Card *walker = put(players[0], "Test Walker", ZoneNames::STACK);
    GameEventStorage payWalkerGes;
    const Response_PayCost walkerPay = pay(players[0], walker, payWalkerGes);
    EXPECT_TRUE(walkerPay.paid());
}

TEST_F(ManaRidersTest, DoubleManaInPoolPaysCostDoublesRemainingAndUndoes)
{
    startGame();
    Server_Card *cube = put(players[0], "Test Cube");
    Server_Card *ziggurat = put(players[0], "Test Ziggurat");
    Server_Card *f1 = put(players[0], "Forest");
    Server_Card *f2 = put(players[0], "Forest");
    Server_Card *f3 = put(players[0], "Forest");
    Server_Card *f4 = put(players[0], "Forest");
    for (Server_Card *card : {f1, f2, f3, f4, ziggurat}) {
        GameEventStorage ges;
        ASSERT_EQ(tap(players[0], card, ges, 0).code, Response::RespOk);
    }
    EXPECT_EQ(pool(players[0], "g"), 4);
    EXPECT_EQ(pool(players[0], "u"), 1); // restricted to Spell.Creature

    // {3} takes 3 free {G}, leaving 1 {G} and 1 restricted {U}; doubling adds 1 {G} and 1 free {U}.
    GameEventStorage doubleGes;
    ASSERT_EQ(tap(players[0], cube, doubleGes, 0).code, Response::RespOk);
    EXPECT_EQ(pool(players[0], "g"), 2);
    EXPECT_EQ(pool(players[0], "u"), 2);
    EXPECT_EQ(players[0]->restrictedMana().total(rules::ManaPool::indexOf(QLatin1Char('U'))), 1);

    GameEventStorage undoGes;
    ASSERT_EQ(undoMana(players[0], undoGes), Response::RespOk);
    EXPECT_FALSE(cube->getTapped());
    EXPECT_EQ(pool(players[0], "g"), 4);
    EXPECT_EQ(pool(players[0], "u"), 1);
    EXPECT_EQ(players[0]->restrictedMana().total(rules::ManaPool::indexOf(QLatin1Char('U'))), 1);
}

TEST_F(ManaRidersTest, AutomationOffRefusesManaRiders)
{
    startGame(false, false);
    for (const char *name : {"Test Marsh", "Test Battery", "Test Vessel", "Test Cube"}) {
        Server_Card *card = put(players[0], QString::fromLatin1(name));
        GameEventStorage ges;
        EXPECT_EQ(tap(players[0], card, ges, 0).code, Response::RespFunctionNotAllowed) << name;
        EXPECT_FALSE(card->getTapped()) << name;
    }
}

} // namespace
