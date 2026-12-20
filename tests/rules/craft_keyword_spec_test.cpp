// KW-CRAFT: `K:Craft` is read as the activated ability `AB$ Craft`: its mana cost, its
// `ExileCtrlOrGrave` materials and the least number to exile. Script lines are copied from Forge card
// scripts as written; the cards are not copied.

#include <gtest/gtest.h>
#include <libcockatrice/rules/attach_spec.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/craft_spec.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
CardFace faceOf(const QString &text)
{
    return CardScript::parse(text).faces.value(0);
}

const char *kAltar = "Name:Test Altar\nManaCost:2 B\nTypes:Artifact\n"
                     "K:Craft:2 B B XMin1 ExileCtrlOrGrave<X/Creature.Other>\nSVar:X:Count$xPaid\n";
const char *kNet = "Name:Test Net\nManaCost:2 U\nTypes:Artifact\n"
                   "K:Craft:1 U ExileCtrlOrGrave<1/Artifact.Other>\n";
const char *kEye = "Name:Test Eye\nManaCost:3\nTypes:Artifact\n"
                   "K:Craft:6 ExileCtrlOrGrave<2/Permanent.Other/permanent>:two that share a card type:the two\n";
const char *kFlail = "Name:Test Flail\nManaCost:R\nTypes:Artifact Equipment\n"
                     "K:Craft:3 R R ExileCtrlOrGrave<1/Artifact.Other>\n";
} // namespace

TEST(CraftSpecTest, ReadsManaCostAndMaterials)
{
    const CraftSpec altar = CraftSpec::parse(QStringLiteral("Craft:2 B B XMin1 ExileCtrlOrGrave<X/Creature.Other>"));
    ASSERT_TRUE(altar.present);
    EXPECT_EQ(altar.manaCost, QStringLiteral("2 B B"));
    ASSERT_EQ(altar.materials.size(), 1);
    EXPECT_TRUE(altar.materials[0].amountIsX);
    EXPECT_EQ(altar.materials[0].xMin, 1);
    EXPECT_EQ(altar.materials[0].selectorText, QStringLiteral("Creature.Other"));
    EXPECT_EQ(altar.minimum(), 1);
    EXPECT_TRUE(altar.isSupported()) << altar.reasons.join(", ").toStdString();

    const CraftSpec net = CraftSpec::parse(QStringLiteral("Craft:1 U ExileCtrlOrGrave<1/Artifact.Other>"));
    ASSERT_TRUE(net.present);
    EXPECT_EQ(net.manaCost, QStringLiteral("1 U"));
    ASSERT_EQ(net.materials.size(), 1);
    EXPECT_FALSE(net.materials[0].amountIsX);
    EXPECT_EQ(net.materials[0].amount, 1);
    EXPECT_EQ(net.minimum(), 1);
}

TEST(CraftSpecTest, ReadsSeveralMaterialsAndDescriptions)
{
    const CraftSpec four = CraftSpec::parse(
        QStringLiteral("Craft:4 ExileCtrlOrGrave<1/Dinosaur.Other> ExileCtrlOrGrave<1/Merfolk.Other> "
                       "ExileCtrlOrGrave<1/Pirate.Other> ExileCtrlOrGrave<1/Vampire.Other>:a Dinosaur, a Merfolk, "
                       "a Pirate, and a Vampire:the four"));
    ASSERT_TRUE(four.present);
    EXPECT_EQ(four.manaCost, QStringLiteral("4"));
    ASSERT_EQ(four.materials.size(), 4);
    EXPECT_EQ(four.minimum(), 4);
    EXPECT_EQ(four.materialsDescription, QStringLiteral("a Dinosaur, a Merfolk, a Pirate, and a Vampire"));
    EXPECT_EQ(four.countDescription, QStringLiteral("the four"));
    EXPECT_TRUE(four.isSupported()) << four.reasons.join(", ").toStdString();
}

TEST(CraftSpecTest, ReadsTheXMinimum)
{
    const CraftSpec spec =
        CraftSpec::parse(QStringLiteral("Craft:8 U XMin4 ExileCtrlOrGrave<X/Permanent.Other/nonland permanent>"));
    ASSERT_TRUE(spec.present);
    EXPECT_EQ(spec.manaCost, QStringLiteral("8 U"));
    ASSERT_EQ(spec.materials.size(), 1);
    EXPECT_TRUE(spec.materials[0].amountIsX);
    EXPECT_EQ(spec.materials[0].xMin, 4);
    EXPECT_EQ(spec.minimum(), 4);
}

TEST(CraftSpecTest, KeepsUnsupportedShapesOut)
{
    // A material word other than ExileCtrlOrGrave is another Craft shape.
    const CraftSpec fromGrave = CraftSpec::parse(QStringLiteral("Craft:3 R R ExileFromGrave<2/Card.Other>"));
    ASSERT_TRUE(fromGrave.present);
    EXPECT_FALSE(fromGrave.isSupported());
    EXPECT_FALSE(fromGrave.reasons.isEmpty());

    // A selector the matcher can't read.
    const CraftSpec odd = CraftSpec::parse(QStringLiteral("Craft:2 B ExileCtrlOrGrave<1/Creature.nonPurple+YouCtrl>"));
    ASSERT_TRUE(odd.present);
    EXPECT_FALSE(odd.isSupported());

    // A non-numeric, non-X amount.
    const CraftSpec bad = CraftSpec::parse(QStringLiteral("Craft:2 B ExileCtrlOrGrave/Y/Creature>"));
    EXPECT_FALSE(bad.isSupported());
}

TEST(CraftKeywordTest, IsASyntheticSorceryAbility)
{
    const CardFace altar = faceOf(QString::fromLatin1(kAltar));
    ASSERT_EQ(AttachSpec::activatedAbilityCount(altar), 1);
    ScriptAbility ability;
    ASSERT_TRUE(AttachSpec::activatedAbility(altar, 0, ability));
    EXPECT_EQ(ability.api, QStringLiteral("Craft"));
    EXPECT_EQ(ability.param(QStringLiteral("Cost")), QStringLiteral("2 B B"));
    EXPECT_EQ(ability.param(QStringLiteral("SorcerySpeed")), QStringLiteral("True"));
    EXPECT_FALSE(ability.param(QStringLiteral("Craft")).isEmpty());
    EXPECT_TRUE(checkAbilityLink(ability).isEmpty()) << checkAbilityLink(ability).join(", ").toStdString();
    EXPECT_FALSE(AttachSpec::activatedAbility(altar, 1, ability));
}

TEST(CraftKeywordTest, TheAbilityListNumbersEveryCraftKeyword)
{
    const CardFace flail = faceOf(QString::fromLatin1(kFlail));
    ASSERT_EQ(AttachSpec::activatedAbilityCount(flail), 1);
    ScriptAbility ability;
    ASSERT_TRUE(AttachSpec::activatedAbility(flail, 0, ability));
    EXPECT_EQ(ability.param(QStringLiteral("Cost")), QStringLiteral("3 R R"));
}

TEST(CraftKeywordTest, KeywordSupportReportsTheMaterials)
{
    const FaceSupport altar = checkSupport(faceOf(QString::fromLatin1(kAltar)));
    ASSERT_EQ(altar.keywordLines.size(), 1);
    EXPECT_EQ(altar.keywordLines[0].family, QStringLiteral("Craft"));
    EXPECT_TRUE(altar.keywordLines[0].recognised);
    EXPECT_TRUE(altar.keywordLines[0].reasons.isEmpty()) << altar.keywordLines[0].reasons.join(", ").toStdString();

    const FaceSupport unsupported = checkSupport(
        faceOf(QStringLiteral("Name:Test\nTypes:Artifact\nK:Craft:2 B ExileCtrlOrGrave<1/Creature.nonPurple>")));
    ASSERT_EQ(unsupported.keywordLines.size(), 1);
    EXPECT_FALSE(unsupported.keywordLines[0].reasons.isEmpty());
}

TEST(CraftKeywordTest, UnsupportedMaterialStaysManual)
{
    const CardFace odd =
        faceOf(QStringLiteral("Name:Test\nTypes:Artifact\nK:Craft:2 B ExileCtrlOrGrave<1/Creature.nonPurple>"));
    ScriptAbility ability;
    ASSERT_TRUE(AttachSpec::activatedAbility(odd, 0, ability));
    EXPECT_FALSE(checkAbilityLink(ability).isEmpty());
}
