/** @file prevent_damage_params_test.cpp
 *  @brief PreventDamage DividedAsYouChoose$: the caster divides one prevention shield among several targets through a
 *         DIVIDE prompt (cards and players); PreventionSubAbility$ stays manual. Uses made-up scripts only.
 *  @ingroup Tests
 */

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

#include <QList>
#include <QString>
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
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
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
    {"golem", "Name:Test Golem\nManaCost:4\nTypes:Creature Golem\nPT:4/4\n"},
    {"dward",
     "Name:Test Divided Ward\nManaCost:W\nTypes:Instant\n"
     "A:SP$ PreventDamage | ValidTgts$ Any | TargetMin$ 1 | TargetMax$ 3 | Amount$ 4 | DividedAsYouChoose$ 4\n"},
    {"xward", "Name:Test X Ward\nManaCost:W\nTypes:Instant\n"
              "A:SP$ PreventDamage | ValidTgts$ Any | TargetMin$ 1 | TargetMax$ 3 | DividedAsYouChoose$ X\n"
              "SVar:X:Number$3\n"},
    {"zeroward", "Name:Test Zero Ward\nManaCost:W\nTypes:Instant\n"
                 "A:SP$ PreventDamage | ValidTgts$ Any | TargetMax$ 3 | DividedAsYouChoose$ X\nSVar:X:Number$0\n"},
    {"tinyward", "Name:Test Tiny Ward\nManaCost:W\nTypes:Instant\n"
                 "A:SP$ PreventDamage | ValidTgts$ Any | TargetMax$ 3 | DividedAsYouChoose$ 1\n"},
    {"plainward",
     "Name:Test Plain Ward\nManaCost:W\nTypes:Instant\nA:SP$ PreventDamage | ValidTgts$ Any | Amount$ 2\n"},
    {"manyward", "Name:Test Many Ward\nManaCost:W\nTypes:Instant\n"
                 "A:SP$ PreventDamage | ValidTgts$ Any | TargetMax$ 2 | Amount$ 2\n"},
    {"subward", "Name:Test Sub Ward\nManaCost:W\nTypes:Instant\n"
                "A:SP$ PreventDamage | ValidTgts$ Any | Amount$ 2 | PreventionSubAbility$ DBGain\n"
                "SVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ 2\n"},
    {"bolt", "Name:Test Bolt\nManaCost:R\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Any | NumDmg$ 3\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Divided Ward", "Test X Ward", "Test Zero Ward", "Test Tiny Ward", "Test Plain Ward",
                             "Test Many Ward", "Test Sub Ward", "Test Bolt", "Test Bolt"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 6; ++i) {
        deck.addCard("Test Bear", "main");
        deck.addCard("Test Golem", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class PreventDamageParamsTest : public ::testing::Test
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

    static int life(Server_Player *player)
    {
        return player->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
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
};

TEST_F(PreventDamageParamsTest, DividedShieldSplitsAmongACreatureAndAPlayerThenUndoes)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear");
    Server_Card *ward = put(players[0], "Test Divided Ward", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], ward, bear), Response::RespOk);
    ASSERT_EQ(arrow(players[0], ward, players[2]), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], ward, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_NE(game->getPendingResolve(), nullptr);
    const PromptSpec &spec = game->getPendingResolve()->spec;
    EXPECT_EQ(spec.kind, PromptSpec::Divide);
    EXPECT_EQ(spec.total, 4);
    ASSERT_EQ(spec.options.size(), 2);
    EXPECT_EQ(spec.options[0].suggested + spec.options[1].suggested, 4);
    // Nothing is shielded until the caster answers.
    EXPECT_EQ(game->preventShieldOf(1, bear->getId()), 0);
    const unsigned id = pendingId();
    EXPECT_EQ(divide(players[0], id, {2, 3}), Response::RespContextError);       // sums to 5
    EXPECT_EQ(divide(players[0], id, {4, 0}), Response::RespContextError);       // every target gets at least 1
    EXPECT_EQ(divide(players[1], id, {3, 1}), Response::RespFunctionNotAllowed); // not the caster
    EXPECT_EQ(game->preventShieldOf(2, -1), 0);
    ASSERT_EQ(divide(players[0], id, {3, 1}), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->preventShieldOf(1, bear->getId()), 3);
    EXPECT_EQ(game->preventShieldOf(2, -1), 1);

    // The shares work: a bolt at the creature loses 3, a bolt at the player loses 1 of its 3.
    Server_Card *bolt = put(players[0], "Test Bolt", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], bolt, bear), Response::RespOk);
    GameEventStorage ges2;
    ASSERT_EQ(resolve(players[0], bolt, ges2), Response::RespOk) << refusalOf(ges2).toStdString();
    EXPECT_EQ(bear->getDamage(), 0);
    Server_Card *bolt2 = put(players[0], "Test Bolt", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], bolt2, players[2]), Response::RespOk);
    GameEventStorage ges3;
    ASSERT_EQ(resolve(players[0], bolt2, ges3), Response::RespOk) << refusalOf(ges3).toStdString();
    EXPECT_EQ(life(players[2]), 38);

    // Undo the two bolts, then the ward itself: one unit takes back both shields.
    ASSERT_EQ(undoResolve(players[0], ges), Response::RespOk);
    ASSERT_EQ(undoResolve(players[0], ges), Response::RespOk);
    EXPECT_EQ(life(players[2]), 40);
    EXPECT_EQ(game->preventShieldOf(2, -1), 1);
    ASSERT_EQ(undoResolve(players[0], ges), Response::RespOk);
    EXPECT_EQ(game->preventShieldOf(1, bear->getId()), 0);
    EXPECT_EQ(game->preventShieldOf(2, -1), 0);
}

TEST_F(PreventDamageParamsTest, OneTargetTakesTheWholeTotalWithoutAsking)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear");
    Server_Card *ward = put(players[0], "Test Divided Ward", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], ward, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], ward, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->preventShieldOf(1, bear->getId()), 4);
}

TEST_F(PreventDamageParamsTest, ComputedTotalIsDividedAmongThreeTargets)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear");
    Server_Card *golem = put(players[2], "Test Golem");
    Server_Card *ward = put(players[0], "Test X Ward", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], ward, bear), Response::RespOk);
    ASSERT_EQ(arrow(players[0], ward, golem), Response::RespOk);
    ASSERT_EQ(arrow(players[0], ward, players[0]), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], ward, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->spec.total, 3);
    ASSERT_EQ(divide(players[0], pendingId(), {1, 1, 1}), Response::RespOk);
    EXPECT_EQ(game->preventShieldOf(1, bear->getId()), 1);
    EXPECT_EQ(game->preventShieldOf(2, golem->getId()), 1);
    EXPECT_EQ(game->preventShieldOf(0, -1), 1);
}

TEST_F(PreventDamageParamsTest, MoreTargetsThanTheTotalIsRefusedAndChangesNothing)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear");
    Server_Card *ward = put(players[0], "Test Tiny Ward", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], ward, bear), Response::RespOk);
    ASSERT_EQ(arrow(players[0], ward, players[2]), Response::RespOk);
    GameEventStorage ges;
    EXPECT_EQ(resolve(players[0], ward, ges), Response::RespContextError);
    EXPECT_FALSE(refusalOf(ges).isEmpty());
    EXPECT_EQ(game->preventShieldOf(1, bear->getId()), 0);
    EXPECT_EQ(game->preventShieldOf(2, -1), 0);
}

TEST_F(PreventDamageParamsTest, ZeroTotalIsRefusedAndChangesNothing)
{
    startGame();
    Server_Card *ward = put(players[0], "Test Zero Ward", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], ward, players[1]), Response::RespOk);
    GameEventStorage ges;
    EXPECT_EQ(resolve(players[0], ward, ges), Response::RespContextError);
    EXPECT_EQ(game->preventShieldOf(1, -1), 0);
}

TEST_F(PreventDamageParamsTest, UndividedShieldAndSeveralArrowsStayManual)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear");
    Server_Card *ward = put(players[0], "Test Many Ward", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], ward, bear), Response::RespOk);
    ASSERT_EQ(arrow(players[0], ward, players[2]), Response::RespOk);
    GameEventStorage ges;
    resolve(players[0], ward, ges);
    EXPECT_EQ(game->preventShieldOf(1, bear->getId()), 0);
    EXPECT_EQ(game->preventShieldOf(2, -1), 0);
}

TEST_F(PreventDamageParamsTest, SingleTargetShieldIsUnchanged)
{
    startGame();
    Server_Card *ward = put(players[0], "Test Plain Ward", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], ward, players[1]), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], ward, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(game->preventShieldOf(1, -1), 2);
}

TEST_F(PreventDamageParamsTest, PreventionSubAbilityStaysManual)
{
    const QStringList reasons = rules::checkAbilityLink(
        rules::ScriptAbility::parse("SP$ PreventDamage | ValidTgts$ Any | Amount$ 2 | PreventionSubAbility$ DBGain"));
    EXPECT_TRUE(reasons.contains("param:PreventDamage.PreventionSubAbility")) << reasons.join(",").toStdString();
    startGame();
    Server_Card *ward = put(players[0], "Test Sub Ward", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], ward, players[1]), Response::RespOk);
    GameEventStorage ges;
    resolve(players[0], ward, ges);
    EXPECT_EQ(game->preventShieldOf(1, -1), 0);
}

TEST_F(PreventDamageParamsTest, DividedSupportCheck)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(
                  "SP$ PreventDamage | ValidTgts$ Any | TargetMax$ 3 | Amount$ 4 | DividedAsYouChoose$ 4")),
              QStringList{});
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse("SP$ PreventDamage | Defined$ You | DividedAsYouChoose$ 4"))
                    .contains("param:PreventDamage.DividedAsYouChoose"));
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("SP$ PreventDamage | ValidTgts$ Any | TargetMax$ 2 | Amount$ 2"))
                     .isEmpty());
}

} // namespace
