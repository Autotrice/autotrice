// The typed read side of a link (#4656): each accessor reads its own key, and an absent key reads as its default.
#include <gtest/gtest.h>
#include <libcockatrice/rules/link_specs/goad_link_spec.h>
#include <libcockatrice/rules/link_specs/zone_link_spec.h>

using namespace rules;

TEST(LinkSpec, AbsentKeysReadAsDefaults)
{
    const ScriptAbility link = ScriptAbility::parse(QStringLiteral("DB$ Goad"));
    const GoadLinkSpec spec(link);
    EXPECT_FALSE(spec.hasDefined());
    EXPECT_EQ(spec.defined(), QString());
    EXPECT_EQ(spec.duration(QStringLiteral("UntilYourNextTurn")), "UntilYourNextTurn");
    EXPECT_EQ(spec.named(QStringLiteral("NoSuchKey")), QString());
    EXPECT_FALSE(spec.hasNamed(QStringLiteral("NoSuchKey")));
}

TEST(LinkSpec, PresentKeysReadTheirOwnValue)
{
    const ScriptAbility link =
        ScriptAbility::parse(QStringLiteral("DB$ Goad | Defined$ Targeted | Duration$ Permanent"));
    const GoadLinkSpec spec(link);
    EXPECT_TRUE(spec.hasDefined());
    EXPECT_EQ(spec.defined(), "Targeted");
    EXPECT_EQ(spec.duration(), "Permanent");
}

TEST(LinkSpec, IsAViewOfTheLink)
{
    ScriptAbility link = ScriptAbility::parse(QStringLiteral("DB$ ChangeZone | Origin$ Hand"));
    const ZoneLinkSpec spec(link);
    EXPECT_EQ(spec.origin(), "Hand");
    link = ScriptAbility::parse(QStringLiteral("DB$ ChangeZone | Origin$ Library"));
    EXPECT_EQ(spec.origin(), "Library");
}
