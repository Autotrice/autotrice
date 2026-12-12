/** @file cda_condition_test.cpp
 *  @brief CDA-CONDITION: a characteristic-defining static (`CharacteristicDefining$ True | SetPower$ ... |
 *         Condition$ ...`) reads the same `StaticCondition` gate an additive or Set static does, so cards
 *         that switch base P/T by whose turn it is (or another board fact) stay automated.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_pt_statics.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QProcessEnvironment>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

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

// Angry Mob: `CharacteristicDefining$ True | SetPower$ X | SetToughness$ X | Condition$ PlayerTurn` paired with
// a second CDA line of `SetPower$ 2 | SetToughness$ 2 | Condition$ NotPlayerTurn` (CR 613.3f): exactly one
// applies, by whose turn it is.
const char *kAngryMob = "Name:Angry Mob\nManaCost:2 W W\nTypes:Creature Human\nPT:2+*/2+*\n"
                        "S:Mode$ Continuous | CharacteristicDefining$ True | SetPower$ X | SetToughness$ X | "
                        "Condition$ PlayerTurn\n"
                        "SVar:X:Count$Valid Swamp.OppCtrl/Plus.2\n"
                        "S:Mode$ Continuous | CharacteristicDefining$ True | SetPower$ 2 | SetToughness$ 2 | "
                        "Condition$ NotPlayerTurn\n";

// A single CDA line gated by Metalcraft, with no complementary line: below the threshold the printed `*/*`
// restores (the server has nothing else to show).
const char *kMetalcraftCda = "Name:Metalcraft Giant\nManaCost:3\nTypes:Artifact Creature Giant\nPT:*/*\n"
                             "S:Mode$ Continuous | CharacteristicDefining$ True | SetPower$ 4 | SetToughness$ 4 | "
                             "Condition$ Metalcraft\n";

const char *kArtifact = "Name:Test Artifact\nManaCost:1\nTypes:Artifact\n";
const char *kSwamp = "Name:Test Swamp\nTypes:Basic Land Swamp\n";

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
        {"Angry Mob", "Metalcraft Giant", "Test Artifact", "Test Artifact", "Test Artifact", "Test Swamp"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class CdaConditionTest : public ::testing::Test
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
        server.library.addScript("angry_mob", kAngryMob);
        server.library.addScript("metalcraft_giant", kMetalcraftCda);
        server.library.addScript("artifact", kArtifact);
        server.library.addScript("swamp", kSwamp);
        server.library.addScript("forest", "Name:Forest\nTypes:Basic Land Forest\n");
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
    }

    static Server_Card *put(Server_Player *player, const QString &name, const char *to)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *dest = player->getZones().value(to);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                const QList<Server_Card *> before = dest->getCards();
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, dest, 0, 0), Response::RespOk);
                for (Server_Card *moved : dest->getCards()) {
                    if (!before.contains(moved)) {
                        return moved;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    void recompute()
    {
        GameEventStorage ges;
        game->recomputeStatics(ges);
    }
};

TEST_F(CdaConditionTest, PlayerTurnSwitchesCdaBasePt)
{
    startGame();
    Server_Card *mob = put(players[0], "Angry Mob", ZoneNames::TABLE);
    ASSERT_NE(mob, nullptr);
    ASSERT_NE(put(players[1], "Test Swamp", ZoneNames::TABLE), nullptr);

    game->setActivePlayer(players[0]->getPlayerId());
    recompute();
    EXPECT_EQ(mob->getPT(), "3/3"); // PlayerTurn: X is one opponent Swamp plus 2

    game->setActivePlayer(players[1]->getPlayerId());
    recompute();
    EXPECT_EQ(mob->getPT(), "2/2"); // NotPlayerTurn: the flat 2/2 line, whatever X would be
}

TEST_F(CdaConditionTest, UnmetGateWithNoFallbackLineRestoresPrinted)
{
    startGame();
    Server_Card *giant = put(players[0], "Metalcraft Giant", ZoneNames::TABLE);
    ASSERT_NE(giant, nullptr);
    recompute();
    EXPECT_EQ(giant->getPT(), QString()); // below Metalcraft: no CDA applies, printed */* stands

    for (const char *name : {"Test Artifact", "Test Artifact", "Test Artifact"}) {
        ASSERT_NE(put(players[0], name, ZoneNames::TABLE), nullptr);
    }
    recompute();
    EXPECT_EQ(giant->getPT(), "4/4"); // Metalcraft: 3+ artifacts, the gated CDA sets 4/4
}

} // namespace
