/** @file t8_662_mana_production_variants_test.cpp
 *  @brief t8-662: a mana ability whose SubAbility$ re-rolls the permanent's chosen colour at random (Gem Bazaar) is
 *         read as a rider; riders that ask a question or choose by hand stay manual. Made-up cards in Forge syntax.
 *  @ingroup Tests
 */

#include <gtest/gtest.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/choose_spec.h>
#include <libcockatrice/rules/mana_ability.h>
#include <libcockatrice/rules/script_support.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

namespace
{
rules::ManaAbility parsedMana(const char *sub)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:no cost\nTypes:Land\n"
                                        "A:AB$ Mana | Cost$ T | Produced$ Chosen | SubAbility$ Reroll\n") +
                         QStringLiteral("SVar:Reroll:") + QString::fromLatin1(sub) + QLatin1Char('\n');
    return rules::manaAbilities(rules::CardScript::parse(text).faces[0]).value(0);
}
} // namespace

TEST(ManaProductionVariants, RandomColorChoiceRiderIsSupported)
{
    const rules::ManaAbility mana = parsedMana("DB$ ChooseColor | Random$ True");
    EXPECT_TRUE(mana.isSupported()) << mana.unsupported.join(QLatin1Char(',')).toStdString();
    EXPECT_TRUE(mana.chosenColor);
    EXPECT_EQ(mana.riderSvar, QStringLiteral("Reroll"));
}

TEST(ManaProductionVariants, ColorChoiceMadeByAPlayerStaysManual)
{
    EXPECT_FALSE(parsedMana("DB$ ChooseColor | Defined$ You").isSupported());
    EXPECT_FALSE(parsedMana("DB$ ChooseColor | Random$ True | Defined$ Opponent").isSupported());
}

TEST(ManaProductionVariants, RandomColorOnEnteringStaysManual)
{
    const rules::CardScript script = rules::CardScript::parse(
        QStringLiteral("Name:Test\nManaCost:no cost\nTypes:Land\nK:ETBReplacement:Other:ChooseColor\n"
                       "SVar:ChooseColor:DB$ ChooseColor | Defined$ You | Random$ True\n"));
    const rules::EtbChooseSpec spec =
        rules::EtbChooseSpec::parseLine(QStringLiteral("ETBReplacement:Other:ChooseColor"), script.faces[0]);
    EXPECT_TRUE(spec.present);
    EXPECT_FALSE(spec.unsupported.isEmpty());
}
