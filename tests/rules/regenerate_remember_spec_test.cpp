// Regenerate RememberObjects$ and RegenerationAbility$: a RegenerationAbility$ whose SVar the server can read is
// automated (the shield runs it when it is used); RememberObjects$ only feeds it and stays refused. Scripts are
// made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
FaceSupport check(const char *ability, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") + QString::fromLatin1(ability) +
                         QLatin1Char('\n') + QString::fromLatin1(extra);
    return checkSupport(CardScript::parse(text).faces[0]);
}

bool supported(const char *ability, const char *extra = "")
{
    const FaceSupport s = check(ability, extra);
    return s.abilities.size() == 1 && s.abilities[0].supported;
}

bool refusedMentioning(const char *ability, const QString &needle, const char *extra = "")
{
    const FaceSupport s = check(ability, extra);
    if (s.abilities.size() != 1 || s.abilities[0].supported) {
        return false;
    }
    return s.abilities[0].reasons.join(QLatin1Char(' ')).contains(needle);
}
} // namespace

TEST(RegenerateRememberSpecTest, PlainRegenerateStaysSupported)
{
    EXPECT_TRUE(supported("Regenerate | ValidTgts$ Creature"));
    EXPECT_TRUE(supported("Regenerate | Defined$ Self"));
}

TEST(RegenerateRememberSpecTest, RegenerationAbilityIsSupportedWhenItsSVarIsReadable)
{
    const char *extra = "SVar:TrigGain:DB$ GainControl | Defined$ ReplacedCard | NewController$ You\n";
    EXPECT_TRUE(supported("Regenerate | ValidTgts$ Creature | RegenerationAbility$ TrigGain", extra));
    // A follow-up naming an SVar the card doesn't have stays manual.
    EXPECT_FALSE(supported("Regenerate | ValidTgts$ Creature | RegenerationAbility$ Missing", extra));
    EXPECT_TRUE(refusedMentioning("Regenerate | ValidTgts$ Creature | RegenerationAbility$ Missing",
                                  QStringLiteral("svar-missing"), extra));
}

TEST(RegenerateRememberSpecTest, RememberObjectsIsRefused)
{
    EXPECT_FALSE(supported("Regenerate | Defined$ Self | RememberObjects$ Targeted"));
    EXPECT_TRUE(
        refusedMentioning("Regenerate | Defined$ Self | RememberObjects$ Targeted", QStringLiteral("RememberObjects")));
}

TEST(RegenerateRememberSpecTest, RememberObjectsWithSubAbilityIsRefused)
{
    const char *extra = "SVar:DBTrig:DB$ ImmediateTrigger | RememberObjects$ Remembered | Execute$ TrigDraw\n"
                        "SVar:TrigDraw:DB$ Draw | Defined$ DelayTriggerRemembered | NumCards$ 1\n";
    EXPECT_FALSE(
        supported("Regenerate | Defined$ Self | RegenerationAbility$ DBTrig | RememberObjects$ TargetedPlayer", extra));
}
