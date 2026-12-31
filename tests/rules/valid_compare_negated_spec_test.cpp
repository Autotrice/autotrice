// E2: stat comparisons and negated properties: E2: stat comparisons and negated properties
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/valid_selector.h>

using namespace rules;

namespace
{
bool supported(const char *ability, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") + QString::fromLatin1(ability) +
                         QLatin1Char('\n') + QString::fromLatin1(extra);
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.abilities.size() == 1 && s.abilities[0].supported;
}
} // namespace

TEST(ValidCompareNegatedSpecTest, NegatedXNeedsXAllowed)
{
    EXPECT_FALSE(ValidSelector::parse("Creature.!cmcLEX").isSupported());
    const ValidSelector s = ValidSelector::parse("Creature.!cmcLEX", {.allowX = true});
    EXPECT_TRUE(s.isSupported());
    EXPECT_TRUE(s.usesX());
    EXPECT_EQ(s.xVar, QStringLiteral("X"));
    EXPECT_FALSE(ValidSelector::parse("Creature.!powerLTY", {.allowX = true}).isSupported());
    EXPECT_TRUE(ValidSelector::parse("Creature.!powerLTY", {.allowX = true, .allowY = true}).isSupported());
}

TEST(ValidCompareNegatedSpecTest, NegatedXMatches)
{
    const ValidSelector s = ValidSelector::parse("Creature.!cmcLEX", {.allowX = true});
    CardFacts c;
    c.typesKnown = true;
    c.types = {"Creature"};
    c.cmcKnown = true;
    c.cmc = 3;
    EXPECT_EQ(s.matches(c), Match::Unknown); // X not bound
    c.xValue = 2;
    EXPECT_EQ(s.matches(c), Match::Yes);
    c.xValue = 3;
    EXPECT_EQ(s.matches(c), Match::No);
    c.cmcKnown = false;
    EXPECT_EQ(s.matches(c), Match::Unknown);
}

TEST(ValidCompareNegatedSpecTest, UnknownPropertyStaysUnsupportedWhenNegated)
{
    EXPECT_FALSE(ValidSelector::parse("Creature.!bogusProp", {.allowX = true}).isSupported());
    EXPECT_FALSE(ValidSelector::parse("Creature.!cmcLEZ", {.allowX = true}).isSupported());
}

TEST(ValidCompareNegatedSpecTest, DestroyAllWithNegatedX)
{
    EXPECT_TRUE(supported("DestroyAll | ValidCards$ Creature.!cmcLEX", "SVar:X:Number$2"));
    EXPECT_FALSE(supported("DestroyAll | ValidCards$ Creature.!bogusProp", "SVar:X:Number$2"));
}

TEST(ValidCompareNegatedSpecTest, NamedSVarNeedsOptIn)
{
    EXPECT_FALSE(ValidSelector::parse("Creature.cmcLEFoo", {.allowX = true, .allowY = true}).isSupported());
    EXPECT_FALSE(ValidSelector::parse("Creature.!cmcLEFoo", {.allowX = true, .allowY = true}).isSupported());
    EXPECT_FALSE(ValidSelector::parse("Creature.cmcLEFoo", {.allowNamedVar = true}).isSupported());
    const ValidSelector plain =
        ValidSelector::parse("Creature.cmcLEFoo", {.allowX = true, .allowY = true, .allowNamedVar = true});
    EXPECT_TRUE(plain.isSupported());
    EXPECT_TRUE(plain.usesX());
    EXPECT_EQ(plain.xVar, QStringLiteral("Foo"));
    const ValidSelector negated =
        ValidSelector::parse("Creature.!powerGTBar2", {.allowX = true, .allowY = true, .allowNamedVar = true});
    EXPECT_TRUE(negated.isSupported());
    EXPECT_EQ(negated.xVar, QStringLiteral("Bar2"));
}

TEST(ValidCompareNegatedSpecTest, NamedSVarBindsAndMatches)
{
    ValidSelector s =
        ValidSelector::parse("Creature.!cmcLEFoo", {.allowX = true, .allowY = true, .allowNamedVar = true});
    CardFacts c;
    c.typesKnown = true;
    c.types = {"Creature"};
    c.cmcKnown = true;
    c.cmc = 3;
    EXPECT_EQ(s.matches(c), Match::Unknown); // Foo not bound
    s.bindX(2);
    EXPECT_EQ(s.matches(c), Match::Yes);
    s.bindX(3);
    EXPECT_EQ(s.matches(c), Match::No);
}

TEST(ValidCompareNegatedSpecTest, MixedVarsAndUnknownStayUnsupported)
{
    EXPECT_FALSE(
        ValidSelector::parse("Creature.cmcLEFoo+powerGEX", {.allowX = true, .allowY = true, .allowNamedVar = true})
            .isSupported());
    EXPECT_FALSE(ValidSelector::parse("Creature.!bogusProp", {.allowX = true, .allowY = true, .allowNamedVar = true})
                     .isSupported());
    EXPECT_FALSE(ValidSelector::parse("Creature.cmcLEfoo", {.allowX = true, .allowY = true, .allowNamedVar = true})
                     .isSupported());
}

TEST(ValidCompareNegatedSpecTest, UnsupportedWithSVarsReadsNamedSVar)
{
    QMap<QString, QString> svars;
    svars.insert("Foo", "Count$xPaid");
    EXPECT_TRUE(ValidSelector::unsupportedWithSVars("Creature.cmcLEFoo", &svars).isEmpty());
    EXPECT_TRUE(ValidSelector::unsupportedWithSVars("Creature.!cmcLEFoo", &svars).isEmpty());
    EXPECT_FALSE(ValidSelector::unsupportedWithSVars("Creature.cmcLEFoo", nullptr).isEmpty());
    EXPECT_FALSE(ValidSelector::unsupportedWithSVars("Creature.cmcLEBar", &svars).isEmpty());
    EXPECT_FALSE(ValidSelector::unsupportedWithSVars("Creature.bogusProp", &svars).isEmpty());
}

TEST(ValidCompareNegatedSpecTest, SeekAcceptsNamedSVar)
{
    const QString seek = QStringLiteral("Name:T\nManaCost:1\nTypes:Sorcery\n"
                                        "A:SP$ Seek | Type$ Creature.cmcLEFoo\nSVar:Foo:Count$xPaid\n");
    const FaceSupport s = checkSupport(CardScript::parse(seek).faces[0]);
    ASSERT_EQ(s.abilities.size(), 1);
    EXPECT_TRUE(s.abilities[0].supported);
    const QString bad = QStringLiteral("Name:T\nManaCost:1\nTypes:Sorcery\nA:SP$ Seek | Type$ Creature.cmcLEFoo\n");
    const FaceSupport b = checkSupport(CardScript::parse(bad).faces[0]);
    ASSERT_EQ(b.abilities.size(), 1);
    EXPECT_FALSE(b.abilities[0].supported);
}

TEST(ValidCompareNegatedSpecTest, LibrarySearchAcceptsNamedSVar)
{
    const QString good = QStringLiteral("Name:T\nManaCost:1\nTypes:Sorcery\n"
                                        "A:SP$ ChangeZone | Origin$ Library | Destination$ Hand | ChangeType$ "
                                        "Creature.cmcLEFoo\nSVar:Foo:Count$xPaid\n");
    const FaceSupport s = checkSupport(CardScript::parse(good).faces[0]);
    ASSERT_EQ(s.abilities.size(), 1);
    EXPECT_TRUE(s.abilities[0].supported);
    const QString bad = QStringLiteral("Name:T\nManaCost:1\nTypes:Sorcery\nA:SP$ ChangeZone | Origin$ Library | "
                                       "Destination$ Hand | ChangeType$ Creature.cmcLEFoo\n");
    const FaceSupport b = checkSupport(CardScript::parse(bad).faces[0]);
    ASSERT_EQ(b.abilities.size(), 1);
    EXPECT_FALSE(b.abilities[0].supported);
}
