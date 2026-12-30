/** @file animate_half_pt_test.cpp
 *  @brief Tests for Animate until end of turn (ANIM-S1b): support check, set P/T, added types and keywords, turn-end
 *         expiry, undo, a self animation, unsupported refusals. Made-up cards.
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
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QProcessEnvironment>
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
#include <libcockatrice/rules/animate_spec.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>


// The RNG_Abstract *rng global comes from the grouped movecard test binary, not from this file.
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
    {"powup", "Name:Test Powup\nManaCost:1 G\nTypes:Instant\nA:SP$ Animate | ValidTgts$ Creature | Power$ 5\n"},
    {"toughup", "Name:Test Toughup\nManaCost:1 G\nTypes:Instant\nA:SP$ Animate | ValidTgts$ Creature | Toughness$ 6\n"},
    {"landpow", "Name:Test Landpow\nManaCost:1 G\nTypes:Instant\nA:SP$ Animate | ValidTgts$ Land | Power$ 3 | Types$ Creature\n"},
    {"meadow", "Name:Test Meadow\nTypes:Land\n"},
    {"permtough", "Name:Test Permtough\nManaCost:1 G\nTypes:Instant\nA:SP$ Animate | ValidTgts$ Creature | Toughness$ 7 | Duration$ Permanent\n"},
    {"star", "Name:Test Star\nManaCost:1 G\nTypes:Creature Bear\nPT:*/3\n"},
    {"sita",
     "Name:Test Sita\nManaCost:1 G\nTypes:Creature Bear\nPT:1/1\n"
     "A:AB$ PutCounter | Cost$ 0 | Defined$ Self | CounterType$ P1P1 | CounterNum$ 2 | SubAbility$ DBAnimateAll\n"
     "SVar:DBAnimateAll:DB$ Animate | Power$ Y | Toughness$ Y | Defined$ Valid Creature.YouCtrl+Other\n"
     "SVar:Y:Count$CardPower\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Powup", "Test Toughup", "Test Landpow", "Test Permtough", "Test Sita", "Test Star", "Test Bear", "Test Meadow"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 6; ++i) {
        deck.addCard(i % 2 ? "Test Bear" : "Test Meadow", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class AnimateHalfPtTest : public ::testing::Test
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

    /// Activates ability @p index of @p card and resolves the token it puts on the stack.
    Response::ResponseCode
    activateAndResolve(Server_Player *player, Server_Card *card, int index, GameEventStorage &ges)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(card->getId());
        cmd.set_ability_index(index);
        ResponseContainer rc(0);
        const Response::ResponseCode code = player->cmdActivateAbility(cmd, rc, ges);
        if (code != Response::RespOk) {
            return code;
        }
        return resolve(player, player->getZones().value(ZoneNames::STACK)->getCards().last(), ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }
};

TEST_F(AnimateHalfPtTest, SupportCheck)
{
    using rules::ScriptAbility;
    const auto reasons = [](const char *line) {
        return rules::checkAbilityLink(ScriptAbility::parse(line), false, nullptr);
    };
    EXPECT_TRUE(reasons("SP$ Animate | ValidTgts$ Creature | Power$ 5").isEmpty());
    EXPECT_TRUE(reasons("SP$ Animate | ValidTgts$ Creature | Toughness$ 6").isEmpty());
    EXPECT_TRUE(reasons("AB$ Animate | Defined$ Self | Toughness$ 4 | Types$ Creature").isEmpty());
    EXPECT_FALSE(reasons("SP$ AnimateAll | ValidCards$ Land | Power$ 3").isEmpty());
    EXPECT_FALSE(reasons("SP$ Animate | Defined$ Remembered | Power$ 3").isEmpty());
}

TEST_F(AnimateHalfPtTest, PowerAloneLeavesToughnessAndUndoTakesItBack)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Powup", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    game->recomputeStatics(ges);
    EXPECT_EQ(bear->getPT(), QString("5/2"));
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    game->recomputeStatics(ges);
    EXPECT_EQ(bear->getPT(), QString("2/2"));
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
}

// The source's own +1/+1 counters an earlier link plans are in the power a later Animate reads (Sita Varma).
TEST_F(AnimateHalfPtTest, AnAnimateAfterPlannedCountersReadsTheSourcesRaisedPower)
{
    startGame();
    Server_Card *sita = put(players[0], "Test Sita", ZoneNames::TABLE);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    GameEventStorage ges;
    ASSERT_EQ(activateAndResolve(players[0], sita, 0, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    game->recomputeStatics(ges);
    EXPECT_EQ(bear->getPT(), QString("2/2"));
    ASSERT_EQ(activateAndResolve(players[0], sita, 0, ges), Response::RespOk) << refusalOf(ges).toStdString();
    game->recomputeStatics(ges);
    EXPECT_EQ(bear->getPT(), QString("3/3"));
}

TEST_F(AnimateHalfPtTest, ToughnessAloneLeavesPowerAndLapsesAtEndOfTurn)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Toughup", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    game->recomputeStatics(ges);
    EXPECT_EQ(bear->getPT(), QString("2/6"));
    game->setActivePlayer(1);
    EXPECT_EQ(bear->getPT(), QString("2/2"));
}

TEST_F(AnimateHalfPtTest, APermanentWithNoPrintedPtIsLeftToHand)
{
    startGame();
    Server_Card *land = put(players[0], "Test Meadow", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Landpow", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, land), Response::RespOk);
    GameEventStorage ges;
    resolve(players[0], spell, ges);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
    EXPECT_TRUE(land->getPT().isEmpty());
}

TEST_F(AnimateHalfPtTest, TwoOneStatAnimationsStackOnEachSide)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    for (const char *name : {"Test Powup", "Test Toughup"}) {
        Server_Card *spell = put(players[0], name, ZoneNames::STACK);
        ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
        game->recomputeStatics(ges);
    }
    EXPECT_EQ(bear->getPT(), QString("5/6"));
}

TEST_F(AnimateHalfPtTest, PermanentSideSurvivesTheEndOfTurnTheTemporaryOneDoesNot)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    for (const char *name : {"Test Permtough", "Test Powup"}) {
        Server_Card *spell = put(players[0], name, ZoneNames::STACK);
        ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
        game->recomputeStatics(ges);
    }
    EXPECT_EQ(bear->getPT(), QString("5/7"));
    game->setActivePlayer(1);
    EXPECT_EQ(bear->getPT(), QString("2/7"));
}

TEST_F(AnimateHalfPtTest, AStarPrintedSideIsLeftToHand)
{
    startGame();
    Server_Card *star = put(players[0], "Test Star", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Toughup", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, star), Response::RespOk);
    GameEventStorage ges;
    resolve(players[0], spell, ges);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
}

TEST_F(AnimateHalfPtTest, SummaryNamesOnlyTheSideThatIsSet)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Powup", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    const QString summary = game->eotSummaryOf(players[0]->getPlayerId(), bear->getId());
    EXPECT_TRUE(summary.contains(QStringLiteral("power becomes 5"))) << summary.toStdString();
    EXPECT_FALSE(summary.contains(QStringLiteral("5/0"))) << summary.toStdString();
}

} // namespace
