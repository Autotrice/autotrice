// T8-192 selector terms follow-up: attacking a named player. The attacking forms read the attack's recorded
// defender: against the resolving player when one is passed, else against the source's controller (a static's
// keyword walk). A cost that sacrifices the source keeps the forms that do not need the source's own combat entry.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/valid_selector.h>

using namespace rules;

namespace
{

CardFacts attacker(bool attacking,
                   bool defenderKnown,
                   int defenderId,
                   int sourceControllerId,
                   bool attackingYouKnown = false,
                   bool attackingYou = false)
{
    CardFacts f;
    f.typesKnown = true;
    f.types = {"Creature"};
    f.attacking = attacking;
    f.attackingYouKnown = attackingYouKnown;
    f.attackingYou = attackingYou;
    f.combat.attackingDefenderKnown = defenderKnown;
    f.combat.attackingDefenderId = defenderId;
    f.sourceControllerId = sourceControllerId;
    return f;
}

/// A caller that reads the attacker's defender and the player it is judged for, but not the source's own
/// combat entry (parse's last flag).
ValidSelector attackingOnly(const QString &text)
{
    return ValidSelector::parse(text, {.allowAttackingRefs = true});
}

QStringList linkReasons(const QString &ability)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") + ability + QLatin1Char('\n');
    return checkAbilityLink(CardScript::parse(text).faces[0].abilities[0]);
}

bool has(const QStringList &reasons, const char *reason)
{
    return reasons.contains(QString::fromLatin1(reason));
}

} // namespace

// COMBAT-REFS: a static's keyword walk passes the source but not the resolving player, so You / Opponents fall
// back to the attack's recorded defender against the source's controller.
TEST(T8_192AttackingANamedPlayer, OpponentFallsBackToTheRecordedDefender)
{
    const ValidSelector opponent = ValidSelector::parse("Creature.attacking Opponent", {.allowCombatRefs = true});
    EXPECT_TRUE(opponent.isSupported());
    EXPECT_EQ(opponent.matches(attacker(true, true, 2, 1)), Match::Yes);
    EXPECT_EQ(opponent.matches(attacker(true, true, 1, 1)), Match::No);
    EXPECT_EQ(opponent.matches(attacker(true, false, -1, 1)), Match::Unknown);
    EXPECT_EQ(opponent.matches(attacker(false, true, 2, 1)), Match::No);
    const ValidSelector you = ValidSelector::parse("Creature.attacking You", {.allowCombatRefs = true});
    EXPECT_EQ(you.matches(attacker(true, true, 1, 1)), Match::Yes);
    EXPECT_EQ(you.matches(attacker(true, true, 2, 1)), Match::No);
    EXPECT_EQ(you.matches(attacker(true, false, -1, 1)), Match::Unknown);
}

// The recorded defender is only a fallback: a filled attackingYou stays the answer.
TEST(T8_192AttackingANamedPlayer, FilledAttackingYouWinsOverTheDefender)
{
    const ValidSelector opponent = ValidSelector::parse("Creature.attacking Opponent", {.allowCombatRefs = true});
    EXPECT_EQ(opponent.matches(attacker(true, true, 2, 1, true, false)), Match::Yes);
    EXPECT_EQ(opponent.matches(attacker(true, true, 1, 1, true, true)), Match::No);
}

// A creature that isn't attacking attacks no player, even with attackingYou filled, as every battlefield card has.
TEST(T8_192AttackingANamedPlayer, IdleCreatureIsNotAttackingAnyPlayer)
{
    const CardFacts idle = attacker(false, false, -1, 1, true, false);
    for (const char *form : {"Creature.attacking Opponent", "Creature.attacking You"}) {
        EXPECT_EQ(ValidSelector::parse(form, {.allowCombatRefs = true}).matches(idle), Match::No) << form;
    }
    for (const char *form : {"Creature.!attacking Opponent", "Creature.!attacking You"}) {
        EXPECT_EQ(ValidSelector::parse(form, {.allowCombatRefs = true}).matches(idle), Match::Yes) << form;
    }
}

// COMBAT-REFS: attackingYouOrYourPW reads the attack's player, not the source's entry.
TEST(T8_192AttackingANamedPlayer, AttackingYouOrYourPWNeedsOnlyTheAttackingForms)
{
    const QString text = QStringLiteral("Creature.attackingYouOrYourPW");
    EXPECT_FALSE(ValidSelector::parse(text).isSupported());
    EXPECT_TRUE(attackingOnly(text).isSupported());
    EXPECT_EQ(attackingOnly(text).matches(attacker(true, true, 1, 1, true, true)), Match::Yes);
    EXPECT_EQ(attackingOnly(text).matches(attacker(true, true, 1, 1, true, false)), Match::No);
    EXPECT_EQ(attackingOnly(text).matches(attacker(true, true, 1, 1)), Match::Unknown);
    // The source-combat forms still need the source's own entry.
    EXPECT_FALSE(attackingOnly(QStringLiteral("Creature.blockingSource")).isSupported());
    EXPECT_FALSE(attackingOnly(QStringLiteral("Creature.blockedBySource")).isSupported());
}

// TGT-SAC-SOURCE: a cost that sacrifices the source leaves no combat entry to read at resolve, but the attacking
// forms read the target's attack: they stay accepted.
TEST(T8_192AttackingANamedPlayer, SacSourceTargetStillReadsTheAttackingForms)
{
    const QString cost = QStringLiteral(" | Cost$ W Sac<1/CARDNAME>");
    EXPECT_FALSE(has(linkReasons(QStringLiteral("Destroy | ValidTgts$ Creature.attackingYouOrYourPW") + cost),
                     "valid:ValidTgts.attackingYouOrYourPW"));
    EXPECT_FALSE(has(linkReasons(QStringLiteral("Destroy | ValidTgts$ Creature.attackingYou") + cost),
                     "valid:ValidTgts.attackingYou"));
    // The source-relative forms still need the source's own entry.
    EXPECT_TRUE(has(linkReasons(QStringLiteral("Destroy | ValidTgts$ Creature.blockingSource") + cost),
                    "valid:ValidTgts.blockingSource"));
}
