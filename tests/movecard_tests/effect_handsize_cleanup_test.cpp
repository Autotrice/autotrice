/** @file effect_handsize_cleanup_test.cpp
 *  @brief Cleanup honours the maximum-hand-size statics of an Effect (emblem or turn-long), and stops when it ends.
 *         Made-up cards.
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
    {"emblem", "Name:Test Emblem\nManaCost:1 R\nTypes:Instant\nA:SP$ Effect | StaticAbilities$ Hand | Duration$ "
               "Permanent\nSVar:Hand:Mode$ Continuous | Affected$ You | SetMaxHandSize$ Unlimited\n"},
    {"turn", "Name:Test Turn\nManaCost:1 R\nTypes:Instant\nA:SP$ Effect | StaticAbilities$ Hand | Duration$ "
             "EOT\nSVar:Hand:Mode$ Continuous | Affected$ You | SetMaxHandSize$ Unlimited\n"},
    {"cap", "Name:Test Cap\nManaCost:1 R\nTypes:Instant\nA:SP$ Effect | StaticAbilities$ Hand | Duration$ "
            "Permanent\nSVar:Hand:Mode$ Continuous | Affected$ You | SetMaxHandSize$ 2\n"},
    {"boost", "Name:Test Boost\nManaCost:1 R\nTypes:Instant\nA:SP$ Effect | StaticAbilities$ Hand | Duration$ "
              "Permanent\nSVar:Hand:Mode$ Continuous | Affected$ You | RaiseMaxHandSize$ 2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Emblem", "Test Turn", "Test Cap", "Test Boost"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class HandSizeCleanupTest : public ::testing::Test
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
                          .commanderRules = true,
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

    int exceeded() const
    {
        return uis[0]->notices.count(Event_GameLogNotice::HAND_SIZE_EXCEEDED);
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        resolveFromUnder(player, cmd.card_id(), ges);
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

TEST_F(HandSizeCleanupTest, AnEmblemLiftsTheLimitForGood)
{
    startGame();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Emblem", ZoneNames::STACK), ges), Response::RespOk)
        << refusalOf(ges).toStdString();
    players[0]->drawCards(ges, 9);
    uis[0]->notices.clear();
    game->nextTurn();
    EXPECT_EQ(exceeded(), 0);

    // The other player has no such emblem.
    players[1]->drawCards(ges, 9);
    uis[0]->notices.clear();
    game->nextTurn(true); // kept: the notice is what these tests check, the hold has its own test
    EXPECT_EQ(exceeded(), 1);

    // Still there on the owner's next turn.
    players[0]->drawCards(ges, 3);
    uis[0]->notices.clear();
    game->nextTurn();
    EXPECT_EQ(exceeded(), 0);
}

TEST_F(HandSizeCleanupTest, ATurnLongEffectEndsWithTheTurn)
{
    startGame();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Turn", ZoneNames::STACK), ges), Response::RespOk)
        << refusalOf(ges).toStdString();
    players[0]->drawCards(ges, 9);
    uis[0]->notices.clear();
    game->nextTurn();
    EXPECT_EQ(exceeded(), 0);
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
    ASSERT_EQ(game->getActivePlayer(), players[1]->getPlayerId());
    game->nextTurn();
    uis[0]->notices.clear();
    game->nextTurn(true);     // kept: the notice is what these tests check, the hold has its own test
    EXPECT_EQ(exceeded(), 1); // back to the owner, hand still over seven
}

TEST_F(HandSizeCleanupTest, FixedAndRaiseCombineFixedFirst)
{
    startGame();
    GameEventStorage ges;
    Server_Card *cap = put(players[0], "Test Cap", ZoneNames::STACK);
    Server_Card *boost = put(players[0], "Test Boost", ZoneNames::STACK);
    ASSERT_EQ(resolve(players[0], cap, ges), Response::RespOk);
    players[0]->drawCards(ges, 3); // over 2
    uis[0]->notices.clear();
    game->nextTurn(true); // kept: the notice is what these tests check, the hold has its own test
    EXPECT_EQ(exceeded(), 1);
    game->nextTurn();
    ASSERT_EQ(resolve(players[0], boost, ges), Response::RespOk);
    uis[0]->notices.clear();
    game->nextTurn(); // 3 cards, limit 2 + 2
    EXPECT_EQ(exceeded(), 0);
    players[0]->drawCards(ges, 2); // 5 cards, over 4
    game->nextTurn();
    uis[0]->notices.clear();
    game->nextTurn(true); // kept: the notice is what these tests check, the hold has its own test
    EXPECT_EQ(exceeded(), 1);
}
