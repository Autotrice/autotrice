/** @file t5_attribute_flags_test.cpp
 *  @brief t5b-attribute-flags: `AlterAttribute` sets and clears the per-card attributes Solved, Plotted, Saddled and
 *         Harnessed. Commander designation is run in a Commander game only; this game isn't one, so it is refused
 *         here. The support check accepts exactly the forms the resolve side can do. Made-up cards.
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

#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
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

class LowestRng : public RNG_Abstract
{
public:
    int calls = 0;
    unsigned int rand(int min, int) override
    {
        ++calls;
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
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"solveall", "Name:Test Solve All\nManaCost:B\nTypes:Sorcery\nA:SP$ AlterAttribute | Defined$ Valid "
                 "Creature.YouCtrl | Attributes$ Solved\n"},
    {"harnessall", "Name:Test Harness All\nManaCost:B\nTypes:Sorcery\nA:SP$ AlterAttribute | Defined$ Valid "
                   "Creature.YouCtrl | Attributes$ Harnessed\n"},
    {"saddleall", "Name:Test Saddle All\nManaCost:B\nTypes:Sorcery\nA:SP$ AlterAttribute | Defined$ Valid "
                  "Creature.YouCtrl | Attributes$ Saddled\n"},
    {"plotbear", "Name:Test Plot\nManaCost:B\nTypes:Sorcery\nA:SP$ ChangeZone | Origin$ Battlefield | Destination$ "
                 "Exile | Defined$ Valid Creature.YouCtrl | RememberChanged$ True | SubAbility$ DBPlot\n"
                 "SVar:DBPlot:DB$ AlterAttribute | Defined$ Remembered | Attributes$ Plotted\n"},
    {"commanderall", "Name:Test Command All\nManaCost:B\nTypes:Sorcery\nA:SP$ AlterAttribute | Defined$ Valid "
                     "Creature.YouCtrl | Attributes$ Commander\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Solve All", "Test Harness All", "Test Saddle All", "Test Plot", "Test Command All"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 4; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 40; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class AttributeFlagsTest : public ::testing::Test
{
protected:
    LowestRng testRng;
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

    /// Moves the first card called @p name from hand or library to @p to and returns it.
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

    /// Casts @p name from hand onto the stack and resolves it, returning the spell.
    static Server_Card *
    castAndResolve(Server_Player *player, const QString &name, Response::ResponseCode *code = nullptr)
    {
        Server_Card *spell = put(player, name, ZoneNames::STACK);
        if (!spell) {
            return nullptr;
        }
        GameEventStorage ges;
        const Response::ResponseCode rc = resolve(player, spell, ges);
        if (code) {
            *code = rc;
        }
        return spell;
    }
};

QStringList reasonsOf(const QString &line)
{
    return rules::checkAbilityLink(rules::ScriptAbility::parse(line));
}

} // namespace

TEST_F(AttributeFlagsTest, SolvedSetsTheCaseFlagAndUndoClearsIt)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *bear = put(p, "Test Bear");
    ASSERT_NE(bear, nullptr);
    EXPECT_FALSE(bear->isSolved());
    ASSERT_NE(castAndResolve(p, "Test Solve All"), nullptr);
    EXPECT_TRUE(bear->isSolved());
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(p, undoEvents), Response::RespOk);
    EXPECT_FALSE(bear->isSolved());
}

TEST_F(AttributeFlagsTest, HarnessedSetsTheFlagAndLeavingTheBattlefieldClearsIt)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *bear = put(p, "Test Bear");
    ASSERT_NE(bear, nullptr);
    EXPECT_FALSE(bear->isHarnessed());
    ASSERT_NE(castAndResolve(p, "Test Harness All"), nullptr);
    EXPECT_TRUE(bear->isHarnessed());
    CardToMove cardToMove;
    cardToMove.set_card_id(bear->getId());
    GameEventStorage ges;
    ASSERT_EQ(p->moveCard(ges, zone(p, ZoneNames::TABLE), {&cardToMove}, zone(p, ZoneNames::HAND), 0, 0),
              Response::RespOk);
    EXPECT_FALSE(bear->isHarnessed()) << "a new object is not harnessed";
}

TEST_F(AttributeFlagsTest, SaddledMarksThePermanentSaddledThisTurn)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *bear = put(p, "Test Bear");
    ASSERT_NE(bear, nullptr);
    EXPECT_FALSE(bear->isSaddled(game->getTurnEpoch()));
    ASSERT_NE(castAndResolve(p, "Test Saddle All"), nullptr);
    EXPECT_TRUE(bear->isSaddled(game->getTurnEpoch()));
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(p, undoEvents), Response::RespOk);
    EXPECT_FALSE(bear->isSaddled(game->getTurnEpoch()));
}

TEST_F(AttributeFlagsTest, PlottedMarksACardInExileAndUndoClearsIt)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *bear = put(p, "Test Bear");
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(castAndResolve(p, "Test Plot"), nullptr);
    ASSERT_EQ(zone(p, ZoneNames::EXILE)->getCards().size(), 1);
    EXPECT_EQ(zone(p, ZoneNames::EXILE)->getCards().first(), bear);
    EXPECT_TRUE(bear->isPlotted());
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(p, undoEvents), Response::RespOk);
    EXPECT_FALSE(bear->isPlotted());
}

TEST_F(AttributeFlagsTest, CommanderIsRefusedOutsideACommanderGame)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *bear = put(p, "Test Bear");
    ASSERT_NE(bear, nullptr);
    Response::ResponseCode code = Response::RespOk;
    ASSERT_NE(castAndResolve(p, "Test Command All", &code), nullptr);
    EXPECT_NE(code, Response::RespOk);
    EXPECT_FALSE(bear->isCommander());
}

TEST(AttributeFlagsSupport, AcceptsThePerCardAttributes)
{
    for (const char *line : {"DB$ AlterAttribute | Defined$ Self | Attributes$ Solved",
                             "DB$ AlterAttribute | Defined$ Self | Attributes$ Harnessed",
                             "DB$ AlterAttribute | Defined$ Valid Creature.YouCtrl | Attributes$ Saddled",
                             "DB$ AlterAttribute | Defined$ Remembered | Attributes$ Plotted",
                             "DB$ AlterAttribute | Defined$ Self | Attributes$ Commander",
                             "DB$ AlterAttribute | ValidTgts$ Mount.YouCtrl | Attributes$ Saddled"}) {
        EXPECT_TRUE(reasonsOf(QString::fromLatin1(line)).isEmpty()) << line;
    }
}

TEST(AttributeFlagsSupport, RefusesUnknownAttributesAndTakingThemBack)
{
    EXPECT_EQ(reasonsOf("DB$ AlterAttribute | Defined$ Self | Attributes$ Frogged"), QStringList{"attribute:Frogged"});
    for (const char *attribute : {"Solved", "Harnessed", "Saddled", "Plotted", "Commander"}) {
        const QStringList reasons =
            reasonsOf(QStringLiteral("DB$ AlterAttribute | Defined$ Self | Attributes$ %1 | Activate$ False")
                          .arg(QLatin1String(attribute)));
        EXPECT_FALSE(reasons.isEmpty()) << attribute;
    }
}
