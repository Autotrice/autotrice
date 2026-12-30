/** @file train_t8_745_delayed_end_step_condition_test.cpp
 *  @brief AtEOTCondition$ on CopyPermanent and Token: the end-step duty runs only while the named condition holds
 *         (no city's blessing; the source permanent is not the Ring-bearer). Made-up cards.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_rules_support.h"
#include "game/server_sba.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/valid_selector.h>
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
    {"brief",
     "Name:Test Brief\nManaCost:1 R\nTypes:Instant\nA:SP$ CopyPermanent | ValidTgts$ Creature | AtEOT$ Sacrifice "
     "| AtEOTCondition$ Y\nSVar:Y:Count$Blessing.0.1\n"},
    {"angelic", "Name:Test Angelic\nManaCost:3 W W\nTypes:Instant\nA:SP$ Token | TokenScript$ w_4_4_angel_flying | "
                "AtEOT$ Exile | AtEOTCondition$ Y\nSVar:Y:Count$Blessing.0.1\n"},
    {"lord", "Name:Test Lord\nManaCost:1 B\nTypes:Creature Wraith\nPT:2/2\n"
             "A:AB$ CopyPermanent | Cost$ 0 | ValidTgts$ Creature.Other | AtEOT$ Exile | AtEOTCondition$ Y\n"
             "SVar:Y:Count$Compare X EQ0.1.0\nSVar:X:Count$Valid Card.Self+IsRingbearer\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 2; ++i) {
        deck.addCard("Test Brief", "main");
        deck.addCard("Test Angelic", "main");
    }
    deck.addCard("Test Lord", "main");
    for (int i = 0; i < 6; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}
class ConditionTest : public ::testing::Test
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
        server.library.addTokenScript(
            "w_4_4_angel_flying",
            "Name:Angel Token\nManaCost:no cost\nTypes:Creature Angel\nPT:4/4\nColors:white\nK:Flying\n");
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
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

    /// Moves the first card called @p name from the library to @p zone.
    static Server_Card *put(Server_Player *player, const QString &name, const char *zone)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *to = player->getZones().value(zone);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
                return to->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static int life(Server_Player *player)
    {
        return player->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
    }

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, Server_ArrowTarget *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        if (const auto *card = dynamic_cast<Server_Card *>(target)) {
            cmd.set_target_player_id(card->getZone()->getPlayer()->getPlayerId());
            cmd.set_target_zone(card->getZone()->getName().toStdString());
            cmd.set_target_card_id(card->getId());
        } else {
            cmd.set_target_player_id(dynamic_cast<Server_Player *>(target)->getPlayerId());
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    static int count(Server_Player *player, const char *zone, const QString &name)
    {
        int n = 0;
        for (const Server_Card *card : player->getZones().value(zone)->getCards()) {
            n += card->getName() == name ? 1 : 0;
        }
        return n;
    }

    static int tokens(Server_Player *player)
    {
        int n = 0;
        for (const Server_Card *card : player->getZones().value(ZoneNames::TABLE)->getCards()) {
            n += card->getTokenScript() == QLatin1String("w_4_4_angel_flying") ? 1 : 0;
        }
        return n;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static QString refusalOf(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {
                return QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        return {};
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }
};

TEST_F(ConditionTest, SupportCheck)
{
    const auto reasons = [](const char *line, const QMap<QString, QString> *svars = nullptr) {
        return rules::checkAbilityLink(rules::ScriptAbility::parse(line), false, svars);
    };
    const char *copy = "SP$ CopyPermanent | ValidTgts$ Creature | AtEOT$ Exile | AtEOTCondition$ Y";
    const char *token = "SP$ Token | TokenScript$ w_4_4_angel_flying | AtEOT$ Exile | AtEOTCondition$ Y";
    const QString copyKey = QStringLiteral("param:CopyPermanent.AtEOTCondition");
    const QString tokenKey = QStringLiteral("token-param:Token.AtEOTCondition");
    QMap<QString, QString> blessing{{"Y", "Count$Blessing.0.1"}};
    EXPECT_FALSE(reasons(copy, &blessing).contains(copyKey));
    EXPECT_FALSE(reasons(token, &blessing).contains(tokenKey));
    QMap<QString, QString> ring{{"Y", "Count$Compare X EQ0.1.0"}, {"X", "Count$Valid Card.Self+IsRingbearer"}};
    EXPECT_FALSE(reasons(copy, &ring).contains(copyKey));
    EXPECT_TRUE(reasons(token, &ring).contains(tokenKey)); // a Token link has no source permanent to read
    // Anything else stays manual: unknown SVar text, a missing SVar, no SVars at all.
    QMap<QString, QString> other{{"Y", "Count$Valid Creature.YouCtrl"}};
    EXPECT_TRUE(reasons(copy, &other).contains(copyKey));
    EXPECT_TRUE(reasons(token, &other).contains(tokenKey));
    QMap<QString, QString> none;
    EXPECT_TRUE(reasons(copy, &none).contains(copyKey));
    EXPECT_TRUE(reasons(copy).contains(copyKey));
    // The unconditioned forms are unchanged.
    EXPECT_TRUE(reasons("SP$ CopyPermanent | ValidTgts$ Creature | AtEOT$ Exile", &none).isEmpty());
}

TEST_F(ConditionTest, CopyIsSacrificedWithoutBlessing)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Brief", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 2);
    EXPECT_EQ(game->getEndStepDuties().size(), 1);
    game->setActivePhase(10);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_TRUE(game->getEndStepDuties().isEmpty());
}

TEST_F(ConditionTest, CopyStaysWithBlessing)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Brief", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    game->setCitysBlessing(players[0]->getPlayerId(), true, ges);
    game->setActivePhase(10);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 2);
    EXPECT_TRUE(game->getEndStepDuties().isEmpty()); // the duty is spent either way
}

TEST_F(ConditionTest, CopyUndoTakesTheDutyBack)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Brief", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(game->getEndStepDuties().isEmpty());
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 1);
}

TEST_F(ConditionTest, UndoOfTheEndStepBringsBackTheDutyWithItsCondition)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Brief", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges2;
    ASSERT_EQ(resolve(players[0], spell, ges2), Response::RespOk);
    game->setActivePhase(10);
    ASSERT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk); // the end step's record is the latest
    ASSERT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 2);
    ASSERT_EQ(game->getEndStepDuties().size(), 1);
    GameEventStorage ges3;
    game->setCitysBlessing(players[0]->getPlayerId(), true, ges3);
    game->setActivePhase(10);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 2); // the reinstated duty still carries its condition
}

TEST_F(ConditionTest, TokenIsExiledWithoutBlessing)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Angelic", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_EQ(tokens(players[0]), 1);
    EXPECT_EQ(game->getEndStepDuties().size(), 1);
    game->setActivePhase(10);
    EXPECT_EQ(tokens(players[0]), 0);
    EXPECT_TRUE(game->getEndStepDuties().isEmpty());
}

TEST_F(ConditionTest, TokenStaysWithBlessingAndUndoTakesItBack)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Angelic", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    game->setCitysBlessing(players[0]->getPlayerId(), true, ges);
    game->setActivePhase(10);
    EXPECT_EQ(tokens(players[0]), 1);
    EXPECT_TRUE(game->getEndStepDuties().isEmpty());

    // Undo of a fresh resolve removes the token and its duty.
    Server_Card *again = put(players[0], "Test Angelic", ZoneNames::STACK);
    GameEventStorage ges2;
    ASSERT_EQ(resolve(players[0], again, ges2), Response::RespOk);
    ASSERT_EQ(tokens(players[0]), 2);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(tokens(players[0]), 1);
    EXPECT_TRUE(game->getEndStepDuties().isEmpty());
}

TEST_F(ConditionTest, CopyIsExiledUnlessTheSourceIsTheRingBearer)
{
    for (const bool bearer : {false, true}) {
        SCOPED_TRACE(bearer);
        delete game;
        game = nullptr;
        startGame();
        Server_Card *lord = put(players[0], "Test Lord", ZoneNames::TABLE);
        Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
        lord->setRingBearer(bearer);
        GameEventStorage ges;
        Command_ActivateAbility cmd;
        cmd.set_card_id(lord->getId());
        cmd.set_ability_index(0);
        cmd.set_pay_cost(true);
        ResponseContainer rc(0);
        ASSERT_EQ(players[0]->cmdActivateAbility(cmd, rc, ges), Response::RespOk);
        Server_Card *ability = players[0]->getZones().value(ZoneNames::STACK)->getCards().last();
        ASSERT_EQ(arrow(players[0], ability, bear), Response::RespOk);
        GameEventStorage ges2;
        ASSERT_EQ(resolve(players[0], ability, ges2), Response::RespOk) << refusalOf(ges2).toStdString();
        ASSERT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 2);
        game->setActivePhase(10);
        EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), bearer ? 2 : 1);
        EXPECT_TRUE(game->getEndStepDuties().isEmpty());
    }
}

TEST_F(ConditionTest, CopyIsExiledWhenTheSourceLeftTheBattlefield)
{
    startGame();
    Server_Card *lord = put(players[0], "Test Lord", ZoneNames::TABLE);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    lord->setRingBearer(true);
    Command_ActivateAbility cmd;
    cmd.set_card_id(lord->getId());
    cmd.set_ability_index(0);
    cmd.set_pay_cost(true);
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdActivateAbility(cmd, rc, ges), Response::RespOk);
    Server_Card *ability = players[0]->getZones().value(ZoneNames::STACK)->getCards().last();
    ASSERT_EQ(arrow(players[0], ability, bear), Response::RespOk);
    GameEventStorage ges2;
    ASSERT_EQ(resolve(players[0], ability, ges2), Response::RespOk) << refusalOf(ges2).toStdString();
    ASSERT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 2);
    // The source leaves play: it is no longer the Ring-bearer, so the copy is exiled.
    CardToMove move;
    move.set_card_id(lord->getId());
    GameEventStorage ges3;
    ASSERT_EQ(players[0]->moveCard(ges3, players[0]->getZones().value(ZoneNames::TABLE), {&move},
                                   players[0]->getZones().value(ZoneNames::GRAVE), 0, 0),
              Response::RespOk);
    game->setActivePhase(10);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_TRUE(game->getEndStepDuties().isEmpty());
}

TEST_F(ConditionTest, CopyIsExiledWhenAnOpponentTookTheSourceAndMadeItTheirRingBearer)
{
    startGame();
    Server_Card *lord = put(players[0], "Test Lord", ZoneNames::TABLE);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Command_ActivateAbility cmd;
    cmd.set_card_id(lord->getId());
    cmd.set_ability_index(0);
    cmd.set_pay_cost(true);
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdActivateAbility(cmd, rc, ges), Response::RespOk);
    Server_Card *ability = players[0]->getZones().value(ZoneNames::STACK)->getCards().last();
    ASSERT_EQ(arrow(players[0], ability, bear), Response::RespOk);
    // The opponent gains control of the source while the ability is on the stack and makes it their Ring-bearer.
    CardToMove move;
    move.set_card_id(lord->getId());
    GameEventStorage ges3;
    ASSERT_EQ(players[0]->moveCard(ges3, players[0]->getZones().value(ZoneNames::TABLE), {&move},
                                   players[1]->getZones().value(ZoneNames::TABLE), 0, 0),
              Response::RespOk);
    for (Server_Card *card : players[1]->getZones().value(ZoneNames::TABLE)->getCards()) {
        card->setRingBearer(true);
    }
    GameEventStorage ges2;
    ASSERT_EQ(resolve(players[0], ability, ges2), Response::RespOk) << refusalOf(ges2).toStdString();
    ASSERT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 2);
    game->setActivePhase(10);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 1);
}

TEST_F(ConditionTest, UndoOfAnEndStepThatOnlyKeptTheCopyBringsBackTheDuty)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Brief", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    game->setCitysBlessing(players[0]->getPlayerId(), true, ges);
    game->setActivePhase(10);
    ASSERT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 2);
    ASSERT_TRUE(game->getEndStepDuties().isEmpty());
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk); // the end step's record
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 2);
    EXPECT_EQ(game->getEndStepDuties().size(), 1);
}

} // namespace
