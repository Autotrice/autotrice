// Static lines below are made-up values in Forge syntax; no card scripts are copied.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/cost.h>
#include <libcockatrice/rules/play_permission_static.h>

using namespace rules;

namespace
{
PlayPermissionStatic permission(const char *line)
{
    return PlayPermissionStatic::parse(ScriptAbility::parse(QString::fromLatin1(line)));
}
} // namespace

TEST(PlayPermissionAltCost, PlainManaIsSupportedAndReadable)
{
    const PlayPermissionStatic p = permission("Mode$ Continuous | Affected$ Card.YouOwn | AffectedZone$ Graveyard | "
                                              "MayPlay$ True | MayPlayAltManaCost$ 1 B");
    EXPECT_TRUE(p.isSupported()) << p.reasons.join(',').toStdString();
    EXPECT_FALSE(p.withoutManaCost);
    EXPECT_EQ(p.altCost, QStringLiteral("1 B"));
    const ManaCost mana = ManaCost::parse(p.altCost);
    EXPECT_TRUE(mana.valid);
    EXPECT_EQ(mana.manaValue(), 2);
}

TEST(PlayPermissionAltCost, NonManaPriceIsKeptAsWritten)
{
    const PlayPermissionStatic p = permission("Mode$ Continuous | Affected$ Card.YouOwn | AffectedZone$ Graveyard | "
                                              "MayPlay$ True | MayPlayAltManaCost$ PayLife<2>");
    EXPECT_TRUE(p.isSupported()) << p.reasons.join(',').toStdString();
    EXPECT_FALSE(ManaCost::parse(p.altCost).valid); // the server leaves this one to be paid by hand
}

TEST(PlayPermissionAltCost, SpendAsAnyColorIsOnlyRecorded)
{
    const PlayPermissionStatic p = permission("Mode$ Continuous | Affected$ Card.YouOwn | AffectedZone$ Exile | "
                                              "MayPlay$ True | MayPlayIgnoreColor$ True");
    EXPECT_TRUE(p.ignoreColor);
    EXPECT_TRUE(p.altCost.isEmpty());
}
