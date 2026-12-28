/** @file t8_1052_transform_replacement_bodies_test.cpp
 *  @brief t8-1052: Event$ Transform replacement bodies (Effect emblem, ChoosePlayer) run as a permanent transforms.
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
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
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
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

class QuietRng : public RNG_Abstract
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

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"angel",
     "Name:Test Soldier\nManaCost:2 B\nTypes:Creature Human Soldier\nPT:3/3\n"
     "A:AB$ SetState | Cost$ 0 | Defined$ Self | Mode$ Transform\n"
     "AlternateMode:DoubleFaced\n"
     "\nALTERNATE\n\n"
     "Name:Test Angel\nManaCost:no cost\nTypes:Creature Angel\nPT:5/5\n"
     "R:Event$ Transform | ValidCard$ Card.Self | ReplaceWith$ DBEmblem | Description$ As it transforms, emblem.\n"
     "SVar:DBEmblem:DB$ Effect | Name$ Emblem - Test Drain | Triggers$ TrigDies | Duration$ Permanent\n"
     "SVar:TrigDies:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Creature | "
     "TriggerZones$ Command | Execute$ DBDrain | TriggerDescription$ Drain 1.\n"
     "SVar:DBDrain:DB$ LoseLife | Defined$ Player.Opponent | LifeAmount$ 1\n"},
    {"dragon", "Name:Test Zenos\nManaCost:2 R\nTypes:Creature Human\nPT:3/3\n"
               "A:AB$ SetState | Cost$ 0 | Defined$ Self | Mode$ Transform\n"
               "AlternateMode:DoubleFaced\n"
               "\nALTERNATE\n\n"
               "Name:Test Dragon\nManaCost:no cost\nTypes:Creature Dragon\nPT:6/6\n"
               "R:Event$ Transform | ValidCard$ Card.Self | ReplaceWith$ DBChoose\n"
               "SVar:DBChoose:DB$ ChoosePlayer | Defined$ You | Choices$ Player.Opponent\n"},
    // review-B3: `Choices$` names players other than the opponents (the controller included).
    {"wyrm", "Name:Test Hatchling\nManaCost:2 R\nTypes:Creature Human\nPT:3/3\n"
             "A:AB$ SetState | Cost$ 0 | Defined$ Self | Mode$ Transform\n"
             "AlternateMode:DoubleFaced\n"
             "\nALTERNATE\n\n"
             "Name:Test Wyrm\nManaCost:no cost\nTypes:Creature Dragon\nPT:6/6\n"
             "R:Event$ Transform | ValidCard$ Card.Self | ReplaceWith$ DBChoose\n"
             "SVar:DBChoose:DB$ ChoosePlayer | Defined$ You | Choices$ Player\n"},
    {"drake", "Name:Test Egg\nManaCost:2 R\nTypes:Creature Human\nPT:3/3\n"
              "A:AB$ SetState | Cost$ 0 | Defined$ Self | Mode$ Transform\n"
              "AlternateMode:DoubleFaced\n"
              "\nALTERNATE\n\n"
              "Name:Test Drake\nManaCost:no cost\nTypes:Creature Dragon\nPT:6/6\n"
              "R:Event$ Transform | ValidCard$ Card.Self | ReplaceWith$ DBChoose\n"
              "SVar:DBChoose:DB$ ChoosePlayer | Defined$ You | Choices$ You\n"},
    // review-B3 follow-up: ChoosePlayer keys a replacement body must honour or refuse, never ignore.
    {"test_ember", "Name:Test Ember\nManaCost:2 R\nTypes:Creature Human\nPT:3/3\n"
                   "A:AB$ SetState | Cost$ 0 | Defined$ Self | Mode$ Transform\n"
                   "AlternateMode:DoubleFaced\n"
                   "\nALTERNATE\n\n"
                   "Name:Test Blaze\nManaCost:no cost\nTypes:Creature Dragon\nPT:6/6\n"
                   "R:Event$ Transform | ValidCard$ Card.Self | ReplaceWith$ DBChoose\n"
                   "SVar:DBChoose:DB$ ChoosePlayer | Defined$ You | Choices$ Player.Opponent | Random$ True\n"},
    {"test_spark",
     "Name:Test Spark\nManaCost:2 R\nTypes:Creature Human\nPT:3/3\n"
     "A:AB$ SetState | Cost$ 0 | Defined$ Self | Mode$ Transform\n"
     "AlternateMode:DoubleFaced\n"
     "\nALTERNATE\n\n"
     "Name:Test Flare\nManaCost:no cost\nTypes:Creature Dragon\nPT:6/6\n"
     "R:Event$ Transform | ValidCard$ Card.Self | ReplaceWith$ DBChoose\n"
     "SVar:DBChoose:DB$ ChoosePlayer | Defined$ You | Choices$ Player.Opponent | ChooseSubAbility$ DBNoop\n"
     "SVar:DBNoop:DB$ Cleanup | ClearChosenPlayer$ True\n"},
    {"test_coal",
     "Name:Test Coal\nManaCost:2 R\nTypes:Creature Human\nPT:3/3\n"
     "A:AB$ SetState | Cost$ 0 | Defined$ Self | Mode$ Transform\n"
     "AlternateMode:DoubleFaced\n"
     "\nALTERNATE\n\n"
     "Name:Test Pyre\nManaCost:no cost\nTypes:Creature Dragon\nPT:6/6\n"
     "R:Event$ Transform | ValidCard$ Card.Self | ReplaceWith$ DBChoose\n"
     "SVar:DBChoose:DB$ ChoosePlayer | Defined$ You | Choices$ Player.Opponent | CantChooseSubAbility$ DBNoop\n"
     "SVar:DBNoop:DB$ Cleanup | ClearChosenPlayer$ True\n"},
    {"test_ash", "Name:Test Ash\nManaCost:2 R\nTypes:Creature Human\nPT:3/3\n"
                 "A:AB$ SetState | Cost$ 0 | Defined$ Self | Mode$ Transform\n"
                 "AlternateMode:DoubleFaced\n"
                 "\nALTERNATE\n\n"
                 "Name:Test Cinder\nManaCost:no cost\nTypes:Creature Dragon\nPT:6/6\n"
                 "R:Event$ Transform | ValidCard$ Card.Self | ReplaceWith$ DBChoose\n"
                 "SVar:DBChoose:DB$ ChoosePlayer | Defined$ You | Choices$ Player.Opponent | ConditionDefined$ "
                 "Remembered | ConditionPresent$ Card\n"},
    {"test_seed", "Name:Test Seed\nManaCost:2 R\nTypes:Creature Human\nPT:3/3\n"
                  "A:AB$ SetState | Cost$ 0 | Defined$ Self | Mode$ Transform\n"
                  "AlternateMode:DoubleFaced\n"
                  "\nALTERNATE\n\n"
                  "Name:Test Bloom\nManaCost:no cost\nTypes:Creature Dragon\nPT:6/6\n"
                  "R:Event$ Transform | ValidCard$ Card.Self | ReplaceWith$ DBChoose\n"
                  "SVar:DBChoose:DB$ ChoosePlayer | Defined$ You | Choices$ Player.Opponent | RememberChosen$ True | "
                  "SubAbility$ DBAgain\n"
                  "SVar:DBAgain:DB$ ChoosePlayer | Defined$ You | Choices$ Player.IsRemembered\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    deck.addCard("Test Soldier", "main");
    deck.addCard("Test Zenos", "main");
    deck.addCard("Test Hatchling", "main");
    deck.addCard("Test Egg", "main");
    deck.addCard("Test Ember", "main");
    deck.addCard("Test Spark", "main");
    deck.addCard("Test Coal", "main");
    deck.addCard("Test Ash", "main");
    deck.addCard("Test Seed", "main");
    return deck.writeToString_Native().toStdString();
}

class T81052TransformReplacementBodiesTest : public ::testing::Test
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

    /// review-B3 follow-up: the transform's ChoosePlayer body carries a key the body can't honour, so the body is
    /// refused: nobody is asked, nothing is chosen and the card does not turn to @p back.
    void expectBodyRefused(const char *front, const char *back)
    {
        startGame();
        Server_Card *card = put(players[0], front);
        ASSERT_NE(card, nullptr);
        GameEventStorage ges;
        Command_ActivateAbility act;
        act.set_card_id(card->getId());
        act.set_ability_index(0);
        ResponseContainer rc(0);
        ASSERT_EQ(players[0]->cmdActivateAbility(act, rc, ges), Response::RespOk);
        const QList<Server_Card *> stack = zone(players[0], ZoneNames::STACK)->getCards();
        ASSERT_FALSE(stack.isEmpty());
        GameEventStorage done;
        resolve(players[0], stack.last(), done);
        EXPECT_EQ(game->getPendingResolve(), nullptr) << "the body is refused before anyone is asked";
        EXPECT_NE(card->getActiveFace(), back);
        EXPECT_EQ(card->getChosenPlayerId(), -1);
    }
};

Server_Card *activateTransform(Server_Player *player, Server_Card *card, Server_Game *game, GameEventStorage &ges)
{
    Command_ActivateAbility act;
    act.set_card_id(card->getId());
    act.set_ability_index(0);
    ResponseContainer rc(0);
    EXPECT_EQ(player->cmdActivateAbility(act, rc, ges), Response::RespOk);
    const QList<Server_Card *> stack = player->getZones().value(ZoneNames::STACK)->getCards();
    EXPECT_FALSE(stack.isEmpty());
    (void)game;
    return stack.isEmpty() ? nullptr : stack.last();
}

TEST_F(T81052TransformReplacementBodiesTest, TheTransformMakesTheEmblemAndUndoTakesItBack)
{
    startGame(true);
    Server_Card *card = put(players[0], "Test Soldier");
    ASSERT_NE(card, nullptr);
    GameEventStorage ges;
    Server_Card *token = activateTransform(players[0], card, game, ges);
    ASSERT_NE(token, nullptr);
    EXPECT_EQ(zone(players[0], ZoneNames::COMMAND)->getCards().size(), 0);
    GameEventStorage done;
    ASSERT_EQ(resolve(players[0], token, done), Response::RespOk);
    EXPECT_EQ(card->getActiveFace(), "Test Angel");
    const QList<Server_Card *> command = zone(players[0], ZoneNames::COMMAND)->getCards();
    ASSERT_EQ(command.size(), 1);
    EXPECT_EQ(command[0]->getName(), "Emblem - Test Drain");

    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::COMMAND)->getCards().size(), 0);
    EXPECT_NE(card->getActiveFace(), "Test Angel");
}

TEST_F(T81052TransformReplacementBodiesTest, TheTransformChoosesAnOpponent)
{
    startGame();
    Server_Card *card = put(players[0], "Test Zenos");
    ASSERT_NE(card, nullptr);
    GameEventStorage ges;
    Server_Card *token = activateTransform(players[0], card, game, ges);
    ASSERT_NE(token, nullptr);
    GameEventStorage done;
    Response::ResponseCode code = resolve(players[0], token, done);
    if (game->getPendingResolve()) {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(game->getPendingResolve()->promptId);
        cmd.add_option(1);
        ResponseContainer rc(0);
        code = players[0]->cmdPromptResponse(cmd, rc, done);
    }
    ASSERT_EQ(code, Response::RespOk);
    EXPECT_EQ(card->getActiveFace(), "Test Dragon");
    EXPECT_EQ(card->getChosenPlayerId(), players[2]->getPlayerId());

    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(card->getChosenPlayerId(), -1);
    EXPECT_NE(card->getActiveFace(), "Test Dragon");
}

// review-B3: a body's ChoosePlayer offers the players `Choices$` names, read by the shared player reader. `Player`
// includes the controller, who can pick themself.
TEST_F(T81052TransformReplacementBodiesTest, TheTransformChoosesFromEveryPlayerTheChoicesName)
{
    startGame();
    Server_Card *card = put(players[0], "Test Hatchling");
    ASSERT_NE(card, nullptr);
    GameEventStorage ges;
    Server_Card *token = activateTransform(players[0], card, game, ges);
    ASSERT_NE(token, nullptr);
    GameEventStorage done;
    ASSERT_EQ(resolve(players[0], token, done), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    const auto &options = game->getPendingResolve()->spec.options;
    QList<int> offered;
    int self = -1;
    for (int i = 0; i < options.size(); ++i) {
        offered.append(options[i].playerId);
        if (options[i].playerId == players[0]->getPlayerId()) {
            self = i;
        }
    }
    EXPECT_EQ(offered.size(), 3);
    ASSERT_GE(self, 0) << "the controller is one of the players Choices$ Player names";
    Command_PromptResponse cmd;
    cmd.set_prompt_id(game->getPendingResolve()->promptId);
    cmd.add_option(self);
    ResponseContainer rc(0);
    ASSERT_EQ(players[0]->cmdPromptResponse(cmd, rc, done), Response::RespOk);
    EXPECT_EQ(card->getActiveFace(), "Test Wyrm");
    EXPECT_EQ(card->getChosenPlayerId(), players[0]->getPlayerId());

    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(card->getChosenPlayerId(), -1);
    EXPECT_NE(card->getActiveFace(), "Test Wyrm");
}

// review-B3: `Choices$ You` names only the controller: the one candidate is picked without a question.
TEST_F(T81052TransformReplacementBodiesTest, TheTransformChoosesTheControllerWhenChoicesIsYou)
{
    startGame();
    Server_Card *card = put(players[0], "Test Egg");
    ASSERT_NE(card, nullptr);
    GameEventStorage ges;
    Server_Card *token = activateTransform(players[0], card, game, ges);
    ASSERT_NE(token, nullptr);
    GameEventStorage done;
    ASSERT_EQ(resolve(players[0], token, done), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(card->getActiveFace(), "Test Drake");
    EXPECT_EQ(card->getChosenPlayerId(), players[0]->getPlayerId());
}

// review-B3 follow-up: a ChoosePlayer key the body can't honour (a random pick, a branch spliced after the pick, a
// condition on the pick) refuses the body: nobody is asked, nothing is chosen and the card stays as it was.
TEST_F(T81052TransformReplacementBodiesTest, TheTransformRefusesARandomPlayerPick)
{
    expectBodyRefused("Test Ember", "Test Blaze");
}

TEST_F(T81052TransformReplacementBodiesTest, TheTransformRefusesABranchAfterThePick)
{
    expectBodyRefused("Test Spark", "Test Flare");
}

TEST_F(T81052TransformReplacementBodiesTest, TheTransformRefusesABranchWhenNobodyCanBePicked)
{
    expectBodyRefused("Test Coal", "Test Pyre");
}

TEST_F(T81052TransformReplacementBodiesTest, TheTransformRefusesAConditionOnThePick)
{
    expectBodyRefused("Test Ash", "Test Cinder");
}

// review-B3 follow-up: `RememberChosen$ True` is honoured: the pick joins the body's remembered players, so a later
// `Choices$ Player.IsRemembered` link offers exactly that player (and picks them without asking again).
TEST_F(T81052TransformReplacementBodiesTest, TheTransformHonoursRememberChosen)
{
    startGame();
    Server_Card *card = put(players[0], "Test Seed");
    ASSERT_NE(card, nullptr);
    GameEventStorage ges;
    Server_Card *token = activateTransform(players[0], card, game, ges);
    ASSERT_NE(token, nullptr);
    GameEventStorage done;
    ASSERT_EQ(resolve(players[0], token, done), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    Command_PromptResponse cmd;
    cmd.set_prompt_id(game->getPendingResolve()->promptId);
    cmd.add_option(1);
    ResponseContainer rc(0);
    ASSERT_EQ(players[0]->cmdPromptResponse(cmd, rc, done), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "the remembered player is the only choice, so nobody is asked";
    EXPECT_EQ(card->getActiveFace(), "Test Bloom");
    EXPECT_EQ(card->getChosenPlayerId(), players[2]->getPlayerId());
}

} // namespace
