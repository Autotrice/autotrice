/** @file t5_repl_etb_prompts_test.cpp
 *  @brief T5B: `R:Event$ Moved | Destination$ Battlefield | ReplaceWith$ <SVar>` enter questions: a devour-like
 *         sacrifice that gives counters, a choice between self-Clone forms and an enters-as-a-copy gated by
 *         CheckSVar. Scripts are made-up cards in Forge syntax.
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
#include <libcockatrice/protocol/pb/command_game_say.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>
#include <memory>

// This test is standalone (not in grouped-tests.cmake), so it provides the rng the server library references.
RNG_Abstract *rng = nullptr;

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

/// A server with a card script library, as Servatrice has when game/forge_cardsfolder is set.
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
    // Devouring Hellion: sacrifice any number of other creatures / planeswalkers, twice that many +1/+1 counters.
    {"devourer",
     "Name:Test Repl Devourer\nManaCost:3 R\nTypes:Creature Hellion\nPT:2/2\n"
     "R:Event$ Moved | ValidCard$ Card.Self | Destination$ Battlefield | ReplaceWith$ DevourCreatsAndWalkers | "
     "ReplacementResult$ Updated\n"
     "SVar:DevourCreatsAndWalkers:DB$ Sacrifice | Defined$ You | Amount$ DevourSacX | SacValid$ "
     "Creature.Other,Planeswalker | RememberSacrificed$ True | Optional$ True | SubAbility$ DevourCounters\n"
     "SVar:DevourCounters:DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ Devour2X | ETB$ True | "
     "SubAbility$ DevourCleanup\n"
     "SVar:DevourCleanup:DB$ Cleanup | ClearRemembered$ True\n"
     "SVar:DevourSacX:Count$Valid Creature.YouCtrl+Other,Planeswalker.YouCtrl\n"
     "SVar:Devour2X:Count$RememberedSize/Times.2\n"},
    // Primal Clay: choose a form, each form a Clone of itself with P/T / keyword changes.
    {"mold",
     "Name:Test Repl Mold\nManaCost:4\nTypes:Artifact Creature Shapeshifter\nPT:0/0\n"
     "R:Event$ Moved | ValidCard$ Card.Self | Destination$ Battlefield | Layer$ Copy | ReplacementResult$ Updated | "
     "ReplaceWith$ MoldChoice\n"
     "SVar:MoldChoice:DB$ GenericChoice | Defined$ You | Choices$ GroundMold,AirMold\n"
     "SVar:GroundMold:DB$ Clone | Defined$ Self | SetPower$ 3 | SetToughness$ 3\n"
     "SVar:AirMold:DB$ Clone | Defined$ Self | SetPower$ 2 | SetToughness$ 2 | AddKeywords$ Flying\n"},
    // Protean Raider: may enter as a copy, but only while the CheckSVar gate holds.
    {"raider",
     "Name:Test Repl Raider\nManaCost:1 U R\nTypes:Creature Shapeshifter\nPT:2/2\n"
     "R:Event$ Moved | Destination$ Battlefield | ValidCard$ Card.Self | Layer$ Copy | ReplacementResult$ Updated | "
     "Optional$ True | ReplaceWith$ DBCopy\n"
     "SVar:DBCopy:DB$ Clone | Choices$ Creature.Other\n"
     "SVar:RaidTest:Count$Valid Creature.YouCtrl\n"},
    {"raideroff",
     "Name:Test Repl Raider Off\nManaCost:1 U R\nTypes:Creature Shapeshifter\nPT:2/2\n"
     "R:Event$ Moved | Destination$ Battlefield | ValidCard$ Card.Self | Layer$ Copy | ReplacementResult$ Updated | "
     "Optional$ True | ReplaceWith$ DBCopy | CheckSVar$ RaidTest\n"
     "SVar:DBCopy:DB$ Clone | Choices$ Creature.Other\n"
     "SVar:RaidTest:Count$Valid Land.YouCtrl\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Repl Devourer", "Test Repl Mold", "Test Repl Raider", "Test Repl Raider Off"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 45; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ReplEtbPromptsTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};
    ResponseContainer rc{0};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        for (int i = 0; i < 2; ++i) {
            users[i].set_name(std::string(1, char('A' + i)));
            users[i].set_user_level(ServerInfo_User::IsRegistered);
            uis[i] = new QuietUserInterface(&server, users[i]);
        }
        startGame();
    }

    void TearDown() override
    {
        delete game;
        for (auto *ui : uis) {
            delete ui;
        }
        rng = nullptr;
    }

    void startGame(bool automate = true)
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
                          .automateCardEffects = automate};
        game = new Server_Game(config, &room);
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

    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        GameEventStorage ges;
        return player->processGameCommand(command, rc, ges);
    }

    /// Moves a card between zones with a client's Command_MoveCard, so the server recomputes afterwards.
    Server_Card *move(Server_Player *player, Server_Card *card, const char *toZone, bool faceDown = false)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(card->getZone()->getName().toStdString());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(toZone);
        cmd->set_x(0);
        cmd->set_y(0);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        if (faceDown) {
            cmd->mutable_cards_to_move()->mutable_card(0)->set_face_down(true);
        }
        const QList<Server_Card *> before = zone(player, toZone)->getCards();
        EXPECT_EQ(send(player, command), Response::RespOk);
        for (Server_Card *moved : zone(player, toZone)->getCards()) {
            if (!before.contains(moved)) {
                return moved;
            }
        }
        return nullptr;
    }

    /// Takes the first card called @p name from hand or library to the battlefield.
    Server_Card *put(Server_Player *player, const QString &name, bool faceDown = false)
    {
        Server_Card *inHand = nullptr;
        for (Server_Card *card : zone(player, ZoneNames::HAND)->getCards()) {
            if (card->getName() == name) {
                inHand = card;
                break;
            }
        }
        if (!inHand) {
            const QList<Server_Card *> deck = zone(player, ZoneNames::DECK)->getCards();
            for (int i = 0; i < deck.size() && !inHand; ++i) {
                if (deck[i]->getName() == name) {
                    const QList<Server_Card *> before = zone(player, ZoneNames::HAND)->getCards();
                    CardToMove cardMove;
                    cardMove.set_card_id(i);
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, zone(player, ZoneNames::DECK), {&cardMove},
                                               zone(player, ZoneNames::HAND), 0, 0),
                              Response::RespOk);
                    for (Server_Card *moved : zone(player, ZoneNames::HAND)->getCards()) {
                        if (!before.contains(moved)) {
                            inHand = moved;
                        }
                    }
                }
            }
        }
        if (!inHand) {
            ADD_FAILURE() << "no " << name.toStdString();
            return nullptr;
        }
        return move(player, inHand, ZoneNames::TABLE, faceDown);
    }

    int countNamed(Server_Player *player, const char *zoneName, const QString &name)
    {
        int count = 0;
        for (const Server_Card *card : zone(player, zoneName)->getCards()) {
            count += card->getName() == name ? 1 : 0;
        }
        return count;
    }

    /// Answers the open prompt with @p options (empty: decline).
    Response::ResponseCode answer(Server_Player *player, std::initializer_list<unsigned> options)
    {
        const PendingResolve *pending = game->getPendingResolve();
        EXPECT_NE(pending, nullptr);
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_PromptResponse::ext);
        cmd->set_prompt_id(pending ? pending->promptId : 0);
        for (unsigned o : options) {
            cmd->add_option(o);
        }
        return send(player, command);
    }
};

int p1p1(const Server_Card *card)
{
    return card->getCounter(const_cast<Server_Card *>(card)->counterIdForType(QStringLiteral("+1/+1")));
}

TEST_F(ReplEtbPromptsTest, DevourLineSacrificesAndGivesTwoCountersEach)
{
    put(players[0], "Test Bear");
    put(players[0], "Test Bear");
    Server_Card *devourer = put(players[0], "Test Repl Devourer");
    ASSERT_NE(devourer, nullptr);
    const PendingResolve *pending = game->getPendingResolve();
    ASSERT_NE(pending, nullptr);
    EXPECT_TRUE(pending->enterDevour);
    EXPECT_EQ(pending->spec.min, 0);
    EXPECT_EQ(pending->spec.options.size(), 2);
    ASSERT_EQ(answer(players[0], {0, 1}), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(countNamed(players[0], ZoneNames::GRAVE, "Test Bear"), 2);
    EXPECT_EQ(p1p1(devourer), 4);
    EXPECT_EQ(devourer->getPT(), QString("6/6"));
}

TEST_F(ReplEtbPromptsTest, DevourLineCanBeDeclined)
{
    put(players[0], "Test Bear");
    Server_Card *devourer = put(players[0], "Test Repl Devourer");
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(answer(players[0], {}), Response::RespOk);
    EXPECT_EQ(p1p1(devourer), 0);
    EXPECT_EQ(countNamed(players[0], ZoneNames::TABLE, "Test Bear"), 1);
}

TEST_F(ReplEtbPromptsTest, ChoiceLineAppliesTheChosenForm)
{
    Server_Card *mold = put(players[0], "Test Repl Mold");
    ASSERT_NE(mold, nullptr);
    const PendingResolve *pending = game->getPendingResolve();
    ASSERT_NE(pending, nullptr);
    EXPECT_TRUE(pending->enterChoice);
    EXPECT_EQ(pending->spec.options.size(), 2);
    ASSERT_EQ(answer(players[0], {0}), Response::RespOk);
    EXPECT_EQ(mold->getPT(), QString("3/3"));
}

TEST_F(ReplEtbPromptsTest, ChoiceLineSecondFormAddsTheKeyword)
{
    Server_Card *mold = put(players[0], "Test Repl Mold");
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(answer(players[0], {1}), Response::RespOk);
    EXPECT_EQ(mold->getPT(), QString("2/2"));
}

TEST_F(ReplEtbPromptsTest, CopyLineIsOfferedWhenTheGateHolds)
{
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *raider = put(players[0], "Test Repl Raider");
    ASSERT_NE(raider, nullptr);
    const PendingResolve *pending = game->getPendingResolve();
    ASSERT_NE(pending, nullptr);
    EXPECT_EQ(pending->spec.options.size(), 1);
    ASSERT_EQ(answer(players[0], {0}), Response::RespOk);
    EXPECT_EQ(raider->getCopyOf(), bear->getName());
}

TEST_F(ReplEtbPromptsTest, CopyLineIsNotOfferedWhenTheGateFails)
{
    Server_Card *raider = put(players[0], "Test Repl Raider Off");
    EXPECT_NE(raider, nullptr);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(raider->getCopyOf().isEmpty());
}

} // namespace

TEST_F(ReplEtbPromptsTest, ChoiceLineWithNoAnswerKeepsThePromptOpen)
{
    Server_Card *mold = put(players[0], "Test Repl Mold");
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_NE(answer(players[0], {}), Response::RespOk);
    EXPECT_NE(game->getPendingResolve(), nullptr);
    EXPECT_NE(answer(players[0], {0, 1}), Response::RespOk);
    EXPECT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(answer(players[0], {0}), Response::RespOk);
    EXPECT_EQ(mold->getPT(), QString("3/3"));
}

TEST_F(ReplEtbPromptsTest, ChoiceLineEnteringFaceDownAsksNothing)
{
    Server_Card *mold = put(players[0], "Test Repl Mold", true);
    EXPECT_NE(mold, nullptr);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
}
