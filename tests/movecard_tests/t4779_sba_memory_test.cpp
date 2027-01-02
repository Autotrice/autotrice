/** @file t4779_sba_memory_test.cpp
 *  @brief CR 400.7: a permanent that leaves and comes back between two state-based passes is a new object, so
 *         what the last pass remembered of its loyalty and damage doesn't count for it. Real scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_turn_service.h"
#include "movecard_test_fixture.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

namespace
{

using movecard_test::LowestRng;

using movecard_test::QuietUserInterface;

using movecard_test::ScriptedServer;

const char *kReal[] = {"p/personal_decoy.txt",        "d/dakkon_shadow_slayer.txt",      "f/flicker.txt",
                       "b/b_o_b_bevy_of_beebles.txt", "n/nissa_steward_of_elements.txt", "f/forest.txt"};

QString realScript(const QString &file)
{
    const QString folder = qEnvironmentVariable("FORGE_CARDSFOLDER");
    QFile f(folder + "/" + file);
    return !folder.isEmpty() && f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Personal Decoy", "Dakkon, Shadow Slayer", "Flicker", "Flicker",
                             "B.O.B. (Bevy of Beebles)", "Nissa, Steward of Elements"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 24; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class SbaMemoryTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};
    ResponseContainer rc{0};

    void SetUp() override
    {
        rng = &testRng;
        for (const char *path : kReal) {
            const QString text = realScript(path);
            if (text.isEmpty()) {
                GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
            }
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

    void startGame(bool commander = false)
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
                          .commanderRules = commander,
                          .automateCardEffects = true};
        game = new Server_Game(config, &room);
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
        ASSERT_EQ(game->turn().getActivePlayer(), players[0]->getPlayerId());
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from the library or hand to @p to (a zone name) outside any command.
    static Server_Card *place(Server_Player *player, const QString &name, const char *to)
    {
        for (const char *from : {ZoneNames::DECK, ZoneNames::HAND}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int index = 0; index < cards.size(); ++index) {
                if (cards[index]->getName() != name || QString::fromLatin1(from) == QString::fromLatin1(to)) {
                    continue;
                }
                const QList<Server_Card *> before = zone(player, to)->getCards();
                CardToMove move;
                move.set_card_id(index); // hidden zones address a card by position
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

    /// A client's Command_MoveCard of @p cards in one command, from @p from to the same player's @p to.
    Response::ResponseCode
    moveCmd(Server_Player *player, const QList<Server_Card *> &cards, const char *from, const char *to)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(from);
        for (const Server_Card *card : cards) {
            cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        }
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(to);
        cmd->set_x(0);
        cmd->set_y(0);
        return send(player, command);
    }

    Response::ResponseCode resolveCmd(Server_Player *player, Server_Card *card)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
        return send(player, command);
    }

    Response::ResponseCode undoCmd(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
        return send(player, command);
    }

    static int loyaltyOf(const Server_Card *card)
    {
        return card->getCounters().value(card->counterIdForType(QStringLiteral("loyalty")), 0);
    }

    void setLoyalty(Server_Card *card, int value)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_SetCardCounter::ext);
        cmd->set_zone(ZoneNames::TABLE);
        cmd->set_card_id(card->getId());
        cmd->set_counter_type("loyalty");
        cmd->set_counter_value(value);
        ASSERT_EQ(send(players[0], command), Response::RespOk);
    }

    /// Puts @p name onto the battlefield with 4 loyalty set by hand, then flickers it with the real Flicker.
    Server_Card *flickered(const char *name)
    {
        Server_Card *walker = place(players[0], name, ZoneNames::STACK);
        EXPECT_EQ(moveCmd(players[0], {walker}, ZoneNames::STACK, ZoneNames::TABLE), Response::RespOk);
        setLoyalty(walker, 4);
        EXPECT_EQ(walker->getZone()->getName(), ZoneNames::TABLE);
        const int moves = walker->getZoneChanges();
        Server_Card *spell = place(players[0], "Flicker", ZoneNames::STACK);
        GameCommand command;
        auto *arrow = command.MutableExtension(Command_CreateArrow::ext);
        arrow->set_start_player_id(players[0]->getPlayerId());
        arrow->set_start_zone(ZoneNames::STACK);
        arrow->set_start_card_id(spell->getId());
        arrow->set_target_player_id(players[0]->getPlayerId());
        arrow->set_target_zone(ZoneNames::TABLE);
        arrow->set_target_card_id(walker->getId());
        EXPECT_EQ(send(players[0], command), Response::RespOk);
        EXPECT_EQ(resolveCmd(players[0], spell), Response::RespOk);
        EXPECT_GE(walker->getZoneChanges(), moves + 2) << "it left and came back";
        return walker;
    }
};

TEST_F(SbaMemoryTest, AWalkerWhoseNewLoyaltyIsSetByHandStaysAfterAFlicker)
{
    for (const char *name : {"B.O.B. (Bevy of Beebles)", "Personal Decoy"}) {
        SCOPED_TRACE(name);
        delete game;
        game = nullptr;
        startGame();
        Server_Card *walker = flickered(name);
        ASSERT_EQ(walker->getZone()->getName(), ZoneNames::TABLE);
        EXPECT_EQ(loyaltyOf(walker), 0);
        // The players give it its loyalty; from then on it is watched like any other.
        setLoyalty(walker, 2);
        EXPECT_EQ(walker->getZone()->getName(), ZoneNames::TABLE);
        setLoyalty(walker, 0);
        EXPECT_NE(walker->getZone()->getName(), ZoneNames::TABLE);
    }
}

TEST_F(SbaMemoryTest, UndoOfTheFlickerWatchesTheOldWalkerAgain)
{
    startGame();
    Server_Card *walker = flickered("B.O.B. (Bevy of Beebles)");
    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    ASSERT_EQ(walker->getZone()->getName(), ZoneNames::TABLE);
    EXPECT_EQ(loyaltyOf(walker), 4);
    setLoyalty(walker, 0);
    EXPECT_EQ(walker->getZone()->getName(), ZoneNames::GRAVE);
}

TEST_F(SbaMemoryTest, AWalkerKnownToReturnWithNoLoyaltyStillDies)
{
    startGame();
    // Nissa's X is 0 when she isn't cast; Dakkon counts lands, and there are none.
    for (const char *name : {"Nissa, Steward of Elements", "Dakkon, Shadow Slayer"}) {
        SCOPED_TRACE(name);
        EXPECT_EQ(flickered(name)->getZone()->getName(), ZoneNames::GRAVE);
    }
}

TEST_F(SbaMemoryTest, AWalkerTheServerGivesLoyaltyStays)
{
    startGame();
    place(players[0], "Forest", ZoneNames::TABLE);
    Server_Card *walker = flickered("Dakkon, Shadow Slayer");
    EXPECT_EQ(walker->getZone()->getName(), ZoneNames::TABLE);
    EXPECT_EQ(loyaltyOf(walker), 1);
}

} // namespace
