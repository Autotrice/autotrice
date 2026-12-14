// W24-2: MayPlay spend-as-any-color: MaySpendManaAsAnyColor$ is the same permission as MayPlayIgnoreColor$.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/play_permission_static.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
PlayPermissionStatic permission(const char *line)
{
    return PlayPermissionStatic::parse(ScriptAbility::parse(QString::fromLatin1(line)));
}

bool staticSupported(const char *line)
{
    const QString text =
        QStringLiteral("Name:Test\nManaCost:1\nTypes:Enchantment\nS:") + QString::fromLatin1(line) + QLatin1Char('\n');
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return !s.vetoedByStatic;
}
} // namespace

TEST(MayplayAnyspendSpecTest, SpendAsAnyColorIsRecorded)
{
    const PlayPermissionStatic p = permission("Mode$ Continuous | Affected$ Card.YouOwn | AffectedZone$ Exile | "
                                              "MayPlay$ True | MaySpendManaAsAnyColor$ True");
    EXPECT_TRUE(p.isSupported()) << p.reasons.join(',').toStdString();
    EXPECT_TRUE(p.ignoreColor);
    EXPECT_FALSE(p.ignoreType);
}

TEST(MayplayAnyspendSpecTest, SameAsIgnoreColor)
{
    const PlayPermissionStatic a = permission("Mode$ Continuous | Affected$ Card.YouOwn | AffectedZone$ Graveyard | "
                                              "MayPlay$ True | MaySpendManaAsAnyColor$ True");
    const PlayPermissionStatic b = permission("Mode$ Continuous | Affected$ Card.YouOwn | AffectedZone$ Graveyard | "
                                              "MayPlay$ True | MayPlayIgnoreColor$ True");
    EXPECT_EQ(a.ignoreColor, b.ignoreColor);
    EXPECT_EQ(a.isSupported(), b.isSupported());
}

TEST(MayplayAnyspendSpecTest, CombinesWithAltCostAndIgnoreType)
{
    const PlayPermissionStatic p = permission("Mode$ Continuous | Affected$ Card.YouOwn | AffectedZone$ Graveyard | "
                                              "MayPlay$ True | MayPlayAltManaCost$ PayLife<2> | "
                                              "MaySpendManaAsAnyColor$ True | MayPlayIgnoreType$ True");
    EXPECT_TRUE(p.isSupported()) << p.reasons.join(',').toStdString();
    EXPECT_TRUE(p.ignoreColor);
    EXPECT_TRUE(p.ignoreType);
    EXPECT_EQ(p.altCost, QStringLiteral("PayLife<2>"));
}

TEST(MayplayAnyspendSpecTest, NonTrueValueStaysManual)
{
    const PlayPermissionStatic p = permission("Mode$ Continuous | Affected$ Card.YouOwn | AffectedZone$ Exile | "
                                              "MayPlay$ True | MaySpendManaAsAnyColor$ False");
    EXPECT_FALSE(p.isSupported());
    EXPECT_FALSE(p.ignoreColor);
}

TEST(MayplayAnyspendSpecTest, CardWithTheParamIsSupported)
{
    EXPECT_TRUE(staticSupported("Mode$ Continuous | Affected$ Card.YouOwn | AffectedZone$ Exile | MayPlay$ True | "
                                "MaySpendManaAsAnyColor$ True"));
}
