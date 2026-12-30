/** @file t8_789_dealdamage_divide_forms_v2_test.cpp
 *  @brief T8-789 S1: Master of the Wild Hunt's tap-and-strike shape (TapAll remembering the Wolves, RepeatEach over
 *         them with DamageMap$, each Wolf dealing damage equal to its power), played as a spell.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QProcessEnvironment>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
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

QString realScript(const QString &file)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    QFile f(folder + "/" + file);
    return !folder.isEmpty() && f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}

const char *kScripts[][2] = {
    {"hunt", "Name:Test Hunt\nManaCost:2 G\nTypes:Sorcery\n"
             "A:SP$ DealDamage | ValidTgts$ Creature | NumDmg$ 0 | SubAbility$ DBTapAll\n"
             "SVar:DBTapAll:DB$ TapAll | ValidCards$ Creature.Wolf+YouCtrl+untapped | RememberTapped$ True | "
             "SubAbility$ DBRepeat\n"
             "SVar:DBRepeat:DB$ RepeatEach | UseImprinted$ True | RepeatCards$ Creature.IsRemembered | "
             "RepeatSubAbility$ WolfStrike | DamageMap$ True | SubAbility$ DBResolve\n"
             "SVar:WolfStrike:DB$ DealDamage | DamageSource$ Imprinted | NumDmg$ X | Defined$ ParentTarget | "
             "DamageMap$ True\n"
             "SVar:DBResolve:DB$ DamageResolve | SubAbility$ DBCleanup\n"
             "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
             "SVar:X:Imprinted$CardPower\n"},
    {"wolfa", "Name:Test Wolf A\nManaCost:1 G\nTypes:Creature Wolf\nPT:2/2\n"},
    {"wolfl", "Name:Test Wolf L\nManaCost:1 G\nTypes:Creature Wolf\nPT:2/2\nK:Lifelink\n"},
    {"wolfb", "Name:Test Wolf B\nManaCost:2 G\nTypes:Creature Wolf\nPT:3/3\n"},
    {"golem", "Name:Test Golem\nManaCost:4\nTypes:Creature Golem\nPT:4/4\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Test Hunt", "main");
    for (int i = 0; i < 3; ++i) {
        deck.addCard("Test Wolf A", "main");
        deck.addCard("Test Wolf B", "main");
        deck.addCard("Test Wolf L", "main");
        deck.addCard("Test Golem", "main");
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class MasterDamageMapTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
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

    /// Moves the first card called @p name from the library to @p zone.
    static Server_Card *put(Server_Player *player, const QString &name, const char *zone)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *to = player->getZones().value(zone);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
                return to->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static int life(Server_Player *player)
    {
        return player->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
    }

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, Server_ArrowTarget *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        if (const auto *card = dynamic_cast<Server_Card *>(target)) {
            cmd.set_target_player_id(card->getZone()->getPlayer()->getPlayerId());
            cmd.set_target_zone(card->getZone()->getName().toStdString());
            cmd.set_target_card_id(card->getId());
        } else {
            cmd.set_target_player_id(dynamic_cast<Server_Player *>(target)->getPlayerId());
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    static int count(Server_Player *player, const char *zone, const QString &name)
    {
        int n = 0;
        for (const Server_Card *card : player->getZones().value(zone)->getCards()) {
            n += card->getName() == name ? 1 : 0;
        }
        return n;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode divide(Server_Player *player, unsigned promptId, std::initializer_list<int> amounts)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(promptId);
        for (int a : amounts) {
            cmd.add_amount(a);
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdPromptResponse(cmd, rc, ges);
    }

    unsigned pendingId() const
    {
        return game->getPendingResolve() ? game->getPendingResolve()->promptId : 0;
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

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }
};

} // namespace

TEST_F(MasterDamageMapTest, TapsEveryWolfAndEachDealsItsPowerThenUndo)
{
    startGame();
    Server_Card *wolfA = put(players[0], "Test Wolf A", ZoneNames::TABLE);
    Server_Card *wolfB = put(players[0], "Test Wolf B", ZoneNames::TABLE);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *golem = put(players[1], "Test Golem", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Hunt", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, golem), Response::RespOk);
    const int before = life(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_TRUE(wolfA->getTapped());
    EXPECT_TRUE(wolfB->getTapped());
    EXPECT_FALSE(bear->getTapped());
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Golem"), 1); // 2 + 3 damage kills the 4/4
    EXPECT_EQ(life(players[0]), before);
    EXPECT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_FALSE(wolfA->getTapped());
    EXPECT_FALSE(wolfB->getTapped());
    EXPECT_EQ(golem->getDamage(), 0);
    EXPECT_EQ(life(players[0]), before);
}

TEST_F(MasterDamageMapTest, NoWolvesDealsNothing)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *golem = put(players[1], "Test Golem", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Hunt", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, golem), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_FALSE(bear->getTapped());
    EXPECT_EQ(golem->getDamage(), 0);
}

TEST_F(MasterDamageMapTest, ALifelinkWolfGainsTheDamageItDeals)
{
    startGame();
    Server_Card *wolf = put(players[0], "Test Wolf L", ZoneNames::TABLE);
    Server_Card *golem = put(players[1], "Test Golem", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Hunt", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, golem), Response::RespOk);
    const int before = life(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_TRUE(wolf->getTapped());
    EXPECT_EQ(golem->getDamage(), 2);
    EXPECT_EQ(life(players[0]), before + 2);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_FALSE(wolf->getTapped());
    EXPECT_EQ(golem->getDamage(), 0);
    EXPECT_EQ(life(players[0]), before);
}
