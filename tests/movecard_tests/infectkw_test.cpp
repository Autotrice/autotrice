/** @file infectkw_test.cpp
 *  @brief Infect keyword forms: Infect keyword forms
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
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_deal_combat_damage.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_declare_blocker.pb.h>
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
    {"rat", "Name:Test Plague Rat\nManaCost:1 B\nTypes:Creature Rat\nPT:2/2\nK:Infect\n"},
    {"banner", "Name:Test Banner\nManaCost:2 B\nTypes:Enchantment\nS:Mode$ Continuous | Affected$ Creature.YouCtrl | "
               "AddKeyword$ Infect\n"},
    {"snake", "Name:Test Snake\nManaCost:1 B\nTypes:Creature Snake\nPT:2/2\nK:Toxic:1\n"},
    // #2992: Melira, the Living Cure's line, which the server can't apply.
    {"oddity", "Name:Test Oddity\nManaCost:G\nTypes:Enchantment\n"
               "R:Event$ AddCounter | ActiveZones$ Battlefield | ValidCard$ Creature.YouCtrl | "
               "ReplaceWith$ Mystery | Description$ something odd\n"
               "SVar:Mystery:DB$ Draw | NumCards$ 1\n"},
    {"cure", "Name:Test Cure\nManaCost:G W\nTypes:Creature Human\nPT:3/3\n"
             "R:Event$ AddCounter | ActiveZones$ Battlefield | ValidPlayer$ You | ValidCounterType$ POISON | "
             "ReplaceWith$ OnlyOnePoison | Description$ only one\n"
             "SVar:OnlyOnePoison:DB$ ReplaceCounter | ValidCounterType$ POISON | Amount$ 1 | "
             "SubAbility$ DBImmediateTrigger\n"
             "SVar:DBImmediateTrigger:DB$ ImmediateTrigger | Static$ True | Execute$ TrigEffect | "
             "AfterReplacement$ True\n"
             "SVar:TrigEffect:DB$ Effect | StaticAbilities$ NoMorePoison\n"
             "SVar:NoMorePoison:Mode$ CantPutCounter | ValidPlayer$ You | CounterType$ POISON\n"},
    {"ram", "Name:Test Ram\nManaCost:1 R\nTypes:Creature Goblin\nPT:2/2\nK:Wither\n"},
    {"guard", "Name:Test Guard\nManaCost:2 W\nTypes:Creature Human\nPT:2/6\n"
              "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ You | ReplaceWith$ DmgSelf | "
              "DamageTarget$ Self\n"
              "SVar:DmgSelf:DB$ ReplaceEffect | VarName$ Affected | VarValue$ Self | VarType$ Card\n"},
    // Goblin Psychopath's line: the next combat damage your creature deals is dealt to you instead.
    {"backfire", "Name:Test Backfire\nManaCost:R\nTypes:Instant\n"
                 "A:SP$ Effect | ReplacementEffects$ EventDamageDone\n"
                 "SVar:EventDamageDone:Event$ DamageDone | ValidSource$ Creature.YouCtrl | DamageTarget$ You | "
                 "ReplaceWith$ DamageYou | IsCombat$ True\n"
                 "SVar:DamageYou:DB$ ReplaceEffect | VarName$ Affected | VarValue$ You | VarType$ Player | "
                 "SubAbility$ ExileEffect\n"
                 "SVar:ExileEffect:DB$ ChangeZone | Defined$ Self | Origin$ Command | Destination$ Exile\n"},
    {"outcast", "Name:Test Outcast\nManaCost:1 G\nTypes:Creature Human\nPT:2/2\n"
                "S:Mode$ CantPutCounter | ValidPlayer$ You | CounterType$ POISON | Description$ no poison\n"},
    {"winder", "Name:Test Winder\nManaCost:B G\nTypes:Creature Snake\nPT:2/3\n"
               "R:Event$ AddCounter | ActiveZones$ Battlefield | ValidPlayer$ You | "
               "ReplaceWith$ AddOneMoreCounters | Description$ one more\n"
               "SVar:AddOneMoreCounters:DB$ ReplaceCounter | Amount$ X\n"
               "SVar:X:ReplaceCount$CounterNum/Plus.1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Test Bear", "main");
        deck.addCard("Test Plague Rat", "main");
        deck.addCard("Test Banner", "main");
        for (const char *name : {"Test Snake", "Test Cure", "Test Oddity", "Test Outcast", "Test Winder", "Test Ram",
                                 "Test Guard", "Test Backfire"}) {
            deck.addCard(name, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class InfectkwTest : public ::testing::Test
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

    static Server_Card *table(Server_Player *player, const QString &name)
    {
        Server_Card *card = put(player, name);
        if (card && (name == "Test Bear" || name == "Test Plague Rat" || name == "Test Snake" || name == "Test Ram")) {
            card->setPT("2/2");
        }
        return card;
    }

    /// Player 0 attacks player 1 with @p attacker; @p blocker (player 1) blocks it when given. Blocks confirmed.
    void attack(Server_Card *attacker, Server_Card *blocker = nullptr)
    {
        game->setActivePhase(5);
        ResponseContainer rc(0);
        GameEventStorage a;
        Command_DeclareAttacker da;
        da.set_card_id(attacker->getId());
        da.set_defender_player_id(1);
        da.set_defender_card_id(-1);
        ASSERT_EQ(players[0]->cmdDeclareAttacker(da, rc, a), Response::RespOk);
        Command_ConfirmCombat ca;
        ca.set_step(Command_ConfirmCombat::ATTACKERS);
        ASSERT_EQ(players[0]->cmdConfirmCombat(ca, rc, a), Response::RespOk);
        game->setActivePhase(6);
        if (blocker) {
            Command_DeclareBlocker db;
            db.set_card_id(blocker->getId());
            db.set_attacker_player_id(0);
            db.set_attacker_card_id(attacker->getId());
            ASSERT_EQ(players[1]->cmdDeclareBlocker(db, rc, a), Response::RespOk);
        }
        Command_ConfirmCombat cb;
        cb.set_step(Command_ConfirmCombat::BLOCKERS);
        ASSERT_EQ(players[1]->cmdConfirmCombat(cb, rc, a), Response::RespOk);
    }

    Response::ResponseCode deal(GameEventStorage &ges)
    {
        ResponseContainer rc(0);
        return players[0]->cmdDealCombatDamage(Command_DealCombatDamage(), rc, ges);
    }

    /// What the last combat notice says: why the damage was refused, or what was dealt.
    static QString noticeOf(const GameEventStorage &ges)
    {
        QString text;
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                const Event_GameLogNotice &notice = event.GetExtension(Event_GameLogNotice::ext);
                if (notice.notice_type() == Event_GameLogNotice::COMBAT_REFUSED ||
                    notice.notice_type() == Event_GameLogNotice::COMBAT_DAMAGE_DEALT) {
                    text = QString::fromStdString(notice.reason());
                }
            }
        }
        return text;
    }

    int poisonOf(Server_Player *player) const
    {
        const int id = player->getPoisonCounterId();
        return id == -1 ? 0 : player->getCounters().value(id)->getCount();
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

TEST_F(InfectkwTest, PrintedInfectPoisonsAndUndoRestores)
{
    startGame(true);
    Server_Card *rat = table(players[0], "Test Plague Rat");
    attack(rat);
    GameEventStorage ges;
    ASSERT_EQ(deal(ges), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
    EXPECT_EQ(poisonOf(players[1]), 2);
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_EQ(poisonOf(players[1]), 0);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
}

TEST_F(InfectkwTest, InfectGrantedByAStaticPoisons)
{
    startGame(true);
    table(players[0], "Test Banner");
    Server_Card *bear = table(players[0], "Test Bear");
    attack(bear);
    GameEventStorage ges;
    ASSERT_EQ(deal(ges), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
    EXPECT_EQ(poisonOf(players[1]), 2);
}

TEST_F(InfectkwTest, WithoutTheStaticABearDealsPlainDamage)
{
    startGame(true);
    Server_Card *bear = table(players[0], "Test Bear");
    attack(bear);
    GameEventStorage ges;
    ASSERT_EQ(deal(ges), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 38);
    EXPECT_EQ(poisonOf(players[1]), 0);
}

/// I9: infect damage from a commander poisons the player and counts as commander damage, without costing life;
/// undoing it restores both counters and the life total.
TEST_F(InfectkwTest, CommanderWithInfectPoisonsAndRecordsCommanderDamage)
{
    startGame(true);
    Server_Card *rat = table(players[0], "Test Plague Rat");
    GameEventStorage reg;
    players[0]->registerCommander(rat, &reg, true);
    const int counterId = players[1]->getCommanderDamageCounterId(rat);
    ASSERT_NE(counterId, -1);
    attack(rat);
    GameEventStorage ges;
    ASSERT_EQ(deal(ges), Response::RespOk);
    EXPECT_EQ(poisonOf(players[1]), 2);
    EXPECT_EQ(players[1]->getCounters().value(counterId)->getCount(), 2);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_EQ(poisonOf(players[1]), 0);
    EXPECT_EQ(players[1]->getCounters().value(counterId)->getCount(), 0);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
}

TEST_F(InfectkwTest, AutomationOffRefusesTheDeal)
{
    startGame(true, false);
    table(players[0], "Test Plague Rat");
    GameEventStorage ges;
    EXPECT_EQ(deal(ges), Response::RespFunctionNotAllowed);
    EXPECT_EQ(poisonOf(players[1]), 0);
}

TEST_F(InfectkwTest, UnreadCounterLineLeavesInfectAndToxicCombatDamageToThePlayers)
{
    for (const char *name : {"Test Plague Rat", "Test Snake"}) {
        SCOPED_TRACE(name);
        startGame(true);
        table(players[1], "Test Cure");
        attack(table(players[0], name));
        GameEventStorage ges;
        EXPECT_EQ(deal(ges), Response::RespContextError);
        EXPECT_TRUE(noticeOf(ges).contains("Test Cure changes how counters are put")) << noticeOf(ges).toStdString();
        EXPECT_EQ(poisonOf(players[1]), 0);
        EXPECT_EQ(players[1]->getLifeTotal(), 40);
        delete game;
        game = nullptr;
        for (int i = 0; i < 3; ++i) {
            delete uis[i];
            uis[i] = new QuietUserInterface(&server, users[i]);
        }
    }
}

TEST_F(InfectkwTest, UnreadCounterLineDoesNotStopPlainCombatDamage)
{
    startGame(true);
    table(players[1], "Test Cure");
    attack(table(players[0], "Test Bear"));
    GameEventStorage ges;
    ASSERT_EQ(deal(ges), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 38);
}

TEST_F(InfectkwTest, CounterLinesApplyToPoisonFromCombatDamage)
{
    startGame(true);
    table(players[1], "Test Winder");
    attack(table(players[0], "Test Plague Rat"));
    GameEventStorage ges;
    ASSERT_EQ(deal(ges), Response::RespOk);
    EXPECT_EQ(poisonOf(players[1]), 3) << "two, plus one";
    EXPECT_TRUE(noticeOf(ges).contains("gets 3 poison")) << noticeOf(ges).toStdString();
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_EQ(poisonOf(players[1]), 0);
}

TEST_F(InfectkwTest, CounterLinesApplyToPoisonFromToxic)
{
    startGame(true);
    table(players[1], "Test Winder");
    attack(table(players[0], "Test Snake"));
    GameEventStorage ges;
    ASSERT_EQ(deal(ges), Response::RespOk);
    EXPECT_EQ(poisonOf(players[1]), 2) << "one, plus one";
    EXPECT_EQ(players[1]->getLifeTotal(), 38);
}

/// The player can't get poison counters, but the commander's damage is still dealt and counted.
TEST_F(InfectkwTest, NoPoisonForAPlayerWhoCantGetItButCommanderDamageCounts)
{
    startGame(true);
    table(players[1], "Test Outcast");
    Server_Card *rat = table(players[0], "Test Plague Rat");
    GameEventStorage reg;
    players[0]->registerCommander(rat, &reg, true);
    const int counterId = players[1]->getCommanderDamageCounterId(rat);
    ASSERT_NE(counterId, -1);
    attack(rat);
    GameEventStorage ges;
    ASSERT_EQ(deal(ges), Response::RespOk);
    EXPECT_EQ(poisonOf(players[1]), 0);
    EXPECT_EQ(players[1]->getCounters().value(counterId)->getCount(), 2);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_EQ(players[1]->getCounters().value(counterId)->getCount(), 0);
}

/// The damage is aimed at the player, where wither puts no counters, and lands on a creature, where it does.
TEST_F(InfectkwTest, RedirectedWitherCombatDamageChecksCounterLinesWhereItLands)
{
    for (const bool unread : {false, true}) {
        SCOPED_TRACE(unread);
        startGame(true);
        Server_Card *guard = put(players[1], "Test Guard");
        guard->setPT("2/6");
        if (unread) {
            table(players[1], "Test Oddity");
        } else {
            table(players[1], "Test Cure"); // about poison only
        }
        attack(table(players[0], "Test Ram"));
        GameEventStorage ges;
        EXPECT_EQ(deal(ges), unread ? Response::RespContextError : Response::RespOk);
        EXPECT_EQ(noticeOf(ges).contains("Test Oddity changes how counters are put"), unread)
            << noticeOf(ges).toStdString();
        EXPECT_EQ(guard->getCounter(guard->counterIdForType("M1M1")), unread ? 0 : 2);
        EXPECT_EQ(players[1]->getLifeTotal(), 40);
        delete game;
        game = nullptr;
        for (int i = 0; i < 3; ++i) {
            delete uis[i];
            uis[i] = new QuietUserInterface(&server, users[i]);
        }
    }
}

/// A blocked toxic creature's damage is sent to its controller, who would get the poison.
TEST_F(InfectkwTest, RedirectedToxicCombatDamageChecksCounterLinesWhereItLands)
{
    startGame(true);
    table(players[0], "Test Cure");
    Server_Card *snake = table(players[0], "Test Snake");
    Server_Card *bear = table(players[1], "Test Bear");
    Server_Card *spell = put(players[0], "Test Backfire", ZoneNames::STACK);
    GameEventStorage cast;
    ASSERT_EQ(resolve(players[0], spell, cast), Response::RespOk);
    attack(snake, bear);
    GameEventStorage ges;
    EXPECT_EQ(deal(ges), Response::RespContextError);
    EXPECT_TRUE(noticeOf(ges).contains("Test Cure changes how counters are put")) << noticeOf(ges).toStdString();
    EXPECT_EQ(poisonOf(players[0]), 0);
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
    EXPECT_EQ(snake->getDamage(), 0);
    EXPECT_EQ(bear->getDamage(), 0);
}

/// #3019: a blocked infect creature's damage sent to its controller poisons them instead of costing life.
TEST_F(InfectkwTest, RedirectedInfectCombatDamagePoisonsInsteadOfCostingLife)
{
    for (const bool granted : {false, true}) {
        SCOPED_TRACE(granted);
        startGame(true);
        if (granted) {
            table(players[0], "Test Banner");
        }
        Server_Card *attacker = table(players[0], granted ? "Test Bear" : "Test Plague Rat");
        Server_Card *bear = table(players[1], "Test Bear");
        Server_Card *spell = put(players[0], "Test Backfire", ZoneNames::STACK);
        GameEventStorage cast;
        ASSERT_EQ(resolve(players[0], spell, cast), Response::RespOk);
        attack(attacker, bear);
        GameEventStorage ges;
        ASSERT_EQ(deal(ges), Response::RespOk);
        EXPECT_EQ(poisonOf(players[0]), 2);
        EXPECT_EQ(players[0]->getLifeTotal(), 40);
        EXPECT_EQ(players[1]->getLifeTotal(), 40);
        EXPECT_EQ(bear->getCounter(bear->counterIdForType("M1M1")), 0);
        EXPECT_EQ(bear->getDamage(), 0);
        EXPECT_TRUE(noticeOf(ges).contains("gets 2 poison")) << noticeOf(ges).toStdString();
        GameEventStorage undo;
        ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
        EXPECT_EQ(poisonOf(players[0]), 0);
        EXPECT_EQ(players[0]->getLifeTotal(), 40);
        delete game;
        game = nullptr;
        for (int i = 0; i < 3; ++i) {
            delete uis[i];
            uis[i] = new QuietUserInterface(&server, users[i]);
        }
    }
}

/// #3019 / #2992: a blocked infect creature's damage redirected to its controller checks counter lines there.
TEST_F(InfectkwTest, RedirectedInfectCombatDamageChecksCounterLinesWhereItLands)
{
    startGame(true);
    table(players[0], "Test Cure");
    Server_Card *rat = table(players[0], "Test Plague Rat");
    Server_Card *bear = table(players[1], "Test Bear");
    Server_Card *spell = put(players[0], "Test Backfire", ZoneNames::STACK);
    GameEventStorage cast;
    ASSERT_EQ(resolve(players[0], spell, cast), Response::RespOk);
    attack(rat, bear);
    GameEventStorage ges;
    EXPECT_EQ(deal(ges), Response::RespContextError);
    EXPECT_TRUE(noticeOf(ges).contains("Test Cure changes how counters are put")) << noticeOf(ges).toStdString();
    EXPECT_EQ(poisonOf(players[0]), 0);
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
    EXPECT_EQ(bear->getCounter(bear->counterIdForType("M1M1")), 0);
}

/// #2992, #4679: hand-sent damage redirected to a player checks the counter lines there too.
TEST_F(InfectkwTest, RedirectedHandSentToxicDamageChecksCounterLinesWhereItLands)
{
    startGame(true);
    table(players[0], "Test Cure");
    Server_Card *snake = table(players[0], "Test Snake");
    Server_Card *spell = put(players[0], "Test Backfire", ZoneNames::STACK);
    GameEventStorage cast;
    ASSERT_EQ(resolve(players[0], spell, cast), Response::RespOk);
    attack(snake, nullptr);
    Command_DealCombatDamage cmd;
    auto *a = cmd.add_assignments();
    a->set_source_player_id(0);
    a->set_source_card_id(snake->getId());
    a->set_target_player_id(1);
    a->set_target_card_id(-1);
    a->set_amount(2);
    GameEventStorage ges;
    ResponseContainer rc(0);
    EXPECT_EQ(players[0]->cmdDealCombatDamage(cmd, rc, ges), Response::RespContextError);
    EXPECT_EQ(poisonOf(players[0]), 0);
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
}

/// #3019, #4679: hand-sent infect damage redirected to a player is poison (CR 702.90b), whatever flag is sent.
TEST_F(InfectkwTest, RedirectedHandSentInfectDamageGivesPoisonWhateverIsSent)
{
    struct Case
    {
        bool blocked;
        bool poison;
    };
    for (const Case &c : {Case{false, false}, Case{false, true}, Case{true, false}}) {
        SCOPED_TRACE(c.blocked);
        SCOPED_TRACE(c.poison);
        startGame(true);
        Server_Card *rat = table(players[0], "Test Plague Rat");
        Server_Card *bear = c.blocked ? table(players[1], "Test Bear") : nullptr;
        Server_Card *spell = put(players[0], "Test Backfire", ZoneNames::STACK);
        GameEventStorage cast;
        ASSERT_EQ(resolve(players[0], spell, cast), Response::RespOk);
        attack(rat, bear);
        Command_DealCombatDamage cmd;
        auto *a = cmd.add_assignments();
        a->set_source_player_id(0);
        a->set_source_card_id(rat->getId());
        a->set_target_player_id(1);
        a->set_target_card_id(bear ? bear->getId() : -1);
        a->set_amount(2);
        a->set_poison(c.poison);
        if (bear) { // CR 510.1: the blocker assigns its damage too
            auto *back = cmd.add_assignments();
            back->set_source_player_id(1);
            back->set_source_card_id(bear->getId());
            back->set_target_player_id(0);
            back->set_target_card_id(rat->getId());
            back->set_amount(2);
        }
        GameEventStorage ges;
        ResponseContainer rc(0);
        ASSERT_EQ(players[0]->cmdDealCombatDamage(cmd, rc, ges), Response::RespOk);
        EXPECT_EQ(poisonOf(players[0]), 2);
        EXPECT_EQ(players[0]->getLifeTotal(), 40);
        delete game;
        game = nullptr;
        for (int i = 0; i < 3; ++i) {
            delete uis[i];
            uis[i] = new QuietUserInterface(&server, users[i]);
        }
    }
}

} // namespace
