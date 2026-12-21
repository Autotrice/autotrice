// DIG-TARGETED-OWNER: "its owner exiles the top card of their library" reads the owner of an earlier link's target.
// Made-up Forge-syntax cards; no card names are special-cased.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/player_spec.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
FaceSupport supportOf(const char *digLine)
{
    const QString text =
        QStringLiteral("Name:Test Swap\nManaCost:3 R\nTypes:Instant\n"
                       "A:SP$ ChangeZone | ValidTgts$ Permanent | Origin$ Battlefield | Destination$ Library | "
                       "SubAbility$ DBDig\n"
                       "SVar:DBDig:%1\n")
            .arg(QString::fromUtf8(digLine));
    return checkSupport(CardScript::parse(text).faces.value(0));
}

bool mentions(const FaceSupport &s, const QString &reason)
{
    for (const AbilitySupport &a : s.abilities) {
        if (a.reasons.contains(reason)) {
            return true;
        }
    }
    return false;
}
} // namespace

TEST(DigTargetedOwnerTest, ParsesTheForm)
{
    EXPECT_EQ(PlayerSpec::parse("TargetedOwner").kind, PlayerSpec::Kind::TargetedOwner);
}

TEST(DigTargetedOwnerTest, DigAfterATargetedLinkIsSupported)
{
    const FaceSupport s =
        supportOf("DB$ Dig | DigNum$ 1 | ChangeNum$ All | DestinationZone$ Exile | Defined$ TargetedOwner");
    EXPECT_FALSE(mentions(s, QStringLiteral("defined:Dig.TargetedOwner")));
}

TEST(DigTargetedOwnerTest, DigWithItsOwnPlayerTargetStaysRefused)
{
    const FaceSupport s = supportOf(
        "DB$ Dig | DigNum$ 1 | ChangeNum$ All | DestinationZone$ Exile | ValidTgts$ Opponent | Defined$ TargetedOwner");
    EXPECT_TRUE(mentions(s, QStringLiteral("defined:Dig.TargetedOwner")));
}

// The shared target-player post-pass reads TargetedOwner for every family, Mill included.
TEST(DigTargetedOwnerTest, OtherPlayerApisReadTheSameTargetedOwner)
{
    const FaceSupport s = supportOf("DB$ Mill | NumCards$ 1 | Defined$ TargetedOwner");
    EXPECT_FALSE(mentions(s, QStringLiteral("defined:Mill.TargetedOwner")));
}
