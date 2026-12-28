/** @file train_t5b_effect_static_prohibit_b_test.cpp
 *  @brief T5b Effect-hosted restriction statics at runtime: CantTarget refuses targeting, CantSacrifice stops a
 *         sacrifice, CantPutCounter stops a counter and IgnoreLegendRule exempts a permanent. Made-up cards.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_cant_actions.h"
#include "game/server_cant_target.h"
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
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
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
    {"bolt", "Name:Test Bolt\nManaCost:R\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Creature | NumDmg$ 3\n"},
    {"notarget", "Name:Test No Target\nManaCost:1 U\nTypes:Instant\nA:SP$ Effect | ValidTgts$ Creature | "
                 "RememberObjects$ Targeted | ForgetOnMoved$ Battlefield | IsCurse$ True | StaticAbilities$ NoTarget\n"
                 "SVar:NoTarget:Mode$ CantTarget | ValidTarget$ Card.IsRemembered | ValidSA$ Spell\n"},
    {"nosac", "Name:Test No Sac\nManaCost:1 B\nTypes:Instant\nA:SP$ Effect | ValidTgts$ Creature | "
              "RememberObjects$ Targeted | ForgetOnMoved$ Battlefield | IsCurse$ True | StaticAbilities$ NoSac\n"
              "SVar:NoSac:Mode$ CantSacrifice | ValidCard$ Card.IsRemembered\n"},
    {"nocounter",
     "Name:Test No Counter\nManaCost:1 G\nTypes:Instant\nA:SP$ Effect | ValidTgts$ Creature | "
     "RememberObjects$ Targeted | ForgetOnMoved$ Battlefield | IsCurse$ True | StaticAbilities$ NoCounter\n"
     "SVar:NoCounter:Mode$ CantPutCounter | ValidCard$ Card.IsRemembered | CounterType$ P1P1\n"},
    {"nolegend", "Name:Test No Legend\nManaCost:1 W\nTypes:Instant\nA:SP$ Effect | ValidTgts$ Creature | "
                 "RememberObjects$ Targeted | ForgetOnMoved$ Battlefield | IsCurse$ True | StaticAbilities$ NoLegend\n"
                 "SVar:NoLegend:Mode$ IgnoreLegendRule | ValidCard$ Card.IsRemembered\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 4; ++i) {
        for (const char *name :
             {"Test Bear", "Test Bolt", "Test No Target", "Test No Sac", "Test No Counter", "Test No Legend"}) {
            deck.addCard(name, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class EffectStaticProhibitBTest : public ::testing::Test
{
protected:
    QuietRng testRng;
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

    /// Moves the first card called @p name from hand or library to @p zone.
    static Server_Card *put(Server_Player *player, const QString &name, const char *zone = ZoneNames::TABLE)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            Server_CardZone *source = player->getZones().value(from);
            Server_CardZone *to = player->getZones().value(zone);
            const QList<Server_Card *> cards = source->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() != name) {
                    continue;
                }
                const QList<Server_Card *> before = to->getCards();
                CardToMove move;
                move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, source, {&move}, to, 0, 0), Response::RespOk);
                for (Server_Card *moved : to->getCards()) {
                    if (!before.contains(moved)) {
                        return moved;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static Response::ResponseCode arrow(Server_Player *player, Server_Card *spell, Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(player->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static QString noticeText(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                return QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        return {};
    }

    /// Casts @p name for @p target (when given) from hand and resolves it.
    void castAndResolve(Server_Player *player, const QString &name, Server_Card *target = nullptr)
    {
        Server_Card *spell = put(player, name, ZoneNames::STACK);
        ASSERT_NE(spell, nullptr);
        if (target) {
            ASSERT_EQ(arrow(player, spell, target), Response::RespOk);
        }
        GameEventStorage ges;
        ASSERT_EQ(resolve(player, spell, ges), Response::RespOk) << noticeText(ges).toStdString();
    }
};

} // namespace

TEST_F(EffectStaticProhibitBTest, EffectHostedCantTargetRefusesTargeting)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear");
    Server_Card *bolt = put(players[0], "Test Bolt", ZoneNames::STACK);
    ASSERT_NE(bolt, nullptr);
    EXPECT_TRUE(serverrules::cantTargetCardRefusal(game, server.library, players[0], bolt, bear).isEmpty());
    castAndResolve(players[0], "Test No Target", bear);
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    EXPECT_FALSE(serverrules::cantTargetCardRefusal(game, server.library, players[0], bolt, bear).isEmpty())
        << "the Effect's CantTarget covers the remembered creature";
}

TEST_F(EffectStaticProhibitBTest, EffectHostedCantSacrificeStopsTheSacrificeAndUndoes)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear");
    EXPECT_TRUE(serverrules::canSacrifice(bear, false));
    castAndResolve(players[0], "Test No Sac", bear);
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    EXPECT_FALSE(serverrules::canSacrifice(bear, false)) << "the Effect's CantSacrifice covers the remembered creature";
    // The Effect is one undo unit: after the undo the creature can be sacrificed again.
    Command_UndoResolve undo;
    ResponseContainer rc(0);
    GameEventStorage undoGes;
    ASSERT_EQ(players[0]->cmdUndoResolve(undo, rc, undoGes), Response::RespOk);
    EXPECT_TRUE(serverrules::canSacrifice(bear, false));
}

TEST_F(EffectStaticProhibitBTest, EffectHostedCantPutCounterStopsTheCounter)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear");
    EXPECT_TRUE(serverrules::canPutCounter(bear, "+1/+1"));
    castAndResolve(players[0], "Test No Counter", bear);
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    EXPECT_FALSE(serverrules::canPutCounter(bear, "+1/+1"))
        << "the Effect's CantPutCounter covers the remembered creature";
    EXPECT_TRUE(serverrules::canPutCounter(bear, "-1/-1")) << "only the named counter type is stopped";
}

TEST_F(EffectStaticProhibitBTest, EffectHostedIgnoreLegendRuleExemptsThePermanent)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear");
    EXPECT_TRUE(serverrules::legendRuleApplies(bear));
    castAndResolve(players[0], "Test No Legend", bear);
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    EXPECT_FALSE(serverrules::legendRuleApplies(bear))
        << "the Effect's IgnoreLegendRule covers the remembered creature";
}
