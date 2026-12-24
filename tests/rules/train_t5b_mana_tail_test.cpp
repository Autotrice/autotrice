// t5b-mana-tail: mana ability cost and product leftovers. A +0/-0 loyalty cost is still a loyalty cost, storage
// mana can add any colour or an amount named by another SVar, `Combo ColorID`/`Combo Chosen` name a colour, reflected
// mana can read the activator's graveyard, and a TapsForMana bonus can add several mana in any combination.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/mana_ability.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
CardFace faceOf(const char *ability, const char *extra = "")
{
    return CardScript::parse(QStringLiteral("Name:Test\nTypes:Artifact\nA:") + QString::fromLatin1(ability) +
                             QLatin1Char('\n') + QString::fromLatin1(extra))
        .faces[0];
}

QStringList reasonsOf(const char *ability, const char *extra = "")
{
    return manaAbilityReasons(faceOf(ability, extra), 0);
}

ManaAbility manaOf(const char *ability, const char *extra = "")
{
    return manaAbilities(faceOf(ability, extra)).value(0);
}
} // namespace

TEST(T5bManaTail, ZeroLoyaltyIsARealCost)
{
    // Ugin, Eye of the Storms: `+0: Add {C}{C}{C}`. A zero change is still a loyalty cost the server pays.
    EXPECT_TRUE(
        reasonsOf("AB$ Mana | Cost$ AddCounter<0/LOYALTY> | Planeswalker$ True | Produced$ C | Amount$ 3").isEmpty());
    EXPECT_TRUE(
        reasonsOf("AB$ Mana | Cost$ SubCounter<0/LOYALTY> | Planeswalker$ True | Produced$ B | Amount$ 3").isEmpty());
}

TEST(T5bManaTail, AZeroLoyaltyLineWithAnUnreadUnlessCostStaysManual)
{
    // Thomil, the Destroyer: a loyalty line is not a mana ability (CR 605.1a); it goes on the stack, where the
    // sacrifice-or-nothing UnlessCost$ rider is executed. A plain tap mana line with UnlessCost$ stays manual.
    const CardFace thomil = faceOf("AB$ Mana | Cost$ SubCounter<0/LOYALTY> | Planeswalker$ True | Produced$ B | "
                                   "UnlessCost$ Sac<1/Creature> | UnlessSwitched$ True | UnlessPayer$ You");
    EXPECT_TRUE(manaAbilities(thomil).isEmpty());
    EXPECT_TRUE(manaAbilityReasons(thomil, 0).isEmpty());
    const QStringList tapReasons =
        reasonsOf("AB$ Mana | Cost$ T | Produced$ B | UnlessCost$ Sac<1/Creature> | UnlessSwitched$ True | "
                  "UnlessPayer$ You");
    EXPECT_TRUE(tapReasons.contains(QStringLiteral("param:Mana.UnlessCost"))) << tapReasons.join(',').toStdString();
}

TEST(T5bManaTail, StorageManaAddsAnyColor)
{
    // Haruspex / Petalmane Baku: `Remove X counters: Add X mana of any one color`.
    const ManaAbility any =
        manaOf("AB$ Mana | Cost$ T SubCounter<X/CHARGE> | Produced$ Any | Amount$ X", "SVar:X:Count$xPaid\n");
    EXPECT_TRUE(any.unsupported.isEmpty()) << any.unsupported.join(',').toStdString();
    EXPECT_TRUE(any.choose);
    EXPECT_EQ(any.options, QStringLiteral("WUBRG"));
    EXPECT_EQ(any.xCounter, QStringLiteral("CHARGE"));
}

TEST(T5bManaTail, StorageManaReadsAnAmountNamedByAnotherSVar)
{
    // Kyren Toy: `Amount$ Y` with `Y:SVar$X/Plus.1` and `X:Count$xPaid`; only the paid X is the storage amount.
    const ManaAbility colourless = manaOf("AB$ Mana | Cost$ T SubCounter<X/CHARGE> | Produced$ C | Amount$ Y",
                                          "SVar:X:Count$xPaid\nSVar:Y:Count$xPaid\n");
    EXPECT_TRUE(colourless.unsupported.isEmpty()) << colourless.unsupported.join(',').toStdString();
    EXPECT_EQ(colourless.fixed, QStringLiteral("C"));
    EXPECT_FALSE(manaOf("AB$ Mana | Cost$ T SubCounter<X/CHARGE> | Produced$ C | Amount$ Y",
                        "SVar:X:Count$xPaid\nSVar:Y:Count$Valid Creature.YouCtrl\n")
                     .unsupported.isEmpty())
        << "an amount that is not the paid X is not the number of counters removed";
}

TEST(T5bManaTail, ComboColourIdentityAndChosenColor)
{
    // Cryptic Spires (`Combo ColorID`) is the commander identity, Desert Cenote (`Combo Chosen`) a chosen colour.
    const ManaAbility identity = manaOf("AB$ Mana | Cost$ T | Produced$ Combo ColorID");
    EXPECT_TRUE(identity.unsupported.isEmpty()) << identity.unsupported.join(',').toStdString();
    EXPECT_TRUE(identity.commanderIdentity);
    const ManaAbility chosen = manaOf("AB$ Mana | Cost$ T | Produced$ Combo Chosen");
    EXPECT_TRUE(chosen.unsupported.isEmpty()) << chosen.unsupported.join(',').toStdString();
    EXPECT_TRUE(chosen.chosenColor);
    EXPECT_TRUE(chosen.choose);
}

TEST(T5bManaTail, ReflectedManaFromYourGraveyard)
{
    // Corrupted Grafstone / The Grey Havens: a colour among the matching cards in your graveyard.
    const ManaAbility grave = manaOf("AB$ ManaReflected | Cost$ T | ColorOrType$ Color | Valid$ "
                                     "Defined.ValidGraveyard Card.YouOwn | ReflectProperty$ Is");
    EXPECT_TRUE(grave.unsupported.isEmpty()) << grave.unsupported.join(',').toStdString();
    EXPECT_TRUE(grave.reflected);
    EXPECT_TRUE(grave.reflectIs);
    EXPECT_TRUE(grave.reflectGraveyard);
    // A defined form with no stored card set stays manual.
    EXPECT_FALSE(manaOf("AB$ ManaReflected | Cost$ T | ColorOrType$ Color | Valid$ Defined.Sacrificed | "
                        "ReflectProperty$ Produce")
                     .unsupported.isEmpty());
}

TEST(T5bManaTail, TapsForManaBonusAddsACombinationOfAnyColors)
{
    // Dawn's Reflection / Market Festival: `DB$ Mana | Produced$ Combo Any | Amount$ 2`.
    const CardFace face =
        CardScript::parse(QStringLiteral("Name:Test Aura\nTypes:Enchantment Aura\n"
                                         "T:Mode$ TapsForMana | ValidCard$ Card.EnchantedBy | Execute$ TrigMana | "
                                         "Static$ True\n"
                                         "SVar:TrigMana:DB$ Mana | Produced$ Combo Any | Amount$ 2 | Defined$ "
                                         "TriggeredCardController\n"))
            .faces[0];
    const QList<ManaBonus> bonuses = manaBonuses(face);
    ASSERT_EQ(bonuses.size(), 1);
    EXPECT_TRUE(bonuses[0].unsupported.isEmpty()) << bonuses[0].unsupported.join(',').toStdString();
    EXPECT_TRUE(bonuses[0].anyColor);
    EXPECT_EQ(bonuses[0].anyColorAmount, 2);
    const FaceSupport support = checkSupport(face);
    ASSERT_GE(support.abilities.size(), 1);
    EXPECT_TRUE(support.abilities[0].supported) << support.abilities[0].reasons.join(',').toStdString();
}

TEST(T5bManaTail, TapsForManaBonusForTheTappedCardsController)
{
    // Extraplanar Lens: `DB$ ManaReflected | Defined$ TriggeredCardController`. A mana ability is activated by the
    // permanent's controller, so that player is the activator the mana goes to.
    const CardFace face =
        CardScript::parse(QStringLiteral("Name:Test Lens\nTypes:Artifact\n"
                                         "T:Mode$ TapsForMana | ValidCard$ Land | Execute$ TrigMana | "
                                         "Static$ True\n"
                                         "SVar:TrigMana:DB$ ManaReflected | ColorOrType$ Type | ReflectProperty$ "
                                         "Produced | Defined$ TriggeredCardController\n"))
            .faces[0];
    const QList<ManaBonus> bonuses = manaBonuses(face);
    ASSERT_EQ(bonuses.size(), 1);
    EXPECT_TRUE(bonuses[0].unsupported.isEmpty()) << bonuses[0].unsupported.join(',').toStdString();
    EXPECT_TRUE(bonuses[0].reflectProduced);
    const FaceSupport support = checkSupport(face);
    ASSERT_GE(support.abilities.size(), 1);
    EXPECT_TRUE(support.abilities[0].supported) << support.abilities[0].reasons.join(',').toStdString();
}
