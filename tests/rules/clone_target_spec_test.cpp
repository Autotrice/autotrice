// Clone CloneTarget$ Targeted / ParentTarget and the Duration$ forms that go with them.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/copy_spec.h>
#include <libcockatrice/rules/script_support.h>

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

CopySpec parseClone(const char *line)
{
    CopySpec spec;
    EXPECT_TRUE(CopySpec::parse(ScriptAbility::parse(QString::fromLatin1(line)), {}, spec));
    return spec;
}
} // namespace

TEST(CloneTargetSpecTest, TargetedParsesWithoutAReason)
{
    const CopySpec s = parseClone("AB$ Clone | Cost$ 2 | CloneTarget$ Targeted | Choices$ Creature.Other | "
                                  "ValidTgts$ Creature.YouCtrl");
    EXPECT_EQ(s.cloneTarget, "Targeted");
    EXPECT_TRUE(s.unsupported.isEmpty());
}

TEST(CloneTargetSpecTest, TargetedCloneIsSupported)
{
    EXPECT_TRUE(supported("Clone | CloneTarget$ Targeted | Choices$ Creature.Other | ValidTgts$ Creature.YouCtrl"));
    EXPECT_TRUE(supported("Clone | CloneTarget$ Targeted | Choices$ Creature.Other | ValidTgts$ Creature.YouCtrl | "
                          "Duration$ UntilEndOfTurn"));
}

TEST(CloneTargetSpecTest, ParentTargetCloneIsSupportedWithDurationForms)
{
    EXPECT_TRUE(supported("Clone | CloneTarget$ ParentTarget | ValidTgts$ Creature | TargetMin$ 0 | TargetMax$ 1"));
    EXPECT_TRUE(supported("Clone | CloneTarget$ ParentTarget | ValidTgts$ Creature | TargetMin$ 0 | TargetMax$ 1 | "
                          "Duration$ UntilEndOfTurn"));
    EXPECT_TRUE(supported("Clone | CloneTarget$ ParentTarget | ValidTgts$ Creature | Duration$ Permanent"));
}

TEST(CloneTargetSpecTest, UnsupportedDurationStaysRefused)
{
    EXPECT_FALSE(supported("Clone | CloneTarget$ ParentTarget | ValidTgts$ Creature | Duration$ UntilHostLeavesPlay"));
    EXPECT_FALSE(supported("Clone | CloneTarget$ Targeted | Choices$ Creature.Other | ValidTgts$ Creature.YouCtrl | "
                           "Duration$ UntilYourNextTurn"));
}

TEST(CloneTargetSpecTest, UnnamedFormsStayRefused)
{
    // Targeted needs both a target and a Choices$ pick; ParentTarget needs this link's own target and no Choices$.
    EXPECT_FALSE(supported("Clone | CloneTarget$ Targeted | Choices$ Creature.Other"));
    EXPECT_FALSE(supported("Clone | CloneTarget$ Targeted | ValidTgts$ Creature.YouCtrl"));
    EXPECT_FALSE(supported("Clone | CloneTarget$ ParentTarget | Choices$ Creature"));
    EXPECT_FALSE(supported("Clone | CloneTarget$ ParentTarget | Choices$ Creature | ValidTgts$ Creature"));
    // Valid ..., Self and ReplacedCard stay manual.
    EXPECT_FALSE(supported("Clone | CloneTarget$ Valid Creature.YouCtrl | Choices$ Creature | ValidTgts$ Creature"));
    EXPECT_FALSE(supported("Clone | CloneTarget$ Self | ValidTgts$ Creature"));
    EXPECT_FALSE(supported("Clone | CloneTarget$ ReplacedCard | ValidTgts$ Creature"));
}

TEST(CloneTargetSpecTest, TargetedStillRefusesAnUnsupportedChoicesSelector)
{
    EXPECT_FALSE(supported("Clone | CloneTarget$ Targeted | Choices$ Creature.Frobnicated | ValidTgts$ Creature"));
}

TEST(CloneTargetSpecTest, UntargetedCloneUnchanged)
{
    // The ordinary forms keep their old answers.
    EXPECT_TRUE(supported("Clone | Choices$ Creature.Other"));
    EXPECT_TRUE(supported("Clone | ValidTgts$ Creature"));
    EXPECT_FALSE(supported("Clone | Defined$ Self"));
}
