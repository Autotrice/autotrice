/** @file activation_word_gate_test.cpp
 *  @brief An activated ability's `PlayerTurn$ True`, `OpponentTurn$ True` and `Activation$ Threshold|Delirium|
 *         Hellbent|Metalcraft` read as a StaticCondition gate the server enforces on activation; a line whose gate
 *         does not fully parse stays refused (the server would skip it).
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

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_designation.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/mana_ability.h>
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
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"land", "Name:Test Land\nTypes:Land\n"},
    {"gem", "Name:Test Gem\nManaCost:1\nTypes:Artifact\n"},
    {"bolt", "Name:Test Bolt\nManaCost:R\nTypes:Instant\n"},
    {"turn", "Name:Test Turn Draw\nTypes:Land\nA:AB$ Draw | Cost$ 2 | PlayerTurn$ True | NumCards$ 1\n"},
    {"foe", "Name:Test Foe Draw\nTypes:Land\nA:AB$ Draw | Cost$ 2 | OpponentTurn$ True | NumCards$ 1\n"},
    {"threshold", "Name:Test Threshold Draw\nTypes:Land\nA:AB$ Draw | Cost$ 2 | Activation$ Threshold | NumCards$ 1\n"},
    {"hellbent", "Name:Test Hellbent Draw\nTypes:Land\nA:AB$ Draw | Cost$ 2 | Activation$ Hellbent | NumCards$ 1\n"},
    {"metal", "Name:Test Metal Draw\nTypes:Land\nA:AB$ Draw | Cost$ 2 | Activation$ Metalcraft | NumCards$ 1\n"},
    {"delirium", "Name:Test Delirium Draw\nTypes:Land\nA:AB$ Draw | Cost$ 2 | Activation$ Delirium | NumCards$ 1\n"},
    {"grave", "Name:Test Grave Draw\nTypes:Land\n"
              "A:AB$ Draw | Cost$ 2 | ActivationZone$ Graveyard | Activation$ Threshold | NumCards$ 1\n"},
    {"limit", "Name:Test Limit Draw\nTypes:Land\n"
              "A:AB$ Draw | Cost$ 2 | PlayerTurn$ True | ActivationLimit$ 1 | NumCards$ 1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 24; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 3; ++i) {
        deck.addCard("Test Gem", "main");
    }
    for (const char *name :
         {"Test Land", "Test Bolt", "Test Turn Draw", "Test Foe Draw", "Test Threshold Draw", "Test Hellbent Draw",
          "Test Metal Draw", "Test Delirium Draw", "Test Grave Draw", "Test Limit Draw"}) {
        deck.addCard(name, "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ActivationWordGateTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
        }
        server.library.addTokenScript("w_1_1_cat", "Name:Cat Token\nManaCost:no cost\nColors:white\n"
                                                   "Types:Creature Cat\nPT:1/1\nOracle:\n");
        for (int i = 0; i < 2; ++i) {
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
                          .maxPlayers = 2,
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
        for (int i = 0; i < 2; ++i) {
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

    Server_Card *put(Server_Player *player, const QString &name, const char *to)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *dest = player->getZones().value(to);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                const QList<Server_Card *> before = dest->getCards();
                CardToMove move;
                move.set_card_id(i);
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, dest, 0, 0), Response::RespOk);
                game->offerTriggers(ges);
                game->recomputeStatics(ges);
                for (Server_Card *moved : dest->getCards()) {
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
        return static_cast<int>(player->getZones().value(zone)->getCards().size());
    }

    static Response::ResponseCode
    activate(Server_Player *player, Server_Card *source, int abilityIndex = 0, const char *zone = ZoneNames::TABLE)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(source->getId());
        cmd.set_zone(zone);
        cmd.set_ability_index(abilityIndex);
        cmd.set_pay_cost(false);
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdActivateAbility(cmd, rc, ges);
    }
};

// --- rules side: which lines count as supported ---------------------------------------------------------------

rules::FaceSupport supportOf(const char *text)
{
    const rules::CardScript script = rules::CardScript::parse(QString::fromUtf8(text));
    return rules::checkSupport(script.faces.first());
}

bool abilitySupported(const char *text)
{
    const rules::FaceSupport support = supportOf(text);
    return !support.abilities.isEmpty() && support.abilities.first().supported;
}

TEST(ActivationWordGateSupport, TurnAndWordKeysAreSupportedOnActivatedAbilities)
{
    EXPECT_TRUE(abilitySupported("Name:A\nTypes:Land\nA:AB$ Draw | Cost$ 2 | PlayerTurn$ True | NumCards$ 1\n"));
    EXPECT_TRUE(abilitySupported("Name:A\nTypes:Land\nA:AB$ Draw | Cost$ 2 | OpponentTurn$ True | NumCards$ 1\n"));
    for (const char *word : {"Threshold", "Delirium", "Hellbent", "Metalcraft"}) {
        const QByteArray text =
            QByteArray("Name:A\nTypes:Land\nA:AB$ Draw | Cost$ 2 | Activation$ ") + word + " | NumCards$ 1\n";
        EXPECT_TRUE(abilitySupported(text.constData())) << word;
    }
    EXPECT_TRUE(abilitySupported(
        "Name:A\nTypes:Land\nA:AB$ Draw | Cost$ 2 | PlayerTurn$ True | ActivationLimit$ 1 | NumCards$ 1\n"));
}

TEST(ActivationWordGateSupport, LinesWhoseGateDoesNotFullyParseStayRefused)
{
    // t6-gate-activation-restrictions-b: an activation key with an interpreted value never blocks a
    // registered family; the gate is still what the server measures, and it skips a gate it can't hold
    // (the resolver's ConditionCheckSVar$, or two named conditions). What stays refused is a value this
    // engine cannot interpret, or two turn words one gate cannot hold together.
    EXPECT_TRUE(abilitySupported("Name:A\nTypes:Land\nA:AB$ Draw | Cost$ 2 | NumCards$ 1 | ConditionCheckSVar$ X | "
                                 "ConditionSVarCompare$ GE3 | PlayerTurn$ True\nSVar:X:Count$xPaid\n"));
    EXPECT_TRUE(abilitySupported("Name:A\nTypes:Land\nA:AB$ Draw | Cost$ 2 | NumCards$ 1 | ConditionCheckSVar$ X | "
                                 "ConditionSVarCompare$ GE3 | Activation$ Threshold\nSVar:X:Count$xPaid\n"));
    EXPECT_TRUE(abilitySupported(
        "Name:A\nTypes:Land\nA:AB$ Draw | Cost$ 2 | PlayerTurn$ True | Activation$ Threshold | NumCards$ 1\n"));
    EXPECT_FALSE(abilitySupported(
        "Name:A\nTypes:Land\nA:AB$ Draw | Cost$ 2 | PlayerTurn$ True | OpponentTurn$ True | NumCards$ 1\n"));
    // A word the gate does not know, or a value other than True.
    EXPECT_FALSE(abilitySupported("Name:A\nTypes:Land\nA:AB$ Draw | Cost$ 2 | Activation$ Bogus | NumCards$ 1\n"));
    EXPECT_FALSE(abilitySupported("Name:A\nTypes:Land\nA:AB$ Draw | Cost$ 2 | PlayerTurn$ False | NumCards$ 1\n"));
}

TEST(ActivationWordGateSupport, SpellsAndGrantedLinesDoNotBecomeSupported)
{
    // A spell is cast, not activated: its turn word is cast timing, not an effect restriction.
    EXPECT_TRUE(abilitySupported("Name:A\nTypes:Sorcery\nA:SP$ Draw | Cost$ 2 | PlayerTurn$ True | NumCards$ 1\n"));
    EXPECT_FALSE(
        abilitySupported("Name:A\nTypes:Sorcery\nA:SP$ Draw | Cost$ 2 | Activation$ Threshold | NumCards$ 1\n"));
    // Granted and animated lines read ActivationRestriction, which keeps naming these keys.
    for (const char *line : {"AB$ Draw | Cost$ 2 | PlayerTurn$ True | NumCards$ 1",
                             "AB$ Draw | Cost$ 2 | OpponentTurn$ True | NumCards$ 1"}) {
        EXPECT_FALSE(
            rules::ActivationRestriction::parse(rules::ScriptAbility::parse(QString::fromUtf8(line))).reasons.isEmpty())
            << line;
    }
    EXPECT_FALSE(rules::ActivationRestriction::parse(
                     rules::ScriptAbility::parse(QStringLiteral("AB$ Draw | Cost$ 2 | Activation$ Threshold")))
                     .reasons.isEmpty());
}

TEST(ActivationWordGateSupport, ManaLineWithPlayerTurnIsGated)
{
    const rules::CardScript script = rules::CardScript::parse(
        QStringLiteral("Name:A\nTypes:Artifact\nA:AB$ Mana | Cost$ T | Produced$ G | PlayerTurn$ True\n"));
    const QList<rules::ManaAbility> mana = rules::manaAbilities(script.faces.first());
    ASSERT_EQ(mana.size(), 1);
    EXPECT_TRUE(mana.first().unsupported.isEmpty());
    EXPECT_TRUE(mana.first().condition.conditional);
    EXPECT_EQ(mana.first().condition.named, QStringLiteral("PlayerTurn"));
    const rules::CardScript foe = rules::CardScript::parse(
        QStringLiteral("Name:A\nTypes:Artifact\nA:AB$ Mana | Cost$ T | Produced$ G | OpponentTurn$ True\n"));
    EXPECT_EQ(rules::manaAbilities(foe.faces.first()).first().condition.named, QStringLiteral("NotPlayerTurn"));
}

// --- server side: the gate is enforced -------------------------------------------------------------------------

TEST_F(ActivationWordGateTest, PlayerTurnRefusedOnOpponentsTurnAllowedOnYours)
{
    startGame();
    Server_Card *card = put(players[0], "Test Turn Draw", ZoneNames::TABLE);
    ASSERT_NE(card, nullptr);
    game->setActivePlayer(1);
    EXPECT_EQ(activate(players[0], card), Response::RespContextError);
    EXPECT_EQ(count(players[0], ZoneNames::STACK), 0);
    game->setActivePlayer(0);
    EXPECT_EQ(activate(players[0], card), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::STACK), 1);
}

TEST_F(ActivationWordGateTest, OpponentTurnRefusedOnYoursAllowedOnTheirs)
{
    startGame();
    Server_Card *card = put(players[0], "Test Foe Draw", ZoneNames::TABLE);
    ASSERT_NE(card, nullptr);
    game->setActivePlayer(0);
    EXPECT_EQ(activate(players[0], card), Response::RespContextError);
    game->setActivePlayer(1);
    EXPECT_EQ(activate(players[0], card), Response::RespOk);
}

TEST_F(ActivationWordGateTest, ThresholdAtSixAndSevenCardsInTheGraveyard)
{
    startGame();
    Server_Card *card = put(players[0], "Test Threshold Draw", ZoneNames::TABLE);
    ASSERT_NE(card, nullptr);
    for (int i = 0; i < 6; ++i) {
        put(players[0], "Test Bear", ZoneNames::GRAVE);
    }
    EXPECT_EQ(activate(players[0], card), Response::RespContextError);
    put(players[0], "Test Bear", ZoneNames::GRAVE);
    EXPECT_EQ(activate(players[0], card), Response::RespOk);
}

TEST_F(ActivationWordGateTest, HellbentNeedsAnEmptyHand)
{
    startGame();
    Server_Card *card = put(players[0], "Test Hellbent Draw", ZoneNames::TABLE);
    ASSERT_NE(card, nullptr);
    put(players[0], "Test Bear", ZoneNames::HAND);
    ASSERT_GT(count(players[0], ZoneNames::HAND), 0);
    EXPECT_EQ(activate(players[0], card), Response::RespContextError);
    while (count(players[0], ZoneNames::HAND) > 0) {
        Server_CardZone *hand = players[0]->getZones().value(ZoneNames::HAND);
        CardToMove move;
        move.set_card_id(hand->getCards().first()->getId());
        GameEventStorage ges;
        ASSERT_EQ(players[0]->moveCard(ges, hand, {&move}, players[0]->getZones().value(ZoneNames::EXILE), 0, 0),
                  Response::RespOk);
    }
    EXPECT_EQ(activate(players[0], card), Response::RespOk);
}

TEST_F(ActivationWordGateTest, MetalcraftNeedsThreeArtifacts)
{
    startGame();
    Server_Card *card = put(players[0], "Test Metal Draw", ZoneNames::TABLE);
    ASSERT_NE(card, nullptr);
    put(players[0], "Test Gem", ZoneNames::TABLE);
    put(players[0], "Test Gem", ZoneNames::TABLE);
    EXPECT_EQ(activate(players[0], card), Response::RespContextError);
    put(players[0], "Test Gem", ZoneNames::TABLE);
    EXPECT_EQ(activate(players[0], card), Response::RespOk);
}

TEST_F(ActivationWordGateTest, DeliriumNeedsFourCardTypesInTheGraveyard)
{
    startGame();
    Server_Card *card = put(players[0], "Test Delirium Draw", ZoneNames::TABLE);
    ASSERT_NE(card, nullptr);
    put(players[0], "Test Bear", ZoneNames::GRAVE);
    put(players[0], "Test Gem", ZoneNames::GRAVE);
    put(players[0], "Test Land", ZoneNames::GRAVE);
    EXPECT_EQ(activate(players[0], card), Response::RespContextError);
    put(players[0], "Test Bolt", ZoneNames::GRAVE);
    EXPECT_EQ(activate(players[0], card), Response::RespOk);
}

TEST_F(ActivationWordGateTest, ThresholdGateAppliesToAnAbilityActivatedFromTheGraveyard)
{
    startGame();
    Server_Card *card = put(players[0], "Test Grave Draw", ZoneNames::GRAVE);
    ASSERT_NE(card, nullptr);
    for (int i = 0; i < 5; ++i) {
        put(players[0], "Test Bear", ZoneNames::GRAVE);
    }
    EXPECT_EQ(activate(players[0], card, 0, ZoneNames::GRAVE), Response::RespContextError); // 6 cards
    put(players[0], "Test Bear", ZoneNames::GRAVE);
    EXPECT_EQ(activate(players[0], card, 0, ZoneNames::GRAVE), Response::RespOk); // 7 cards
}

TEST_F(ActivationWordGateTest, PlayerTurnAndActivationLimitBothApply)
{
    startGame();
    Server_Card *card = put(players[0], "Test Limit Draw", ZoneNames::TABLE);
    ASSERT_NE(card, nullptr);
    game->setActivePlayer(1);
    EXPECT_EQ(activate(players[0], card), Response::RespContextError);
    game->setActivePlayer(0);
    EXPECT_EQ(activate(players[0], card), Response::RespOk);
    EXPECT_EQ(activate(players[0], card), Response::RespContextError);
}

} // namespace
