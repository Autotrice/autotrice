/** @file name_card_test.cpp
 *  @brief E6: Name a card (NameCard), choose and remember the name: E6: Name a card (NameCard), choose and remember the
 * name Uses made-up scripts only.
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
#include <libcockatrice/rules/script_support.h>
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
    {"namer", "Name:Test Namer\nManaCost:2\nTypes:Artifact\n"
              "A:AB$ NameCard | Cost$ T | Defined$ You | ChooseFromList$ Alpha One,Beta Two,Gamma Three\n"
              "A:AB$ NameCard | Cost$ T | Defined$ You | ChooseFromList$ Only One\n"},
    {"typer", "Name:Test Typer\nManaCost:2\nTypes:Artifact\n"
              "A:AB$ NameCard | Cost$ T | Defined$ You | ValidCards$ Card.nonLand | ValidDescription$ nonland | "
              "SelectPrompt$ Name a spell\n"
              "A:AB$ NameCard | Cost$ T | Defined$ You | ValidCards$ Card.cmcEQ3\n"
              "A:AB$ NameCard | Cost$ T | Defined$ You | ValidCards$ Card.nonLand | SubAbility$ DBP\n"
              "SVar:DBP:DB$ GainLife | LifeAmount$ 1\n"},
    {"wolf", "Name:Test Wolf\nManaCost:1 G\nTypes:Creature Wolf\nPT:2/2\n"},
    // N2: spells that name a card; the name lasts for the resolve only.
    {"cleanse", "Name:Test Cleanse\nManaCost:2\nTypes:Sorcery\n"
                "A:SP$ NameCard | Defined$ You | ValidCards$ Card.nonLand | SubAbility$ DBD\n"
                "SVar:DBD:DB$ DestroyAll | ValidCards$ Card.NamedCard | SubAbility$ DBC\n"
                "SVar:DBC:DB$ Cleanup | ClearNamedCard$ True\n"},
    {"picker", "Name:Test Picker\nManaCost:2\nTypes:Sorcery\n"
               "A:SP$ NameCard | Defined$ You | ChooseFromList$ Test Bear,Test Wolf | SubAbility$ DBD\n"
               "SVar:DBD:DB$ DestroyAll | ValidCards$ Card.NamedCard\n"},
    {"late", "Name:Test Late\nManaCost:2\nTypes:Sorcery\n"
             "A:SP$ NameCard | Defined$ You | ValidCards$ Card.nonLand | SubAbility$ DBL\n"
             "SVar:DBL:DB$ GainLife | LifeAmount$ X\nSVar:X:Count$Valid Card.NamedCard\n"},
    {"regrow", "Name:Test Regrow\nManaCost:2\nTypes:Sorcery\n"
               "A:SP$ NameCard | Defined$ You | ValidCards$ Card.nonLand | SubAbility$ DBG\n"
               "SVar:DBG:DB$ ChangeZone | Origin$ Graveyard | Destination$ Hand | ChangeType$ Card.NamedCard | "
               "ChangeNum$ 1 | Hidden$ True\n"},
    {"forest", "Name:Test Forest\nManaCost:\nTypes:Basic Land Forest\n"},
    {"fire", "Name:Test Fire\nManaCost:1 R\nTypes:Instant\nAlternateMode:Split\n"
             "ALTERNATE\nName:Test Ice\nManaCost:1 U\nTypes:Land\n"},
    {"badnamer", "Name:Test Badnamer\nManaCost:2\nTypes:Artifact\n"
                 "A:AB$ NameCard | Cost$ T | Defined$ You | ValidCards$ Card.nonLand\n"
                 "A:AB$ NameCard | Cost$ T | Defined$ You | AtRandom$ True | ChooseFromList$ A One,B Two\n"
                 "A:AB$ NameCard | Cost$ T | Defined$ You | ChooseFromList$ A One,B Two | SubAbility$ DBR\n"
                 "SVar:DBR:DB$ Pump | ValidTgts$ Card | NumAtt$ +1 | KW$ ChosenName\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 30; ++i) {
        deck.addCard(i < 2    ? "Test Namer"
                     : i < 4  ? "Test Badnamer"
                     : i < 6  ? "Test Typer"
                     : i < 8  ? "Test Cleanse"
                     : i < 10 ? "Test Picker"
                     : i < 12 ? "Test Late"
                     : i < 13 ? "Test Regrow"
                     : i < 14 ? "Test Wolf"
                              : "Test Bear",
                     "main");
    }
    return deck.writeToString_Native().toStdString();
}

class NameCardTest : public ::testing::Test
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

    /// Activates ability @p index of @p card and resolves its stack object.
    Response::ResponseCode run(Server_Card *card, int index, GameEventStorage &ges)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(card->getId());
        cmd.set_ability_index(index);
        ResponseContainer rc(0);
        GameEventStorage activated;
        const Response::ResponseCode code = players[0]->cmdActivateAbility(cmd, rc, activated);
        if (code != Response::RespOk || zone(players[0], ZoneNames::STACK)->getCards().isEmpty()) {
            return code;
        }
        Command_ResolveCard resolveCmd;
        resolveCmd.set_card_id(zone(players[0], ZoneNames::STACK)->getCards().last()->getId());
        return players[0]->cmdResolveCard(resolveCmd, rc, ges);
    }

    unsigned pendingId() const
    {
        return game->getPendingResolve() ? game->getPendingResolve()->promptId : 0;
    }

    Response::ResponseCode answer(unsigned option, GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(pendingId());
        cmd.add_option(option);
        ResponseContainer rc(0);
        return players[0]->cmdPromptResponse(cmd, rc, ges);
    }

    Response::ResponseCode answerText(const std::string &text, GameEventStorage &ges, int who = 0)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(pendingId());
        cmd.set_text(text);
        ResponseContainer rc(0);
        return players[who]->cmdPromptResponse(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
    }
};

TEST_F(NameCardTest, NamingStoresTheNameAndUndoClearsIt)
{
    startGame();
    Server_Card *namer = put(players[0], "Test Namer");
    ASSERT_NE(namer, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(run(namer, 0, ges), Response::RespOk);
    ASSERT_NE(pendingId(), 0u);
    EXPECT_TRUE(namer->getChosenName().isEmpty()); // nothing changes until answered
    GameEventStorage done;
    ASSERT_EQ(answer(1, done), Response::RespOk);
    EXPECT_EQ(namer->getChosenName(), QStringLiteral("Beta Two"));
    EXPECT_TRUE(namer->getChosenType().isEmpty());
    EXPECT_TRUE(namer->getAnnotation().contains(QStringLiteral("Chosen: Beta Two")));
    ServerInfo_Card info;
    namer->getInfo(&info);
    EXPECT_EQ(info.chosen(), "Beta Two");

    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_TRUE(namer->getChosenName().isEmpty());
    EXPECT_FALSE(namer->getAnnotation().contains(QStringLiteral("Chosen:")));
}

TEST_F(NameCardTest, AListOfOneIsTakenWithoutAsking)
{
    startGame();
    Server_Card *namer = put(players[0], "Test Namer");
    ASSERT_NE(namer, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(run(namer, 1, ges), Response::RespOk);
    EXPECT_EQ(pendingId(), 0u);
    EXPECT_EQ(namer->getChosenName(), QStringLiteral("Only One"));
}

TEST_F(NameCardTest, TheNameClearsWhenThePermanentLeaves)
{
    startGame();
    Server_Card *namer = put(players[0], "Test Namer");
    ASSERT_NE(namer, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(run(namer, 1, ges), Response::RespOk);
    ASSERT_EQ(namer->getChosenName(), QStringLiteral("Only One"));
    CardToMove move;
    move.set_card_id(namer->getId());
    GameEventStorage moved;
    ASSERT_EQ(players[0]->moveCard(moved, zone(players[0], ZoneNames::TABLE), {&move},
                                   zone(players[0], ZoneNames::HAND), 0, 0),
              Response::RespOk);
    Server_Card *back = put(players[0], "Test Namer");
    ASSERT_NE(back, nullptr);
    EXPECT_TRUE(back->getChosenName().isEmpty());
}

TEST_F(NameCardTest, ShapesTheServerCannotDoStayManualAndChangeNothing)
{
    startGame();
    Server_Card *namer = put(players[0], "Test Badnamer");
    ASSERT_NE(namer, nullptr);
    for (int index : {0, 1, 2}) { // free naming, a random pick, a chain that reads the name
        GameEventStorage ges;
        EXPECT_NE(run(namer, index, ges), Response::RespOk) << index; // refused at activation
        EXPECT_TRUE(zone(players[0], ZoneNames::STACK)->getCards().isEmpty()) << index;
        EXPECT_EQ(pendingId(), 0u) << index;
        EXPECT_TRUE(namer->getChosenName().isEmpty()) << index;
        EXPECT_TRUE(namer->getAnnotation().isEmpty()) << index;
        namer->setTapped(false);
    }
}

TEST_F(NameCardTest, NothingIsDoneWithAutomationOff)
{
    startGame(false, false);
    Server_Card *namer = put(players[0], "Test Namer");
    ASSERT_NE(namer, nullptr);
    GameEventStorage ges;
    EXPECT_EQ(run(namer, 1, ges), Response::RespFunctionNotAllowed);
    EXPECT_TRUE(namer->getChosenName().isEmpty());
}

TEST_F(NameCardTest, ATypedNameIsAskedWithNoOptionsAndStoredAsTheCardsOwnName)
{
    startGame();
    Server_Card *typer = put(players[0], "Test Typer");
    ASSERT_NE(typer, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(run(typer, 0, ges), Response::RespOk);
    ASSERT_NE(pendingId(), 0u);
    const PromptSpec &spec = game->getPendingResolve()->spec;
    EXPECT_EQ(spec.kind, PromptSpec::PickText);
    EXPECT_TRUE(spec.options.isEmpty());
    EXPECT_EQ(spec.text, QStringLiteral("Name a spell"));
    EXPECT_EQ(spec.nameFilter, QStringLiteral("Card.nonLand"));
    EXPECT_TRUE(typer->getChosenName().isEmpty()); // nothing changes until answered

    GameEventStorage done;
    ASSERT_EQ(answerText("tEsT bEaR", done), Response::RespOk); // wrong case: the card's own name is kept
    EXPECT_EQ(pendingId(), 0u);
    EXPECT_EQ(typer->getChosenName(), QStringLiteral("Test Bear"));
    EXPECT_TRUE(typer->getAnnotation().contains(QStringLiteral("Chosen: Test Bear")));
}

TEST_F(NameCardTest, UndoClearsATypedName)
{
    startGame();
    Server_Card *typer = put(players[0], "Test Typer");
    ASSERT_NE(typer, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(run(typer, 0, ges), Response::RespOk);
    GameEventStorage done;
    ASSERT_EQ(answerText("Test Bear", done), Response::RespOk);
    ASSERT_EQ(typer->getChosenName(), QStringLiteral("Test Bear"));
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_TRUE(typer->getChosenName().isEmpty());
    EXPECT_FALSE(typer->getAnnotation().contains(QStringLiteral("Chosen:")));
}

TEST_F(NameCardTest, AnUnknownOrForbiddenNameLeavesThePromptOpenAndChangesNothing)
{
    startGame();
    Server_Card *typer = put(players[0], "Test Typer");
    ASSERT_NE(typer, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(run(typer, 0, ges), Response::RespOk);
    const unsigned id = pendingId();
    ASSERT_NE(id, 0u);
    GameEventStorage g1;
    EXPECT_NE(answerText("Nobody Home", g1), Response::RespOk); // unknown
    GameEventStorage g2;
    EXPECT_NE(answerText("Test Forest", g2), Response::RespOk); // a land: the filter forbids it
    GameEventStorage g3;
    EXPECT_NE(answerText("", g3), Response::RespOk);
    GameEventStorage g4;
    EXPECT_NE(answerText("Test Fire // Test Ice", g4), Response::RespOk); // the joined name names no half
    GameEventStorage g5;
    EXPECT_NE(answerText("Test Ice", g5), Response::RespOk); // the land half of a split card
    EXPECT_EQ(pendingId(), id);
    EXPECT_TRUE(typer->getChosenName().isEmpty());
    EXPECT_TRUE(typer->getAnnotation().isEmpty());
    // Still answerable afterwards, here with the other half.
    GameEventStorage ok;
    ASSERT_EQ(answerText("test fire", ok), Response::RespOk);
    EXPECT_EQ(typer->getChosenName(), QStringLiteral("Test Fire"));
}

TEST_F(NameCardTest, ATypedPromptTakesNoOptionIndexAndOnlyTheResponderAnswers)
{
    startGame();
    Server_Card *typer = put(players[0], "Test Typer");
    ASSERT_NE(typer, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(run(typer, 0, ges), Response::RespOk);
    const unsigned id = pendingId();
    GameEventStorage g1;
    EXPECT_NE(answer(0, g1), Response::RespOk); // an option index is not an answer here
    GameEventStorage g2;
    EXPECT_NE(answerText("Test Bear", g2, 1), Response::RespOk); // another player
    EXPECT_EQ(pendingId(), id);
    EXPECT_TRUE(typer->getChosenName().isEmpty());
}

TEST_F(NameCardTest, CancellingATypedPromptChangesNothing)
{
    startGame();
    Server_Card *typer = put(players[0], "Test Typer");
    ASSERT_NE(typer, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(run(typer, 0, ges), Response::RespOk);
    Command_PromptResponse cmd;
    cmd.set_prompt_id(pendingId());
    cmd.set_cancel(true);
    ResponseContainer rc(0);
    GameEventStorage cancelled;
    ASSERT_EQ(players[0]->cmdPromptResponse(cmd, rc, cancelled), Response::RespOk);
    EXPECT_EQ(pendingId(), 0u);
    EXPECT_TRUE(typer->getChosenName().isEmpty());
    EXPECT_TRUE(typer->getAnnotation().isEmpty());
}

TEST_F(NameCardTest, AFilterTheServerCannotReadStaysManual)
{
    startGame();
    Server_Card *typer = put(players[0], "Test Typer");
    ASSERT_NE(typer, nullptr);
    GameEventStorage ges;
    EXPECT_NE(run(typer, 1, ges), Response::RespOk);
    EXPECT_TRUE(zone(players[0], ZoneNames::STACK)->getCards().isEmpty());
    EXPECT_EQ(pendingId(), 0u);
}

} // namespace

TEST_F(NameCardTest, ASpellNamesATypedCardAndTheChainReadsItThenUndoForgetsIt)
{
    startGame();
    put(players[1], "Test Bear");
    put(players[1], "Test Wolf");
    Server_Card *spell = put(players[0], "Test Cleanse", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_NE(pendingId(), 0u);
    const PromptSpec &prompt = game->getPendingResolve()->spec;
    EXPECT_EQ(prompt.kind, PromptSpec::PickText);
    EXPECT_TRUE(prompt.options.isEmpty());
    EXPECT_EQ(prompt.nameFilter, QStringLiteral("Card.nonLand"));
    GameEventStorage done;
    ASSERT_EQ(answerText("tEsT bEaR", done), Response::RespOk);
    EXPECT_EQ(pendingId(), 0u);
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCards().size(), 1); // only the wolf is left
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCards().first()->getName(), QStringLiteral("Test Wolf"));
    EXPECT_EQ(zone(players[1], ZoneNames::GRAVE)->getCards().size(), 1);
    EXPECT_TRUE(spell->getChosenName().isEmpty()) << "a spell keeps no name";

    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCards().size(), 2);
    EXPECT_TRUE(zone(players[1], ZoneNames::GRAVE)->getCards().isEmpty());
}

TEST_F(NameCardTest, ASpellsBadTypedNameLeavesThePromptOpenAndChangesNothing)
{
    startGame();
    put(players[1], "Test Bear");
    Server_Card *spell = put(players[0], "Test Cleanse", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const unsigned id = pendingId();
    ASSERT_NE(id, 0u);
    GameEventStorage bad;
    EXPECT_NE(answerText("Nobody Home", bad), Response::RespOk);
    EXPECT_NE(answerText("Test Forest", bad), Response::RespOk); // a land: forbidden by the filter
    EXPECT_EQ(pendingId(), id);
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCards().size(), 1);
}

TEST_F(NameCardTest, ASpellNamesFromAListWithAPromptAndReadsIt)
{
    startGame();
    put(players[1], "Test Bear");
    put(players[1], "Test Wolf");
    Server_Card *spell = put(players[0], "Test Picker", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_NE(pendingId(), 0u);
    EXPECT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::PickMode);
    GameEventStorage done;
    ASSERT_EQ(answer(1, done), Response::RespOk); // Test Wolf
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCards().size(), 1);
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCards().first()->getName(), QStringLiteral("Test Bear"));
}

TEST_F(NameCardTest, ASpellNamesACardAndAHiddenMoveOffersOnlyThatName)
{
    startGame();
    put(players[0], "Test Bear", ZoneNames::GRAVE);
    put(players[0], "Test Wolf", ZoneNames::GRAVE);
    Server_Card *spell = put(players[0], "Test Regrow", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_NE(pendingId(), 0u);
    GameEventStorage named;
    ASSERT_EQ(answerText("Test Wolf", named), Response::RespOk);
    if (pendingId() != 0u) {
        EXPECT_EQ(game->getPendingResolve()->spec.options.size(), 1) << "only the named card is on offer";
        GameEventStorage pick;
        ASSERT_EQ(answer(0, pick), Response::RespOk);
    }
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size() > 0, true);
    bool wolfInHand = false;
    for (const Server_Card *c : zone(players[0], ZoneNames::HAND)->getCards()) {
        wolfInHand = wolfInHand || c->getName() == QStringLiteral("Test Wolf");
    }
    EXPECT_TRUE(wolfInHand);
    bool bearInGrave = false; // the resolved spell itself also lands in the graveyard
    for (const Server_Card *c : zone(players[0], ZoneNames::GRAVE)->getCards()) {
        bearInGrave = bearInGrave || c->getName() == QStringLiteral("Test Bear");
    }
    EXPECT_TRUE(bearInGrave);
}

TEST_F(NameCardTest, ASpellWhoseChainReadsTheNameWhereTheServerCannotIsRefusedBeforeAsking)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Late", ZoneNames::STACK);
    GameEventStorage ges;
    EXPECT_NE(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(pendingId(), 0u);
    const auto late = server.library.find("Test Late");
    EXPECT_TRUE(
        rules::checkSupport(late.script->faces.first()).abilities.first().reasons.contains("choose:spell-reader"));
    const auto cleanse = server.library.find("Test Cleanse");
    EXPECT_TRUE(rules::checkSupport(cleanse.script->faces.first()).abilities.first().reasons.isEmpty());
}
