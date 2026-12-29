/** @file train_t5a_gate_svar_compare_b_test.cpp
 *  @brief T5a gate SVar compare B: a spell's CheckSVar$ / SVarCompare$ is measured when the spell is cast.
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_cast_restrictions.h"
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
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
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
    // "Cast this spell only if you control a creature": one creature is enough for the GE1 default.
    {"gate", "Name:Test Gate\nManaCost:no cost\nTypes:Instant\n"
             "A:SP$ GainLife | LifeAmount$ 2 | CheckSVar$ X | SVarCompare$ GE1\n"
             "SVar:X:Count$Valid Creature.YouCtrl\n"},
    // "Cast this spell only if you control an artifact": IsPresent$ on a spell line is a cast restriction too.
    {"present", "Name:Test Present\nManaCost:no cost\nTypes:Instant\n"
                "A:SP$ GainLife | LifeAmount$ 2 | IsPresent$ Artifact.YouCtrl\n"},
    {"relic", "Name:Test Relic\nManaCost:1\nTypes:Artifact\n"},
    // #1974: ConditionPresent$ is judged at resolve, never at cast: only IsPresent$ refuses the cast.
    {"mixed", "Name:Test Mixed\nManaCost:no cost\nTypes:Instant\n"
              "A:SP$ GainLife | LifeAmount$ 2 | IsPresent$ Artifact.YouCtrl | ConditionPresent$ Creature.YouCtrl\n"},
    // A cast restriction the server can't read refuses rather than letting the cast through.
    {"odd", "Name:Test Odd\nManaCost:no cost\nTypes:Instant\n"
            "A:SP$ GainLife | LifeAmount$ 2 | IsPresent$ Card.NoSuchProperty\n"},
    // #1919: Condition$ is judged when the spell resolves ("if there are four card types ..."), never at cast.
    {"delirium", "Name:Test Delirium\nManaCost:no cost\nTypes:Instant\n"
                 "A:SP$ GainLife | LifeAmount$ 2 | Condition$ Delirium | CheckSVar$ X | SVarCompare$ GE1\n"
                 "SVar:X:Count$Valid Creature.YouCtrl\n"},
    // A count the rules can never measure: the card is manual (script support), so the cast isn't refused.
    // A count the rules can measure, but not on this board (no targeted card): refuse rather than guess.
    {"blind", "Name:Test Blind\nManaCost:no cost\nTypes:Instant\n"
              "A:SP$ GainLife | LifeAmount$ 2 | CheckSVar$ X\n"
              "SVar:X:Targeted$CardPower\n"},
    {"foggy", "Name:Test Foggy\nManaCost:no cost\nTypes:Instant\n"
              "A:SP$ GainLife | LifeAmount$ 2 | CheckSVar$ X\n"
              "SVar:X:Count$NoSuchThing\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 24; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (const char *name : {"Test Gate", "Test Foggy", "Test Present", "Test Delirium", "Test Relic", "Test Odd",
                             "Test Blind", "Test Mixed"}) {
        for (int i = 0; i < 2; ++i) {
            deck.addCard(name, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class CastSVarGateTest : public ::testing::Test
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

    void startGame()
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
                          .commanderRules = false,
                          .automateCardEffects = true};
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
};

TEST_F(CastSVarGateTest, SpellCastSVarGateIsMeasuredAtThePayStep)
{
    startGame();
    Server_Player *p = players[0];
    game->setActivePlayer(p->getPlayerId());
    Server_Card *gate = put(p, "Test Gate", ZoneNames::STACK);
    ASSERT_NE(gate, nullptr);
    // No creature of yours: the count is 0, below the GE1 default.
    EXPECT_FALSE(serverrules::castTimingRefusal(game, server.library, p->getPlayerId(), gate).isEmpty());
    Command_PayCost pay;
    pay.set_card_id(gate->getId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    EXPECT_EQ(p->cmdPayCost(pay, rc, ges), Response::RespContextError); // refused; nothing paid
    // One creature makes the gate hold.
    ASSERT_NE(put(p, "Test Bear"), nullptr);
    EXPECT_TRUE(serverrules::castTimingRefusal(game, server.library, p->getPlayerId(), gate).isEmpty());
}

TEST_F(CastSVarGateTest, AnUnmeasurableGateIsLeftToThePlayers)
{
    startGame();
    Server_Player *p = players[0];
    game->setActivePlayer(p->getPlayerId());
    Server_Card *foggy = put(p, "Test Foggy", ZoneNames::STACK);
    ASSERT_NE(foggy, nullptr);
    EXPECT_TRUE(serverrules::castTimingRefusal(game, server.library, p->getPlayerId(), foggy).isEmpty());
}

TEST_F(CastSVarGateTest, AGateTheBoardCannotJudgeNowRefusesWithAReason)
{
    // #1919: a measurable gate that is Unknown on this board refuses rather than guess; the players cast it by hand.
    startGame();
    Server_Player *p = players[0];
    game->setActivePlayer(p->getPlayerId());
    Server_Card *blind = put(p, "Test Blind", ZoneNames::STACK);
    ASSERT_NE(blind, nullptr);
    const QString why = serverrules::castTimingRefusal(game, server.library, p->getPlayerId(), blind);
    EXPECT_TRUE(why.contains(QLatin1String("Can't tell"))) << why.toStdString();
    Command_PayCost pay;
    pay.set_card_id(blind->getId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    EXPECT_EQ(p->cmdPayCost(pay, rc, ges), Response::RespContextError);
}

TEST_F(CastSVarGateTest, PresenceGatesTheCastButConditionWaitsForResolution)
{
    startGame();
    Server_Player *p = players[0];
    game->setActivePlayer(p->getPlayerId());
    Server_Card *present = put(p, "Test Present", ZoneNames::STACK);
    Server_Card *delirium = put(p, "Test Delirium", ZoneNames::STACK);
    ASSERT_NE(present, nullptr);
    ASSERT_NE(delirium, nullptr);
    // No artifact: the IsPresent$ cast restriction refuses; one artifact lets it through.
    EXPECT_FALSE(serverrules::castTimingRefusal(game, server.library, p->getPlayerId(), present).isEmpty());
    ASSERT_NE(put(p, "Test Relic"), nullptr);
    EXPECT_TRUE(serverrules::castTimingRefusal(game, server.library, p->getPlayerId(), present).isEmpty());
    // No creature: the SVar pair refuses; Condition$ Delirium plays no part in that.
    EXPECT_FALSE(serverrules::castTimingRefusal(game, server.library, p->getPlayerId(), delirium).isEmpty());
    // One creature: the SVar pair holds, and the unmet Delirium (no graveyard) still doesn't refuse the cast.
    ASSERT_NE(put(p, "Test Bear"), nullptr);
    EXPECT_TRUE(serverrules::castTimingRefusal(game, server.library, p->getPlayerId(), delirium).isEmpty());
}

// #1974: the resolver's ConditionPresent$ is not a cast restriction: an IsPresent$ that holds lets the cast
// through even when the resolve-time condition does not hold yet.
TEST_F(CastSVarGateTest, AResolveConditionDoesNotRefuseTheCast)
{
    startGame();
    Server_Player *p = players[0];
    game->setActivePlayer(p->getPlayerId());
    Server_Card *mixed = put(p, "Test Mixed", ZoneNames::STACK);
    ASSERT_NE(mixed, nullptr);
    // No artifact: the cast-time IsPresent$ refuses.
    EXPECT_FALSE(serverrules::castTimingRefusal(game, server.library, p->getPlayerId(), mixed).isEmpty());
    ASSERT_NE(put(p, "Test Relic"), nullptr);
    // The artifact is there: the cast goes through, though no creature is (the ConditionPresent$ is a resolve gate).
    EXPECT_TRUE(serverrules::castTimingRefusal(game, server.library, p->getPlayerId(), mixed).isEmpty());
}

TEST_F(CastSVarGateTest, AnUnreadableCastRestrictionRefusesWithAReason)
{
    startGame();
    Server_Player *p = players[0];
    game->setActivePlayer(p->getPlayerId());
    Server_Card *odd = put(p, "Test Odd", ZoneNames::STACK);
    ASSERT_NE(odd, nullptr);
    const QString why = serverrules::castTimingRefusal(game, server.library, p->getPlayerId(), odd);
    EXPECT_TRUE(why.contains(QLatin1String("Can't read"))) << why.toStdString();
}

} // namespace
