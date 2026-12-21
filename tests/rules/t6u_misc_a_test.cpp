/**
 * @file t6u_misc_a_test.cpp
 * @brief u-misc-a: mixed one-offs read from shared seams. `Animate`'s `Colors$ All` sets every colour, and
 *        `SP$ PermanentNoncreature` enters like a creature permanent spell. Made-up cards in Forge's script syntax.
 */

#include <gtest/gtest.h>
#include <libcockatrice/rules/animate_spec.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
CardFace faceWith(const QString &ability)
{
    return CardScript::parse(QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\n") + ability).faces[0];
}

AnimateSpec animate(const QString &params)
{
    const CardFace face = faceWith(QStringLiteral("A:AB$ Animate | ") + params);
    return AnimateSpec::parse(face.abilities[0], face.svars);
}

bool spellSupported(const QString &params)
{
    const CardFace face = faceWith(QStringLiteral("A:SP$ ") + params);
    const FaceSupport support = checkSupport(face);
    return support.abilities.size() == 1 && support.abilities[0].supported;
}
} // namespace

TEST(T6uMiscA, AnimateColorsAllIsEveryColor)
{
    const AnimateSpec all = animate(QStringLiteral("Defined$ Self | Colors$ All"));
    EXPECT_TRUE(all.isSupported()) << all.unsupported.join(',').toStdString();
    QStringList colors = all.colors;
    colors.sort();
    EXPECT_EQ(colors, (QStringList{"Black", "Blue", "Green", "Red", "White"}));
}

TEST(T6uMiscA, AnimateColorsAllCombinesWithANamedColor)
{
    const AnimateSpec all = animate(QStringLiteral("Defined$ Self | Colors$ All,Colorless | OverwriteColors$ True"));
    EXPECT_TRUE(all.isSupported()) << all.unsupported.join(',').toStdString();
    EXPECT_TRUE(all.colors.contains(QStringLiteral("White")));
    EXPECT_TRUE(all.colors.contains(QStringLiteral("Green")));
}

TEST(T6uMiscA, AnimateKeepsAnUnknownColorWordManual)
{
    const AnimateSpec unknown = animate(QStringLiteral("Defined$ Self | Colors$ Rainbow"));
    EXPECT_FALSE(unknown.isSupported());
    EXPECT_TRUE(unknown.unsupported.contains(QStringLiteral("colors:Rainbow")));
}

TEST(T6uMiscA, PermanentNoncreatureEntersLikePermanentCreature)
{
    EXPECT_TRUE(spellSupported(QStringLiteral("PermanentNoncreature | Cost$ B B B")));
    EXPECT_TRUE(spellSupported(QStringLiteral("PermanentCreature | Cost$ 2 G")));
}

TEST(T6uMiscA, PermanentNoncreatureKeepsAnUnknownParamManual)
{
    // The spell carries nothing but its cost and the text-only params; anything else has no reader.
    EXPECT_FALSE(spellSupported(QStringLiteral("PermanentNoncreature | Cost$ B B B | Bogus$ True")));
}
