/** @file cast_permission_source_test.cpp
 *  @brief CS7: permission used by a cast (27 cards): CS7: permission used by a cast (27 cards)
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
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    // Each yard lets its owner play any card from the graveyard, and watches for plays through its own permission.
    {"yard_a", "Name:Test Yard A\nManaCost:2\nTypes:Artifact\n"
               "S:Mode$ Continuous | Affected$ Card.YouOwn | AffectedZone$ Graveyard | MayPlay$ True\n"
               "T:Mode$ SpellCast | ValidCard$ Card.CastSa Spell.MayPlaySource | Execute$ DBGrow | Static$ True | "
               "TriggerZones$ Battlefield\n"
               "T:Mode$ LandPlayed | ValidCard$ Land | ValidSA$ SpellAbility.MayPlaySource | TriggerZones$ "
               "Battlefield | Execute$ DBGrow\n"
               "SVar:DBGrow:DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ 1\n"},
    {"yard_b", "Name:Test Yard B\nManaCost:2\nTypes:Artifact\n"
               "S:Mode$ Continuous | Affected$ Card.YouOwn | AffectedZone$ Graveyard | MayPlay$ True\n"
               "T:Mode$ SpellCast | ValidCard$ Card.CastSa Spell.MayPlaySource | Execute$ DBGrow | Static$ True | "
               "TriggerZones$ Battlefield\n"
               "T:Mode$ LandPlayed | ValidCard$ Land | ValidSA$ SpellAbility.MayPlaySource | TriggerZones$ "
               "Battlefield | Execute$ DBGrow\n"
               "SVar:DBGrow:DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ 1\n"},
    // A yard whose land watcher names another ValidSA$: it stays manual and never offers.
    {"other_sa", "Name:Test Other SA\nManaCost:2\nTypes:Artifact\n"
                 "T:Mode$ LandPlayed | ValidCard$ Land | ValidSA$ SpellAbility.Foo | TriggerZones$ Battlefield | "
                 "Execute$ DBGrow\n"
                 "SVar:DBGrow:DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ 1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    const char *names[] = {"Test Bear", "Forest", "Test Yard A", "Test Yard B", "Test Other SA"};
    for (int i = 0; i < 30; ++i) {
        deck.addCard(names[i < 10 ? 0 : i < 20 ? 1 : 2 + (i - 20) % 3], "main");
    }
    return deck.writeToString_Native().toStdString();
}

class CastPermissionSourceTest : public ::testing::Test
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

    ResponseContainer commandRc{0};

    Response::ResponseCode moveCmd(Server_Player *player, Server_Card *card, const char *from, const char *to)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(from);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(to);
        cmd->set_x(0);
        cmd->set_y(0);
        GameEventStorage ges;
        const Response::ResponseCode response = player->processGameCommand(command, commandRc, ges);
        ges.sendToGame(game);
        return response;
    }

    static int counters(const Server_Card *card)
    {
        int total = 0;
        for (int n : card->getCounters()) {
            total += n;
        }
        return total;
    }

    static int offers(Server_Player *player)
    {
        int n = 0;
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            n += card->isOfferedTrigger() ? 1 : 0;
        }
        return n;
    }
};

TEST_F(CastPermissionSourceTest, SoleSourceAnswersYesAndAHandCastNo)
{
    startGame();
    Server_Card *yard = put(players[0], "Test Yard A");
    Server_Card *graveBear = put(players[0], "Test Bear", ZoneNames::GRAVE);
    Server_Card *handBear = put(players[0], "Test Bear", ZoneNames::HAND);
    ASSERT_NE(yard, nullptr);
    ASSERT_NE(graveBear, nullptr);
    ASSERT_NE(handBear, nullptr);
    ASSERT_EQ(moveCmd(players[0], handBear, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    EXPECT_EQ(counters(yard), 0) << "a hand cast has no permission source";
    ASSERT_EQ(moveCmd(players[0], graveBear, ZoneNames::GRAVE, ZoneNames::STACK), Response::RespOk);
    EXPECT_EQ(counters(yard), 1);
}

TEST_F(CastPermissionSourceTest, TwoSourcesAreUnknownAndOfferNothing)
{
    startGame();
    Server_Card *a = put(players[0], "Test Yard A");
    Server_Card *b = put(players[0], "Test Yard B");
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::GRAVE);
    ASSERT_NE(a, nullptr);
    ASSERT_NE(b, nullptr);
    ASSERT_NE(bear, nullptr);
    ASSERT_EQ(moveCmd(players[0], bear, ZoneNames::GRAVE, ZoneNames::STACK), Response::RespOk);
    EXPECT_EQ(counters(a), 0);
    EXPECT_EQ(counters(b), 0);
    EXPECT_EQ(offers(players[0]), 0) << "the player picks the permission; the server does not guess";
}

TEST_F(CastPermissionSourceTest, MovingTheSpellBackClearsTheRecord)
{
    startGame();
    Server_Card *yard = put(players[0], "Test Yard A");
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::GRAVE);
    ASSERT_NE(yard, nullptr);
    ASSERT_NE(bear, nullptr);
    ASSERT_EQ(moveCmd(players[0], bear, ZoneNames::GRAVE, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(counters(yard), 1);
    ASSERT_EQ(moveCmd(players[0], bear, ZoneNames::STACK, ZoneNames::HAND), Response::RespOk);
    Server_Card *again = zone(players[0], ZoneNames::HAND)->getCard(bear->getId());
    ASSERT_NE(again, nullptr);
    ASSERT_EQ(moveCmd(players[0], again, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    EXPECT_EQ(counters(yard), 1) << "cast from hand this time: not through the yard";
}

TEST_F(CastPermissionSourceTest, LandPlayedThroughThePermissionOffers)
{
    startGame();
    put(players[0], "Test Yard A");
    Server_Card *land = put(players[0], "Forest", ZoneNames::GRAVE);
    ASSERT_NE(land, nullptr);
    ASSERT_EQ(moveCmd(players[0], land, ZoneNames::GRAVE, ZoneNames::TABLE), Response::RespOk);
    EXPECT_EQ(offers(players[0]), 1);
}

TEST_F(CastPermissionSourceTest, LandPlayedFromHandIsNotThroughAPermission)
{
    startGame();
    put(players[0], "Test Yard A");
    Server_Card *land = put(players[0], "Forest", ZoneNames::HAND);
    ASSERT_NE(land, nullptr);
    ASSERT_EQ(moveCmd(players[0], land, ZoneNames::HAND, ZoneNames::TABLE), Response::RespOk);
    EXPECT_EQ(offers(players[0]), 0);
}

TEST_F(CastPermissionSourceTest, LandWithTwoPermissionsOffersNothing)
{
    startGame();
    put(players[0], "Test Yard A");
    put(players[0], "Test Yard B");
    Server_Card *land = put(players[0], "Forest", ZoneNames::GRAVE);
    ASSERT_NE(land, nullptr);
    ASSERT_EQ(moveCmd(players[0], land, ZoneNames::GRAVE, ZoneNames::TABLE), Response::RespOk);
    EXPECT_EQ(offers(players[0]), 0);
}

TEST_F(CastPermissionSourceTest, OtherValidSaOnALandWatcherStaysManual)
{
    startGame();
    put(players[0], "Test Yard A");
    put(players[0], "Test Other SA");
    Server_Card *land = put(players[0], "Forest", ZoneNames::GRAVE);
    ASSERT_NE(land, nullptr);
    ASSERT_EQ(moveCmd(players[0], land, ZoneNames::GRAVE, ZoneNames::TABLE), Response::RespOk);
    EXPECT_EQ(offers(players[0]), 1) << "only the yard's own watcher";
}

TEST_F(CastPermissionSourceTest, AutomationOffRecordsNothing)
{
    startGame(false, false);
    Server_Card *yard = put(players[0], "Test Yard A");
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::GRAVE);
    Server_Card *land = put(players[0], "Forest", ZoneNames::GRAVE);
    ASSERT_NE(yard, nullptr);
    ASSERT_EQ(moveCmd(players[0], bear, ZoneNames::GRAVE, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(moveCmd(players[0], land, ZoneNames::GRAVE, ZoneNames::TABLE), Response::RespOk);
    EXPECT_EQ(counters(yard), 0);
    EXPECT_EQ(offers(players[0]), 0);
}

} // namespace
