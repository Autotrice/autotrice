// t8-156: history this turn, three small support-check pieces.
// - `countersReceivedThisTurn_<op><n>_<kind>_<who>` as a card selector property, answered from the turn
//   history's counter record.
// - `ValidTgts$ Player.LostLifeThisTurn`: the player target form the history already answers for counts.
// - `ValidTgts$ Any.wasDealtDamageThisTurn`: players are kept when the property can be asked of them too.
// Scripts are made-up cards; no card names are branched on.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/effect_registry.h>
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

/// One card that received @p amount counters of @p kind this turn, put by the resolving player or not.
CardFacts countersReceived(const QString &kind, int amount, bool byYou, bool byYouKnown = true)
{
    CardFacts facts = creature();
    facts.countersReceivedThisTurnKnown = true;
    facts.countersReceivedThisTurn.append({kind, amount, byYouKnown, byYou});
    return facts;
}

FaceSupport supportOf(const char *body)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\n") + QString::fromUtf8(body);
    return checkSupport(CardScript::parse(text).faces.value(0));
}

} // namespace

// The property parses as a card property and reads the counter record: comparator, count, kind and putter.
TEST(T8156HistoryThisTurn, CountersReceivedThisTurnIsACardProperty)
{
    const ValidSelector sel = ValidSelector::parse("Creature.YouCtrl+countersReceivedThisTurn_GE1_P1P1_You");
    EXPECT_TRUE(sel.isSupported()) << sel.unsupported.join(',').toStdString();

    CardFacts facts = countersReceived("P1P1", 1, true);
    facts.youControl = true;
    EXPECT_EQ(sel.matches(facts), Match::Yes);

    // The same counter from another player is not the `_You` form.
    EXPECT_EQ(sel.matches(countersReceived("P1P1", 1, false)), Match::No);
    // Another counter kind is not P1P1.
    EXPECT_EQ(sel.matches(countersReceived("LORE", 2, true)), Match::No);
    // A different amount fails GE1.
    EXPECT_EQ(sel.matches(countersReceived("P1P1", 0, true)), Match::No);
}

TEST(T8156HistoryThisTurn, CountersReceivedThisTurnReadsAnyKindAndEveryComparator)
{
    const ValidSelector any = ValidSelector::parse("countersReceivedThisTurn_GE2_Any_You");
    EXPECT_TRUE(any.isSupported());
    CardFacts facts = creature();
    facts.countersReceivedThisTurnKnown = true;
    facts.countersReceivedThisTurn.append({"P1P1", 1, true, true});
    facts.countersReceivedThisTurn.append({"LORE", 1, true, true});
    EXPECT_EQ(any.matches(facts), Match::Yes); // two counters of any kind
    EXPECT_EQ(ValidSelector::parse("countersReceivedThisTurn_EQ2_Any_You").matches(facts), Match::Yes);
    EXPECT_EQ(ValidSelector::parse("countersReceivedThisTurn_LT2_Any_You").matches(facts), Match::No);
    EXPECT_EQ(ValidSelector::parse("countersReceivedThisTurn_NE3_Any_Player").matches(facts), Match::Yes);
}

TEST(T8156HistoryThisTurn, CountersReceivedThisTurnIsUnknownWithoutTheHistory)
{
    // No read history: the property is unanswerable, not a silent No.
    const ValidSelector sel = ValidSelector::parse("countersReceivedThisTurn_GE1_Any_You");
    EXPECT_EQ(sel.matches(creature()), Match::Unknown);
    // A record whose putter can't be compared with "you" is unknown for the _You form only.
    const CardFacts facts = countersReceived("P1P1", 1, false, false);
    EXPECT_EQ(sel.matches(facts), Match::Unknown);
    EXPECT_EQ(ValidSelector::parse("countersReceivedThisTurn_GE1_Any_Player").matches(facts), Match::Yes);
    // A putter word that is not read stays manual.
    EXPECT_FALSE(ValidSelector::parse("countersReceivedThisTurn_GE1_Any_Opponent").isSupported());
}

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

// The three shapes reach the support check: a LoseLife link, a DealDamage link and an Affected$ static.
TEST(T8156HistoryThisTurn, SupportCheckAcceptsTheThreeShapes)
{
    const FaceSupport loseLife = supportOf(
        "A:AB$ LoseLife | Cost$ 1 | ValidTgts$ Player.LostLifeThisTurn | LifeAmount$ 1 | SpellDescription$ x\n");
    ASSERT_EQ(loseLife.abilities.size(), 1);
    EXPECT_TRUE(loseLife.abilities[0].supported) << loseLife.abilities[0].reasons.join(',').toStdString();

    const FaceSupport damage =
        supportOf("A:SP$ DealDamage | ValidTgts$ Any.wasDealtDamageThisTurn | NumDmg$ 1 | SpellDescription$ x\n");
    ASSERT_EQ(damage.abilities.size(), 1);
    EXPECT_TRUE(damage.abilities[0].supported) << damage.abilities[0].reasons.join(',').toStdString();

    const FaceSupport aura = supportOf("Types:Enchantment Aura\nK:Enchant:Creature\n"
                                       "S:Mode$ Continuous | Affected$ Creature.YouCtrl+"
                                       "countersReceivedThisTurn_GE1_P1P1_You | AddPower$ 1 | "
                                       "Description$ x\n");
    EXPECT_FALSE(aura.vetoedByStatic);
    EXPECT_FALSE(aura.vetoReasons.join(',').contains("countersReceivedThisTurn"))
        << aura.vetoReasons.join(',').toStdString();
}
