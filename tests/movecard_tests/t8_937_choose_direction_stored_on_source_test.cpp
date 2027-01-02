/** @file t8_937_choose_direction_stored_on_source_test.cpp
 *  @brief A lone ChooseDirection kept on the source (Mystic Barrier) is accepted only for the face's own trigger: a
 *         granted `AddTrigger$` line runs on the recipient, whose face need not carry the static, so it stays refused.
 *  @ingroup Tests
 */

#include "choose_direction_fixture.h"
#include "game/server_turn_service.h"

#include <QStringList>
#include <gtest/gtest.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

namespace
{
QStringList reasonsOf(const QString &text)
{
    const rules::CardScript script = rules::CardScript::parse(text);
    if (script.faces.isEmpty()) {
        return {QStringLiteral("unparsed")};
    }
    const rules::FaceSupport support = rules::checkSupport(script.faces.first());
    QStringList reasons = support.vetoReasons;
    for (const rules::AbilitySupport &ability : support.abilities) {
        reasons += ability.reasons;
    }
    reasons.removeDuplicates();
    return reasons;
}
} // namespace

TEST(T8937ChooseDirectionStoredOnSource, AGrantedLoneChoiceTriggerIsNotKeptForTheGrantorsStatic)
{
    const QString own = "Name:Test Own\nTypes:Enchantment\n"
                        "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | Execute$ T1\n"
                        "SVar:T1:DB$ ChooseDirection\n"
                        "S:Mode$ CantAttack | DefenderNotNearestToYouInChosenDirection$ True\n";
    EXPECT_EQ(reasonsOf(own), QStringList{});
    const QString granted = "Name:Test Grantor\nTypes:Enchantment\n"
                            "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddTrigger$ TrigDir\n"
                            "SVar:TrigDir:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | Execute$ T1\n"
                            "SVar:T1:DB$ ChooseDirection\n"
                            "S:Mode$ CantAttack | DefenderNotNearestToYouInChosenDirection$ True\n";
    EXPECT_TRUE(reasonsOf(granted).contains("granted:choosedirection:unused"));
}

TEST(T8937ChooseDirectionStoredOnSource, TheRuntimeAndTheSupportCheckDecidePerTrigger)
{
    const QString text = "Name:Test Two Triggers\nTypes:Enchantment\n"
                         "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | Execute$ T1\n"
                         "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Card.Self | "
                         "Execute$ T1\n"
                         "SVar:T1:DB$ ChooseDirection\n"
                         "S:Mode$ CantAttack | DefenderNotNearestToYouInChosenDirection$ True\n";
    const rules::CardScript script = rules::CardScript::parse(text);
    ASSERT_FALSE(script.faces.isEmpty());
    const rules::CardFace &face = script.faces.first();
    EXPECT_TRUE(rules::offeredTriggerKeepsDirection(face, 0));
    EXPECT_FALSE(rules::offeredTriggerKeepsDirection(face, 1)); // the face has the static, this trigger cannot keep it
    EXPECT_FALSE(rules::offeredTriggerKeepsDirection(face, 2));
    EXPECT_FALSE(rules::offeredTriggerKeepsDirection(face, -1));
    // The support check agrees: only the dies trigger is refused.
    const rules::FaceSupport support = rules::checkSupport(face);
    ASSERT_EQ(support.abilities.size(), 2);
    EXPECT_FALSE(support.abilities[0].reasons.contains("choosedirection:unused"));
    EXPECT_TRUE(support.abilities[1].reasons.contains("choosedirection:unused"));
}

TEST(T8937ChooseDirectionStoredOnSource, OnlyTheEntersAndYourUpkeepShapesKeepTheChoice)
{
    const auto reasonsFor = [](const QString &trigger) {
        return reasonsOf(QStringLiteral("Name:Test Shape\nTypes:Enchantment\nT:%1 | Execute$ T1\n"
                                        "SVar:T1:DB$ ChooseDirection\n"
                                        "S:Mode$ CantAttack | DefenderNotNearestToYouInChosenDirection$ True\n")
                             .arg(trigger));
    };
    // The two accepted shapes.
    EXPECT_EQ(reasonsFor("Mode$ ChangesZone | Destination$ Battlefield | ValidCard$ Card.Self"), QStringList{});
    EXPECT_EQ(reasonsFor("Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You"), QStringList{});
    // An end-of-turn phase trigger is refused.
    EXPECT_TRUE(reasonsFor("Mode$ Phase | Phase$ EndOfTurn | ValidPlayer$ You").contains("choosedirection:unused"));
    // So is an upkeep trigger for every player.
    EXPECT_TRUE(reasonsFor("Mode$ Phase | Phase$ Upkeep | ValidPlayer$ Each").contains("choosedirection:unused"));
    // So is an enters trigger of some other card.
    EXPECT_TRUE(reasonsFor("Mode$ ChangesZone | Destination$ Battlefield | ValidCard$ Creature.Other")
                    .contains("choosedirection:unused"));
    EXPECT_TRUE(reasonsFor("Mode$ ChangesZone | Destination$ Battlefield").contains("choosedirection:unused"));
}

// Gameplay: the Barrier keeps the direction on the source, in the real command flow.
namespace
{

TEST_F(ChooseDirectionTest, ABarrierFaceIsReadableAndAStaticWithNoChooserIsNot)
{
    EXPECT_EQ(reasonsOf(QString::fromUtf8(kScripts[kBarrierScript][1])), QStringList{});
    const QString noChooser = "Name:Test X\nTypes:Enchantment\n"
                              "S:Mode$ CantAttack | DefenderNotNearestToYouInChosenDirection$ True\n";
    EXPECT_TRUE(reasonsOf(noChooser).contains("static:CantAttack.chosenDirection"));
    // A choice with a follow-up that is not a read of it stays manual.
    EXPECT_TRUE(reasonsOf("Name:Test Y\nTypes:Enchantment\n"
                          "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | Execute$ T1\n"
                          "SVar:T1:DB$ ChooseDirection | SubAbility$ T2\nSVar:T2:DB$ GainLife | LifeAmount$ 1\n"
                          "S:Mode$ CantAttack | DefenderNotNearestToYouInChosenDirection$ True\n")
                    .contains("choosedirection:unused"));
    // A closing trigger choice with no CantAttack static on the face to read it stays manual.
    EXPECT_TRUE(reasonsOf("Name:Test Z\nTypes:Enchantment\n"
                          "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | Execute$ T1\n"
                          "SVar:T1:DB$ ChooseDirection\n")
                    .contains("choosedirection:unused"));
    // A trigger the server runs only off the battlefield (dies, leaves) cannot keep the choice: still refused.
    for (const char *mode : {"Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Card.Self",
                             "Mode$ ChangesZone | Origin$ Battlefield | Destination$ Any | ValidCard$ Card.Self",
                             "Mode$ Sacrificed | ValidCard$ Card.Self"}) {
        EXPECT_TRUE(reasonsOf(QStringLiteral("Name:Test D\nTypes:Enchantment\nT:%1 | Execute$ T1\n"
                                             "SVar:T1:DB$ ChooseDirection\n"
                                             "S:Mode$ CantAttack | DefenderNotNearestToYouInChosenDirection$ True\n")
                                  .arg(QLatin1String(mode)))
                        .contains("choosedirection:unused"))
            << mode;
    }
    // So does a bare choice reached from a top-level ability, which the server cannot run off the battlefield.
    EXPECT_TRUE(reasonsOf("Name:Test W\nTypes:Sorcery\n"
                          "A:SP$ GainLife | LifeAmount$ 1 | SubAbility$ D1\n"
                          "SVar:D1:DB$ ChooseDirection\n"
                          "S:Mode$ CantAttack | DefenderNotNearestToYouInChosenDirection$ True\n")
                    .contains("choosedirection:unused"));
}

TEST_F(ChooseDirectionTest, BarrierKeepsTheDirectionAndNewChoiceReplacesItAndLeavingEndsIt)
{
    seats =
        4; // "the nearest opponent in that direction" needs two opponents on each side to be told from "an opponent"
    startGame();
    // Enters under player 0, and its enters trigger is offered.
    Server_Card *inHand = put(players[0], "Test Barrier", ZoneNames::HAND);
    GameCommand command;
    auto *cmd = command.MutableExtension(Command_MoveCard::ext);
    cmd->set_start_player_id(0);
    cmd->set_start_zone(ZoneNames::HAND);
    cmd->set_target_player_id(0);
    cmd->set_target_zone(ZoneNames::TABLE);
    cmd->set_x(0);
    cmd->set_y(0);
    cmd->mutable_cards_to_move()->add_card()->set_card_id(inHand->getId());
    ResponseContainer moveRc(0);
    GameEventStorage moveGes;
    ASSERT_EQ(players[0]->processGameCommand(command, moveRc, moveGes), Response::RespOk);
    Server_Card *barrier = players[0]->getZones().value(ZoneNames::TABLE)->getCard(inHand->getId());
    ASSERT_NE(barrier, nullptr);
    Server_Card *offer = nullptr;
    for (Server_Card *card : players[0]->getZones().value(ZoneNames::STACK)->getCards()) {
        if (card->isOfferedTrigger()) {
            offer = card;
        }
    }
    ASSERT_NE(offer, nullptr);
    GameEventStorage trig;
    ASSERT_EQ(resolve(players[0], offer, trig), Response::RespOk) << refusalOf(trig).toStdString();
    ASSERT_NE(game->getPendingResolve(), nullptr);
    GameEventStorage answered;
    ASSERT_EQ(choose(players[0], pendingId(), 0, answered), Response::RespOk) << refusalOf(answered).toStdString();
    EXPECT_EQ(barrier->getChosenParity(), QStringLiteral("Left"));

    Server_Card *a = put(players[0], "Test Bear", ZoneNames::TABLE);
    auto attack = [&](int defender) {
        CombatAttack result;
        result.attackerPlayerId = 0;
        result.attackerCardId = a->getId();
        result.defenderPlayerId = defender;
        return combatRestrictionIssues(game, server.library, {result}, false);
    };
    EXPECT_TRUE(attack(1).isEmpty()); // left of player 0 is the next seat (Forge), so seat 1 is the nearest
    EXPECT_EQ(attack(3).size(), 1);
    EXPECT_EQ(attack(2).size(), 1); // an opponent that is not the nearest one on that side is refused too

    // Undoing the choice puts the old (empty) direction back.
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(barrier->getChosenParity().isEmpty());
    EXPECT_TRUE(attack(3).isEmpty());
    EXPECT_TRUE(attack(2).isEmpty());
    // Choose again; the upkeep trigger replaces the choice.
    GameEventStorage again;
    ASSERT_EQ(resolve(players[0], offer, again), Response::RespOk) << refusalOf(again).toStdString();
    GameEventStorage left;
    ASSERT_EQ(choose(players[0], pendingId(), 0, left), Response::RespOk);
    ASSERT_EQ(barrier->getChosenParity(), QStringLiteral("Left"));
    game->turn().setActivePhase(kUpkeepPhase);
    Server_Card *upkeep = nullptr;
    for (Server_Card *card : players[0]->getZones().value(ZoneNames::STACK)->getCards()) {
        if (card->isOfferedTrigger()) {
            upkeep = card;
        }
    }
    ASSERT_NE(upkeep, nullptr);
    GameEventStorage second;
    ASSERT_EQ(resolve(players[0], upkeep, second), Response::RespOk) << refusalOf(second).toStdString();
    GameEventStorage right;
    ASSERT_EQ(choose(players[0], pendingId(), 1, right), Response::RespOk);
    EXPECT_EQ(barrier->getChosenParity(), QStringLiteral("Right"));
    EXPECT_TRUE(attack(3).isEmpty());
    EXPECT_EQ(attack(2).size(), 1);
    EXPECT_EQ(attack(1).size(), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(barrier->getChosenParity(), QStringLiteral("Left"));

    // With the Barrier gone the restriction ends.
    Server_CardZone *table = players[0]->getZones().value(ZoneNames::TABLE);
    Server_CardZone *grave = players[0]->getZones().value(ZoneNames::GRAVE);
    CardToMove move;
    move.set_card_id(barrier->getId());
    GameEventStorage gone;
    ASSERT_EQ(players[0]->moveCard(gone, table, {&move}, grave, 0, 0), Response::RespOk);
    EXPECT_TRUE(attack(3).isEmpty());
    EXPECT_TRUE(attack(2).isEmpty());
    EXPECT_TRUE(attack(1).isEmpty());
}

TEST_F(ChooseDirectionTest, TheRealMysticBarrierScriptIsReadable)
{
    const QString path = qEnvironmentVariable("FORGE_CARDSFOLDER") + QStringLiteral("/m/mystic_barrier.txt");
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        GTEST_SKIP() << "no Forge card folder at " << path.toStdString();
    }
    EXPECT_EQ(reasonsOf(QString::fromUtf8(file.readAll())), QStringList{});
}

TEST_F(ChooseDirectionTest, ABareChoiceWithNoStaticOnATriggerIsNeverOfferedOrKept)
{
    startGame();
    Server_Card *plain = enterBattlefield(players[0], "Test Plain Choice");
    ASSERT_NE(plain, nullptr);
    for (Server_Card *card : players[0]->getZones().value(ZoneNames::STACK)->getCards()) {
        EXPECT_FALSE(card->isOfferedTrigger()) << "a choice nothing reads must not be offered";
    }
    EXPECT_TRUE(plain->getChosenParity().isEmpty());
}

TEST_F(ChooseDirectionTest, ABarrierDeclarationAgainstTheWrongOpponentIsReportedByTheRealFlow)
{
    seats = 4;
    startGame();
    Server_Card *barrier = enterBattlefield(players[0], "Test Barrier");
    ASSERT_NE(barrier, nullptr);
    Server_Card *offer = nullptr;
    for (Server_Card *card : players[0]->getZones().value(ZoneNames::STACK)->getCards()) {
        if (card->isOfferedTrigger()) {
            offer = card;
        }
    }
    ASSERT_NE(offer, nullptr);
    GameEventStorage trig;
    ASSERT_EQ(resolve(players[0], offer, trig), Response::RespOk) << refusalOf(trig).toStdString();
    GameEventStorage answered;
    ASSERT_EQ(choose(players[0], pendingId(), 0, answered), Response::RespOk);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    bear->setPT("2/2");
    game->turn().setActivePhase(kDeclareAttackersPhase);
    Server_Card *second = put(players[0], "Test Bear", ZoneNames::TABLE);
    second->setPT("2/2");
    auto declare = [&](Server_Card *attacker, int defender) {
        ResponseContainer rc(0);
        Command_DeclareAttacker attack;
        attack.set_card_id(attacker->getId());
        attack.set_defender_player_id(players[defender]->getPlayerId());
        attack.set_defender_card_id(-1);
        GameEventStorage ges;
        EXPECT_EQ(players[0]->cmdDeclareAttacker(attack, rc, ges), Response::RespOk);
        // Summoning sickness is also reported (the bear just arrived); only the Barrier's own report is counted.
        int barrierIssues = 0;
        for (const CombatIssue &issue : game->getCombat().getIssues()) {
            barrierIssues += issue.reason.contains(QStringLiteral("Test Barrier")) ? 1 : 0;
        }
        return barrierIssues;
    };
    EXPECT_EQ(declare(bear, 3), 1); // left is the next seat: seat 3 is not the nearest
    // A fresh attacker for the second check: the first bear is already declared. Counted issues are all attackers'.
    const int firstOnly = declare(second, 1);
    EXPECT_EQ(firstOnly, 1); // only the first bear's report remains
    Server_Card *third = put(players[0], "Test Bear", ZoneNames::TABLE);
    third->setPT("2/2");
    EXPECT_EQ(declare(third, 2), 2); // a wrong opponent adds its own report: the delta is one
}

TEST_F(ChooseDirectionTest, TwoBarriersKeepOnlyTheLastChosenDirection)
{
    seats = 4;
    startGame();
    auto enterAndChoose = [&](int owner, int key) -> Server_Card * {
        Server_Card *barrier = enterBattlefield(players[owner], "Test Barrier");
        EXPECT_NE(barrier, nullptr);
        Server_Card *offer = nullptr;
        for (Server_Card *card : players[owner]->getZones().value(ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                offer = card;
            }
        }
        EXPECT_NE(offer, nullptr);
        if (!barrier || !offer) {
            return nullptr;
        }
        GameEventStorage trig;
        EXPECT_EQ(resolve(players[owner], offer, trig), Response::RespOk) << refusalOf(trig).toStdString();
        GameEventStorage answered;
        EXPECT_EQ(choose(players[owner], pendingId(), key, answered), Response::RespOk);
        return barrier;
    };
    Server_Card *first = enterAndChoose(0, 0); // left
    ASSERT_NE(first, nullptr);
    Server_Card *a = put(players[0], "Test Bear", ZoneNames::TABLE);
    auto attack = [&](int defender) {
        CombatAttack result;
        result.attackerPlayerId = 0;
        result.attackerCardId = a->getId();
        result.defenderPlayerId = defender;
        return combatRestrictionIssues(game, server.library, {result}, false);
    };
    EXPECT_TRUE(attack(1).isEmpty());
    EXPECT_EQ(attack(3).size(), 1);
    Server_Card *second = enterAndChoose(1, 1); // right: the last chosen direction
    ASSERT_NE(second, nullptr);
    EXPECT_TRUE(attack(3).isEmpty()) << "the earlier Barrier's left must not stack with the later right";
    EXPECT_EQ(attack(1).size(), 1);
    EXPECT_EQ(attack(2).size(), 1);
    ASSERT_EQ(undoResolve(players[1]), Response::RespOk);
    EXPECT_EQ(first->getChosenParity(), QStringLiteral("Left"));
    EXPECT_TRUE(second->getChosenParity().isEmpty());
    EXPECT_TRUE(attack(1).isEmpty());
    EXPECT_EQ(attack(3).size(), 1);
}

TEST_F(ChooseDirectionTest, APhasedOutBarriersLaterChoiceDoesNotDisplaceTheOnePhasedIn)
{
    seats = 4;
    startGame();
    auto enterAndChoose = [&](int owner, int key) -> Server_Card * {
        Server_Card *barrier = enterBattlefield(players[owner], "Test Barrier");
        EXPECT_NE(barrier, nullptr);
        Server_Card *offer = nullptr;
        for (Server_Card *card : players[owner]->getZones().value(ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                offer = card;
            }
        }
        EXPECT_NE(offer, nullptr);
        if (!barrier || !offer) {
            return nullptr;
        }
        GameEventStorage trig;
        EXPECT_EQ(resolve(players[owner], offer, trig), Response::RespOk) << refusalOf(trig).toStdString();
        GameEventStorage answered;
        EXPECT_EQ(choose(players[owner], pendingId(), key, answered), Response::RespOk);
        return barrier;
    };
    Server_Card *first = enterAndChoose(0, 0); // left
    ASSERT_NE(first, nullptr);
    Server_Card *second = enterAndChoose(1, 1); // right: the latest choice
    ASSERT_NE(second, nullptr);
    Server_Card *a = put(players[0], "Test Bear", ZoneNames::TABLE);
    auto attack = [&](int defender) {
        CombatAttack result;
        result.attackerPlayerId = 0;
        result.attackerCardId = a->getId();
        result.defenderPlayerId = defender;
        return combatRestrictionIssues(game, server.library, {result}, false);
    };
    EXPECT_TRUE(attack(3).isEmpty());
    EXPECT_EQ(attack(1).size(), 1);
    // CR 702.26: the phased-out Barrier does not exist, so its choice no longer displaces the first one's left.
    second->setPhasedOut(true);
    EXPECT_TRUE(attack(1).isEmpty());
    EXPECT_EQ(attack(3).size(), 1);
    second->setPhasedOut(false);
    EXPECT_TRUE(attack(3).isEmpty());
    EXPECT_EQ(attack(1).size(), 1);
}

TEST_F(ChooseDirectionTest, TheOlderBarrierAppliesAgainWhenTheNewerOneLeavesAndUndoNeedsNothingSpecial)
{
    seats = 4;
    startGame();
    auto enterAndChoose = [&](int owner, int key) -> Server_Card * {
        Server_Card *barrier = enterBattlefield(players[owner], "Test Barrier");
        EXPECT_NE(barrier, nullptr);
        Server_Card *offer = nullptr;
        for (Server_Card *card : players[owner]->getZones().value(ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                offer = card;
            }
        }
        EXPECT_NE(offer, nullptr);
        if (!barrier || !offer) {
            return nullptr;
        }
        GameEventStorage trig;
        EXPECT_EQ(resolve(players[owner], offer, trig), Response::RespOk) << refusalOf(trig).toStdString();
        GameEventStorage answered;
        EXPECT_EQ(choose(players[owner], pendingId(), key, answered), Response::RespOk);
        return barrier;
    };
    Server_Card *older = enterAndChoose(0, 0); // left
    ASSERT_NE(older, nullptr);
    Server_Card *newer = enterAndChoose(1, 1); // right: the newer Barrier's direction wins while both are here
    ASSERT_NE(newer, nullptr);
    Server_Card *a = put(players[0], "Test Bear", ZoneNames::TABLE);
    auto attack = [&](int defender) {
        CombatAttack result;
        result.attackerPlayerId = 0;
        result.attackerCardId = a->getId();
        result.defenderPlayerId = defender;
        return combatRestrictionIssues(game, server.library, {result}, false);
    };
    EXPECT_TRUE(attack(3).isEmpty());
    EXPECT_EQ(attack(1).size(), 1);
    // The older Barrier's own choice was never rewritten.
    EXPECT_EQ(older->getChosenParity(), QStringLiteral("Left"));

    // The newer Barrier leaves: the older one's left applies again (CR 611.3a).
    Server_CardZone *table = players[1]->getZones().value(ZoneNames::TABLE);
    Server_CardZone *grave = players[1]->getZones().value(ZoneNames::GRAVE);
    CardToMove move;
    move.set_card_id(newer->getId());
    GameEventStorage gone;
    ASSERT_EQ(players[1]->moveCard(gone, table, {&move}, grave, 0, 0), Response::RespOk);
    EXPECT_TRUE(attack(1).isEmpty());
    EXPECT_EQ(attack(3).size(), 1);
    EXPECT_EQ(attack(2).size(), 1);
}

TEST_F(ChooseDirectionTest, UndoingTheNewerBarriersChoiceBringsTheOlderOnesDirectionBack)
{
    seats = 4;
    startGame();
    auto enterAndChoose = [&](int owner, int key) -> Server_Card * {
        Server_Card *barrier = enterBattlefield(players[owner], "Test Barrier");
        EXPECT_NE(barrier, nullptr);
        Server_Card *offer = nullptr;
        for (Server_Card *card : players[owner]->getZones().value(ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                offer = card;
            }
        }
        EXPECT_NE(offer, nullptr);
        if (!barrier || !offer) {
            return nullptr;
        }
        GameEventStorage trig;
        EXPECT_EQ(resolve(players[owner], offer, trig), Response::RespOk) << refusalOf(trig).toStdString();
        GameEventStorage answered;
        EXPECT_EQ(choose(players[owner], pendingId(), key, answered), Response::RespOk);
        return barrier;
    };
    Server_Card *older = enterAndChoose(0, 0); // left
    Server_Card *newer = enterAndChoose(1, 1); // right
    ASSERT_NE(older, nullptr);
    ASSERT_NE(newer, nullptr);
    Server_Card *a = put(players[0], "Test Bear", ZoneNames::TABLE);
    auto attack = [&](int defender) {
        CombatAttack result;
        result.attackerPlayerId = 0;
        result.attackerCardId = a->getId();
        result.defenderPlayerId = defender;
        return combatRestrictionIssues(game, server.library, {result}, false);
    };
    EXPECT_TRUE(attack(3).isEmpty());
    ASSERT_EQ(undoResolve(players[1]), Response::RespOk);
    EXPECT_TRUE(newer->getChosenParity().isEmpty());
    EXPECT_EQ(older->getChosenParity(), QStringLiteral("Left"));
    EXPECT_TRUE(attack(1).isEmpty());
    EXPECT_EQ(attack(3).size(), 1);
}

TEST_F(ChooseDirectionTest, ABarrierChoosingLeavesAPramikonsOwnDirectionAlone)
{
    seats = 4;
    startGame();
    // Pramikon (no NonStackingEffect) enters under player 3 and chooses left as it enters.
    Server_Card *pramikon = put(players[3], "Test Pramikon", ZoneNames::STACK);
    ASSERT_NE(pramikon, nullptr);
    GameEventStorage cast;
    ASSERT_EQ(resolve(players[3], pramikon, cast), Response::RespOk) << refusalOf(cast).toStdString();
    ASSERT_NE(game->getPendingResolve(), nullptr);
    GameEventStorage left;
    ASSERT_EQ(choose(players[3], pendingId(), 0, left), Response::RespOk);
    ASSERT_EQ(pramikon->getChosenParity(), QStringLiteral("Left"));
    // A Barrier enters under player 0 and chooses right: it replaces other Barriers' choices, not Pramikon's.
    Server_Card *barrier = enterBattlefield(players[0], "Test Barrier");
    ASSERT_NE(barrier, nullptr);
    Server_Card *offer = nullptr;
    for (Server_Card *card : players[0]->getZones().value(ZoneNames::STACK)->getCards()) {
        if (card->isOfferedTrigger()) {
            offer = card;
        }
    }
    ASSERT_NE(offer, nullptr);
    GameEventStorage trig;
    ASSERT_EQ(resolve(players[0], offer, trig), Response::RespOk) << refusalOf(trig).toStdString();
    GameEventStorage right;
    ASSERT_EQ(choose(players[0], pendingId(), 1, right), Response::RespOk);
    EXPECT_EQ(barrier->getChosenParity(), QStringLiteral("Right"));
    EXPECT_EQ(pramikon->getChosenParity(), QStringLiteral("Left")) << "the Barrier must not clear Pramikon's choice";
    // Both statics bar: the seats on either side of player 0 are each barred by one of them.
    Server_Card *a = put(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(a, nullptr);
    auto attack = [&](int defender) {
        CombatAttack result;
        result.attackerPlayerId = 0;
        result.attackerCardId = a->getId();
        result.defenderPlayerId = defender;
        return combatRestrictionIssues(game, server.library, {result}, false);
    };
    EXPECT_FALSE(attack(3).isEmpty());
    EXPECT_FALSE(attack(1).isEmpty());
    // Undoing the Barrier's choice puts nothing back on Pramikon and leaves its restriction in force.
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(barrier->getChosenParity().isEmpty());
    EXPECT_EQ(pramikon->getChosenParity(), QStringLiteral("Left"));
    EXPECT_EQ(attack(3).size() + attack(1).size(), 1) << "Pramikon alone bars exactly one of the two neighbours";
}

TEST_F(ChooseDirectionTest, AReChoiceIsTheMostRecentChoiceEvenWhenAnotherBarrierEnteredLater)
{
    seats = 4;
    startGame();
    Server_Card *a = enterBarrierChoosing(0, 0); // A enters choosing left
    Server_Card *b = enterBarrierChoosing(1, 1); // B enters choosing right
    ASSERT_NE(a, nullptr);
    ASSERT_NE(b, nullptr);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    EXPECT_EQ(attackReports(bear, 3), 0); // right is the latest choice
    EXPECT_EQ(attackReports(bear, 1), 1);
    // A's upkeep trigger chooses left again: that is now the most recent choice, whatever the entry order.
    game->turn().setActivePhase(kUpkeepPhase);
    ASSERT_TRUE(resolveOfferOf(0, a, 0));
    EXPECT_EQ(attackReports(bear, 1), 0);
    EXPECT_EQ(attackReports(bear, 3), 1);
    EXPECT_EQ(attackReports(bear, 2), 1);
}

TEST_F(ChooseDirectionTest, WithTheNewestChoiceGoneTheNextMostRecentChoiceApplies)
{
    seats = 4;
    startGame();
    Server_Card *a = enterBarrierChoosing(0, 0); // left
    Server_Card *b = enterBarrierChoosing(1, 1); // right
    Server_Card *c = enterBarrierChoosing(2, 0); // left: the newest permanent
    ASSERT_NE(a, nullptr);
    ASSERT_NE(b, nullptr);
    ASSERT_NE(c, nullptr);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    // A chooses right at its controller's upkeep, then B chooses left at its controller's: B holds the latest choice.
    game->turn().setActivePhase(kUpkeepPhase);
    ASSERT_TRUE(resolveOfferOf(0, a, 1));
    game->turn().setActivePlayer(1);
    game->turn().setActivePhase(0);
    game->turn().setActivePhase(kUpkeepPhase);
    ASSERT_TRUE(resolveOfferOf(1, b, 0));
    EXPECT_EQ(attackReports(bear, 1), 0);
    EXPECT_EQ(attackReports(bear, 3), 1);
    // B leaves: A's right is the most recent choice still on the battlefield (C is newer but chose earlier).
    Server_CardZone *table = players[1]->getZones().value(ZoneNames::TABLE);
    Server_CardZone *grave = players[1]->getZones().value(ZoneNames::GRAVE);
    CardToMove move;
    move.set_card_id(b->getId());
    GameEventStorage gone;
    ASSERT_EQ(players[1]->moveCard(gone, table, {&move}, grave, 0, 0), Response::RespOk);
    EXPECT_EQ(attackReports(bear, 3), 0);
    EXPECT_EQ(attackReports(bear, 1), 1);
}

TEST_F(ChooseDirectionTest, UndoingAReChoiceRestoresTheEarlierChoiceAndItsPlaceInTheOrder)
{
    seats = 4;
    startGame();
    Server_Card *a = enterBarrierChoosing(0, 0); // left
    Server_Card *b = enterBarrierChoosing(1, 1); // right: the latest choice
    ASSERT_NE(a, nullptr);
    ASSERT_NE(b, nullptr);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    game->turn().setActivePhase(kUpkeepPhase);
    ASSERT_TRUE(resolveOfferOf(0, a, 0)); // A chooses left again
    EXPECT_EQ(attackReports(bear, 1), 0);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    // A is back to its first choice, which is older than B's: B's right is the effective direction again.
    EXPECT_EQ(a->getChosenParity(), QStringLiteral("Left"));
    EXPECT_EQ(attackReports(bear, 3), 0);
    EXPECT_EQ(attackReports(bear, 1), 1);
    // The order was restored too: the next choice of A's is again the most recent one.
    ASSERT_TRUE(resolveOfferOf(0, a, 0));
    EXPECT_EQ(attackReports(bear, 1), 0);
}

TEST_F(ChooseDirectionTest, ADirectionNothingReadsStaysManual)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Bare Direction", ZoneNames::STACK);
    GameEventStorage ges;
    EXPECT_NE(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_FALSE(refusalOf(ges).isEmpty());
    EXPECT_EQ(game->getPendingResolve(), nullptr);
}

} // namespace
