/** @file train_t8_760_putcounter_divide_and_random_test.cpp
 *  @brief PutCounter DividedUpTo$ True: "distribute up to that many counters among any number of targets" (Lathiel,
 *         the Bounteous Dawn). The caster answers one amount per target, none to all of the total. Made-up cards.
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
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QProcessEnvironment>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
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
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"golem", "Name:Test Golem\nManaCost:4\nTypes:Creature Golem\nPT:4/4\n"},
    {"spread", "Name:Test Spread\nManaCost:G\nTypes:Instant\n"
               "A:SP$ PutCounter | ValidTgts$ Creature | CounterType$ P1P1 | TargetMin$ 0 | TargetMax$ 3 | "
               "DividedAsYouChoose$ 3 | DividedUpTo$ True\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 6; ++i) {
        for (const char *name : {"Test Bear", "Test Golem", "Test Spread"}) {
            deck.addCard(name, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class UpToDividedTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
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

    void startGame(bool automate = true)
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

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }
};

} // namespace

namespace
{
class UpToDividedFlowTest : public UpToDividedTest
{
protected:
    static Response::ResponseCode divide(Server_Player *player, unsigned promptId, std::initializer_list<int> amounts)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(promptId);
        for (int a : amounts) {
            cmd.add_amount(a);
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdPromptResponse(cmd, rc, ges);
    }
    unsigned pendingId() const
    {
        return game->getPendingResolve() ? game->getPendingResolve()->promptId : 0;
    }
    static int counters(const Server_Card *card)
    {
        int n = 0;
        for (const int each : card->getCounters()) {
            n += each;
        }
        return n;
    }
    /// Casts @p name on the stack of player 0 and draws one arrow per target, in order.
    Server_Card *cast(const char *name, std::initializer_list<Server_ArrowTarget *> targets)
    {
        Server_Card *spell = put(players[0], name, ZoneNames::STACK);
        for (Server_ArrowTarget *t : targets) {
            EXPECT_EQ(arrow(players[0], spell, t), Response::RespOk);
        }
        return spell;
    }
};
} // namespace

TEST_F(UpToDividedFlowTest, SupportCheckReadsOnlyTheTargetedFormOfOneKind)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    const char *base = "DB$ PutCounter | ValidTgts$ Creature.Other | CounterType$ P1P1 | TargetMin$ 0 | TargetMax$ 3 | "
                       "DividedAsYouChoose$ 3 | ";
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(QString::fromLatin1(base) + "DividedUpTo$ True")), QStringList{});
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse(QString::fromLatin1(base) + "DividedUpTo$ False"))
                    .contains("param:PutCounter.DividedUpTo"));
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse("DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | "
                                                      "DividedAsYouChoose$ 3 | DividedUpTo$ True"))
                    .contains("param:PutCounter.DividedUpTo"));
}

TEST_F(UpToDividedFlowTest, ThePlayerChoosesAnyTotalUpToTheLimitAndUndoRemovesIt)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *golem = put(players[2], "Test Golem", ZoneNames::TABLE);
    Server_Card *spell = cast("Test Spread", {bear, golem});
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::PickAmounts);
    const unsigned id = pendingId();
    EXPECT_EQ(divide(players[0], id, {2, 2}), Response::RespContextError); // 4 is more than 3
    EXPECT_EQ(counters(bear), 0);
    EXPECT_EQ(divide(players[0], id, {0, 2}), Response::RespContextError); // CR 601.2d: each target gets at least 1
    EXPECT_EQ(divide(players[0], id, {0, 0}), Response::RespContextError);
    EXPECT_EQ(counters(bear), 0);
    EXPECT_EQ(divide(players[0], id, {1, 1}), Response::RespOk); // fewer than 3 in all
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(counters(bear), 1);
    EXPECT_EQ(counters(golem), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(counters(bear), 0);
    EXPECT_EQ(counters(golem), 0);
}

TEST_F(UpToDividedFlowTest, NoTargetsPutsNothing)
{
    startGame();
    Server_Card *spell = cast("Test Spread", {});
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(game->getPendingResolve(), nullptr);
}

TEST_F(UpToDividedFlowTest, LathielScriptShapeIsSupported)
{
    const QString text = QStringLiteral(
        "Name:Test Dawn\nManaCost:2 G W\nTypes:Legendary Creature Unicorn\nPT:2/2\nK:Lifelink\n"
        "T:Mode$ Phase | Phase$ End of Turn | TriggerZones$ Battlefield | CheckSVar$ X | Execute$ TrigPutCounter | "
        "TriggerDescription$ x\n"
        "SVar:TrigPutCounter:DB$ PutCounter | ValidTgts$ Creature.Other | CounterType$ P1P1 | TargetMin$ 0 | "
        "TargetMax$ X | DividedAsYouChoose$ X | DividedUpTo$ True\n"
        "SVar:X:Count$LifeYouGainedThisTurn\n");
    const rules::FaceSupport s = rules::checkSupport(rules::CardScript::parse(text).faces[0]);
    for (const auto &t : s.abilities) {
        EXPECT_TRUE(t.supported) << t.reasons.join(",").toStdString();
    }
    EXPECT_FALSE(s.abilities.isEmpty());
}
