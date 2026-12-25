/** @file train_t8_dice_flip_count_x_p1_test.cpp
 *  @brief A FlipCoin with Heads/Tails branches that read X flips all coins, then runs each branch once
 *         with its own count; a branch that never reads X still runs once per flip.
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

#include <deque>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_roll_die.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/dice_spec.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

/// Rolls the lowest or the highest value, as set.
class FixedRng : public RNG_Abstract
{
public:
    std::deque<int> results; ///< the next results, 1 heads and 2 tails; empty gives heads
    unsigned int rand(int min, int) override
    {
        if (results.empty()) {
            return static_cast<unsigned int>(min);
        }
        const int next = results.front();
        results.pop_front();
        return static_cast<unsigned int>(next);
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
    {"ral", "Name:Test Ral Spell\nManaCost:1 R\nTypes:Sorcery\n"
            "A:SP$ FlipCoin | Amount$ 5 | NoCall$ True | HeadsSubAbility$ DBGain | TailsSubAbility$ DBLose | "
            "SpellDescription$ Flip five coins.\n"
            "SVar:DBGain:DB$ GainLife | LifeAmount$ X\n"
            "SVar:DBLose:DB$ LoseLife | Defined$ You | LifeAmount$ X\n"},
    {"ralt", "Name:Test Ral Target Spell\nManaCost:1 R\nTypes:Sorcery\n"
             "A:SP$ FlipCoin | ValidTgts$ Opponent | Amount$ 5 | NoCall$ True | HeadsSubAbility$ DBHit | "
             "TailsSubAbility$ DBGain | SpellDescription$ Flip five coins.\n"
             "SVar:DBHit:DB$ LoseLife | Defined$ Targeted | LifeAmount$ X\n"
             "SVar:DBGain:DB$ GainLife | LifeAmount$ X\n"},
    {"giant", "Name:Test Giant Spell\nManaCost:1 R\nTypes:Sorcery\n"
              "A:SP$ FlipCoin | Amount$ 2 | NoCall$ True | HeadsSubAbility$ DBHeads | TailsSubAbility$ DBTails | "
              "SpellDescription$ Flip two coins.\n"
              "SVar:DBHeads:DB$ GainLife | LifeAmount$ 7 | ConditionCheckSVar$ X | ConditionSVarCompare$ EQ2\n"
              "SVar:DBTails:DB$ LoseLife | Defined$ You | LifeAmount$ 3 | ConditionCheckSVar$ X | "
              "ConditionSVarCompare$ EQ2\n"},
    {"urza", "Name:Test Urza Spell\nManaCost:1 R\nTypes:Sorcery\n"
             "A:SP$ FlipCoin | Amount$ 5 | NoCall$ True | HeadsSubAbility$ DBGain | SpellDescription$ Flip five.\n"
             "SVar:DBGain:DB$ GainLife | LifeAmount$ 1\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Test Ral Spell", "main");
    deck.addCard("Test Ral Target Spell", "main");
    deck.addCard("Test Giant Spell", "main");
    deck.addCard("Test Urza Spell", "main");
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class DiceFlipCountXTest : public ::testing::Test
{
protected:
    FixedRng testRng;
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

/// The rolls announced in @p ges, as `sides:value`.
QStringList rollsIn(const GameEventStorage &ges)
{
    QStringList rolls;
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_RollDie::ext)) {
            const Event_RollDie &roll = event.GetExtension(Event_RollDie::ext);
            rolls.append(QStringLiteral("%1:%2").arg(roll.sides()).arg(roll.value()));
        }
    }
    return rolls;
}

/// Flips with the given results (1 heads, 2 tails), resolves the spell, returns the life change.
#define FLIP_LIFE(player, spell, ...)                                                                                  \
    [&] {                                                                                                              \
        testRng.results = {__VA_ARGS__};                                                                               \
        GameEventStorage ges;                                                                                          \
        EXPECT_EQ(resolve(player, put(player, spell, ZoneNames::STACK), ges), Response::RespOk);                       \
        return player->getLifeTotal() - 40;                                                                            \
    }()

TEST_F(DiceFlipCountXTest, HeadsBranchRunsOnceWithHeadsCount)
{
    startGame();
    // H T H H T: heads run once with X=3 (+3), tails once with X=2 (-2).
    EXPECT_EQ(FLIP_LIFE(players[0], "Test Ral Spell", 1, 2, 1, 1, 2), 1);
}

TEST_F(DiceFlipCountXTest, AllFlipsAnnouncedAndZeroCountBranchSkipped)
{
    startGame();
    testRng.results = {2, 2, 2, 2, 2};
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Ral Spell", ZoneNames::STACK), ges), Response::RespOk);
    EXPECT_EQ(rollsIn(ges), (QStringList{"2:2", "2:2", "2:2", "2:2", "2:2"}));
    EXPECT_EQ(players[0]->getLifeTotal(), 35); // tails once with X=5, heads never ran
}

TEST_F(DiceFlipCountXTest, TwoHeadedGiantEachBranchReadsItsOwnCount)
{
    startGame();
    EXPECT_EQ(FLIP_LIFE(players[0], "Test Giant Spell", 1, 1), 7);
    EXPECT_EQ(FLIP_LIFE(players[1], "Test Giant Spell", 2, 2), -3);
    EXPECT_EQ(FLIP_LIFE(players[2], "Test Giant Spell", 1, 2), 0);
}

TEST_F(DiceFlipCountXTest, BranchThatDoesNotReadXStillRunsPerFlip)
{
    startGame();
    EXPECT_EQ(FLIP_LIFE(players[0], "Test Urza Spell", 1, 2, 1, 1, 2), 3);
}

TEST_F(DiceFlipCountXTest, SupportCheckAcceptsTheCountAsX)
{
    startGame();
    const auto script = server.library.load(QStringLiteral("ral"));
    ASSERT_TRUE(script);
    const rules::CardFace &face = script->faces.first();
    EXPECT_TRUE(face.svars.contains(rules::rollResultKey(QStringLiteral("X"))));
    EXPECT_TRUE(rules::DiceSpec::parse(face.abilities.first(), &face.svars).headsCountOnce);
}

TEST_F(DiceFlipCountXTest, TargetedFlipTakesOneTargetAndUndoRestores)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Ral Target Spell", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    Command_CreateArrow arrow;
    arrow.set_start_player_id(players[0]->getPlayerId());
    arrow.set_start_zone(ZoneNames::STACK);
    arrow.set_start_card_id(spell->getId());
    arrow.set_target_player_id(players[1]->getPlayerId());
    ResponseContainer rc(0);
    GameEventStorage arrowGes;
    ASSERT_EQ(players[0]->cmdCreateArrow(arrow, rc, arrowGes), Response::RespOk);
    testRng.results = {1, 2, 1, 1, 2}; // heads x3 hit the target, tails x2 gain
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(rollsIn(ges).size(), 5);
    EXPECT_EQ(players[1]->getLifeTotal(), 37);
    EXPECT_EQ(players[0]->getLifeTotal(), 42);
    EXPECT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
}
