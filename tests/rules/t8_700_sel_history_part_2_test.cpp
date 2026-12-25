#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/target_spec.h>
#include <libcockatrice/rules/valid_selector.h>

using namespace rules;

namespace
{
CardFacts creature()
{
    CardFacts f;
    f.typesKnown = true;
    f.types = {"Creature"};
    return f;
}

QStringList reasonsOf(const QString &body)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Creature Rat\nPT:2/2\n") + body + QLatin1Char('\n');
    return checkSupport(CardScript::parse(text).faces[0]).vetoReasons;
}
} // namespace

TEST(T8700SelHistory, CardScriptsAreSupported)
{
    EXPECT_TRUE(reasonsOf(QStringLiteral("T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | "
                                         "ValidCard$ Card.Self+dealtCombatDamageThisTurn Player | Execute$ TrigReturn\n"
                                         "SVar:TrigReturn:DB$ ChangeZone | Defined$ TriggeredNewCardLKICopy | "
                                         "Origin$ Graveyard | Destination$ Battlefield"))
                    .isEmpty());
    EXPECT_TRUE(reasonsOf(QStringLiteral("A:AB$ LoseLife | Cost$ B | ValidTgts$ Player.wasDealtDamageThisTurnBySource | "
                                         "LifeAmount$ 1"))
                    .isEmpty());
    EXPECT_TRUE(reasonsOf(QStringLiteral("T:Mode$ Always | TriggerZones$ Battlefield | Execute$ TrigSac\n"
                                         "SVar:TrigSac:DB$ Sacrifice | SacValid$ Creature.dealtCombatDamageThisTurn You | "
                                         "Defined$ Player.Opponent"))
                    .isEmpty());
}

// Wave of Rats: `Card.Self+dealtCombatDamageThisTurn Player`.
TEST(T8700SelHistory, CombatDamageToAnyPlayer)
{
    const ValidSelector s = ValidSelector::parse("Creature.dealtCombatDamageThisTurn Player");
    ASSERT_TRUE(s.isSupported());
    CardFacts f = creature();
    EXPECT_EQ(s.matches(f), Match::Unknown);
    f.dealtCombatDamageToPlayerKnown = true;
    EXPECT_EQ(s.matches(f), Match::No);
    f.dealtCombatDamageToPlayerThisTurn = true;
    EXPECT_EQ(s.matches(f), Match::Yes);
}

// Witch-king of Angmar: `Creature.dealtCombatDamageThisTurn You`.
TEST(T8700SelHistory, CombatDamageToYou)
{
    const ValidSelector s = ValidSelector::parse("Creature.dealtCombatDamageThisTurn You");
    ASSERT_TRUE(s.isSupported());
    CardFacts f = creature();
    EXPECT_EQ(s.matches(f), Match::Unknown);
    f.dealtCombatDamageToYouKnown = true;
    EXPECT_EQ(s.matches(f), Match::No);
    f.dealtCombatDamageToYouThisTurn = true;
    EXPECT_EQ(s.matches(f), Match::Yes);
    // The player and you records are separate.
    f.dealtCombatDamageToYouThisTurn = false;
    f.dealtCombatDamageToPlayerKnown = true;
    f.dealtCombatDamageToPlayerThisTurn = true;
    EXPECT_EQ(s.matches(f), Match::No);
}

// Wicked Akuba: `ValidTgts$ Player.wasDealtDamageThisTurnBySource`.
TEST(T8700SelHistory, PlayerDealtDamageBySourceTarget)
{
    const TargetSpec any = TargetSpec::parse("Player.wasDealtDamageThisTurnBySource");
    EXPECT_TRUE(any.unsupported.isEmpty());
    EXPECT_TRUE(any.dealtDamageBySource);
    EXPECT_FALSE(any.dealtDamageBySourceCombat);
    EXPECT_EQ(any.players, TargetSpec::Any);

    const TargetSpec combat = TargetSpec::parse("Player.wasDealtCombatDamageThisTurnBySource");
    EXPECT_TRUE(combat.unsupported.isEmpty());
    EXPECT_TRUE(combat.dealtDamageBySource);
    EXPECT_TRUE(combat.dealtDamageBySourceCombat);

    // A plain player term in the same list lifts the restriction.
    EXPECT_FALSE(TargetSpec::parse("Player.wasDealtDamageThisTurnBySource,Player").dealtDamageBySource);
}
