/** @file diguntil_amount_player_test.cpp
 *  @brief DigUntil Amount$ expression and a targeted player's library. Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_gap_recorder.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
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

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).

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
    {"forest", "Name:Test Forest\nTypes:Basic Land Forest\n"},
    // Amount$ is the caster's creature count; the dug library is the one the spell targets.
    {"digplayer", "Name:Test Dig Player\nManaCost:2 U\nTypes:Sorcery\n"
                  "A:SP$ DigUntil | ValidTgts$ Player | Valid$ Card.Land | Amount$ X | FoundDestination$ Hand | "
                  "RevealedDestination$ Graveyard\nSVar:X:Count$Valid Creature.YouCtrl\n"},
    {"digtargeted", "Name:Test Dig Targeted\nManaCost:2 U\nTypes:Sorcery\n"
                    "A:SP$ TargetOnly | ValidTgts$ Player | SubAbility$ DBDig\n"
                    "SVar:DBDig:DB$ DigUntil | Defined$ Targeted | Valid$ Card.Land | Amount$ X | "
                    "FoundDestination$ Hand | RevealedDestination$ Graveyard\nSVar:X:Count$Valid Creature.YouCtrl\n"},
    {"digcontroller", "Name:Test Dig Controller\nManaCost:2 U\nTypes:Sorcery\n"
                      "A:SP$ ChangeZone | Origin$ Battlefield | Destination$ Exile | ValidTgts$ Creature | "
                      "SubAbility$ DBDig\n"
                      "SVar:DBDig:DB$ DigUntil | Defined$ TargetedController | Valid$ Card.Land | Amount$ X | "
                      "FoundDestination$ Hand | RevealedDestination$ Graveyard\nSVar:X:Count$Valid Creature.YouCtrl\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Dig Player", "Test Dig Targeted", "Test Dig Controller"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 12; ++i) {
        deck.addCard("Test Forest", "main");
    }
    for (int i = 0; i < 40; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class DiguntilAmountPlayerTest : public ::testing::Test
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

    void checkTargetedPlayer(const char *spellName);
};

static int countNamed(Server_CardZone *z, const char *name)
{
    int n = 0;
    for (Server_Card *c : z->getCards()) {
        n += c->getName() == name;
    }
    return n;
}

static int zoneSize(Server_Player *p, const char *z)
{
    return p->getZones().value(z)->getCards().size();
}

void DiguntilAmountPlayerTest::checkTargetedPlayer(const char *spellName)
{
    {
        startGame();
        for (int i = 0; i < 3; ++i) {
            put(players[0], "Test Bear");
        }
        Server_Card *spell = put(players[0], spellName, ZoneNames::STACK);
        ASSERT_NE(spell, nullptr);
        Command_CreateArrow arrow;
        arrow.set_start_player_id(players[0]->getPlayerId());
        arrow.set_start_zone(ZoneNames::STACK);
        arrow.set_start_card_id(spell->getId());
        arrow.set_target_player_id(players[1]->getPlayerId());
        ResponseContainer rc(0);
        GameEventStorage arrowGes;
        ASSERT_EQ(players[0]->cmdCreateArrow(arrow, rc, arrowGes), Response::RespOk);

        const int libBefore = zoneSize(players[1], ZoneNames::DECK);
        const int ownLibBefore = zoneSize(players[0], ZoneNames::DECK);
        const int handBefore = countNamed(zone(players[1], ZoneNames::HAND), "Test Forest");
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
        // X is the caster's three creatures: three lands go to the targeted player's hand.
        EXPECT_EQ(countNamed(zone(players[1], ZoneNames::HAND), "Test Forest"), handBefore + 3);
        EXPECT_EQ(zoneSize(players[0], ZoneNames::DECK), ownLibBefore); // the caster's library is untouched
        EXPECT_LT(zoneSize(players[1], ZoneNames::DECK), libBefore);

        GameEventStorage undoGes;
        ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
        EXPECT_EQ(zoneSize(players[1], ZoneNames::DECK), libBefore);
        EXPECT_EQ(countNamed(zone(players[1], ZoneNames::HAND), "Test Forest"), handBefore);
    }
}

TEST_F(DiguntilAmountPlayerTest, ValidTgtsPlayerWithComputedAmount)
{
    checkTargetedPlayer("Test Dig Player");
}

TEST_F(DiguntilAmountPlayerTest, DefinedTargetedWithComputedAmount)
{
    checkTargetedPlayer("Test Dig Targeted");
}

TEST_F(DiguntilAmountPlayerTest, ComputedAmountDigsTargetedControllersLibraryAndUndoes)
{
    startGame();
    for (int i = 0; i < 3; ++i) {
        put(players[0], "Test Bear");
    }
    Server_Card *victim = put(players[1], "Test Bear");
    Server_Card *spell = put(players[0], "Test Dig Controller", ZoneNames::STACK);
    ASSERT_NE(victim, nullptr);
    ASSERT_NE(spell, nullptr);
    Command_CreateArrow arrow;
    arrow.set_start_player_id(players[0]->getPlayerId());
    arrow.set_start_zone(ZoneNames::STACK);
    arrow.set_start_card_id(spell->getId());
    arrow.set_target_player_id(players[1]->getPlayerId());
    arrow.set_target_zone(ZoneNames::TABLE);
    arrow.set_target_card_id(victim->getId());
    ResponseContainer rc(0);
    GameEventStorage arrowGes;
    ASSERT_EQ(players[0]->cmdCreateArrow(arrow, rc, arrowGes), Response::RespOk);

    const int libBefore = zoneSize(players[1], ZoneNames::DECK);
    const int handBefore = countNamed(zone(players[1], ZoneNames::HAND), "Test Forest");
    const int ownHandBefore = countNamed(zone(players[0], ZoneNames::HAND), "Test Forest");
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(countNamed(zone(players[1], ZoneNames::HAND), "Test Forest"), handBefore + 3);
    EXPECT_EQ(countNamed(zone(players[0], ZoneNames::HAND), "Test Forest"), ownHandBefore);
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(zoneSize(players[1], ZoneNames::DECK), libBefore);
    EXPECT_EQ(countNamed(zone(players[1], ZoneNames::HAND), "Test Forest"), handBefore);
}

TEST_F(DiguntilAmountPlayerTest, TargetedPlayerSpellWithoutTargetRefusesAndChangesNothing)
{
    startGame();
    for (int i = 0; i < 3; ++i) {
        put(players[0], "Test Bear");
    }
    Server_Card *spell = put(players[0], "Test Dig Player", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const int libBefore = zoneSize(players[1], ZoneNames::DECK);
    const int ownLibBefore = zoneSize(players[0], ZoneNames::DECK);
    GameEventStorage ges;
    EXPECT_EQ(resolve(players[0], spell, ges), Response::RespContextError);
    int gaps = 0;
    for (const gaplog::GapRecord &gap : game->gapRecorder().snapshot().gaps) {
        if (gap.code == QLatin1String("refused:resolve") && gap.card == spell->getName()) {
            gaps += gap.count;
        }
    }
    EXPECT_EQ(gaps, 0) << "the player only has to draw the target (#4173)";
    EXPECT_EQ(zoneSize(players[1], ZoneNames::DECK), libBefore);
    EXPECT_EQ(zoneSize(players[0], ZoneNames::DECK), ownLibBefore);
}

} // namespace
