// PREPARED-1 (CR 723): `AlterAttribute | Attributes$ Prepared` is understood by the support side (also with
// `Activate$ False`), the other attributes stay manual, and the prepare spell face keeps the card from counting as
// fully automated until the copy can be cast (`prepared:cast-copy`). Fixtures are made-up cards.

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
    EXPECT_TRUE(reasonsOf("DB$ AlterAttribute | ValidTgts$ Creature | Attributes$ Prepared | Activate$ False").isEmpty());
    EXPECT_TRUE(reasonsOf("DB$ AlterAttribute | Defined$ Valid Creature.YouCtrl | Attributes$ Prepared").isEmpty());
}

TEST(PreparedSpec, OtherAttributesAndOddActivateValuesStayManual)
{
    EXPECT_EQ(reasonsOf("DB$ AlterAttribute | Attributes$ Saddled"), QStringList{"attribute:Saddled"});
    EXPECT_FALSE(reasonsOf("DB$ AlterAttribute | Attributes$ Suspected | Activate$ False").isEmpty());
    EXPECT_FALSE(reasonsOf("DB$ AlterAttribute | Attributes$ Prepared | Activate$ True").isEmpty());
    EXPECT_FALSE(reasonsOf("DB$ AlterAttribute | Attributes$ Prepared | Activate$ X").isEmpty());
}

TEST(PreparedSpec, PrepareSpellFaceIsMarkedAndCountsAsNotFull)
{
    const CardScript script = CardScript::parse(
        "Name:Test Fox\nManaCost:2 W\nTypes:Creature Fox\nPT:2/3\nT:Mode$ Attacks | ValidCard$ Card.Self | Execute$ Prep"
        "\nSVar:Prep:DB$ AlterAttribute | Attributes$ Prepared\nAlternateMode:Prepare\nALTERNATE\n\nName:Test Hop\n"
        "ManaCost:W\nTypes:Instant\nA:SP$ Draw | NumCards$ 1\n");
    ASSERT_EQ(script.faces.size(), 2);
    EXPECT_FALSE(script.faces[0].prepareSpell);
    EXPECT_TRUE(script.faces[1].prepareSpell);
    const FaceSupport front = checkSupport(script.faces[0]);
    ASSERT_EQ(front.abilities.size(), 1);
    EXPECT_TRUE(front.abilities[0].supported) << "the designation itself is automated";
    const FaceSupport back = checkSupport(script.faces[1]);
    bool named = false;
    for (const AbilitySupport &a : back.abilities) {
        if (a.reasons.contains("prepared:cast-copy")) {
            named = true;
            EXPECT_FALSE(a.supported);
        }
    }
    EXPECT_TRUE(named);
    EXPECT_EQ(back.abilities.size(), 2);
}

TEST(PreparedSpec, OrdinaryBackFacesAreNotMarked)
{
    const CardScript script = CardScript::parse("Name:Test A\nTypes:Creature\nAlternateMode:DoubleFaced\nALTERNATE\n"
                                                "Name:Test B\nTypes:Creature\n");
    ASSERT_EQ(script.faces.size(), 2);
    EXPECT_FALSE(script.faces[1].prepareSpell);
}

} // namespace
