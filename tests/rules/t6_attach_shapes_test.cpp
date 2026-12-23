// Second pass over the Attach / Unattach shapes (Plan 6): Choices and Chooser forms, the Unattach
// Defined$ forms the handler resolves, and Animate's target beside a Defined$ that names it.
// Scripts are made-up cards mirroring the Forge scripts that were still blocked.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList reasons(const char *line)
{
    return checkAbilityLink(ScriptAbility::parse(QString::fromLatin1(line)));
}
} // namespace

TEST(T6AttachShapesTest, UnattachDefinedFormsTheHandlerResolves)
{
    // Disarm / Fulgent Distraction: the Equipment attached to the card this link targeted.
    EXPECT_EQ(reasons("SP$ Unattach | ValidTgts$ Creature | Defined$ Valid Equipment.AttachedTo Card.targetedBy"),
              QStringList{});
    EXPECT_EQ(reasons("DB$ Unattach | Defined$ Valid Equipment.AttachedTo Card.targetedBy"), QStringList{});
    // Ogre Geargrabber: the Equipment an earlier link remembered.
    EXPECT_EQ(reasons("DB$ Unattach | Defined$ Remembered"), QStringList{});
    // Stolen Uniform / Unexpected Request: the card a delayed trigger remembered (last known information).
    EXPECT_EQ(reasons("DB$ Unattach | Defined$ DelayTriggerRememberedLKI"), QStringList{});
    // Forms the card resolver cannot read still stay manual.
    EXPECT_FALSE(reasons("DB$ Unattach | Defined$ You").isEmpty());
    EXPECT_FALSE(reasons("DB$ Unattach | Defined$ ValidStack Spell").isEmpty());
}

TEST(T6AttachShapesTest, AttachChooserAsksTheNamedPlayer)
{
    // Kudzu / Steam Vines: the controller of the land this Aura enchants picks the next land.
    EXPECT_EQ(reasons("DB$ Attach | Object$ Self | Chooser$ TriggeredCardController | Choices$ Land | Optional$ True"),
              QStringList{});
    // A chooser that names no single player stays manual.
    EXPECT_FALSE(reasons("DB$ Attach | Object$ Self | Chooser$ Each | Choices$ Land").isEmpty());
}

TEST(T6AttachShapesTest, AttachChoicesReadTheHostsController)
{
    // Simic Guildmage (#2733): another permanent with the same controller as the one the targeted Aura is on.
    EXPECT_EQ(reasons("AB$ Attach | ValidTgts$ Aura.AttachedTo Permanent | Object$ Targeted | "
                      "Choices$ Permanent.sharesControllerWith AttachedBy Targeted | Move$ True"),
              QStringList{});
}

TEST(T6AttachShapesTest, OtherAttachChoicesRelationsStayManual)
{
    // Glamer Spinners: the relation to the target itself, not to the host of a targeted Aura, is still not read.
    EXPECT_TRUE(reasons("DB$ Attach | ValidTgts$ Permanent | Object$ Valid Aura.AttachedTo Targeted | "
                        "Choices$ Permanent.sharesControllerWith Targeted | Move$ True")
                    .contains("attach:choices"));
    // Enchantment Alteration: the type relation reads the attached Aura as its reference.
    EXPECT_TRUE(reasons("SP$ Attach | ValidTgts$ Aura.AttachedTo Creature,Aura.AttachedTo Land | Object$ Targeted | "
                        "Choices$ Creature.sharesCardTypeWith AttachedBy Targeted.Creature,Land.sharesCardTypeWith "
                        "AttachedBy Targeted.Land | Move$ True")
                    .contains("attach:choices"));
}

TEST(T6AttachShapesTest, AnimateDefinedTargetedIsTheTarget)
{
    // Asymmetry Sage: `Defined$ Targeted` beside ValidTgts$ names the same card, not a second subject.
    const QStringList sage = reasons("DB$ Animate | ValidTgts$ Creature.YouCtrl | Defined$ Targeted | Power$ 3");
    EXPECT_FALSE(sage.contains("target:ambiguous")) << sage.join(',').toStdString();
    // An earlier link's target beside this link's own is still two subjects.
    EXPECT_TRUE(reasons("DB$ Animate | ValidTgts$ Creature.YouCtrl | Defined$ ParentTarget | Power$ 3")
                    .contains("target:ambiguous"));
}
