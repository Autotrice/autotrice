/** @file t8_677_etb_roll_chain_test.cpp
 *  @brief t8-677 p1: "as it enters, roll two dice, its base power and toughness become the results" (Vedalken
 *  Squirrel-Whacker's ETBReplacement chain).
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
    {"swapper",
     "Name:Test Swapper\nManaCost:1 U\nTypes:Creature Vedalken\nPT:2/4\n"
     "R:Event$ RollDice | ActiveZones$ Battlefield | ValidPlayer$ You | ValidSides$ 6 | ReplaceWith$ SwapRoll | "
     "Description$ You may exchange one result with base power or base toughness.\n"
     "SVar:SwapRoll:DB$ ReplaceEffect | VarName$ DicePTExchanges | VarType$ CardSet | VarValue$ Self\n"},
    // Vedalken Squirrel-Whacker's script lines: its size comes from two rolls as it enters.
    {"whacker",
     "Name:Test Whacker\nManaCost:2 U\nTypes:Creature Vedalken\nPT:*/*\n"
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

    /// Moves @p name from the library to the battlefield with a command, as a player does, so the enters run.
    Server_Card *play(Server_Player *player, const QString &name)
    {
        Server_Card *card = put(player, name, ZoneNames::HAND);
        if (!card) {
            return nullptr;
        }
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(ZoneNames::HAND);
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_x(0);
        cmd->set_y(0);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
        ges.sendToGame(game);
        return card;
    }

    /// Resolves the roll sorcery @p name for @p player with the dice @p rolls.
    void cast(int player, const char *name, const QList<int> &rolls, GameEventStorage &ges)
    {
        testRng.queue = rolls;
        ASSERT_EQ(resolve(players[player], put(players[player], name, ZoneNames::STACK), ges), Response::RespOk);
        ges.sendToGame(game);
    }
};

static QStringList reasonsOf(const char *name)
{
    for (const auto &script : kScripts) {
        if (qstrcmp(script[0], name) == 0) {
            return rules::checkSupport(rules::CardScript::parse(script[1]).faces[0]).vetoReasons;
        }
    }
    return {QStringLiteral("no script")};
}

TEST_F(DicePtExchangeTest, TheEtbRollFaceIsCovered)
{
    EXPECT_EQ(reasonsOf("whacker"), QStringList{});
}

TEST_F(DicePtExchangeTest, EntersWithBasePtFromTwoRolls)
{
    startGame();
    testRng.queue = {4, 2};
    Server_Card *whacker = play(players[0], "Test Whacker");
    ASSERT_NE(whacker, nullptr);
    EXPECT_EQ(whacker->getPT(), QStringLiteral("4/2"));
}

TEST_F(DicePtExchangeTest, EachPlayerRollsForTheirOwn)
{
    startGame();
    testRng.queue = {6, 1};
    Server_Card *whacker = play(players[1], "Test Whacker");
    ASSERT_NE(whacker, nullptr);
    EXPECT_EQ(whacker->getPT(), QStringLiteral("6/1"));
}

TEST_F(DicePtExchangeTest, AnotherDiceChangerLeavesTheRollsByHand)
{
    startGame();
    put(players[0], "Test Swapper");
    testRng.queue = {4, 2};
    Server_Card *whacker = play(players[0], "Test Whacker");
    ASSERT_NE(whacker, nullptr);
    EXPECT_EQ(testRng.queue.size(), 2); // nothing was rolled
    EXPECT_NE(whacker->getPT(), QStringLiteral("4/2"));
}

TEST_F(DicePtExchangeTest, AnOpponentsDiceChangerDoesNotBlockTheRolls)
{
    startGame();
    put(players[1], "Test Swapper");
    testRng.queue = {4, 2};
    Server_Card *whacker = play(players[0], "Test Whacker");
    ASSERT_NE(whacker, nullptr);
    EXPECT_EQ(whacker->getPT(), QStringLiteral("4/2"));
}

TEST_F(DicePtExchangeTest, AFaceWithAnOddRollChainStaysUncovered)
{
    const rules::CardScript script = rules::CardScript::parse(
        "Name:Odd\nManaCost:2 U\nTypes:Creature Vedalken\nPT:*/*\n"
        "K:ETBReplacement:Other:TrigRoll\n"
        "SVar:TrigRoll:DB$ RollDice | Sides$ 8 | ResultSVar$ diePwr | SubAbility$ RollTough\n"
        "SVar:RollTough:DB$ RollDice | ResultSVar$ dieTgn | SubAbility$ DBAnimate\n"
        "SVar:DBAnimate:DB$ Animate | Defined$ Self | Power$ diePwr | Toughness$ dieTgn | Duration$ Permanent\n"
        "R:Event$ RollDice | ActiveZones$ Battlefield | ValidPlayer$ You | ValidSides$ 6 | ReplaceWith$ SwapRoll\n"
        "SVar:SwapRoll:DB$ ReplaceEffect | VarName$ DicePTExchanges | VarType$ CardSet | VarValue$ Self\n");
    EXPECT_FALSE(rules::checkSupport(script.faces[0]).vetoReasons.isEmpty());
}

} // namespace
