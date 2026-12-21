/** @file t6_repl_count_events_test.cpp
 *  @brief T6-REPL-COUNT-EVENTS: amount-modifier replacement leftovers a second pass reads. This one covers the
 *         Mill replacements (Bruvac the Grandiloquent, The Water Crystal). Uses made-up scripts only.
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
#include <libcockatrice/protocol/pb/game_commands.pb.h>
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
    // Bruvac the Grandiloquent: an opponent mills twice as many cards.
    {"millDoubler", "Name:Test Mill Doubler\nManaCost:2 U\nTypes:Legendary Creature Human Advisor\nPT:1/4\n"
                    "R:Event$ Mill | ActiveZones$ Battlefield | ValidPlayer$ Player.Opponent | ReplaceWith$ MillTwice | "
                    "Description$ x\n"
                    "SVar:MillTwice:DB$ ReplaceEffect | VarName$ Number | VarValue$ X\nSVar:X:ReplaceCount$Number/Twice\n"},
    // The Water Crystal: an opponent mills that many cards plus four.
    {"millPlusFour", "Name:Test Mill Plus Four\nManaCost:2 U U\nTypes:Legendary Artifact\n"
                     "R:Event$ Mill | ActiveZones$ Battlefield | ValidPlayer$ Player.Opponent | ReplaceWith$ MillPlus4 "
                     "| Description$ x\n"
                     "SVar:MillPlus4:DB$ ReplaceEffect | VarName$ Number | VarValue$ X\n"
                     "SVar:X:ReplaceCount$Number/Plus.4\n"},
    // A doubler about its holder's own mill.
    {"ownMillDoubler", "Name:Test Own Mill Doubler\nManaCost:U\nTypes:Enchantment\n"
                       "R:Event$ Mill | ActiveZones$ Battlefield | ValidPlayer$ You | ReplaceWith$ MillTwice | "
                       "Description$ x\n"
                       "SVar:MillTwice:DB$ ReplaceEffect | VarName$ Number | VarValue$ X\n"
                       "SVar:X:ReplaceCount$Number/Twice\n"},
    {"millThree", "Name:Test Mill Three\nManaCost:2 U\nTypes:Sorcery\n"
                  "A:SP$ Mill | Defined$ Player.Opponent | NumCards$ 3\n"},
    {"millSelf", "Name:Test Mill Self\nManaCost:2 U\nTypes:Sorcery\nA:SP$ Mill | Defined$ You | NumCards$ 3\n"},
    // Plague Drone: an opponent's life gain becomes that much life loss.
    {"gainHater", "Name:Test Gain Hater\nManaCost:3 B\nTypes:Creature Demon\nPT:3/3\n"
                  "R:Event$ GainLife | ActiveZones$ Battlefield | ValidPlayer$ Opponent | ReplaceWith$ RLoseLife | "
                  "Description$ x\n"
                  "SVar:RLoseLife:DB$ LoseLife | LifeAmount$ X | Defined$ ReplacedPlayer\n"
                  "SVar:X:ReplaceCount$LifeGained\n"},
    {"gainThree", "Name:Test Gain Three\nManaCost:1 W\nTypes:Sorcery\nA:SP$ GainLife | Defined$ You | LifeAmount$ 3\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Mill Doubler", "Test Mill Plus Four", "Test Own Mill Doubler", "Test Mill Three",
                             "Test Mill Self", "Test Gain Hater", "Test Gain Three"}) {
        for (int i = 0; i < 3; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T6ReplCountEventsTest : public ::testing::Test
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

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    static int zoneSize(Server_Player *player, const char *zoneName)
    {
        return zone(player, zoneName)->getCards().size();
    }

    void table(Server_Player *player, const char *name, int copies = 1)
    {
        for (int i = 0; i < copies; ++i) {
            put(player, name, ZoneNames::TABLE);
        }
    }

    Response::ResponseCode run(Server_Player *caster, const char *name, GameEventStorage &ges)
    {
        return resolve(caster, put(caster, name, ZoneNames::STACK), ges);
    }
};

TEST_F(T6ReplCountEventsTest, AnOpponentsMillIsDoubled)
{
    startGame();
    table(players[0], "Test Mill Doubler");
    // Player A casts it: its opponents (B and C) mill. B is the holder's own mill (not doubled), C an opponent's.
    GameEventStorage ges;
    ASSERT_EQ(run(players[0], "Test Mill Three", ges), Response::RespOk);
    EXPECT_EQ(zoneSize(players[0], ZoneNames::GRAVE), 1); // the resolved spell only
    EXPECT_EQ(zoneSize(players[1], ZoneNames::GRAVE), 6); // 3 * 2: B is an opponent of the holder too
    EXPECT_EQ(zoneSize(players[2], ZoneNames::GRAVE), 6); // 3 * 2
    // The holder's own mill is not an opponent's.
    const int holderBefore = zoneSize(players[0], ZoneNames::GRAVE);
    GameEventStorage own;
    ASSERT_EQ(run(players[0], "Test Mill Self", own), Response::RespOk);
    EXPECT_EQ(zoneSize(players[0], ZoneNames::GRAVE), holderBefore + 3 + 1); // the mill plus the spell
}

TEST_F(T6ReplCountEventsTest, AnOpponentsMillGetsFourMore)
{
    startGame();
    table(players[0], "Test Mill Plus Four");
    GameEventStorage ges;
    ASSERT_EQ(run(players[0], "Test Mill Three", ges), Response::RespOk);
    EXPECT_EQ(zoneSize(players[1], ZoneNames::GRAVE), 3 + 4); // both are opponents of the holder
    EXPECT_EQ(zoneSize(players[2], ZoneNames::GRAVE), 3 + 4);
}

TEST_F(T6ReplCountEventsTest, AYouLineIsTheHoldersOwnMill)
{
    startGame();
    table(players[0], "Test Own Mill Doubler");
    const int holderBefore = zoneSize(players[0], ZoneNames::GRAVE);
    GameEventStorage own;
    ASSERT_EQ(run(players[0], "Test Mill Self", own), Response::RespOk);
    EXPECT_EQ(zoneSize(players[0], ZoneNames::GRAVE), holderBefore + 6 + 1); // 3 * 2 plus the spell
    // An opponent's mill is not the holder's, so only the holder's mill doubles.
    GameEventStorage other;
    ASSERT_EQ(run(players[1], "Test Mill Three", other), Response::RespOk);
    EXPECT_EQ(zoneSize(players[0], ZoneNames::GRAVE), holderBefore + 6 + 1 + 6);
    EXPECT_EQ(zoneSize(players[2], ZoneNames::GRAVE), 3);
}

TEST_F(T6ReplCountEventsTest, AMillWithReplacementsIsUndoneAsOneUnit)
{
    startGame();
    table(players[0], "Test Mill Doubler");
    GameEventStorage ges;
    ASSERT_EQ(run(players[0], "Test Mill Three", ges), Response::RespOk);
    EXPECT_EQ(zoneSize(players[2], ZoneNames::GRAVE), 6);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(zoneSize(players[2], ZoneNames::GRAVE), 0);
    EXPECT_EQ(zoneSize(players[1], ZoneNames::GRAVE), 0);
}

TEST_F(T6ReplCountEventsTest, AnOpponentsGainBecomesThatMuchLoss)
{
    startGame();
    table(players[0], "Test Gain Hater");
    GameEventStorage ges;
    ASSERT_EQ(run(players[1], "Test Gain Three", ges), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 37); // no gain: 3 life lost instead
    // The holder's own gain is not an opponent's.
    GameEventStorage own;
    ASSERT_EQ(run(players[0], "Test Gain Three", own), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 43);
}

} // namespace
