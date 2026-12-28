/** @file t8_kw_die_roll_adjust_test.cpp
 *  @brief `S:Mode$ RollDiceIncrement` (Xenosquirrels, Night Shift of the Living Dead): after its holder's controller
 *  rolls a die they may pay the line's cost (remove a +1/+1 counter, pay 1 life) to change the result by 1. Support
 *  check, prompt, effect, the once-each-turn limit and undo.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_mutators.h"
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
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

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

const char *const kXeno =
    "Name:Test Xeno\nManaCost:1 B\nTypes:Creature Alien Squirrel\nPT:0/0\nK:etbCounter:P1P1:2\n"
    "S:Mode$ RollDiceIncrement | Cost$ SubCounter<1/P1P1> | ValidPlayer$ You | Description$ After you roll a die, "
    "you may remove a +1/+1 counter from this creature. If you do, increase or decrease the result by 1.\n"
    "AI:RemoveDeck:All\n";
const char *const kNight =
    "Name:Test Night\nManaCost:3 B\nTypes:Enchantment\n"
    "T:Mode$ RolledDie | TriggerZones$ Battlefield | Execute$ TrigToken | ValidPlayer$ You | ValidResult$ EQ6 | "
    "TriggerDescription$ Whenever you roll a 6, create a 2/2 black Zombie Employee creature token.\n"
    "SVar:TrigToken:DB$ Token | TokenScript$ b_2_2_zombie_employee\n"
    "S:Mode$ RollDiceIncrement | ModsLimit$ 1 | Cost$ PayLife<1> | ValidPlayer$ You | Description$ After you roll a "
    "die, you may pay 1 life. If you do, increase or decrease the result by 1. Do this only once each turn.\n"
    "DeckHas:Ability$Token\nAI:RemoveDeck:All\n";

// The older Forge form of the same two cards: a keyword line plus the cost and limit SVars.
const char *const kXenoKw =
    "Name:Test XenoK\nManaCost:1 B\nTypes:Creature Alien Squirrel\nPT:0/0\nK:etbCounter:P1P1:2\n"
    "K:After you roll a die, you may remove a +1/+1 counter from this creature. If you do, increase or decrease the "
    "result by 1.\n"
    "SVar:RollModifyCost:SubCounter<1/P1P1>\nSVar:RollModificationsLimit:None\nSVar:ModsThisTurn:Number$0\n"
    "AI:RemoveDeck:All\n";
const char *const kNightKw =
    "Name:Test NightK\nManaCost:3 B\nTypes:Enchantment\n"
    "T:Mode$ RolledDie | TriggerZones$ Battlefield | Execute$ TrigToken | ValidPlayer$ You | ValidResult$ EQ6 | "
    "TriggerDescription$ Whenever you roll a 6, create a 2/2 black Zombie Employee creature token.\n"
    "SVar:TrigToken:DB$ Token | TokenScript$ b_2_2_zombie_employee\n"
    "K:After you roll a die, you may pay 1 life. If you do, increase or decrease the result by 1. Do this only once "
    "each turn.\n"
    "SVar:RollModifyCost:PayLife<1>\nSVar:RollModificationsLimit:1\nSVar:ModsThisTurn:Number$0\n"
    "DeckHas:Ability$Token\nAI:RemoveDeck:All\n";

const char *kScripts[][2] = {
    {"xenok", kXenoKw},
    {"nightk", kNightKw},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"xeno", kXeno},
    {"night", kNight},
    {"lock", "Name:Test Lock\nManaCost:8\nTypes:Artifact\nS:Mode$ CantLoseLife | ValidPlayer$ You\n"},
    {"plain", "Name:Test Plain Roll\nManaCost:R\nTypes:Sorcery\n"
              "A:SP$ RollDice | Sides$ 6 | ResultSVar$ R | SubAbility$ DBGain\n"
              "SVar:DBGain:DB$ GainLife | LifeAmount$ R\n"},
    {"two", "Name:Test Two\nManaCost:R\nTypes:Sorcery\n"
            "A:SP$ RollDice | Amount$ 2 | Sides$ 6 | ResultSVar$ R | SubAbility$ DBGain\n"
            "SVar:DBGain:DB$ GainLife | LifeAmount$ R\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Xeno", "Test Night", "Test Night", "Test XenoK", "Test NightK", "Test Plain Roll",
                             "Test Plain Roll", "Test Plain Roll", "Test Plain Roll", "Test Two", "Test Lock"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

QStringList staticReasons(const char *script)
{
    const rules::FaceSupport s = rules::checkSupport(rules::CardScript::parse(QString::fromLatin1(script)).faces[0]);
    QStringList out = s.vetoReasons;
    for (const auto &a : s.abilities) {
        out += a.reasons;
    }
    return out;
}

class DieRollAdjustTest : public ::testing::Test
{
protected:
    SeqRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        server.library.addTokenScript("b_2_2_zombie_employee", "Name:Zombie Employee Token\nManaCost:no cost\n"
                                                               "Colors:black\nTypes:Creature Zombie Employee\n"
                                                               "PT:2/2\nOracle:\n");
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

    /// A Test Xeno on the battlefield with two +1/+1 counters.
    Server_Card *xeno()
    {
        Server_Card *card = put(players[0], "Test Xeno");
        if (card) {
            card->setCounter(card->counterIdForType(QStringLiteral("P1P1")), 2);
        }
        return card;
    }

    /// A Test XenoK (the K: form) on the battlefield with two +1/+1 counters.
    Server_Card *xenoKw()
    {
        Server_Card *card = put(players[0], "Test XenoK");
        if (card) {
            card->setCounter(card->counterIdForType(QStringLiteral("P1P1")), 2);
        }
        return card;
    }

    static int counters(Server_Card *card)
    {
        return card->getCounter(card->counterIdForType(QStringLiteral("P1P1")));
    }

    void answerPrompt(int option, GameEventStorage &ges)
    {
        const PendingResolve *pending = game->getPendingResolve();
        ASSERT_NE(pending, nullptr);
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_PromptResponse::ext);
        cmd->set_prompt_id(pending->promptId);
        cmd->add_option(option);
        ResponseContainer rc(0);
        ASSERT_EQ(players[0]->processGameCommand(command, rc, ges), Response::RespOk);
        ges.sendToGame(game);
    }

    Response::ResponseCode cast(const char *name, const QList<int> &rolls, GameEventStorage &ges)
    {
        testRng.queue = rolls;
        Command_ResolveCard cmd;
        cmd.set_card_id(put(players[0], name, ZoneNames::STACK)->getId());
        ResponseContainer rc(0);
        const Response::ResponseCode code = players[0]->cmdResolveCard(cmd, rc, ges);
        ges.sendToGame(game);
        return code;
    }

    void undo()
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdUndoResolve(cmd, rc, ges), Response::RespOk);
        game->recomputeStatics(ges);
    }
};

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

} // namespace

TEST(DieRollAdjustSupport, TheTwoCardsAreReadAndOtherCostsAreNot)
{
    EXPECT_EQ(staticReasons(kXeno), QStringList{});
    EXPECT_EQ(staticReasons(kNight), QStringList{});
    EXPECT_FALSE(staticReasons("Name:X\nManaCost:1\nTypes:Enchantment\n"
                               "S:Mode$ RollDiceIncrement | Cost$ Discard<1/Card> | ValidPlayer$ You\n")
                     .isEmpty());
    EXPECT_FALSE(staticReasons("Name:X\nManaCost:1\nTypes:Enchantment\n"
                               "S:Mode$ RollDiceIncrement | Cost$ PayLife<1> | ValidPlayer$ Opponent\n")
                     .isEmpty());
}

TEST_F(DieRollAdjustTest, RemovingACounterRaisesTheResultAndUndoPutsItBack)
{
    startGame();
    Server_Card *card = xeno();
    GameEventStorage ges;
    ASSERT_EQ(cast("Test Plain Roll", {3}, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    answerPrompt(1, ges);                          // 3 + 1
    ASSERT_NE(game->getPendingResolve(), nullptr); // a second counter may adjust again
    answerPrompt(0, ges);
    EXPECT_EQ(rollsIn(ges), QStringList{"6:4"});
    EXPECT_EQ(players[0]->getLifeTotal(), 44);
    EXPECT_EQ(counters(card), 1);
    undo();
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
    EXPECT_EQ(counters(card), 2);
}

TEST_F(DieRollAdjustTest, TheResultMayBeLowered)
{
    startGame();
    Server_Card *card = xeno();
    GameEventStorage ges;
    ASSERT_EQ(cast("Test Plain Roll", {3}, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    answerPrompt(2, ges); // 3 - 1
    answerPrompt(0, ges);
    EXPECT_EQ(players[0]->getLifeTotal(), 42);
    EXPECT_EQ(counters(card), 1);
}

TEST_F(DieRollAdjustTest, DecliningChangesNothing)
{
    startGame();
    Server_Card *card = xeno();
    GameEventStorage ges;
    ASSERT_EQ(cast("Test Plain Roll", {3}, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    answerPrompt(0, ges);
    EXPECT_EQ(players[0]->getLifeTotal(), 43);
    EXPECT_EQ(counters(card), 2);
}

TEST_F(DieRollAdjustTest, WithoutACounterThereIsNoWindow)
{
    startGame();
    Server_Card *card = xeno();
    card->setCounter(card->counterIdForType(QStringLiteral("P1P1")), 0);
    GameEventStorage ges;
    ASSERT_EQ(cast("Test Plain Roll", {3}, ges), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(players[0]->getLifeTotal(), 43);
}

TEST_F(DieRollAdjustTest, PayingLifeAdjustsOncePerTurn)
{
    startGame();
    put(players[0], "Test Night");
    GameEventStorage first;
    ASSERT_EQ(cast("Test Plain Roll", {3}, first), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    answerPrompt(1, first);
    EXPECT_EQ(players[0]->getLifeTotal(), 40 - 1 + 4);
    // The second roll the same turn is not offered an adjustment.
    GameEventStorage second;
    ASSERT_EQ(cast("Test Plain Roll", {3}, second), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(players[0]->getLifeTotal(), 40 - 1 + 4 + 3);
    undo(); // the second roll
    // Undoing the first brings back the life and the turn's use.
    undo();
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
    GameEventStorage again;
    ASSERT_EQ(cast("Test Plain Roll", {3}, again), Response::RespOk);
    EXPECT_NE(game->getPendingResolve(), nullptr);
}

TEST_F(DieRollAdjustTest, ARollOfSeveralDiceStaysRefused)
{
    startGame();
    Server_Card *card = xeno();
    GameEventStorage ges;
    cast("Test Two", {3, 4}, ges);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(players[0]->getLifeTotal(), 40); // nothing resolved
    EXPECT_EQ(counters(card), 2);
}

TEST_F(DieRollAdjustTest, AMaximumResultMayGoAboveTheSides)
{
    startGame();
    xeno();
    GameEventStorage ges;
    ASSERT_EQ(cast("Test Plain Roll", {6}, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    answerPrompt(1, ges); // 6 + 1 = 7 (CR 706.2)
    answerPrompt(0, ges);
    EXPECT_EQ(players[0]->getLifeTotal(), 47);
}

TEST_F(DieRollAdjustTest, AMinimumResultMayGoBelowOne)
{
    startGame();
    xeno();
    GameEventStorage ges;
    ASSERT_EQ(cast("Test Plain Roll", {1}, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    answerPrompt(2, ges); // 1 - 1 = 0
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
}

TEST_F(DieRollAdjustTest, AResultOfZeroCannotBeLoweredFurtherAndNeverWraps)
{
    startGame();
    Server_Card *card = xeno();
    card->setCounter(card->counterIdForType(QStringLiteral("P1P1")), 3);
    GameEventStorage ges;
    ASSERT_EQ(cast("Test Plain Roll", {1}, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    answerPrompt(2, ges); // 1 - 1 = 0
    const PendingResolve *pending = game->getPendingResolve();
    ASSERT_NE(pending, nullptr);
    GameCommand command;
    auto *cmd = command.MutableExtension(Command_PromptResponse::ext);
    cmd->set_prompt_id(pending->promptId);
    cmd->add_option(2); // "down" is not offered at 0
    ResponseContainer rc(0);
    GameEventStorage bad;
    EXPECT_NE(players[0]->processGameCommand(command, rc, bad), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    answerPrompt(0, ges);
    for (const QString &roll : rollsIn(ges)) {
        EXPECT_FALSE(roll.endsWith(QStringLiteral("4294967295"))) << roll.toStdString();
    }
    EXPECT_EQ(counters(card), 2);
}

TEST_F(DieRollAdjustTest, AdjustingAFiveToASixFiresTheRolledSixTrigger)
{
    startGame();
    put(players[0], "Test Night");
    const auto offered = [&]() {
        QList<Server_Card *> result;
        for (Server_Card *card : zone(players[0], ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                result.append(card);
            }
        }
        return result;
    };
    GameEventStorage ges;
    ASSERT_EQ(cast("Test Plain Roll", {5}, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    answerPrompt(1, ges); // 5 + 1 = 6
    EXPECT_EQ(players[0]->getLifeTotal(), 40 - 1 + 6);
    ASSERT_EQ(offered().size(), 1); // "Whenever you roll a 6" saw the adjusted result
    Command_ResolveCard cmd;
    cmd.set_card_id(offered().first()->getId());
    ResponseContainer rc(0);
    GameEventStorage trig;
    ASSERT_EQ(players[0]->cmdResolveCard(cmd, rc, trig), Response::RespOk);
    trig.sendToGame(game);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 2); // the Night Shift and a Zombie Employee
    undo();                                                              // the token
    undo();                                                              // the roll
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
}

TEST_F(DieRollAdjustTest, RemovingTheLastCounterFromAZeroZeroUndoRestoresIt)
{
    startGame();
    Server_Card *card = xeno();
    card->setCounter(card->counterIdForType(QStringLiteral("P1P1")), 1);
    GameEventStorage ges;
    ASSERT_EQ(cast("Test Plain Roll", {3}, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    answerPrompt(1, ges);
    EXPECT_EQ(players[0]->getLifeTotal(), 44);
    EXPECT_EQ(counters(card), 0); // the 0/0 is then left to the state-based pass, as for any counter removal
    undo();
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
    EXPECT_EQ(counters(card), 1);
}

TEST_F(DieRollAdjustTest, SeveralCountersMayAdjustTheSameRollAndUndoRestoresThem)
{
    startGame();
    Server_Card *card = xeno();
    card->setCounter(card->counterIdForType(QStringLiteral("P1P1")), 3); // a 0/0 would die at none
    GameEventStorage ges;
    ASSERT_EQ(cast("Test Plain Roll", {3}, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    answerPrompt(1, ges); // 4
    ASSERT_NE(game->getPendingResolve(), nullptr);
    answerPrompt(1, ges); // 5
    ASSERT_NE(game->getPendingResolve(), nullptr);
    answerPrompt(0, ges);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(players[0]->getLifeTotal(), 45);
    EXPECT_EQ(counters(card), 1);
    undo();
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
    EXPECT_EQ(counters(card), 3);
}

TEST_F(DieRollAdjustTest, TwoLifePaymentsAtOneLifeOfferOnlyTheFirst)
{
    startGame();
    put(players[0], "Test Night");
    put(players[0], "Test Night");
    GameEventStorage setup;
    mutators::changeLife(players[0], setup, -39, nullptr);
    ASSERT_EQ(players[0]->getLifeTotal(), 1);
    GameEventStorage ges;
    ASSERT_EQ(cast("Test Plain Roll", {3}, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    answerPrompt(1, ges); // one life paid; the second adjuster can't pay the same life again
    EXPECT_EQ(game->getPendingResolve(), nullptr);
}

TEST_F(DieRollAdjustTest, ALifeLossLockMeansNoLifeCanBePaid)
{
    startGame();
    put(players[0], "Test Night");
    put(players[0], "Test Lock");
    GameEventStorage setup;
    game->recomputeStatics(setup);
    GameEventStorage ges;
    ASSERT_EQ(cast("Test Plain Roll", {3}, ges), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(players[0]->getLifeTotal(), 43);
}

// The same two cards as an older Forge writes them: `K:After you roll a die, ...` with RollModifyCost,
// RollModificationsLimit and ModsThisTurn SVars.

TEST(DieRollAdjustKeywordSupport, TheKeywordFormIsReadAndMalformedSVarsAreNot)
{
    EXPECT_EQ(staticReasons(kXenoKw), QStringList{});
    EXPECT_EQ(staticReasons(kNightKw), QStringList{});
    const QString xeno = QString::fromLatin1(kXenoKw);
    const auto without = [&](const QString &svarLine) {
        QString text = xeno;
        text.remove(svarLine + QLatin1Char('\n'));
        return staticReasons(text.toLatin1().constData());
    };
    EXPECT_FALSE(without(QStringLiteral("SVar:RollModifyCost:SubCounter<1/P1P1>")).isEmpty());
    EXPECT_FALSE(without(QStringLiteral("SVar:RollModificationsLimit:None")).isEmpty());
    EXPECT_FALSE(without(QStringLiteral("SVar:ModsThisTurn:Number$0")).isEmpty());
    QString badCost = xeno;
    badCost.replace(QStringLiteral("SubCounter<1/P1P1>"), QStringLiteral("Discard<1/Card>"));
    EXPECT_FALSE(staticReasons(badCost.toLatin1().constData()).isEmpty());
    QString badLimit = QString::fromLatin1(kNightKw);
    badLimit.replace(QStringLiteral("RollModificationsLimit:1"), QStringLiteral("RollModificationsLimit:2"));
    EXPECT_FALSE(staticReasons(badLimit.toLatin1().constData()).isEmpty());
}

TEST_F(DieRollAdjustTest, KeywordFormRemovingACounterRaisesTheResultAndUndoPutsItBack)
{
    startGame();
    Server_Card *card = xenoKw();
    GameEventStorage ges;
    ASSERT_EQ(cast("Test Plain Roll", {3}, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    answerPrompt(1, ges); // 3 + 1
    ASSERT_NE(game->getPendingResolve(), nullptr);
    answerPrompt(0, ges);
    EXPECT_EQ(rollsIn(ges), QStringList{"6:4"});
    EXPECT_EQ(players[0]->getLifeTotal(), 44);
    EXPECT_EQ(counters(card), 1);
    undo();
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
    EXPECT_EQ(counters(card), 2);
}

TEST_F(DieRollAdjustTest, KeywordFormTheResultMayBeLowered)
{
    startGame();
    Server_Card *card = xenoKw();
    GameEventStorage ges;
    ASSERT_EQ(cast("Test Plain Roll", {3}, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    answerPrompt(2, ges); // 3 - 1
    answerPrompt(0, ges);
    EXPECT_EQ(players[0]->getLifeTotal(), 42);
    EXPECT_EQ(counters(card), 1);
}

TEST_F(DieRollAdjustTest, KeywordFormPayingLifeAdjustsOncePerTurnAndUndoIsSymmetric)
{
    startGame();
    put(players[0], "Test NightK");
    GameEventStorage first;
    ASSERT_EQ(cast("Test Plain Roll", {3}, first), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    answerPrompt(1, first);
    EXPECT_EQ(players[0]->getLifeTotal(), 40 - 1 + 4); // life paid, result 4
    GameEventStorage second;
    ASSERT_EQ(cast("Test Plain Roll", {3}, second), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr); // once each turn
    EXPECT_EQ(players[0]->getLifeTotal(), 40 - 1 + 4 + 3);
    undo();
    undo();
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
    GameEventStorage again;
    ASSERT_EQ(cast("Test Plain Roll", {3}, again), Response::RespOk);
    EXPECT_NE(game->getPendingResolve(), nullptr); // the turn's use came back
}
