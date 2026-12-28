/** @file condition_x_gate_test.cpp
 *  @brief CONDITION-GATE: a `ConditionDefined$ Targeted` gate whose selector reads SVar X (`Card.cmcLEX`), as on a
 *         "return it to the battlefield if its mana value is at most your experience, else to hand" chain.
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
#include <libcockatrice/rules/link_condition.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/trigger_mode.h>
#include <libcockatrice/rules/trigger_spec.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).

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

const char *kChain = "A:SP$ ChangeZone | ValidTgts$ Creature.YouOwn | Origin$ Graveyard | Destination$ Battlefield | "
                     "ConditionDefined$ Targeted | ConditionPresent$ Card.cmcLEX | SubAbility$ DBHand\n"
                     "SVar:DBHand:DB$ ChangeZone | Defined$ Targeted | Origin$ Graveyard | Destination$ Hand | "
                     "ConditionDefined$ Targeted | ConditionPresent$ Card.cmcGTX\n"
                     "SVar:X:Count$YourCountersExperience\n";

const std::string kRecall = std::string("Name:Test Recall\nManaCost:B\nTypes:Sorcery\n") + kChain;

const std::string kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"recall", kRecall},
    {"learn", "Name:Test Learn\nManaCost:G\nTypes:Sorcery\n"
              "A:SP$ PutCounter | Defined$ You | CounterType$ EXPERIENCE | CounterNum$ 2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Recall", "Test Learn"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 12; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ConditionXGateTest : public ::testing::Test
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
            server.library.addScript(QString::fromStdString(script[0]), QString::fromStdString(script[1]));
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

TEST_F(ConditionXGateTest, AboveTheExperienceCountTheCardGoesToHandAndUndoes)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::GRAVE);
    Server_Card *spell = put(players[0], "Test Recall", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    const int handBefore = count(players[0], ZoneNames::HAND, "Test Bear");
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[0], ZoneNames::HAND, "Test Bear"), handBefore + 1);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 0);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Bear"), 1);
}

TEST_F(ConditionXGateTest, WithinTheExperienceCountTheCardReturnsToTheBattlefield)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::GRAVE); // before Learn lands in the graveyard
    Server_Card *learn = put(players[0], "Test Learn", ZoneNames::STACK);
    GameEventStorage learned;
    ASSERT_EQ(resolve(players[0], learn, learned), Response::RespOk) << refusalOf(learned).toStdString();
    Server_Card *spell = put(players[0], "Test Recall", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    const int handBefore = count(players[0], ZoneNames::HAND, "Test Bear");
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::HAND, "Test Bear"), handBefore);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Bear"), 0);
}

TEST(ConditionXGateSupportTest, TheChainIsSupportedAndAnXAnEarlierEffectMayChangeIsNot)
{
    rules::CardScriptLibrary library;
    library.addScript("recall", QString::fromStdString(kRecall));
    library.addScript("late", "Name:Test Late\nManaCost:G\nTypes:Sorcery\n"
                              "A:SP$ PutCounter | Defined$ You | CounterType$ EXPERIENCE | CounterNum$ 1 | "
                              "SubAbility$ DBDraw\n"
                              "SVar:DBDraw:DB$ Draw | ConditionPresent$ Creature.cmcLEX\n"
                              "SVar:X:Count$YourCountersExperience\n");
    auto reasons = [&](const char *name) {
        const auto found = library.find(QString::fromLatin1(name));
        QStringList all;
        for (const auto &ability : rules::checkSupport(found.script->faces.first()).abilities) {
            all += ability.reasons;
        }
        return all;
    };
    EXPECT_TRUE(reasons("Test Recall").isEmpty()) << reasons("Test Recall").join(' ').toStdString();
    QFile meren(qEnvironmentVariable("FORGE_CARDSFOLDER") + "/m/meren_of_clan_nel_toth.txt");
    if (meren.open(QIODevice::ReadOnly)) {
        library.addScript("meren", QString::fromUtf8(meren.readAll()));
        const auto found = library.find("Meren of Clan Nel Toth");
        const auto support = rules::checkSupport(found.script->faces.first());
        for (const auto &ability : support.abilities) {
            EXPECT_TRUE(ability.reasons.isEmpty()) << ability.reasons.join(' ').toStdString();
        }
        EXPECT_FALSE(support.abilities.isEmpty());
    }
    // F1-5: a built-in Draw behind the counter is guarded, so X is read when the Draw is reached (after the counter)
    // and the form no longer needs a hand-resolve reason.
    EXPECT_FALSE(reasons("Test Late").contains("condition:after-putcounter"))
        << reasons("Test Late").join(' ').toStdString();
}

TEST(ConditionXGateSupportTest, CastFixedCountsDoNotChangeAfterLinks)
{
    // P6a: the paid X, an optional additional cost's answer and the kick count are fixed when the spell was cast.
    const rules::linkfacts::Writes none;
    for (const char *count : {"Count$xPaid", "Count$OptionalGenericCostPaid.1.0", "Count$TimesKicked"}) {
        EXPECT_TRUE(rules::LinkGate::xStableAfter(QString::fromLatin1(count), false, none)) << count;
    }
    // A board count is not: a link may change the board it counts.
    rules::linkfacts::Writes destroy;
    destroy.add(rules::ScriptAbility::parse(QStringLiteral("DB$ Destroy | ValidTgts$ Creature")));
    EXPECT_FALSE(rules::LinkGate::xStableAfter(QStringLiteral("Count$Valid Creature.YouCtrl"), false, destroy));
}

// PHASE-STEPS: a Phase$ names any step the server numbers, as a comma list or an A->B range, plus the
// first-upkeep forms and the watcher zone.
namespace
{

rules::TriggerSpec phaseSpec(const QString &params)
{
    return rules::TriggerSpec::parse(rules::ScriptAbility::parse(QStringLiteral("Mode$ Phase | ") + params));
}

const rules::TriggerEventRule *phaseRule()
{
    return rules::TriggerModeRegistry::instance().ruleFor(rules::TriggerSpec::Event::Phase);
}

} // namespace

TEST(PhaseStepList, AStepRangeMatchesEveryPhaseInIt)
{
    using namespace rules;
    const TriggerSpec range = phaseSpec("Phase$ BeginCombat->EndCombat | Execute$ X");
    EXPECT_TRUE(range.unsupported.isEmpty()) << range.unsupported.join(' ').toStdString();
    EXPECT_EQ(range.eventPhases, (QList<int>{4, 5, 6, 7, 8}));
    ASSERT_NE(phaseRule(), nullptr);
    TriggerContext context;
    for (const int phase : {4, 5, 6, 7, 8}) {
        context.phase = phase;
        EXPECT_TRUE(phaseRule()->matches(range, context)) << phase;
    }
    context.phase = 3;
    EXPECT_FALSE(phaseRule()->matches(range, context));
}

TEST(PhaseStepList, BothMainsAndAnOpenRange)
{
    using namespace rules;
    const TriggerSpec mains = phaseSpec("Phase$ Main1,Main2 | Execute$ X");
    EXPECT_TRUE(mains.unsupported.isEmpty()) << mains.unsupported.join(' ').toStdString();
    EXPECT_EQ(mains.phase, 3);
    EXPECT_EQ(mains.secondPhase, 9);
    EXPECT_EQ(mains.eventPhases, (QList<int>{3, 9}));
    const TriggerSpec open = phaseSpec("Phase$ Upkeep-> | Execute$ X");
    EXPECT_TRUE(open.unsupported.isEmpty()) << open.unsupported.join(' ').toStdString();
    EXPECT_EQ(open.eventPhases.first(), 1);
    EXPECT_EQ(open.eventPhases.last(), 10);
    for (const int phase : {1, 4, 6, 10}) {
        TriggerContext context;
        context.phase = phase;
        EXPECT_TRUE(phaseRule()->matches(open, context)) << phase;
    }
}

TEST(PhaseStepList, OnlyUntapStillNeedsStaticTrue)
{
    using namespace rules;
    // No player gets priority in the untap step. A cleanup line is read since #2897, because the turn can wait for its
    // trigger (CR 514.3a).
    const TriggerSpec untap = phaseSpec(QStringLiteral("Phase$ Untap | Execute$ X"));
    EXPECT_TRUE(untap.unsupported.contains(QStringLiteral("trigger-param:Phase.Phase")));
    const TriggerSpec cleanup = phaseSpec(QStringLiteral("Phase$ Cleanup | Execute$ X"));
    EXPECT_TRUE(cleanup.unsupported.isEmpty()) << cleanup.unsupported.join(' ').toStdString();
    EXPECT_EQ(cleanup.eventPhases, QList<int>{11});
    for (const char *step : {"Untap", "Cleanup"}) {
        const TriggerSpec held =
            phaseSpec(QStringLiteral("Phase$ %1 | Static$ True | Execute$ X").arg(QLatin1String(step)));
        EXPECT_TRUE(held.unsupported.isEmpty()) << step << held.unsupported.join(' ').toStdString();
    }
}

TEST(PhaseStepList, FirstUpkeepIsTheFirstUpkeepOfTheTurn)
{
    using namespace rules;
    const TriggerSpec spec = phaseSpec("FirstUpkeep$ True | Execute$ X");
    EXPECT_TRUE(spec.unsupported.isEmpty()) << spec.unsupported.join(' ').toStdString();
    EXPECT_EQ(spec.phase, 1);
    EXPECT_EQ(spec.phaseCount, 1);
    TriggerContext context;
    context.phase = 1;
    context.phaseCount = 1;
    EXPECT_TRUE(phaseRule()->matches(spec, context));
    context.phaseCount = 2; // an extra upkeep
    EXPECT_FALSE(phaseRule()->matches(spec, context));
    // #2209: the game-wide first upkeep is read; the server knows it from the turn number and the phase tally.
    const TriggerSpec game = phaseSpec("FirstUpkeepThisGame$ True | Execute$ X");
    EXPECT_TRUE(game.unsupported.isEmpty()) << game.unsupported.join(' ').toStdString();
    EXPECT_TRUE(game.firstUpkeepThisGame);
    // Any other value is not read: still a reason.
    const TriggerSpec other = phaseSpec("FirstUpkeepThisGame$ False | Execute$ X");
    EXPECT_TRUE(other.unsupported.contains(QStringLiteral("trigger-param:Phase.FirstUpkeepThisGame")));
}

TEST(PhaseStepList, EffectZoneIsWhereAWatcherWaits)
{
    using namespace rules;
    const TriggerSpec spec = phaseSpec("Phase$ Upkeep | EffectZone$ Command | Execute$ X");
    EXPECT_TRUE(spec.unsupported.isEmpty()) << spec.unsupported.join(' ').toStdString();
    EXPECT_TRUE(spec.watchesFrom(QStringLiteral("command")));
    EXPECT_FALSE(spec.watchesFrom(QStringLiteral("table")));
    // TriggerZones$ is the zone list when both are written.
    const TriggerSpec zones = phaseSpec("Phase$ Upkeep | TriggerZones$ Graveyard | EffectZone$ Command | Execute$ X");
    EXPECT_TRUE(zones.watchesFrom(QStringLiteral("grave")));
    EXPECT_FALSE(zones.watchesFrom(QStringLiteral("command")));
}

TEST(PhaseGateAttribution, AnUnreadableValueIsNamedInsteadOfTheGateParam)
{
    rules::CardScriptLibrary library;
    library.addScript("phase-count", "Name:Test Phase Count\nManaCost:1\nTypes:Enchantment\n"
                                     "T:Mode$ Phase | Phase$ Upkeep | CheckSVar$ X | Execute$ Go\n"
                                     "SVar:Go:DB$ GainLife | LifeAmount$ 1\nSVar:X:Count$NoSuchHead\n");
    library.addScript("phase-present", "Name:Test Phase Present\nManaCost:1\nTypes:Enchantment\n"
                                       "T:Mode$ Phase | Phase$ Upkeep | IsPresent$ Creature.bogus | Execute$ Go\n"
                                       "SVar:Go:DB$ GainLife | LifeAmount$ 1\n");
    auto reasons = [&](const char *name) {
        QStringList all;
        const auto found = library.find(QString::fromLatin1(name));
        for (const auto &ability : rules::checkSupport(found.script->faces.first()).abilities) {
            if (ability.source.startsWith(QLatin1String("T:"))) {
                all += ability.reasons;
            }
        }
        return all;
    };
    const QStringList count = reasons("Test Phase Count");
    EXPECT_TRUE(count.join(' ').contains(QLatin1String("count:NoSuchHead"))) << count.join(' ').toStdString();
    EXPECT_FALSE(count.contains(QStringLiteral("trigger-param:Phase.CheckSVar")));
    const QStringList present = reasons("Test Phase Present");
    EXPECT_TRUE(present.join(' ').contains(QLatin1String("selector:"))) << present.join(' ').toStdString();
    EXPECT_FALSE(present.contains(QStringLiteral("trigger-param:Phase.IsPresent")));
}

TEST(LinkConditionAttribution, SelectorAndDefinedFormsAreNamed)
{
    using namespace rules;
    const LinkCondition present =
        LinkCondition::parse(ScriptAbility::parse(QStringLiteral("DB$ Tap | ConditionPresent$ Creature.bogus")));
    EXPECT_TRUE(present.reasons.join(' ').contains(QLatin1String("valid:"))) << present.reasons.join(' ').toStdString();
    const LinkCondition defined = LinkCondition::parse(
        ScriptAbility::parse(QStringLiteral("DB$ Tap | ConditionDefined$ Bogus | ConditionPresent$ Card")));
    EXPECT_EQ(defined.reasons, QStringList{QStringLiteral("defined:Bogus")});
    const LinkCondition compare = LinkCondition::parse(
        ScriptAbility::parse(QStringLiteral("DB$ Tap | ConditionPresent$ Card | ConditionCompare$ XX1")));
    EXPECT_TRUE(compare.reasons.contains(QStringLiteral("compare:XX1"))) << compare.reasons.join(' ').toStdString();
}

} // namespace
