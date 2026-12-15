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

TEST(AttachDefinedHostSpecTest, InvalidOrMissingHostRefused)
{
    // The target can't be both the attacher and the host, and a host must be named.
    EXPECT_FALSE(reasons("DB$ Attach | ValidTgts$ Equipment | Object$ Targeted | Defined$ Targeted").isEmpty());
    EXPECT_FALSE(reasons("DB$ Attach | ValidTgts$ Equipment | Object$ Targeted").isEmpty());
}
