/** @file train_t6_effect_static_prohibit_b_test.cpp
 *  @brief T6 Effect-hosted restriction statics, second pass: `Mode$ CantPlayLand | Player$ Player.IsRemembered` is
 *         read from the players the Effect remembered (and only from an Effect that remembered one). Made-up cards.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_play_permissions.h"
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
    {"noland", "Name:Test No Land\nManaCost:1 R\nTypes:Instant\nA:SP$ Effect | ValidTgts$ Player | "
               "RememberObjects$ Targeted | StaticAbilities$ NoLand\n"
               "SVar:NoLand:Mode$ CantPlayLand | Player$ Player.IsRemembered\n"},
    // The same static with no remembered set to read: it must stay manual instead of forbidding every player.
    {"nolandheld", "Name:Test No Land Held\nManaCost:1 R\nTypes:Instant\nA:SP$ Effect | ValidTgts$ Player | "
                   "StaticAbilities$ NoLand\n"
                   "SVar:NoLand:Mode$ CantPlayLand | Player$ Player.IsRemembered\n"},
    // T8-331: the player-valued RememberObjects$ forms. The Effect remembers its controller (`You`).
    {"nolandyou", "Name:Test No Land You\nManaCost:1 R\nTypes:Instant\nA:SP$ Effect | RememberObjects$ You | "
                  "StaticAbilities$ NoLand\n"
                  "SVar:NoLand:Mode$ CantPlayLand | Player$ Player.IsRemembered\n"},
    // A TargetOnly link remembers the targeted player; the Effect carries the chain's remembered players.
    {"nolandchain", "Name:Test No Land Chain\nManaCost:1 R\nTypes:Instant\nA:SP$ TargetOnly | ValidTgts$ Player | "
                    "RememberObjects$ Targeted | SubAbility$ DBFx\n"
                    "SVar:DBFx:DB$ Effect | RememberObjects$ Player.IsRemembered | StaticAbilities$ NoLand\n"
                    "SVar:NoLand:Mode$ CantPlayLand | Player$ Player.IsRemembered\n"},
    // A TargetOnly link remembers the targeted creature's controller.
    {"nolandctrl", "Name:Test No Land Ctrl\nManaCost:1 R\nTypes:Instant\nA:SP$ TargetOnly | ValidTgts$ Creature | "
                   "RememberObjects$ TargetedController | SubAbility$ DBFx\n"
                   "SVar:DBFx:DB$ Effect | RememberObjects$ Player.IsRemembered | StaticAbilities$ NoLand\n"
                   "SVar:NoLand:Mode$ CantPlayLand | Player$ Player.IsRemembered\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 4; ++i) {
        for (const char *name : {"Test Bear", "Test No Land", "Test No Land Held", "Test No Land You",
                                 "Test No Land Chain", "Test No Land Ctrl"}) {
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

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    /// Puts @p name on the stack from hand, aims it at @p target (a player), and resolves it.
    Response::ResponseCode castAtPlayer(Server_Player *caster, const QString &name, Server_Player *target)
    {
        Server_Card *spell = put(caster, name, ZoneNames::STACK);
        if (!spell) {
            return Response::RespNameNotFound;
        }
        Command_CreateArrow arrow;
        arrow.set_start_player_id(caster->getPlayerId());
        arrow.set_start_zone(ZoneNames::STACK);
        arrow.set_start_card_id(spell->getId());
        arrow.set_target_player_id(target->getPlayerId());
        ResponseContainer rc(0);
        GameEventStorage arrowEvents;
        EXPECT_EQ(caster->cmdCreateArrow(arrow, rc, arrowEvents), Response::RespOk);
        GameEventStorage ges;
        return resolve(caster, spell, ges);
    }

    /// Puts @p name on the stack from hand, aims it at @p target (a card), and resolves it.
    Response::ResponseCode castAtCard(Server_Player *caster, const QString &name, Server_Card *target)
    {
        Server_Card *spell = put(caster, name, ZoneNames::STACK);
        if (!spell || !target || !target->getZone()) {
            return Response::RespNameNotFound;
        }
        Command_CreateArrow arrow;
        arrow.set_start_player_id(caster->getPlayerId());
        arrow.set_start_zone(ZoneNames::STACK);
        arrow.set_start_card_id(spell->getId());
        arrow.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        arrow.set_target_zone(target->getZone()->getName().toStdString());
        arrow.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage arrowEvents;
        EXPECT_EQ(caster->cmdCreateArrow(arrow, rc, arrowEvents), Response::RespOk);
        GameEventStorage ges;
        return resolve(caster, spell, ges);
    }

    Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve undo;
        ResponseContainer rc(0);
        GameEventStorage undoGes;
        return player->cmdUndoResolve(undo, rc, undoGes);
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
};

} // namespace

TEST_F(EffectStaticProhibitBTest, EffectHostedCantPlayLandStopsTheRememberedPlayersLandPlays)
{
    startGame();
    EXPECT_EQ(serverrules::maxLandPlays(game, 1), 1);
    ASSERT_EQ(castAtPlayer(players[0], "Test No Land", players[1]), Response::RespOk);
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    EXPECT_EQ(serverrules::maxLandPlays(game, 1), 0) << "the Effect's CantPlayLand covers the remembered player";
    EXPECT_EQ(serverrules::maxLandPlays(game, 0), 1) << "only the remembered player is covered";
}

TEST_F(EffectStaticProhibitBTest, EffectHostedCantPlayLandIsOneUndoUnit)
{
    startGame();
    ASSERT_EQ(castAtPlayer(players[0], "Test No Land", players[1]), Response::RespOk);
    ASSERT_EQ(serverrules::maxLandPlays(game, 1), 0);
    Command_UndoResolve undo;
    ResponseContainer rc(0);
    GameEventStorage undoGes;
    ASSERT_EQ(players[0]->cmdUndoResolve(undo, rc, undoGes), Response::RespOk);
    EXPECT_EQ(serverrules::maxLandPlays(game, 1), 1) << "the undo takes the restriction with the Effect";
}

TEST_F(EffectStaticProhibitBTest, CantPlayLandWithoutARememberedSetStaysManual)
{
    startGame();
    EXPECT_NE(castAtPlayer(players[0], "Test No Land Held", players[1]), Response::RespOk)
        << "a static naming players the link never remembered is not run";
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
    EXPECT_EQ(serverrules::maxLandPlays(game, 1), 1) << "nothing forbids the plays";
    EXPECT_EQ(serverrules::maxLandPlays(game, 0), 1);
}

// T8-331: `RememberObjects$ You` remembers the Effect's controller, and only that player is held.
TEST_F(EffectStaticProhibitBTest, EffectRememberingYouStopsOnlyTheControllersLandPlays)
{
    startGame();
    Server_Card *spell = put(players[0], "Test No Land You", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << noticeText(ges).toStdString();
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    EXPECT_EQ(serverrules::maxLandPlays(game, players[0]->getPlayerId()), 0) << "the controller is remembered";
    EXPECT_EQ(serverrules::maxLandPlays(game, players[1]->getPlayerId()), 1) << "the opponent is not";
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
    EXPECT_EQ(serverrules::maxLandPlays(game, players[0]->getPlayerId()), 1) << "the undo takes the restriction back";
}

// T8-331: TargetOnly `RememberObjects$ Targeted` on a player target remembers that player, and a later Effect's
// `RememberObjects$ Player.IsRemembered` carries it.
TEST_F(EffectStaticProhibitBTest, TargetOnlyRememberedPlayerIsCarriedIntoTheEffect)
{
    startGame();
    ASSERT_EQ(castAtPlayer(players[0], "Test No Land Chain", players[1]), Response::RespOk);
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    EXPECT_EQ(serverrules::maxLandPlays(game, players[1]->getPlayerId()), 0) << "the targeted player is remembered";
    EXPECT_EQ(serverrules::maxLandPlays(game, players[0]->getPlayerId()), 1) << "the caster is not";
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
    EXPECT_EQ(serverrules::maxLandPlays(game, players[1]->getPlayerId()), 1);
}

// T8-331: TargetOnly `RememberObjects$ TargetedController` remembers the controller of the targeted creature, not the
// creature (and not the caster).
TEST_F(EffectStaticProhibitBTest, TargetOnlyRememberedControllerIsCarriedIntoTheEffect)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear");
    ASSERT_NE(bear, nullptr);
    ASSERT_EQ(castAtCard(players[0], "Test No Land Ctrl", bear), Response::RespOk);
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    EXPECT_EQ(serverrules::maxLandPlays(game, players[1]->getPlayerId()), 0) << "the bear's controller is remembered";
    EXPECT_EQ(serverrules::maxLandPlays(game, players[0]->getPlayerId()), 1) << "the caster is not";
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
    EXPECT_EQ(serverrules::maxLandPlays(game, players[1]->getPlayerId()), 1);
}
