// Effect RememberObjects$ Valid <selector> with a Continuous grant over IsRemembered: Effect RememberObjects$ Valid
// <selector> with a Continuous grant over IsRemembered Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/effects/effect_static.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
const char *kStatic =
    "\nSVar:Cant:Mode$ Continuous | Affected$ Card.IsRemembered | AddHiddenKeyword$ CARDNAME can't block.";

bool supported(const char *ability, const char *extra = kStatic)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") + QString::fromLatin1(ability) +
                         QLatin1Char('\n') + QString::fromLatin1(extra);
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.abilities.size() == 1 && s.abilities[0].supported;
}
} // namespace

TEST(EffectRememberValidSpecTest, ValidSelectorIsRemembered)
{
    EXPECT_TRUE(supported("Effect | RememberObjects$ Valid Creature.OppCtrl | StaticAbilities$ Cant | "
                          "Duration$ UntilYourNextTurn"));
}

TEST(EffectRememberValidSpecTest, ParsedSpecKeepsTheSelector)
{
    const QMap<QString, QString> svars{
        {"Cant", "Mode$ Continuous | Affected$ Card.IsRemembered | AddHiddenKeyword$ CARDNAME can't block."}};
    const EffectStaticSpec spec = EffectStaticSpec::parse(
        ScriptAbility::parse("DB$ Effect | RememberObjects$ Valid Creature.OppCtrl | StaticAbilities$ Cant | "
                             "Duration$ UntilYourNextTurn"),
        svars);
    EXPECT_EQ(spec.reasons, QStringList{});
    EXPECT_EQ(spec.rememberValid, QStringLiteral("Creature.OppCtrl"));
    EXPECT_TRUE(spec.untilNextTurn);
}

TEST(EffectRememberValidSpecTest, UnsupportedSelectorStaysManual)
{
    EXPECT_FALSE(supported("Effect | RememberObjects$ Valid Creature.noSuchProperty | StaticAbilities$ Cant"));
    EXPECT_FALSE(supported("Effect | RememberObjects$ Valid  | StaticAbilities$ Cant"));
}

TEST(EffectRememberValidSpecTest, OtherRememberFormsStillRefused)
{
    EXPECT_FALSE(supported("Effect | RememberObjects$ TargetedSource | StaticAbilities$ Cant"));
}

TEST(EffectRememberValidSpecTest, TargetedSourceNeedsACardTargetOnTheLink)
{
    const QMap<QString, QString> svars{
        {"Cant", "Mode$ Continuous | Affected$ Card.IsRemembered | AddHiddenKeyword$ CARDNAME can't block."}};
    const QString refusal = QStringLiteral("param:Effect.RememberObjects.TargetedSource");

    const EffectStaticSpec untargeted = EffectStaticSpec::parse(
        ScriptAbility::parse("DB$ Effect | RememberObjects$ TargetedSource | StaticAbilities$ Cant"), svars);
    EXPECT_TRUE(untargeted.reasons.contains(refusal)) << untargeted.reasons.join(",").toStdString();
    EXPECT_FALSE(untargeted.remembersCards);

    const EffectStaticSpec targeted = EffectStaticSpec::parse(
        ScriptAbility::parse("DB$ Effect | ValidTgts$ Creature | RememberObjects$ TargetedSource | "
                             "StaticAbilities$ Cant"),
        svars);
    EXPECT_EQ(targeted.reasons, QStringList{});
    EXPECT_EQ(targeted.rememberObjects, QStringLiteral("Targeted"));
}
