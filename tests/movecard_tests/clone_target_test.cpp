/** @file clone_target_test.cpp
 *  @brief Clone CloneTarget$ Targeted, CloneTarget$ Valid <selector> and their Duration forms
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/game_state_snapshot.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_rules_support.h"
#include "game/server_turn_service.h"
#include "movecard_test_fixture.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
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
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

namespace
{

using movecard_test::QuietRng;

using movecard_test::QuietUserInterface;

using movecard_test::ScriptedServer;

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"giant", "Name:Test Giant\nManaCost:4 R\nTypes:Creature Giant\nPT:5/5\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bear", "Test Giant"}) {
        for (int i = 0; i < 15; ++i) {
            deck.addCard(name, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class CloneTargetTest : public movecard_test::MoveCardTestBase<3, QuietRng, QuietUserInterface, ScriptedServer>
{
public:
    void SetUp() override
    {
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        MoveCardTestBase::SetUp();
    }

    void startGame(bool commander = false, bool automate = true)
    {
        startSeatedGame({.deck = makeDeck(), .commander = commander, .automate = automate});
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
};

/// Plans @p line for @p caster with the context a Clone link sees: this link's target, the earlier link's targets.
QString planLine(CloneTargetTest &t,
                 const QString &line,
                 Server_Card *own,
                 Server_Card *target,
                 const QList<Server_Card *> &parents,
                 EffectPlan &plan,
                 QString *pickedLabel = nullptr,
                 Server_Player *caster = nullptr)
{
    const EffectHandler *handler = EffectHandlerRegistry::instance().find("Clone");
    EXPECT_NE(handler, nullptr);
    EffectPlanContext ctx;
    ctx.game = t.game;
    ctx.caster = caster ? caster : t.players[0];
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
    for (Server_Card *parent : parents) {
        ctx.parentTargets.append({nullptr, parent, qobject_cast<Server_Player *>(parent->getZone()->getPlayer())});
    }
    ctx.ask = [pickedLabel](const PromptSpec &spec, QStringList &keys) {
        if (pickedLabel) {
            // the last option offered is the one the test wants
            *pickedLabel = spec.options.last().label;
        }
        keys = {spec.options.last().key};
        return true;
    };
    return handler->plan(rules::ScriptAbility::parse(line), ctx, plan);
}

TEST_F(CloneTargetTest, TargetedBecomesACopyOfTheChoicesPick)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *giant = put(players[1], "Test Giant");
    EffectPlan plan;
    QString picked;
    ASSERT_EQ(planLine(*this,
                       "AB$ Clone | Cost$ 2 | CloneTarget$ Targeted | Choices$ Creature.Other | "
                       "ValidTgts$ Creature.YouCtrl | Duration$ UntilEndOfTurn",
                       nullptr, bear, {}, plan, &picked)
                  .toStdString(),
              std::string());
    EXPECT_EQ(picked, QString("Test Giant")); // the bear itself is not offered
    ASSERT_EQ(plan.effects.size(), 1);
    const gamestate::GameStateSnapshot before = gamestate::GameStateSnapshot::capture(game);
    GameEventStorage ges;
    QList<ResolveUndoStep> steps;
    plan.effects.first()->execute(ges, steps);
    EXPECT_EQ(bear->getCopyOf(), QString("Test Giant"));
    EXPECT_TRUE(bear->isTempCopy());
    EXPECT_TRUE(giant->getCopyOf().isEmpty());
    const EffectHandler *handler = EffectHandlerRegistry::instance().find("Clone");
    EXPECT_TRUE(handler->checkUndo(game, steps.first()).isEmpty());
    QString reason;
    ASSERT_TRUE(
        gamestate::GameStateDelta::diff(before, gamestate::GameStateSnapshot::capture(game)).reconcile(game, &reason))
        << reason.toStdString();
    EXPECT_TRUE(bear->getCopyOf().isEmpty());
}

TEST_F(CloneTargetTest, UntilYourNextTurnEndsAsTheControllersTurnBeginsNotAtCleanup)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    put(players[1], "Test Giant");
    EffectPlan plan;
    ASSERT_EQ(planLine(*this,
                       "AB$ Clone | Cost$ 2 | CloneTarget$ Targeted | Choices$ Creature.Other | "
                       "ValidTgts$ Creature.YouCtrl | Duration$ UntilYourNextTurn",
                       nullptr, bear, {}, plan, nullptr)
                  .toStdString(),
              std::string());
    GameEventStorage ges;
    QList<ResolveUndoStep> steps;
    plan.effects.first()->execute(ges, steps);
    ASSERT_TRUE(bear->isTempCopy());
    const int mine = players[0]->getPlayerId();
    const int theirs = players[1]->getPlayerId();
    EXPECT_EQ(bear->getTempCopyDuration().kind, serverrules::Duration::Kind::UntilPlayerTurn);
    EXPECT_EQ(bear->getTempCopyDuration().playerId, mine);
    game->turn().setActivePlayer(theirs); // my turn ends and an opponent's begins: the copy stays
    EXPECT_EQ(bear->getCopyOf(), QString("Test Giant"));
    game->turn().setActivePlayer(mine); // my next turn begins: it ends
    EXPECT_FALSE(bear->isTempCopy());
    EXPECT_TRUE(bear->getCopyOf().isEmpty());
}

TEST_F(CloneTargetTest, TargetedWithNothingToCopyRefuses)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    EffectPlan plan;
    EXPECT_FALSE(planLine(*this,
                          "AB$ Clone | CloneTarget$ Targeted | Choices$ Creature.Other | ValidTgts$ Creature.YouCtrl",
                          bear, bear, {}, plan)
                     .isEmpty());
    EXPECT_TRUE(plan.effects.isEmpty());
}

TEST_F(CloneTargetTest, TargetedNonOptionalWithNoPickRefuses)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    put(players[1], "Test Giant");
    const QString line = "AB$ Clone | CloneTarget$ Targeted | Choices$ Creature.Other | ValidTgts$ Creature.YouCtrl";
    EffectPlan plan;
    const EffectHandler *handler = EffectHandlerRegistry::instance().find("Clone");
    EffectPlanContext ctx;
    ctx.game = game;
    ctx.caster = players[0];
    ctx.library = &server.library;
    ctx.players = {players[0], players[1], players[2]};
    ctx.targeted = true;
    ctx.targetCard = bear;
    ctx.targetZone = ZoneNames::TABLE;
    ctx.targetController = players[0];
    ctx.ask = [](const PromptSpec &, QStringList &keys) {
        keys.clear();
        return true;
    };
    EXPECT_FALSE(handler->plan(rules::ScriptAbility::parse(line), ctx, plan).isEmpty());
    EXPECT_TRUE(plan.effects.isEmpty());
}

TEST_F(CloneTargetTest, TargetedPendingPromptPlansNothingAndIsNotARefusal)
{
    // ask() false = the pick is still open; the plan is made again once it is answered.
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    put(players[1], "Test Giant");
    const QString line = "AB$ Clone | CloneTarget$ Targeted | Choices$ Creature.Other | ValidTgts$ Creature.YouCtrl";
    EffectPlan plan;
    const EffectHandler *handler = EffectHandlerRegistry::instance().find("Clone");
    EffectPlanContext ctx;
    ctx.game = game;
    ctx.caster = players[0];
    ctx.library = &server.library;
    ctx.players = {players[0], players[1], players[2]};
    ctx.targeted = true;
    ctx.targetCard = bear;
    ctx.targetZone = ZoneNames::TABLE;
    ctx.targetController = players[0];
    ctx.ask = [](const PromptSpec &, QStringList &) { return false; };
    EXPECT_TRUE(handler->plan(rules::ScriptAbility::parse(line), ctx, plan).isEmpty());
    EXPECT_TRUE(plan.effects.isEmpty());
}

TEST_F(CloneTargetTest, TargetedRefusesWhenBecomerIsLeavingButSnapshotsLeavingCopied)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *giant = put(players[1], "Test Giant");
    const QString line = "AB$ Clone | CloneTarget$ Targeted | Choices$ Creature.Other | ValidTgts$ Creature.YouCtrl";
    const EffectHandler *handler = EffectHandlerRegistry::instance().find("Clone");
    for (Server_Card *leaving : {bear, giant}) {
        EffectPlanContext ctx;
        ctx.game = game;
        ctx.caster = players[0];
        ctx.library = &server.library;
        ctx.players = {players[0], players[1], players[2]};
        ctx.targeted = true;
        ctx.targetCard = bear;
        ctx.targetZone = ZoneNames::TABLE;
        ctx.targetController = players[0];
        ctx.setLeaving([leaving](const Server_Card *c) { return c == leaving; });
        ctx.ask = [](const PromptSpec &spec, QStringList &keys) {
            keys = {spec.options.last().key};
            return true;
        };
        EffectPlan plan;
        const QString err = handler->plan(rules::ScriptAbility::parse(line), ctx, plan);
        if (leaving == bear) {
            EXPECT_FALSE(err.isEmpty());
            EXPECT_TRUE(plan.effects.isEmpty());
        } else {
            EXPECT_TRUE(err.isEmpty()) << err.toStdString();
            EXPECT_EQ(plan.effects.size(), 1);
        }
    }
}

// `Defined$ Targeted` with no target of its own copies the earlier link's target, and the
// Valid selector names the permanents that become copies (the copied card itself is left out).
TEST_F(CloneTargetTest, InheritedTargetWithValidSelectorBecomesACopyOfTheParentTarget)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *giant = put(players[1], "Test Giant");
    EffectPlan plan;
    ASSERT_EQ(planLine(*this, "DB$ Clone | Defined$ Targeted | CloneTarget$ Valid Creature | Duration$ UntilEndOfTurn",
                       nullptr, nullptr, {bear}, plan)
                  .toStdString(),
              std::string());
    ASSERT_EQ(plan.effects.size(), 1);
    GameEventStorage ges;
    QList<ResolveUndoStep> steps;
    plan.effects.first()->execute(ges, steps);
    EXPECT_EQ(giant->getCopyOf(), QString("Test Bear"));
    EXPECT_TRUE(giant->isTempCopy());
    EXPECT_TRUE(bear->getCopyOf().isEmpty());
}

// The Animus: the link's own target becomes a copy of the card an earlier link targeted (`Defined$ ParentTarget`),
// read as the copied card while `CloneTarget$ ThisTargetedCard` names the permanent that becomes the copy.
TEST_F(CloneTargetTest, ThisTargetedCardBecomesACopyOfADefinedParentTarget)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *giant = put(players[1], "Test Giant");
    EffectPlan plan;
    ASSERT_EQ(planLine(*this,
                       "DB$ Clone | Defined$ ParentTarget | ValidTgts$ Creature.YouCtrl | "
                       "CloneTarget$ ThisTargetedCard | Duration$ UntilYourNextTurn",
                       nullptr, bear, {giant}, plan)
                  .toStdString(),
              std::string());
    ASSERT_EQ(plan.effects.size(), 1);
    GameEventStorage ges;
    QList<ResolveUndoStep> steps;
    plan.effects.first()->execute(ges, steps);
    EXPECT_EQ(bear->getCopyOf(), QString("Test Giant"));
    EXPECT_TRUE(giant->getCopyOf().isEmpty());
}

// The optional form asks once for the whole set of permanents: no plans nothing, yes plans the copies.
TEST_F(CloneTargetTest, OptionalValidAsksBeforeBecomingACopy)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    put(players[1], "Test Giant");
    const QString line = "DB$ Clone | Defined$ Targeted | CloneTarget$ Valid Creature | Optional$ True";
    const EffectHandler *handler = EffectHandlerRegistry::instance().find("Clone");
    for (const bool accept : {false, true}) {
        EffectPlanContext ctx;
        ctx.game = game;
        ctx.caster = players[0];
        ctx.library = &server.library;
        ctx.players = {players[0], players[1], players[2]};
        ctx.parentTargets.append({nullptr, bear, players[0]});
        QString asked;
        ctx.ask = [&asked, accept](const PromptSpec &spec, QStringList &keys) {
            asked = spec.text;
            keys = {accept ? QStringLiteral("yes") : QStringLiteral("no")};
            return true;
        };
        EffectPlan plan;
        EXPECT_TRUE(handler->plan(rules::ScriptAbility::parse(line), ctx, plan).isEmpty());
        EXPECT_EQ(plan.effects.size(), accept ? 1 : 0) << asked.toStdString();
        EXPECT_FALSE(asked.isEmpty());
    }
}

TEST_F(CloneTargetTest, OtherCloneTargetValuesStayManual)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *giant = put(players[1], "Test Giant");
    for (const char *line :
         {"DB$ Clone | CloneTarget$ ReplacedCard | ValidTgts$ Creature",
          "DB$ Clone | CloneTarget$ Valid Creature.YouCtrl | Choices$ Creature | ValidTgts$ Creature",
          "DB$ Clone | CloneTarget$ ParentTarget | ValidTgts$ Creature | Duration$ UntilUnattached",
          "DB$ Clone | CloneTarget$ Targeted | Choices$ Creature | ValidTgts$ Creature | Duration$ "
          "UntilHostLeavesPlay"}) {
        EffectPlan plan;
        EXPECT_FALSE(planLine(*this, QString::fromLatin1(line), nullptr, giant, {bear}, plan).isEmpty()) << line;
        EXPECT_TRUE(plan.effects.isEmpty()) << line;
    }
}

TEST_F(CloneTargetTest, UndoOfACopyOfACopyRestoresTheEarlierCopyAndItsModsExactly)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    put(players[1], "Test Giant");
    const EffectHandler *handler = EffectHandlerRegistry::instance().find("Clone");
    GameEventStorage ges;
    EffectPlan first;
    ASSERT_EQ(planLine(*this,
                       "AB$ Clone | Cost$ 2 | CloneTarget$ Targeted | Choices$ Creature.Other | "
                       "ValidTgts$ Creature.YouCtrl | AddTypes$ Artifact",
                       nullptr, bear, {}, first, nullptr)
                  .toStdString(),
              std::string());
    const gamestate::GameStateSnapshot beforeFirst = gamestate::GameStateSnapshot::capture(game);
    QList<ResolveUndoStep> firstSteps;
    first.effects.first()->execute(ges, firstSteps);
    const gamestate::GameStateSnapshot afterFirst = gamestate::GameStateSnapshot::capture(game);
    const QString copiedFirst = bear->getCopyOf();
    ASSERT_FALSE(copiedFirst.isEmpty());
    const CardRulesState::CopyMods modsFirst = bear->getCopyMods();
    ASSERT_EQ(modsFirst.addTypes, QStringList{"Artifact"});
    // A copy may become a copy again (CR 707.2): the later one applies over it.
    put(players[1], "Test Bear");
    EffectPlan second;
    ASSERT_EQ(planLine(*this,
                       "AB$ Clone | Cost$ 2 | CloneTarget$ Targeted | Choices$ Creature.Other | "
                       "ValidTgts$ Creature.YouCtrl",
                       nullptr, bear, {}, second, nullptr)
                  .toStdString(),
              std::string());
    const gamestate::GameStateSnapshot beforeSecond = gamestate::GameStateSnapshot::capture(game);
    QList<ResolveUndoStep> secondSteps;
    second.effects.first()->execute(ges, secondSteps);
    const gamestate::GameStateSnapshot afterSecond = gamestate::GameStateSnapshot::capture(game);
    EXPECT_TRUE(bear->getCopyMods().addTypes.isEmpty());
    EXPECT_TRUE(handler->checkUndo(game, secondSteps.first()).isEmpty());
    QString reason;
    ASSERT_TRUE(gamestate::GameStateDelta::diff(beforeSecond, afterSecond).reconcile(game, &reason))
        << reason.toStdString();
    EXPECT_EQ(bear->getCopyOf(), copiedFirst);
    EXPECT_EQ(bear->getCopyMods().addTypes, modsFirst.addTypes);
    EXPECT_FALSE(bear->isTempCopy());
    EXPECT_TRUE(handler->checkUndo(game, firstSteps.first()).isEmpty());
    ASSERT_TRUE(gamestate::GameStateDelta::diff(beforeFirst, afterFirst).reconcile(game, &reason))
        << reason.toStdString();
    EXPECT_TRUE(bear->getCopyOf().isEmpty());
    EXPECT_TRUE(bear->getCopyMods().isEmpty());
}

TEST_F(CloneTargetTest, ACopyOverARunningCopyThatEndsAtTheSameTimeIsAllowedAndEndsWithBoth)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    put(players[1], "Test Giant");
    const QString line = "AB$ Clone | Cost$ 2 | CloneTarget$ Targeted | Choices$ Creature.Other | "
                         "ValidTgts$ Creature.YouCtrl | Duration$ UntilEndOfTurn";
    GameEventStorage ges;
    for (int i = 0; i < 2; ++i) {
        EffectPlan plan;
        ASSERT_EQ(planLine(*this, line, nullptr, bear, {}, plan, nullptr).toStdString(), std::string());
        QList<ResolveUndoStep> steps;
        plan.effects.first()->execute(ges, steps);
        ASSERT_TRUE(bear->isTempCopy());
    }
    EXPECT_FALSE(bear->getCopyOf().isEmpty());
    game->turn().nextTurn();
    EXPECT_FALSE(bear->isTempCopy());
    EXPECT_TRUE(bear->getCopyOf().isEmpty()); // back to what it was before the first copy
}

TEST_F(CloneTargetTest, UntilYourNextTurnIsTheTurnOfThePlayerWhoseAbilityMadeTheCopy)
{
    startGame();
    Server_Card *theirs = put(players[1], "Test Bear");
    put(players[2], "Test Giant");
    const QString line = "AB$ Clone | Cost$ 2 | CloneTarget$ Targeted | Choices$ Creature.Other | "
                         "ValidTgts$ Creature | Duration$ UntilYourNextTurn";
    GameEventStorage ges;
    EffectPlan first;
    ASSERT_EQ(planLine(*this, line, nullptr, theirs, {}, first, nullptr, players[0]).toStdString(), std::string());
    QList<ResolveUndoStep> steps;
    first.effects.first()->execute(ges, steps);
    ASSERT_TRUE(theirs->isTempCopy());
    // It ends at the turn of the player whose ability made it, not of the creature's controller.
    EXPECT_EQ(theirs->getTempCopyDuration().playerId, players[0]->getPlayerId());
    // Another player's copy of the same wording ends at a different turn: it is not the same ending time.
    EffectPlan second;
    const QString why = planLine(*this, line, nullptr, theirs, {}, second, nullptr, players[1]);
    EXPECT_TRUE(why.contains("copy by hand")) << why.toStdString();
    EXPECT_TRUE(second.effects.isEmpty());
    // The same player's second copy is the same ending time.
    EffectPlan again;
    EXPECT_EQ(planLine(*this, line, nullptr, theirs, {}, again, nullptr, players[0]).toStdString(), std::string());
    game->turn().setActivePlayer(players[1]->getPlayerId());
    EXPECT_TRUE(theirs->isTempCopy());
    game->turn().setActivePlayer(players[0]->getPlayerId());
    EXPECT_FALSE(theirs->isTempCopy());
}

TEST_F(CloneTargetTest, UndoOfASecondSameTimeCopyBringsTheFirstBackWithItsCopyModsAndNote)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    put(players[1], "Test Giant");
    const EffectHandler *handler = EffectHandlerRegistry::instance().find("Clone");
    GameEventStorage ges;
    EffectPlan first;
    ASSERT_EQ(planLine(*this,
                       "AB$ Clone | Cost$ 2 | CloneTarget$ Targeted | Choices$ Creature.Other | "
                       "ValidTgts$ Creature.YouCtrl | Duration$ UntilEndOfTurn | AddTypes$ Artifact",
                       nullptr, bear, {}, first, nullptr)
                  .toStdString(),
              std::string());
    QList<ResolveUndoStep> steps1;
    first.effects.first()->execute(ges, steps1);
    const QString copiedFirst = bear->getCopyOf();
    const QString noteFirst = bear->getAnnotation();
    const CardRulesState::CopyMods modsFirst = bear->getCopyMods();
    ASSERT_TRUE(bear->isTempCopy());
    ASSERT_EQ(modsFirst.addTypes, QStringList{"Artifact"});
    put(players[1], "Test Bear");
    EffectPlan second;
    ASSERT_EQ(planLine(*this,
                       "AB$ Clone | Cost$ 2 | CloneTarget$ Targeted | Choices$ Creature.Other | "
                       "ValidTgts$ Creature.YouCtrl | Duration$ UntilEndOfTurn",
                       nullptr, bear, {}, second, nullptr)
                  .toStdString(),
              std::string());
    const gamestate::GameStateSnapshot before2 = gamestate::GameStateSnapshot::capture(game);
    QList<ResolveUndoStep> steps2;
    second.effects.first()->execute(ges, steps2);
    ASSERT_TRUE(bear->isTempCopy());
    EXPECT_TRUE(handler->checkUndo(game, steps2.first()).isEmpty());
    QString reason;
    ASSERT_TRUE(
        gamestate::GameStateDelta::diff(before2, gamestate::GameStateSnapshot::capture(game)).reconcile(game, &reason))
        << reason.toStdString();
    EXPECT_EQ(bear->getCopyOf(), copiedFirst);
    EXPECT_EQ(bear->getCopyMods().addTypes, modsFirst.addTypes);
    EXPECT_EQ(bear->getAnnotation(), noteFirst);
    EXPECT_TRUE(bear->isTempCopy()); // copy 1 is still running and still ends at end of turn
    game->turn().nextTurn();
    EXPECT_FALSE(bear->isTempCopy());
    EXPECT_TRUE(bear->getCopyOf().isEmpty());
}

TEST_F(CloneTargetTest, ACopyOverARunningTemporaryCopyIsRefusedAndTheTemporaryCopyStillEnds)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    put(players[1], "Test Giant");
    EffectPlan temp;
    ASSERT_EQ(planLine(*this,
                       "AB$ Clone | Cost$ 2 | CloneTarget$ Targeted | Choices$ Creature.Other | "
                       "ValidTgts$ Creature.YouCtrl | Duration$ UntilEndOfTurn",
                       nullptr, bear, {}, temp, nullptr)
                  .toStdString(),
              std::string());
    GameEventStorage ges;
    QList<ResolveUndoStep> steps;
    temp.effects.first()->execute(ges, steps);
    ASSERT_TRUE(bear->isTempCopy());
    const QString copied = bear->getCopyOf();
    for (const char *line : {"AB$ Clone | Cost$ 2 | CloneTarget$ Targeted | Choices$ Creature.Other | "
                             "ValidTgts$ Creature.YouCtrl",
                             "AB$ Clone | Cost$ 2 | CloneTarget$ Targeted | Choices$ Creature.Other | "
                             "ValidTgts$ Creature.YouCtrl | Duration$ UntilYourNextTurn"}) {
        EffectPlan later;
        EXPECT_TRUE(planLine(*this, line, nullptr, bear, {}, later, nullptr)
                        .contains(QStringLiteral("is already a temporary copy; copy by hand")))
            << line;
        EXPECT_TRUE(later.effects.isEmpty()) << line;
    }
    EXPECT_EQ(bear->getCopyOf(), copied);
    EXPECT_TRUE(bear->isTempCopy());
}

} // namespace
