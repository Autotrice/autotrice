// t8-102: cost parts in a mana ability's cost. The mana path reads a part through its own shape table
// (mana_ability.cpp costShape), so a part the server pays is named here and a part it does not stays a
// `mana-cost:<part>` reason. `SubCounter<X1+>` is the storage-mana X with a minimum of one: the player removes X
// counters from the permanent and adds X mana. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/mana_ability.h>
#include <string>

using namespace rules;

namespace
{
CardFace faceOf(const char *line, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Artifact\nA:") + QString::fromLatin1(line) +
                         QLatin1Char('\n') + QString::fromLatin1(extra);
    return CardScript::parse(text).faces[0];
}

QStringList reasonsOf(const char *line, const char *extra = "")
{
    const CardFace face = faceOf(line, extra);
    return manaAbilityReasons(face, 0);
}

ManaAbility abilityOf(const char *line, const char *extra = "")
{
    const QList<ManaAbility> abilities = manaAbilities(faceOf(line, extra));
    return abilities.isEmpty() ? ManaAbility() : abilities.first();
}
} // namespace

TEST(T8CostPartsManaCost, StorageManaXFromTheSourceIsRun)
{
    // `SubCounter<X/TYPE>` with `Amount$ X` (`SVar:X:Count$xPaid`): the player picks X, removes X counters, adds X.
    const ManaAbility ability =
        abilityOf("AB$ Mana | Cost$ T SubCounter<X/DREAM> | Produced$ C | Amount$ X", "SVar:X:Count$xPaid");
    EXPECT_EQ(ability.xCounter, QStringLiteral("DREAM"));
    EXPECT_TRUE(ability.isSupported()) << ability.unsupported.join(',').toStdString();
    EXPECT_TRUE(
        reasonsOf("AB$ Mana | Cost$ T SubCounter<X/DREAM> | Produced$ C | Amount$ X", "SVar:X:Count$xPaid").isEmpty());
}

TEST(T8CostPartsManaCost, StorageManaX1PlusIsTheSameXWithAMinimumOfOne)
{
    // Rasputin, the Oneiromancer: `SubCounter<X1+/DREAM/NICKNAME>` - X counters, at least one, for X mana.
    const ManaAbility ability = abilityOf("AB$ Mana | Cost$ T SubCounter<X1+/DREAM/NICKNAME> | XMin$ 1 | Produced$ C | "
                                          "Amount$ X",
                                          "SVar:X:Count$xPaid");
    EXPECT_EQ(ability.xCounter, QStringLiteral("DREAM"));
    EXPECT_TRUE(ability.isSupported()) << ability.unsupported.join(',').toStdString();
    EXPECT_TRUE(reasonsOf("AB$ Mana | Cost$ T SubCounter<X1+/DREAM/NICKNAME> | XMin$ 1 | Produced$ C | Amount$ X",
                          "SVar:X:Count$xPaid")
                    .isEmpty());
}

TEST(T8CostPartsManaCost, StorageManaX1PlusStillRefusesWhatNothingPays)
{
    // The counter type must be a plain one, from the source, and the amount at pay time must be the announced X.
    const QStringList loyalty = reasonsOf(
        "AB$ Mana | Cost$ T SubCounter<X1+/LOYALTY/NICKNAME> | Produced$ C | Amount$ X", "SVar:X:Count$xPaid");
    EXPECT_EQ(loyalty, QStringList{QStringLiteral("mana-cost:SubCounter<X1+/LOYALTY/NICKNAME>")})
        << loyalty.join(',').toStdString();
    const QStringList other = reasonsOf("AB$ Mana | Cost$ T SubCounter<X1+/DREAM/a creature> | Produced$ C | Amount$ X",
                                        "SVar:X:Count$xPaid");
    EXPECT_EQ(other, QStringList{QStringLiteral("mana-cost:SubCounter<X1+/DREAM/a creature>")})
        << other.join(',').toStdString();
    const QStringList unreadX = reasonsOf("AB$ Mana | Cost$ T SubCounter<X1+/DREAM/NICKNAME> | Produced$ C | Amount$ X",
                                          "SVar:X:Count$CardPower");
    EXPECT_EQ(unreadX, QStringList{QStringLiteral("mana-x:X C")}) << unreadX.join(',').toStdString();
}

TEST(T8CostPartsManaCost, FixedCounterFromTheSourceNamedByNicknameIsRun)
{
    // Rasputin Dreamweaver / Ramos, Dragon Engine: `SubCounter<N/TYPE/NICKNAME>` - NICKNAME names the source, it is
    // not a card to pick.
    const ManaAbility ability = abilityOf("AB$ Mana | Cost$ SubCounter<1/DREAM/NICKNAME> | Produced$ C");
    EXPECT_EQ(ability.counterCostType, QStringLiteral("DREAM"));
    EXPECT_EQ(ability.counterCostAmount, 1);
    EXPECT_TRUE(ability.isSupported()) << ability.unsupported.join(',').toStdString();
    // A third argument naming another card is still a pick the mana path does not make.
    EXPECT_EQ(reasonsOf("AB$ Mana | Cost$ T SubCounter<1/DREAM/another permanent> | Produced$ C"),
              QStringList{QStringLiteral("mana-cost:SubCounter<1/DREAM/another permanent>")});
}

TEST(T8CostPartsManaCost, OtherPartsStillNameTheirReason)
{
    // The pack's other keys stay manual until a later slice of the mechanism pays them.
    EXPECT_EQ(reasonsOf("AB$ Mana | Cost$ T CollectEvidence<X> | Produced$ Any"),
              QStringList{QStringLiteral("mana-cost:CollectEvidence<X>")});
    EXPECT_EQ(reasonsOf("AB$ Mana | Cost$ T CollectEvidence<3> | Produced$ Any"),
              QStringList{QStringLiteral("mana-cost:CollectEvidence<3>")});
    EXPECT_EQ(reasonsOf("AB$ Mana | Cost$ T Forage | Produced$ Combo Any | Amount$ 2"),
              QStringList{QStringLiteral("mana-cost:Forage")});
}

TEST(T8CostPartsManaCost, UntapYTypeIsAPickOfTappedPermanents)
{
    // Benthic Explorers' cost (#2798): untap a tapped land an opponent controls.
    const ManaAbility ability = abilityOf("AB$ Mana | Cost$ T untapYType<1/Land.OppCtrl/land> | Produced$ G");
    EXPECT_TRUE(ability.isSupported()) << ability.unsupported.join(',').toStdString();
    EXPECT_TRUE(ability.tapUntaps);
    EXPECT_EQ(ability.tapAmount, 1);
    // A pick whose filter nobody can read is still refused.
    EXPECT_EQ(reasonsOf("AB$ Mana | Cost$ T untapYType<1/Land.noSuchFilter/land> | Produced$ G"),
              QStringList{QStringLiteral("mana-cost:untapYType<1/Land.noSuchFilter/land>")});
}

TEST(T8CostPartsManaCost, CollectEvidenceStaysManualBecauseOnePickCannotPayIt)
{
    // #2666: collect evidence N exiles any number of graveyard cards whose mana values total N, but the tap command
    // carries one picked card id, so the mana path refuses the cost part.
    EXPECT_TRUE(manaAbilities(faceOf("AB$ Mana | Cost$ T CollectEvidence<3> | Produced$ Any")).isEmpty());
    EXPECT_EQ(reasonsOf("AB$ Mana | Cost$ T CollectEvidence<3> | Produced$ Any"),
              QStringList{QStringLiteral("mana-cost:CollectEvidence<3>")});
}

TEST(T8CostPartsManaCost, MultiCardPicksStayManualWhileSingleCardPicksRun)
{
    for (const char *part : {"ExileFromGrave<2/Card>", "ExileFromHand<2/Card>", "Discard<2/Card>"}) {
        const std::string line = std::string("AB$ Mana | Cost$ T ") + part + " | Produced$ C";
        const QStringList expected{QStringLiteral("mana-cost:") + QString::fromLatin1(part)};
        EXPECT_EQ(reasonsOf(line.c_str()), expected) << part;
        EXPECT_TRUE(manaAbilities(faceOf(line.c_str())).isEmpty()) << part;
    }
    for (const char *line :
         {"AB$ Mana | Cost$ T ExileFromGrave<1/Card> | Produced$ C",
          "AB$ Mana | Cost$ T ExileFromHand<1/Card> | Produced$ C", "AB$ Mana | Cost$ Discard<1/Card> | Produced$ C"}) {
        EXPECT_TRUE(reasonsOf(line).isEmpty()) << line;
        EXPECT_FALSE(manaAbilities(faceOf(line)).isEmpty()) << line;
    }
}
