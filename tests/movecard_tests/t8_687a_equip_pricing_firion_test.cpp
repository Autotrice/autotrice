/** @file t8_687a_equip_pricing_firion_test.cpp
 *  @brief A `ValidSpell$ Activated.Equip` cost change (Firion's granted static) prices Equip abilities and only them.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_abilities.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QList>
#include <QProcessEnvironment>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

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
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"discount", "Name:Test Discount Blade\nManaCost:1\nTypes:Artifact Equipment\nK:Equip:3\n"
                 "S:Mode$ ReduceCost | ValidCard$ Card.Self | ValidSpell$ Activated.Equip | Amount$ 2\n"
                 "A:AB$ Draw | Cost$ 2 | NumCards$ 1\n"},
    {"plain", "Name:Test Plain Blade\nManaCost:1\nTypes:Artifact Equipment\nK:Equip:3\n"},
    {"anew", "Name:Test Anew\nManaCost:2 W\nTypes:Enchantment\n"
             "S:Mode$ AlternativeCost | ValidSA$ Activated.Equip | ValidPlayer$ You | Cost$ 0 | CheckSVar$ X | "
             "SVarCompare$ LT1 | Condition$ PlayerTurn | Description$ x\n"
             "SVar:X:Count$ThisTurnActivated_Activated.Equip+YouCtrl\n"},
    {"bruenor", "Name:Test Bruenor\nManaCost:2 R W\nTypes:Legendary Creature Dwarf Warrior\nPT:5/3\n"
                "S:Mode$ AlternativeCost | ValidSA$ Activated.Equip | ValidPlayer$ You | Cost$ 0 | CheckSVar$ X | "
                "SVarCompare$ LT1 | Description$ x\n"
                "SVar:X:Count$ThisTurnActivated_Activated.Equip+YouCtrl\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Discount Blade", "Test Plain Blade", "Test Anew", "Test Bruenor"}) {
        for (int i = 0; i < 4; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class EquipPricingTest : public ::testing::Test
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
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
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

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    static Server_Card *put(Server_Player *player, const QString &name)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() == name) {
                    const QList<Server_Card *> before = zone(player, ZoneNames::TABLE)->getCards();
                    CardToMove move;
                    move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, ZoneNames::TABLE), 0, 0),
                              Response::RespOk);
                    for (Server_Card *moved : zone(player, ZoneNames::TABLE)->getCards()) {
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

    /// Activates ability @p index of @p card, leaving the ability token on the stack.
    Server_Card *activate(Server_Player *player, Server_Card *card, int index)
    {
        Command_ActivateAbility act;
        act.set_card_id(card->getId());
        act.set_ability_index(index);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->cmdActivateAbility(act, rc, ges), Response::RespOk);
        const QList<Server_Card *> stack = zone(player, ZoneNames::STACK)->getCards();
        EXPECT_FALSE(stack.isEmpty());
        return stack.isEmpty() ? nullptr : stack.last();
    }

    /// Previews the payment of the ability @p token on the stack.
    Response_PayCost previewPayment(Server_Player *player, Server_Card *token)
    {
        Command_PayCost cmd;
        cmd.set_card_id(token->getId());
        cmd.set_preview(true);
        ResponseContainer payRc(0);
        GameEventStorage payGes;
        EXPECT_EQ(player->cmdPayCost(cmd, payRc, payGes), Response::RespOk);
        auto *re = dynamic_cast<Response_PayCost *>(payRc.getResponseExtension());
        EXPECT_NE(re, nullptr);
        return re ? *re : Response_PayCost();
    }

    /// Activates ability @p index of @p card and previews the payment of the ability now on the stack.
    Response_PayCost previewActivation(Server_Player *player, Server_Card *card, int index)
    {
        Server_Card *token = activate(player, card, index);
        return token ? previewPayment(player, token) : Response_PayCost();
    }

    static bool hasIssue(const Response_PayCost &response, const char *text)
    {
        for (const std::string &issue : response.issues()) {
            if (QString::fromStdString(issue).contains(QLatin1String(text))) {
                return true;
            }
        }
        return false;
    }
};

} // namespace

TEST_F(EquipPricingTest, TheStaticReducesTheEquipAbilityOfItsOwnCard)
{
    startGame();
    Server_Card *blade = put(players[0], "Test Discount Blade");
    ASSERT_NE(blade, nullptr);
    const Response_PayCost equip = previewActivation(players[0], blade, 1);
    EXPECT_FALSE(hasIssue(equip, "may be changed"));
    EXPECT_EQ(equip.base_cost(), "3");
    EXPECT_EQ(equip.cost(), "1");
}

TEST_F(EquipPricingTest, TheStaticLeavesANonEquipAbilityAtFullPrice)
{
    startGame();
    Server_Card *blade = put(players[0], "Test Discount Blade");
    ASSERT_NE(blade, nullptr);
    const Response_PayCost draw = previewActivation(players[0], blade, 0);
    EXPECT_FALSE(hasIssue(draw, "may be changed"));
    EXPECT_EQ(draw.cost(), "2");
}

TEST_F(EquipPricingTest, AnotherCardsEquipAbilityIsNotPriced)
{
    startGame();
    Server_Card *blade = put(players[0], "Test Discount Blade");
    Server_Card *plain = put(players[0], "Test Plain Blade");
    ASSERT_TRUE(blade && plain);
    const Response_PayCost equip = previewActivation(players[0], plain, 0);
    EXPECT_FALSE(hasIssue(equip, "may be changed"));
    EXPECT_EQ(equip.cost(), "3");
}

namespace
{
rules::FaceSupport supportOfLines(const QString &lines)
{
    const rules::CardScript script =
        rules::CardScript::parse(QStringLiteral("Name:Sample\nManaCost:1\nTypes:Enchantment\n") + lines);
    return rules::checkSupport(script.faces.first());
}
} // namespace

TEST(EquipFirstFreeSupport, TheFirstEquipFreeLineIsRead)
{
    const QString x = QStringLiteral("SVar:X:Count$ThisTurnActivated_Activated.Equip+YouCtrl\n");
    for (const char *line :
         {"S:Mode$ AlternativeCost | ValidSA$ Activated.Equip | ValidPlayer$ You | Cost$ 0 | CheckSVar$ X | "
          "SVarCompare$ LT1 | Description$ d\n",
          "S:Mode$ AlternativeCost | ValidSA$ Activated.Equip | ValidPlayer$ You | Cost$ 0 | CheckSVar$ X | "
          "SVarCompare$ LT1 | Condition$ PlayerTurn | Description$ d\n"}) {
        const auto support = supportOfLines(QString::fromLatin1(line) + x);
        EXPECT_FALSE(support.vetoedByStatic) << line << support.vetoReasons.join(QLatin1Char(',')).toStdString();
    }
}

TEST(EquipFirstFreeSupport, OtherFormsStayRefused)
{
    const QString x = QStringLiteral("SVar:X:Count$ThisTurnActivated_Activated.Equip+YouCtrl\n");
    for (const char *line :
         {// not the first-activation check
          "S:Mode$ AlternativeCost | ValidSA$ Activated.Equip | ValidPlayer$ You | Cost$ 0 | CheckSVar$ X | "
          "SVarCompare$ LT2 | Description$ d\n",
          // no check at all: every equip would be free
          "S:Mode$ AlternativeCost | ValidSA$ Activated.Equip | ValidPlayer$ You | Cost$ 0 | Description$ d\n",
          // a paid alternative
          "S:Mode$ AlternativeCost | ValidSA$ Activated.Equip | ValidPlayer$ You | Cost$ 1 | CheckSVar$ X | "
          "SVarCompare$ LT1 | Description$ d\n",
          // another ability kind
          "S:Mode$ AlternativeCost | ValidSA$ Activated.Cycling | ValidPlayer$ You | Cost$ 0 | CheckSVar$ X | "
          "SVarCompare$ LT1 | Description$ d\n",
          // another condition
          "S:Mode$ AlternativeCost | ValidSA$ Activated.Equip | ValidPlayer$ You | Cost$ 0 | CheckSVar$ X | "
          "SVarCompare$ LT1 | Condition$ Hellbent | Description$ d\n"}) {
        const auto support = supportOfLines(QString::fromLatin1(line) + x);
        EXPECT_TRUE(support.vetoedByStatic) << line;
    }
}

TEST(EquipFirstFreeSupport, TheCountOfEquipActivationsIsRead)
{
    const auto support =
        supportOfLines(QStringLiteral("S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddPower$ X | Description$ d\n"
                                      "SVar:X:Count$ThisTurnActivated_Activated.Equip+YouCtrl\n"));
    EXPECT_FALSE(support.vetoedByStatic);
}

TEST_F(EquipPricingTest, TheFirstEquipOfTheTurnIsFreeAndTheSecondIsNot)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Bruenor"), nullptr);
    Server_Card *blade = put(players[0], "Test Discount Blade");
    Server_Card *plain = put(players[0], "Test Plain Blade");
    ASSERT_TRUE(blade && plain);
    const Response_PayCost first = previewActivation(players[0], plain, 0);
    EXPECT_EQ(first.cost(), "0");
    const Response_PayCost second = previewActivation(players[0], blade, 1);
    EXPECT_EQ(second.cost(), "1"); // the discount blade's own reduction only
}

TEST_F(EquipPricingTest, ANonEquipAbilityIsNeverFree)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Bruenor"), nullptr);
    Server_Card *blade = put(players[0], "Test Discount Blade");
    ASSERT_NE(blade, nullptr);
    EXPECT_EQ(previewActivation(players[0], blade, 0).cost(), "2");
}

TEST_F(EquipPricingTest, WithoutTheStaticEquipCostsItsPrice)
{
    startGame();
    Server_Card *plain = put(players[0], "Test Plain Blade");
    ASSERT_NE(plain, nullptr);
    EXPECT_EQ(previewActivation(players[0], plain, 0).cost(), "3");
}

// Issue #4064 (1): activating a second equip before the first is paid does not charge the first one.
TEST_F(EquipPricingTest, TheFirstEquipOnTheStackIsStillFreeWhenASecondIsActivated)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Bruenor"), nullptr);
    Server_Card *firstBlade = put(players[0], "Test Plain Blade");
    Server_Card *secondBlade = put(players[0], "Test Plain Blade");
    ASSERT_TRUE(firstBlade && secondBlade);
    Server_Card *first = activate(players[0], firstBlade, 0);
    Server_Card *second = activate(players[0], secondBlade, 0);
    ASSERT_TRUE(first && second);
    EXPECT_EQ(previewPayment(players[0], first).cost(), "0");
    EXPECT_EQ(previewPayment(players[0], second).cost(), "3");
}

// Issue #4064 (2): with two entries carrying the same token value, the later one is not free.
TEST_F(EquipPricingTest, TwoEntriesWithTheSameTokenValueMakeTheLaterOneNotFree)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Bruenor"), nullptr);
    Server_Card *blade = put(players[0], "Test Plain Blade");
    ASSERT_NE(blade, nullptr);
    Server_Card *token = activate(players[0], blade, 0);
    ASSERT_NE(token, nullptr);
    noteAbilityActivated(players[0], server.library, blade, token, {QStringLiteral("Equip")});
    ASSERT_EQ(game->getTurnHistory()->activations.size(), 2);
    ASSERT_EQ(game->getTurnHistory()->activations.first().token, game->getTurnHistory()->activations.last().token);
    EXPECT_EQ(previewPayment(players[0], token).cost(), "3");
}

TEST_F(EquipPricingTest, TakingBackTheFirstEquipMakesTheNextOneFreeAgain)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Bruenor"), nullptr);
    Server_Card *plain = put(players[0], "Test Plain Blade");
    Server_Card *blade = put(players[0], "Test Discount Blade");
    ASSERT_TRUE(plain && blade);
    EXPECT_EQ(previewActivation(players[0], plain, 0).cost(), "0");
    const QList<Server_Card *> stack = zone(players[0], ZoneNames::STACK)->getCards();
    ASSERT_FALSE(stack.isEmpty());
    game->forgetActivation(stack.last());
    EXPECT_EQ(previewActivation(players[0], blade, 1).cost(), "0");
}

TEST_F(EquipPricingTest, AnOpponentsStaticDoesNotMakeMyEquipFree)
{
    startGame();
    ASSERT_NE(put(players[1], "Test Bruenor"), nullptr);
    Server_Card *plain = put(players[0], "Test Plain Blade");
    ASSERT_NE(plain, nullptr);
    EXPECT_EQ(previewActivation(players[0], plain, 0).cost(), "3");
}

TEST_F(EquipPricingTest, AYourTurnStaticIsFreeOnlyOnItsControllersTurn)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Anew"), nullptr);
    Server_Card *plain = put(players[0], "Test Plain Blade");
    ASSERT_NE(plain, nullptr);
    game->setActivePlayer(players[1]->getPlayerId());
    EXPECT_EQ(previewActivation(players[0], plain, 0).cost(), "3");
}

TEST_F(EquipPricingTest, AYourTurnStaticIsFreeOnItsControllersTurn)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Anew"), nullptr);
    Server_Card *plain = put(players[0], "Test Plain Blade");
    ASSERT_NE(plain, nullptr);
    game->setActivePlayer(players[0]->getPlayerId());
    EXPECT_EQ(previewActivation(players[0], plain, 0).cost(), "0");
}
