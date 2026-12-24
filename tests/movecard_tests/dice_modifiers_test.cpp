/** @file dice_modifiers_test.cpp
 *  @brief FlipCoin Amount$ / FlipUntilYouLose$ and RollDice Modifier$: resolve, announce and undo. Uses made-up
 *  scripts only.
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
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_roll_die.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).

namespace
{

/// Returns the queued values in order, then the lowest (heads / 1).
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
    {"flips", "Name:Test Flips\nManaCost:1 R\nTypes:Sorcery\n"
              "A:SP$ FlipCoin | Amount$ 3 | WinSubAbility$ DBWin | LoseSubAbility$ DBLose\n"
              "SVar:DBWin:DB$ GainLife | LifeAmount$ 5\n"
              "SVar:DBLose:DB$ LoseLife | Defined$ You | LifeAmount$ 2\n"},
    {"until", "Name:Test Until\nManaCost:1 R\nTypes:Sorcery\n"
              "A:SP$ FlipCoin | FlipUntilYouLose$ True | WinSubAbility$ DBWin | LoseSubAbility$ DBLose\n"
              "SVar:DBWin:DB$ GainLife | LifeAmount$ 5\n"
              "SVar:DBLose:DB$ LoseLife | Defined$ You | LifeAmount$ 2\n"},
    {"mod", "Name:Test Mod\nManaCost:1 R\nTypes:Sorcery\n"
            "A:SP$ RollDice | Sides$ 6 | Modifier$ 3 | ResultSubAbilities$ 1-6:DBLose,7-9:DBGain\n"
            "SVar:DBLose:DB$ LoseLife | Defined$ You | LifeAmount$ 4\n"
            "SVar:DBGain:DB$ GainLife | LifeAmount$ 7\n"},
    {"negmod", "Name:Test Neg Mod\nManaCost:1 R\nTypes:Sorcery\n"
               "A:SP$ RollDice | Sides$ 6 | Modifier$ -2 | ResultSubAbilities$ 1-4:DBGain,Else:DBLose\n"
               "SVar:DBLose:DB$ LoseLife | Defined$ You | LifeAmount$ 4\n"
               "SVar:DBGain:DB$ GainLife | LifeAmount$ 7\n"},
    {"modx", "Name:Test Mod X\nManaCost:1 R\nTypes:Sorcery\n"
             "A:SP$ RollDice | Sides$ 6 | Modifier$ Y | ResultSubAbilities$ 1-6:DBLose,7-9:DBGain\n"
             "SVar:Y:Number$3\n"
             "SVar:DBLose:DB$ LoseLife | Defined$ You | LifeAmount$ 4\n"
             "SVar:DBGain:DB$ GainLife | LifeAmount$ 7\n"},
    {"modtgt", "Name:Test Mod Tgt\nManaCost:1 R\nTypes:Sorcery\n"
               "A:SP$ TargetOnly | ValidTgts$ Creature | SubAbility$ DBRoll\n"
               "SVar:DBRoll:DB$ RollDice | Sides$ 6 | Modifier$ Y | ResultSubAbilities$ 1-6:DBLose,7-9:DBGain\n"
               "SVar:Y:SpellTargeted$CardManaCostLKI\n"
               "SVar:DBLose:DB$ LoseLife | Defined$ You | LifeAmount$ 4\n"
               "SVar:DBGain:DB$ GainLife | LifeAmount$ 7\n"},
    {"modhand", "Name:Test Mod Hand\nManaCost:1 R\nTypes:Sorcery\n"
                "A:SP$ RollDice | Sides$ 6 | Modifier$ H | ResultSubAbilities$ 7-9:DBLose,Else:DBGain\n"
                "SVar:H:Count$ValidHand Card.YouOwn/Negative\n"
                "SVar:DBLose:DB$ LoseLife | Defined$ You | LifeAmount$ 4\n"
                "SVar:DBGain:DB$ GainLife | LifeAmount$ 7\n"},
    {"chosen", "Name:Test Chosen\nManaCost:1 R\nTypes:Sorcery\n"
               "A:SP$ RollDice | Amount$ 2 | Sides$ 8 | ChosenSVar$ X | OtherSVar$ Y | SubAbility$ DBGain\n"
               "SVar:DBGain:DB$ GainLife | LifeAmount$ X | SubAbility$ DBLose\n"
               "SVar:DBLose:DB$ LoseLife | Defined$ You | LifeAmount$ Y\n"},
    {"evenodd", "Name:Test Even Odd\nManaCost:1 R\nTypes:Sorcery\n"
                "A:SP$ RollDice | Amount$ X | Sides$ 6 | EvenOddResults$ True | SubAbility$ DBGain\n"
                "SVar:X:Number$3\n"
                "SVar:DBGain:DB$ GainLife | LifeAmount$ EvenResults | SubAbility$ DBLose\n"
                "SVar:DBLose:DB$ LoseLife | Defined$ You | LifeAmount$ OddResults\n"},
    {"plain", "Name:Test Plain Roll\nManaCost:R\nTypes:Sorcery\n"
              "A:SP$ RollDice | Sides$ 6 | ResultSVar$ R | SubAbility$ DBGain\n"
              "SVar:DBGain:DB$ GainLife | LifeAmount$ R\n"},
    {"advantage", "Name:Test Advantage\nManaCost:1\nTypes:Enchantment\n"
                  "R:Event$ RollDice | ActiveZones$ Battlefield | ValidPlayer$ You | ReplaceWith$ PlusRoll | "
                  "Description$ Roll one more die and ignore the lowest.\n"
                  "SVar:PlusRoll:DB$ ReplaceEffect | VarName$ Number | VarValue$ ReplaceCount$Number/Plus.1 | "
                  "SubAbility$ IgnoreLowest\n"
                  "SVar:IgnoreLowest:DB$ ReplaceEffect | VarName$ Ignore | VarValue$ ReplaceCount$Ignore/Plus.1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Test Flips", "main");
    deck.addCard("Test Until", "main");
    deck.addCard("Test Mod", "main");
    deck.addCard("Test Neg Mod", "main");
    deck.addCard("Test Mod X", "main");
    deck.addCard("Test Mod Tgt", "main");
    deck.addCard("Test Mod Hand", "main");
    deck.addCard("Test Chosen", "main");
    deck.addCard("Test Even Odd", "main");
    deck.addCard("Test Plain Roll", "main");
    deck.addCard("Test Advantage", "main");
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class DiceModifiersTest : public ::testing::Test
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

    void startGame(bool commander = false, bool automate = true)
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
                          .commanderRules = commander,
                          .automateCardEffects = automate};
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

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    static Server_Card *put(Server_Player *player, const QString &name, const char *to = ZoneNames::TABLE)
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

    void answerPrompt(Server_Player *player, int option)
    {
        const PendingResolve *pending = game->getPendingResolve();
        ASSERT_NE(pending, nullptr);
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_PromptResponse::ext);
        cmd->set_prompt_id(pending->promptId);
        cmd->add_option(option);
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
        ges.sendToGame(game);
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
    }
};

/// The rolls announced in @p ges, as `sides:value`.
static QStringList rollsIn(const GameEventStorage &ges)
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

TEST_F(DiceModifiersTest, CoinAmountFlipsEachTimeAndUndoes)
{
    startGame();
    testRng.queue = {1, 2, 1}; // win, lose, win
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Flips", ZoneNames::STACK), ges), Response::RespOk);
    EXPECT_EQ(rollsIn(ges), (QStringList{"2:1", "2:2", "2:1"}));
    EXPECT_EQ(players[0]->getLifeTotal(), 40 + 5 - 2 + 5);
    ASSERT_EQ(undoResolve(players[0], ges), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
}

TEST_F(DiceModifiersTest, FlipUntilYouLoseStopsAtFirstLoss)
{
    startGame();
    testRng.queue = {1, 1, 2, 1}; // two wins, then the loss ends it; the last value is never flipped
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Until", ZoneNames::STACK), ges), Response::RespOk);
    EXPECT_EQ(rollsIn(ges), (QStringList{"2:1", "2:1", "2:2"}));
    EXPECT_EQ(players[0]->getLifeTotal(), 40 + 5 + 5 - 2);
    ASSERT_EQ(undoResolve(players[0], ges), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
}

TEST_F(DiceModifiersTest, FlipUntilYouLoseImmediateLoss)
{
    startGame();
    testRng.queue = {2};
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Until", ZoneNames::STACK), ges), Response::RespOk);
    EXPECT_EQ(rollsIn(ges), QStringList{"2:2"});
    EXPECT_EQ(players[0]->getLifeTotal(), 38);
}

TEST_F(DiceModifiersTest, RollModifierShiftsTheBranch)
{
    startGame();
    testRng.queue = {2}; // 2 + 3 = 5: the low branch
    GameEventStorage low;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Mod", ZoneNames::STACK), low), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 36);
    testRng.queue = {5}; // 5 + 3 = 8: the high branch, which a bare d6 could never reach
    GameEventStorage high;
    ASSERT_EQ(resolve(players[1], put(players[1], "Test Mod", ZoneNames::STACK), high), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 47);
    ASSERT_EQ(undoResolve(players[1], high), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
}

/// A total pushed below zero by Modifier$ still picks its branch (Else), and the announced roll is the die as rolled.
TEST_F(DiceModifiersTest, NegativeTotalAnnouncesTheNaturalDie)
{
    startGame();
    testRng.queue = {1}; // 1 - 2 = -1: no range holds it, so Else runs
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Neg Mod", ZoneNames::STACK), ges), Response::RespOk);
    EXPECT_EQ(rollsIn(ges), QStringList{"6:1"});
    EXPECT_EQ(players[0]->getLifeTotal(), 36);
    ASSERT_EQ(undoResolve(players[0], ges), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
}

TEST_F(DiceModifiersTest, ModifierCountedFromAnSvar)
{
    startGame();
    testRng.queue = {5}; // 5 + 3 = 8
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Mod X", ZoneNames::STACK), ges), Response::RespOk);
    EXPECT_EQ(rollsIn(ges), QStringList{"6:5"});
    EXPECT_EQ(players[0]->getLifeTotal(), 47);
    ASSERT_EQ(undoResolve(players[0], ges), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
}

/// Modifier$ `/Negative` subtracts the hand: a 6 less the cards in hand is never above 5, so the Else branch runs.
TEST_F(DiceModifiersTest, NegativeHandCountSubtracts)
{
    startGame();
    testRng.queue = {6};
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Mod Hand", ZoneNames::STACK), ges), Response::RespOk);
    EXPECT_EQ(rollsIn(ges), QStringList{"6:6"});
    EXPECT_EQ(players[0]->getLifeTotal(), 47);
    ASSERT_EQ(undoResolve(players[0], ges), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
}

/// Modifier$ counting the chain's target: the Bear's mana value (2) is added to the die (5), reaching the 7-9 branch.
TEST_F(DiceModifiersTest, ModifierReadsTheChainsTarget)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear");
    ASSERT_NE(bear, nullptr);
    Server_Card *spell = put(players[0], "Test Mod Tgt", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    Command_CreateArrow arrow;
    arrow.set_start_player_id(players[0]->getPlayerId());
    arrow.set_start_zone(ZoneNames::STACK);
    arrow.set_start_card_id(spell->getId());
    arrow.set_target_player_id(players[1]->getPlayerId());
    arrow.set_target_zone(ZoneNames::TABLE);
    arrow.set_target_card_id(bear->getId());
    ResponseContainer rc(0);
    GameEventStorage cast;
    ASSERT_EQ(players[0]->cmdCreateArrow(arrow, rc, cast), Response::RespOk);
    testRng.queue = {5};
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(rollsIn(ges), QStringList{"6:5"});
    EXPECT_EQ(players[0]->getLifeTotal(), 47);
    ASSERT_EQ(undoResolve(players[0], ges), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
}

TEST_F(DiceModifiersTest, ChosenResultFeedsTheChosenAndOtherSvars)
{
    startGame();
    testRng.queue = {3, 7};
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Chosen", ZoneNames::STACK), ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr); // which of the two dice to keep
    testRng.queue = {1, 1};                        // answering must not roll again
    answerPrompt(players[0], 1);                   // keep the 7: gain 7, lose the other 3
    EXPECT_EQ(players[0]->getLifeTotal(), 40 + 7 - 3);
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
}

TEST_F(DiceModifiersTest, EvenAndOddResultsAreCounted)
{
    startGame();
    testRng.queue = {2, 3, 6}; // two even, one odd
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Even Odd", ZoneNames::STACK), ges), Response::RespOk);
    EXPECT_EQ(rollsIn(ges), QStringList{"6:11"});
    EXPECT_EQ(players[0]->getLifeTotal(), 40 + 2 - 1);
    ASSERT_EQ(undoResolve(players[0], ges), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
}

TEST_F(DiceModifiersTest, AdvantageRollsOneMoreDieAndIgnoresTheLowest)
{
    startGame();
    put(players[0], "Test Advantage");
    testRng.queue = {2, 5}; // the 2 is ignored
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Plain Roll", ZoneNames::STACK), ges), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 40 + 5);
    ASSERT_EQ(undoResolve(players[0], ges), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
}

TEST_F(DiceModifiersTest, AdvantageDoesNotApplyToAnotherPlayersRoll)
{
    startGame();
    put(players[0], "Test Advantage");
    testRng.queue = {2, 5};
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[1], put(players[1], "Test Plain Roll", ZoneNames::STACK), ges), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 40 + 2);
}

} // namespace
