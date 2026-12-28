// t8-357 (part 2 of 4): Continuous static keys. `AddHiddenKeyword$ CARDNAME can't attack alone.` on a static with
// extra selectors (Pipsqueak, Sightless Brawler). Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/combat_restriction.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList reasonsOf(const QString &body)
{
    const CardScript script =
        CardScript::parse(QStringLiteral("Name:Test\nManaCost:2\nTypes:Creature Warrior\nPT:1/1\n") + body);
    return checkSupport(script.faces.value(0)).vetoReasons;
}
} // namespace

TEST(T8_357_ContinuousStaticKeys, CantAttackAloneUnlessCounter)
{
    EXPECT_EQ(reasonsOf(QStringLiteral("S:Mode$ Continuous | AffectedDefined$ Self | Affected$ Card.counters_EQ0_P1P1 "
                                       "| AddHiddenKeyword$ CARDNAME can't attack alone.\n")),
              QStringList());
}

TEST(T8_357_ContinuousStaticKeys, CantAttackAloneOnEnchanted)
{
    EXPECT_EQ(reasonsOf(QStringLiteral("S:Mode$ Continuous | AffectedDefined$ Enchanted | AddPower$ 3 | AddToughness$ "
                                       "2 | AddHiddenKeyword$ CARDNAME can't attack alone.\n")),
              QStringList());
}

TEST(T8_357_ContinuousStaticKeys, AddNamesStaysManual)
{
    // Spy Kit: a name alias is not modelled, so the static must still be refused rather than run wrongly.
    EXPECT_FALSE(reasonsOf(QStringLiteral("S:Mode$ Continuous | AffectedDefined$ Equipped | Affected$ Creature | "
                                          "AddNames$ AllNonLegendaryCreatureNames | AddPower$ 1 | AddToughness$ 1\n"))
                     .isEmpty());
}
