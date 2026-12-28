/** @file branch_conditionsvar_test.cpp
 *  @brief Branch: BranchConditionSVar and compare forms: Branch: BranchConditionSVar and compare forms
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
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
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
    // The compare operand is another count (`GTY`): more creatures than the opponents control.
    {"cmp", "Name:Test Cmp\nManaCost:B\nTypes:Sorcery\nA:SP$ Branch | BranchConditionSVar$ X | "
            "BranchConditionSVarCompare$ GTY | TrueSubAbility$ DBHit | FalseSubAbility$ DBGain\n"
            "SVar:X:Count$Valid Creature.YouCtrl\nSVar:Y:Count$Valid Creature.OppCtrl\n"
            "SVar:DBHit:DB$ LoseLife | Defined$ Player.Opponent | LifeAmount$ 3\n"
            "SVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ 4\n"},
    {"neq", "Name:Test Neq\nManaCost:B\nTypes:Sorcery\nA:SP$ Branch | BranchConditionSVar$ X | "
            "BranchConditionSVarCompare$ NE1 | TrueSubAbility$ DBHit | FalseSubAbility$ DBGain\n"
            "SVar:X:Count$Valid Creature.YouCtrl\nSVar:DBHit:DB$ LoseLife | Defined$ Player.Opponent | LifeAmount$ 3\n"
            "SVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ 4\n"},
    // The alternative cost was paid: Count$AltCost.1.0 reads it from the spell's cost record.
    {"altbranch", "Name:Test Alt Branch\nManaCost:B\nTypes:Sorcery\n"
                  "S:Mode$ AlternativeCost | ValidSA$ Spell.Self | EffectZone$ All | Cost$ 0\n"
                  "A:SP$ Branch | BranchConditionSVar$ AltCostPaid | BranchConditionSVarCompare$ GE1 | "
                  "TrueSubAbility$ DBHit | FalseSubAbility$ DBGain\n"
                  "SVar:AltCostPaid:Count$AltCost.1.0\n"
                  "SVar:DBHit:DB$ LoseLife | Defined$ Player.Opponent | LifeAmount$ 3\n"
                  "SVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ 4\n"},
    // Mana from a Treasure was spent to cast it: Count$CastTotalManaSpent Treasure reads the provenance record.
    {"treasurecast", "Name:Test Treasure Cast\nManaCost:R\nTypes:Sorcery\n"
                     "A:SP$ Branch | BranchConditionSVar$ TreasureCheck | BranchConditionSVarCompare$ GE1 | "
                     "TrueSubAbility$ DBHit | FalseSubAbility$ DBGain\n"
                     "SVar:TreasureCheck:Count$CastTotalManaSpent Treasure\n"
                     "SVar:DBHit:DB$ LoseLife | Defined$ Player.Opponent | LifeAmount$ 3\n"
                     "SVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ 4\n"},
    // The same provenance read by an activated ability: Count$TotalManaSpent Treasure.
    {"treasurefixer", "Name:Test Treasure Fixer\nManaCost:R G\nTypes:Creature Human\nPT:2/2\n"
                      "A:AB$ Branch | Cost$ R | BranchConditionSVar$ TreasureCheck | "
                      "BranchConditionSVarCompare$ GE1 | FalseSubAbility$ DBFalse | TrueSubAbility$ DBTrue\n"
                      "SVar:TreasureCheck:Count$TotalManaSpent Treasure\n"
                      "SVar:DBFalse:DB$ PutCounter | Defined$ Self | CounterType$ Charge\n"
                      "SVar:DBTrue:DB$ PutCounter | Defined$ Self | CounterType$ P1P1\n"},
    // Exactly three colours of mana were spent to activate it: Count$ManaColorsPaid.
    {"paragontest", "Name:Test Paragon\nManaCost:3\nTypes:Artifact Creature Golem\nPT:1/1\n"
                    "A:AB$ Branch | Cost$ 3 | BranchConditionSVar$ X | BranchConditionSVarCompare$ EQ3 | "
                    "FalseSubAbility$ DBFalse | TrueSubAbility$ DBTrue\n"
                    "SVar:X:Count$ManaColorsPaid\n"
                    "SVar:DBFalse:DB$ PutCounter | Defined$ Self | CounterType$ Charge\n"
                    "SVar:DBTrue:DB$ PutCounter | Defined$ Self | CounterType$ P1P1\n"},
    {"gem", "Name:Test Gem\nTypes:Artifact Treasure\nA:AB$ Mana | Cost$ T | Produced$ R\n"},
    {"hill", "Name:Test Hill\nTypes:Land\nA:AB$ Mana | Cost$ T | Produced$ R\n"},
    {"plains2", "Name:Test Plains\nTypes:Land\nA:AB$ Mana | Cost$ T | Produced$ W\n"},
    {"island2", "Name:Test Island\nTypes:Land\nA:AB$ Mana | Cost$ T | Produced$ U\n"},
    {"swamp2", "Name:Test Swamp\nTypes:Land\nA:AB$ Mana | Cost$ T | Produced$ B\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 5; ++i) {
        deck.addCard("Test Cmp", "main");
        deck.addCard("Test Neq", "main");
        deck.addCard("Test Alt Branch", "main");
        deck.addCard("Test Treasure Cast", "main");
        deck.addCard("Test Treasure Fixer", "main");
        deck.addCard("Test Paragon", "main");
        deck.addCard("Test Gem", "main");
        deck.addCard("Test Hill", "main");
        deck.addCard("Test Plains", "main");
        deck.addCard("Test Island", "main");
        deck.addCard("Test Swamp", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class BranchConditionsvarTest : public ::testing::Test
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
        game->setActivePlayer(players[0]->getPlayerId());
        game->setActivePhase(3); // the first main phase: sorcery-speed casts and activations are allowed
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

    static Response::ResponseCode tap(Server_Player *player, const Server_Card *card, GameEventStorage &ges)
    {
        Command_TapForMana cmd;
        cmd.set_card_id(card->getId());
        cmd.set_ability_index(0);
        ResponseContainer rc(0);
        return player->cmdTapForMana(cmd, rc, ges);
    }

    /// Pays for @p spell, tapping @p sources for mana as part of the payment; @p alt asks for the alternative cost.
    static bool pay(Server_Player *player,
                    Server_Card *spell,
                    GameEventStorage &ges,
                    bool alt = false,
                    const QList<const Server_Card *> &sources = {})
    {
        Command_PayCost cmd;
        cmd.set_card_id(spell->getId());
        cmd.set_alt_cost(alt);
        for (const Server_Card *source : sources) {
            auto *added = cmd.add_sources();
            added->set_card_id(source->getId());
            added->set_ability_index(0);
        }
        cmd.set_understands_restriction_refusal(true);
        ResponseContainer rc(0);
        EXPECT_EQ(player->cmdPayCost(cmd, rc, ges), Response::RespOk);
        auto *re = dynamic_cast<Response_PayCost *>(rc.getResponseExtension());
        return re && re->paid();
    }

    static Response::ResponseCode activate(Server_Player *player, Server_Card *source, GameEventStorage &ges)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(source->getId());
        cmd.set_zone(ZoneNames::TABLE);
        cmd.set_ability_index(0);
        cmd.set_pay_cost(true);
        ResponseContainer rc(0);
        return player->cmdActivateAbility(cmd, rc, ges);
    }
};

#define CAST(spell, name, p)                                                                                           \
    Server_Card *spell = put(p, name, ZoneNames::STACK);                                                               \
    ASSERT_NE(spell, nullptr)

TEST_F(BranchConditionsvarTest, OperandSVarTrueSide)
{
    startGame();
    put(players[0], "Test Bear");
    CAST(spell, "Test Cmp", players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 40 - 3) << "1 creature beats the opponents' 0";
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
}

TEST_F(BranchConditionsvarTest, OperandSVarFalseSideThenUndo)
{
    startGame();
    put(players[0], "Test Bear");
    put(players[1], "Test Bear");
    CAST(spell, "Test Cmp", players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 40 + 4) << "1 is not more than 1";
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(players[0], undoEvents), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
}

TEST_F(BranchConditionsvarTest, NotEqualCompare)
{
    startGame();
    CAST(none, "Test Neq", players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], none, ges), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 40 - 3) << "0 is not 1";
    put(players[0], "Test Bear");
    CAST(one, "Test Neq", players[0]);
    GameEventStorage more;
    ASSERT_EQ(resolve(players[0], one, more), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 40 + 4);
    EXPECT_EQ(players[1]->getLifeTotal(), 40 - 3);
}

TEST_F(BranchConditionsvarTest, AltCostPaidTakesTheTrueSide)
{
    startGame();
    CAST(spell, "Test Alt Branch", players[0]);
    GameEventStorage paid;
    ASSERT_TRUE(pay(players[0], spell, paid, true)) << "the free alternative cost is payable";
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 40 - 3) << "Count$AltCost.1.0 is 1 when the alternative cost was paid";
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(players[0], undoEvents), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
}

TEST_F(BranchConditionsvarTest, AltCostUnknownStaysManual)
{
    startGame();
    CAST(spell, "Test Alt Branch", players[0]); // nothing paid: the cost record says nothing
    GameEventStorage ges;
    EXPECT_EQ(resolve(players[0], spell, ges), Response::RespContextError);
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
}

TEST_F(BranchConditionsvarTest, AltCostNotPaidTakesTheFalseSide)
{
    startGame();
    CAST(spell, "Test Alt Branch", players[0]);
    Server_Card *swamp = put(players[0], "Test Swamp");
    GameEventStorage paid;
    ASSERT_TRUE(pay(players[0], spell, paid, false, {swamp}));
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 40 + 4) << "Count$AltCost.1.0 is 0 when the printed cost was paid";
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
}

TEST_F(BranchConditionsvarTest, TreasureSpentOnTheCastTakesTheTrueSide)
{
    startGame();
    CAST(spell, "Test Treasure Cast", players[0]);
    Server_Card *gem = put(players[0], "Test Gem");
    GameEventStorage paid;
    ASSERT_TRUE(pay(players[0], spell, paid, false, {gem}));
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 40 - 3) << "one mana of the cast came from a Treasure";
}

TEST_F(BranchConditionsvarTest, NonTreasureManaTakesTheFalseSide)
{
    startGame();
    CAST(spell, "Test Treasure Cast", players[0]);
    Server_Card *hill = put(players[0], "Test Hill");
    GameEventStorage paid;
    ASSERT_TRUE(pay(players[0], spell, paid, false, {hill}));
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 40 + 4) << "no Treasure was spent";
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
}

TEST_F(BranchConditionsvarTest, TreasureSpentOnAnActivationTakesTheTrueSide)
{
    startGame();
    Server_Card *fixer = put(players[0], "Test Treasure Fixer");
    ASSERT_NE(fixer, nullptr);
    Server_Card *gem = put(players[0], "Test Gem");
    GameEventStorage tapEvents;
    ASSERT_EQ(tap(players[0], gem, tapEvents), Response::RespOk);
    GameEventStorage activateEvents;
    ASSERT_EQ(activate(players[0], fixer, activateEvents), Response::RespOk);
    Server_Card *token = zone(players[0], ZoneNames::STACK)->getCards().last();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], token, ges), Response::RespOk);
    EXPECT_EQ(fixer->getCounters().value(fixer->counterIdForType(QStringLiteral("P1P1")), 0), 1)
        << "Count$TotalManaSpent Treasure read the activation's provenance";
    EXPECT_EQ(fixer->getCounters().value(fixer->counterIdForType(QStringLiteral("Charge")), 0), 0)
        << "the false arm did not run";
}

TEST_F(BranchConditionsvarTest, ThreeColorsSpentOnAnActivationTakesTheTrueSide)
{
    startGame();
    Server_Card *paragon = put(players[0], "Test Paragon");
    ASSERT_NE(paragon, nullptr);
    GameEventStorage t1, t2, t3;
    ASSERT_EQ(tap(players[0], put(players[0], "Test Gem"), t1), Response::RespOk);
    ASSERT_EQ(tap(players[0], put(players[0], "Test Plains"), t2), Response::RespOk);
    ASSERT_EQ(tap(players[0], put(players[0], "Test Island"), t3), Response::RespOk);
    GameEventStorage activateEvents;
    ASSERT_EQ(activate(players[0], paragon, activateEvents), Response::RespOk);
    Server_Card *token = zone(players[0], ZoneNames::STACK)->getCards().last();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], token, ges), Response::RespOk);
    EXPECT_EQ(paragon->getCounters().value(paragon->counterIdForType(QStringLiteral("P1P1")), 0), 1)
        << "Count$ManaColorsPaid is 3";
}

TEST_F(BranchConditionsvarTest, OneColorSpentOnAnActivationTakesTheFalseSide)
{
    startGame();
    Server_Card *paragon = put(players[0], "Test Paragon");
    ASSERT_NE(paragon, nullptr);
    GameEventStorage t1, t2, t3;
    ASSERT_EQ(tap(players[0], put(players[0], "Test Hill"), t1), Response::RespOk);
    ASSERT_EQ(tap(players[0], put(players[0], "Test Gem"), t2), Response::RespOk);
    ASSERT_EQ(tap(players[0], put(players[0], "Test Hill"), t3), Response::RespOk);
    GameEventStorage activateEvents;
    ASSERT_EQ(activate(players[0], paragon, activateEvents), Response::RespOk);
    Server_Card *token = zone(players[0], ZoneNames::STACK)->getCards().last();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], token, ges), Response::RespOk);
    EXPECT_EQ(paragon->getCounters().value(paragon->counterIdForType(QStringLiteral("P1P1")), 0), 0);
    EXPECT_EQ(paragon->getCounters().value(paragon->counterIdForType(QStringLiteral("Charge")), 0), 1)
        << "one colour is not three: the false arm ran";
}

} // namespace
