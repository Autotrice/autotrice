// S3a2: UnlessResolveSubs$ on a link with UnlessCost$ is read by the shared unless path, so every effect API takes it.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/unless_spec.h>
#include <string>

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

const char *kSub = "SVar:Sub:DB$ GainLife | LifeAmount$ 1\n";

UnlessSpec specOf(const char *link)
{
    return UnlessSpec::parse(ScriptAbility::parse(QString::fromLatin1(link)));
}
} // namespace

TEST(UnlessResolveSubsSpec, ParsesWhenPaidAndWhenNotPaid)
{
    EXPECT_EQ(specOf("DB$ GainLife | LifeAmount$ 1 | UnlessCost$ 2").resolveSubs, UnlessSpec::SubsRun::Always);
    const UnlessSpec notPaid = specOf("DB$ GainLife | UnlessCost$ 2 | UnlessResolveSubs$ WhenNotPaid");
    EXPECT_TRUE(notPaid.isSupported());
    EXPECT_TRUE(notPaid.subsRunWhen(false));
    EXPECT_FALSE(notPaid.subsRunWhen(true));
    const UnlessSpec paid = specOf("DB$ GainLife | UnlessCost$ 2 | UnlessResolveSubs$ WhenPaid");
    EXPECT_TRUE(paid.subsRunWhen(true));
    EXPECT_FALSE(paid.subsRunWhen(false));
    EXPECT_TRUE(specOf("DB$ GainLife | UnlessCost$ 2 | UnlessResolveSubs$ Always").subsRunWhen(true));
}

TEST(UnlessResolveSubsSpec, AnUnknownValueIsUnsupported)
{
    const UnlessSpec spec = specOf("DB$ GainLife | UnlessCost$ 2 | UnlessResolveSubs$ Sometimes");
    EXPECT_FALSE(spec.isSupported());
    EXPECT_TRUE(spec.unsupported.contains(QStringLiteral("unless:resolve-subs:Sometimes")));
}

TEST(UnlessResolveSubsSpec, StrippedDropsTheKey)
{
    const ScriptAbility link =
        ScriptAbility::parse(QStringLiteral("DB$ GainLife | UnlessCost$ 2 | UnlessResolveSubs$ WhenPaid"));
    EXPECT_FALSE(UnlessSpec::stripped(link).has(QStringLiteral("UnlessResolveSubs")));
}

TEST(UnlessResolveSubsSpec, EveryApiTakesItBesideUnlessCost)
{
    const char *tail = " | UnlessCost$ 2 | UnlessResolveSubs$ WhenNotPaid | SubAbility$ Sub";
    EXPECT_TRUE(supported((std::string("Counter | TargetType$ Spell | ValidTgts$ Card") + tail).c_str(), kSub));
    EXPECT_TRUE(supported((std::string("Tap | ValidTgts$ Creature") + tail).c_str(), kSub));
    EXPECT_TRUE(supported((std::string("DealDamage | NumDmg$ 2 | ValidTgts$ Creature") + tail).c_str(), kSub));
    EXPECT_TRUE(supported((std::string("Draw | NumCards$ 1 | Defined$ You") + tail).c_str(), kSub));
    EXPECT_TRUE(supported((std::string("LoseLife | LifeAmount$ 2 | Defined$ You") + tail).c_str(), kSub));
    EXPECT_TRUE(supported((std::string("GainLife | LifeAmount$ 2") + tail).c_str(), kSub));
}

TEST(UnlessResolveSubsSpec, WithoutUnlessCostItStaysRefused)
{
    EXPECT_FALSE(supported("GainLife | LifeAmount$ 2 | UnlessResolveSubs$ WhenPaid | SubAbility$ Sub", kSub));
}

TEST(UnlessResolveSubsSpec, AnUnknownValueStaysRefused)
{
    EXPECT_FALSE(
        supported("GainLife | LifeAmount$ 2 | UnlessCost$ 2 | UnlessResolveSubs$ Sometimes | SubAbility$ Sub", kSub));
}
