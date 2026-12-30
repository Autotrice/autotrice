/** @file hand_size_hold_test.cpp
 *  @brief Commander cleanup holds the turn while the active hand is over its limit, until it is discarded down, kept
 *         by choice, or the held player is gone. Made-up cards.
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
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_keep_hand_size.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_game_state_changed.pb.h>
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
    void sendProtocolItem(const GameEventContainer &container) override
    {
        for (const GameEvent &event : container.event_list()) {
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                const auto &notice = event.GetExtension(Event_GameLogNotice::ext);
                notices.append(notice.notice_type());
                if (notice.notice_type() == Event_GameLogNotice::HAND_SIZE_EXCEEDED) {
                    lastLimit = notice.limit();
                    lastValue = notice.value();
                }
            }
        }
    }
    QList<int> notices;
    int lastLimit = -2;
    int lastValue = -2;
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
    {"cap", "Name:Test Cap\nManaCost:1 R\nTypes:Instant\nA:SP$ Effect | StaticAbilities$ Hand | Duration$ "
            "Permanent\nSVar:Hand:Mode$ Continuous | Affected$ You | SetMaxHandSize$ 2\n"},
    {"emblem", "Name:Test Emblem\nManaCost:1 R\nTypes:Instant\nA:SP$ Effect | StaticAbilities$ Hand | Duration$ "
               "Permanent\nSVar:Hand:Mode$ Continuous | Affected$ You | SetMaxHandSize$ Unlimited\n"},
    {"tower", "Name:Test Tower\nTypes:Land\n"
              "S:Mode$ Continuous | Affected$ You | SetMaxHandSize$ Unlimited\n"},
    {"sweeper", "Name:Test Sweeper\nManaCost:2\nTypes:Creature Construct\nPT:1/1\n"
                "T:Mode$ Phase | Phase$ Cleanup | ValidPlayer$ You | TriggerZones$ Battlefield | Static$ True | "
                "Execute$ DBGrow\nSVar:DBGrow:DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ 1\n"},
    // Intruder Alarm's untap line.
    {"alarm", "Name:Test Alarm\nManaCost:2 U\nTypes:Enchantment\n"
              "R:Event$ Untap | ActiveZones$ Battlefield | ValidCard$ Creature | ValidStepTurnToController$ You | "
              "Layer$ CantHappen\n"},
    // Warden of the Wall: a creature only while it is not its controller's turn.
    {"warden", "Name:Test Warden\nManaCost:3\nTypes:Artifact\n"
               "S:Mode$ Continuous | AffectedDefined$ Self | Condition$ NotPlayerTurn | EffectZone$ Battlefield | "
               "SetPower$ 2 | SetToughness$ 3 | AddType$ Creature & Gargoyle | AddKeyword$ Flying\n"},
    // The other way round: a creature only during its controller's turn.
    {"idol", "Name:Test Idol\nManaCost:3\nTypes:Artifact\n"
             "S:Mode$ Continuous | AffectedDefined$ Self | Condition$ PlayerTurn | EffectZone$ Battlefield | "
             "SetPower$ 2 | SetToughness$ 3 | AddType$ Creature & Golem\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Cap", "Test Emblem", "Test Tower", "Test Sweeper", "Test Alarm", "Test Warden", "Test Idol"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class HandSizeHoldTest : public ::testing::Test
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

    static int handSize(Server_Player *player)
    {
        return zone(player, ZoneNames::HAND)->getCards().size();
    }

    int exceeded() const
    {
        return uis[0]->notices.count(Event_GameLogNotice::HAND_SIZE_EXCEEDED);
    }

    /// The active player draws until they hold @p cards, and the notice log is cleared.
    Server_Player *activeWithHand(int cards)
    {
        Server_Player *active = players[game->getActivePlayer()];
        GameEventStorage ges;
        active->drawCards(ges, qMax(0, cards - handSize(active)));
        uis[0]->notices.clear();
        return active;
    }

    /// The command path (not the direct call), so what follows a command runs.
    static Response::ResponseCode command(Server_Player *player, const GameCommand &gc)
    {
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->processGameCommand(gc, rc, ges);
    }

    static Response::ResponseCode discard(Server_Player *player, int count)
    {
        Response::ResponseCode last = Response::RespOk;
        for (int n = 0; n < count; ++n) {
            GameCommand gc;
            auto *cmd = gc.MutableExtension(Command_MoveCard::ext);
            cmd->set_start_player_id(player->getPlayerId());
            cmd->set_start_zone(ZoneNames::HAND);
            cmd->set_target_player_id(player->getPlayerId());
            cmd->set_target_zone(ZoneNames::GRAVE);
            cmd->mutable_cards_to_move()->add_card()->set_card_id(
                zone(player, ZoneNames::HAND)->getCards().first()->getId());
            last = command(player, gc);
        }
        return last;
    }

    static Response::ResponseCode keep(Server_Player *player)
    {
        GameCommand gc;
        gc.MutableExtension(Command_KeepHandSize::ext);
        return command(player, gc);
    }

    static Response::ResponseCode pass(Server_Player *player)
    {
        GameCommand gc;
        gc.MutableExtension(Command_NextTurn::ext);
        return command(player, gc);
    }

    /// #3903: @p active has a Test Alarm, and every other player a tapped Test Warden and a tapped Test Idol.
    void setUpUntapCheck(Server_Player *active)
    {
        ASSERT_NE(put(active, "Test Alarm", ZoneNames::TABLE), nullptr);
        for (Server_Player *player : players) {
            if (player == active) {
                continue;
            }
            for (const char *name : {"Test Warden", "Test Idol"}) {
                Server_Card *card = put(player, name, ZoneNames::TABLE);
                ASSERT_NE(card, nullptr);
                GameEventStorage ges;
                player->setCardAttrHelper(ges, player->getPlayerId(), ZoneNames::TABLE, card->getId(), AttrTapped,
                                          QStringLiteral("1"));
                ASSERT_TRUE(card->getTapped());
            }
        }
    }

    /// The new active player's untap step went by what is a creature on their own turn.
    void expectUntapOfTheNewTurn()
    {
        const Server_Card *warden = nullptr;
        const Server_Card *idol = nullptr;
        for (const Server_Card *card : zone(players[game->getActivePlayer()], ZoneNames::TABLE)->getCards()) {
            if (card->getName() == QLatin1String("Test Warden")) {
                warden = card;
            } else if (card->getName() == QLatin1String("Test Idol")) {
                idol = card;
            }
        }
        ASSERT_NE(warden, nullptr);
        ASSERT_NE(idol, nullptr);
        EXPECT_FALSE(warden->getTapped()) << "not a creature on its controller's turn: it untaps";
        EXPECT_TRUE(idol->getTapped()) << "a creature on its controller's turn: Test Alarm keeps it tapped";
    }
};

int counters(const Server_Card *card)
{
    int total = 0;
    for (int n : card->getCounters()) {
        total += n;
    }
    return total;
}

} // namespace

TEST_F(HandSizeHoldTest, TheTurnWaitsForAnOversizedHand)
{
    startGame();
    const int active = game->getActivePlayer();
    Server_Player *player = activeWithHand(9);
    game->nextTurn();
    EXPECT_EQ(game->getActivePlayer(), active);
    EXPECT_EQ(game->handSizeHeldPlayer(), active);
    EXPECT_EQ(exceeded(), 1);
    EXPECT_EQ(uis[0]->lastLimit, 7);
    EXPECT_EQ(uis[0]->lastValue, 9);

    // Passing again does not advance and says it again.
    uis[0]->notices.clear();
    ASSERT_EQ(pass(player), Response::RespOk);
    EXPECT_EQ(game->getActivePlayer(), active);
    EXPECT_EQ(exceeded(), 1);
}

TEST_F(HandSizeHoldTest, DiscardingToTheLimitReleasesTheTurn)
{
    startGame();
    const int active = game->getActivePlayer();
    Server_Player *player = activeWithHand(9);
    game->nextTurn();
    ASSERT_EQ(game->handSizeHeldPlayer(), active);

    ASSERT_EQ(discard(player, 1), Response::RespOk); // 8: still over
    EXPECT_EQ(game->getActivePlayer(), active);
    ASSERT_EQ(discard(player, 1), Response::RespOk); // 7: fits
    EXPECT_NE(game->getActivePlayer(), active);
    EXPECT_EQ(game->handSizeHeldPlayer(), -1);
}

// #3903: the untap step after the discard read the board as it was on the turn that ended.
TEST_F(HandSizeHoldTest, TheUntapStepAfterADiscardSeesTheNewTurn)
{
    startGame();
    const int active = game->getActivePlayer();
    Server_Player *player = players[active];
    ASSERT_NO_FATAL_FAILURE(setUpUntapCheck(player));
    activeWithHand(8);
    ASSERT_EQ(handSize(player), 8);
    ASSERT_EQ(pass(player), Response::RespOk);
    ASSERT_EQ(game->handSizeHeldPlayer(), active);
    ASSERT_EQ(discard(player, 1), Response::RespOk);
    ASSERT_NE(game->getActivePlayer(), active);
    expectUntapOfTheNewTurn();
}

TEST_F(HandSizeHoldTest, TheUntapStepAfterAPlainPassSeesTheNewTurn)
{
    startGame();
    const int active = game->getActivePlayer();
    Server_Player *player = players[active];
    ASSERT_NO_FATAL_FAILURE(setUpUntapCheck(player));
    ASSERT_LE(handSize(player), 7);
    ASSERT_EQ(pass(player), Response::RespOk);
    ASSERT_NE(game->getActivePlayer(), active);
    expectUntapOfTheNewTurn();
}

TEST_F(HandSizeHoldTest, KeepingTheHandReleasesTheTurnAndTellsTheTable)
{
    startGame();
    const int active = game->getActivePlayer();
    Server_Player *player = activeWithHand(9);
    EXPECT_EQ(keep(player), Response::RespContextError); // nothing held yet
    game->nextTurn();
    ASSERT_EQ(game->handSizeHeldPlayer(), active);

    Server_Player *other = players[(active + 1) % 3];
    EXPECT_EQ(keep(other), Response::RespContextError); // not the held player's to keep
    EXPECT_EQ(game->getActivePlayer(), active);

    uis[1]->notices.clear();
    ASSERT_EQ(keep(player), Response::RespOk);
    EXPECT_NE(game->getActivePlayer(), active);
    EXPECT_EQ(handSize(player), 9);
    EXPECT_EQ(uis[1]->notices.count(Event_GameLogNotice::HAND_SIZE_KEPT), 1);
}

TEST_F(HandSizeHoldTest, AnUnlimitedHandNeverHolds)
{
    startGame();
    const int active = game->getActivePlayer();
    Server_Player *player = players[active];
    GameEventStorage ges;
    Server_Card *emblem = put(player, "Test Emblem", ZoneNames::STACK);
    Command_ResolveCard resolve;
    resolve.set_card_id(emblem->getId());
    ResponseContainer rc(0);
    ASSERT_EQ(player->cmdResolveCard(resolve, rc, ges), Response::RespOk);
    activeWithHand(12);
    game->nextTurn();
    EXPECT_NE(game->getActivePlayer(), active);
    EXPECT_EQ(exceeded(), 0);
    EXPECT_EQ(game->handSizeHeldPlayer(), -1);
}

// #3913: Reliquary Tower while phased out.
TEST_F(HandSizeHoldTest, APhasedOutPermanentDoesNotChangeTheHandSize)
{
    for (const bool phasedOut : {false, true}) {
        startGame();
        const int active = game->getActivePlayer();
        Server_Player *player = players[active];
        Server_Card *tower = put(player, "Test Tower", ZoneNames::TABLE);
        ASSERT_NE(tower, nullptr);
        GameEventStorage ges;
        ASSERT_EQ(player->setCardAttrHelper(ges, active, ZoneNames::TABLE, tower->getId(), AttrPhasedOut,
                                            phasedOut ? QStringLiteral("1") : QStringLiteral("0")),
                  Response::RespOk);
        activeWithHand(9);
        game->nextTurn();
        EXPECT_EQ(game->handSizeHeldPlayer(), phasedOut ? active : -1);
        delete game;
        game = nullptr;
    }
}

TEST_F(HandSizeHoldTest, TheCleanupHooksRunOnceAndTheLimitIsReadAgainOnRelease)
{
    startGame();
    const int active = game->getActivePlayer();
    Server_Player *player = players[active];
    Server_Card *sweeper = put(player, "Test Sweeper", ZoneNames::TABLE);
    activeWithHand(9);
    game->nextTurn();
    ASSERT_EQ(game->handSizeHeldPlayer(), active);
    EXPECT_EQ(counters(sweeper), 1);
    game->nextTurn(); // held again: the hooks do not run again
    EXPECT_EQ(counters(sweeper), 1);
    ASSERT_EQ(discard(player, 2), Response::RespOk);
    EXPECT_NE(game->getActivePlayer(), active);
    EXPECT_EQ(counters(sweeper), 1);
}

TEST_F(HandSizeHoldTest, ARaisedLimitReleasesTheHold)
{
    startGame();
    const int active = game->getActivePlayer();
    Server_Player *player = activeWithHand(9);
    game->nextTurn();
    ASSERT_EQ(game->handSizeHeldPlayer(), active);
    // An Effect that lifts the limit arrives while held: the next command sees a limit the hand fits.
    Server_Card *emblem = put(player, "Test Emblem", ZoneNames::STACK);
    GameCommand gc;
    gc.MutableExtension(Command_ResolveCard::ext)->set_card_id(emblem->getId());
    ASSERT_EQ(command(player, gc), Response::RespOk);
    EXPECT_NE(game->getActivePlayer(), active);
}

TEST_F(HandSizeHoldTest, ConcedingReleasesTheHold)
{
    startGame();
    const int active = game->getActivePlayer();
    Server_Player *player = activeWithHand(9);
    game->nextTurn();
    ASSERT_EQ(game->handSizeHeldPlayer(), active);
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(player->cmdConcede(Command_Concede(), rc, ges), Response::RespOk);
    ASSERT_TRUE(game->getGameStarted());
    EXPECT_NE(game->getActivePlayer(), active);
    EXPECT_EQ(game->handSizeHeldPlayer(), -1);
}

TEST_F(HandSizeHoldTest, AJudgeForcedPassGoesOn)
{
    startGame();
    const int active = game->getActivePlayer();
    activeWithHand(9);
    game->nextTurn();
    ASSERT_EQ(game->handSizeHeldPlayer(), active);
    game->passTurn(true);
    EXPECT_NE(game->getActivePlayer(), active);
    EXPECT_EQ(game->handSizeHeldPlayer(), -1);
}

TEST_F(HandSizeHoldTest, ARejoiningClientIsToldTheHoldIsOn)
{
    startGame();
    const int active = game->getActivePlayer();
    activeWithHand(9);
    game->nextTurn();
    Event_GameStateChanged state = game->createGameStateChangedEvent(players[(active + 1) % 3], false, false);
    ASSERT_TRUE(state.has_hand_size_hold());
    EXPECT_EQ(state.hand_size_hold().player_id(), active);
    EXPECT_EQ(state.hand_size_hold().hand_size(), 9);
    EXPECT_EQ(state.hand_size_hold().limit(), 7);
}
