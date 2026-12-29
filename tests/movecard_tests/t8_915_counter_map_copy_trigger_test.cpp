/** @file t8_915_counter_map_copy_trigger_test.cpp
 *  @brief `TriggeredCounterMap$ True` on PutCounter: the counters a CounterPlayerAddedAll trigger saw are put again.
 *         Uses made-up scripts only.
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
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// A standalone test links its own copy of the global the server_remote library reads.
RNG_Abstract *rng = nullptr;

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

// Captain Marvel: copies the exact counters put on another non-Kree creature (the event is one per kind of counter).
const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"kree", "Name:Test Kree\nManaCost:1 G\nTypes:Creature Kree\nPT:2/2\n"},
    {"marvel", "Name:Test Marvel\nManaCost:2\nTypes:Creature Human\nPT:2/2\n"
               "T:Mode$ CounterPlayerAddedAll | ValidObject$ Creature.Other+nonKree+inRealZoneBattlefield | "
               "ValidSource$ You | TriggerZones$ Battlefield | Execute$ TrigCopy\n"
               "SVar:TrigCopy:DB$ PutCounter | Defined$ Self | TriggeredCounterMap$ True\n"},
    {"bless", "Name:Test Bless\nManaCost:1 W\nTypes:Instant\n"
              "A:SP$ PutCounter | ValidTgts$ Creature | CounterType$ P1P1 | CounterNum$ 2\n"},
    {"stun", "Name:Test Stun\nManaCost:1 W\nTypes:Instant\n"
             "A:SP$ PutCounter | ValidTgts$ Creature | CounterType$ Stun | CounterNum$ 1\n"},
    // One of each kind (Aragorn): not read yet, stays manual.
    {"aragorn", "Name:Test Aragorn\nManaCost:2\nTypes:Creature Human\nPT:2/2\n"
                "T:Mode$ CounterPlayerAddedAll | ValidObject$ Creature.Other | ValidSource$ You | "
                "TriggerZones$ Battlefield | Execute$ TrigOne\n"
                "SVar:TrigOne:DB$ PutCounter | TriggeredCounterMap$ True | CounterMapValues$ 1 | TargetMin$ 0 | "
                "TargetMax$ 1 | ValidTgts$ Creature.Other\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 4; ++i) {
        deck.addCard("Test Kree", "main");
        deck.addCard("Test Marvel", "main");
        deck.addCard("Test Bless", "main");
        deck.addCard("Test Stun", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T8_915CounterMapCopyTriggerTest : public ::testing::Test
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

    void startGame(bool automate = true)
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

    static Response::ResponseCode aim(Server_Player *player, const Server_Card *spell, const Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(player->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    /// Casts @p spell from player 0, pointed at player 1, and resolves it.
    Response::ResponseCode resolveAtOpponent(const QString &name, GameEventStorage &ges)
    {
        Server_Card *spell = put(players[0], name, ZoneNames::STACK);
        if (!spell) {
            return Response::RespNameNotFound;
        }
        Command_CreateArrow cmd;
        cmd.set_start_player_id(players[0]->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(players[1]->getPlayerId());
        ResponseContainer rc(0);
        GameEventStorage arrowGes;
        EXPECT_EQ(players[0]->cmdCreateArrow(cmd, rc, arrowGes), Response::RespOk);
        return resolve(players[0], spell, ges);
    }

    static int plusCounters(Server_Card *card)
    {
        return card->getCounter(card->counterIdForType(QStringLiteral("+1/+1")));
    }

    static int energy(Server_Player *player)
    {
        for (const Server_Counter *counter : player->getCounters()) {
            if (counter->getName().compare(QLatin1String("energy"), Qt::CaseInsensitive) == 0) {
                return counter->getCount();
            }
        }
        return 0;
    }

    static int count(Server_Player *player, const char *zoneName, const char *name)
    {
        int n = 0;
        for (const Server_Card *card : zone(player, zoneName)->getCards()) {
            n += card->getName() == name;
        }
        return n;
    }

    static Server_Card *firstOn(Server_Player *player, const char *name)
    {
        for (Server_Card *card : zone(player, ZoneNames::TABLE)->getCards()) {
            if (card->getName() == name) {
                return card;
            }
        }
        return nullptr;
    }
};

int kindCount(Server_Card *card, const char *kind)
{
    return card->getCounter(card->counterIdForType(QString::fromLatin1(kind)));
}

TEST_F(T8_915CounterMapCopyTriggerTest, CopiesTheCountersPutOnAnotherCreature)
{
    startGame();
    Server_Card *marvel = put(players[0], "Test Marvel");
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *spell = put(players[0], "Test Bless", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(aim(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    game->offerTriggers(ges);
    EXPECT_EQ(kindCount(bear, "+1/+1"), 2);
    ASSERT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 1);
    GameEventStorage ges2;
    ASSERT_EQ(resolve(players[0], zone(players[0], ZoneNames::STACK)->getCards().first(), ges2), Response::RespOk);
    EXPECT_EQ(kindCount(marvel, "+1/+1"), 2);
}

TEST_F(T8_915CounterMapCopyTriggerTest, CopiesAnotherKindToo)
{
    startGame();
    Server_Card *marvel = put(players[0], "Test Marvel");
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *spell = put(players[0], "Test Stun", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(aim(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    game->offerTriggers(ges);
    ASSERT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 1);
    GameEventStorage ges2;
    ASSERT_EQ(resolve(players[0], zone(players[0], ZoneNames::STACK)->getCards().first(), ges2), Response::RespOk);
    EXPECT_EQ(kindCount(marvel, "stun"), 1);
    EXPECT_EQ(kindCount(marvel, "+1/+1"), 0);
}

TEST_F(T8_915CounterMapCopyTriggerTest, NotOnAKree)
{
    startGame();
    Server_Card *marvel = put(players[0], "Test Marvel");
    Server_Card *kree = put(players[0], "Test Kree");
    Server_Card *spell = put(players[0], "Test Bless", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(aim(players[0], spell, kree), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    game->offerTriggers(ges);
    EXPECT_EQ(kindCount(kree, "+1/+1"), 2);
    EXPECT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 0);
    EXPECT_EQ(kindCount(marvel, "+1/+1"), 0);
}

// The face's trigger link (T:) support; every ability line must be supported.
bool faceSupported(const char *text)
{
    const rules::FaceSupport s = rules::checkSupport(rules::CardScript::parse(QString::fromLatin1(text)).faces[0]);
    if (s.abilities.isEmpty()) {
        return false;
    }
    for (const auto &ability : s.abilities) {
        if (!ability.supported) {
            return false;
        }
    }
    return true;
}

TEST(T8_915CounterMapParser, MapFormsAreReadOnlyWhereTheServerRunsThem)
{
    for (const auto &script : kScripts) {
        const QString name = QString::fromLatin1(script[0]);
        if (name == QLatin1String("marvel")) {
            EXPECT_TRUE(faceSupported(script[1]));
        } else if (name == QLatin1String("aragorn")) {
            EXPECT_FALSE(faceSupported(script[1]));
        }
    }
    // The map needs a counter trigger to read it from.
    EXPECT_FALSE(faceSupported("Name:T\nManaCost:1\nTypes:Instant\n"
                               "A:SP$ PutCounter | ValidTgts$ Creature | TriggeredCounterMap$ True\n"));
}

TEST(T8_915CounterMapParser, OnlyACardCounterAddedTriggerSuppliesTheMap)
{
    const auto trigger = [](const char *mode) {
        return QStringLiteral(
                   "Name:T\nManaCost:1\nTypes:Creature\nPT:1/1\nT:Mode$ %1 | TriggerZones$ Battlefield | "
                   "Execute$ TrigPut\nSVar:TrigPut:DB$ PutCounter | Defined$ Self | TriggeredCounterMap$ True\n")
            .arg(QString::fromLatin1(mode))
            .toLatin1();
    };
    EXPECT_TRUE(faceSupported(trigger("CounterAddedOnce | ValidCard$ Creature.Other").constData()));
    EXPECT_FALSE(faceSupported(trigger("CounterRemovedOnce | ValidCard$ Creature.Other").constData()));
    EXPECT_FALSE(faceSupported(trigger("Adapt | ValidCard$ Creature.Other").constData()));
    EXPECT_FALSE(faceSupported(trigger("BecomeMonstrous | ValidCard$ Creature.Other").constData()));
    EXPECT_FALSE(
        faceSupported(trigger("CounterAddedOnce | ValidCard$ Creature.Other | CounterType$ ENERGY").constData()));
}

} // namespace
