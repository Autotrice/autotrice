/** @file t8_719_death_clauses_test.cpp
 *  @brief Death clauses on DealDamage and DestroyAll: `NoRegenValid$` (creatures a sweep destroys without a shield)
 *         and `ReplaceDyingCondition$ Kicked` (the exile rider holds only when the spell was kicked). Scripts are
 *         made up.
 *  @ingroup Tests
 */

#include <gtest/gtest.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

namespace
{
bool supported(const char *body)
{
    const QString text =
        QStringLiteral("Name:Test\nManaCost:2 R\nTypes:Sorcery\n") + QString::fromLatin1(body) + QLatin1Char('\n');
    const rules::FaceSupport s = rules::checkSupport(rules::CardScript::parse(text).faces[0]);
    return s.abilities.size() == 1 && s.abilities[0].supported;
}
} // namespace

TEST(DeathClauses, NoRegenValidIsReadOnADestroyAll)
{
    EXPECT_TRUE(supported("A:SP$ DestroyAll | ValidCards$ Land | NoRegenValid$ Creature"));
}

TEST(DeathClauses, NoRegenValidStaysManualOnDestroy)
{
    EXPECT_FALSE(supported("A:SP$ Destroy | ValidTgts$ Creature | NoRegenValid$ Creature"));
}

TEST(DeathClauses, ReplaceDyingConditionKickedIsReadWithAnExileRider)
{
    EXPECT_TRUE(supported("A:SP$ DealDamage | ValidTgts$ Any | NumDmg$ 2 | ReplaceDyingDefined$ "
                          "ThisTargetedCard.Creature | ReplaceDyingCondition$ Kicked"));
}

TEST(DeathClauses, ReplaceDyingConditionOtherGatesStayManual)
{
    EXPECT_FALSE(supported("A:SP$ DealDamage | ValidTgts$ Any | NumDmg$ 2 | ReplaceDyingDefined$ "
                           "ThisTargetedCard.Creature | ReplaceDyingCondition$ Foo"));
    EXPECT_FALSE(supported("A:SP$ DealDamage | ValidTgts$ Any | NumDmg$ 2 | ReplaceDyingCondition$ Kicked"));
}
