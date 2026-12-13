/** @file prepared_designation_test.cpp
 *  @brief Tests for PREPARED-1 (CR 723): `AlterAttribute | Attributes$ Prepared` gives a permanent with a prepare spell
 *         the prepared designation (never one without a prepare spell, never twice), `Activate$ False` removes it,
 *         it ends when the permanent leaves the battlefield, survives a change of control and one undo restores it.
 *         Casting the copy stays manual. Three players. Made-up cards.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QList>
#include <QProcessEnvironment>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

class LowestRng : public RNG_Abstract
{
public:
    int calls = 0;
    unsigned int rand(int min, int) override
    {
        ++calls;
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
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"fox", "Name:Test Fox\nManaCost:2 W\nTypes:Creature Fox\nPT:2/3\nAlternateMode:Prepare\nALTERNATE\n\n"
            "Name:Test Hop\nManaCost:W\nTypes:Instant\nA:SP$ Pump | ValidTgts$ Creature | KW$ Flying\n"},
    {"ready", "Name:Test Ready\nManaCost:B\nTypes:Sorcery\nA:SP$ AlterAttribute | ValidTgts$ Creature | "
              "Attributes$ Prepared\n"},
    {"unready", "Name:Test Unready\nManaCost:B\nTypes:Sorcery\nA:SP$ AlterAttribute | ValidTgts$ Creature | "
                "Attributes$ Prepared | Activate$ False\n"},
    {"readyall", "Name:Test Ready All\nManaCost:B\nTypes:Sorcery\nA:SP$ AlterAttribute | Defined$ Valid "
                 "Creature.YouCtrl | Attributes$ Prepared\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Ready", "Test Ready", "Test Unready", "Test Ready All"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 4; ++i) {
        deck.addCard("Test Bear", "main");
        deck.addCard("Test Fox", "main");
    }
    for (int i = 0; i < 40; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class PreparedDesignationTest : public ::testing::Test
{
public:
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
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from hand or library to @p to and returns it.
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

    static void move(Server_Player *player, Server_Card *card, const char *from, const char *to)
    {
        CardToMove cardToMove;
        cardToMove.set_card_id(card->getId());
        GameEventStorage ges;
        ASSERT_EQ(player->moveCard(ges, zone(player, from), {&cardToMove}, zone(player, to), 0, 0), Response::RespOk);
    }

    static Server_Counter *counter(Server_Player *player, const QString &name)
    {
        for (Server_Counter *c : player->getCounters()) {
            if (c->getName() == name) {
                return c;
            }
        }
        return nullptr;
    }

    static int pool(Server_Player *player, const QString &name)
    {
        const Server_Counter *c = counter(player, name);
        return c ? c->getCount() : -1;
    }

    static void setPool(Server_Player *player, const QString &name, int value)
    {
        Server_Counter *c = counter(player, name);
        ASSERT_NE(c, nullptr);
        ASSERT_TRUE(c->setCount(value) || c->getCount() == value);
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

    static Response::ResponseCode
    answer(Server_Player *player, unsigned promptId, std::initializer_list<unsigned> options, GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(promptId);
        for (unsigned o : options) {
            cmd.add_option(o);
        }
        ResponseContainer rc(0);
        return player->cmdPromptResponse(cmd, rc, ges);
    }

    static int handSize(Server_Player *player)
    {
        return zone(player, ZoneNames::HAND)->getCards().size();
    }
};

Event_GameLogNotice noticeAbout(const GameEventStorage &ges, const QString &needle, bool &found)
{
    found = false;
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_GameLogNotice::ext)) {
            const Event_GameLogNotice &notice = event.GetExtension(Event_GameLogNotice::ext);
            if (QString::fromStdString(notice.reason()).contains(needle)) {
                found = true;
                return notice;
            }
        }
    }
    return {};
}

/// Casts @p name (put on the stack) at @p target and resolves it for @p p.
Response::ResponseCode castAt(PreparedDesignationTest &t, Server_Player *p, const QString &name, Server_Card *target,
                              GameEventStorage &ges)
{
    Server_Card *spell = PreparedDesignationTest::put(p, name, ZoneNames::STACK);
    EXPECT_NE(spell, nullptr);
    if (!spell) {
        return Response::RespInvalidCommand;
    }
    if (target) {
        Command_CreateArrow arrow;
        arrow.set_start_player_id(p->getPlayerId());
        arrow.set_start_zone(ZoneNames::STACK);
        arrow.set_start_card_id(spell->getId());
        arrow.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        arrow.set_target_zone(target->getZone()->getName().toStdString());
        arrow.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage arrowEvents;
        EXPECT_EQ(p->cmdCreateArrow(arrow, rc, arrowEvents), Response::RespOk);
    }
    (void)t;
    return PreparedDesignationTest::resolve(p, spell, ges);
}

TEST_F(PreparedDesignationTest, ACreatureWithAPrepareSpellBecomesPreparedAndNothingIsLeftToThePlayer)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *fox = put(p, "Test Fox");
    ASSERT_NE(fox, nullptr);
    EXPECT_FALSE(fox->isPrepared());
    GameEventStorage ges;
    ASSERT_EQ(castAt(*this, p, "Test Ready", fox, ges), Response::RespOk);
    EXPECT_TRUE(fox->isPrepared());
    bool found = false;
    noticeAbout(ges, "by hand", found);
    EXPECT_FALSE(found) << "casting the copy is automated now (PREPARED-3): no by-hand notice";
}

TEST_F(PreparedDesignationTest, APermanentWithoutAPrepareSpellStaysUnpreparedWithNoNotice)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *bear = put(p, "Test Bear");
    ASSERT_NE(bear, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(castAt(*this, p, "Test Ready", bear, ges), Response::RespOk);
    EXPECT_FALSE(bear->isPrepared());
    bool found = true;
    noticeAbout(ges, "by hand", found);
    EXPECT_FALSE(found);
}

TEST_F(PreparedDesignationTest, AlreadyPreparedIsNotPreparedAgainAndUndoRestoresTheFirstState)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *fox = put(p, "Test Fox");
    ASSERT_NE(fox, nullptr);
    GameEventStorage first;
    ASSERT_EQ(castAt(*this, p, "Test Ready", fox, first), Response::RespOk);
    ASSERT_TRUE(fox->isPrepared());
    GameEventStorage second;
    ASSERT_EQ(castAt(*this, p, "Test Ready", fox, second), Response::RespOk);
    bool found = true;
    noticeAbout(second, "by hand", found);
    EXPECT_FALSE(found) << "it already had the designation";
    GameEventStorage undoSecond;
    ASSERT_EQ(undoResolve(p, undoSecond), Response::RespOk);
    EXPECT_TRUE(fox->isPrepared()) << "undoing the second resolve leaves the first one's designation";
    GameEventStorage undoFirst;
    ASSERT_EQ(undoResolve(p, undoFirst), Response::RespOk);
    EXPECT_FALSE(fox->isPrepared()) << "one undo restores it";
}

TEST_F(PreparedDesignationTest, UnpreparingRemovesItAndOneUndoPutsItBack)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *fox = put(p, "Test Fox");
    ASSERT_NE(fox, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(castAt(*this, p, "Test Ready", fox, ges), Response::RespOk);
    ASSERT_TRUE(fox->isPrepared());
    GameEventStorage unprep;
    ASSERT_EQ(castAt(*this, p, "Test Unready", fox, unprep), Response::RespOk);
    EXPECT_FALSE(fox->isPrepared());
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(p, undo), Response::RespOk);
    EXPECT_TRUE(fox->isPrepared());
}

TEST_F(PreparedDesignationTest, UnpreparingAnUnpreparedPermanentChangesNothing)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *fox = put(p, "Test Fox");
    ASSERT_NE(fox, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(castAt(*this, p, "Test Unready", fox, ges), Response::RespOk);
    EXPECT_FALSE(fox->isPrepared());
}

TEST_F(PreparedDesignationTest, EachCreatureYouControlOnlyThoseWithAPrepareSpellBecomePrepared)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *fox = put(p, "Test Fox");
    Server_Card *bear = put(p, "Test Bear");
    Server_Card *theirFox = put(players[1], "Test Fox");
    ASSERT_TRUE(fox && bear && theirFox);
    GameEventStorage ges;
    ASSERT_EQ(castAt(*this, p, "Test Ready All", nullptr, ges), Response::RespOk);
    EXPECT_TRUE(fox->isPrepared());
    EXPECT_FALSE(bear->isPrepared());
    EXPECT_FALSE(theirFox->isPrepared());
}

TEST_F(PreparedDesignationTest, LeavingTheBattlefieldEndsItAndANewObjectIsNotPrepared)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *fox = put(p, "Test Fox");
    ASSERT_NE(fox, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(castAt(*this, p, "Test Ready", fox, ges), Response::RespOk);
    ASSERT_TRUE(fox->isPrepared());
    move(p, fox, ZoneNames::TABLE, ZoneNames::HAND);
    EXPECT_FALSE(fox->isPrepared());
    Server_Card *again = put(p, "Test Fox");
    ASSERT_NE(again, nullptr);
    EXPECT_FALSE(again->isPrepared());
}

TEST_F(PreparedDesignationTest, AChangeOfControlKeepsIt)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *fox = put(p, "Test Fox");
    ASSERT_NE(fox, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(castAt(*this, p, "Test Ready", fox, ges), Response::RespOk);
    ASSERT_TRUE(fox->isPrepared());
    const int id = fox->getId();
    CardToMove cardToMove;
    cardToMove.set_card_id(id);
    GameEventStorage moveEvents;
    ASSERT_EQ(p->moveCard(moveEvents, zone(p, ZoneNames::TABLE), {&cardToMove}, zone(players[2], ZoneNames::TABLE), 0, 0),
              Response::RespOk);
    Server_Card *theirs = nullptr;
    for (Server_Card *c : zone(players[2], ZoneNames::TABLE)->getCards()) {
        if (c->getName() == "Test Fox") {
            theirs = c;
        }
    }
    ASSERT_NE(theirs, nullptr);
    EXPECT_TRUE(theirs->isPrepared());
}

TEST_F(PreparedDesignationTest, AutomationOffAutomatesNothing)
{
    startGame(false, false);
    Server_Player *p = players[0];
    Server_Card *fox = put(p, "Test Fox");
    ASSERT_NE(fox, nullptr);
    Server_Card *spell = put(p, "Test Ready", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    resolve(p, spell, ges);
    EXPECT_FALSE(fox->isPrepared());
}

} // namespace
