/** @file activator_forms_test.cpp
 *  @brief I6: Activator (43 cards): I6: Activator (43 cards)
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
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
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
#include <libcockatrice/rules/script_support.h>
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
    {"well", "Name:Test Well\nManaCost:2\nTypes:Artifact\n"
             "A:AB$ Draw | Cost$ 0 | NumCards$ 1 | Activator$ Player | SpellDescription$ x\n"},
    {"toll", "Name:Test Toll\nManaCost:2\nTypes:Artifact\n"
             "A:AB$ Draw | Cost$ 0 | NumCards$ 1 | Activator$ Player.Opponent | SpellDescription$ x\n"},
    {"ghost", "Name:Test Ghost\nManaCost:2\nTypes:Artifact\n"
              "A:AB$ Draw | Cost$ 0 | NumCards$ 1 | Activator$ You.!Active | SpellDescription$ x\n"},
    {"heir", "Name:Test Heir\nManaCost:2\nTypes:Artifact\n"
             "A:AB$ Draw | Cost$ 0 | NumCards$ 1 | Activator$ Player.Owner | SpellDescription$ x\n"},
    {"plain", "Name:Test Plain\nManaCost:2\nTypes:Artifact\n"
              "A:AB$ Draw | Cost$ 0 | NumCards$ 1 | SpellDescription$ x\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
        if (i < 3) {
            for (const char *name : {"Test Well", "Test Toll", "Test Ghost", "Test Heir", "Test Plain"}) {
                deck.addCard(name, "main");
            }
        }
    }
    return deck.writeToString_Native().toStdString();
}

class ActivatorFormsTest : public ::testing::Test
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

    static QString noticeText(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                return QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        return {};
    }
};

Response::ResponseCode activate(Server_Player *player, Server_Card *source, int controllerId)
{
    Command_ActivateAbility cmd;
    cmd.set_card_id(source->getId());
    cmd.set_zone(ZoneNames::TABLE);
    cmd.set_ability_index(0);
    cmd.set_pay_cost(false);
    cmd.set_player_id(controllerId);
    ResponseContainer rc(0);
    GameEventStorage ges;
    return player->cmdActivateAbility(cmd, rc, ges);
}

int stackSize(Server_Player *player)
{
    return player->getZones().value(ZoneNames::STACK)->getCards().size();
}

int handSize(Server_Player *player)
{
    return player->getZones().value(ZoneNames::HAND)->getCards().size();
}

// Which two players are the active player and a non-active one; the controller is the first of the pair asked for.
TEST_F(ActivatorFormsTest, AnyPlayerActivatesAndDrawsForTheActivator)
{
    startGame();
    Server_Card *well = put(players[0], "Test Well");
    ASSERT_NE(well, nullptr);
    const int mine = handSize(players[0]);
    const int theirs = handSize(players[1]);
    ASSERT_EQ(activate(players[1], well, players[0]->getPlayerId()), Response::RespOk);
    ASSERT_EQ(stackSize(players[1]), 1);
    EXPECT_EQ(stackSize(players[0]), 0);
    Server_Card *token = players[1]->getZones().value(ZoneNames::STACK)->getCards().last();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[1], token, ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_EQ(handSize(players[1]), theirs + 1) << "\"you\" is the player who activated";
    EXPECT_EQ(handSize(players[0]), mine);
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[1], undoGes), Response::RespOk);
    EXPECT_EQ(handSize(players[1]), theirs);
}

TEST_F(ActivatorFormsTest, ControllerStillActivatesAnyPlayerAbility)
{
    startGame();
    Server_Card *well = put(players[0], "Test Well");
    ASSERT_NE(well, nullptr);
    EXPECT_EQ(activate(players[0], well, players[0]->getPlayerId()), Response::RespOk);
}

TEST_F(ActivatorFormsTest, OpponentFormRefusesTheController)
{
    startGame();
    Server_Card *toll = put(players[0], "Test Toll");
    ASSERT_NE(toll, nullptr);
    EXPECT_NE(activate(players[0], toll, players[0]->getPlayerId()), Response::RespOk);
    EXPECT_EQ(stackSize(players[0]), 0);
    ASSERT_EQ(activate(players[2], toll, players[0]->getPlayerId()), Response::RespOk);
    EXPECT_EQ(stackSize(players[2]), 1);
}

TEST_F(ActivatorFormsTest, NotOnYourTurnForm)
{
    startGame();
    const int active = game->getActivePlayer();
    Server_Player *activePlayer = nullptr;
    Server_Player *idlePlayer = nullptr;
    for (Server_Player *p : players) {
        (p->getPlayerId() == active ? activePlayer : idlePlayer) = p;
    }
    ASSERT_NE(activePlayer, nullptr);
    ASSERT_NE(idlePlayer, nullptr);
    Server_Card *onActive = put(activePlayer, "Test Ghost");
    Server_Card *onIdle = put(idlePlayer, "Test Ghost");
    ASSERT_NE(onActive, nullptr);
    ASSERT_NE(onIdle, nullptr);
    EXPECT_NE(activate(activePlayer, onActive, activePlayer->getPlayerId()), Response::RespOk)
        << "the controller on their own turn";
    EXPECT_NE(activate(activePlayer, onIdle, idlePlayer->getPlayerId()), Response::RespOk) << "not the controller";
    EXPECT_EQ(activate(idlePlayer, onIdle, idlePlayer->getPlayerId()), Response::RespOk);
}

TEST_F(ActivatorFormsTest, PlainAbilityRefusesAnotherPlayer)
{
    startGame();
    Server_Card *plain = put(players[0], "Test Plain");
    ASSERT_NE(plain, nullptr);
    EXPECT_NE(activate(players[1], plain, players[0]->getPlayerId()), Response::RespOk);
    EXPECT_EQ(stackSize(players[1]), 0);
    EXPECT_EQ(activate(players[0], plain, players[0]->getPlayerId()), Response::RespOk);
}

// Player.Owner: only the owner may activate it, whoever controls the permanent now (Personal Incarnation).
TEST_F(ActivatorFormsTest, OwnerFormAllowsOnlyTheOwner)
{
    startGame();
    Server_Card *heir = put(players[0], "Test Heir");
    ASSERT_NE(heir, nullptr);
    EXPECT_NE(activate(players[1], heir, players[0]->getPlayerId()), Response::RespOk) << "not the owner";
    EXPECT_EQ(stackSize(players[1]), 0);
    EXPECT_EQ(activate(players[0], heir, players[0]->getPlayerId()), Response::RespOk) << "owner and controller";
    EXPECT_EQ(stackSize(players[0]), 1);

    // A permanent player 0 controls but player 1 owns.
    Server_Card *borrowed = put(players[0], "Test Heir");
    ASSERT_NE(borrowed, nullptr);
    borrowed->setOwnerPlayerId(players[1]->getPlayerId());
    EXPECT_NE(activate(players[0], borrowed, players[0]->getPlayerId()), Response::RespOk) << "only the controller";
    EXPECT_EQ(stackSize(players[0]), 1);
    EXPECT_EQ(activate(players[1], borrowed, players[0]->getPlayerId()), Response::RespOk) << "the owner";
    EXPECT_EQ(stackSize(players[1]), 1);
}

TEST_F(ActivatorFormsTest, ReadableFormsAreSupported)
{
    auto reasons = [&](const char *name) {
        const auto found = server.library.find(QString::fromLatin1(name));
        if (!found || found.script->faces.isEmpty()) {
            return QStringList{QStringLiteral("no script")};
        }
        return rules::checkSupport(found.script->faces[0]).abilities.value(0).reasons;
    };
    EXPECT_TRUE(reasons("Test Well").isEmpty());
    EXPECT_TRUE(reasons("Test Toll").isEmpty());
    EXPECT_TRUE(reasons("Test Ghost").isEmpty());
    EXPECT_TRUE(reasons("Test Heir").isEmpty());
}

} // namespace
