/** @file continuous_keyword_zones_test.cpp
 *  @brief D3: Continuous AddKeyword, AffectedZone Stack and Graveyard: D3: Continuous AddKeyword, AffectedZone Stack
 * and Graveyard Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_gap_recorder.h"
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
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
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
    {"gizmo", "Name:Test Gizmo\nManaCost:1\nTypes:Artifact\n"},
    {"spell", "Name:Test Spell\nManaCost:2\nTypes:Instant\nA:SP$ Draw | NumCards$ 1\n"},
    {"banner", "Name:Test Banner\nManaCost:1\nTypes:Enchantment\n"
               "S:Mode$ Continuous | Affected$ Card.YouCtrl | AffectedZone$ Stack | AddKeyword$ Affinity:Artifact\n"},
};

const char *kLifelinkScripts[][2] = {
    {"zap", "Name:Test Zap\nManaCost:R\nTypes:Instant\nA:SP$ DealDamage | Defined$ You | NumDmg$ 2\n"},
    {"leech", "Name:Test Leech\nManaCost:1\nTypes:Enchantment\n"
              "S:Mode$ Continuous | Affected$ Card.YouCtrl | AffectedZone$ Stack | AddKeyword$ Lifelink\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bear", "Test Gizmo", "Test Spell", "Test Banner", "Test Zap", "Test Leech"}) {
        for (int i = 0; i < 6; ++i) {
            deck.addCard(name, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class ContinuousKeywordZonesTest : public ::testing::Test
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
        for (const auto &[path, text] : kLifelinkScripts) {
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
};

/// Pays the {2} of @p spell with no mana sources; true when the payment completed (the cost was reduced to nothing).
static bool payFree(Server_Player *player, Server_Card *spell)
{
    Command_PayCost cmd;
    cmd.set_card_id(spell->getId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    const Response::ResponseCode code = player->cmdPayCost(cmd, rc, ges);
    auto *re = dynamic_cast<Response_PayCost *>(rc.getResponseExtension());
    return code == Response::RespOk && re && re->paid();
}

TEST_F(ContinuousKeywordZonesTest, GrantedAffinityReducesTheSpellsCost)
{
    startGame();
    put(players[0], "Test Banner");
    put(players[0], "Test Gizmo");
    put(players[0], "Test Gizmo");
    Server_Card *spell = put(players[0], "Test Spell", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    EXPECT_TRUE(payFree(players[0], spell));
}

TEST_F(ContinuousKeywordZonesTest, WithoutTheBannerTheSpellCostsFull)
{
    startGame();
    put(players[0], "Test Gizmo");
    put(players[0], "Test Gizmo");
    Server_Card *spell = put(players[0], "Test Spell", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    EXPECT_FALSE(payFree(players[0], spell));
}

TEST_F(ContinuousKeywordZonesTest, AnOpponentsBannerGivesNothing)
{
    startGame();
    put(players[1], "Test Banner");
    put(players[0], "Test Gizmo");
    put(players[0], "Test Gizmo");
    Server_Card *spell = put(players[0], "Test Spell", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    EXPECT_FALSE(payFree(players[0], spell));
}

TEST_F(ContinuousKeywordZonesTest, TheGrantEndsWhenTheBannerLeaves)
{
    startGame();
    Server_Card *banner = put(players[0], "Test Banner");
    ASSERT_NE(banner, nullptr);
    CardToMove move;
    move.set_card_id(banner->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::TABLE), {&move}, zone(players[0], ZoneNames::GRAVE),
                                   0, 0),
              Response::RespOk);
    put(players[0], "Test Gizmo");
    put(players[0], "Test Gizmo");
    Server_Card *spell = put(players[0], "Test Spell", ZoneNames::STACK);
    EXPECT_FALSE(payFree(players[0], spell));
}

TEST_F(ContinuousKeywordZonesTest, TwoBannersLeaveTheCostToThePayer)
{
    // Affinity from two grantors stacks (CR 702.41b); the server does not sum a repeat, so it stays manual.
    startGame();
    put(players[0], "Test Banner");
    put(players[0], "Test Banner");
    put(players[0], "Test Gizmo");
    put(players[0], "Test Gizmo");
    Server_Card *spell = put(players[0], "Test Spell", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    EXPECT_FALSE(payFree(players[0], spell));
}

TEST_F(ContinuousKeywordZonesTest, GrantedLifelinkMakesADamagingSpellResolveByHand)
{
    startGame();
    put(players[0], "Test Leech");
    Server_Card *zap = put(players[0], "Test Zap", ZoneNames::STACK);
    ASSERT_NE(zap, nullptr);
    const int before = game->gapRecorder().total();
    GameEventStorage ges;
    resolve(players[0], zap, ges);
    EXPECT_GT(game->gapRecorder().total(), before);
    EXPECT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 1) << "refusal leaves the spell on the stack";
}

TEST_F(ContinuousKeywordZonesTest, WithoutTheGrantADamagingSpellResolves)
{
    startGame();
    Server_Card *zap = put(players[0], "Test Zap", ZoneNames::STACK);
    ASSERT_NE(zap, nullptr);
    GameEventStorage ges;
    EXPECT_EQ(resolve(players[0], zap, ges), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 0);
}

TEST_F(ContinuousKeywordZonesTest, AutomationOffLeavesItManual)
{
    startGame(false, false);
    put(players[0], "Test Banner");
    put(players[0], "Test Gizmo");
    put(players[0], "Test Gizmo");
    Server_Card *spell = put(players[0], "Test Spell", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    EXPECT_FALSE(payFree(players[0], spell));
}

} // namespace
