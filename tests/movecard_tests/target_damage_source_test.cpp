/** @file target_damage_source_test.cpp
 *  @brief Tests for TARGET-DAMAGE-SOURCE: DealDamage's DamageSource$ Targeted / ParentTarget names a card an earlier
 *         targeted link chose (a bite). Its power and keywords decide the damage, and the amount reads its power.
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
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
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

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"golem", "Name:Test Golem\nManaCost:4\nTypes:Creature Golem\nPT:4/4\n"},
    {"snake", "Name:Test Snake\nManaCost:1 G\nTypes:Creature Snake\nPT:1/1\nK:Deathtouch\n"},
    {"excessbite", "Name:Test Excess Bite\nManaCost:G\nTypes:Instant\n"
                   "A:SP$ TargetOnly | ValidTgts$ Creature.YouCtrl | SubAbility$ DBDmg\n"
                   "SVar:DBDmg:DB$ DealDamage | ValidTgts$ Creature.YouDontCtrl | NumDmg$ 2 | "
                   "DamageSource$ ParentTarget | ExcessSVar$ Excess | SubAbility$ DBGain\n"
                   "SVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ Excess\n"},
    {"wolf", "Name:Test Wolf\nManaCost:1 G\nTypes:Creature Wolf\nPT:3/3\n"},
    {"bite", "Name:Test Bite\nManaCost:G\nTypes:Instant\n"
             "A:SP$ TargetOnly | ValidTgts$ Creature.YouCtrl+untapped | SubAbility$ DBDmg\n"
             "SVar:DBDmg:DB$ DealDamage | ValidTgts$ Creature.YouDontCtrl | NumDmg$ X | DamageSource$ ParentTarget\n"
             "SVar:X:ParentTargeted$CardPower\n"},
    {"growbite",
     "Name:Test Growbite\nManaCost:G\nTypes:Instant\n"
     "A:SP$ PutCounter | ValidTgts$ Creature.YouCtrl | CounterType$ P1P1 | SubAbility$ DBDmg\n"
     "SVar:DBDmg:DB$ DealDamage | ValidTgts$ Creature.YouDontCtrl | NumDmg$ X | DamageSource$ ParentTarget\n"
     "SVar:X:ParentTargeted$CardPower\n"},
};

/// Real Forge scripts (FORGE_CARDSFOLDER), by file; the tests skip when it is unset.
const char *kRealCards[] = {"s/stump_stomp_burnwillow_clearing.txt", "b/backlash.txt", "a/archdruids_charm.txt"};
const char *kRealNames[] = {"Stump Stomp", "Backlash", "Archdruid's Charm"};

QString realScript(const QString &file)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    QFile f(folder + "/" + file);
    return !folder.isEmpty() && f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 6; ++i) {
        for (const char *name :
             {"Test Bear", "Test Golem", "Test Snake", "Test Wolf", "Test Bite", "Test Growbite", "Test Excess Bite"}) {
            deck.addCard(name, "main");
        }
    }
    if (!realScript(kRealCards[0]).isEmpty()) {
        for (const char *name : kRealNames) {
            deck.addCard(name, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class TargetDamageSourceTest : public ::testing::Test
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
        for (const char *file : kRealCards) {
            if (const QString text = realScript(file); !text.isEmpty()) {
                server.library.addScript(file, text);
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

} // namespace

namespace
{
class TargetDamageSourceFlowTest : public TargetDamageSourceTest
{
protected:
    bool haveReal() const
    {
        return !realScript(kRealCards[0]).isEmpty();
    }
    /// Casts @p name on the stack of player 0 and draws one arrow per target, in order.
    Server_Card *cast(const char *name, std::initializer_list<Server_ArrowTarget *> targets)
    {
        Server_Card *spell = put(players[0], name, ZoneNames::STACK);
        for (Server_ArrowTarget *t : targets) {
            EXPECT_EQ(arrow(players[0], spell, t), Response::RespOk);
        }
        return spell;
    }
};
} // namespace

TEST_F(TargetDamageSourceFlowTest, SupportCheck)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    const QMap<QString, QString> svars{{"X", "ParentTargeted$CardPower"}, {"Y", "Targeted$CardPower"}};
    const auto link = [&](const char *text, bool earlierTarget) {
        return checkAbilityLink(ScriptAbility::parse(text), false, &svars, {}, earlierTarget);
    };
    EXPECT_EQ(link("DB$ DealDamage | ValidTgts$ Creature | NumDmg$ X | DamageSource$ ParentTarget", true),
              QStringList{});
    EXPECT_EQ(link("DB$ DealDamage | Defined$ TargetedController | NumDmg$ Y | DamageSource$ Targeted", true),
              QStringList{});
    // The link's own arrows never name its source, and with no earlier targeted link there is nothing to read.
    EXPECT_FALSE(
        link("DB$ DealDamage | ValidTgts$ Creature | NumDmg$ X | DamageSource$ ParentTarget", false).isEmpty());
    EXPECT_FALSE(link("DB$ DealDamage | ValidTgts$ Creature | NumDmg$ 2 | DamageSource$ Targeted", true).isEmpty());
    EXPECT_FALSE(
        link("DB$ DealDamage | ValidTgts$ Creature | NumDmg$ 2 | DamageSource$ TriggeredTarget", true).isEmpty());
}

TEST_F(TargetDamageSourceFlowTest, RealCardsReadTheirSource)
{
    if (!haveReal()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    for (const char *name : kRealNames) {
        const auto lookup = server.library.find(name);
        ASSERT_TRUE(lookup) << name;
        for (const auto &ability : rules::checkSupport(lookup.script->faces[lookup.face]).abilities) {
            for (const QString &reason : ability.reasons) {
                EXPECT_FALSE(reason.contains("DamageSource")) << name << " " << reason.toStdString();
                EXPECT_FALSE(reason.contains("NumDmg")) << name << " " << reason.toStdString();
            }
        }
    }
}

TEST_F(TargetDamageSourceFlowTest, RealStumpStompBitesWithThePowerOfItsSourceAndUndoRestores)
{
    if (!haveReal()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame();
    Server_Card *wolf = put(players[0], "Test Wolf", ZoneNames::TABLE);
    Server_Card *golem = put(players[1], "Test Golem", ZoneNames::TABLE);
    Server_Card *spell = cast("Stump Stomp", {wolf, golem});
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(golem->getDamage(), 3);
    EXPECT_EQ(wolf->getDamage(), 0);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(golem->getDamage(), 0);
}

TEST_F(TargetDamageSourceFlowTest, RealBacklashTapsAndTheCreatureHurtsItsController)
{
    if (!haveReal()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame();
    Server_Card *golem = put(players[1], "Test Golem", ZoneNames::TABLE);
    const int before = life(players[1]);
    Server_Card *spell = cast("Backlash", {golem});
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_TRUE(golem->getTapped());
    EXPECT_EQ(life(players[1]), before - 4);
    EXPECT_EQ(life(players[0]), before);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_FALSE(golem->getTapped());
    EXPECT_EQ(life(players[1]), before);
}

TEST_F(TargetDamageSourceFlowTest, CounterPutEarlierCountsTowardTheSourcesPower)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *golem = put(players[1], "Test Golem", ZoneNames::TABLE);
    Server_Card *spell = cast("Test Growbite", {bear, golem});
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(golem->getDamage(), 3); // 2/2 with the new +1/+1 counter
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(golem->getDamage(), 0);
    int counters = 0;
    for (const int n : bear->getCounters()) {
        counters += n;
    }
    EXPECT_EQ(counters, 0);
}

TEST_F(TargetDamageSourceFlowTest, DeathtouchOfTheChosenSourceIsLethal)
{
    startGame();
    Server_Card *snake = put(players[0], "Test Snake", ZoneNames::TABLE);
    Server_Card *golem = put(players[1], "Test Golem", ZoneNames::TABLE);
    Server_Card *spell = cast("Test Bite", {snake, golem});
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Golem"), 0); // 1 deathtouch damage (CR 702.2b)
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Golem"), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(golem->getDamage(), 0);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Golem"), 1);
}

TEST_F(TargetDamageSourceFlowTest, DeathtouchMakesTheExcessOfADamageSourceStartAtOne)
{
    startGame();
    Server_Card *snake = put(players[0], "Test Snake", ZoneNames::TABLE);
    Server_Card *golem = put(players[1], "Test Golem", ZoneNames::TABLE);
    Server_Card *spell = cast("Test Excess Bite", {snake, golem});
    const int before = life(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_TRUE(refusalOf(ges).isEmpty()) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Golem"), 1) << "Deathtouch makes the damage lethal";
    EXPECT_EQ(life(players[0]), before + 1) << "only 1 of the 2 damage is needed for Deathtouch to be lethal";
}

TEST_F(TargetDamageSourceFlowTest, IllegalSourceDealsNoDamageButTheSpellStillResolves)
{
    startGame();
    Server_Card *wolf = put(players[0], "Test Wolf", ZoneNames::TABLE);
    Server_Card *golem = put(players[1], "Test Golem", ZoneNames::TABLE);
    Server_Card *spell = cast("Test Bite", {wolf, golem});
    wolf->setTapped(true); // no longer an untapped creature: an illegal target (608.2b)
    GameEventStorage ges;
    EXPECT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_TRUE(refusalOf(ges).isEmpty()) << refusalOf(ges).toStdString();
    EXPECT_EQ(golem->getDamage(), 0);
    EXPECT_EQ(spell->getZone()->getName(), QString(ZoneNames::GRAVE));
}

TEST_F(TargetDamageSourceFlowTest, AutomationOffAutomatesNothing)
{
    startGame(false);
    Server_Card *wolf = put(players[0], "Test Wolf", ZoneNames::TABLE);
    Server_Card *golem = put(players[1], "Test Golem", ZoneNames::TABLE);
    Server_Card *spell = cast("Test Bite", {wolf, golem});
    GameEventStorage ges;
    resolve(players[0], spell, ges);
    EXPECT_EQ(golem->getDamage(), 0);
    // Manual play still works: damage marked by hand.
    golem->setDamage(3);
    EXPECT_EQ(golem->getDamage(), 3);
}
