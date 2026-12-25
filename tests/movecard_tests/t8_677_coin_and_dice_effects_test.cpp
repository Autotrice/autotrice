/** @file t8_677_coin_and_dice_effects_test.cpp
 *  @brief t8-677: a RollDice replacement that lets the roller exchange a six-sided die's result with a creature's
 *  base power or toughness (Vedalken Squirrel-Whacker's lines). Prompt, effect and undo.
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
#include <libcockatrice/rules/script_support.h>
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
    {"swapper", "Name:Test Swapper\nManaCost:1 U\nTypes:Creature Vedalken\nPT:2/4\n"
                  "R:Event$ RollDice | ActiveZones$ Battlefield | ValidPlayer$ You | ValidSides$ 6 | ReplaceWith$ SwapRoll | "
                  "Description$ You may exchange one result with base power or base toughness.\n"
                  "SVar:SwapRoll:DB$ ReplaceEffect | VarName$ DicePTExchanges | VarType$ CardSet | VarValue$ Self\n"},
    // Vedalken Squirrel-Whacker's script lines: its size comes from two rolls as it enters.
    {"whacker", "Name:Test Whacker\nManaCost:2 U\nTypes:Creature Vedalken\nPT:*/*\n"
                "K:ETBReplacement:Other:TrigRoll\n"
                "SVar:TrigRoll:DB$ RollDice | ResultSVar$ diePwr | SubAbility$ RollTough\n"
                "SVar:RollTough:DB$ RollDice | ResultSVar$ dieTgn | SubAbility$ DBAnimate\n"
                "SVar:DBAnimate:DB$ Animate | Defined$ Self | Power$ diePwr | Toughness$ dieTgn | Duration$ Permanent\n"
                  "R:Event$ RollDice | ActiveZones$ Battlefield | ValidPlayer$ You | ValidSides$ 6 | ReplaceWith$ SwapRoll | "
                  "Description$ You may exchange one result with base power or base toughness.\n"
                  "SVar:SwapRoll:DB$ ReplaceEffect | VarName$ DicePTExchanges | VarType$ CardSet | VarValue$ Self\n"},
    {"plain", "Name:Test Plain Roll\nManaCost:R\nTypes:Sorcery\n"
              "A:SP$ RollDice | Sides$ 6 | ResultSVar$ R | SubAbility$ DBGain\n"
              "SVar:DBGain:DB$ GainLife | LifeAmount$ R\n"},
    {"eight", "Name:Test Eight\nManaCost:R\nTypes:Sorcery\n"
              "A:SP$ RollDice | Sides$ 8 | ResultSVar$ R | SubAbility$ DBGain\n"
              "SVar:DBGain:DB$ GainLife | LifeAmount$ R\n"},
    {"two", "Name:Test Two\nManaCost:R\nTypes:Sorcery\n"
            "A:SP$ RollDice | Amount$ 2 | Sides$ 6 | ResultSVar$ R | SubAbility$ DBGain\n"
            "SVar:DBGain:DB$ GainLife | LifeAmount$ R\n"},
    {"mod", "Name:Test Mod\nManaCost:R\nTypes:Sorcery\n"
            "A:SP$ RollDice | Sides$ 6 | Modifier$ 1 | ResultSVar$ R | SubAbility$ DBGain\n"
            "SVar:DBGain:DB$ GainLife | LifeAmount$ R\n"},
    {"humble", "Name:Test Humble\nManaCost:W\nTypes:Enchantment\n"
               "S:Mode$ Continuous | Affected$ Creature | SetPower$ 1 | SetToughness$ 1 | Description$ All 1/1.\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Swapper", "Test Swapper", "Test Whacker", "Test Plain Roll", "Test Eight",
                             "Test Two", "Test Mod", "Test Humble"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class DicePtExchangeTest : public ::testing::Test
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
        const Response::ResponseCode code = player->cmdUndoResolve(cmd, rc, ges);
        player->getGame()->recomputeStatics(ges);
        return code;
    }

    /// Resolves the roll sorcery @p name for @p player with the dice @p rolls.
    void cast(int player, const char *name, const QList<int> &rolls, GameEventStorage &ges)
    {
        testRng.queue = rolls;
        ASSERT_EQ(resolve(players[player], put(players[player], name, ZoneNames::STACK), ges), Response::RespOk);
        ges.sendToGame(game);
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

TEST_F(DicePtExchangeTest, ExchangeWithBasePowerAndUndo)
{
    startGame();
    Server_Card *swapper = put(players[0], "Test Swapper");
    GameEventStorage ges;
    cast(0, "Test Plain Roll", {5}, ges);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    answerPrompt(players[0], 1); // the 5 for base power 2
    EXPECT_EQ(players[0]->getLifeTotal(), 40 + 2);
    EXPECT_EQ(swapper->getPT(), QStringLiteral("5/4"));
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
    EXPECT_EQ(swapper->getPT(), QStringLiteral("2/4"));
}

TEST_F(DicePtExchangeTest, ExchangeWithBaseToughness)
{
    startGame();
    Server_Card *swapper = put(players[0], "Test Swapper");
    GameEventStorage ges;
    cast(0, "Test Plain Roll", {6}, ges);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    answerPrompt(players[0], 2);
    EXPECT_EQ(players[0]->getLifeTotal(), 40 + 4);
    EXPECT_EQ(swapper->getPT(), QStringLiteral("2/6"));
}

TEST_F(DicePtExchangeTest, DecliningKeepsTheRoll)
{
    startGame();
    Server_Card *swapper = put(players[0], "Test Swapper");
    GameEventStorage ges;
    cast(0, "Test Plain Roll", {5}, ges);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    answerPrompt(players[0], 0);
    EXPECT_EQ(players[0]->getLifeTotal(), 45);
    EXPECT_EQ(swapper->getPT(), QStringLiteral("2/4"));
}

TEST_F(DicePtExchangeTest, TheChosenDieOfTwoIsExchanged)
{
    startGame();
    Server_Card *swapper = put(players[0], "Test Swapper");
    GameEventStorage ges;
    cast(0, "Test Two", {1, 6}, ges);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    answerPrompt(players[0], 3); // the second die (6) for base power 2
    EXPECT_EQ(players[0]->getLifeTotal(), 40 + 1 + 2);
    EXPECT_EQ(swapper->getPT(), QStringLiteral("6/4"));
}

TEST_F(DicePtExchangeTest, EachExchangerMayExchangeOneResult)
{
    startGame();
    Server_Card *first = put(players[0], "Test Swapper");
    Server_Card *second = put(players[0], "Test Swapper");
    GameEventStorage ges;
    cast(0, "Test Plain Roll", {5}, ges);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    answerPrompt(players[0], 1); // first: 5 for its power 2
    ASSERT_NE(game->getPendingResolve(), nullptr);
    answerPrompt(players[0], 2); // second: the 2 now showing for its toughness 4
    EXPECT_EQ(players[0]->getLifeTotal(), 40 + 4);
    EXPECT_EQ(first->getPT(), QStringLiteral("5/4"));
    EXPECT_EQ(second->getPT(), QStringLiteral("2/2"));
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(first->getPT(), QStringLiteral("2/4"));
    EXPECT_EQ(second->getPT(), QStringLiteral("2/4"));
}

TEST_F(DicePtExchangeTest, OtherDiceAndOtherPlayersAreUnaffected)
{
    startGame();
    put(players[0], "Test Swapper");
    GameEventStorage eight;
    cast(0, "Test Eight", {7}, eight);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(players[0]->getLifeTotal(), 47);
    GameEventStorage other;
    cast(1, "Test Plain Roll", {3}, other);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(players[1]->getLifeTotal(), 43);
}

TEST_F(DicePtExchangeTest, AModifiedRollStaysManual)
{
    startGame();
    put(players[0], "Test Swapper");
    GameEventStorage ges;
    testRng.queue = {3};
    EXPECT_NE(resolve(players[0], put(players[0], "Test Mod", ZoneNames::STACK), ges), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
}

TEST_F(DicePtExchangeTest, AStaticThatSetsBasePtKeepsTheRollManual)
{
    startGame();
    put(players[1], "Test Humble");
    put(players[0], "Test Swapper");
    GameEventStorage ges;
    testRng.queue = {5};
    EXPECT_NE(resolve(players[0], put(players[0], "Test Plain Roll", ZoneNames::STACK), ges), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
}

// The real card's size comes from rolls made as it enters, which nothing runs yet: the face must stay uncovered.
TEST_F(DicePtExchangeTest, AFaceThatRollsAsItEntersStaysUncovered)
{
    const auto reasons = [](const char *name) {
        for (const auto &script : kScripts) {
            if (qstrcmp(script[0], name) == 0) {
                return rules::checkSupport(rules::CardScript::parse(script[1]).faces[0]).vetoReasons;
            }
        }
        return QStringList{QStringLiteral("no script")};
    };
    EXPECT_EQ(reasons("swapper"), QStringList{});
    EXPECT_EQ(reasons("whacker"), QStringList{QStringLiteral("keyword:ETBReplacement.roll")});
}

} // namespace
