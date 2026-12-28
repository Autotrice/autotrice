/** @file continuous_addability_test.cpp
 *  @brief D2: Continuous AddAbility and grants:staticAbilities: D2: Continuous AddAbility and grants:staticAbilities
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
    {"meadow", "Name:Test Meadow\nTypes:Land\n"},
    {"setgift", "Name:Test SetGift\nManaCost:1 G\nTypes:Instant\nA:SP$ Animate | ValidTgts$ Land | Types$ Creature | "
                "staticAbilities$ StSet\nSVar:StSet:Mode$ Continuous | Affected$ Card.Self | SetPower$ 4 | "
                "SetToughness$ 5 | AddKeyword$ Haste\n"},
    {"cdagift", "Name:Test CdaGift\nManaCost:1 G\nTypes:Instant\nA:SP$ Animate | ValidTgts$ Land | Types$ Creature | "
                "staticAbilities$ StCda\nSVar:StCda:Mode$ Continuous | Affected$ Card.Self | SetPower$ 4 | "
                "SetToughness$ 4 | CharacteristicDefining$ True\n"},
};

const char *kScripts2[][2] = {
    {"addgift", "Name:Test AddGift\nManaCost:1 G\nTypes:Instant\nA:SP$ Animate | ValidTgts$ Land | Types$ Creature | "
                "Power$ 2 | Toughness$ 2 | staticAbilities$ StAdd\nSVar:StAdd:Mode$ Continuous | Affected$ Card.Self | "
                "AddPower$ 3 | AddToughness$ 1\n"},
};

const char *kScripts3[][2] = {
    {"ownturn", "Name:Test OwnTurn\nManaCost:2\nTypes:Artifact\nS:Mode$ Continuous | Affected$ Creature.YouCtrl | "
                "AddAbility$ Gain\nSVar:Gain:AB$ Pump | Cost$ 0 | Defined$ Self | NumAtt$ 1 | PlayerTurn$ True\n"},
    {"foeturn", "Name:Test FoeTurn\nManaCost:2\nTypes:Artifact\nS:Mode$ Continuous | Affected$ Creature.YouCtrl | "
                "AddAbility$ Gain\nSVar:Gain:AB$ Pump | Cost$ 0 | Defined$ Self | NumAtt$ 1 | OpponentTurn$ True\n"},
    {"limited", "Name:Test Limited\nManaCost:2\nTypes:Artifact\nS:Mode$ Continuous | Affected$ Creature.YouCtrl | "
                "AddAbility$ Gain\nSVar:Gain:AB$ Pump | Cost$ 0 | Defined$ Self | NumAtt$ 1 | ActivationLimit$ 1\n"},
};

const char *kScripts4[][2] = {
    {"loyaltygrant",
     "Name:Test LoyaltyGrant\nManaCost:2\nTypes:Artifact\nS:Mode$ Continuous | "
     "Affected$ Planeswalker.YouCtrl | AddAbility$ Gain\nSVar:Gain:AB$ Pump | Cost$ SubCounter<2/LOYALTY> "
     "| Planeswalker$ True | Defined$ Self | NumAtt$ 1\n"},
    {"loyaltywalker", "Name:Test LoyaltyWalker\nManaCost:2 U\nTypes:Planeswalker Test\nLoyalty:4\n"
                      "A:AB$ Pump | Cost$ AddCounter<1/LOYALTY> | Planeswalker$ True | Defined$ Self | NumAtt$ 1\n"},
    // #3026: granted abilities whose cost moves counters, which the activation path doesn't pay.
    {"removegrant", "Name:Test RemoveGrant\nManaCost:2\nTypes:Artifact\nS:Mode$ Continuous | "
                    "Affected$ Creature.YouCtrl | AddAbility$ Gain\nSVar:Gain:AB$ GainLife | "
                    "Cost$ SubCounter<2/CHARGE> | LifeAmount$ 1\n"},
    {"putgrant", "Name:Test PutGrant\nManaCost:2\nTypes:Artifact\nS:Mode$ Continuous | "
                 "Affected$ Creature.YouCtrl | AddAbility$ Gain\nSVar:Gain:AB$ GainLife | "
                 "Cost$ AddCounter<1/M1M1> | LifeAmount$ 1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Bear", "Test Meadow", "Test SetGift", "Test CdaGift", "Test AddGift", "Test OwnTurn", "Test FoeTurn",
          "Test Limited", "Test LoyaltyGrant", "Test LoyaltyWalker", "Test RemoveGrant", "Test PutGrant"}) {
        for (int i = 0; i < 10; ++i) {
            deck.addCard(name, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class ContinuousAddabilityTest : public ::testing::Test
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
        for (const auto &[path, text] : kScripts2) {
            server.library.addScript(path, text);
        }
        for (const auto &[path, text] : kScripts3) {
            server.library.addScript(path, text);
        }
        for (const auto &[path, text] : kScripts4) {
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

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
    }
};

TEST_F(ContinuousAddabilityTest, AnimateStaticSetsPtAndKeywordAndUndoTakesThemBack)
{
    startGame();
    Server_Card *land = put(players[0], "Test Meadow");
    Server_Card *spell = put(players[0], "Test SetGift", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, land), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_EQ(game->getEotBuffs().size(), 1);
    int power = 0, toughness = 0;
    ASSERT_TRUE(game->eotSetPtOf(0, land->getId(), power, toughness));
    EXPECT_EQ(power, 4);
    EXPECT_EQ(toughness, 5);
    EXPECT_TRUE(game->eotKeywordsOf(0, land->getId()).contains("Haste"));
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
    EXPECT_FALSE(game->eotSetPtOf(0, land->getId(), power, toughness));
}

TEST_F(ContinuousAddabilityTest, ALiveCountStaticStaysManual)
{
    startGame();
    Server_Card *land = put(players[0], "Test Meadow");
    Server_Card *spell = put(players[0], "Test CdaGift", ZoneNames::STACK);
    arrow(players[0], spell, land);
    GameEventStorage ges;
    resolve(players[0], spell, ges);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
}

TEST_F(ContinuousAddabilityTest, AnimateStaticAddsABonusAndUndoTakesItBack)
{
    startGame();
    Server_Card *land = put(players[0], "Test Meadow");
    Server_Card *spell = put(players[0], "Test AddGift", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, land), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_EQ(game->getEotBuffs().size(), 1);
    int power = 0, toughness = 0;
    ASSERT_TRUE(game->eotSetPtOf(0, land->getId(), power, toughness));
    EXPECT_EQ(power, 2);
    EXPECT_EQ(toughness, 2);
    game->eotDeltaOf(0, land->getId(), power, toughness);
    EXPECT_EQ(power, 3);
    EXPECT_EQ(toughness, 1);
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
}

static std::string keyOf(const Server_Card *grantor)
{
    return QStringLiteral("G:%1:%2:Gain")
        .arg(grantor->getZone()->getPlayer()->getPlayerId())
        .arg(grantor->getId())
        .toStdString();
}

TEST_F(ContinuousAddabilityTest, GrantedAbilityBehindAPlayerTurnGateIsOfferedOnItsControllersTurn)
{
    startGame();
    Server_Card *grantor = put(players[0], "Test OwnTurn");
    Server_Card *bear = put(players[0], "Test Bear");
    ASSERT_EQ(game->getActivePlayer(), 0);
    Command_ActivateAbility cmd;
    cmd.set_card_id(bear->getId());
    cmd.set_ability_key(keyOf(grantor));
    ResponseContainer rc(0);
    GameEventStorage ges;
    EXPECT_EQ(players[0]->cmdActivateAbility(cmd, rc, ges), Response::RespOk);
}

TEST_F(ContinuousAddabilityTest, GrantedAbilityBehindAnOpponentTurnGateIsNotOfferedOnYourTurn)
{
    startGame();
    Server_Card *grantor = put(players[0], "Test FoeTurn");
    Server_Card *bear = put(players[0], "Test Bear");
    ASSERT_EQ(game->getActivePlayer(), 0);
    Command_ActivateAbility cmd;
    cmd.set_card_id(bear->getId());
    cmd.set_ability_key(keyOf(grantor));
    ResponseContainer rc(0);
    GameEventStorage ges;
    EXPECT_NE(players[0]->cmdActivateAbility(cmd, rc, ges), Response::RespOk);
}

TEST_F(ContinuousAddabilityTest, GrantedAbilityWithAPerTurnLimitRunsOnceAndDecliningGivesTheUseBack)
{
    startGame();
    Server_Card *grantor = put(players[0], "Test Limited");
    Server_Card *bear = put(players[0], "Test Bear");
    Command_ActivateAbility cmd;
    cmd.set_card_id(bear->getId());
    cmd.set_ability_key(keyOf(grantor));
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdActivateAbility(cmd, rc, ges), Response::RespOk);
    GameEventStorage ges2;
    EXPECT_NE(players[0]->cmdActivateAbility(cmd, rc, ges2), Response::RespOk) << "a second use in the same turn";
    // Taking the token back off the stack gives the use back.
    Server_CardZone *stack = zone(players[0], ZoneNames::STACK);
    ASSERT_EQ(stack->getCards().size(), 1);
    Server_Card *token = stack->getCards().first();
    CardToMove move;
    move.set_card_id(token->getId());
    GameEventStorage ges3;
    ASSERT_EQ(players[0]->moveCard(ges3, stack, {&move}, zone(players[0], ZoneNames::HAND), 0, 0), Response::RespOk);
    GameEventStorage ges4;
    EXPECT_EQ(players[0]->cmdActivateAbility(cmd, rc, ges4), Response::RespOk);
}

TEST_F(ContinuousAddabilityTest, AutomationOffChangesNothing)
{
    startGame(false, false);
    Server_Card *land = put(players[0], "Test Meadow");
    Server_Card *spell = put(players[0], "Test SetGift", ZoneNames::STACK);
    arrow(players[0], spell, land);
    GameEventStorage ges;
    resolve(players[0], spell, ges);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
}

// R2c1: a loyalty ability handed to a planeswalker.
namespace
{
int loyaltyOf(const Server_Card *card)
{
    return card->getCounters().value(card->counterIdForType(QStringLiteral("loyalty")), 0);
}
} // namespace

TEST_F(ContinuousAddabilityTest, GrantedLoyaltyAbilityPaysLoyaltyAndIsUndoneAsOneUnit)
{
    startGame();
    Server_Card *grantor = put(players[0], "Test LoyaltyGrant");
    Server_Card *walker = put(players[0], "Test LoyaltyWalker");
    GameEventStorage enter;
    game->applyEnterReplacements(enter);
    ASSERT_EQ(loyaltyOf(walker), 4);
    Command_ActivateAbility cmd;
    cmd.set_card_id(walker->getId());
    cmd.set_ability_key(keyOf(grantor));
    cmd.set_pay_cost(true);
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdActivateAbility(cmd, rc, ges), Response::RespOk);
    EXPECT_EQ(loyaltyOf(walker), 2);
    EXPECT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 1);
    // Undoing the payment puts the counters back and gives the turn's loyalty activation back.
    Command_UndoMana undo;
    GameEventStorage ges2;
    ASSERT_EQ(players[0]->cmdUndoMana(undo, rc, ges2), Response::RespOk);
    EXPECT_EQ(loyaltyOf(walker), 4);
    GameEventStorage ges3;
    EXPECT_EQ(players[0]->cmdActivateAbility(cmd, rc, ges3), Response::RespOk);
    EXPECT_EQ(loyaltyOf(walker), 2);
}

TEST_F(ContinuousAddabilityTest, GrantedLoyaltyAbilityIsOnePerTurnWithThePrintedOnes)
{
    startGame();
    Server_Card *grantor = put(players[0], "Test LoyaltyGrant");
    Server_Card *walker = put(players[0], "Test LoyaltyWalker");
    GameEventStorage enter;
    game->applyEnterReplacements(enter);
    ResponseContainer rc(0);
    Command_ActivateAbility printed;
    printed.set_card_id(walker->getId());
    printed.set_ability_index(0);
    printed.set_pay_cost(true);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdActivateAbility(printed, rc, ges), Response::RespOk);
    ASSERT_EQ(loyaltyOf(walker), 5);
    Command_ActivateAbility granted;
    granted.set_card_id(walker->getId());
    granted.set_ability_key(keyOf(grantor));
    granted.set_pay_cost(true);
    GameEventStorage ges2;
    EXPECT_NE(players[0]->cmdActivateAbility(granted, rc, ges2), Response::RespOk);
    EXPECT_EQ(loyaltyOf(walker), 5);
}

TEST_F(ContinuousAddabilityTest, GrantedLoyaltyAbilityWithTooFewCountersIsRefusedAndChangesNothing)
{
    startGame();
    Server_Card *grantor = put(players[0], "Test LoyaltyGrant");
    Server_Card *walker = put(players[0], "Test LoyaltyWalker");
    GameEventStorage enter;
    game->applyEnterReplacements(enter);
    ASSERT_TRUE(walker->setCounter(walker->counterIdForType(QStringLiteral("loyalty")), 1));
    Command_ActivateAbility cmd;
    cmd.set_card_id(walker->getId());
    cmd.set_ability_key(keyOf(grantor));
    cmd.set_pay_cost(true);
    ResponseContainer rc(0);
    GameEventStorage ges;
    EXPECT_NE(players[0]->cmdActivateAbility(cmd, rc, ges), Response::RespOk);
    EXPECT_EQ(loyaltyOf(walker), 1);
    EXPECT_TRUE(zone(players[0], ZoneNames::STACK)->getCards().isEmpty());
}

/// #3026: the ability must not reach the stack unpaid. A removal is paid on activation, putting counters is refused.
TEST_F(ContinuousAddabilityTest, GrantedAbilityWithACounterCostIsNotActivatedUnpaid)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    const int charge = bear->counterIdForType(QStringLiteral("CHARGE"));
    const int minus = bear->counterIdForType(QStringLiteral("M1M1"));
    for (const char *name : {"Test RemoveGrant", "Test PutGrant"}) {
        Server_Card *grantor = put(players[0], name);
        for (const int held : {0, 3}) {
            for (const bool pay : {false, true}) {
                SCOPED_TRACE(QStringLiteral("%1, %2 counters, pay %3").arg(name).arg(held).arg(pay).toStdString());
                bear->setCounter(charge, held);
                if (held == 3 && QLatin1String(name) == QLatin1String("Test RemoveGrant")) {
                    continue; // payable: t8_688_continuous_effect_parameters_test
                }
                Command_ActivateAbility cmd;
                cmd.set_card_id(bear->getId());
                cmd.set_ability_key(keyOf(grantor));
                cmd.set_pay_cost(pay);
                ResponseContainer rc(0);
                GameEventStorage ges;
                EXPECT_NE(players[0]->cmdActivateAbility(cmd, rc, ges), Response::RespOk);
                EXPECT_TRUE(zone(players[0], ZoneNames::STACK)->getCards().isEmpty());
                EXPECT_EQ(bear->getCounter(charge), held);
                EXPECT_EQ(bear->getCounter(minus), 0);
            }
        }
    }
}

} // namespace
