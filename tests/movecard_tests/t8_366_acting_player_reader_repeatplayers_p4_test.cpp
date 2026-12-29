/** @file t8_366_acting_player_reader_repeatplayers_p4_test.cpp
 *  @brief RepeatEach RepeatPlayers$ read through PlayerSpec: NonOpponent and the forms still manual. Scripts are the
 * Forge lines of the cards named in each test.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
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
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_set_counter.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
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

const char *kScripts[][2] = {
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"harvest", "Name:Test Harvest\nManaCost:1 B\nTypes:Sorcery\n"
                "A:SP$ RepeatEach | RepeatPlayers$ NonOpponent | RepeatSubAbility$ DBLose\n"
                "SVar:DBLose:DB$ LoseLife | Defined$ Player.IsRemembered | LifeAmount$ 2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Harvest"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 40; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class TargetedPassTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};
    QList<int> lifeOrder; ///< the players whose life changed in the last resolve, in event order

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
        keepAllOpeningHands(game);
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    static Server_Card *put(Server_Player *player, const QString &name, const char *to)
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

    int life(int seat) const
    {
        return players[seat]->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
    }

    /// Casts @p name from seat 0 and resolves it.
    void cast(const QString &name)
    {
        Server_Card *spell = put(players[0], name, ZoneNames::STACK);
        ASSERT_NE(spell, nullptr);
        Command_ResolveCard cmd;
        cmd.set_card_id(spell->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdResolveCard(cmd, rc, ges), Response::RespOk);
    }

    void undo()
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdUndoResolve(cmd, rc, ges), Response::RespOk);
    }
};

QStringList faceReasons(const QString &lines)
{
    const rules::CardScript script =
        rules::CardScript::parse(QStringLiteral("Name:Sample\nManaCost:1\nTypes:Sorcery\n") + lines);
    QStringList all;
    for (const rules::AbilitySupport &a : rules::checkSupport(script.faces.first()).abilities) {
        all.append(a.reasons);
    }
    return all;
}

bool raisesRepeatPlayers(const QStringList &reasons)
{
    for (const QString &r : reasons) {
        if (r.startsWith(QLatin1String("param:RepeatEach.RepeatPlayers"))) {
            return true;
        }
    }
    return false;
}

} // namespace

// Organ Harvest: NonOpponent is the caster's team, which is the caster alone.
TEST_F(TargetedPassTest, NonOpponentRunsOnePassForTheCasterAndUndoesAsOne)
{
    startGame();
    cast("Test Harvest");
    EXPECT_EQ(life(0), 38);
    EXPECT_EQ(life(1), 40);
    EXPECT_EQ(life(2), 40);
    undo();
    EXPECT_EQ(life(0), 40);
}

TEST(RepeatPlayersP4, NonOpponentIsRead)
{
    const QStringList reasons =
        faceReasons(QStringLiteral("A:SP$ RepeatEach | RepeatPlayers$ NonOpponent | RepeatSubAbility$ DBLose\n"
                                   "SVar:DBLose:DB$ LoseLife | Defined$ Player.IsRemembered | LifeAmount$ 1\n"));
    EXPECT_FALSE(raisesRepeatPlayers(reasons)) << reasons.join(", ").toStdString();
}

// The owners of the imprinted cards are read since #4321: one pass per owner, none when nothing is imprinted.
TEST(RepeatPlayersP4, ImprintedOwnerIsRead)
{
    const QStringList reasons =
        faceReasons(QStringLiteral("A:SP$ RepeatEach | RepeatPlayers$ ImprintedOwner | RepeatSubAbility$ DBLose\n"
                                   "SVar:DBLose:DB$ LoseLife | Defined$ Player.IsRemembered | LifeAmount$ 1\n"));
    EXPECT_FALSE(raisesRepeatPlayers(reasons)) << reasons.join(", ").toStdString();
}

// The forms below name state an earlier link of the chain sets (the chosen player, the remembered sacrificed cards,
// the imprinted cards' controllers), which the loop planner does not hold when it is expanded: they stay refused.
TEST(RepeatPlayersP4, ChainStateFormsStayRefused)
{
    for (const char *form : {".Chosen,You", "OppNonRememberedController", "ImprintedController"}) {
        const QStringList reasons =
            faceReasons(QStringLiteral("A:SP$ RepeatEach | RepeatPlayers$ %1 | RepeatSubAbility$ DBLose\n"
                                       "SVar:DBLose:DB$ LoseLife | Defined$ Player.IsRemembered | LifeAmount$ 1\n")
                            .arg(QLatin1String(form)));
        EXPECT_TRUE(raisesRepeatPlayers(reasons)) << form;
    }
}
