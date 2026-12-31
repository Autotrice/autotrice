/** @file token_unread_test.cpp
 *  @brief TOKEN-UNREAD: a battlefield `Event$ CreateToken` line the server can't read (here `Amount$ QuarterDown`)
 * makes every automated token creation refuse and change nothing (a token spell, a named copy, Amass, Incubate), while
 * a line that certainly doesn't apply (another player's `ValidPlayer$ You`, a `ValidToken$` that says No) stays out of
 * the way.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/effect_support_token_planner.h"
#include "game/effects/token_replace.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).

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

class ScriptedServer : public FakeServer
{
public:
    rules::CardScriptLibrary library;
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return &library;
    }
};
// An amount the server can't read: every automated token creation that could be affected must refuse.
const char *kUnread = "R:Event$ CreateToken | ActiveZones$ Battlefield | %1ReplaceWith$ Unread\n"
                      "SVar:Unread:DB$ ReplaceToken | Type$ Amount | Amount$ QuarterDown\n";

const char *kScripts[][2] = {
    {"clues2",
     "Name:Test Two Clues\nManaCost:2 U\nTypes:Sorcery\nA:SP$ Token | TokenScript$ c_a_clue_draw | TokenAmount$ 2\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"named", "Name:Test Named Copy\nManaCost:2 U\nTypes:Sorcery\nA:SP$ CopyPermanent | DefinedName$ Test Bear | "
              "NumCopies$ 2\n"},
    {"orcmass", "Name:Test Orcmass\nManaCost:2 U\nTypes:Sorcery\nA:SP$ Amass | Type$ Orc | Num$ 1\n"},
    {"incubate", "Name:Test Incubate\nManaCost:2 U\nTypes:Sorcery\nA:SP$ Incubate | Amount$ 3\n"},
};

/// The halving line of every holder: unconditional, only for its controller's tokens, and only for creatures.
struct Holder
{
    const char *script;
    const char *name;
    const char *filter;
};
const Holder kHolders[] = {
    {"half", "Test Halver", "ValidToken$ Card | "},
    {"halfyou", "Test Halver You", "ValidPlayer$ You | ValidToken$ Card | "},
    {"halfcreature", "Test Halver Creature", "ValidToken$ Creature.YouCtrl | "},
    {"halfartifact", "Test Halver Artifact", "ValidToken$ Artifact.YouCtrl | "},
    {"halfmine", "Test Halver Mine", "ValidToken$ Card.YouCtrl | "},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Two Clues", "Test Named Copy", "Test Orcmass", "Test Incubate"}) {
        deck.addCard(name, "main");
    }
    for (const Holder &h : kHolders) {
        deck.addCard(h.name, "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class TokenUnreadTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};

    void SetUp() override
    {
        rng = &testRng;
        server.library.addTokenScript("c_a_clue_draw", "Name:Clue Token\nManaCost:no cost\nTypes:Artifact Clue\n"
                                                       "Oracle:{2}, Sacrifice this artifact: Draw a card.\n");
        server.library.addTokenScript("incubator_c_0_0_a_phyrexian",
                                      "Name:Incubator Token\nManaCost:no cost\nTypes:Artifact Incubator\n"
                                      "Oracle:\n\nALTERNATE\n\nName:Phyrexian Token\nManaCost:no cost\n"
                                      "Types:Artifact Creature Phyrexian\nPT:0/0\nOracle:\n");
        server.library.addTokenScript("b_0_0_orc_army", "Name:Orc Army Token\nManaCost:no cost\nColors:black\n"
                                                        "Types:Creature Orc Army\nPT:0/0\nOracle:\n");
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
        }
        for (const Holder &h : kHolders) {
            const QString line = QString::fromLatin1(kUnread).arg(QString::fromLatin1(h.filter));
            server.library.addScript(
                h.script,
                QStringLiteral("Name:%1\nManaCost:3 W\nTypes:Enchantment\n%2").arg(QString::fromLatin1(h.name), line));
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

    void startGame()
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
                          .commanderRules = false,
                          .automateCardEffects = true};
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

    /// Moves the first card called @p name from the library to @p zone.
    static Server_Card *put(Server_Player *player, const QString &name, const char *zone)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *to = player->getZones().value(zone);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
                return to->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    static int tableSize(Server_Player *player)
    {
        return player->getZones().value(ZoneNames::TABLE)->getCards().size();
    }

    static int tokenCount(Server_Player *player, const char *script = "c_a_clue_draw")
    {
        int n = 0;
        for (const Server_Card *card : player->getZones().value(ZoneNames::TABLE)->getCards()) {
            n += card->getTokenScript() == QLatin1String(script) ? 1 : 0;
        }
        return n;
    }

    /// Resolves @p spell for player 0 and checks it was refused: still on the stack, nothing new on any battlefield.
    void expectRefused(Server_Card *spell)
    {
        const int before[3] = {tableSize(players[0]), tableSize(players[1]), tableSize(players[2])};
        EXPECT_EQ(resolve(players[0], spell), Response::RespContextError);
        EXPECT_EQ(spell->getZone()->getName(), QString(ZoneNames::STACK));
        for (int i = 0; i < 3; ++i) {
            EXPECT_EQ(tableSize(players[i]), before[i]) << "player " << i;
        }
    }
};

TEST_F(TokenUnreadTest, UnreadLineOnAnOpponentsSideRefusesATokenSpell)
{
    startGame();
    put(players[2], "Test Halver", ZoneNames::TABLE);
    expectRefused(put(players[0], "Test Two Clues", ZoneNames::STACK));
}

TEST_F(TokenUnreadTest, RefusalNamesThePermanentAndChangesNothing)
{
    startGame();
    put(players[1], "Test Halver", ZoneNames::TABLE);
    effectsupport::TokenPlan plan;
    plan.tokens = {{QStringLiteral("c_a_clue_draw"), 2}};
    plan.total = 2;
    const QString reason =
        effectsupport::applyTokenReplacements(server.library, {players[0], players[1], players[2]}, players[0], plan);
    EXPECT_TRUE(reason.contains("Test Halver")) << reason.toStdString();
    EXPECT_EQ(plan.total, 2);
    ASSERT_EQ(plan.tokens.size(), 1);
    EXPECT_EQ(plan.tokens[0].second, 2);
}

TEST_F(TokenUnreadTest, YouOnlyLineOfAnOpponentDoesNotRefuse)
{
    startGame();
    put(players[1], "Test Halver You", ZoneNames::TABLE);
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Two Clues", ZoneNames::STACK)), Response::RespOk);
    EXPECT_EQ(tokenCount(players[0]), 2);
}

TEST_F(TokenUnreadTest, YouOnlyLineOfTheCasterRefuses)
{
    startGame();
    put(players[0], "Test Halver You", ZoneNames::TABLE);
    expectRefused(put(players[0], "Test Two Clues", ZoneNames::STACK));
}

TEST_F(TokenUnreadTest, ValidTokenThatSaysNoDoesNotRefuse)
{
    startGame();
    put(players[0], "Test Halver Creature", ZoneNames::TABLE); // a Clue is not a creature
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Two Clues", ZoneNames::STACK)), Response::RespOk);
    EXPECT_EQ(tokenCount(players[0]), 2);
}

TEST_F(TokenUnreadTest, ValidTokenThatSaysYesRefuses)
{
    startGame();
    put(players[0], "Test Halver Artifact", ZoneNames::TABLE);
    expectRefused(put(players[0], "Test Two Clues", ZoneNames::STACK));
}

TEST_F(TokenUnreadTest, YouCtrlLineOfAnOpponentDoesNotRefuse)
{
    startGame();
    put(players[1], "Test Halver Mine", ZoneNames::TABLE); // only its own controller's tokens
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Two Clues", ZoneNames::STACK)), Response::RespOk);
    EXPECT_EQ(tokenCount(players[0]), 2);
}

TEST_F(TokenUnreadTest, NamedCopyRefuses)
{
    startGame();
    put(players[1], "Test Halver", ZoneNames::TABLE);
    expectRefused(put(players[0], "Test Named Copy", ZoneNames::STACK));
}

TEST_F(TokenUnreadTest, AmassRefuses)
{
    startGame();
    put(players[1], "Test Halver", ZoneNames::TABLE);
    expectRefused(put(players[0], "Test Orcmass", ZoneNames::STACK));
    EXPECT_EQ(tokenCount(players[0], "b_0_0_orc_army"), 0);
}

TEST_F(TokenUnreadTest, IncubateRefuses)
{
    startGame();
    put(players[2], "Test Halver", ZoneNames::TABLE);
    expectRefused(put(players[0], "Test Incubate", ZoneNames::STACK));
    EXPECT_EQ(tokenCount(players[0], "incubator_c_0_0_a_phyrexian"), 0);
}

} // namespace
