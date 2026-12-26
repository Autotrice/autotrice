// t8-849 play-and-look statics: a MayPlay permission may name the Mutate cast mode (`ValidSA$ Spell.Mutate`), which
// the server prices as the card's `K:Mutate` alternative cost. Scripts are the card's own lines.

#include <gtest/gtest.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/alt_cast_spec.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/play_permission_static.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/spell_ability_selector.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

using namespace rules;

namespace
{
const char *kMutatePermission = "Mode$ Continuous | Affected$ Card.Self | MayPlay$ True | ValidSA$ Spell.Mutate | "
                                "AffectedZone$ Graveyard | EffectZone$ Graveyard";
}

TEST(T8_849PlayAndLookStatics, MutateIsARunCastMode)
{
    EXPECT_TRUE(castModeIsRun(QStringLiteral("Mutate")));
}

TEST(T8_849PlayAndLookStatics, MayPlayValidSAMutateIsReadAndKeepsTheMode)
{
    const PlayPermissionStatic permission = PlayPermissionStatic::parse(ScriptAbility::parse(kMutatePermission));
    EXPECT_TRUE(permission.isSupported()) << permission.reasons.join(' ').toStdString();
    EXPECT_EQ(permission.castMode, QStringLiteral("Mutate"));
    EXPECT_TRUE(permission.coversZone(QStringLiteral("Graveyard")));
}

TEST(T8_849PlayAndLookStatics, MutateCostIsTheMutateCastModeAndOnlyThat)
{
    const CardScript script = CardScript::parse(QStringLiteral(
        "Name:Test Brokkos\nManaCost:2 B G U\nTypes:Legendary Creature Beast\nPT:6/6\nK:Mutate:2 UB G G\nK:Trample\n"));
    const QList<AlternativeCostStatic> alts = AlternativeCostStatic::forSpell(script.faces[0]);
    ASSERT_EQ(alts.size(), 1);
    EXPECT_TRUE(alts[0].mutate);
    EXPECT_TRUE(alts[0].isCastMode(QStringLiteral("Mutate")));
    EXPECT_FALSE(alts[0].isCastMode(QStringLiteral("Blitz")));
}

TEST(T8_849PlayAndLookStatics, WholeCardIsSupported)
{
    const CardScript script = CardScript::parse(QStringLiteral(
        "Name:Test Brokkos\nManaCost:2 B G U\nTypes:Legendary Creature Beast\nPT:6/6\nK:Mutate:2 UB G G\nK:Trample\n"
        "S:Mode$ Continuous | Affected$ Card.Self | MayPlay$ True | ValidSA$ Spell.Mutate | AffectedZone$ Graveyard | "
        "EffectZone$ Graveyard\n"));
    const FaceSupport support = checkSupport(script.faces[0]);
    for (const AbilitySupport &ability : support.abilities) {
        for (const QString &reason : ability.reasons) {
            EXPECT_FALSE(reason.contains(QStringLiteral("valid-sa"))) << reason.toStdString();
        }
    }
}
