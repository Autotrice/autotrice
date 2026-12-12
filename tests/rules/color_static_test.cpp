/** @file color_static_test.cpp
 *  @brief `SetColor$` on a Continuous static (layer 5) is judged by ColorStatic.
 *  @ingroup Tests
 */

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/pt_static.h>
#include <libcockatrice/rules/script_support.h>

namespace
{

QStringList reasonsOf(const char *text)
{
    const rules::CardScript script = rules::CardScript::parse(QString::fromLatin1(text));
    const rules::FaceSupport support = rules::checkSupport(script.faces.value(0));
    QStringList reasons = support.vetoReasons;
    for (const auto &keyword : support.keywordLines) {
        reasons.append(keyword.reasons);
    }
    return reasons;
}

TEST(ColorStaticTest, ParsesColorsAllChosenAndColorless)
{
    using rules::ColorStatic;
    using rules::ScriptAbility;
    const ColorStatic two = ColorStatic::parse(
        ScriptAbility::parse(QStringLiteral("Mode$ Continuous | Affected$ Creature | SetColor$ Blue & Red")));
    EXPECT_TRUE(two.supported());
    EXPECT_EQ(two.colors, (QStringList{"Blue", "Red"}));
    EXPECT_TRUE(ColorStatic::parse(ScriptAbility::parse(QStringLiteral(
                                       "Mode$ Continuous | CharacteristicDefining$ True | SetColor$ All")))
                    .all);
    EXPECT_TRUE(ColorStatic::parse(ScriptAbility::parse(QStringLiteral(
                                       "Mode$ Continuous | AffectedDefined$ Self | SetColor$ ChosenColor")))
                    .chosen);
    const ColorStatic none = ColorStatic::parse(
        ScriptAbility::parse(QStringLiteral("Mode$ Continuous | AffectedDefined$ Enchanted | SetColor$ Colorless")));
    EXPECT_TRUE(none.supported());
    EXPECT_TRUE(none.colors.isEmpty());
    EXPECT_FALSE(ColorStatic::parse(ScriptAbility::parse(
                                        QStringLiteral("Mode$ Continuous | Affected$ Creature | SetColor$ Purple")))
                     .supported());
}

TEST(ColorStaticTest, PlainColorStaticsAreSupported)
{
    EXPECT_TRUE(reasonsOf(R"(Name:Test Enchant
ManaCost:1 U
Types:Enchantment Aura
K:Enchant creature
S:Mode$ Continuous | AffectedDefined$ Enchanted | SetColor$ Colorless
)")
                    .isEmpty());
    EXPECT_TRUE(reasonsOf(R"(Name:Test Chameleon
ManaCost:2
Types:Artifact Creature Shapeshifter
PT:2/2
S:Mode$ Continuous | CharacteristicDefining$ True | SetColor$ All
)")
                    .isEmpty());
}

TEST(ColorStaticTest, ColorBesidePtIsSupported)
{
    EXPECT_TRUE(reasonsOf(R"(Name:Test Aura
ManaCost:1 R
Types:Enchantment Aura
K:Enchant creature
S:Mode$ Continuous | AffectedDefined$ Enchanted | SetPower$ 3 | SetToughness$ 3 | SetColor$ Green
)")
                    .isEmpty());
}

TEST(ColorStaticTest, UnknownColorOrNonBattlefieldZoneStaysManual)
{
    EXPECT_FALSE(reasonsOf(R"(Name:Test Bad
ManaCost:1
Types:Enchantment
S:Mode$ Continuous | Affected$ Creature | SetColor$ Rainbow
)")
                     .isEmpty());
    EXPECT_FALSE(reasonsOf(R"(Name:Test Hand Color
ManaCost:1
Types:Enchantment
S:Mode$ Continuous | Affected$ Creature | AffectedZone$ Hand | SetColor$ Blue
)")
                     .isEmpty());
    EXPECT_FALSE(reasonsOf(R"(Name:Test Bad CDA Defined
ManaCost:2
Types:Creature
PT:2/2
S:Mode$ Continuous | CharacteristicDefining$ True | AffectedDefined$ Enchanted | SetColor$ All
)")
                     .isEmpty());
}

} // namespace
