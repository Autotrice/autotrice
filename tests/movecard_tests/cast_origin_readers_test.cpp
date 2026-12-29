/** @file cast_origin_readers_test.cpp
 *  @brief CS4: cast origin readers and cast phase (23 cards): CS4: cast origin readers and cast phase (23 cards)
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
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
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
    {"exilecount", "Name:Test Exile Count\nManaCost:2 U\nTypes:Sorcery\n"
                   "A:SP$ Investigate | Num$ X\nSVar:X:Count$wasCastFromExile.3.1\n"},
    {"librarycount", "Name:Test Library Count\nManaCost:2 U\nTypes:Sorcery\n"
                     "A:SP$ Investigate | Num$ X\nSVar:X:Count$wasCastFromYourLibrary.3.1\n"},
    {"phasecount", "Name:Test Phase Count\nManaCost:2 U\nTypes:Sorcery\n"
                   "A:SP$ Investigate | Num$ X\nSVar:X:Count$IfCastInOwnMainPhase.4.2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Exile Count", "Test Library Count", "Test Phase Count"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 27; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class CastOriginReadersTest : public ::testing::Test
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
        server.library.addTokenScript("c_a_clue_draw", "Name:Clue Token\nManaCost:no cost\nTypes:Artifact Clue\n"
                                                       "Oracle:{2}, Sacrifice this artifact: Draw a card.\n");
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

    /// The named card in @p to: where it already is, else moved there.
    static Server_Card *take(Server_Player *player, const QString &name, const char *to)
    {
        for (Server_Card *card : zone(player, to)->getCards()) {
            if (card->getName() == name) {
                return card;
            }
        }
        return put(player, name, to);
    }

    /// Moves @p card from @p from to its owner's stack, as casting it does.
    static void castFrom(Server_Player *player, Server_Card *card, const char *from)
    {
        Server_CardZone *source = zone(player, from);
        CardToMove move;
        move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? source->getCards().indexOf(card) : card->getId());
        GameEventStorage ges;
        ASSERT_EQ(player->moveCard(ges, source, {&move}, zone(player, ZoneNames::STACK), 0, 0), Response::RespOk);
    }

    static int clues(Server_Player *player)
    {
        int n = 0;
        for (const Server_Card *card : zone(player, ZoneNames::TABLE)->getCards()) {
            n += card->getTokenScript() == QLatin1String("c_a_clue_draw") ? 1 : 0;
        }
        return n;
    }

    /// Casts the named spell from @p from and resolves it; returns the Clues it made (-1 when it did not resolve).
    int castAndResolve(const QString &name, const char *from)
    {
        Server_Card *card = take(players[0], name, from);
        if (!card) {
            return -1;
        }
        castFrom(players[0], card, from);
        Server_Card *spell = zone(players[0], ZoneNames::STACK)->getCards().last();
        GameEventStorage ges;
        return resolve(players[0], spell, ges) == Response::RespOk ? clues(players[0]) : -1;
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
};

TEST_F(CastOriginReadersTest, CountFromExileBranchesOnTheCastZone)
{
    startGame();
    EXPECT_EQ(castAndResolve("Test Exile Count", ZoneNames::EXILE), 3);
}

TEST_F(CastOriginReadersTest, CountFromExileIsTheElseBranchFromHand)
{
    startGame();
    EXPECT_EQ(castAndResolve("Test Exile Count", ZoneNames::HAND), 1);
}

TEST_F(CastOriginReadersTest, CountFromYourLibraryBranchesOnTheCastZone)
{
    startGame();
    EXPECT_EQ(castAndResolve("Test Library Count", ZoneNames::DECK), 3);
}

TEST_F(CastOriginReadersTest, CountFromYourLibraryIsTheElseBranchFromHand)
{
    startGame();
    EXPECT_EQ(castAndResolve("Test Library Count", ZoneNames::HAND), 1);
}

TEST_F(CastOriginReadersTest, CastPhaseReadsTheTurnAndPhaseAtTheCast)
{
    startGame();
    game->setActivePlayer(0);
    game->setActivePhase(3); // first main phase
    EXPECT_EQ(castAndResolve("Test Phase Count", ZoneNames::HAND), 4);
}

TEST_F(CastOriginReadersTest, CastPhaseSecondMainCounts)
{
    startGame();
    game->setActivePlayer(0);
    game->setActivePhase(9);
    EXPECT_EQ(castAndResolve("Test Phase Count", ZoneNames::HAND), 4);
}

TEST_F(CastOriginReadersTest, CastPhaseOutsideMainPhaseTakesTheElseBranch)
{
    startGame();
    game->setActivePlayer(0);
    game->setActivePhase(4); // beginning of combat
    EXPECT_EQ(castAndResolve("Test Phase Count", ZoneNames::HAND), 2);
}

TEST_F(CastOriginReadersTest, CastPhaseOnAnotherPlayersMainPhaseTakesTheElseBranch)
{
    startGame();
    game->setActivePlayer(1);
    game->setActivePhase(3);
    EXPECT_EQ(castAndResolve("Test Phase Count", ZoneNames::HAND), 2);
}

TEST_F(CastOriginReadersTest, CastPhaseFactIsRecordedUndoneAndCleared)
{
    startGame();
    game->setActivePlayer(0);
    game->setActivePhase(3);
    Server_Card *card = take(players[0], "Test Phase Count", ZoneNames::HAND);
    ASSERT_NE(card, nullptr);
    EXPECT_EQ(card->getCastInOwnMainPhase(), -1); // never cast
    castFrom(players[0], card, ZoneNames::HAND);
    EXPECT_EQ(card->getCastInOwnMainPhase(), 1);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], card, ges), Response::RespOk);
    EXPECT_EQ(clues(players[0]), 4);
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(clues(players[0]), 0);
    EXPECT_EQ(card->getCastInOwnMainPhase(), 1); // back on the stack, still cast in the main phase
    // Leaving the stack by hand clears the record, so a later cast starts fresh.
    CardToMove move;
    move.set_card_id(card->getId());
    GameEventStorage moveGes;
    ASSERT_EQ(players[0]->moveCard(moveGes, zone(players[0], ZoneNames::STACK), {&move},
                                   zone(players[0], ZoneNames::HAND), 0, 0),
              Response::RespOk);
    EXPECT_EQ(card->getCastInOwnMainPhase(), -1);
}

TEST_F(CastOriginReadersTest, ManualPlayWithAutomationOffDoesNotResolve)
{
    startGame(false, false);
    EXPECT_EQ(castAndResolve("Test Exile Count", ZoneNames::EXILE), -1);
    EXPECT_EQ(clues(players[0]), 0);
}

} // namespace
