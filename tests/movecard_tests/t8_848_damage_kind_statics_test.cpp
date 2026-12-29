/** @file t8_848_damage_kind_statics_test.cpp
 *  @brief T8-848: statics that change the kind of damage dealt. `Mode$ WitherDamage` (Everlasting Torment) makes all
 *         damage wither damage: -1/-1 counters on creatures, ordinary damage to players. Made-up cards.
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

/// A server with a card script library, as Servatrice has when game/forge_cardsfolder is set.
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
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:3/3\n"},
    {"bolt", "Name:Test Bolt\nManaCost:R\nTypes:Sorcery\n"
             "A:SP$ DealDamage | ValidTgts$ Any | NumDmg$ 3\n"},
    {"torment", "Name:Test Torment\nManaCost:2 B\nTypes:Enchantment\n"
                "S:Mode$ WitherDamage | Description$ All damage is dealt as though its source had wither.\n"},
    {"tormentwho", "Name:Test Torment Who\nManaCost:2 B\nTypes:Enchantment\n"
                   "S:Mode$ WitherDamage | ValidSource$ Creature | Description$ Only creatures' damage.\n"},
    {"duel", "Name:Test Duel\nManaCost:1 G\nTypes:Instant\n"
             "A:SP$ Fight | ValidTgts$ Creature | TargetMin$ 2 | TargetMax$ 2\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bear", "Test Bolt", "Test Torment", "Test Torment Who", "Test Duel"}) {
        for (int i = 0; i < 4; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T8_848Test : public ::testing::Test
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
        ASSERT_EQ(game->getActivePlayer(), 0);
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from hand or library to @p to, with the P/T the test needs (the server
    /// only knows P/T from the client's card database).
    static Server_Card *
    put(Server_Player *player, const QString &name, const char *to = ZoneNames::TABLE, const QString &pt = QString())
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() != name) {
                    continue;
                }
                const QList<Server_Card *> before = zone(player, to)->getCards();
                CardToMove move;
                move.set_card_id(QString::fromLatin1(from) == QLatin1String(ZoneNames::DECK) ? i : cards[i]->getId());
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0), Response::RespOk);
                for (Server_Card *moved : zone(player, to)->getCards()) {
                    if (!before.contains(moved)) {
                        if (!pt.isEmpty()) {
                            moved->setPT(pt);
                        }
                        return moved;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static int countersOf(const Server_Card *card, const char *kind)
    {
        return card->getCounter(card->counterIdForType(QString::fromLatin1(kind)));
    }

    static int poisonOf(Server_Player *player)
    {
        const Server_Counter *counter = player->getCounters().value(player->getPoisonCounterId(), nullptr);
        return counter ? counter->getCount() : 0;
    }

    /// Casts @p name on player 0's stack with one arrow to @p target.
    Server_Card *cast(const QString &name, Server_ArrowTarget *target)
    {
        Server_Card *spell = put(players[0], name, ZoneNames::STACK);
        EXPECT_NE(spell, nullptr);
        if (!spell) {
            return nullptr;
        }
        Command_CreateArrow cmd;
        cmd.set_start_player_id(players[0]->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        if (auto *card = dynamic_cast<Server_Card *>(target)) {
            cmd.set_target_player_id(card->getZone()->getPlayer()->getPlayerId());
            cmd.set_target_zone(card->getZone()->getName().toStdString());
            cmd.set_target_card_id(card->getId());
        } else {
            cmd.set_target_player_id(dynamic_cast<Server_Player *>(target)->getPlayerId());
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(players[0]->cmdCreateArrow(cmd, rc, ges), Response::RespOk);
        return spell;
    }

    Response::ResponseCode resolve(Server_Card *spell, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(spell->getId());
        ResponseContainer rc(0);
        return players[0]->cmdResolveCard(cmd, rc, ges);
    }

    static QString refusalOf(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {
                return QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        return {};
    }

    /// Casts Test Duel with arrows to both creatures and resolves it.
    QString fight(Server_Card *a, Server_Card *b)
    {
        Server_Card *spell = put(players[0], "Test Duel", ZoneNames::STACK);
        for (Server_Card *target : {a, b}) {
            Command_CreateArrow cmd;
            cmd.set_start_player_id(players[0]->getPlayerId());
            cmd.set_start_zone(ZoneNames::STACK);
            cmd.set_start_card_id(spell->getId());
            cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
            cmd.set_target_zone(target->getZone()->getName().toStdString());
            cmd.set_target_card_id(target->getId());
            ResponseContainer rc(0);
            GameEventStorage ges;
            EXPECT_EQ(players[0]->cmdCreateArrow(cmd, rc, ges), Response::RespOk);
        }
        GameEventStorage ges;
        (void)resolve(spell, ges);
        return refusalOf(ges);
    }

    Response::ResponseCode undoResolve()
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return players[0]->cmdUndoResolve(cmd, rc, ges);
    }

    /// Resolves the spell cast at @p target and returns the refusal (empty when automated).
    QString castAndResolve(const QString &name, Server_ArrowTarget *target)
    {
        Server_Card *spell = cast(name, target);
        if (!spell) {
            return QStringLiteral("no spell");
        }
        GameEventStorage ges;
        (void)resolve(spell, ges); // a refused resolve answers RespContextError; refusalOf names the reason
        return refusalOf(ges);
    }
};

} // namespace

TEST_F(T8_848Test, WithoutTheStaticAPlainSpellMarksDamage)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE, "3/3");
    ASSERT_NE(bear, nullptr);
    EXPECT_EQ(castAndResolve("Test Bolt", bear), QString());
    EXPECT_EQ(countersOf(bear, "M1M1"), 0);
}

TEST_F(T8_848Test, WitherDamageStaticTurnsASpellsDamageToACreatureIntoCounters)
{
    startGame();
    put(players[0], "Test Torment");
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE, "3/3");
    ASSERT_NE(bear, nullptr);
    EXPECT_EQ(castAndResolve("Test Bolt", bear), QString());
    EXPECT_EQ(countersOf(bear, "M1M1"), 3);
    EXPECT_EQ(bear->getDamage(), 0);

    ASSERT_EQ(undoResolve(), Response::RespOk);
    EXPECT_EQ(countersOf(bear, "M1M1"), 0);
}

TEST_F(T8_848Test, WitherDamageStaticLeavesDamageToAPlayerOrdinary)
{
    startGame();
    put(players[1], "Test Torment");
    EXPECT_EQ(castAndResolve("Test Bolt", players[1]), QString());
    EXPECT_EQ(players[1]->getLifeTotal(), 37);
    EXPECT_EQ(poisonOf(players[1]), 0);
}

TEST_F(T8_848Test, WitherDamageStaticAppliesWhoeverControlsIt)
{
    startGame();
    put(players[1], "Test Torment");
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE, "3/3");
    ASSERT_NE(bear, nullptr);
    EXPECT_EQ(castAndResolve("Test Bolt", bear), QString());
    EXPECT_EQ(countersOf(bear, "M1M1"), 3);
}

TEST_F(T8_848Test, ARestrictedWitherDamageLineIsNotRunAsIfItWereGlobal)
{
    startGame();
    put(players[0], "Test Torment Who");
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE, "3/3");
    ASSERT_NE(bear, nullptr);
    (void)castAndResolve("Test Bolt", bear);
    EXPECT_EQ(countersOf(bear, "M1M1"), 0) << "a line with a ValidSource is not read";
}

TEST_F(T8_848Test, WithoutTheStaticFightDamageIsMarked)
{
    startGame();
    Server_Card *a = put(players[0], "Test Bear", ZoneNames::TABLE, "3/3");
    Server_Card *b = put(players[1], "Test Bear", ZoneNames::TABLE, "3/3");
    ASSERT_NE(a, nullptr);
    ASSERT_NE(b, nullptr);
    EXPECT_EQ(fight(a, b), QString());
    EXPECT_EQ(countersOf(a, "M1M1"), 0);
    EXPECT_EQ(countersOf(b, "M1M1"), 0);
}

TEST_F(T8_848Test, WitherDamageStaticMakesFightDamageMinusCounters)
{
    startGame();
    put(players[0], "Test Torment");
    Server_Card *a = put(players[0], "Test Bear", ZoneNames::TABLE, "3/3");
    Server_Card *b = put(players[1], "Test Bear", ZoneNames::TABLE, "3/3");
    ASSERT_NE(a, nullptr);
    ASSERT_NE(b, nullptr);
    EXPECT_EQ(fight(a, b), QString());
    EXPECT_EQ(countersOf(a, "M1M1"), 3);
    EXPECT_EQ(countersOf(b, "M1M1"), 3);
    EXPECT_EQ(a->getDamage(), 0);
    EXPECT_EQ(b->getDamage(), 0);

    ASSERT_EQ(undoResolve(), Response::RespOk);
    EXPECT_EQ(countersOf(a, "M1M1"), 0);
    EXPECT_EQ(countersOf(b, "M1M1"), 0);
}

TEST(T8_848Support, OnlyABareWitherDamageStaticIsRead)
{
    const auto reasons = [](const char *line) {
        const QString text =
            QStringLiteral("Name:T\nManaCost:2\nTypes:Enchantment\n") + QString::fromLatin1(line) + QLatin1Char('\n');
        return rules::checkSupport(rules::CardScript::parse(text).faces[0]).vetoReasons;
    };
    EXPECT_TRUE(
        reasons("S:Mode$ WitherDamage | Description$ All damage is dealt as though its source had wither.").isEmpty());
    EXPECT_FALSE(reasons("S:Mode$ WitherDamage | ValidSource$ Creature | Description$ x").isEmpty());
    // The other two kind statics have no reader on the damage path yet and stay manual.
    EXPECT_FALSE(reasons("S:Mode$ InfectDamage | ValidTarget$ You | Description$ x").isEmpty());
    EXPECT_FALSE(reasons("S:Mode$ ColorlessDamageSource | ValidCard$ Permanent.Red | Description$ x").isEmpty());
}
