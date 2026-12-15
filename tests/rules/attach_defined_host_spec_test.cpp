// Attach: Defined host with targets, computed TargetMax: Attach: Defined host with targets, computed TargetMax
// Scripts are made-up cards.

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

TEST(AttachDefinedHostSpecTest, DefinedHostWithOneTargetedAttacherIsSupported)
{
    EXPECT_EQ(reasons("DB$ Attach | ValidTgts$ Equipment.YouCtrl | Object$ Targeted | Defined$ Self"), QStringList{});
    EXPECT_EQ(reasons("DB$ Attach | ValidTgts$ Equipment | Object$ ThisTargetedCard | Defined$ Self"), QStringList{});
    EXPECT_EQ(reasons("DB$ Attach | ValidTgts$ Aura.YouCtrl | TargetMin$ 0 | TargetMax$ 1 | Object$ Targeted | "
                      "Defined$ Self"),
              QStringList{});
}

TEST(AttachDefinedHostSpecTest, UnsupportedShapesStayManual)
{
    // The target can't be both the attacher and the host, and a host must be named.
    EXPECT_FALSE(reasons("DB$ Attach | ValidTgts$ Equipment | Object$ Targeted | Defined$ Targeted").isEmpty());
    EXPECT_FALSE(reasons("DB$ Attach | ValidTgts$ Equipment | Object$ Targeted").isEmpty());
    // Computed TargetMax and several targets are out of scope.
    EXPECT_FALSE(
        reasons("DB$ Attach | ValidTgts$ Equipment | TargetMax$ X | Object$ Targeted | Defined$ Self").isEmpty());
    EXPECT_FALSE(
        reasons("DB$ Attach | ValidTgts$ Equipment | TargetMax$ 2 | Object$ Targeted | Defined$ Self").isEmpty());
    // Player hosts.
    EXPECT_FALSE(reasons("DB$ Attach | ValidTgts$ Player | Object$ Targeted | Defined$ Self").isEmpty());
}
