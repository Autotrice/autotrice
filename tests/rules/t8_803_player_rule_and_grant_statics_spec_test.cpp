// Mode$ ActivateAbilityAsIfHaste: read as a cast-restriction-style static (Shang-Chi, Thousand-Year Elixir, Tyvar).
// Scripts are the real static lines on made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/cast_restriction.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
CardFace faceOf(const char *staticLine)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Creature Human\nPT:1/1\nS:") +
                         QString::fromLatin1(staticLine) + QLatin1Char('\n');
    return CardScript::parse(text).faces.value(0);
}

FaceSupport supportOf(const char *staticLine)
{
    return checkSupport(faceOf(staticLine));
}
} // namespace

TEST(T8803PlayerRuleAndGrantStaticsSpecTest, AsIfHasteForYourCreaturesParses)
{
    const char *line =
        "Mode$ ActivateAbilityAsIfHaste | ValidCard$ Creature.YouCtrl+inZoneBattlefield | Description$ x";
    const CastRestrictionStatic spec = CastRestrictionStatic::parse(faceOf(line).statics.value(0));
    EXPECT_EQ(spec.kind, CastRestrictionStatic::ActivateAsIfHaste);
    EXPECT_TRUE(spec.isSupported()) << spec.reasons.join(",").toStdString();
    const FaceSupport support = supportOf(line);
    EXPECT_FALSE(support.vetoed) << support.vetoReasons.join(",").toStdString();
}

TEST(T8803PlayerRuleAndGrantStaticsSpecTest, AsIfHasteWithoutBattlefieldWordParses)
{
    const FaceSupport support =
        supportOf("Mode$ ActivateAbilityAsIfHaste | ValidCard$ Creature.YouCtrl | Description$ x");
    EXPECT_FALSE(support.vetoed) << support.vetoReasons.join(",").toStdString();
}

TEST(T8803PlayerRuleAndGrantStaticsSpecTest, AsIfHasteForOtherCreaturesParses)
{
    const FaceSupport support = supportOf(
        "Mode$ ActivateAbilityAsIfHaste | ValidCard$ Creature.Other+YouCtrl+inZoneBattlefield | Description$ x");
    EXPECT_FALSE(support.vetoed) << support.vetoReasons.join(",").toStdString();
}

TEST(T8803PlayerRuleAndGrantStaticsSpecTest, UnknownParamKeepsItManual)
{
    const FaceSupport support =
        supportOf("Mode$ ActivateAbilityAsIfHaste | ValidCard$ Creature.YouCtrl | Bogus$ True | Description$ x");
    EXPECT_TRUE(support.vetoed);
}

TEST(T8803PlayerRuleAndGrantStaticsSpecTest, UnreadableSelectorKeepsItManual)
{
    const FaceSupport support =
        supportOf("Mode$ ActivateAbilityAsIfHaste | ValidCard$ Creature.NoSuchWord | Description$ x");
    EXPECT_TRUE(support.vetoed);
}

TEST(T8803PlayerRuleAndGrantStaticsSpecTest, AsIfHasteWithoutValidCardKeepsItManual)
{
    EXPECT_TRUE(supportOf("Mode$ ActivateAbilityAsIfHaste | Description$ x").vetoed);
}

TEST(T8803PlayerRuleAndGrantStaticsSpecTest, AsIfHasteUnreadNarrowingParamsKeepItManual)
{
    for (const char *extra : {"ValidSA$ Activated", "Caster$ You", "AffectedZone$ Graveyard", "EffectZone$ All",
                              "Condition$ PlayerTurn", "IsPresent$ Card", "CheckSVar$ X"}) {
        const QByteArray line =
            QByteArray("Mode$ ActivateAbilityAsIfHaste | ValidCard$ Creature.YouCtrl | Description$ x | ") + extra;
        EXPECT_TRUE(supportOf(line.constData()).vetoed) << extra;
    }
}
