/** @file t8_175_noted_players_resolve_test.cpp
 *  @brief t8-175: Bookkeeping NoteCardsFor$ / ClearNotedCardsFor$ resolve as steps (undoable, nothing changes on a
 * refused resolve). Uses made-up scripts only.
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
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/commands.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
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
    // Notes the opponents under "Foes", then reads the note in the same chain.
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"noter",
     "Name:Test Noter\nManaCost:1 B\nTypes:Sorcery\n"
     "A:SP$ Bookkeeping | Defined$ Player.Opponent | NoteCards$ Self | NoteCardsFor$ Foes | SubAbility$ DBLose\n"
     "SVar:DBLose:DB$ LoseLife | Defined$ Player.NotedForFoes | LifeAmount$ 1\n"},
    {"clearer", "Name:Test Clearer\nManaCost:1 B\nTypes:Sorcery\n"
                "A:SP$ Bookkeeping | ClearNotedCardsFor$ Foes\n"},
    // Notes, then a later link that can't run is skipped: the note is still a step undo can take back.
    {"refuser", "Name:Test Refuser\nManaCost:1 B\nTypes:Sorcery\n"
                "A:SP$ Bookkeeping | Defined$ Player.Opponent | NoteCards$ Self | NoteCardsFor$ Foes | "
                "SubAbility$ DBBad\n"
                "SVar:DBBad:DB$ Bookkeeping | Defined$ TriggeredPlayer | NoteCards$ Self | NoteCardsFor$ Other\n"},
    // Two links note the same name, and a third clears it: undo has to take back all three steps.
    {"twice", "Name:Test Twice\nManaCost:1 B\nTypes:Sorcery\n"
              "A:SP$ Bookkeeping | Defined$ Player.Opponent | NoteCards$ Self | NoteCardsFor$ Foes | SubAbility$ DBMe\n"
              "SVar:DBMe:DB$ Bookkeeping | Defined$ You | NoteCards$ Self | NoteCardsFor$ Foes | SubAbility$ DBClear\n"
              "SVar:DBClear:DB$ Bookkeeping | ClearNotedCardsFor$ Foes | SubAbility$ DBAgain\n"
              "SVar:DBAgain:DB$ Bookkeeping | Defined$ Player.Opponent | NoteCards$ Self | NoteCardsFor$ Foes\n"},
    // The noted players narrowed by the form's base: Opponent.NotedForEveryone keeps the caster out.
    {"base_reader", "Name:Test Base Reader\nManaCost:1 B\nTypes:Sorcery\n"
                    "A:SP$ Bookkeeping | Defined$ Player | NoteCards$ Self | NoteCardsFor$ Everyone | "
                    "SubAbility$ DBLose\n"
                    "SVar:DBLose:DB$ LoseLife | Defined$ Opponent.NotedForEveryone | LifeAmount$ 1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Noter", "Test Clearer", "Test Base Reader", "Test Refuser", "Test Twice"}) {
        for (int i = 0; i < 3; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class NotedPlayersResolveTest : public ::testing::Test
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

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    QSet<int> noted(const QString &name) const
    {
        return game->notedPlayers(name);
    }
};

} // namespace

TEST_F(NotedPlayersResolveTest, NoteStepRecordsTheOpponentsLaterLinkReadsThemAndUndoForgets)
{
    startGame();
    const int life1 = players[1]->getLifeTotal();
    const int life0 = players[0]->getLifeTotal();
    Server_Card *spell = put(players[0], "Test Noter", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(noted("Foes"), (QSet<int>{players[1]->getPlayerId(), players[2]->getPlayerId()}));
    EXPECT_EQ(players[1]->getLifeTotal(), life1 - 1) << "the same chain reads the players it noted";
    EXPECT_EQ(players[0]->getLifeTotal(), life0);

    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_TRUE(noted("Foes").isEmpty()) << "undo restores the notes";
}

TEST_F(NotedPlayersResolveTest, ClearStepDropsTheNameAndUndoBringsItBack)
{
    startGame();
    game->notePlayer("Foes", players[1]->getPlayerId());
    Server_Card *spell = put(players[0], "Test Clearer", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_TRUE(noted("Foes").isEmpty());
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_EQ(noted("Foes"), QSet<int>{players[1]->getPlayerId()});
}

TEST_F(NotedPlayersResolveTest, NotedForHonoursTheBase)
{
    startGame();
    const auto lifeOf = [&](int i) { return players[i]->getLifeTotal(); };
    const int before[3] = {lifeOf(0), lifeOf(1), lifeOf(2)};
    Server_Card *spell = put(players[0], "Test Base Reader", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(lifeOf(0), before[0]) << "Opponent.NotedFor leaves the caster out although the caster is noted";
    EXPECT_EQ(lifeOf(1), before[1] - 1);
    EXPECT_EQ(lifeOf(2), before[2] - 1);
}

TEST_F(NotedPlayersResolveTest, ANoteBeforeASkippedLinkIsAStepUndoTakesBack)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Refuser", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_TRUE(noted("Other").isEmpty()) << "the skipped link notes nobody";
    EXPECT_FALSE(noted("Foes").isEmpty());
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_TRUE(noted("Foes").isEmpty()) << "the note was a step: undo restores the game's notes";
}

TEST_F(NotedPlayersResolveTest, UndoTakesBackSeveralStepsOfOneNameInOneResolve)
{
    startGame();
    game->notePlayer("Foes", players[0]->getPlayerId());
    Server_Card *spell = put(players[0], "Test Twice", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(noted("Foes"), (QSet<int>{players[1]->getPlayerId(), players[2]->getPlayerId()}));
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_EQ(noted("Foes"), QSet<int>{players[0]->getPlayerId()}) << "undo restores the set from before the resolve";
}
