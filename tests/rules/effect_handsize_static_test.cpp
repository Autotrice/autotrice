/** @file effect_handsize_static_test.cpp
 *  @brief `DB$ Effect` carrying a maximum-hand-size static: unlimited, fixed and raise are supported, any part that
 *         isn't handled keeps the link manual. Made-up lines.
 *  @ingroup Tests
 */

#include <gtest/gtest.h>
#include <libcockatrice/rules/effects/effect_static.h>

using namespace rules;

namespace
{
const QMap<QString, QString> kSvars{
    {"Unlimited", "Mode$ Continuous | Affected$ You | SetMaxHandSize$ Unlimited"},
    {"Fixed", "Mode$ Continuous | Affected$ Opponent | SetMaxHandSize$ 3"},
    {"Raise", "Mode$ Continuous | Affected$ You | RaiseMaxHandSize$ 2"},
    {"BadAmount", "Mode$ Continuous | Affected$ You | SetMaxHandSize$ X"},
    {"BadPlayer", "Mode$ Continuous | Affected$ Creature | SetMaxHandSize$ Unlimited"},
    {"Extra", "Mode$ Continuous | Affected$ You | SetMaxHandSize$ Unlimited | MayLookAt$ Top"},
    {"WithPump", "Mode$ Continuous | Affected$ You | SetMaxHandSize$ Unlimited | AddPower$ 1"},
};

EffectStaticSpec parse(const QString &statics, const QString &duration = QStringLiteral("Permanent"))
{
    return EffectStaticSpec::parse(
        ScriptAbility::parse(QStringLiteral("DB$ Effect | StaticAbilities$ %1 | Duration$ %2").arg(statics, duration)),
        kSvars);
}
} // namespace

TEST(EffectHandSizeStaticTest, UnlimitedFixedAndRaiseAreSupported)
{
    for (const QString &name : {"Unlimited", "Fixed", "Raise"}) {
        EXPECT_EQ(parse(name).reasons, QStringList{}) << name.toStdString();
        EXPECT_TRUE(parse(name).permanent);
    }
    EXPECT_TRUE(parse("Unlimited", "EOT").supported());
    EXPECT_TRUE(parse("Unlimited", "UntilYourNextTurn").supported());
    EXPECT_TRUE(parse("Fixed,Raise").supported());
}

TEST(EffectHandSizeStaticTest, PartsThatAreNotHandledStayManual)
{
    for (const QString &name : {"BadAmount", "BadPlayer", "Extra", "WithPump"}) {
        EXPECT_FALSE(parse(name).supported()) << name.toStdString();
    }
    EXPECT_FALSE(parse("Unlimited,Extra").supported());
    EXPECT_FALSE(parse("Unlimited", "UntilEndOfNextTurn").supported());
}
