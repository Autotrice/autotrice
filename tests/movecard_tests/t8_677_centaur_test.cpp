/** @file t8_677_centaur_test.cpp
 *  @brief t8-677 p3: stored dice (`RollDice | StoreResults$`), the reroll prompt (`RerollResults$`) and
 *  `Count$MaxSameStoredRolls` (Centaur of Attention).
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
    {"centaur",
     "Name:Test Centaur\nManaCost:3 G G\nTypes:Creature Centaur Performer\nPT:3/3\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigRollDice | "
     "TriggerDescription$ When CARDNAME enters, roll five six-sided dice and store those results on it.\n"
     "SVar:TrigRollDice:DB$ RollDice | Amount$ 5 | StoreResults$ True\n"
     "T:Mode$ Phase | Phase$ BeginCombat | ValidPlayer$ You | Execute$ TrigReroll | TriggerZones$ Battlefield | "
     "TriggerDescription$ At the beginning of combat on your turn, you may reroll any number of CARDNAME's stored "
     "results.\n"
     "SVar:TrigReroll:DB$ RollDice | RerollResults$ True\n"
     "S:Mode$ Continuous | AffectedDefined$ Self | AddPower$ X | AddToughness$ X | Description$ +X/+X.\n"
     "SVar:X:Count$MaxSameStoredRolls\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 3; ++i) {
        deck.addCard("Test Centaur", "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class CentaurTest : public ::testing::Test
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

    void answerPrompt(Server_Player *player, const QList<int> &options)
    {
        const PendingResolve *pending = game->getPendingResolve();
        ASSERT_NE(pending, nullptr);
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_PromptResponse::ext);
        cmd->set_prompt_id(pending->promptId);
        for (const int option : options) {
            cmd->add_option(option);
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
        ges.sendToGame(game);
    }

    /// The trigger offers on @p player's stack.
    static QList<Server_Card *> offers(Server_Player *player)
    {
        QList<Server_Card *> result;
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                result.append(card);
            }
        }
        return result;
    }

    /// Plays the centaur with @p rolls for its enters trigger and resolves that trigger.
    Server_Card *enter(const QList<int> &rolls)
    {
        Server_Card *centaur = play(players[0], "Test Centaur");
        EXPECT_NE(centaur, nullptr);
        const QList<Server_Card *> mine = offers(players[0]);
        EXPECT_EQ(mine.size(), 1);
        if (mine.size() == 1) {
            testRng.queue = rolls;
            GameEventStorage ges;
            EXPECT_EQ(resolve(players[0], mine[0], ges), Response::RespOk);
            ges.sendToGame(game);
            game->recomputeStatics(ges);
        }
        return centaur;
    }

    /// Moves to beginning of combat and starts the reroll trigger.
    void beginCombat(const QList<int> &rolls)
    {
        game->setActivePhase(4);
        const QList<Server_Card *> mine = offers(players[0]);
        ASSERT_EQ(mine.size(), 1);
        testRng.queue = rolls;
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[0], mine[0], ges), Response::RespOk);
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
};

} // namespace

static QStringList reasonsOf(const char *name)
{
    for (const auto &script : kScripts) {
        if (qstrcmp(script[0], name) == 0) {
            return rules::checkSupport(rules::CardScript::parse(script[1]).faces[0]).vetoReasons;
        }
    }
    return {QStringLiteral("no script")};
}

TEST_F(CentaurTest, TheCentaurFaceIsCovered)
{
    EXPECT_EQ(reasonsOf("centaur"), QStringList{});
}

TEST_F(CentaurTest, EntersStoresFiveDiceAndGrowsByTheMostCommonValue)
{
    startGame();
    Server_Card *centaur = enter({2, 5, 2, 2, 6});
    ASSERT_NE(centaur, nullptr);
    EXPECT_EQ(centaur->getStoredDice(), (QList<int>{2, 5, 2, 2, 6}));
    EXPECT_EQ(centaur->getPT(), QStringLiteral("6/6")) << "three 2s: +3/+3";
}

TEST_F(CentaurTest, RerollingNoneKeepsTheResults)
{
    startGame();
    Server_Card *centaur = enter({2, 5, 2, 2, 6});
    ASSERT_NE(centaur, nullptr);
    beginCombat({});
    answerPrompt(players[0], {});
    EXPECT_EQ(centaur->getStoredDice(), (QList<int>{2, 5, 2, 2, 6}));
    EXPECT_EQ(centaur->getPT(), QStringLiteral("6/6"));
}

TEST_F(CentaurTest, RerollingTwoReplacesOnlyThoseDice)
{
    startGame();
    Server_Card *centaur = enter({2, 5, 2, 2, 6});
    ASSERT_NE(centaur, nullptr);
    beginCombat({4, 4});
    answerPrompt(players[0], {1, 4});
    EXPECT_EQ(centaur->getStoredDice(), (QList<int>{2, 4, 2, 2, 4}));
    GameEventStorage ges;
    game->recomputeStatics(ges);
    EXPECT_EQ(centaur->getPT(), QStringLiteral("6/6")) << "three 2s still";
}

TEST_F(CentaurTest, RerollingAllTakesTheNewMostCommonValue)
{
    startGame();
    Server_Card *centaur = enter({2, 5, 2, 2, 6});
    ASSERT_NE(centaur, nullptr);
    beginCombat({6, 6, 6, 6, 1});
    answerPrompt(players[0], {0, 1, 2, 3, 4});
    EXPECT_EQ(centaur->getStoredDice(), (QList<int>{6, 6, 6, 6, 1}));
    GameEventStorage ges;
    game->recomputeStatics(ges);
    EXPECT_EQ(centaur->getPT(), QStringLiteral("7/7")) << "four 6s: +4/+4";
}

TEST_F(CentaurTest, UndoingTheRerollRestoresTheOldResults)
{
    startGame();
    Server_Card *centaur = enter({2, 5, 2, 2, 6});
    ASSERT_NE(centaur, nullptr);
    beginCombat({1});
    answerPrompt(players[0], {1});
    ASSERT_EQ(centaur->getStoredDice(), (QList<int>{2, 1, 2, 2, 6}));
    GameEventStorage ges;
    ASSERT_EQ(undoResolve(players[0], ges), Response::RespOk);
    EXPECT_EQ(centaur->getStoredDice(), (QList<int>{2, 5, 2, 2, 6}));
}

TEST_F(CentaurTest, LeavingTheBattlefieldForgetsTheResults)
{
    startGame();
    Server_Card *centaur = enter({2, 5, 2, 2, 6});
    ASSERT_NE(centaur, nullptr);
    GameEventStorage ges;
    CardToMove move;
    move.set_card_id(centaur->getId());
    ASSERT_EQ(
        players[0]->moveCard(ges, zone(players[0], ZoneNames::TABLE), {&move}, zone(players[0], ZoneNames::HAND), 0, 0),
        Response::RespOk);
    Server_Card *back = nullptr;
    for (Server_Card *card : zone(players[0], ZoneNames::HAND)->getCards()) {
        if (card->getName() == "Test Centaur") {
            back = card;
        }
    }
    ASSERT_NE(back, nullptr);
    EXPECT_TRUE(back->getStoredDice().isEmpty());
}

TEST_F(CentaurTest, RepositioningOnTheBattlefieldKeepsTheResults)
{
    startGame();
    Server_Card *centaur = enter({2, 5, 2, 2, 6});
    ASSERT_NE(centaur, nullptr);
    GameEventStorage ges;
    CardToMove move;
    move.set_card_id(centaur->getId());
    ASSERT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::TABLE), {&move}, zone(players[0], ZoneNames::TABLE),
                                   3, 1),
              Response::RespOk);
    EXPECT_EQ(centaur->getStoredDice(), (QList<int>{2, 5, 2, 2, 6}));
}
