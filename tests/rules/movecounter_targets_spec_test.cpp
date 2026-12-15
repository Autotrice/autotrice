// MoveCounter with two ValidTgts (source then destination) and CounterNum Any: MoveCounter with two ValidTgts (source
// then destination) and CounterNum Any Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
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
} // namespace

TEST(MovecounterTargetsSpecTest, TwoTargetsAnyKindAnyAmountIsSupported)
{
    // Resourceful Defense shape: source then destination, controller picks kind and amount.
    EXPECT_TRUE(supported("MoveCounter | ValidTgts$ Permanent.YouCtrl | TargetMin$ 2 | TargetMax$ 2 | "
                          "CounterType$ Any | CounterNum$ Any"));
    EXPECT_TRUE(supported("MoveCounter | ValidTgts$ Creature | TargetMin$ 2 | TargetMax$ 2 | CounterType$ Any | "
                          "CounterNum$ Any | TgtPrompt$ Select two targets"));
    EXPECT_TRUE(supported("MoveCounter | ValidTgts$ Permanent | TargetMin$ 2 | TargetMax$ 2 | TargetUnique$ True | "
                          "CounterType$ Any | CounterNum$ Any"));
}

TEST(MovecounterTargetsSpecTest, ActivatedAbilityForm)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:2\nTypes:Artifact\n"
                                        "A:AB$ MoveCounter | Cost$ 4 W | ValidTgts$ Permanent.YouCtrl | "
                                        "TargetMin$ 2 | TargetMax$ 2 | CounterType$ Any | CounterNum$ Any\n");
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    ASSERT_EQ(s.abilities.size(), 1);
    EXPECT_TRUE(s.abilities[0].supported) << s.abilities[0].reasons.join(",").toStdString();
}

TEST(MovecounterTargetsSpecTest, UnsupportedNeighboursStayManual)
{
    // One target with no Source$ names only one end.
    EXPECT_FALSE(supported("MoveCounter | ValidTgts$ Creature | CounterType$ Any | CounterNum$ Any"));
    // Three targets are not a source/destination pair.
    EXPECT_FALSE(supported("MoveCounter | ValidTgts$ Creature | TargetMin$ 2 | TargetMax$ 3 | CounterType$ Any | "
                           "CounterNum$ Any"));
    // Source$ Defined forms are out of scope.
    EXPECT_FALSE(supported("MoveCounter | Source$ Targeted | ValidTgts$ Creature | TargetMin$ 2 | TargetMax$ 2 | "
                           "CounterType$ Any | CounterNum$ Any"));
    // Players are not permanents.
    EXPECT_FALSE(supported("MoveCounter | ValidTgts$ Player | TargetMin$ 2 | TargetMax$ 2 | CounterType$ Any | "
                           "CounterNum$ Any"));
}
