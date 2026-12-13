/** @file condition_gate_test.cpp
 *  @brief Tests for CONDITION-GATE: the generic ConditionPresent$ / ConditionDefined$ / ConditionCompare$ gate on a
 *         chain link (rules::LinkGate, linkgate::check), measured when the resolver plans the link. The spells are
 *         real Forge scripts (FORGE_CARDSFOLDER; skipped when unset); the permanents are made up.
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
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>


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

const char *kRealScripts[][2] = {
    {"c/choking_sands.txt", "sands"},
    {"p/peppersmoke.txt", "pepper"},
    {"d/dire_tactics.txt", "tactics"},
};

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"faerie", "Name:Test Faerie\nManaCost:1 U\nTypes:Creature Faerie\nPT:1/1\n"},
    {"forest", "Name:Test Forest\nTypes:Basic Land Forest\n"},
    {"waste", "Name:Test Waste\nTypes:Land\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Choking Sands", "Peppersmoke", "Peppersmoke", "Dire Tactics"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 6; ++i) {
        for (const char *name : {"Test Bear", "Test Faerie", "Test Forest", "Test Waste"}) {
            deck.addCard(name, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class ConditionGateTest : public ::testing::Test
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
        for (const auto &[file, key] : kRealScripts) {
            const QString text = realScript(file);
            if (!text.isEmpty()) {
                server.library.addScript(key, text);
            }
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

    static int handSize(Server_Player *player)
    {
        return player->getZones().value(ZoneNames::HAND)->getCards().size();
    }
};

#define NEED_SCRIPTS()                                                                                                 \
    if (realScript("c/choking_sands.txt").isEmpty()) {                                                                 \
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";                                                                   \
    }

QStringList reasonsOf(const rules::CardScriptLibrary &library, const char *name)
{
    QStringList all;
    const auto found = library.find(QString::fromLatin1(name));
    for (const rules::CardFace &face : found.script->faces) {
        for (const auto &ability : rules::checkSupport(face).abilities) {
            all += ability.reasons;
        }
    }
    return all;
}

TEST_F(ConditionGateTest, TheGatedRealScriptsAreAutomatedAndABoardCountBehindAMoveIsNot)
{
    NEED_SCRIPTS();
    EXPECT_TRUE(reasonsOf(server.library, "Choking Sands").isEmpty())
        << reasonsOf(server.library, "Choking Sands").join(' ').toStdString();
    EXPECT_TRUE(reasonsOf(server.library, "Peppersmoke").isEmpty())
        << reasonsOf(server.library, "Peppersmoke").join(' ').toStdString();
    // Exile first, then "if you don't control a Human": the count is taken before the exile, so it stays manual.
    EXPECT_TRUE(reasonsOf(server.library, "Dire Tactics").contains("condition:after-changezone"))
        << reasonsOf(server.library, "Dire Tactics").join(' ').toStdString();
}

TEST_F(ConditionGateTest, ChokingSandsOnANonbasicLandDealsTheDamageAndUndoes)
{
    NEED_SCRIPTS();
    startGame();
    Server_Card *waste = put(players[1], "Test Waste", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Choking Sands", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, waste), Response::RespOk);
    const int before = life(players[1]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Waste"), 0);
    EXPECT_EQ(life(players[1]), before - 2) << "the land was nonbasic";
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Waste"), 1);
    EXPECT_EQ(life(players[1]), before);
}

TEST_F(ConditionGateTest, ChokingSandsOnABasicLandSkipsTheDamage)
{
    NEED_SCRIPTS();
    startGame();
    Server_Card *forest = put(players[1], "Test Forest", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Choking Sands", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, forest), Response::RespOk);
    const int before = life(players[1]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Forest"), 0);
    EXPECT_EQ(life(players[1]), before);
}

TEST_F(ConditionGateTest, PeppersmokeDrawsOnlyWithAFaerie)
{
    NEED_SCRIPTS();
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Peppersmoke", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    int hand = handSize(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(handSize(players[0]), hand) << "no Faerie: no card";

    put(players[0], "Test Faerie", ZoneNames::TABLE);
    put(players[2], "Test Faerie", ZoneNames::TABLE); // an opponent's Faerie alone would not count
    Server_Card *second = put(players[0], "Peppersmoke", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], second, bear), Response::RespOk);
    hand = handSize(players[0]);
    GameEventStorage ges2;
    ASSERT_EQ(resolve(players[0], second, ges2), Response::RespOk) << refusalOf(ges2).toStdString();
    EXPECT_EQ(handSize(players[0]), hand + 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(handSize(players[0]), hand);
}

TEST_F(ConditionGateTest, PeppersmokeIgnoresAnOpponentsFaerie)
{
    NEED_SCRIPTS();
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    put(players[1], "Test Faerie", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Peppersmoke", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    const int hand = handSize(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(handSize(players[0]), hand);
}

} // namespace
