/** @file name_card_test.cpp
 *  @brief E6: Name a card (NameCard), choose and remember the name: E6: Name a card (NameCard), choose and remember the
 * name Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_cast_restrictions.h"
#include "game/server_keyword_statics.h"
#include "game/server_rules_support.h"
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
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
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
    {"paper", "Name:Test Paper\nManaCost:2\nTypes:Artifact Equipment\nK:Equip:2\n"
              "S:Mode$ Continuous | AffectedDefined$ Equipped | Affected$ Creature | AddKeyword$ Ward:1 | "
              "SetName$ ChosenName | RemoveCreatureTypes$ True | AddType$ ChosenType\n"
              "S:Mode$ CantBlockBy | ValidAttacker$ Creature.EquippedBy\n"},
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
             "SVar:DBL:DB$ Pump | ValidTgts$ Card.NamedCard\n"},
    {"yarder", "Name:Test Yarder\nManaCost:3 B\nTypes:Sorcery\n"
               "A:SP$ NameCard | Defined$ You | ValidCards$ Card.nonLand | SubAbility$ DBYard\n"
               "SVar:DBYard:DB$ ChangeZone | Origin$ Graveyard | Destination$ Exile | ValidTgts$ Player | "
               "ChangeType$ Card.NamedCard | Chooser$ You | ChangeNum$ NumInYard | Hidden$ True | "
               "SubAbility$ DBHand\n"
               "SVar:DBHand:DB$ ChangeZone | Origin$ Hand | Destination$ Exile | DefinedPlayer$ Targeted | "
               "ChangeType$ Card.NamedCard | ChangeNum$ NumInHand | Chooser$ You\n"
               "SVar:NumInYard:TargetedPlayer$CardsInGraveyard\n"
               "SVar:NumInHand:TargetedPlayer$CardsInHand\n"},
    {"librarian", "Name:Test Librarian\nManaCost:3 B\nTypes:Sorcery\n"
                  "A:SP$ NameCard | Defined$ You | ValidCards$ Card.nonLand | SubAbility$ DBYard\n"
                  "SVar:DBYard:DB$ ChangeZoneAll | Origin$ Graveyard | Destination$ Exile | ValidTgts$ Player | "
                  "ChangeType$ Card.NamedCard | SubAbility$ DBHand\n"
                  "SVar:DBHand:DB$ ChangeZone | Origin$ Hand | Destination$ Exile | DefinedPlayer$ Targeted | "
                  "ChangeType$ Card.NamedCard | ChangeNum$ NumInHand | Chooser$ You | SubAbility$ DBLib\n"
                  "SVar:DBLib:DB$ ChangeZone | Origin$ Library | Destination$ Exile | DefinedPlayer$ Targeted | "
                  "ChangeType$ Card.NamedCard | ChangeNum$ NumInLib | Chooser$ You | Shuffle$ True\n"
                  "SVar:NumInLib:TargetedPlayer$CardsInLibrary\n"
                  "SVar:NumInHand:TargetedPlayer$CardsInHand\n"},
    {"memoricider", "Name:Test Memoricider\nManaCost:4 B\nTypes:Sorcery\n"
                    "A:SP$ NameCard | Defined$ You | ValidCards$ Card.nonLand | SubAbility$ DBPick\n"
                    "SVar:DBPick:DB$ ChangeZone | ValidTgts$ Player | ChangeType$ Card.NamedCard | "
                    "Origin$ Graveyard,Hand,Library | DefinedPlayer$ Targeted | Chooser$ You | "
                    "Destination$ Exile | ChangeNum$ 4 | Hidden$ True\n"},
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
    // N3: "as it enters, choose a card name", with the statics that read the stored name.
    {"needle",
     "Name:Test Needle\nManaCost:1\nTypes:Artifact\nK:ETBReplacement:Other:DBN\n"
     "SVar:DBN:DB$ NameCard | Defined$ You | AILogic$ Needle | SpellDescription$ choose a card name.\n"
     "S:Mode$ CantBeActivated | ValidCard$ Card.NamedCard | ValidSA$ Activated.!ManaAbility | Description$ x\n"},
    {"mage", "Name:Test Mage\nManaCost:W U\nTypes:Creature Human Wizard\nPT:2/2\nK:ETBReplacement:Other:DBN\n"
             "SVar:DBN:DB$ NameCard | Defined$ You | ValidCards$ Card.nonLand | ValidDescription$ nonland\n"
             "S:Mode$ CantBeCast | ValidCard$ Card.NamedCard | Description$ x\n"},
    {"entpicker", "Name:Test Entpicker\nManaCost:1\nTypes:Artifact\nK:ETBReplacement:Other:DBN\n"
                  "SVar:DBN:DB$ NameCard | Defined$ You | ChooseFromList$ Test Bear,Test Wolf\n"},
    {"entrandom", "Name:Test Entrandom\nManaCost:1\nTypes:Artifact\nK:ETBReplacement:Other:DBN\n"
                  "SVar:DBN:DB$ NameCard | Defined$ You | AtRandom$ True | ValidCards$ Card.nonLand\n"},
    {"entvalue", "Name:Test Entvalue\nManaCost:1\nTypes:Artifact\nK:ETBReplacement:Other:DBN\n"
                 "SVar:DBN:DB$ NameCard | Defined$ You\nSVar:X:Count$ChosenName\n"},
    {"rock", "Name:Test Rock\nManaCost:1\nTypes:Artifact\nA:AB$ Draw | Cost$ T | NumCards$ 1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 36; ++i) {
        deck.addCard(i < 2    ? "Test Namer"
                     : i < 4  ? "Test Badnamer"
                     : i < 6  ? "Test Typer"
                     : i < 8  ? "Test Cleanse"
                     : i < 10 ? "Test Picker"
                     : i < 12 ? "Test Late"
                     : i < 13 ? "Test Regrow"
                     : i < 14 ? "Test Wolf"
                     : i < 16 ? "Test Needle"
                     : i < 18 ? "Test Mage"
                     : i < 20 ? "Test Entpicker"
                     : i < 21 ? "Test Entrandom"
                     : i < 22 ? "Test Entvalue"
                     : i < 24 ? "Test Rock"
                     : i < 30 ? "Test Bear"
                     : i < 31 ? "Test Yarder"
                     : i < 32 ? "Test Librarian"
                     : i < 34 ? "Test Memoricider"
                     : i < 35 ? "Test Paper"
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

    static QList<int> libraryIds(Server_Player *player)
    {
        QList<int> ids;
        for (const Server_Card *card : zone(player, ZoneNames::DECK)->getCards()) {
            ids.append(card->getId());
        }
        return ids;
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

    /// Answers the pending prompt with the first @p n options.
    Response::ResponseCode answerOptions(int n, GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(pendingId());
        for (int i = 0; i < n; ++i) {
            cmd.add_option(i);
        }
        ResponseContainer rc(0);
        return players[0]->cmdPromptResponse(cmd, rc, ges);
    }

    /// Draws an arrow from the spell on the stack to @p target, as casting it at that player does.
    static void aim(Server_Player *caster, Server_Card *spell, Server_Player *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(caster->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getPlayerId());
        cmd.set_target_card_id(-1);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(caster->cmdCreateArrow(cmd, rc, ges), Response::RespOk);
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

TEST_F(NameCardTest, ASpellNamesACardAndExilesItFromTheTargetsGraveyardAndHand)
{
    startGame();
    put(players[1], "Test Bear", ZoneNames::GRAVE);
    put(players[1], "Test Bear", ZoneNames::GRAVE);
    put(players[1], "Test Wolf", ZoneNames::GRAVE);
    Server_Card *inHand = put(players[1], "Test Bear", ZoneNames::HAND);
    ASSERT_NE(inHand, nullptr);
    Server_Card *spell = put(players[0], "Test Yarder", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    aim(players[0], spell, players[1]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_NE(pendingId(), 0u);
    GameEventStorage named;
    ASSERT_EQ(answerText("Test Bear", named), Response::RespOk);
    ASSERT_NE(pendingId(), 0u);
    ASSERT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::PickCards);
    ASSERT_EQ(game->getPendingResolve()->spec.options.size(), 2) << "only the named cards of the graveyard";
    GameEventStorage picked;
    ASSERT_EQ(answerOptions(2, picked), Response::RespOk);
    ASSERT_NE(pendingId(), 0u) << "the hand pick follows";
    ASSERT_EQ(game->getPendingResolve()->spec.options.size(), 1);
    GameEventStorage pickedHand;
    ASSERT_EQ(answer(0, pickedHand), Response::RespOk);
    EXPECT_EQ(pendingId(), 0u);
    EXPECT_EQ(zone(players[1], ZoneNames::EXILE)->getCards().size(), 3);
    EXPECT_EQ(zone(players[1], ZoneNames::GRAVE)->getCards().size(), 1); // the wolf
    EXPECT_TRUE(inHand->getZone() && inHand->getZone()->getName() == QString(ZoneNames::EXILE));

    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(zone(players[1], ZoneNames::EXILE)->getCards().size(), 0);
    EXPECT_EQ(zone(players[1], ZoneNames::GRAVE)->getCards().size(), 3);
    EXPECT_TRUE(inHand->getZone() && inHand->getZone()->getName() == QString(ZoneNames::HAND));
}

TEST_F(NameCardTest, ASpellNamesACardAndExilesItFromTheTargetsGraveyardHandAndLibrary)
{
    startGame();
    put(players[1], "Test Bear", ZoneNames::GRAVE);
    Server_Card *inHand = put(players[1], "Test Bear", ZoneNames::HAND);
    ASSERT_NE(inHand, nullptr);
    int bearsInLibrary = 0;
    for (const Server_Card *card : zone(players[1], ZoneNames::DECK)->getCards()) {
        bearsInLibrary += card->getName() == QStringLiteral("Test Bear") ? 1 : 0;
    }
    ASSERT_GT(bearsInLibrary, 0);
    Server_Card *spell = put(players[0], "Test Librarian", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    aim(players[0], spell, players[1]);
    const int deckB = zone(players[1], ZoneNames::DECK)->getCards().size();
    const int handBefore = zone(players[1], ZoneNames::HAND)->getCards().size();
    const int graveBefore = zone(players[1], ZoneNames::GRAVE)->getCards().size();
    const QList<int> before = libraryIds(players[1]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_NE(pendingId(), 0u);
    EXPECT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::PickText);
    GameEventStorage named;
    ASSERT_EQ(answerText("Test Bear", named), Response::RespOk);
    // The graveyard link is a mass move; the hand holds one named card, then the library offers its copies.
    ASSERT_NE(pendingId(), 0u) << "the hand pick follows";
    ASSERT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::PickCards);
    ASSERT_EQ(game->getPendingResolve()->spec.options.size(), 1);
    GameEventStorage pickedHand;
    ASSERT_EQ(answer(0, pickedHand), Response::RespOk);
    ASSERT_NE(pendingId(), 0u) << "the library pick follows";
    ASSERT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::PickCards);
    ASSERT_EQ(game->getPendingResolve()->spec.options.size(), bearsInLibrary);
    GameEventStorage pickedLibrary;
    ASSERT_EQ(answerOptions(bearsInLibrary, pickedLibrary), Response::RespOk);
    EXPECT_EQ(pendingId(), 0u);
    EXPECT_EQ(zone(players[1], ZoneNames::EXILE)->getCards().size(), bearsInLibrary + 2);
    EXPECT_EQ(zone(players[1], ZoneNames::DECK)->getCards().size(), deckB - bearsInLibrary);
    EXPECT_TRUE(inHand->getZone() && inHand->getZone()->getName() == QString(ZoneNames::EXILE));
    // The search's shuffle is taken back: the target's library gets its old order and every card again.
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(zone(players[1], ZoneNames::EXILE)->getCards().size(), 0);
    EXPECT_EQ(zone(players[1], ZoneNames::DECK)->getCards().size(), deckB);
    EXPECT_EQ(libraryIds(players[1]), before) << "the order the shuffle replaced is back";
    EXPECT_EQ(zone(players[1], ZoneNames::HAND)->getCards().size(), handBefore) << "the hand card is back";
    EXPECT_EQ(zone(players[1], ZoneNames::GRAVE)->getCards().size(), graveBefore) << "the grave card is back";
}

TEST_F(NameCardTest, ASpellNamesACardAndPicksItFromThreeZonesOfTheTarget)
{
    startGame();
    put(players[1], "Test Bear", ZoneNames::GRAVE);
    put(players[1], "Test Bear", ZoneNames::GRAVE);
    put(players[1], "Test Bear", ZoneNames::HAND);
    int bearsInLibrary = 0;
    for (const Server_Card *card : zone(players[1], ZoneNames::DECK)->getCards()) {
        bearsInLibrary += card->getName() == QStringLiteral("Test Bear") ? 1 : 0;
    }
    Server_Card *spell = put(players[0], "Test Memoricider", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    aim(players[0], spell, players[1]);
    const int deckBefore = zone(players[1], ZoneNames::DECK)->getCards().size();
    const int handBefore = zone(players[1], ZoneNames::HAND)->getCards().size();
    const int graveBefore = zone(players[1], ZoneNames::GRAVE)->getCards().size();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    GameEventStorage named;
    ASSERT_EQ(answerText("Test Bear", named), Response::RespOk);
    ASSERT_NE(pendingId(), 0u);
    ASSERT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::PickCards);
    const int offered = game->getPendingResolve()->spec.options.size();
    ASSERT_EQ(offered, 3 + bearsInLibrary) << "the named cards of the graveyard, hand and library";
    const int taken = qMin(4, offered);
    GameEventStorage picked;
    ASSERT_EQ(answerOptions(taken, picked), Response::RespOk);
    EXPECT_EQ(pendingId(), 0u);
    EXPECT_EQ(zone(players[1], ZoneNames::EXILE)->getCards().size(), taken);
    EXPECT_EQ(zone(players[1], ZoneNames::DECK)->getCards().size() +
                  zone(players[1], ZoneNames::HAND)->getCards().size() +
                  zone(players[1], ZoneNames::GRAVE)->getCards().size(),
              deckBefore + handBefore + graveBefore - taken);
    // Nothing was shuffled: the pick can be taken back.
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(zone(players[1], ZoneNames::EXILE)->getCards().size(), 0);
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

// N3: as it enters.
namespace
{
class EntersNameTest : public NameCardTest
{
protected:
    /// Moves @p cards from their owner's hand to the battlefield in one move command (the path that asks).
    void enterTogether(Server_Player *player, const QList<Server_Card *> &cards)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(ZoneNames::HAND);
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_x(0);
        cmd->set_y(0);
        for (const Server_Card *card : cards) {
            cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
        ges.sendToGame(game);
    }

    /// Puts the named card in hand, then enters it.
    Server_Card *enter(Server_Player *player, const QString &name)
    {
        Server_Card *card = put(player, name, ZoneNames::HAND);
        if (!card) {
            return nullptr;
        }
        const int id = card->getId();
        enterTogether(player, {card});
        return zone(player, ZoneNames::TABLE)->getCard(id);
    }

    QString refusalOfCast(Server_Player *caster, Server_Card *spell)
    {
        return serverrules::castRestriction(game, server.library, caster->getPlayerId(), spell, ZoneNames::HAND, false);
    }
};
} // namespace

TEST_F(EntersNameTest, TheNameIsAskedAsThePermanentEntersAndUndoClearsIt)
{
    startGame();
    Server_Card *needle = enter(players[0], "Test Needle");
    ASSERT_NE(needle, nullptr);
    ASSERT_NE(pendingId(), 0u); // asked on entering, nothing was ruled by hand
    EXPECT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::PickText);
    EXPECT_TRUE(game->getPendingResolve()->spec.options.isEmpty());
    EXPECT_EQ(game->getPendingResolve()->responderId, players[0]->getPlayerId());
    EXPECT_TRUE(needle->getChosenName().isEmpty());
    GameEventStorage done;
    ASSERT_EQ(answerText("test bear", done), Response::RespOk);
    EXPECT_EQ(pendingId(), 0u);
    EXPECT_EQ(needle->getChosenName(), QStringLiteral("Test Bear")); // the card's own name
    EXPECT_TRUE(needle->getAnnotation().contains(QStringLiteral("Chosen: Test Bear")));
    EXPECT_EQ(needle->getZone()->getName(), QString(ZoneNames::TABLE));

    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_TRUE(needle->getChosenName().isEmpty());
}

TEST_F(EntersNameTest, AFilteredNameChecksTheFilterAndLeavesThePromptOpen)
{
    startGame();
    Server_Card *mage = enter(players[0], "Test Mage");
    ASSERT_NE(mage, nullptr);
    ASSERT_NE(pendingId(), 0u);
    EXPECT_EQ(game->getPendingResolve()->spec.nameFilter, QStringLiteral("Card.nonLand"));
    EXPECT_TRUE(game->getPendingResolve()->spec.text.contains(QStringLiteral("nonland")));
    GameEventStorage bad;
    EXPECT_EQ(answerText("No Such Card", bad), Response::RespNameNotFound);
    EXPECT_NE(pendingId(), 0u);
    EXPECT_TRUE(mage->getChosenName().isEmpty());
    GameEventStorage done;
    ASSERT_EQ(answerText("Test Wolf", done), Response::RespOk);
    EXPECT_EQ(mage->getChosenName(), QStringLiteral("Test Wolf"));
}

TEST_F(EntersNameTest, ACantBeCastStaticReadsTheStoredName)
{
    startGame();
    Server_Card *mage = enter(players[0], "Test Mage");
    ASSERT_NE(mage, nullptr);
    GameEventStorage done;
    ASSERT_EQ(answerText("Test Wolf", done), Response::RespOk);
    Server_Card *wolf = put(players[1], "Test Wolf", ZoneNames::HAND);
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::HAND);
    ASSERT_TRUE(wolf && bear);
    EXPECT_FALSE(refusalOfCast(players[1], wolf).isEmpty());
    EXPECT_TRUE(refusalOfCast(players[1], bear).isEmpty());
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_TRUE(refusalOfCast(players[1], wolf).isEmpty()); // the name left with the undo
}

TEST_F(EntersNameTest, ACantBeActivatedStaticReadsTheStoredName)
{
    startGame();
    Server_Card *needle = enter(players[0], "Test Needle");
    ASSERT_NE(needle, nullptr);
    GameEventStorage done;
    ASSERT_EQ(answerText("Test Rock", done), Response::RespOk);
    Server_Card *rock = put(players[1], "Test Rock");
    Server_Card *bear = put(players[1], "Test Bear");
    ASSERT_TRUE(rock && bear);
    const rules::ScriptAbility draw = rules::ScriptAbility::parse(QStringLiteral("AB$ Draw | Cost$ T | NumCards$ 1"));
    EXPECT_FALSE(serverrules::activationRefusal(game, server.library, 1, rock, &draw, false).isEmpty());
    EXPECT_TRUE(serverrules::activationRefusal(game, server.library, 1, bear, &draw, false).isEmpty());
    EXPECT_TRUE(serverrules::activationRefusal(game, server.library, 1, rock, nullptr, true).isEmpty()); // mana ability
}

TEST_F(EntersNameTest, TwoPermanentsEnteringTogetherEachAsk)
{
    startGame();
    Server_Card *firstInHand = put(players[0], "Test Needle", ZoneNames::HAND);
    Server_Card *secondInHand = put(players[0], "Test Mage", ZoneNames::HAND);
    ASSERT_TRUE(firstInHand && secondInHand);
    const int firstId = firstInHand->getId();
    const int secondId = secondInHand->getId();
    enterTogether(players[0], {firstInHand, secondInHand});
    Server_Card *first = zone(players[0], ZoneNames::TABLE)->getCard(firstId);
    Server_Card *second = zone(players[0], ZoneNames::TABLE)->getCard(secondId);
    ASSERT_TRUE(first && second);
    ASSERT_NE(pendingId(), 0u);
    GameEventStorage a;
    ASSERT_EQ(answerText("Test Bear", a), Response::RespOk);
    ASSERT_NE(pendingId(), 0u); // the second one asks too
    EXPECT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::PickText);
    GameEventStorage b;
    ASSERT_EQ(answerText("Test Wolf", b), Response::RespOk);
    EXPECT_EQ(pendingId(), 0u);
    EXPECT_FALSE(first->getChosenName().isEmpty());
    EXPECT_FALSE(second->getChosenName().isEmpty());
    EXPECT_NE(first->getChosenName(), second->getChosenName());
}

TEST_F(EntersNameTest, ADeclinedNameLeavesThePermanentWithNoName)
{
    startGame();
    Server_Card *needle = enter(players[0], "Test Needle");
    ASSERT_NE(needle, nullptr);
    Command_PromptResponse cmd;
    cmd.set_prompt_id(pendingId());
    cmd.set_cancel(true);
    ResponseContainer rc(0);
    GameEventStorage cancelled;
    ASSERT_EQ(players[0]->cmdPromptResponse(cmd, rc, cancelled), Response::RespOk);
    EXPECT_EQ(pendingId(), 0u);
    EXPECT_TRUE(needle->getChosenName().isEmpty());
    EXPECT_EQ(needle->getZone()->getName(), QString(ZoneNames::TABLE));
}

TEST_F(EntersNameTest, AFixedListIsOfferedAsOptions)
{
    startGame();
    Server_Card *picker = enter(players[0], "Test Entpicker");
    ASSERT_NE(picker, nullptr);
    ASSERT_NE(pendingId(), 0u);
    EXPECT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::PickMode);
    ASSERT_EQ(game->getPendingResolve()->spec.options.size(), 2);
    GameEventStorage done;
    ASSERT_EQ(answer(1, done), Response::RespOk);
    EXPECT_EQ(picker->getChosenName(), QStringLiteral("Test Wolf"));
}

TEST_F(EntersNameTest, FormsTheServerCannotAskStayManualWithAReason)
{
    startGame();
    for (const char *name : {"Test Entrandom", "Test Entvalue"}) {
        Server_Card *card = enter(players[0], QString::fromLatin1(name));
        ASSERT_NE(card, nullptr) << name;
        EXPECT_EQ(pendingId(), 0u) << name;
        EXPECT_TRUE(card->getChosenName().isEmpty()) << name;
        EXPECT_EQ(card->getZone()->getName(), QString(ZoneNames::TABLE)) << name; // it still enters
    }
}

TEST_F(EntersNameTest, NothingIsAskedWithAutomationOff)
{
    startGame(false, false);
    Server_Card *needle = enter(players[0], "Test Needle");
    ASSERT_NE(needle, nullptr);
    EXPECT_EQ(pendingId(), 0u);
    EXPECT_TRUE(needle->getChosenName().isEmpty());
}

// SetName$ ChosenName: Psychic Paper's chosen name and creature type on the equipped creature.
namespace
{
class ChosenNameStaticTest : public NameCardTest
{
protected:
    void attach(Server_Card *equipment, Server_Card *host)
    {
        Command_AttachCard cmd;
        cmd.set_start_zone(ZoneNames::TABLE);
        cmd.set_card_id(equipment->getId());
        if (host) {
            cmd.set_target_player_id(players[0]->getPlayerId());
            cmd.set_target_zone(ZoneNames::TABLE);
            cmd.set_target_card_id(host->getId());
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdAttachCard(cmd, rc, ges), Response::RespOk);
    }

    rules::CardFacts facts(const Server_Card *card)
    {
        return serverrules::factsOf(server.library, card, true);
    }
};
} // namespace

TEST_F(ChosenNameStaticTest, TheEquippedCreatureTakesTheChosenNameAndOnlyTheChosenType)
{
    startGame();
    Server_Card *bear = put(players[0], QStringLiteral("Test Bear"));
    Server_Card *paper = put(players[0], QStringLiteral("Test Paper"));
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(paper, nullptr);
    paper->setChosenName(QStringLiteral("Test Wolf"));
    paper->setChosenType(QStringLiteral("Wolf"));
    EXPECT_EQ(facts(bear).name, QStringLiteral("Test Bear")); // unattached: nothing changes
    attach(paper, bear);
    const rules::CardFacts attached = facts(bear);
    EXPECT_EQ(attached.name, QStringLiteral("Test Wolf"));
    EXPECT_TRUE(attached.types.contains(QStringLiteral("Wolf")));
    EXPECT_TRUE(attached.types.contains(QStringLiteral("Creature")));
    EXPECT_FALSE(attached.types.contains(QStringLiteral("Bear")));
    EXPECT_TRUE(grantedKeywordsOf(game, server.library, bear).keywords.contains(QStringLiteral("Ward:1")));
    // A later choice replaces both.
    paper->setChosenName(QStringLiteral("Test Namer"));
    paper->setChosenType(QStringLiteral("Elf"));
    const rules::CardFacts later = facts(bear);
    EXPECT_EQ(later.name, QStringLiteral("Test Namer"));
    EXPECT_TRUE(later.types.contains(QStringLiteral("Elf")));
    EXPECT_FALSE(later.types.contains(QStringLiteral("Wolf")));
    // Undo of the attachment: detaching restores the printed name and types.
    attach(paper, nullptr);
    const rules::CardFacts detached = facts(bear);
    EXPECT_EQ(detached.name, QStringLiteral("Test Bear"));
    EXPECT_TRUE(detached.types.contains(QStringLiteral("Bear")));
}

TEST_F(ChosenNameStaticTest, NothingChosenChangesNothing)
{
    startGame();
    Server_Card *bear = put(players[0], QStringLiteral("Test Bear"));
    Server_Card *paper = put(players[0], QStringLiteral("Test Paper"));
    attach(paper, bear);
    const rules::CardFacts f = facts(bear);
    EXPECT_EQ(f.name, QStringLiteral("Test Bear"));
    EXPECT_TRUE(f.types.contains(QStringLiteral("Bear")));
}

TEST_F(ChosenNameStaticTest, CoverageNoLongerReportsTheFourTags)
{
    startGame();
    const auto paper = server.library.find("Test Paper");
    ASSERT_NE(paper.script, nullptr);
    for (const auto &ability : rules::checkSupport(paper.script->faces.first()).abilities) {
        EXPECT_FALSE(ability.reasons.join(QLatin1Char(' ')).contains(QStringLiteral("SetName")));
        EXPECT_FALSE(ability.reasons.join(QLatin1Char(' ')).contains(QStringLiteral("RemoveCreatureTypes")));
        EXPECT_TRUE(ability.reasons.isEmpty());
    }
}
