/** @file duration_host_leaves_test.cpp
 *  @brief `Duration$ UntilHostLeavesPlayOrEOT` on an Effect: ends with the turn or with its source, whichever is
 *         first. Made-up cards.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat_restrictions.h"
#include "game/server_counter.h"
#include "game/server_effect_statics.h"
#include "game/server_game.h"
#include "game/server_keyword_statics.h"
#include "game/server_play_permissions.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QDir>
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
#include <libcockatrice/protocol/pb/serverinfo_play_state.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_playerproperties.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/effects/effect_static.h>
#include <libcockatrice/rules/land_play_static.h>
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
    {"sled", "Name:Test Sled\nManaCost:2\nTypes:Artifact Creature Construct\nPT:2/2\nA:AB$ Effect | Cost$ 1 | "
             "StaticAbilities$ Dodge | Duration$ UntilHostLeavesPlayOrEOT\n"
             "SVar:Dodge:Mode$ CantBlockBy | ValidAttacker$ Creature.EffectSource\n"},
    {"holder", "Name:Test Holder\nManaCost:2\nTypes:Artifact Creature Construct\nPT:2/2\nA:AB$ Effect | Cost$ 1 | "
               "StaticAbilities$ Dodge | Duration$ UntilUntaps\n"
               "SVar:Dodge:Mode$ CantBlockBy | ValidAttacker$ Creature.EffectSource\n"},
    {"warden", "Name:Test Warden\nManaCost:2\nTypes:Artifact Creature Construct\nPT:2/2\nA:AB$ Effect | Cost$ 1 | "
               "StaticAbilities$ Dodge | Duration$ AsLongAsControl\n"
               "SVar:Dodge:Mode$ CantBlockBy | ValidAttacker$ Creature.EffectSource\n"},
    {"anchor", "Name:Test Anchor\nManaCost:2\nTypes:Artifact Creature Construct\nPT:2/2\nA:AB$ Effect | Cost$ 1 | "
               "StaticAbilities$ Dodge | Duration$ AsLongAsInPlay\n"
               "SVar:Dodge:Mode$ CantBlockBy | ValidAttacker$ Creature.EffectSource\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Sled", "Test Holder", "Test Warden", "Test Anchor", "Test Bear"}) {
        deck.addCard(name, "main");
    }
    return deck.writeToString_Native().toStdString();
}

class DurationHostLeavesTest : public ::testing::Test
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
                const QList<Server_Card *> before = to->getCards();
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
                for (Server_Card *card : to->getCards()) {
                    if (!before.contains(card)) {
                        return card;
                    }
                }
                return to->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }
    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    /// Activates the sled's ability, leaving it on the stack.
    Server_Card *activate(Server_Card *source)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(source->getId());
        cmd.set_ability_index(0);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(players[0]->cmdActivateAbility(cmd, rc, ges), Response::RespOk);
        return players[0]->getZones().value(ZoneNames::STACK)->getCards().last();
    }

    void resolveAbility(Server_Card *ability)
    {
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[0], ability, ges), Response::RespOk);
    }

    void move(Server_Player *from, Server_Card *card, const char *fromZone, Server_Player *to, const char *toZone)
    {
        CardToMove cardToMove;
        cardToMove.set_card_id(card->getId());
        GameEventStorage ges;
        ASSERT_EQ(
            from->moveCard(ges, from->getZones().value(fromZone), {&cardToMove}, to->getZones().value(toZone), 0, 0),
            Response::RespOk);
        game->recomputeStatics(ges);
    }

    int activeStatics()
    {
        return serverrules::effectStaticSources(game, server.library).size();
    }
};

} // namespace

TEST_F(DurationHostLeavesTest, SupportCheck)
{
    const QMap<QString, QString> svars{{"Dodge", "Mode$ CantBlockBy | ValidAttacker$ Creature.EffectSource"},
                                       {"Play", "Mode$ Continuous | MayPlay$ True | Affected$ Card.IsRemembered | "
                                                "AffectedZone$ Exile"}};
    const auto parse = [&svars](const char *line) {
        return rules::EffectStaticSpec::parse(rules::ScriptAbility::parse(line), svars);
    };
    const rules::EffectStaticSpec spec =
        parse("DB$ Effect | StaticAbilities$ Dodge | Duration$ UntilHostLeavesPlayOrEOT");
    EXPECT_TRUE(spec.supported());
    EXPECT_TRUE(spec.untilHostLeaves);
    EXPECT_FALSE(parse("DB$ Effect | StaticAbilities$ Play | RememberObjects$ Remembered | "
                       "Duration$ UntilHostLeavesPlayOrEOT")
                     .supported()); // a stored permission would outlive the host
}

TEST_F(DurationHostLeavesTest, EndsWhenTheHostLeavesAndStaysEnded)
{
    startGame();
    Server_Card *sled = put(players[0], "Test Sled", ZoneNames::TABLE);
    resolveAbility(activate(sled));
    ASSERT_EQ(activeStatics(), 1);
    move(players[0], sled, ZoneNames::TABLE, players[0], ZoneNames::GRAVE);
    EXPECT_EQ(activeStatics(), 0);
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
}

TEST_F(DurationHostLeavesTest, EndsWithTheTurnWhileTheHostStays)
{
    startGame();
    Server_Card *sled = put(players[0], "Test Sled", ZoneNames::TABLE);
    resolveAbility(activate(sled));
    ASSERT_EQ(activeStatics(), 1);
    game->setActivePlayer(1);
    EXPECT_EQ(activeStatics(), 0);
}

TEST_F(DurationHostLeavesTest, SurvivesAChangeOfController)
{
    startGame();
    Server_Card *sled = put(players[0], "Test Sled", ZoneNames::TABLE);
    resolveAbility(activate(sled));
    move(players[0], sled, ZoneNames::TABLE, players[1], ZoneNames::TABLE);
    EXPECT_EQ(activeStatics(), 1);
}

TEST_F(DurationHostLeavesTest, DoesNothingWhenTheHostAlreadyLeft)
{
    startGame();
    Server_Card *sled = put(players[0], "Test Sled", ZoneNames::TABLE);
    Server_Card *ability = activate(sled);
    move(players[0], sled, ZoneNames::TABLE, players[0], ZoneNames::GRAVE);
    resolveAbility(ability);
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
}

TEST_F(DurationHostLeavesTest, UndoTakesTheEffectBack)
{
    startGame();
    Server_Card *sled = put(players[0], "Test Sled", ZoneNames::TABLE);
    resolveAbility(activate(sled));
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
}

TEST_F(DurationHostLeavesTest, SupportCheckAcceptsTheSourceTiedDurations)
{
    const QMap<QString, QString> svars{{"Dodge", "Mode$ CantBlockBy | ValidAttacker$ Creature.EffectSource"}};
    for (const char *duration : {"UntilUntaps", "AsLongAsControl", "AsLongAsInPlay"}) {
        const QString line = QStringLiteral("DB$ Effect | StaticAbilities$ Dodge | Duration$ ") + duration;
        EXPECT_TRUE(rules::EffectStaticSpec::parse(rules::ScriptAbility::parse(line), svars).supported()) << duration;
    }
}

TEST_F(DurationHostLeavesTest, UntilUntapsHoldsWhileTappedAndLapsesOnUntap)
{
    startGame();
    Server_Card *holder = put(players[0], "Test Holder", ZoneNames::TABLE);
    holder->setTapped(true);
    resolveAbility(activate(holder));
    ASSERT_EQ(activeStatics(), 1);
    EXPECT_NE(game->getEffectStatics().first().duration.kind,
              serverrules::Duration::Kind::Permanent); // no emblem for a source-tied effect
    holder->setTapped(false);
    GameEventStorage ges;
    game->recomputeStatics(ges);
    EXPECT_EQ(activeStatics(), 0);
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
}

TEST_F(DurationHostLeavesTest, UntilUntapsDoesNothingWhenTheSourceIsUntapped)
{
    startGame();
    Server_Card *holder = put(players[0], "Test Holder", ZoneNames::TABLE);
    resolveAbility(activate(holder));
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
}

TEST_F(DurationHostLeavesTest, AsLongAsControlLapsesWithAChangeOfController)
{
    startGame();
    Server_Card *warden = put(players[0], "Test Warden", ZoneNames::TABLE);
    resolveAbility(activate(warden));
    ASSERT_EQ(activeStatics(), 1);
    move(players[0], warden, ZoneNames::TABLE, players[1], ZoneNames::TABLE);
    EXPECT_EQ(activeStatics(), 0);
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
}

TEST_F(DurationHostLeavesTest, AsLongAsInPlayOutlastsTheTurnAndAControllerChange)
{
    startGame();
    Server_Card *anchor = put(players[0], "Test Anchor", ZoneNames::TABLE);
    resolveAbility(activate(anchor));
    ASSERT_EQ(activeStatics(), 1);
    game->setActivePlayer(1);
    move(players[0], anchor, ZoneNames::TABLE, players[1], ZoneNames::TABLE);
    EXPECT_EQ(activeStatics(), 1);
    move(players[1], anchor, ZoneNames::TABLE, players[1], ZoneNames::GRAVE);
    EXPECT_EQ(activeStatics(), 0);
}

TEST_F(DurationHostLeavesTest, SourceTiedDurationsUndoAsOneUnit)
{
    startGame();
    Server_Card *anchor = put(players[0], "Test Anchor", ZoneNames::TABLE);
    resolveAbility(activate(anchor));
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
}
