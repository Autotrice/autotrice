/** @file t8_204_repeat_loops_and_dice_remaining_options_test.cpp
 *  @brief repeat loops and dice: remaining options. `RollDice` with `SubsForEach$ True` runs a branch per kept die,
 *  `UseHighestRoll$ True` lets the highest kept die pick the branch, and `NoteDoubles$` still feeds the link after
 *  the roll. Uses made-up scripts only.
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

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_roll_die.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// Standalone movecard test (not in grouped-tests.cmake): it owns the `rng` the server library references.
RNG_Abstract *rng = nullptr;

namespace
{

/// Returns the queued values in order, then the lowest.
class SeqRng : public RNG_Abstract
{
public:
    QList<int> queue;
    unsigned int rand(int min, int) override
    {
        return static_cast<unsigned int>(queue.isEmpty() ? min : queue.takeFirst());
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
    // 1 gains 3, 2 loses 1, 3-6 lose 10; then the plain SubAbility$ gains 1.
    {"each", "Name:Test Each Roll\nManaCost:1 R\nTypes:Sorcery\n"
             "A:SP$ RollDice | Amount$ 2 | Sides$ 6 | SubsForEach$ True | "
             "ResultSubAbilities$ 1:DBGain,2:DBLose,3-6:DBNone | SubAbility$ DBAfter\n"
             "SVar:DBGain:DB$ GainLife | LifeAmount$ 3\n"
             "SVar:DBLose:DB$ LoseLife | Defined$ You | LifeAmount$ 1\n"
             "SVar:DBNone:DB$ LoseLife | Defined$ You | LifeAmount$ 10\n"
             "SVar:DBAfter:DB$ GainLife | LifeAmount$ 1\n"},
    // SubsForEach with NoteDoubles: the doubles store is read by the link after the roll.
    {"doubles", "Name:Test Each Doubles\nManaCost:1 R\nTypes:Sorcery\n"
                "A:SP$ RollDice | Amount$ 2 | SubsForEach$ True | ResultSubAbilities$ 1-6:DBTick | "
                "NoteDoubles$ True | SubAbility$ DBDS\n"
                "SVar:DBTick:DB$ GainLife | LifeAmount$ 1\n"
                "SVar:DBDS:DB$ GainLife | LifeAmount$ 5 | ConditionCheckSVar$ Doubles | ConditionSVarCompare$ EQ1\n"},
    // 1-9 lose 10, 10-19 gain 5, 20 gains 20: ranges that tell the highest die from the sum.
    {"highest", "Name:Test Highest Roll\nManaCost:1 R\nTypes:Sorcery\n"
                "A:SP$ RollDice | Sides$ 20 | Amount$ 2 | UseHighestRoll$ True | "
                "ResultSubAbilities$ 1-9:DBLow,10-19:DBMid,20:DBHigh\n"
                "SVar:DBLow:DB$ LoseLife | Defined$ You | LifeAmount$ 10\n"
                "SVar:DBMid:DB$ GainLife | LifeAmount$ 5\n"
                "SVar:DBHigh:DB$ GainLife | LifeAmount$ 20\n"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Test Each Roll", "main");
    deck.addCard("Test Each Roll", "main");
    deck.addCard("Test Each Doubles", "main");
    deck.addCard("Test Each Doubles", "main");
    deck.addCard("Test Highest Roll", "main");
    deck.addCard("Test Highest Roll", "main");
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class RepeatLoopsDiceTest : public ::testing::Test
{
protected:
    SeqRng testRng;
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

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }
};

} // namespace

TEST_F(RepeatLoopsDiceTest, SupportCheck)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    // The two remaining RollDice options are read now.
    EXPECT_EQ(checkAbilityLink(
                  ScriptAbility::parse("DB$ RollDice | Amount$ 2 | SubsForEach$ True | ResultSubAbilities$ 1:A,2:B")),
              QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ RollDice | Sides$ 20 | Amount$ 2 | UseHighestRoll$ True | "
                                                    "ResultSubAbilities$ 1-9:A,10-19:B,20:C")),
              QStringList{});
    // Each is only the exact word True (or False); anything else stays manual with its own reason.
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ RollDice | SubsForEach$ Yes | ResultSubAbilities$ 1:A")),
              QStringList{"param:RollDice.SubsForEach"});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ RollDice | UseHighestRoll$ Maybe | ResultSubAbilities$ 1:A")),
              QStringList{"param:RollDice.UseHighestRoll"});
    // A coin has neither option.
    EXPECT_FALSE(
        checkAbilityLink(ScriptAbility::parse("DB$ FlipCoin | SubsForEach$ True | WinSubAbility$ A")).isEmpty());
    // One runs a branch per die, the other picks one die: together they can't pick a branch.
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("DB$ RollDice | Amount$ 2 | SubsForEach$ True | "
                                                       "UseHighestRoll$ True | ResultSubAbilities$ 1:A"))
                     .isEmpty());
}

TEST_F(RepeatLoopsDiceTest, SubsForEachRunsABranchForEveryKeptDie)
{
    startGame();
    testRng.queue = {1, 2}; // 1 gains 3, 2 loses 1, then DBAfter gains 1
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Each Roll", ZoneNames::STACK), ges), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 40 + 3 - 1 + 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
}

TEST_F(RepeatLoopsDiceTest, SubsForEachMayRunTheSameBranchTwice)
{
    startGame();
    testRng.queue = {1, 1}; // both dice pick 1: gain 3 twice, then DBAfter
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Each Roll", ZoneNames::STACK), ges), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 40 + 3 + 3 + 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
}

TEST_F(RepeatLoopsDiceTest, UseHighestRollPicksTheHighestKeptDie)
{
    startGame();
    testRng.queue = {1, 9}; // highest 9: the low branch (the sum 10 would pick the middle one)
    GameEventStorage low;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Highest Roll", ZoneNames::STACK), low), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 40 - 10);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 40);

    testRng.queue = {5, 20}; // highest 20: the high branch (the sum 25 is in no range)
    GameEventStorage high;
    ASSERT_EQ(resolve(players[1], put(players[1], "Test Highest Roll", ZoneNames::STACK), high), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 40 + 20);
    ASSERT_EQ(undoResolve(players[1]), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
}

TEST_F(RepeatLoopsDiceTest, NoteDoublesWithSubsForEachFeedsTheFollowingLink)
{
    startGame();
    testRng.queue = {3, 3}; // two ticks plus the doubles bonus
    GameEventStorage doubles;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Each Doubles", ZoneNames::STACK), doubles), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 40 + 1 + 1 + 5);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 40);

    testRng.queue = {3, 4}; // not doubles: only the two ticks
    GameEventStorage mixed;
    ASSERT_EQ(resolve(players[1], put(players[1], "Test Each Doubles", ZoneNames::STACK), mixed), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 40 + 1 + 1);
}
