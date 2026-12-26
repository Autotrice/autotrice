/** @file t8_699_sel_history_part_1_test.cpp
 *  @brief t8-699: selector words that read per-object history. Scripts are made-up copies in Forge syntax.
 *  @ingroup Tests
 */

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/valid_selector.h>

using namespace rules;

namespace
{
QStringList reasonsOf(const char *body)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Creature Dragon\nPT:2/2\n") +
                         QString::fromLatin1(body) + QLatin1Char('\n');
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    QStringList out = s.vetoReasons;
    for (const AbilitySupport &a : s.abilities) {
        out += a.reasons;
    }
    return out;
}

CardFacts creature()
{
    CardFacts f;
    f.typesKnown = true;
    f.types = {"Creature"};
    return f;
}
} // namespace

TEST(SelHistoryPart1, HasDevouredIsSupportedAndReadsTheFact)
{
    const ValidSelector s = ValidSelector::parse("Creature.HasDevoured");
    EXPECT_TRUE(s.isSupported());
    CardFacts f = creature();
    EXPECT_EQ(s.matches(f), Match::Unknown);
    f.hasDevouredKnown = true;
    EXPECT_EQ(s.matches(f), Match::No);
    f.hasDevoured = true;
    EXPECT_EQ(s.matches(f), Match::Yes);
}

TEST(SelHistoryPart1, HasDevouredStaticLeavesTheDump)
{
    const QStringList r = reasonsOf(
        "K:Devour:1\n"
        "S:Mode$ Continuous | Affected$ Card.Self+HasDevoured | AddKeyword$ Flying | Description$ Flying if devoured.");
    EXPECT_FALSE(r.contains(QStringLiteral("valid:HasDevoured"))) << r.join(",").toStdString();
}

TEST(SelHistoryPart1, DealtDamageToOppReadsTheFact)
{
    const ValidSelector s = ValidSelector::parse("Creature.dealtDamageToOppThisTurn");
    EXPECT_TRUE(s.isSupported());
    CardFacts f = creature();
    EXPECT_EQ(s.matches(f), Match::Unknown);
    f.dealtDamageToOppKnown = true;
    EXPECT_EQ(ValidSelector::parse("Creature.dealtDamageToOppThisTurn").matches(f), Match::No);
    f.dealtDamageToOpp = true;
    EXPECT_EQ(ValidSelector::parse("Creature.dealtDamageToOppThisTurn").matches(f), Match::Yes);
    // damage dealt to the resolving player is a different fact
    EXPECT_EQ(ValidSelector::parse("Creature.dealtDamageToYouThisTurn").matches(f), Match::Unknown);
}
