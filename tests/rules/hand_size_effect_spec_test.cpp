// Effect-made Continuous static: SetMaxHandSize Unlimited for the rest of the game.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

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

const char *kUnlimited = "SVar:Hand:Mode$ Continuous | Affected$ You | SetMaxHandSize$ Unlimited\n";
} // namespace

TEST(HandSizeEffectSpecTest, UnlimitedPermanentIsSupported)
{
    EXPECT_TRUE(supported("Effect | StaticAbilities$ Hand | Duration$ Permanent", kUnlimited));
}

TEST(HandSizeEffectSpecTest, UnlimitedAsSubAbilityIsSupported)
{
    EXPECT_TRUE(supported("Draw | NumCards$ 1 | SubAbility$ DBEff",
                          "SVar:DBEff:DB$ Effect | StaticAbilities$ Hand | Duration$ Permanent\n"
                          "SVar:Hand:Mode$ Continuous | Affected$ You | SetMaxHandSize$ Unlimited\n"));
}

TEST(HandSizeEffectSpecTest, NumericAndRaiseOnEffectStaySupportedAsBefore)
{
    // Out of scope for this slice; pinned so it does not regress.
    EXPECT_TRUE(supported("Effect | StaticAbilities$ Hand | Duration$ Permanent",
                          "SVar:Hand:Mode$ Continuous | Affected$ You | SetMaxHandSize$ 2\n"));
}

TEST(HandSizeEffectSpecTest, DependentOrUnknownHandSizeStaysUnsupported)
{
    EXPECT_FALSE(supported("Effect | StaticAbilities$ Hand | Duration$ Permanent",
                           "SVar:Hand:Mode$ Continuous | Affected$ You | SetMaxHandSize$ X\n"));
    EXPECT_FALSE(supported("Effect | StaticAbilities$ Hand | Duration$ Permanent",
                           "SVar:Hand:Mode$ Continuous | Affected$ Player.Chosen | SetMaxHandSize$ Unlimited\n"));
}
