/** @file t8_213_single_rules_that_each_block_one_card_test.cpp
 *  @brief Reasons that each block one card alone: a hand-size static whose amount is a count expression
 *         (Midnight Oil's `SetMaxHandSize$ X` with `SVar:X:Count$CardCounters.HOUR`) is read from the
 *         static's own source. Made-up cards.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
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
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/hand_size_static.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

// HAND-SIZE AMOUNT: the parser keeps a named amount as a count expression once the face's svars resolve it.
TEST(HandSizeAmountTest, ANamedAmountIsReadThroughTheFacesSvars)
{
    const rules::HandSizeStatic hs = rules::HandSizeStatic::parse(
        rules::ScriptAbility::parse(QStringLiteral("Mode$ Continuous | Affected$ You | SetMaxHandSize$ X")),
        {{QStringLiteral("X"), QStringLiteral("Count$CardCounters.HOUR")}});
    EXPECT_EQ(hs.kind, rules::HandSizeStatic::SetFixed);
    EXPECT_TRUE(hs.reasons.isEmpty()) << hs.reasons.join(", ").toStdString();
    ASSERT_TRUE(hs.amount.has_value());
    rules::BoardView board;
    board.sourceCounters = {{QStringLiteral("HOUR"), 4}};
    EXPECT_EQ(hs.amount->evaluate(board), 4);
}

TEST(HandSizeAmountTest, WithoutTheSVarItStaysManual)
{
    const rules::HandSizeStatic hs = rules::HandSizeStatic::parse(
        rules::ScriptAbility::parse(QStringLiteral("Mode$ Continuous | Affected$ You | SetMaxHandSize$ X")));
    EXPECT_FALSE(hs.isSupported());
    EXPECT_TRUE(hs.reasons.contains(QStringLiteral("hand-size:amount.X"))) << hs.reasons.join(", ").toStdString();
}

TEST(HandSizeAmountTest, ARaisedAmountIsReadToo)
{
    const rules::HandSizeStatic hs = rules::HandSizeStatic::parse(
        rules::ScriptAbility::parse(QStringLiteral("Mode$ Continuous | Affected$ Opponent | RaiseMaxHandSize$ X")),
        {{QStringLiteral("X"), QStringLiteral("Count$CardCounters.HOUR")}});
    EXPECT_EQ(hs.kind, rules::HandSizeStatic::Raise);
    EXPECT_EQ(hs.target, rules::HandSizeStatic::Opponent);
    EXPECT_TRUE(hs.reasons.isEmpty()) << hs.reasons.join(", ").toStdString();
    ASSERT_TRUE(hs.amount.has_value());
}

TEST(HandSizeAmountTest, AnAmountThatNeedsATargetStaysManual)
{
    const rules::HandSizeStatic hs = rules::HandSizeStatic::parse(
        rules::ScriptAbility::parse(QStringLiteral("Mode$ Continuous | Affected$ You | SetMaxHandSize$ X")),
        {{QStringLiteral("X"), QStringLiteral("Targeted$CardPower")}});
    EXPECT_FALSE(hs.isSupported());
    EXPECT_TRUE(hs.reasons.contains(QStringLiteral("hand-size:amount.X"))) << hs.reasons.join(", ").toStdString();
}

TEST(HandSizeAmountTest, TheWholeLineIsSupportedByCheckSupport)
{
    const rules::CardScript script =
        rules::CardScript::parse(QStringLiteral("Name:Test Hourglass\nManaCost:2\nTypes:Artifact\n"
                                                "S:Mode$ Continuous | Affected$ You | SetMaxHandSize$ X\n"
                                                "SVar:X:Count$CardCounters.HOUR\n"));
    const rules::FaceSupport support = rules::checkSupport(script.faces.first());
    EXPECT_FALSE(support.vetoed) << support.vetoReasons.join(", ").toStdString();
    EXPECT_TRUE(support.vetoReasons.isEmpty()) << support.vetoReasons.join(", ").toStdString();
}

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
            if (!event.HasExtension(Event_GameLogNotice::ext)) {
                continue;
            }
            const auto &notice = event.GetExtension(Event_GameLogNotice::ext);
            if (notice.notice_type() == Event_GameLogNotice::HAND_SIZE_EXCEEDED) {
                lastLimit = notice.limit();
                lastValue = notice.value();
            }
        }
    }
    void sendProtocolItem(const RoomEvent &) override
    {
    }
    int lastLimit = -2;
    int lastValue = -2;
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

const char *kHourglass = "Name:Test Hourglass\nManaCost:2\nTypes:Artifact\n"
                         "S:Mode$ Continuous | Affected$ You | SetMaxHandSize$ X\n"
                         "SVar:X:Count$CardCounters.HOUR\n";

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Test Hourglass", "main");
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class HandSizeAmountServerTest : public ::testing::Test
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
        server.library.addScript(QStringLiteral("Test Hourglass"), QString::fromLatin1(kHourglass));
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
                          .commanderRules = true,
                          .automateCardEffects = true};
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

    /// Moves the first card called @p name to @p to (from the hand, else the library).
    static Server_Card *put(Server_Player *player, const QString &name, const char *to)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() != name) {
                    continue;
                }
                const QList<Server_Card *> before = zone(player, to)->getCards();
                CardToMove move;
                move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0), Response::RespOk);
                for (Server_Card *moved : zone(player, to)->getCards()) {
                    if (!before.contains(moved)) {
                        return moved;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    Server_Player *activeWithHand(int cards)
    {
        Server_Player *active = players[game->getActivePlayer()];
        GameEventStorage ges;
        active->drawCards(ges, qMax(0, cards - zone(active, ZoneNames::HAND)->getCards().size()));
        return active;
    }

    static Response::ResponseCode command(Server_Player *player, const GameCommand &gc)
    {
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->processGameCommand(gc, rc, ges);
    }

    static Response::ResponseCode discard(Server_Player *player)
    {
        GameCommand gc;
        auto *cmd = gc.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(ZoneNames::HAND);
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(ZoneNames::GRAVE);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(
            zone(player, ZoneNames::HAND)->getCards().first()->getId());
        return command(player, gc);
    }
};

// The cleanup limit is the hour counters on the source, not the default seven.
TEST_F(HandSizeAmountServerTest, TheCleanupLimitIsTheSourcesCounterCount)
{
    startGame();
    const int active = game->getActivePlayer();
    Server_Player *player = players[active];
    Server_Card *hourglass = put(player, QStringLiteral("Test Hourglass"), ZoneNames::TABLE);
    ASSERT_NE(hourglass, nullptr);
    ASSERT_TRUE(hourglass->setCounterByType(QStringLiteral("HOUR"), 3));
    activeWithHand(9);
    game->nextTurn();
    EXPECT_EQ(game->handSizeHeldPlayer(), active);
    EXPECT_EQ(uis[0]->lastLimit, 3);
    EXPECT_EQ(uis[0]->lastValue, 9);
}

// No counters: the amount counts to zero, so the hand is held at zero, not at seven.
TEST_F(HandSizeAmountServerTest, NoCountersMeansAZeroLimit)
{
    startGame();
    const int active = game->getActivePlayer();
    Server_Player *player = players[active];
    ASSERT_NE(put(player, QStringLiteral("Test Hourglass"), ZoneNames::TABLE), nullptr);
    activeWithHand(9);
    game->nextTurn();
    EXPECT_EQ(game->handSizeHeldPlayer(), active);
    EXPECT_EQ(uis[0]->lastLimit, 0);
}

// The limit is read again while the cleanup is held: counters added by hand raise it and release the hold.
TEST_F(HandSizeAmountServerTest, RaisingTheCountersReleasesTheHold)
{
    startGame();
    const int active = game->getActivePlayer();
    Server_Player *player = players[active];
    Server_Card *hourglass = put(player, QStringLiteral("Test Hourglass"), ZoneNames::TABLE);
    ASSERT_NE(hourglass, nullptr);
    ASSERT_TRUE(hourglass->setCounterByType(QStringLiteral("HOUR"), 3));
    activeWithHand(9);
    game->nextTurn();
    ASSERT_EQ(game->handSizeHeldPlayer(), active);
    ASSERT_TRUE(hourglass->setCounterByType(QStringLiteral("HOUR"), 8));
    EXPECT_EQ(discard(player), Response::RespOk); // 8 cards, limit 8: fits
    EXPECT_NE(game->getActivePlayer(), active);
    EXPECT_EQ(game->handSizeHeldPlayer(), -1);
}

} // namespace
