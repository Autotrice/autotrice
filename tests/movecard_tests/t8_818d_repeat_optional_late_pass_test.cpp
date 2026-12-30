/** @file t8_818d_repeat_optional_late_pass_test.cpp
 *  @brief TRAIN-T8-818D-REPEAT-OPTIONAL-LATE-PASS: Focused slice tests
 *         Uses made-up scripts only.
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
#include <deque>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

class QuietRng : public RNG_Abstract
{
public:
    std::deque<int> queue; ///< the next results, front first; the low end once it runs out
    unsigned int rand(int min, int) override
    {
        if (queue.empty()) {
            return static_cast<unsigned int>(min);
        }
        const int next = queue.front();
        queue.pop_front();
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
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    // "You may repeat": a coin a pass; heads gains 1, tails is counted and ends the loop.
    {"gambler", "Name:Test Gambler\nManaCost:B\nTypes:Sorcery\nA:SP$ Repeat | RepeatSubAbility$ DBFlip | "
                "RepeatCheckSVar$ Tails | RepeatSVarCompare$ EQ0 | RepeatOptional$ True\nSVar:Tails:Number$0\n"
                "SVar:DBFlip:DB$ FlipCoin | WinSubAbility$ DBHeads | LoseSubAbility$ DBTails\n"
                "SVar:DBHeads:DB$ GainLife | Defined$ You | LifeAmount$ 1\n"
                "SVar:DBTails:DB$ StoreSVar | SVar$ Tails | Type$ CountSVar | Expression$ Tails/Plus.1\n"},
    // Heads counts a win before the pause; the loop goes on while fewer than two are counted.
    {"winner", "Name:Test Winner\nManaCost:B\nTypes:Sorcery\nA:SP$ Repeat | RepeatSubAbility$ DBFlip | "
               "RepeatCheckSVar$ Wins | RepeatSVarCompare$ LT2 | RepeatOptional$ True\nSVar:Wins:Number$0\n"
               "SVar:DBFlip:DB$ FlipCoin | WinSubAbility$ DBWin\n"
               "SVar:DBWin:DB$ StoreSVar | SVar$ Wins | Type$ CountSVar | Expression$ Wins/Plus.1\n"},
    // A die a pass: 1-3 loses 1, 4-6 gains 1; no stop condition, only the question.
    {"roller", "Name:Test Roller\nManaCost:B\nTypes:Sorcery\nA:SP$ Repeat | RepeatSubAbility$ DBRoll | "
               "RepeatOptional$ True\n"
               "SVar:DBRoll:DB$ RollDice | Sides$ 6 | ResultSubAbilities$ 1-3:DBLose,4-6:DBGain\n"
               "SVar:DBLose:DB$ LoseLife | Defined$ You | LifeAmount$ 1\n"
               "SVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ 1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Gambler", "Test Roller", "Test Winner"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T8818dRepeatOptionalLatePassTest : public ::testing::Test
{
protected:
    QuietRng testRng;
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
        keepAllOpeningHands(game);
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

Response::ResponseCode answerRepeat(Server_Player *player, Server_Game *game, bool yes)
{
    Command_PromptResponse cmd;
    cmd.set_prompt_id(game->getPendingResolve()->promptId);
    cmd.add_option(yes ? 0u : 1u);
    ResponseContainer rc(0);
    GameEventStorage ges;
    return player->cmdPromptResponse(cmd, rc, ges);
}

TEST_F(T8818dRepeatOptionalLatePassTest, TheNextCoinIsNotFlippedUntilThePlayerSaysYes)
{
    startGame();
    Server_Player *p = players[0];
    testRng.queue = {1, 1, 2}; // heads, heads, tails
    Server_Card *spell = put(p, "Test Gambler", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr) << "asked whether to flip again";
    EXPECT_EQ(testRng.queue.size(), 2u) << "only the first coin is flipped before the answer";
    EXPECT_EQ(p->getLifeTotal(), 41);
    ASSERT_EQ(answerRepeat(p, game, true), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(testRng.queue.size(), 1u) << "the second coin is flipped after the yes";
    EXPECT_EQ(p->getLifeTotal(), 42);
    ASSERT_EQ(answerRepeat(p, game, true), Response::RespOk);
    // tails: the stop condition fails, so the loop ends without a question
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(testRng.queue.empty());
    EXPECT_EQ(p->getLifeTotal(), 42);
}

TEST_F(T8818dRepeatOptionalLatePassTest, SayingNoKeepsTheFirstPassAndFlipsNoMore)
{
    startGame();
    Server_Player *p = players[0];
    testRng.queue = {1, 1};
    Server_Card *spell = put(p, "Test Gambler", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(answerRepeat(p, game, false), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(testRng.queue.size(), 1u);
    EXPECT_EQ(p->getLifeTotal(), 41);
}

TEST_F(T8818dRepeatOptionalLatePassTest, DicePassesAskBetweenRollsAndUndoTakesAllBack)
{
    startGame();
    Server_Player *p = players[0];
    testRng.queue = {6, 5, 6};
    Server_Card *spell = put(p, "Test Roller", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(testRng.queue.size(), 2u);
    EXPECT_EQ(p->getLifeTotal(), 41);
    ASSERT_EQ(answerRepeat(p, game, true), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(testRng.queue.size(), 1u);
    EXPECT_EQ(p->getLifeTotal(), 42) << "each pass reads its own roll";
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(p, undoEvents), Response::RespOk);
    EXPECT_EQ(p->getLifeTotal(), 40) << "undo restores the starting life";
    EXPECT_EQ(game->getPendingResolve(), nullptr);
}

TEST_F(T8818dRepeatOptionalLatePassTest, UndoWhileAskedAfterALatePassTakesEveryPassBack)
{
    startGame();
    Server_Player *p = players[0];
    testRng.queue = {1, 1, 1};
    Server_Card *spell = put(p, "Test Gambler", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    ASSERT_EQ(answerRepeat(p, game, true), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(p->getLifeTotal(), 42);
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(p, undoEvents), Response::RespOk);
    EXPECT_EQ(p->getLifeTotal(), 40);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(spell->getZone()->getName(), QString(ZoneNames::STACK));
}

TEST_F(T8818dRepeatOptionalLatePassTest, AStoredCounterBeforeAPauseSurvivesTheResume)
{
    startGame();
    Server_Player *p = players[0];
    testRng.queue = {1, 1, 1};
    Server_Card *spell = put(p, "Test Winner", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr) << "one win counted: asked whether to flip again";
    EXPECT_EQ(testRng.queue.size(), 2u);
    ASSERT_EQ(answerRepeat(p, game, true), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "two wins counted: the loop ends without a question";
    EXPECT_EQ(testRng.queue.size(), 1u);
}

TEST(T8818dRepeatOptionalLatePassSupport, OptionalLoopsWithCoinDiceAndChoicePassesRaiseNoOptionalPassReason)
{
    const auto reasons = [](const char *body) {
        const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ Repeat | "
                                            "RepeatSubAbility$ DBP | RepeatOptional$ True\n") +
                             QString::fromLatin1(body);
        const rules::FaceSupport s = rules::checkSupport(rules::CardScript::parse(text).faces[0]);
        return s.abilities.isEmpty() ? QStringList() : s.abilities[0].reasons;
    };
    for (const char *body :
         {"SVar:DBP:DB$ FlipCoin | WinSubAbility$ DBL\nSVar:DBL:DB$ LoseLife | Defined$ You | LifeAmount$ 1\n",
          "SVar:DBP:DB$ RollDice | Sides$ 6 | ResultSubAbilities$ 1-6:DBL\n"
          "SVar:DBL:DB$ LoseLife | Defined$ You | LifeAmount$ 1\n",
          "SVar:DBP:DB$ GenericChoice | Defined$ You | Choices$ DBL,DBL\n"
          "SVar:DBL:DB$ LoseLife | Defined$ You | LifeAmount$ 1 | ChoiceDescription$ Lose\n"}) {
        const QStringList r = reasons(body);
        for (const QString &reason : r) {
            EXPECT_FALSE(reason.startsWith(QLatin1String("repeat:optional-pass:"))) << r.join(',').toStdString();
        }
    }
    // a Clash pass still can't be run and paused after
    const QStringList clash = reasons("SVar:DBP:DB$ Clash | WinSubAbility$ DBL\nSVar:DBL:DB$ LoseLife | Defined$ You | "
                                      "LifeAmount$ 1\n");
    EXPECT_FALSE(clash.isEmpty());
}

} // namespace
