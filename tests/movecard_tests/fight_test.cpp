/** @file fight_test.cpp
 *  @brief Tests for Fight (MASS-S4): two targeted creatures deal damage equal to their power to each other,
 *         the support check, unknown power and deathtouch refusals, the arrow count and undo. Made-up cards.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/effect_support_utils.h"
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

#include <cstdint>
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
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// Grouped test: `RNG_Abstract *rng = nullptr;` is defined once for the group in movecard_rng.cpp.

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
    {"duel",
     "Name:Test Duel\nManaCost:1 G\nTypes:Instant\nA:SP$ Fight | ValidTgts$ Creature | TargetMin$ 2 | TargetMax$ 2\n"},
    {"chainduel", "Name:Test Chain Duel\nManaCost:1 G\nTypes:Instant\n"
                  "A:SP$ TargetOnly | ValidTgts$ Creature | TargetMin$ 2 | TargetMax$ 2 | SubAbility$ DBFight\n"
                  "SVar:DBFight:DB$ Fight | Defined$ Targeted\n"},
    {"stomp",
     "Name:Test Stomp\nManaCost:2 G\nTypes:Sorcery\n"
     "A:SP$ PutCounter | ValidTgts$ Creature.YouCtrl | CounterType$ P1P1 | CounterNum$ 1 | SubAbility$ DBFight\n"
     "SVar:DBFight:DB$ Fight | Defined$ ParentTarget | ValidTgts$ Creature.YouDontCtrl\n"},
    {"epic", "Name:Test Epic\nManaCost:1 G\nTypes:Sorcery\n"
             "A:SP$ Pump | ValidTgts$ Creature.YouCtrl | NumAtt$ +1 | NumDef$ +2 | SubAbility$ DBFight\n"
             "SVar:DBFight:DB$ Fight | Defined$ ParentTarget | ValidTgts$ Creature.YouDontCtrl\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"golem", "Name:Test Golem\nManaCost:4\nTypes:Creature Golem\nPT:4/4\n"},
    {"snake", "Name:Test Snake\nManaCost:1 G\nTypes:Creature Snake\nPT:1/1\nK:Deathtouch\n"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Test Duel", "main");
    deck.addCard("Test Chain Duel", "main");
    deck.addCard("Test Stomp", "main");
    deck.addCard("Test Epic", "main");
    for (int i = 0; i < 6; ++i) {
        deck.addCard("Test Bear", "main");
        deck.addCard("Test Golem", "main");
        deck.addCard("Test Snake", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class FightTest : public ::testing::Test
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

TEST_F(FightTest, SupportCheck)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("SP$ Fight | ValidTgts$ Creature | TargetMin$ 2 | TargetMax$ 2")),
              QStringList{});
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("SP$ Fight | ValidTgts$ Creature")).isEmpty());
    // TARGETS-NONE-2: Defined$ fighters, alone (two cards) or with one target.
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("SP$ Fight | Defined$ Self | ValidTgts$ Creature")), QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(
                  "DB$ Fight | Defined$ Self | ValidTgts$ Creature | TargetMin$ 0 | TargetMax$ 1")),
              QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ Fight | Defined$ Targeted")), QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ Fight | Defined$ Remembered")), QStringList{});
    // DEFINED-MORE (#221) resolves "A & B" Defined$ forms, so this link is accepted.
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ Fight | Defined$ Imprinted & Remembered")), QStringList{});
    EXPECT_FALSE(
        checkAbilityLink(ScriptAbility::parse("DB$ Fight | Defined$ TriggeredCardLKICopy | ValidTgts$ Creature"))
            .isEmpty());
    EXPECT_FALSE(
        checkAbilityLink(ScriptAbility::parse("DB$ Fight | Defined$ Targeted | ValidTgts$ Creature")).isEmpty());
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ Fight")), QStringList{}); // A1: reads Defined$ Self
    // #2542: Rivals' Duel's TargetsWithoutSameCreatureType$ True is checked against the drawn targets; only the True
    // flag is read.
    EXPECT_EQ(
        checkAbilityLink(ScriptAbility::parse(
            "SP$ Fight | ValidTgts$ Creature | TargetsWithoutSameCreatureType$ True | TargetMin$ 2 | TargetMax$ 2")),
        QStringList{});
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse("SP$ Fight | ValidTgts$ Creature | "
                                                      "TargetsWithoutSameCreatureType$ False | TargetMin$ 2 | "
                                                      "TargetMax$ 2"))
                    .contains(QStringLiteral("param:Fight.TargetsWithoutSameCreatureType")));
    EXPECT_FALSE(
        checkAbilityLink(ScriptAbility::parse("SP$ Fight | ValidTgts$ Any | TargetMin$ 2 | TargetMax$ 2")).isEmpty());
}

TEST_F(FightTest, EachDealsItsPowerToTheOtherAndUndo)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *golem = put(players[2], "Test Golem", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Duel", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    ASSERT_EQ(arrow(players[0], spell, golem), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Bear"), 1); // takes 4
    EXPECT_EQ(golem->getDamage(), 2);                               // takes 2
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(golem->getDamage(), 0);
}

TEST_F(FightTest, BothDieWhenEachIsLethalToTheOther)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *other = put(players[2], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Duel", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    ASSERT_EQ(arrow(players[0], spell, other), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Bear"), 1);
    EXPECT_EQ(count(players[2], ZoneNames::GRAVE, "Test Bear"), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(count(players[2], ZoneNames::TABLE, "Test Bear"), 1);
}

TEST_F(FightTest, PowerIsReadWhenTheSpellResolves)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *golem = put(players[2], "Test Golem", ZoneNames::TABLE);
    bear->setPT(QStringLiteral("0/9")); // a manual or static change: the fight reads the P/T the board shows
    Server_Card *spell = put(players[0], "Test Duel", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    ASSERT_EQ(arrow(players[0], spell, golem), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(bear->getDamage(), 4);
    EXPECT_EQ(golem->getDamage(), 0);
}

TEST_F(FightTest, UnknownPowerRefuses)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *golem = put(players[2], "Test Golem", ZoneNames::TABLE);
    bear->setPT(QStringLiteral("*/*"));
    Server_Card *spell = put(players[0], "Test Duel", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    ASSERT_EQ(arrow(players[0], spell, golem), Response::RespOk);
    GameEventStorage ges;
    EXPECT_EQ(resolve(players[0], spell, ges), Response::RespContextError);
    EXPECT_TRUE(refusalOf(ges).contains("power")) << refusalOf(ges).toStdString();
    EXPECT_EQ(golem->getDamage(), 0);
    EXPECT_EQ(bear->getDamage(), 0);
}

TEST_F(FightTest, DeathtouchDamageIsLethal)
{
    // FIGHT-KEYWORDS: deathtouch is applied now (fight_keywords_test covers the other keywords).
    startGame();
    Server_Card *snake = put(players[1], "Test Snake", ZoneNames::TABLE);
    Server_Card *golem = put(players[2], "Test Golem", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Duel", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, snake), Response::RespOk);
    ASSERT_EQ(arrow(players[0], spell, golem), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[2], ZoneNames::GRAVE, "Test Golem"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Snake"), 1);
}

TEST_F(FightTest, OneTargetIsRefusedNamingTheCount)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Duel", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    EXPECT_EQ(resolve(players[0], spell, ges), Response::RespContextError);
    EXPECT_TRUE(refusalOf(ges).contains("needs 2 targets")) << refusalOf(ges).toStdString();
    EXPECT_EQ(bear->getDamage(), 0);
}

TEST_F(FightTest, DefinedTargetedFightsTheEarlierLinksTwoTargets)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *golem = put(players[2], "Test Golem", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Chain Duel", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    ASSERT_EQ(arrow(players[0], spell, golem), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Bear"), 1);
    EXPECT_EQ(golem->getDamage(), 2);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(golem->getDamage(), 0);
}

TEST_F(FightTest, CounterPlacedEarlierInTheResolveCountsForTheFight)
{
    startGame();
    Server_Card *mine = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *theirs = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Stomp", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, mine), Response::RespOk);
    ASSERT_EQ(arrow(players[0], spell, theirs), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 1); // 3/3 takes 2 and survives
    EXPECT_EQ(mine->getDamage(), 2);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Bear"), 1); // takes 3
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(mine->getDamage(), 0);
    EXPECT_EQ(mine->getCounters().value(0, 0), 0);
}

TEST_F(FightTest, PumpBeforeTheFightCountsForTheFight)
{
    startGame();
    Server_Card *mine = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *theirs = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Epic", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, mine), Response::RespOk);
    ASSERT_EQ(arrow(players[0], spell, theirs), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 1); // 3/4 takes 2 and survives
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Bear"), 1); // takes 3
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(mine->getDamage(), 0);
}

TEST_F(FightTest, PlannedCounterAndPumpAreCountedOnceInTheDamage)
{
    for (const char *name : {"Test Stomp", "Test Epic"}) {
        startGame();
        Server_Card *mine = put(players[0], "Test Bear", ZoneNames::TABLE);
        Server_Card *golem = put(players[1], "Test Golem", ZoneNames::TABLE);
        Server_Card *spell = put(players[0], name, ZoneNames::STACK);
        ASSERT_EQ(arrow(players[0], spell, mine), Response::RespOk);
        ASSERT_EQ(arrow(players[0], spell, golem), Response::RespOk);
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
        EXPECT_EQ(golem->getDamage(), 3) << name; // the bear is 3/3 (counter) or 3/4 (pump), not more
        EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Bear"), 1) << name; // takes 4, toughness 3 or 4
        delete game;
        game = nullptr;
    }
}

TEST(FightPlanContext, LeavingIsFalseWhenTheContextHasNoIsLeaving)
{
    // A4: a context built without isLeaving (a replacement body's) must answer false, not throw bad_function_call.
    EffectPlanContext bare;
    EXPECT_FALSE(bare.leaving(nullptr));
    EffectPlanContext marked;
    marked.isLeaving = [](const Server_Card *c) { return c == nullptr; };
    EXPECT_TRUE(marked.leaving(nullptr));
}

TEST(FightPlanContext, LiveSubjectsKeepsEveryCardWhenTheContextHasNoIsLeaving)
{
    // A card is never dereferenced under Skip, so a stand-in address is enough to prove the empty callback isn't
    // called.
    auto *fake = reinterpret_cast<Server_Card *>(static_cast<std::uintptr_t>(0x10));
    EffectTarget target;
    target.card = fake;
    EffectPlanContext bare;
    QList<EffectTarget> kept;
    EXPECT_TRUE(effectsupport::liveSubjects(bare, {target}, effectsupport::LeavingPolicy::Skip, "x", kept).isEmpty());
    EXPECT_EQ(kept.size(), 1);
    EffectPlanContext marked;
    marked.isLeaving = [fake](const Server_Card *c) { return c == fake; };
    EXPECT_TRUE(effectsupport::liveSubjects(marked, {target}, effectsupport::LeavingPolicy::Skip, "x", kept).isEmpty());
    EXPECT_EQ(kept.size(), 0);
}

} // namespace
