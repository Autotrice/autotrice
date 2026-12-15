// Attach: Defined host with targets, computed TargetMax: Attach: Defined host with targets, computed TargetMax
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
/// A creature whose attack trigger runs the made-up `DB$ Attach` step.
bool supported(const char *step, const char *extraSvars = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Creature Bear\nPT:1/1\n"
                                        "T:Mode$ Attacks | ValidCard$ Card.Self | Execute$ TrigAttach | "
                                        "TriggerDescription$ x\nSVar:TrigAttach:") +
                         QString::fromLatin1(step) + QLatin1Char('\n') + QString::fromLatin1(extraSvars);
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    for (const AbilitySupport &a : s.abilities) {
        if (!a.supported) {
            return false;
        }
    }
    return true;
}
} // namespace

TEST(AttachDefinedHostSpecTest, ComputedTargetMaxWithDefinedHost)
{
    EXPECT_TRUE(supported("DB$ Attach | ValidTgts$ Equipment.YouCtrl | TargetMin$ 0 | TargetMax$ MaxTargets | "
                          "Object$ Targeted | Defined$ Self",
                          "SVar:MaxTargets:Count$Valid Equipment.YouCtrl\n"));
    EXPECT_TRUE(supported("DB$ Attach | ValidTgts$ Equipment.YouCtrl | TargetMin$ 0 | TargetMax$ MaxTargets | "
                          "Object$ Targeted | Defined$ TriggeredAttackerLKICopy",
                          "SVar:MaxTargets:Count$Valid Equipment.YouCtrl\n"));
    EXPECT_TRUE(supported("DB$ Attach | ValidTgts$ Equipment.YouCtrl | TargetMin$ 0 | TargetMax$ 3 | "
                          "Object$ Targeted | Defined$ Self"));
}

TEST(AttachDefinedHostSpecTest, StillManual)
{
    // No SVar to count, or a bound that depends on the target.
    EXPECT_FALSE(supported("DB$ Attach | ValidTgts$ Equipment | TargetMin$ 0 | TargetMax$ MaxTargets | "
                           "Object$ Targeted | Defined$ Self"));
    // The target is the host: several hosts stay manual.
    EXPECT_FALSE(supported("DB$ Attach | ValidTgts$ Creature | TargetMax$ 2"));
    EXPECT_FALSE(supported("DB$ Attach | ValidTgts$ Creature | TargetMax$ MaxTargets",
                           "SVar:MaxTargets:Count$Valid Creature\n"));
    // Zero is not a count.
    EXPECT_FALSE(supported("DB$ Attach | ValidTgts$ Equipment | TargetMax$ 0 | Object$ Targeted | Defined$ Self"));
}
