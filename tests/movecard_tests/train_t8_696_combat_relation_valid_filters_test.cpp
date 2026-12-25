/** @file train_t8_696_combat_relation_valid_filters_test.cpp
 *  @brief t8-696: combat relation valid filters (enlisted, goaded, attacking a player, exhaust abilities) are read
 *         by the support check. Scripts are made-up copies in Forge syntax.
 *  @ingroup Tests
 */

#include <QDebug>
#include <gtest/gtest.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/valid_selector.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{
QStringList reasonsOf(const char *body)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Creature Pilot\nPT:2/2\n") +
                         QString::fromLatin1(body) + QLatin1Char('\n');
    const rules::FaceSupport s = rules::checkSupport(rules::CardScript::parse(text).faces[0]);
    QStringList out = s.vetoReasons;
    for (const rules::AbilitySupport &a : s.abilities) {
        out += a.reasons;
    }
    return out;
}
} // namespace

TEST(CombatRelationValidFilters, EnlistedAttackerTriggerStaysManual)
{
    const QStringList r = reasonsOf(
        "K:Enlist\n"
        "T:Mode$ Attacks | ValidCard$ Creature.YouCtrl+enlistedThisCombat | TriggerZones$ Battlefield | Execute$ "
        "TrigPump\n"
        "SVar:TrigPump:DB$ Pump | Defined$ TriggeredAttackerLKICopy | KW$ Double Strike | SubAbility$ DBDraw\n"
        "SVar:DBDraw:DB$ Draw | ConditionCheckSVar$ TriggeredAttacker$CardPower | ConditionSVarCompare$ GE4");
    EXPECT_EQ(r.join(",").toStdString(), "valid:enlistedThisCombat"); // no server fact says who enlisted yet
}

TEST(CombatRelationValidFilters, GoadedAttackerTriggers)
{
    const QStringList kang = reasonsOf(
        "T:Mode$ AttackersDeclared | ValidAttackers$ Creature.IsGoaded | TriggerZones$ Battlefield | Execute$ "
        "TrigPutCounter\n"
        "SVar:TrigPutCounter:DB$ PutCounter | ValidTgts$ Creature.YouCtrl | CounterType$ P1P1 | CounterNum$ 1");
    EXPECT_EQ(kang.join(",").toStdString(), "");
    const QStringList venge =
        reasonsOf("T:Mode$ Attacks | ValidCard$ Creature.IsGoaded | Execute$ TrigDamage | TriggerZones$ Battlefield\n"
                  "SVar:TrigDamage:DB$ DealDamage | Defined$ TriggeredAttackerController | DamageSource$ "
                  "TriggeredAttackerLKICopy | NumDmg$ 1");
    EXPECT_EQ(venge.join(",").toStdString(), "");
}

TEST(CombatRelationValidFilters, HolgaAttackingPlayerRepeat)
{
    const QStringList r =
        reasonsOf("T:Mode$ Attacks | ValidCard$ Card.Self | Execute$ TrigRepeat | TriggerZones$ Battlefield\n"
                  "SVar:TrigRepeat:DB$ RepeatEach | RepeatCards$ Creature.attacking Player | RepeatSubAbility$ DBPump\n"
                  "SVar:DBPump:DB$ Pump | Defined$ Remembered | NumAtt$ +X\n"
                  "SVar:X:Count$Valid Creature.DefenderCtrlForRemembered");
    // `attacking Player` is read now; the per-iteration defender count (DefenderCtrlForRemembered) is the one that
    // still keeps Holga manual.
    EXPECT_EQ(r.join(",").toStdString(), "valid:DefenderCtrlForRemembered");
}

TEST(CombatRelationValidFilters, MirrorMatchAttackingFilterAndVengefulAncestor)
{
    const QStringList mirror = reasonsOf(
        "A:SP$ RepeatEach | RepeatCards$ Creature.attackingYouOrYourPW | UseImprinted$ True | RepeatSubAbility$ DBC | "
        "ActivationPhases$ Declare Blockers\n"
        "SVar:DBC:DB$ CopyPermanent | Defined$ Imprinted | TokenBlocking$ Imprinted | RememberTokens$ True");
    EXPECT_FALSE(mirror.contains(QStringLiteral("valid:attackingYouOrYourPW"))) << mirror.join(",").toStdString();
    const QStringList venge = reasonsOf(
        "K:Flying\n"
        "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigGoad\n"
        "T:Mode$ Attacks | ValidCard$ Card.Self | Execute$ TrigGoad | Secondary$ True\n"
        "SVar:TrigGoad:DB$ Goad | ValidTgts$ Creature | TgtPrompt$ Select target creature\n"
        "T:Mode$ Attacks | ValidCard$ Creature.IsGoaded | Execute$ TrigDamage | TriggerZones$ Battlefield\n"
        "SVar:TrigDamage:DB$ DealDamage | Defined$ TriggeredAttackerController | DamageSource$ "
        "TriggeredAttackerLKICopy | NumDmg$ 1");
    EXPECT_EQ(venge.join(",").toStdString(), "");
}

TEST(CombatRelationValidFilters, SalaExhaustStatic)
{
    const QStringList r =
        reasonsOf("S:Mode$ Continuous | Affected$ Creature.YouCtrl+hasAbility Activated.Exhaust | AddKeyword$ Haste");
    EXPECT_EQ(r.join(",").toStdString(), "");
}

TEST(CombatRelationValidFilters, ExhaustAbilityFactAnswersTheFilter)
{
    using rules::Match;
    rules::CardFacts card;
    const rules::ValidSelector sel = rules::ValidSelector::parse("Creature.YouCtrl+hasAbility Activated.Exhaust");
    ASSERT_TRUE(sel.isSupported());
    card.types = {"Creature"};
    card.typesKnown = true;
    card.youControl = true;
    card.youControlKnown = true;
    EXPECT_EQ(sel.matches(card), Match::Unknown);
    card.activatedAbilitiesKnown = true;
    EXPECT_EQ(sel.matches(card), Match::No);
    card.hasExhaustAbility = true;
    EXPECT_EQ(sel.matches(card), Match::Yes);
}

TEST(CombatRelationValidFilters, AttackingAPlayerExcludesAPlaneswalkerAttack)
{
    using rules::Match;
    rules::CardFacts card;
    card.types = {"Creature"};
    card.typesKnown = true;
    card.attacking = true;
    card.combat.attackingDefenderKnown = true;
    card.combat.attackingDefenderId = 1;
    card.combat.attackingPlayerKnown = true;
    card.combat.attackingPlayer = true;
    const rules::ValidSelector sel =
        rules::ValidSelector::parse("Creature.attacking Player", false, false, false, false, false, false, true);
    ASSERT_TRUE(sel.isSupported());
    EXPECT_EQ(sel.matches(card), Match::Yes);
    card.combat.attackingPlayer = false; // attacking a planeswalker its controller owns
    EXPECT_EQ(sel.matches(card), Match::No);
}
