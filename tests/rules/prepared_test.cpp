// PREPARED-1 (CR 723): `AlterAttribute | Attributes$ Prepared` is understood by the support side (also with
// `Activate$ False`), the other attributes stay manual, and since PREPARED-3 the prepare spell face adds no reason
// of its own (the server casts the copy). Fixtures are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{

QStringList reasonsOf(const QString &line)
{
    return checkAbilityLink(ScriptAbility::parse(line));
}

TEST(PreparedSpec, SelfTargetedAndUnpreparedFormsAreSupported)
{
    EXPECT_TRUE(reasonsOf("DB$ AlterAttribute | Attributes$ Prepared").isEmpty());
    EXPECT_TRUE(reasonsOf("DB$ AlterAttribute | ValidTgts$ Creature | Attributes$ Prepared").isEmpty());
    EXPECT_TRUE(
        reasonsOf("DB$ AlterAttribute | ValidTgts$ Creature | Attributes$ Prepared | Activate$ False").isEmpty());
    EXPECT_TRUE(reasonsOf("DB$ AlterAttribute | Defined$ Valid Creature.YouCtrl | Attributes$ Prepared").isEmpty());
}

TEST(PreparedSpec, OtherAttributesAndOddActivateValuesStayManual)
{
    // `Attributes$ Commander` is read since #3505; with an `Activate` it is not, and an unknown attribute stays manual.
    EXPECT_TRUE(reasonsOf("DB$ AlterAttribute | Attributes$ Commander").isEmpty());
    EXPECT_TRUE(
        reasonsOf("DB$ AlterAttribute | Attributes$ Commander | Activate$ False").contains("attribute:Commander"));
    EXPECT_EQ(reasonsOf("DB$ AlterAttribute | Attributes$ Bogus"), QStringList{"attribute:Bogus"});
    EXPECT_TRUE(reasonsOf("DB$ AlterAttribute | Attributes$ Suspected | Activate$ False").isEmpty());
    EXPECT_FALSE(reasonsOf("DB$ AlterAttribute | Attributes$ Suspected | Activate$ X").isEmpty());
    EXPECT_FALSE(reasonsOf("DB$ AlterAttribute | Attributes$ Prepared | Activate$ True").isEmpty());
    EXPECT_FALSE(reasonsOf("DB$ AlterAttribute | Attributes$ Prepared | Activate$ X").isEmpty());
}

TEST(PreparedSpec, PrepareSpellFaceIsMarkedAndAddsNoManualReason)
{
    const CardScript script = CardScript::parse(
        "Name:Test Fox\nManaCost:2 W\nTypes:Creature Fox\nPT:2/3\nT:Mode$ Attacks | ValidCard$ Card.Self | Execute$ "
        "Prep"
        "\nSVar:Prep:DB$ AlterAttribute | Attributes$ Prepared\nAlternateMode:Prepare\nALTERNATE\n\nName:Test Hop\n"
        "ManaCost:W\nTypes:Instant\nA:SP$ Draw | NumCards$ 1\n");
    ASSERT_EQ(script.faces.size(), 2);
    EXPECT_FALSE(script.faces[0].prepareSpell);
    EXPECT_TRUE(script.faces[1].prepareSpell);
    const FaceSupport front = checkSupport(script.faces[0]);
    ASSERT_EQ(front.abilities.size(), 1);
    EXPECT_TRUE(front.abilities[0].supported) << "the designation itself is automated";
    const FaceSupport back = checkSupport(script.faces[1]);
    for (const AbilitySupport &a : back.abilities) {
        EXPECT_FALSE(a.reasons.contains("prepared:cast-copy"));
    }
    EXPECT_EQ(back.abilities.size(), 1) << "the spell is the only ability; no extra manual entry";
}

TEST(PreparedSpec, OrdinaryBackFacesAreNotMarked)
{
    const CardScript script = CardScript::parse("Name:Test A\nTypes:Creature\nAlternateMode:DoubleFaced\nALTERNATE\n"
                                                "Name:Test B\nTypes:Creature\n");
    ASSERT_EQ(script.faces.size(), 2);
    EXPECT_FALSE(script.faces[1].prepareSpell);
}

} // namespace
