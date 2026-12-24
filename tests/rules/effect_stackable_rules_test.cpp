/** @file effect_static_stackable_test.cpp
 *  @brief `Stackable$` and `EffectOwner$ You` on `API$ Effect`. Made-up lines.
 *  @ingroup Tests
 */

#include <gtest/gtest.h>
#include <libcockatrice/rules/effects/effect_static.h>

using namespace rules;

namespace
{
const QMap<QString, QString> kSvars{
    {"Force", "Mode$ MustAttack | ValidCreature$ Card.IsRemembered"},
    {"Flash", "Mode$ CastWithFlash | ValidCard$ Creature | ValidSA$ Spell | Caster$ You"},
};

EffectStaticSpec parse(const QString &link)
{
    return EffectStaticSpec::parse(ScriptAbility::parse(link), kSvars);
}
} // namespace

TEST(EffectStaticStackableTest, DefaultAndTrueStack)
{
    EXPECT_TRUE(parse("SP$ Effect | StaticAbilities$ Flash").stackable);
    const EffectStaticSpec spec = parse("SP$ Effect | StaticAbilities$ Flash | Stackable$ True");
    EXPECT_TRUE(spec.stackable);
    EXPECT_TRUE(spec.supported());
}

TEST(EffectStaticStackableTest, FalseIsSupportedAndDoesNotStack)
{
    const EffectStaticSpec spec = parse("SP$ Effect | StaticAbilities$ Flash | Stackable$ False | Duration$ Permanent");
    EXPECT_EQ(spec.reasons, QStringList{});
    EXPECT_FALSE(spec.stackable);
}

TEST(EffectStaticStackableTest, OtherValuesAreRefused)
{
    EXPECT_EQ(parse("SP$ Effect | StaticAbilities$ Flash | Stackable$ Maybe").reasons,
              QStringList{"param:Effect.Stackable.Maybe"});
}

// Read since #3000, because two effects count as the same only when they remember the same cards. This is only about
// the parameter: Hidden Retreat uses it, but its prevention doesn't reach a spell on the stack yet (#3058).
TEST(EffectStaticStackableTest, FalseWithARememberedSetIsSupported)
{
    const EffectStaticSpec spec =
        parse("DB$ Effect | StaticAbilities$ Force | RememberObjects$ Remembered | Stackable$ False");
    EXPECT_EQ(spec.reasons, QStringList{});
    EXPECT_FALSE(spec.stackable);
}

TEST(EffectStaticStackableTest, EffectOwnerYouIsTheDefaultOwner)
{
    const EffectStaticSpec spec = parse("SP$ Effect | StaticAbilities$ Flash | EffectOwner$ You");
    EXPECT_TRUE(spec.supported());
    EXPECT_FALSE(spec.ownedByTarget);
    EXPECT_FALSE(parse("SP$ Effect | StaticAbilities$ Flash | EffectOwner$ Remembered").supported());
    EXPECT_FALSE(parse("SP$ Effect | StaticAbilities$ Flash | EffectOwner$ You | ValidTgts$ Opponent").supported());
}
