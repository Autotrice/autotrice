/** @file train_t8_669_combat_and_other_static_restrictions_test.cpp
 *  @brief t8-669: the support check reads `Mode$ TapPowerValue` for the creatures its controller controls and for a
 *         computed Value. Scripts are made-up cards in Forge syntax; the payment itself is in station_test.cpp.
 *  @ingroup Tests
 */

#include <gtest/gtest.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

namespace
{
bool staticSupported(const char *line, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Creature Pilot\nPT:2/2\n") +
                         QString::fromLatin1(line) + QLatin1Char('\n') + QString::fromLatin1(extra);
    const rules::FaceSupport s = rules::checkSupport(rules::CardScript::parse(text).faces[0]);
    return !s.vetoed;
}
} // namespace

TEST(CombatStaticRestrictions, TapPowerValueForTheCreaturesYouControlIsSupported)
{
    EXPECT_TRUE(staticSupported("S:Mode$ TapPowerValue | ValidSA$ Activated.Crew+Vehicle,Activated.Station | "
                                "ValidCard$ Creature.YouCtrl | Value$ 2"));
    EXPECT_TRUE(staticSupported("S:Mode$ TapPowerValue | ValidCard$ Creature.powerLTtoughness+YouCtrl | "
                                "ValidSA$ Activated.Station | Value$ Toughness"));
}

TEST(CombatStaticRestrictions, TapPowerValueWithAComputedPowerMultipleIsSupported)
{
    EXPECT_TRUE(staticSupported("S:Mode$ TapPowerValue | ValidSA$ Activated.Station+Spacecraft,Activated.Crew+Vehicle "
                                "| ValidCard$ Card.Self | Value$ X",
                                "SVar:X:Count$CardPower/Twice\n"));
}

TEST(CombatStaticRestrictions, TapPowerValueStillRefusesWhatItDoesNotRead)
{
    EXPECT_FALSE(staticSupported("S:Mode$ TapPowerValue | ValidSA$ Activated.Station | ValidCard$ Creature.OppCtrl | "
                                 "Value$ 2"));
    EXPECT_FALSE(staticSupported("S:Mode$ TapPowerValue | ValidSA$ Activated.Station | ValidCard$ Card.Self | "
                                 "Value$ X",
                                 "SVar:X:Count$Valid Creature.YouCtrl\n"));
}
