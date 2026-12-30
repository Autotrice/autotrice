/** @file undo_dropped_remembered_test.cpp
 *  @brief #3541: an effect that remembers several cards drops the one that leaves and goes on for the others. Undoing
 *         the resolve that moved it puts the card back into the effect. Made-up cards.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_effect_statics.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QString>
#include <QStringList>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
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
    // As Lockjaw: the source and another creature, each until it leaves the battlefield.
    {"leader", "Name:Test Leader\nManaCost:1 G\nTypes:Creature Dog\nPT:2/2\n"
               "A:AB$ Effect | Cost$ 0 | ValidTgts$ Creature.Other | TargetMin$ 0 | TargetMax$ 1 | "
               "RememberObjects$ Self & Targeted | ExileOnMoved$ Battlefield | StaticAbilities$ Big\n"
               "SVar:Big:Mode$ Continuous | Affected$ Card.IsRemembered | AddPower$ 2 | AddToughness$ 2\n"},
    // An effect that forgets a creature that leaves, and goes on even without any.
    {"pack", "Name:Test Pack\nManaCost:1 G\nTypes:Sorcery\n"
             "A:SP$ Effect | RememberObjects$ Valid Creature.YouCtrl | ForgetOnMoved$ Battlefield | "
             "StaticAbilities$ Big\n"
             "SVar:Big:Mode$ Continuous | Affected$ Card.IsRemembered | AddPower$ 2 | AddToughness$ 2\n"},
    {"doom", "Name:Test Doom\nManaCost:1 B\nTypes:Sorcery\nA:SP$ Destroy | ValidTgts$ Creature\n"},
    {"wrath", "Name:Test Wrath\nManaCost:2 W W\nTypes:Sorcery\nA:SP$ DestroyAll | ValidCards$ Creature\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 40; ++i) {
        deck.addCard(i < 25   ? "Test Bear"
                     : i < 28 ? "Test Leader"
                     : i < 31 ? "Test Pack"
                     : i < 36 ? "Test Doom"
                              : "Test Wrath",
                     "main");
    }
    return deck.writeToString_Native().toStdString();
}

class UndoDroppedRememberedTest : public ::testing::Test
{
protected:
    QuietRng testRng;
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

    /// Activates ability 0 of @p source and returns the token on the stack.
    Server_Card *activate(Server_Card *source)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(source->getId());
        cmd.set_ability_index(0);
        cmd.set_pay_cost(false);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(players[0]->cmdActivateAbility(cmd, rc, ges), Response::RespOk);
        const QList<Server_Card *> stack = zone(players[0], ZoneNames::STACK)->getCards();
        return stack.isEmpty() ? nullptr : stack.last();
    }

    /// An arrow from @p token to @p card.
    void aim(Server_Card *token, Server_Card *card)
    {
        Command_CreateArrow arrow;
        arrow.set_start_player_id(players[0]->getPlayerId());
        arrow.set_start_zone(ZoneNames::STACK);
        arrow.set_start_card_id(token->getId());
        arrow.set_target_player_id(players[0]->getPlayerId());
        arrow.set_target_zone(ZoneNames::TABLE);
        arrow.set_target_card_id(card->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdCreateArrow(arrow, rc, ges), Response::RespOk);
    }

    /// A whole client command: the server keeps what an undo needs only within one.
    Response::ResponseCode send(const GameCommand &command)
    {
        ResponseContainer rc(0);
        GameEventStorage ges;
        return players[0]->processGameCommand(command, rc, ges);
    }

    Response::ResponseCode resolve(const Server_Card *card)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
        return send(command);
    }

    Response::ResponseCode undo()
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
        return send(command);
    }

    /// Resolves the spell @p name of player 0 with @p target.
    void cast(const QString &name, Server_Card *target)
    {
        Server_Card *spell = put(players[0], name, ZoneNames::STACK);
        ASSERT_NE(spell, nullptr);
        if (target) {
            aim(spell, target);
        }
        ASSERT_EQ(resolve(spell), Response::RespOk);
    }

    /// The Leader's ability with the Bear as its target: both get +2/+2 while they are on the battlefield.
    void leadBear()
    {
        startGame();
        leader = put(players[0], "Test Leader");
        bear = put(players[0], "Test Bear");
        ASSERT_NE(leader, nullptr);
        ASSERT_NE(bear, nullptr);
        Server_Card *token = activate(leader);
        ASSERT_NE(token, nullptr);
        aim(token, bear);
        ASSERT_EQ(resolve(token), Response::RespOk);
        ASSERT_EQ(remembered(), (QList<const Server_Card *>{leader, bear}));
        ASSERT_EQ(leader->getPT(), QString("4/4"));
        ASSERT_EQ(bear->getPT(), QString("4/4"));
    }

    /// The cards the only effect remembers, in its order; empty when there isn't exactly one effect.
    QList<const Server_Card *> remembered() const
    {
        QList<const Server_Card *> cards;
        if (game->getEffectStatics().size() == 1) {
            for (const RememberedObject &object : game->getEffectStatics().first().remembered) {
                cards.append(object.card);
            }
        }
        return cards;
    }

    static bool onTable(Server_Card *card)
    {
        return card->getZone() && card->getZone()->getName() == QLatin1String(ZoneNames::TABLE);
    }

    Server_Card *leader = nullptr;
    Server_Card *bear = nullptr;
};

// Lockjaw and a Bear: the effect goes on for the Bear when Lockjaw dies, and has both again after the undo.
TEST_F(UndoDroppedRememberedTest, TheCardThatLeftIsInTheEffectAgain)
{
    ASSERT_NO_FATAL_FAILURE(leadBear());
    ASSERT_NO_FATAL_FAILURE(cast("Test Doom", leader));
    ASSERT_FALSE(onTable(leader));
    ASSERT_EQ(remembered(), QList<const Server_Card *>{bear});

    ASSERT_EQ(undo(), Response::RespOk);
    ASSERT_TRUE(onTable(leader));
    EXPECT_EQ(remembered(), (QList<const Server_Card *>{leader, bear}));
    EXPECT_EQ(leader->getPT(), QString("4/4"));
    EXPECT_EQ(bear->getPT(), QString("4/4"));

    // The effect watches the card that came back: it is dropped again when it leaves again.
    ASSERT_NO_FATAL_FAILURE(cast("Test Doom", leader));
    EXPECT_EQ(remembered(), QList<const Server_Card *>{bear});
}

// One resolve drops the first card and a later one ends the effect: each undo gives back what its resolve took.
TEST_F(UndoDroppedRememberedTest, TwoResolvesAreUndoneOneByOne)
{
    ASSERT_NO_FATAL_FAILURE(leadBear());
    ASSERT_NO_FATAL_FAILURE(cast("Test Doom", bear));
    ASSERT_EQ(remembered(), QList<const Server_Card *>{leader});
    ASSERT_NO_FATAL_FAILURE(cast("Test Doom", leader));
    ASSERT_TRUE(game->getEffectStatics().isEmpty());

    ASSERT_EQ(undo(), Response::RespOk);
    EXPECT_EQ(remembered(), QList<const Server_Card *>{leader});
    ASSERT_EQ(undo(), Response::RespOk);
    EXPECT_EQ(remembered(), (QList<const Server_Card *>{leader, bear}));
    EXPECT_EQ(bear->getPT(), QString("4/4"));
}

// Both leave in one resolve: the effect ends, and the undo starts it again with both, each once.
TEST_F(UndoDroppedRememberedTest, BothLeavingInOneResolveComeBackOnce)
{
    ASSERT_NO_FATAL_FAILURE(leadBear());
    ASSERT_NO_FATAL_FAILURE(cast("Test Wrath", nullptr));
    ASSERT_TRUE(game->getEffectStatics().isEmpty());

    ASSERT_EQ(undo(), Response::RespOk);
    EXPECT_EQ(remembered(), (QList<const Server_Card *>{leader, bear}));
}

// The effect ended after the resolve for a reason of its own: undoing the resolve doesn't start it again.
TEST_F(UndoDroppedRememberedTest, AnEffectThatEndedSinceStaysEnded)
{
    ASSERT_NO_FATAL_FAILURE(leadBear());
    ASSERT_NO_FATAL_FAILURE(cast("Test Doom", leader));
    ASSERT_EQ(remembered(), QList<const Server_Card *>{bear});
    CardToMove move;
    move.set_card_id(bear->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::TABLE), {&move}, zone(players[0], ZoneNames::GRAVE),
                                   0, 0),
              Response::RespOk);
    game->pruneEffectStatics(ges);
    ASSERT_TRUE(game->getEffectStatics().isEmpty());

    ASSERT_EQ(undo(), Response::RespOk);
    ASSERT_TRUE(onTable(leader));
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
    EXPECT_EQ(leader->getPT(), QString("2/2"));
}

// `ForgetOnMoved$`: the effect forgets the card and stays, also when it was the last one.
TEST_F(UndoDroppedRememberedTest, AForgottenCardIsRememberedAgain)
{
    startGame();
    leader = put(players[0], "Test Leader");
    bear = put(players[0], "Test Bear");
    ASSERT_NE(leader, nullptr);
    ASSERT_NE(bear, nullptr);
    ASSERT_NO_FATAL_FAILURE(cast("Test Pack", nullptr));
    const QList<const Server_Card *> both = remembered();
    ASSERT_EQ(both.size(), 2);

    ASSERT_NO_FATAL_FAILURE(cast("Test Doom", bear));
    ASSERT_EQ(remembered(), QList<const Server_Card *>{leader});
    ASSERT_NO_FATAL_FAILURE(cast("Test Doom", leader));
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    ASSERT_TRUE(remembered().isEmpty());

    ASSERT_EQ(undo(), Response::RespOk);
    EXPECT_EQ(remembered(), QList<const Server_Card *>{leader});
    EXPECT_EQ(leader->getPT(), QString("4/4"));
    ASSERT_EQ(undo(), Response::RespOk);
    EXPECT_EQ(remembered(), both);
    EXPECT_EQ(bear->getPT(), QString("4/4"));
}

} // namespace
