/** @file copy_triggeredcards_test.cpp
 *  @brief CopyPermanent of a Mode$ ChangesZoneAll trigger's own batch (Defined$ TriggeredCards): one tapped token
 *         copy per matching card, e.g. Kambal, Profiteering Mayor. Made-up cards.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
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
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>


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
    {"kambal", "Name:Test Kambal\nManaCost:1 W B\nTypes:Creature Human Advisor\nPT:2/4\n"
               "T:Mode$ ChangesZoneAll | ValidCards$ Creature.OppCtrl | Origin$ Any | Destination$ Battlefield | "
               "TriggerZones$ Battlefield | Execute$ TrigCopy | TriggerDescription$ Copy them, tapped.\n"
               "SVar:TrigCopy:DB$ CopyPermanent | Defined$ TriggeredCards | TokenTapped$ True\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Kambal", "Test Bear", "Test Bear", "Test Bear"}) {
        deck.addCard(name, "main");
    }
    return deck.writeToString_Native().toStdString();
}

class CopyTriggeredCardsTest : public ::testing::Test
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

    /// Moves the first card called @p name from the library to @p zone, outside any command.
    Server_Card *put(Server_Player *player, const QString &name, const char *zone)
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
                Server_Card *moved = to->getCards().last();
                game->offerTriggers(ges);
                return moved;
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// Moves the first @p count cards called @p name from the library to @p zone together, as one batch, outside
    /// any command.
    QList<Server_Card *> putMany(Server_Player *player, const QString &name, int count, const char *zone)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *to = player->getZones().value(zone);
        const QList<Server_Card *> before = to->getCards();
        const QList<Server_Card *> cards = deck->getCards();
        QList<CardToMove> moves;
        for (int i = 0; i < cards.size() && moves.size() < count; ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i);
                moves.append(move);
            }
        }
        EXPECT_EQ(moves.size(), count) << "not enough " << name.toStdString() << " left in the library";
        QList<const CardToMove *> movePtrs;
        for (const CardToMove &move : moves) {
            movePtrs.append(&move);
        }
        GameEventStorage ges;
        EXPECT_EQ(player->moveCard(ges, deck, movePtrs, to, 0, 0), Response::RespOk);
        game->offerTriggers(ges);
        QList<Server_Card *> result;
        for (Server_Card *card : to->getCards()) {
            if (!before.contains(card)) {
                result.append(card);
            }
        }
        return result;
    }

    void send(Server_Player *player, Server_Card *card, const char *zone)
    {
        Server_CardZone *from = card->getZone();
        CardToMove move;
        move.set_card_id(card->getId());
        GameEventStorage ges;
        ASSERT_EQ(player->moveCard(ges, from, {&move}, player->getZones().value(zone), 0, 0), Response::RespOk);
        game->offerTriggers(ges);
    }

    static int count(Server_Player *player, const char *zone, const QString &name)
    {
        int n = 0;
        for (const Server_Card *card : player->getZones().value(zone)->getCards()) {
            n += card->getName() == name ? 1 : 0;
        }
        return n;
    }

    static Server_Card *onStack(Server_Player *player)
    {
        const auto cards = player->getZones().value(ZoneNames::STACK)->getCards();
        return cards.isEmpty() ? nullptr : cards.last();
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

    /// The tapped "Test Bear" token copies on @p player's table.
    static int tappedBearTokens(Server_Player *player)
    {
        int n = 0;
        for (const Server_Card *card : player->getZones().value(ZoneNames::TABLE)->getCards()) {
            if (card->getCopyOf() == QLatin1String("Test Bear") && card->getTapped()) {
                ++n;
            }
        }
        return n;
    }
};

TEST_F(CopyTriggeredCardsTest, CopiesEachBatchCardTappedAndUndoRemovesThemAsOneUnit)
{
    startGame();
    put(players[0], "Test Kambal", ZoneNames::TABLE);
    const QList<Server_Card *> bears = putMany(players[1], "Test Bear", 2, ZoneNames::TABLE);
    ASSERT_EQ(bears.size(), 2);
    Server_Card *trigger = onStack(players[0]);
    ASSERT_NE(trigger, nullptr);

    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], trigger, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(tappedBearTokens(players[0]), 2) << "one tapped copy per batch card, controlled by Kambal's controller";
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 2) << "the originals are untouched";

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(tappedBearTokens(players[0]), 0) << "both tokens undone as one unit";
}

TEST_F(CopyTriggeredCardsTest, OneBatchCardLeavingBeforeResolveStaysManual)
{
    startGame();
    put(players[0], "Test Kambal", ZoneNames::TABLE);
    const QList<Server_Card *> bears = putMany(players[1], "Test Bear", 2, ZoneNames::TABLE);
    ASSERT_EQ(bears.size(), 2);
    Server_Card *trigger = onStack(players[0]);
    ASSERT_NE(trigger, nullptr);

    send(players[1], bears[0], ZoneNames::GRAVE);

    GameEventStorage ges;
    EXPECT_NE(resolve(players[0], trigger, ges), Response::RespOk)
        << "one of the two triggered cards changed zone since: all-or-nothing, stays manual";
    EXPECT_EQ(tappedBearTokens(players[0]), 0);
}

} // namespace
