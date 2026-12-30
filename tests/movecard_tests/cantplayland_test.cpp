/** @file cantplayland_test.cpp
 *  @brief CantPlayLand statics: CantPlayLand statics
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_play_permissions.h"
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
#include <libcockatrice/protocol/pb/serverinfo_playerproperties.pb.h>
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
    void sendProtocolItem(const GameEventContainer &container) override
    {
        for (const GameEvent &event : container.event_list()) {
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                notices.append(event.GetExtension(Event_GameLogNotice::ext).notice_type());
            }
        }
    }
    QList<int> notices;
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
    {"lock", "Name:Test Lock\nManaCost:1\nTypes:Enchantment\nS:Mode$ CantPlayLand | Player$ You | Description$ x\n"},
    {"allock", "Name:Test All Lock\nManaCost:1\nTypes:Enchantment\nS:Mode$ CantPlayLand | Description$ x\n"},
    {"opplock", "Name:Test Opp Lock\nManaCost:1\nTypes:Enchantment\nS:Mode$ CantPlayLand | Player$ Opponent\n"},
    {"named", "Name:Test Named\nManaCost:1\nTypes:Enchantment\nS:Mode$ CantPlayLand | ValidCard$ Card.NamedCard\n"},
    {"fast", "Name:Test Fast\nManaCost:1\nTypes:Enchantment\n"
             "S:Mode$ Continuous | Affected$ You | AdjustLandPlays$ Unlimited\n"},
    {"forest", "Name:Test Forest\nTypes:Basic Land Forest\n"},
    {"market", "Name:Test Market\nManaCost:1\nTypes:Enchantment\n"
               "S:Mode$ CantPlayLand | ValidCard$ Land.nonBasic+sharesNameWith NonToken | Description$ x\n"},
    {"wonder", "Name:Test Wonder\nTypes:Land\n"},
    {"gated", "Name:Test Gated\nManaCost:1\nTypes:Enchantment\n"
              "S:Mode$ CantPlayLand | IsPresent$ Land | PresentCompare$ GE2 | Description$ x\n"},
    {"originlock", "Name:Test Origin Lock\nManaCost:1\nTypes:Enchantment\n"
                   "S:Mode$ CantPlayLand | Player$ You | Origin$ Graveyard\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 25; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (const char *name :
         {"Test Lock", "Test All Lock", "Test Opp Lock", "Test Named", "Test Fast", "Test Gated", "Test Origin Lock",
          "Test Forest", "Test Forest", "Test Market", "Test Wonder", "Test Wonder", "Test Wonder"}) {
        deck.addCard(name, "main");
    }
    return deck.writeToString_Native().toStdString();
}

class CantplaylandTest : public ::testing::Test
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

    /// A manual Command_MoveCard hand -> battlefield through the command path, as a client sends it: the land is judged
    /// by finishManualPlay after it has moved.
    Response::ResponseCode playLand(Server_Player *player, Server_Card *card)
    {
        GameCommand command;
        auto *move = command.MutableExtension(Command_MoveCard::ext);
        move->set_start_player_id(player->getPlayerId());
        move->set_start_zone(ZoneNames::HAND);
        move->set_target_player_id(player->getPlayerId());
        move->set_target_zone(ZoneNames::TABLE);
        move->set_x(0);
        move->set_y(0);
        move->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        const auto response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    int limitNotices(int playerIndex) const
    {
        return int(uis[playerIndex]->notices.count(Event_GameLogNotice::LAND_PLAY_LIMIT));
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

TEST_F(CantplaylandTest, YouLockStopsOnlyItsController)
{
    startGame();
    const int me = players[0]->getPlayerId();
    const int them = players[1]->getPlayerId();
    EXPECT_EQ(serverrules::maxLandPlays(game, me), 1);
    Server_Card *lock = put(players[0], "Test Lock");
    ASSERT_NE(lock, nullptr);
    EXPECT_EQ(serverrules::maxLandPlays(game, me), 0);
    EXPECT_EQ(serverrules::maxLandPlays(game, them), 1);

    ServerInfo_PlayerProperties props; // the play state the client is sent
    players[0]->getProperties(props, false);
    EXPECT_EQ(props.play_state().max_land_plays(), 0);

    // The lock leaving ends it.
    GameEventStorage ges;
    CardToMove move;
    move.set_card_id(lock->getId());
    ASSERT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::TABLE), {&move}, zone(players[0], ZoneNames::GRAVE),
                                   0, 0),
              Response::RespOk);
    EXPECT_EQ(serverrules::maxLandPlays(game, me), 1);
}

TEST_F(CantplaylandTest, PlayersAndOpponentWords)
{
    startGame();
    const int me = players[0]->getPlayerId();
    const int them = players[1]->getPlayerId();
    put(players[0], "Test Opp Lock");
    EXPECT_EQ(serverrules::maxLandPlays(game, me), 1);
    EXPECT_EQ(serverrules::maxLandPlays(game, them), 0);
    put(players[1], "Test All Lock");
    EXPECT_EQ(serverrules::maxLandPlays(game, me), 0);
    EXPECT_EQ(serverrules::maxLandPlays(game, them), 0);
}

TEST_F(CantplaylandTest, ForbidBeatsUnlimitedPlays)
{
    startGame();
    const int me = players[0]->getPlayerId();
    put(players[0], "Test Fast");
    EXPECT_EQ(serverrules::maxLandPlays(game, me), serverrules::kUnlimitedLandPlays);
    put(players[1], "Test All Lock");
    EXPECT_EQ(serverrules::maxLandPlays(game, me), 0);
}

TEST_F(CantplaylandTest, OriginAppliesOnlyToItsZone)
{
    startGame();
    const int me = players[0]->getPlayerId();
    put(players[0], "Test Origin Lock");
    // The zone a land is played from reaches the count as a Forge zone word ("Graveyard", not the ZoneNames "grave").
    EXPECT_EQ(serverrules::maxLandPlays(game, me, QStringLiteral("Graveyard")), 0);
    EXPECT_EQ(serverrules::maxLandPlays(game, me, QStringLiteral("Hand")), 1);
    EXPECT_EQ(serverrules::maxLandPlays(game, me), 1); // an unknown zone does not apply it
}

TEST_F(CantplaylandTest, NamedFormStaysManualAndChangesNothing)
{
    startGame();
    put(players[0], "Test Named");
    EXPECT_EQ(serverrules::maxLandPlays(game, players[0]->getPlayerId()), 1);
}

TEST_F(CantplaylandTest, PlayedLandSharingANameWithAPermanentIsForbidden)
{
    startGame();
    const int me = players[0]->getPlayerId();
    ASSERT_NE(put(players[0], "Test Market"), nullptr);
    ASSERT_NE(put(players[1], "Test Wonder"), nullptr); // a nontoken permanent named Test Wonder
    Server_Card *sameName = put(players[0], "Test Wonder", ZoneNames::HAND);
    Server_Card *forest = put(players[0], "Test Forest", ZoneNames::HAND);
    ASSERT_NE(sameName, nullptr);
    ASSERT_NE(forest, nullptr);
    EXPECT_EQ(serverrules::maxLandPlays(game, me, QStringLiteral("Hand"), sameName), 0);
    EXPECT_EQ(serverrules::maxLandPlays(game, me, QStringLiteral("Hand"), forest), 1);
    EXPECT_EQ(serverrules::maxLandPlays(game, me), 1); // no land to judge: nothing is forbidden
    // A real play: the land is judged after it moved, and is flagged only because another permanent has its name.
    ASSERT_EQ(playLand(players[0], sameName), Response::RespOk);
    EXPECT_EQ(limitNotices(0), 1);
}

TEST_F(CantplaylandTest, SharedNameLandIsAllowedWhenNoPermanentHasItsName)
{
    startGame();
    const int me = players[0]->getPlayerId();
    ASSERT_NE(put(players[0], "Test Market"), nullptr);
    Server_Card *wonder = put(players[0], "Test Wonder", ZoneNames::HAND);
    ASSERT_NE(wonder, nullptr);
    EXPECT_EQ(serverrules::maxLandPlays(game, me, QStringLiteral("Hand"), wonder), 1);
    // A real play: once on the battlefield the land must not count as a permanent sharing its own name.
    ASSERT_EQ(playLand(players[0], wonder), Response::RespOk);
    ASSERT_EQ(wonder->getZone()->getName(), QString(ZoneNames::TABLE));
    EXPECT_EQ(serverrules::maxLandPlays(game, me, QStringLiteral("Hand"), wonder), 1);
    EXPECT_EQ(limitNotices(0), 0);
}

TEST_F(CantplaylandTest, CopyPermanentMakesTheNameSetUnreadableSoAPlayedLandIsNotForbidden)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Market"), nullptr);
    Server_Card *copy = put(players[1], "Test Wonder"); // CR 707.2: a copy's name can't be read from its script
    ASSERT_NE(copy, nullptr);
    copy->setCopyOf(QStringLiteral("Test Wonder"));
    Server_Card *wonder = put(players[0], "Test Wonder", ZoneNames::HAND);
    ASSERT_NE(wonder, nullptr);
    ASSERT_EQ(playLand(players[0], wonder), Response::RespOk);
    ASSERT_EQ(wonder->getZone()->getName(), QString(ZoneNames::TABLE));
    EXPECT_EQ(limitNotices(0), 0) << "an unreadable name set never forbids the play";
}

TEST_F(CantplaylandTest, GateRestrictsOnlyWhileItsConditionHolds)
{
    startGame();
    const int me = players[0]->getPlayerId();
    ASSERT_NE(put(players[0], "Test Gated"), nullptr);
    EXPECT_EQ(serverrules::maxLandPlays(game, me), 1); // no lands on the battlefield yet
    ASSERT_NE(put(players[0], "Test Forest"), nullptr);
    EXPECT_EQ(serverrules::maxLandPlays(game, me), 1); // one land
    ASSERT_NE(put(players[1], "Test Forest"), nullptr);
    EXPECT_EQ(serverrules::maxLandPlays(game, me), 0); // two lands: the gate holds
}

TEST_F(CantplaylandTest, AutomationOffNeverRestricts)
{
    startGame(false, false);
    put(players[0], "Test Lock");
    EXPECT_EQ(serverrules::maxLandPlays(game, players[0]->getPlayerId()), 1);
}

} // namespace
