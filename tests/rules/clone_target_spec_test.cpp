// Clone CloneTarget$ Targeted and the Duration$ forms that go with them.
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

TEST(CloneTargetSpecTest, UnsupportedDurationStaysRefused)
{
    EXPECT_FALSE(supported("Clone | CloneTarget$ Targeted | Choices$ Creature.Other | ValidTgts$ Creature.YouCtrl | "
                           "Duration$ UntilTargetedUntaps"));
    // UntilHostLeavesPlay is read since #3682: the copy is tied to its source.
    EXPECT_TRUE(supported("Clone | CloneTarget$ Targeted | Choices$ Creature.Other | ValidTgts$ Creature.YouCtrl | "
                          "Duration$ UntilHostLeavesPlay"));
    // UntilYourNextTurn is read since J7 (#1550).
    EXPECT_TRUE(supported("Clone | CloneTarget$ Targeted | Choices$ Creature.Other | ValidTgts$ Creature.YouCtrl | "
                          "Duration$ UntilYourNextTurn"));
}

TEST(CloneTargetSpecTest, UnnamedFormsStayRefused)
{
    // Targeted needs both a target and a Choices$ pick.
    EXPECT_FALSE(supported("Clone | CloneTarget$ Targeted | Choices$ Creature.Other"));
    EXPECT_FALSE(supported("Clone | CloneTarget$ Targeted | ValidTgts$ Creature.YouCtrl"));
    // Valid ... and ReplacedCard stay manual; ParentTarget and Self are read.
    EXPECT_FALSE(supported("Clone | CloneTarget$ Valid Creature.YouCtrl | Choices$ Creature | ValidTgts$ Creature"));
    EXPECT_TRUE(supported("Clone | CloneTarget$ ParentTarget | ValidTgts$ Creature"));
    EXPECT_TRUE(supported("Clone | CloneTarget$ Self | ValidTgts$ Creature"));
    EXPECT_FALSE(supported("Clone | CloneTarget$ ReplacedCard | ValidTgts$ Creature"));
}

TEST(CloneTargetSpecTest, TargetedStillRefusesAnUnsupportedChoicesSelector)
{
    EXPECT_FALSE(supported("Clone | CloneTarget$ Targeted | Choices$ Creature.Frobnicated | ValidTgts$ Creature"));
}

TEST(CloneTargetSpecTest, UntargetedCloneUnchanged)
{
    // The ordinary forms keep their answers: Choices$ and ValidTgts$ name the source, and Defined$ Self is a Clone
    // subject (Q5a).
    EXPECT_TRUE(supported("Clone | Choices$ Creature.Other"));
    EXPECT_TRUE(supported("Clone | ValidTgts$ Creature"));
    EXPECT_TRUE(supported("Clone | Defined$ Self"));
}
