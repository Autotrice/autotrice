/** @file t8_500_cleanup_step_waits_for_a_trigger_test.cpp
 *  @brief t8-500: the cleanup step waits for a trigger it offered (CR 514.3a), in every ruleset, then runs cleanup
 *         again; a forced pass still gets through. Phase$ Cleanup is read for ordinary lines now, Untap is not.
 *         Made-up cards.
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
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/trigger_spec.h>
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

// A delayed Phase$ Cleanup trigger (the shape of Cunning, Thawing Glaciers and Waylay), and a `Static$ True`
// cleanup line that runs without being offered.
const char *kScripts[][2] = {
    {"linger", "Name:Test Linger\nManaCost:0\nTypes:Sorcery\nA:SP$ GainLife | LifeAmount$ 0 | SubAbility$ Delay\n"
               "SVar:Delay:DB$ DelayedTrigger | Mode$ Phase | Phase$ Cleanup | ValidPlayer$ Player | Execute$ Heal\n"
               "SVar:Heal:DB$ GainLife | Defined$ You | LifeAmount$ 2\n"},
    {"statue", "Name:Test Statue\nManaCost:0\nTypes:Artifact\n"
               "T:Mode$ Phase | Phase$ Cleanup | ValidPlayer$ You | TriggerZones$ Battlefield | Static$ True | "
               "Execute$ TrigCounter\n"
               "SVar:TrigCounter:DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ 1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Linger", "Test Statue"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class CleanupTriggerTest : public ::testing::Test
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

    void startGame(bool commanderRules)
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
                          .commanderRules = commanderRules,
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

    /// The command path (not the direct call), so what follows a command runs.
    static Response::ResponseCode command(Server_Player *player, const GameCommand &gc)
    {
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->processGameCommand(gc, rc, ges);
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card)
    {
        GameCommand gc;
        gc.MutableExtension(Command_ResolveCard::ext)->set_card_id(card ? card->getId() : -1);
        return command(player, gc);
    }

    static Response::ResponseCode pass(Server_Player *player)
    {
        GameCommand gc;
        gc.MutableExtension(Command_NextTurn::ext);
        return command(player, gc);
    }

    static int offersOn(Server_Player *player)
    {
        int n = 0;
        for (const Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            n += card->isOfferedTrigger() ? 1 : 0;
        }
        return n;
    }

    static Server_Card *firstOffer(Server_Player *player)
    {
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                return card;
            }
        }
        return nullptr;
    }

    static int counters(const Server_Card *card)
    {
        int total = 0;
        for (int n : card->getCounters()) {
            total += n;
        }
        return total;
    }

    /// Draws until the active player holds @p cards.
    Server_Player *activeWithHand(int cards)
    {
        Server_Player *active = players[game->getActivePlayer()];
        GameEventStorage ges;
        active->drawCards(ges, qMax(0, cards - zone(active, ZoneNames::HAND)->getCards().size()));
        return active;
    }

    /// Resolves a delayed Phase$ Cleanup trigger onto the current turn, from the active player's hand.
    Server_Player *armDelayedCleanup()
    {
        Server_Player *active = players[game->getActivePlayer()];
        EXPECT_EQ(resolve(active, put(active, "Test Linger", ZoneNames::STACK)), Response::RespOk);
        return active;
    }
};

// ---- the parser -----------------------------------------------------------------------------------------------

TEST(CleanupPhaseSpec, OrdinaryCleanupLineIsReadNow)
{
    using namespace rules;
    const TriggerSpec cleanup =
        TriggerSpec::parse(ScriptAbility::parse(QStringLiteral("Mode$ Phase | Phase$ Cleanup | Execute$ X")));
    EXPECT_TRUE(cleanup.supported()) << cleanup.unsupported.join(",").toStdString();
    EXPECT_EQ(cleanup.phase, 11);
    // Untap still has no priority: only a line the server runs there is read.
    const TriggerSpec untap =
        TriggerSpec::parse(ScriptAbility::parse(QStringLiteral("Mode$ Phase | Phase$ Untap | Execute$ X")));
    EXPECT_FALSE(untap.supported());
    EXPECT_TRUE(untap.unsupported.contains(QStringLiteral("trigger-param:Phase.Phase")));
    const TriggerSpec staticUntap = TriggerSpec::parse(
        ScriptAbility::parse(QStringLiteral("Mode$ Phase | Phase$ Untap | Static$ True | Execute$ X")));
    EXPECT_TRUE(staticUntap.supported()) << staticUntap.unsupported.join(",").toStdString();
}

// ---- the server -----------------------------------------------------------------------------------------------

TEST_F(CleanupTriggerTest, ACleanupTriggerHoldsTheTurnUntilItIsResolved)
{
    startGame(/*commanderRules=*/false); // the hold does not need Commander rules
    const int activeId = game->getActivePlayer();
    Server_Player *active = armDelayedCleanup();
    ASSERT_EQ(active->getLifeTotal(), 40);

    game->endTurnToCleanup();
    EXPECT_EQ(game->getActivePlayer(), activeId) << "the turn waits in cleanup for its trigger";
    ASSERT_EQ(offersOn(active), 1);
    EXPECT_EQ(active->getLifeTotal(), 40) << "nothing ran yet";

    ASSERT_EQ(resolve(active, firstOffer(active)), Response::RespOk);
    EXPECT_EQ(active->getLifeTotal(), 42);
    EXPECT_NE(game->getActivePlayer(), activeId) << "the turn goes on once the trigger is dealt with";
    EXPECT_EQ(offersOn(active), 0);
}

TEST_F(CleanupTriggerTest, TheHoldDoesNotOfferTheSameTriggerAgain)
{
    startGame(/*commanderRules=*/false);
    const int activeId = game->getActivePlayer();
    Server_Player *active = armDelayedCleanup();
    game->endTurnToCleanup();
    ASSERT_EQ(offersOn(active), 1);

    // Passing while it is offered is refused (#3313), never a second offer.
    ASSERT_EQ(pass(active), Response::RespContextError);
    EXPECT_EQ(game->getActivePlayer(), activeId);
    EXPECT_EQ(offersOn(active), 1);
    EXPECT_EQ(active->getLifeTotal(), 40);
}

TEST_F(CleanupTriggerTest, AForcedPassGoesOn)
{
    startGame(/*commanderRules=*/false);
    const int activeId = game->getActivePlayer();
    Server_Player *active = armDelayedCleanup();
    game->endTurnToCleanup();
    ASSERT_EQ(offersOn(active), 1);

    EXPECT_FALSE(game->passTurn(/*force=*/true));
    EXPECT_NE(game->getActivePlayer(), activeId);
    EXPECT_EQ(offersOn(active), 1) << "the forced pass leaves the offer where it was";
}

TEST_F(CleanupTriggerTest, TheCleanupTriggerResolveIsOneUndoableUnit)
{
    startGame(/*commanderRules=*/false);
    Server_Player *active = armDelayedCleanup();
    game->endTurnToCleanup();
    ASSERT_EQ(offersOn(active), 1);
    ASSERT_EQ(resolve(active, firstOffer(active)), Response::RespOk);
    ASSERT_EQ(active->getLifeTotal(), 42);

    Command_UndoResolve undo;
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(active->cmdUndoResolve(undo, rc, ges), Response::RespOk);
    EXPECT_EQ(active->getLifeTotal(), 40) << "the resolve and the turn change undo together";
}

TEST_F(CleanupTriggerTest, CommanderHandSizeHoldsAfterTheTriggerResolves)
{
    startGame(/*commanderRules=*/true);
    const int activeId = game->getActivePlayer();
    Server_Player *active = activeWithHand(9);
    EXPECT_EQ(resolve(active, put(active, "Test Linger", ZoneNames::STACK)), Response::RespOk);

    game->endTurnToCleanup();
    ASSERT_EQ(offersOn(active), 1);
    EXPECT_EQ(game->handSizeHeldPlayer(), -1) << "the trigger is dealt with first";

    ASSERT_EQ(resolve(active, firstOffer(active)), Response::RespOk);
    EXPECT_EQ(game->getActivePlayer(), activeId) << "the oversized hand still holds the turn";
    EXPECT_EQ(game->handSizeHeldPlayer(), activeId);
}

TEST_F(CleanupTriggerTest, AStaticCleanupLineRunsAndDoesNotHold)
{
    startGame(/*commanderRules=*/false);
    const int activeId = game->getActivePlayer();
    Server_Player *active = players[activeId];
    Server_Card *statue = put(active, "Test Statue", ZoneNames::TABLE);

    game->endTurnToCleanup();
    EXPECT_NE(game->getActivePlayer(), activeId);
    EXPECT_EQ(counters(statue), 1);
    EXPECT_EQ(offersOn(active), 0);
}

} // namespace
