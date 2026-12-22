// t8-156: history this turn, small support-check pieces.
// - `ValidTgts$ Player.LostLifeThisTurn`: the player target form the history already answers for counts.
// - `ValidTgts$ Any.wasDealtDamageThisTurn`: players are kept when the property can be asked of them too.
// Scripts are made-up cards; no card names are branched on.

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
    CardFacts facts;
    facts.typesKnown = true;
    facts.types = {"Creature"};
    return facts;
}

FaceSupport supportOf(const char *body)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\n") + QString::fromUtf8(body);
    return checkSupport(CardScript::parse(text).faces.value(0));
}

} // namespace

// `ValidTgts$ Player.LostLifeThisTurn`: the shared player reader names the form; the target picker enforces it.
TEST(T8156HistoryThisTurn, LostLifeThisTurnIsAPlayerTargetRestriction)
{
    const TargetSpec spec = TargetSpec::parse("Player.LostLifeThisTurn");
    EXPECT_TRUE(spec.isSupported()) << spec.unsupported.join(',').toStdString();
    EXPECT_EQ(spec.players, TargetSpec::Any);
    EXPECT_TRUE(spec.lostLifeThisTurn);
    EXPECT_FALSE(spec.hasCards);
    EXPECT_FALSE(TargetSpec::parse("Player").lostLifeThisTurn);
    // A plain player term beside it lifts the restriction, like the other player restrictions.
    EXPECT_FALSE(TargetSpec::parse("Player.LostLifeThisTurn,Player").lostLifeThisTurn);
    // Only the Player base is read: an Opponent spelling would widen to every player, so it stays manual.
    EXPECT_FALSE(TargetSpec::parse("Opponent.LostLifeThisTurn").isSupported());
}

// `ValidTgts$ Any.wasDealtDamageThisTurn`: a player can answer it from the damage they took, so players stay.
TEST(T8156HistoryThisTurn, AnyWasDealtDamageThisTurnKeepsPlayersAndCards)
{
    const TargetSpec spec = TargetSpec::parse("Any.wasDealtDamageThisTurn");
    EXPECT_TRUE(spec.isSupported()) << spec.unsupported.join(',').toStdString();
    EXPECT_EQ(spec.players, TargetSpec::Any);
    EXPECT_TRUE(spec.wasDealtDamageThisTurn);
    CardFacts damaged = creature();
    damaged.dealtDamageKnown = true;
    damaged.dealtDamage = true;
    EXPECT_EQ(spec.cards.matches(damaged), Match::Yes);
    CardFacts untouched = creature();
    untouched.dealtDamageKnown = true;
    EXPECT_EQ(spec.cards.matches(untouched), Match::No);
    // The player form is only read for `Any.`; a bare player term stays manual.
    EXPECT_FALSE(TargetSpec::parse("Player.wasDealtDamageThisTurn").isSupported());
}

// The two shapes reach the support check: a LoseLife link and a DealDamage link.
TEST(T8156HistoryThisTurn, SupportCheckAcceptsTheTwoShapes)
{
    const FaceSupport loseLife = supportOf(
        "A:AB$ LoseLife | Cost$ 1 | ValidTgts$ Player.LostLifeThisTurn | LifeAmount$ 1 | SpellDescription$ x\n");
    ASSERT_EQ(loseLife.abilities.size(), 1);
    EXPECT_TRUE(loseLife.abilities[0].supported) << loseLife.abilities[0].reasons.join(',').toStdString();

    const FaceSupport damage =
        supportOf("A:SP$ DealDamage | ValidTgts$ Any.wasDealtDamageThisTurn | NumDmg$ 1 | SpellDescription$ x\n");
    ASSERT_EQ(damage.abilities.size(), 1);
    EXPECT_TRUE(damage.abilities[0].supported) << damage.abilities[0].reasons.join(',').toStdString();
}
