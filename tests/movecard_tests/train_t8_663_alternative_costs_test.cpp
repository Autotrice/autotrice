/** @file train_t8_663_alternative_costs_test.cpp
 *  @brief t8-663: an alternative-cost static with `ManaRestriction$ <source>` (Security Rhox: "spend only mana produced
 *         by Treasures") is read and carried as a spend rule on its sources; an unreadable source stays manual.
 *         Scripts are made-up cards in Forge syntax; the payment itself is in alt_cost_test.cpp.
 *  @ingroup Tests
 */

#include <gtest/gtest.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/alt_cast_spec.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

namespace
{
rules::CardScript script(const char *line)
{
    return rules::CardScript::parse(QStringLiteral("Name:Test\nManaCost:2 R G\nTypes:Creature Rhino\nPT:4/4\n") +
                                    QString::fromLatin1(line) + QLatin1Char('\n'));
}

const char *kRhox = "S:Mode$ AlternativeCost | ValidSA$ Spell.Self | EffectZone$ All | Cost$ R G | "
                    "ManaRestriction$ Treasure";
} // namespace

TEST(AlternativeCostManaRestriction, TreasureOnlyAlternativeCostIsSupported)
{
    const rules::CardScript parsed = script(kRhox);
    EXPECT_FALSE(rules::checkSupport(parsed.faces[0]).vetoed);
    const QList<rules::AlternativeCostStatic> alts = rules::AlternativeCostStatic::forSpell(parsed.faces[0]);
    ASSERT_EQ(alts.size(), 1);
    EXPECT_TRUE(alts[0].isSupported()) << alts[0].reasons.join(QLatin1Char(',')).toStdString();
    EXPECT_TRUE(alts[0].manaRestriction.present);
}

TEST(AlternativeCostManaRestriction, AnAlternativeCostWithoutARestrictionCarriesNone)
{
    const rules::CardScript parsed =
        script("S:Mode$ AlternativeCost | ValidSA$ Spell.Self | EffectZone$ All | Cost$ R G");
    const QList<rules::AlternativeCostStatic> alts = rules::AlternativeCostStatic::forSpell(parsed.faces[0]);
    ASSERT_EQ(alts.size(), 1);
    EXPECT_TRUE(alts[0].isSupported());
    EXPECT_FALSE(alts[0].manaRestriction.present);
}

TEST(AlternativeCostManaRestriction, AnEmptyRestrictionStaysManual)
{
    const rules::CardScript parsed =
        script("S:Mode$ AlternativeCost | ValidSA$ Spell.Self | EffectZone$ All | Cost$ R G | ManaRestriction$ ");
    const QList<rules::AlternativeCostStatic> alts = rules::AlternativeCostStatic::forSpell(parsed.faces[0]);
    ASSERT_EQ(alts.size(), 1);
    EXPECT_FALSE(alts[0].isSupported());
}
