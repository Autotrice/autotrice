// CopyPermanent SetColor$: literal colour names are read; anything else, and RememberTokens$, stay manual.

#include <gtest/gtest.h>
#include <libcockatrice/rules/copy_spec.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
CopySpec parseLine(const QString &abilityText)
{
    CopySpec spec;
    EXPECT_TRUE(CopySpec::parse(ScriptAbility::parse(abilityText), {}, spec)) << abilityText.toStdString();
    return spec;
}
} // namespace

TEST(CopySetColor, LiteralColourIsRead)
{
    const CopySpec s = parseLine("SP$ CopyPermanent | ValidTgts$ Creature | SetColor$ Red");
    EXPECT_TRUE(s.isSupported()) << s.unsupported.join(",").toStdString();
    EXPECT_TRUE(s.setsColor);
    EXPECT_EQ(s.setColors, QStringList{"Red"});
}

TEST(CopySetColor, SeveralColoursAndColourless)
{
    const CopySpec two = parseLine("SP$ CopyPermanent | ValidTgts$ Creature | SetColor$ Blue & Black");
    EXPECT_TRUE(two.isSupported());
    EXPECT_EQ(two.setColors, (QStringList{"Blue", "Black"}));
    const CopySpec none = parseLine("SP$ CopyPermanent | ValidTgts$ Creature | SetColor$ Colorless");
    EXPECT_TRUE(none.isSupported());
    EXPECT_TRUE(none.setsColor);
    EXPECT_TRUE(none.setColors.isEmpty());
}

TEST(CopySetColor, ComputedColourStaysManual)
{
    EXPECT_FALSE(parseLine("SP$ CopyPermanent | ValidTgts$ Creature | SetColor$ ChosenColor").isSupported());
    EXPECT_FALSE(parseLine("SP$ CopyPermanent | ValidTgts$ Creature | SetColor$ Purple").isSupported());
}

TEST(CopySetColor, CloneAndEtbCloneReadLiteralColour)
{
    const CopySpec clone = parseLine("DB$ Clone | Choices$ Creature.Other | SetColor$ Black");
    EXPECT_TRUE(clone.isSupported()) << clone.unsupported.join(",").toStdString();
    EXPECT_EQ(clone.setColors, QStringList{"Black"});
    EXPECT_FALSE(parseLine("DB$ Clone | Choices$ Creature | SetColor$ ChosenColor").isSupported());

    CardFace face;
    face.keywords << "ETBReplacement:Copy:DBCopy:Optional";
    face.svars.insert("DBCopy", "DB$ Clone | Choices$ Creature.Other | SetColor$ Black | Optional$ True");
    const EtbCopySpec etb = EtbCopySpec::parse(face);
    EXPECT_TRUE(etb.isReadable()) << etb.unsupported.join(",").toStdString();
    EXPECT_TRUE(etb.clone.setsColor);
}

TEST(CopySetColor, UnsupportedCopyParamsStayRefused)
{
    EXPECT_FALSE(parseLine("SP$ CopyPermanent | ValidTgts$ Creature | SetCreatureTypes$ ChosenType").isSupported());
    EXPECT_FALSE(parseLine("SP$ CopyPermanent | ValidTgts$ Creature | RememberTokens$ Maybe").isSupported());
}

TEST(CopySetColor, SupportCheckAcceptsLiteralColour)
{
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse("SP$ CopyPermanent | ValidTgts$ Creature | SetColor$ Red"), false,
                                 nullptr)
                    .isEmpty());
    EXPECT_FALSE(
        checkAbilityLink(ScriptAbility::parse("SP$ CopyPermanent | ValidTgts$ Creature | SetColor$ X"), false, nullptr)
            .isEmpty());
}
