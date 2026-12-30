/** @file t8_506_effects_that_last_while_the_source_stays_test.cpp
 *  @brief Clone effects that last while the source stays attached (`UntilUnattached`) or on the battlefield
 *         (`UntilHostLeavesPlay`): the copy ends in the sweep before the layers, and undo puts it back.
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_rules_support.h"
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
    {"giant", "Name:Test Giant\nManaCost:4 R\nTypes:Creature Giant\nPT:5/5\n"},
    {"blade", "Name:Test Blade\nManaCost:2\nTypes:Artifact Equipment\n"},
    {"blade2", "Name:Test Blade Two\nManaCost:2\nTypes:Artifact Equipment\n"},
    {"shatter", "Name:Test Shatter\nManaCost:1 R\nTypes:Instant\nA:SP$ Destroy | ValidTgts$ Permanent\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bear", "Test Giant", "Test Blade", "Test Blade Two", "Test Shatter"}) {
        for (int i = 0; i < 15; ++i) {
            deck.addCard(name, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class T8506Test : public ::testing::Test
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

    static Response::ResponseCode undoResolveUnused(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, const Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    static void endTurn(Server_Game *game)
    {
        serverrules::DurationMoment moment;
        moment.kind = serverrules::DurationMoment::TurnEnd;
        moment.activePlayer = game->getActivePlayer();
        GameEventStorage ges;
        game->sweepDurations(moment, ges);
    }
};

/// Plans @p line for @p caster with the context a Clone link sees: this link's target, the earlier link's targets.
QString planLine(T8506Test &t,
                 const QString &line,
                 Server_Card *own,
                 Server_Card *target,
                 const QList<Server_Card *> &parents,
                 EffectPlan &plan,
                 QString *pickedLabel = nullptr,
                 Server_Card *offerHost = nullptr)
{
    const EffectHandler *handler = EffectHandlerRegistry::instance().find("Clone");
    EXPECT_NE(handler, nullptr);
    EffectPlanContext ctx;
    ctx.game = t.game;
    ctx.caster = t.players[0];
    ctx.library = &t.server.library;
    ctx.sourcePermanent = own;
    ctx.players = {t.players[0], t.players[1], t.players[2]};
    if (target) {
        ctx.targeted = true;
        ctx.targetCard = target;
        ctx.targetZone = ZoneNames::TABLE;
        ctx.targetController = qobject_cast<Server_Player *>(target->getZone()->getPlayer());
        ctx.targets = {{nullptr, target, ctx.targetController}};
    }
    if (offerHost) {
        // An Attached trigger's record: TriggeredTarget names the host, as server_trigger_offers.cpp fills it.
        TriggerEventRecord record;
        record.damagedCard = offerHost;
        record.damagedCardZoneChanges = offerHost->getZoneChanges();
        own->setOfferedEvent(record);
        own->setOfferedTrigger(0, own);
        ctx.spell = own;
    }
    for (Server_Card *parent : parents) {
        ctx.parentTargets.append({nullptr, parent, qobject_cast<Server_Player *>(parent->getZone()->getPlayer())});
    }
    ctx.ask = [pickedLabel](const PromptSpec &spec, QStringList &keys) {
        if (pickedLabel) {
            // the last option offered is the one the test wants
            *pickedLabel = spec.options.last().label;
        }
        keys = {spec.kind == PromptSpec::Confirm ? QStringLiteral("yes") : spec.options.last().key};
        return true;
    };
    return handler->plan(rules::ScriptAbility::parse(line), ctx, plan);
}

const QString kBladeLine = "DB$ Clone | ValidTgts$ Creature.YouCtrl | Optional$ True | "
                           "CloneTarget$ TriggeredTargetLKICopy | Duration$ UntilUnattached";

/// Plans and runs the Blade of Shared Souls copy: @p host becomes a copy of @p copied while @p blade stays on it.
void copyWhileAttached(T8506Test &t,
                       Server_Card *blade,
                       Server_Card *host,
                       Server_Card *copied,
                       QList<ResolveUndoStep> &steps)
{
    EffectPlan plan;
    const QString why = planLine(t, kBladeLine, blade, copied, {}, plan, nullptr, host);
    ASSERT_EQ(why.toStdString(), std::string());
    ASSERT_EQ(plan.effects.size(), 1);
    GameEventStorage ges;
    plan.effects.first()->execute(ges, steps);
}

TEST_F(T8506Test, BladeCopyEndsWhenTheEquipmentIsMovedToAnotherCreature)
{
    startGame();
    Server_Card *blade = put(players[0], "Test Blade");
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *giant = put(players[1], "Test Giant");
    blade->setParentCard(bear);
    QList<ResolveUndoStep> steps;
    copyWhileAttached(*this, blade, bear, giant, steps);
    ASSERT_EQ(bear->getCopyOf(), QString("Test Giant"));
    EXPECT_TRUE(bear->isTempCopyTiedToSource());
    GameEventStorage ges;
    game->recomputeStatics(ges);
    EXPECT_EQ(bear->getCopyOf(), QString("Test Giant")); // still attached: it stays
    Server_Card *other = put(players[0], "Test Giant");
    blade->setParentCard(other); // re-equipped: the old copy ends at once
    game->recomputeStatics(ges);
    EXPECT_TRUE(bear->getCopyOf().isEmpty());
    EXPECT_FALSE(bear->isTempCopy());
}

TEST_F(T8506Test, BladeCopySurvivesEndOfTurnAndEndsWhenUnattached)
{
    startGame();
    Server_Card *blade = put(players[0], "Test Blade");
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *giant = put(players[1], "Test Giant");
    blade->setParentCard(bear);
    QList<ResolveUndoStep> steps;
    copyWhileAttached(*this, blade, bear, giant, steps);
    ASSERT_EQ(bear->getCopyOf(), QString("Test Giant"));
    ASSERT_TRUE(bear->isTempCopyTiedToSource());
    endTurn(game);
    EXPECT_EQ(bear->getCopyOf(), QString("Test Giant")) << "the Blade is still attached: the copy still lasts";
    EXPECT_TRUE(bear->isTempCopy());
    GameEventStorage ges;
    blade->setParentCard(nullptr);
    game->recomputeStatics(ges);
    EXPECT_TRUE(bear->getCopyOf().isEmpty());
    EXPECT_FALSE(bear->isTempCopy());
}

TEST_F(T8506Test, BladeCopyEndsWhenTheEquipmentIsUnattachedOrBounced)
{
    startGame();
    Server_Card *blade = put(players[0], "Test Blade");
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *giant = put(players[1], "Test Giant");
    blade->setParentCard(bear);
    QList<ResolveUndoStep> steps;
    copyWhileAttached(*this, blade, bear, giant, steps);
    GameEventStorage ges;
    blade->setParentCard(nullptr);
    game->recomputeStatics(ges);
    EXPECT_TRUE(bear->getCopyOf().isEmpty());

    // bounced: the source leaves the battlefield
    Server_Card *blade2 = put(players[0], "Test Blade Two");
    blade2->setParentCard(bear);
    QList<ResolveUndoStep> steps2;
    copyWhileAttached(*this, blade2, bear, giant, steps2);
    ASSERT_EQ(bear->getCopyOf(), QString("Test Giant"));
    CardToMove move;
    move.set_card_id(blade2->getId());
    GameEventStorage ges2;
    ASSERT_EQ(players[0]->moveCard(ges2, zone(players[0], ZoneNames::TABLE), {&move}, zone(players[0], ZoneNames::HAND),
                                   0, 0),
              Response::RespOk);
    game->recomputeStatics(ges2);
    EXPECT_TRUE(bear->getCopyOf().isEmpty());
}

TEST_F(T8506Test, BladeCopyEndsWhenTheHostDies)
{
    startGame();
    Server_Card *blade = put(players[0], "Test Blade");
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *giant = put(players[1], "Test Giant");
    blade->setParentCard(bear);
    QList<ResolveUndoStep> steps;
    copyWhileAttached(*this, blade, bear, giant, steps);
    CardToMove move;
    move.set_card_id(bear->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::TABLE), {&move}, zone(players[0], ZoneNames::GRAVE),
                                   0, 0),
              Response::RespOk);
    game->recomputeStatics(ges);
    EXPECT_FALSE(blade->getParentCard());
    EXPECT_TRUE(giant->getCopyOf().isEmpty());
}

TEST_F(T8506Test, BladeCopyUndoPutsTheCopyStateBack)
{
    startGame();
    Server_Card *blade = put(players[0], "Test Blade");
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *giant = put(players[1], "Test Giant");
    blade->setParentCard(bear);
    QList<ResolveUndoStep> steps;
    copyWhileAttached(*this, blade, bear, giant, steps);
    ASSERT_TRUE(bear->isTempCopy());
    GameEventStorage ges;
    EffectHandlerRegistry::instance().find("Clone")->undo(game, steps.first(), ges);
    EXPECT_TRUE(bear->getCopyOf().isEmpty());
    EXPECT_FALSE(bear->isTempCopy());
    EXPECT_FALSE(bear->getTempCopyDuration().tiedToSource());
}

TEST_F(T8506Test, ASecondTemporaryCopyOnTheSameCreatureStaysManual)
{
    startGame();
    Server_Card *blade = put(players[0], "Test Blade");
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *giant = put(players[1], "Test Giant");
    blade->setParentCard(bear);
    QList<ResolveUndoStep> steps;
    copyWhileAttached(*this, blade, bear, giant, steps);
    Server_Card *blade2 = put(players[0], "Test Blade Two");
    blade2->setParentCard(bear);
    EffectPlan plan;
    EXPECT_FALSE(planLine(*this, kBladeLine, blade2, giant, {}, plan, nullptr, bear).isEmpty());
    EXPECT_TRUE(plan.effects.isEmpty());
}

TEST_F(T8506Test, UntilHostLeavesPlayEndsWhenTheSourceLeavesTheBattlefield)
{
    startGame();
    Server_Card *blade = put(players[0], "Test Blade");
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *giant = put(players[1], "Test Giant");
    EffectPlan plan;
    ASSERT_EQ(
        planLine(*this,
                 "DB$ Clone | ValidTgts$ Creature.Other | CloneTarget$ ParentTarget | Duration$ UntilHostLeavesPlay",
                 blade, giant, {bear}, plan)
            .toStdString(),
        std::string());
    ASSERT_EQ(plan.effects.size(), 1);
    GameEventStorage ges;
    QList<ResolveUndoStep> steps;
    plan.effects.first()->execute(ges, steps);
    ASSERT_EQ(bear->getCopyOf(), QString("Test Giant"));
    game->recomputeStatics(ges);
    EXPECT_EQ(bear->getCopyOf(), QString("Test Giant")); // not attached to anything, but the source is in play
    CardToMove move;
    move.set_card_id(blade->getId());
    ASSERT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::TABLE), {&move}, zone(players[0], ZoneNames::GRAVE),
                                   0, 0),
              Response::RespOk);
    game->recomputeStatics(ges);
    EXPECT_TRUE(bear->getCopyOf().isEmpty());
}

TEST_F(T8506Test, UntilHostLeavesPlaySurvivesEndOfTurnAndEndsWhenTheSourceLeaves)
{
    startGame();
    Server_Card *blade = put(players[0], "Test Blade");
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *giant = put(players[1], "Test Giant");
    EffectPlan plan;
    ASSERT_EQ(
        planLine(*this,
                 "DB$ Clone | ValidTgts$ Creature.Other | CloneTarget$ ParentTarget | Duration$ UntilHostLeavesPlay",
                 blade, giant, {bear}, plan)
            .toStdString(),
        std::string());
    ASSERT_EQ(plan.effects.size(), 1);
    GameEventStorage ges;
    QList<ResolveUndoStep> steps;
    plan.effects.first()->execute(ges, steps);
    ASSERT_EQ(bear->getCopyOf(), QString("Test Giant"));
    endTurn(game);
    EXPECT_EQ(bear->getCopyOf(), QString("Test Giant")) << "the source is still on the battlefield";
    EXPECT_TRUE(bear->isTempCopy());
    CardToMove move;
    move.set_card_id(blade->getId());
    ASSERT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::TABLE), {&move}, zone(players[0], ZoneNames::GRAVE),
                                   0, 0),
              Response::RespOk);
    game->recomputeStatics(ges);
    EXPECT_TRUE(bear->getCopyOf().isEmpty());
    EXPECT_FALSE(bear->isTempCopy());
}

TEST_F(T8506Test, UndoingASpellThatRemovesTheSourceBringsTheCopyBack)
{
    startGame();
    Server_Card *blade = put(players[0], "Test Blade");
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *giant = put(players[1], "Test Giant");
    blade->setParentCard(bear);
    QList<ResolveUndoStep> steps;
    copyWhileAttached(*this, blade, bear, giant, steps);
    blade->setOfferedTrigger(-1, nullptr); // the helper's stand-in for the Attached trigger's offer record
    ASSERT_EQ(bear->getCopyOf(), QString("Test Giant"));
    ASSERT_TRUE(bear->isTempCopyTiedToSource());
    Server_Card *spell = put(players[0], "Test Shatter", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(arrow(players[0], spell, blade), Response::RespOk);
    GameEventStorage ges;
    const Response::ResponseCode resolved = resolve(players[0], spell, ges);
    QString refusal;
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_GameLogNotice::ext)) {
            refusal = QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
        }
    }
    ASSERT_EQ(resolved, Response::RespOk) << refusal.toStdString();
    EXPECT_TRUE(bear->getCopyOf().isEmpty());
    EXPECT_FALSE(bear->isTempCopy());
    EXPECT_EQ(blade->getZone()->getName(), QLatin1String(ZoneNames::GRAVE));
    EXPECT_EQ(blade->getParentCard(), nullptr);
    EXPECT_TRUE(blade->getAttachedCards().isEmpty());
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolveUnused(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(blade->getZone()->getName(), QLatin1String(ZoneNames::TABLE));
    EXPECT_EQ(bear->getCopyOf(), QString("Test Giant"));
    EXPECT_TRUE(bear->isTempCopyTiedToSource());
}

TEST_F(T8506Test, ATokenHostCanBecomeTheCopy)
{
    startGame();
    Server_Card *blade = put(players[0], "Test Blade");
    Server_Card *rebel = put(players[0], "Test Bear");
    Server_Card *giant = put(players[1], "Test Giant");
    rebel->setTokenScript("w_2_2_rebel");
    blade->setParentCard(rebel);
    QList<ResolveUndoStep> steps;
    copyWhileAttached(*this, blade, rebel, giant, steps);
    EXPECT_EQ(rebel->getCopyOf(), QString("Test Giant"));
}

TEST_F(T8506Test, AnEquipmentNoLongerOnTheHostWhenTheTriggerResolvesDoesNothing)
{
    startGame();
    Server_Card *blade = put(players[0], "Test Blade");
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *giant = put(players[1], "Test Giant");
    Server_Card *other = put(players[0], "Test Giant");
    blade->setParentCard(other); // moved before the trigger resolved
    EffectPlan plan;
    EXPECT_EQ(planLine(*this, kBladeLine, blade, giant, {}, plan, nullptr, bear).toStdString(), std::string());
    EXPECT_TRUE(plan.effects.isEmpty());
    blade->setParentCard(nullptr);
    EffectPlan plan2;
    EXPECT_EQ(planLine(*this, kBladeLine, blade, giant, {}, plan2, nullptr, bear).toStdString(), std::string());
    EXPECT_TRUE(plan2.effects.isEmpty());
}

TEST_F(T8506Test, ASourceThatLeftBeforeResolutionDoesNothing)
{
    startGame();
    Server_Card *blade = put(players[0], "Test Blade");
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *giant = put(players[1], "Test Giant");
    blade->setParentCard(bear);
    CardToMove move;
    move.set_card_id(blade->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::TABLE), {&move}, zone(players[0], ZoneNames::GRAVE),
                                   0, 0),
              Response::RespOk);
    EffectPlan plan;
    EXPECT_EQ(planLine(*this, kBladeLine, blade, giant, {}, plan, nullptr, bear).toStdString(), std::string());
    EXPECT_TRUE(plan.effects.isEmpty());
}

} // namespace

QStringList reasonsOf(const char *text)
{
    const rules::CardScript script = rules::CardScript::parse(QString::fromLatin1(text));
    QStringList reasons;
    for (const auto &ability : rules::checkSupport(script.faces[0]).abilities) {
        reasons.append(ability.reasons);
    }
    return reasons;
}

TEST(T8506Rules, AnAttachedCopyIsReadAndASourceTiedCloneNoLongerNamesTheDuration)
{
    EXPECT_TRUE(
        reasonsOf("Name:Blade\nManaCost:2 U\nTypes:Artifact Equipment\n"
                  "T:Mode$ Attached | ValidSource$ Card.Self | TriggerZones$ Battlefield | ValidTarget$ Creature | "
                  "Execute$ TrigCopy\n"
                  "SVar:TrigCopy:DB$ Clone | ValidTgts$ Creature.YouCtrl+!TriggeredTarget | Optional$ True | "
                  "CloneTarget$ TriggeredTargetLKICopy | Duration$ UntilUnattached\n")
            .isEmpty());
    // Secret Invasion's exile link is still manual (the exiled card named as ParentTarget), but not for its durations.
    const QStringList secret = reasonsOf(
        "Name:Secret\nManaCost:1 U U\nTypes:Enchantment Aura\nK:Enchant:Creature.YouCtrl\n"
        "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigExile\n"
        "SVar:TrigExile:DB$ ChangeZone | Origin$ Battlefield | Destination$ Exile | ValidTgts$ Creature.!EnchantedBy | "
        "TargetMin$ 0 | TargetMax$ 1 | Duration$ UntilHostLeavesPlay | SubAbility$ DBClone\n"
        "SVar:DBClone:DB$ Clone | Defined$ ParentTarget | CloneTarget$ Enchanted | Duration$ UntilHostLeavesPlay\n");
    EXPECT_FALSE(secret.contains("duration:Clone"));
    EXPECT_FALSE(secret.isEmpty());
}
