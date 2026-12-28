/** @file t8_carry_activation_limits_boast_exhaust_test.cpp
 *  @brief EXHAUST (CR 702.177): `Exhaust$ True` lets each object activate that ability once. Scripts are made-up cards
 *         in Forge syntax.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_rules_capabilities.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_create_token.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/event_set_counter.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_card_support.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/response_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/mana_ability.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// Standalone (not in grouped-tests.cmake), so it provides the rng the server library references.
RNG_Abstract *rng = nullptr;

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
    bool hasLibrary = true;
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return hasLibrary ? &library : nullptr;
    }
};

const char *kScripts[][2] = {
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"looter", "Name:Test Pathfinder\nManaCost:2 G\nTypes:Creature Test\nPT:2/4\n"
               "A:AB$ Draw | Cost$ G T | NumCards$ 3 | Exhaust$ True\n"
               "A:AB$ DealDamage | Cost$ R T | Defined$ Player.Opponent | NumDmg$ 3 | Exhaust$ True\n"},
    {"refueler",
     "Name:Test Refueler\nManaCost:2 G\nTypes:Creature Elf\nPT:2/3\n"
     "S:Mode$ Activations | ValidSA$ Activated.Exhaust | ValidPlayer$ You | MinLimit$ -1 | PlayerTurn$ You | "
     "CheckSVar$ X | SVarCompare$ LT1 | Description$ x\n"
     "SVar:X:Count$ThisTurnActivated_Activated.Exhaust+YouCtrl\n"
     "A:AB$ GainLife | Cost$ 1 | LifeAmount$ 1 | Exhaust$ True\n"},
    {"wonder", "Name:Test Wonder\nManaCost:3 R R\nTypes:Creature Human\nPT:4/4\n"
               "S:Mode$ Activations | ValidCard$ Permanent.YouCtrl | ValidSA$ Activated.PowerUp | MinLimit$ 2 | "
               "Description$ x\n"
               "A:AB$ GainLife | Cost$ 1 | LifeAmount$ 1 | PowerUp$ True\n"},
    {"powerer", "Name:Test Powerer\nManaCost:1\nTypes:Creature Test\nPT:1/1\n"
                "A:AB$ GainLife | Cost$ 1 | LifeAmount$ 1 | PowerUp$ True\n"},
    {"birgi", "Name:Test Birgi\nManaCost:2 R\nTypes:Creature God\nPT:3/3\n"
              "S:Mode$ Activations | ValidCard$ Creature.YouCtrl | ValidSA$ Activated.Boast | ValidPlayer$ You | "
              "MinLimit$ 2 | PlayerTurn$ You | Description$ x\n"},
    {"badlimit", "Name:Test BadLimit\nManaCost:1\nTypes:Creature Test\nPT:1/1\n"
                 "S:Mode$ Activations | ValidSA$ Activated.Cycling | MinLimit$ 2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Pathfinder", "Test Refueler", "Test Wonder", "Test Powerer", "Test Birgi", "Test BadLimit"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

QList<Event_GameLogNotice> noticesOf(const GameEventStorage &ges, Event_GameLogNotice::NoticeType type)
{
    QList<Event_GameLogNotice> result;
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_GameLogNotice::ext) &&
            event.GetExtension(Event_GameLogNotice::ext).notice_type() == type) {
            result.append(event.GetExtension(Event_GameLogNotice::ext));
        }
    }
    return result;
}

class ActivateAbilityTest : public ::testing::Test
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

    void startGame(bool automate = true)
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
                          .automateCardEffects = automate};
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

    /// Moves the first card called @p name from hand or library to the battlefield and returns it.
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

    static int pool(Server_Player *player, const QString &counterName)
    {
        for (const Server_Counter *c : player->getCounters()) {
            if (c->getName() == counterName) {
                return c->getCount();
            }
        }
        return -1;
    }

    static int totalPool(Server_Player *player)
    {
        int n = 0;
        for (const char *name : {"w", "u", "b", "r", "g", "x"}) {
            n += pool(player, QString::fromLatin1(name));
        }
        return n;
    }

    struct Tapped
    {
        Response::ResponseCode code;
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

    static QString reasonOf(const GameEventStorage &ges, Event_GameLogNotice::NoticeType type)
    {
        const auto notices = noticesOf(ges, type);
        return notices.isEmpty() ? QString() : QString::fromStdString(notices.first().reason());
    }
};

class ActivateTest : public ActivateAbilityTest
{
protected:
    /// Puts the seer on the battlefield and returns it.
    Server_Card *seer()
    {
        return put(players[0], QStringLiteral("Test Seer"));
    }

    Response::ResponseCode
    activate(Server_Card *card, int index, GameEventStorage &ges, bool payCost = false, Server_Player *who = nullptr)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        cmd.set_ability_index(index);
        cmd.set_pay_cost(payCost);
        ResponseContainer rc(0);
        return (who ? who : players[0])->cmdActivateAbility(cmd, rc, ges);
    }

    Response::ResponseCode resolve(Server_Card *token, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(token->getId());
        ResponseContainer rc(0);
        return players[0]->cmdResolveCard(cmd, rc, ges);
    }

    static int life(Server_Player *player)
    {
        return player->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
    }

    Server_Card *stackTop()
    {
        const QList<Server_Card *> cards = zone(players[0], ZoneNames::STACK)->getCards();
        return cards.isEmpty() ? nullptr : cards.last();
    }
};

class ActivationLimitsTest : public ActivateTest
{
protected:
    Response::ResponseCode tryActivate(Server_Card *card, int index)
    {
        GameEventStorage ges;
        return activate(card, index, ges);
    }

    void finish(Server_Card *token)
    {
        GameEventStorage ges;
        ASSERT_EQ(resolve(token, ges), Response::RespOk);
    }
};

TEST_F(ActivationLimitsTest, SupportReadsTheActivationsStatic)
{
    startGame();
    for (const char *name : {"Test Refueler", "Test Wonder", "Test Birgi"}) {
        Response_CardSupport info;
        ASSERT_TRUE(serverrules::describeCardSupport(&server.library, QString::fromLatin1(name), QString(), info));
        EXPECT_EQ(info.status(), Response_CardSupport::AUTOMATED) << name;
    }
    Response_CardSupport bad;
    ASSERT_TRUE(serverrules::describeCardSupport(&server.library, QStringLiteral("Test BadLimit"), QString(), bad));
    EXPECT_NE(bad.status(), Response_CardSupport::AUTOMATED);
}

TEST_F(ActivationLimitsTest, PowerUpIsOncePerObjectWithoutTheStatic)
{
    startGame();
    Server_Card *card = put(players[0], QStringLiteral("Test Powerer"));
    ASSERT_EQ(tryActivate(card, 0), Response::RespOk);
    finish(stackTop());
    EXPECT_NE(tryActivate(card, 0), Response::RespOk);
}

TEST_F(ActivationLimitsTest, AnExtraPowerUpActivationIsAllowedExactlyOnce)
{
    startGame();
    put(players[0], QStringLiteral("Test Wonder")); // its own power-up ability is also raised
    Server_Card *card = put(players[0], QStringLiteral("Test Powerer"));
    ASSERT_EQ(tryActivate(card, 0), Response::RespOk);
    finish(stackTop());
    ASSERT_EQ(tryActivate(card, 0), Response::RespOk);
    finish(stackTop());
    EXPECT_NE(tryActivate(card, 0), Response::RespOk);
}

TEST_F(ActivationLimitsTest, TakingTheExtraPowerUpBackGivesItBack)
{
    startGame();
    put(players[0], QStringLiteral("Test Wonder"));
    Server_Card *card = put(players[0], QStringLiteral("Test Powerer"));
    ASSERT_EQ(tryActivate(card, 0), Response::RespOk);
    finish(stackTop());
    ASSERT_EQ(tryActivate(card, 0), Response::RespOk);
    CardToMove what;
    what.set_card_id(stackTop()->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::STACK), {&what}, zone(players[0], ZoneNames::GRAVE),
                                   0, 0),
              Response::RespOk);
    EXPECT_EQ(tryActivate(card, 0), Response::RespOk);
}

TEST_F(ActivationLimitsTest, ExhaustIsLiftedOnceWhileNoExhaustAbilityWasActivatedThisTurn)
{
    startGame();
    Server_Card *pathfinder = put(players[0], QStringLiteral("Test Pathfinder"));
    Server_Card *refueler = put(players[0], QStringLiteral("Test Refueler"));
    ASSERT_NE(refueler, nullptr);
    ASSERT_EQ(tryActivate(pathfinder, 0), Response::RespOk);
    finish(stackTop());
    // That was the turn's first exhaust activation; the statics's condition no longer holds.
    EXPECT_NE(tryActivate(pathfinder, 0), Response::RespOk);
}

TEST_F(ActivationLimitsTest, ExhaustAgainAfterTheRefuelerLetsTheFirstThrough)
{
    startGame();
    Server_Card *pathfinder = put(players[0], QStringLiteral("Test Pathfinder"));
    // Spent in an earlier turn: no exhaust activation is on this turn's record.
    pathfinder->exhaust(QStringLiteral("A:0"));
    EXPECT_NE(tryActivate(pathfinder, 0), Response::RespOk); // no Refueler yet
    put(players[0], QStringLiteral("Test Refueler"));
    ASSERT_EQ(tryActivate(pathfinder, 0), Response::RespOk);
    finish(stackTop());
    EXPECT_NE(tryActivate(pathfinder, 0), Response::RespOk); // the one lifted use is spent
}

TEST_F(ActivationLimitsTest, AnEarlierPowerUpTakenBackLeavesALaterOneCounted)
{
    startGame();
    Server_Card *wonder = put(players[0], QStringLiteral("Test Wonder"));
    Server_Card *card = put(players[0], QStringLiteral("Test Powerer"));
    ASSERT_EQ(tryActivate(card, 0), Response::RespOk);
    Server_Card *first = stackTop();
    ASSERT_EQ(tryActivate(card, 0), Response::RespOk);
    // The first (A:0) goes back; the second (A:0#1) stays on the stack.
    {
        CardToMove what;
        what.set_card_id(first->getId());
        GameEventStorage ges;
        ASSERT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::STACK), {&what},
                                       zone(players[0], ZoneNames::GRAVE), 0, 0),
                  Response::RespOk);
    }
    // The static leaves play: one use is still held, so the plain once-per-object limit forbids another.
    {
        CardToMove what;
        what.set_card_id(wonder->getId());
        GameEventStorage ges;
        ASSERT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::TABLE), {&what},
                                       zone(players[0], ZoneNames::GRAVE), 0, 0),
                  Response::RespOk);
    }
    EXPECT_NE(tryActivate(card, 0), Response::RespOk);
}

TEST_F(ActivationLimitsTest, TakingBackTheExhaustActivationLeavesTheRefuelerLiftAvailable)
{
    startGame();
    Server_Card *pathfinder = put(players[0], QStringLiteral("Test Pathfinder"));
    pathfinder->exhaust(QStringLiteral("A:0"));
    put(players[0], QStringLiteral("Test Refueler"));
    ASSERT_EQ(tryActivate(pathfinder, 0), Response::RespOk);
    CardToMove what;
    what.set_card_id(stackTop()->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::STACK), {&what}, zone(players[0], ZoneNames::GRAVE),
                                   0, 0),
              Response::RespOk);
    // Nothing was activated, so the turn still has no exhaust activation on record.
    EXPECT_EQ(tryActivate(pathfinder, 0), Response::RespOk);
}

} // namespace
