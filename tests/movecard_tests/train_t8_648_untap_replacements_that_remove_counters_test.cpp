/** @file train_t8_648_untap_replacements_that_remove_counters_test.cpp
 *  @brief Untap replacements that remove counters (Event$ Untap | ReplaceWith$ RemoveCounter), printed and granted.
 * Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/effect_support.h"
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
#include <libcockatrice/rules/card_script.h>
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
    {"winds",
     "Name:Test Winds\nManaCost:2 U\nTypes:Enchantment\n"
     "R:Event$ Untap | ActiveZones$ Battlefield | ValidCard$ Permanent.counters_GE1_WIND | "
     "ValidStepTurnToController$ You | ReplaceWith$ RepRemoveCounter | Description$ Remove wind counters.\n"
     "SVar:RepRemoveCounter:DB$ RemoveCounter | Defined$ ReplacedCard | CounterType$ WIND | CounterNum$ All\n"},
    {"leech", "Name:Test Leech\nManaCost:1 U\nTypes:Enchantment\n"
              "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddReplacementEffect$ DBUntap | Description$ x\n"
              "SVar:DBUntap:Event$ Untap | ActiveZones$ Battlefield | ValidCard$ Card.Self | ReplaceWith$ RepRemove | "
              "ValidStepTurnToController$ You | Description$ x\n"
              "SVar:RepRemove:DB$ RemoveCounter | Defined$ ReplacedCard | CounterType$ P1P1 | CounterNum$ 1 | "
              "RememberRemoved$ True | SubAbility$ Untap\n"
              "SVar:Untap:DB$ Untap | Defined$ Self | ConditionCheckSVar$ X | SubAbility$ DBCleanup\n"
              "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
              "SVar:X:Count$RememberedSize\n"},
    {"freezer", "Name:Test Freezer\nManaCost:1 U\nTypes:Enchantment\n"
                "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddHiddenKeyword$ This card doesn't untap during "
                "your next untap step.\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Winds", "Test Leech", "Test Freezer"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 23; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T8_648UntapCounterTest : public ::testing::Test
{
public:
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

int counterOn(const Server_Card *card, const char *type)
{
    const int id = card->counterIdForType(QString::fromLatin1(type));
    return id >= 0 ? card->getCounter(id) : 0;
}

void tapWith(Server_Card *card, const char *type, int n)
{
    card->setTapped(true);
    (void)card->setCounterByType(QString::fromLatin1(type), n);
}

TEST_F(T8_648UntapCounterTest, WindsTakesAllWindCountersAndKeepsTheCreatureTapped)
{
    startGame();
    put(players[0], "Test Winds");
    Server_Card *bear = put(players[1], "Test Bear");
    tapWith(bear, "WIND", 2);
    game->markCommandStart();
    game->setActivePlayer(1);
    EXPECT_EQ(counterOn(bear, "WIND"), 0);
    EXPECT_TRUE(bear->getTapped());
}

TEST_F(T8_648UntapCounterTest, WindsLeavesAPermanentWithoutWindCountersToUntap)
{
    startGame();
    put(players[0], "Test Winds");
    Server_Card *bear = put(players[1], "Test Bear");
    bear->setTapped(true);
    game->markCommandStart();
    game->setActivePlayer(1);
    EXPECT_FALSE(bear->getTapped());
}

TEST_F(T8_648UntapCounterTest, TheCreatureUntapsNextTurnOnceTheCountersAreGone)
{
    startGame();
    put(players[0], "Test Winds");
    Server_Card *bear = put(players[1], "Test Bear");
    tapWith(bear, "WIND", 1);
    game->markCommandStart();
    game->setActivePlayer(1);
    ASSERT_TRUE(bear->getTapped());
    game->setActivePlayer(0);
    game->markCommandStart();
    game->setActivePlayer(1);
    EXPECT_FALSE(bear->getTapped());
}

TEST_F(T8_648UntapCounterTest, GrantedLineTakesOneCounterAndUntapsWhenItRemovedOne)
{
    startGame();
    put(players[1], "Test Leech");
    Server_Card *bear = put(players[1], "Test Bear");
    tapWith(bear, "P1P1", 2);
    game->markCommandStart();
    game->setActivePlayer(1);
    EXPECT_EQ(counterOn(bear, "P1P1"), 1);
    EXPECT_FALSE(bear->getTapped());
}

TEST_F(T8_648UntapCounterTest, GrantedLineKeepsACreatureWithoutCountersTapped)
{
    startGame();
    put(players[1], "Test Leech");
    Server_Card *bear = put(players[1], "Test Bear");
    bear->setTapped(true);
    game->markCommandStart();
    game->setActivePlayer(1);
    EXPECT_TRUE(bear->getTapped());
}

TEST_F(T8_648UntapCounterTest, AnExertedPermanentKeepsItsCountersBecauseItDoesntUntapAnyway)
{
    startGame();
    put(players[0], "Test Winds");
    Server_Card *bear = put(players[1], "Test Bear");
    tapWith(bear, "WIND", 2);
    bear->setExerted(true);
    game->markCommandStart();
    game->setActivePlayer(1);
    EXPECT_EQ(counterOn(bear, "WIND"), 2);
    EXPECT_TRUE(bear->getTapped());
}

TEST_F(T8_648UntapCounterTest, AStaticHoldKeepsTheCountersBecauseThePermanentDoesntUntapAnyway)
{
    startGame();
    put(players[0], "Test Winds");
    put(players[1], "Test Freezer");
    Server_Card *bear = put(players[1], "Test Bear");
    tapWith(bear, "WIND", 2);
    game->markCommandStart();
    game->setActivePlayer(1);
    EXPECT_EQ(counterOn(bear, "WIND"), 2);
    EXPECT_TRUE(bear->getTapped());
}

TEST_F(T8_648UntapCounterTest, APhasedOutHolderReplacesNothing)
{
    startGame();
    Server_Card *winds = put(players[0], "Test Winds");
    winds->setPhasedOut(true);
    Server_Card *bear = put(players[1], "Test Bear");
    tapWith(bear, "WIND", 2);
    game->markCommandStart();
    game->setActivePlayer(1);
    EXPECT_EQ(counterOn(bear, "WIND"), 2);
    EXPECT_FALSE(bear->getTapped());
}

TEST_F(T8_648UntapCounterTest, TheReasonsAreGone)
{
    for (const char *key : {"winds", "leech"}) {
        const rules::CardScript script = rules::CardScript::parse(QString::fromLatin1([&]() -> const char * {
            for (const auto &[path, text] : kScripts) {
                if (qstrcmp(path, key) == 0) {
                    return text;
                }
            }
            return "";
        }()));
        const rules::FaceSupport support = rules::checkSupport(script.faces.value(0));
        EXPECT_FALSE(support.vetoed) << support.vetoReasons.join(QLatin1Char(',')).toStdString();
        EXPECT_FALSE(support.vetoReasons.join(QLatin1Char(',')).contains(QStringLiteral("Untap.RemoveCounter"))) << key;
    }
}

} // namespace
