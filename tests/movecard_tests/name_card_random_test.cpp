/** @file name_card_random_test.cpp
 *  @brief Q3c: NameCard at random, mana-value name filters, conjure the chosen name (27 cards): Q3c: NameCard at
 * random, mana-value name filters, conjure the chosen name (27 cards) Uses made-up scripts only.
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
#include <libcockatrice/protocol/pb/event_game_say.pb.h>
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
    {"ogre", "Name:Test Ogre\nManaCost:2 R\nTypes:Creature Ogre\nPT:3/3\n"},
    {"rock", "Name:Test Rock\nManaCost:3\nTypes:Artifact\n"},
    {"lister",
     "Name:Test Lister\nManaCost:G\nTypes:Sorcery\n"
     "A:SP$ NameCard | Defined$ You | AtRandom$ True | ChooseFromList$ Test Ogre,Test Rock | SubAbility$ DBM\n"
     "SVar:DBM:DB$ MakeCard | Name$ ChosenName | Conjure$ True | Zone$ Library | SubAbility$ DBC\n"
     "SVar:DBC:DB$ Cleanup | ClearNamedCard$ True\n"},
    {"filter", "Name:Test Filter\nManaCost:G\nTypes:Sorcery\n"
               "A:SP$ NameCard | Defined$ You | AtRandom$ True | ValidCards$ Creature.cmcEQX | SubAbility$ DBM\n"
               "SVar:DBM:DB$ MakeCard | Name$ ChosenName | Conjure$ True | Zone$ Library | SubAbility$ DBC\n"
               "SVar:DBC:DB$ Cleanup | ClearNamedCard$ True\n"
               "SVar:X:Count$Valid Creature.YouCtrl\n"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Test Lister", "main");
    deck.addCard("Test Filter", "main");
    for (int i = 0; i < 28; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class NameCardRandomTest : public ::testing::Test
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
};

static QStringList libraryNames(Server_Player *player)
{
    QStringList names;
    for (const Server_Card *card : player->getZones().value(ZoneNames::DECK)->getCards()) {
        names.append(card->getName());
    }
    return names;
}

static QString saidText(const GameEventStorage &ges)
{
    QString all;
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_GameSay::ext)) {
            all += QString::fromStdString(event.GetExtension(Event_GameSay::ext).message()) + "\n";
        }
    }
    return all;
}

TEST_F(NameCardRandomTest, ARandomNameFromAListIsConjuredLoggedAndUndone)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *spell = put(p, "Test Lister", ZoneNames::STACK);
    const QStringList before = libraryNames(p);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    const QStringList after = libraryNames(p);
    ASSERT_EQ(int(after.size()), int(before.size()) + 1);
    const QString conjured = after.last() == "Test Ogre" || after.last() == "Test Rock" ? after.last() : after.first();
    EXPECT_TRUE(conjured == "Test Ogre" || conjured == "Test Rock") << conjured.toStdString();
    EXPECT_TRUE(saidText(ges).contains(conjured)) << saidText(ges).toStdString();
    EXPECT_EQ(undoResolve(p, ges), Response::RespOk);
    EXPECT_EQ(libraryNames(p), before);
}

TEST_F(NameCardRandomTest, AManaValueFilterReadsXFromTheBoardAtPlanTime)
{
    startGame();
    Server_Player *p = players[0];
    put(p, "Test Bear");
    put(p, "Test Bear");
    put(p, "Test Bear"); // X = 3 creatures: the only mana value 3 creature face is the ogre
    Server_Card *spell = put(p, "Test Filter", ZoneNames::STACK);
    const QStringList before = libraryNames(p);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    QStringList added = libraryNames(p);
    ASSERT_EQ(int(added.size()), int(before.size()) + 1);
    int ogres = 0;
    for (const QString &name : added) {
        ogres += name == "Test Ogre";
    }
    EXPECT_EQ(ogres, 1);
    EXPECT_TRUE(saidText(ges).contains("Test Ogre")) << saidText(ges).toStdString();
    EXPECT_EQ(undoResolve(p, ges), Response::RespOk);
    EXPECT_EQ(libraryNames(p), before);
}

TEST_F(NameCardRandomTest, AFilterNoFaceMatchesChangesNothing)
{
    startGame();
    Server_Player *p = players[0];
    put(p, "Test Bear"); // X = 1: no creature face has mana value 1
    Server_Card *spell = put(p, "Test Filter", ZoneNames::STACK);
    const QStringList before = libraryNames(p);
    GameEventStorage ges;
    resolve(p, spell, ges);
    EXPECT_EQ(libraryNames(p), before);
}

TEST_F(NameCardRandomTest, AutomationOffMakesNothing)
{
    startGame(false, false);
    Server_Player *p = players[0];
    Server_Card *spell = put(p, "Test Lister", ZoneNames::STACK);
    const QStringList before = libraryNames(p);
    GameEventStorage ges;
    resolve(p, spell, ges);
    EXPECT_EQ(libraryNames(p), before);
}

} // namespace
