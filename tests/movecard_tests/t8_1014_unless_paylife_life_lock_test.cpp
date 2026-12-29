/** @file t8_1014_unless_paylife_life_lock_test.cpp
 *  @brief An unless "pays N life" cost can't be paid while the payer's life total can't change (CR 119.4/119.8), but a
 *         "can't pay life to cast or activate" lock (Angel of Jubilation) doesn't apply: it is not such a cost.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_mana.h"
#include "game/server_player.h"
#include "game/server_unless_cost.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_draw_cards.pb.h>
#include <libcockatrice/protocol/pb/command_flip_card.pb.h>
#include <libcockatrice/protocol/pb/command_inc_counter.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_set_phase_stops.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/trigger_spec.h>
#include <libcockatrice/rules/unless_spec.h>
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
    void sendProtocolItem(const GameEventContainer &container) override
    {
        for (const GameEvent &event : container.event_list()) {
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                notices.append(event.GetExtension(Event_GameLogNotice::ext).notice_type());
            }
        }
    }
    QList<int> notices;
    void sendProtocolItem(const RoomEvent &) override
    {
    }
};

/// A server with a card script library, as Servatrice has when game/forge_cardsfolder is set.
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
    {"lifeward", "Name:Test Lifeward\nManaCost:2\nTypes:Creature Bear\nPT:2/2\nK:Ward:PayLife<3>\n"},
    {"bolt",
     "Name:Test Bolt\nManaCost:R\nTypes:Instant\nA:SP$ Destroy | ValidTgts$ Creature | TgtPrompt$ Choose a creature\n"},
    {"emperion", "Name:Test Emperion\nManaCost:8\nTypes:Artifact Creature Golem\nPT:8/8\n"
                 "S:Mode$ CantChangeLife | ValidPlayer$ You | Description$ Your life total can't change.\n"},
    {"angel", "Name:Test Angel\nManaCost:1 W W W\nTypes:Creature Angel\nPT:3/3\n"
              "S:Mode$ CantPayLife | ValidPlayer$ Player | ValidCause$ Spell,Activated | ForCost$ True | "
              "Description$ Players can't pay life to cast spells or activate abilities.\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Lifeward", "Test Bolt", "Test Emperion", "Test Angel"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class UnlessLifeLockTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};
    ResponseContainer rc{0};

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
        ASSERT_EQ(game->getActivePlayer(), players[0]->getPlayerId());
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    static int count(Server_Player *player, const char *name)
    {
        return zone(player, name)->getCards().size();
    }

    static Server_Card *place(Server_Player *player, const QString &name, const char *to)
    {
        for (const char *from : {ZoneNames::DECK, ZoneNames::HAND}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int index = 0; index < cards.size(); ++index) {
                if (cards[index]->getName() != name || qstrcmp(from, to) == 0) {
                    continue;
                }
                const QList<Server_Card *> before = zone(player, to)->getCards();
                CardToMove move;
                move.set_card_id(index);
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0), Response::RespOk);
                for (Server_Card *card : zone(player, to)->getCards()) {
                    if (!before.contains(card)) {
                        return card;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        GameEventStorage ges;
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode resolveCmd(Server_Player *player, Server_Card *card)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
        return send(player, command);
    }

    Response::ResponseCode arrowCmd(Server_Player *from, Server_Card *source, Server_Player *to, Server_Card *target)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_CreateArrow::ext);
        cmd->set_start_player_id(from->getPlayerId());
        cmd->set_start_zone(ZoneNames::STACK);
        cmd->set_start_card_id(source->getId());
        cmd->set_target_player_id(to->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_target_card_id(target->getId());
        return send(from, command);
    }

    static QList<Server_Card *> offers(Server_Player *player)
    {
        QList<Server_Card *> result;
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                result.append(card);
            }
        }
        return result;
    }

    /// The player the open question is addressed to (nullptr when none is open).
    Server_Player *asked() const
    {
        const PendingResolve *pending = game->getPendingResolve();
        if (!pending) {
            return nullptr;
        }
        for (Server_Player *player : players) {
            if (player->getPlayerId() == pending->responderId) {
                return player;
            }
        }
        return nullptr;
    }

    Response::ResponseCode respond(int option)
    {
        const PendingResolve *pending = game->getPendingResolve();
        Server_Player *who = asked();
        if (!pending || !who) {
            return Response::RespNotInRoom;
        }
        // Through the command path a client uses, which is what offers the triggers the resolve raised.
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_PromptResponse::ext);
        cmd->set_prompt_id(pending->promptId);
        cmd->add_option(option);
        return send(who, command);
    }

    /// Answers every question after the Ward one (the payer's own picks) with the first option.
    void finishPicks(Server_Player *payer)
    {
        for (int guard = 0; guard < 6 && game->getPendingResolve(); ++guard) {
            EXPECT_EQ(asked(), payer) << "the payer makes their own picks";
            ASSERT_EQ(respond(0), Response::RespOk);
        }
        ASSERT_EQ(game->getPendingResolve(), nullptr);
    }

    Response::ResponseCode undo(Server_Player *player)
    {
        Command_UndoResolve cmd;
        GameEventStorage ges;
        ResponseContainer rc2(0);
        return player->cmdUndoResolve(cmd, rc2, ges);
    }

    /// Bolt of players[0] aimed at the permanent @p warded of players[1]; resolves the Ward offer and leaves the Ward
    /// question open (when there is one).
    Server_Card *boltAt(Server_Card *warded, const char *bolt = "Test Bolt")
    {
        Server_Card *spell = place(players[0], bolt, ZoneNames::STACK);
        EXPECT_NE(spell, nullptr);
        EXPECT_EQ(arrowCmd(players[0], spell, players[1], warded), Response::RespOk);
        return spell;
    }

    Response::ResponseCode resolveWard()
    {
        EXPECT_EQ(offers(players[1]).size(), 1);
        return resolveCmd(players[1], offers(players[1])[0]);
    }
};

TEST_F(UnlessLifeLockTest, WardLifeCantBePaidWhileTheControllersLifeCantChange)
{
    startGame();
    Server_Card *warded = place(players[1], "Test Lifeward", ZoneNames::TABLE);
    place(players[0], "Test Emperion", ZoneNames::TABLE);
    Server_Card *bolt = boltAt(warded);
    EXPECT_EQ(resolveWard(), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "a life payment is impossible, so nothing is asked";
    EXPECT_EQ(bolt->getZone()->getName(), QString(ZoneNames::GRAVE));
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
    ASSERT_EQ(undo(players[1]), Response::RespOk);
    EXPECT_EQ(bolt->getZone()->getName(), QString(ZoneNames::STACK));
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
}

TEST_F(UnlessLifeLockTest, ACantPayLifeForCostLockDoesNotBlockWardLife)
{
    startGame();
    Server_Card *warded = place(players[1], "Test Lifeward", ZoneNames::TABLE);
    place(players[2], "Test Angel", ZoneNames::TABLE);
    Server_Card *bolt = boltAt(warded);
    ASSERT_EQ(resolveWard(), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr) << "ward life is not a cast or activation cost, so it is asked";
    ASSERT_EQ(respond(0), Response::RespOk);
    EXPECT_EQ(bolt->getZone()->getName(), QString(ZoneNames::STACK));
    EXPECT_EQ(players[0]->getLifeTotal(), 37);
    ASSERT_EQ(undo(players[1]), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
}

TEST_F(UnlessLifeLockTest, AnyUnlessPayLifePartFollowsTheSameLifeRules)
{
    startGame();
    rules::CostPart part;
    part.kind = QStringLiteral("PayLife");
    part.amount = 2;
    const auto payable = [&] { return unlessOnePartPayable(part, server.library, players[0], players[0], nullptr); };
    EXPECT_TRUE(payable());
    place(players[2], "Test Angel", ZoneNames::TABLE);
    EXPECT_TRUE(payable()) << "an unless cost is not a cast or activation cost";
    Server_Card *emperion = place(players[0], "Test Emperion", ZoneNames::TABLE);
    EXPECT_FALSE(payable()) << "life that can't change can't be paid";
    ASSERT_NE(emperion, nullptr);
    GameEventStorage ges;
    CardToMove move;
    move.set_card_id(emperion->getId());
    ASSERT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::TABLE), {&move}, zone(players[0], ZoneNames::GRAVE),
                                   0, 0),
              Response::RespOk);
    EXPECT_TRUE(payable()) << "the lock ends with the permanent";
}

} // namespace
