// t8-652: extra costs on mana abilities. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/mana_ability.h>

using namespace rules;

namespace
{
QStringList reasonsOf(const char *line, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Artifact\nA:") + QString::fromLatin1(line) +
                         QLatin1Char('\n') + QString::fromLatin1(extra);
    return manaAbilityReasons(CardScript::parse(text).faces[0], 0);
}
} // namespace

TEST(T8ExtraCosts, SacrificeXOfAKindAddsXManaAndRunsASubAbility)
{
    EXPECT_EQ(reasonsOf("AB$ Mana | Cost$ T Sac<X/Goat> | Produced$ Any | Amount$ X | Defined$ You | "
                        "SubAbility$ DBGainLife",
                        "SVar:DBGainLife:DB$ GainLife | Defined$ You | LifeAmount$ X\nSVar:X:Count$xPaid"),
              QStringList());
}

TEST(T8ExtraCosts, ExileACreatureAddsItsManaValueMana)
{
    EXPECT_EQ(reasonsOf("AB$ Mana | Cost$ Exile<1/Creature> | Produced$ Any | Amount$ X | RestrictValid$ "
                        "Spell.Creature",
                        "SVar:X:Exiled$CardManaCost/Plus.1"),
              QStringList());
}

TEST(T8ExtraCosts, SacrificeXWithATargetedPlayerStaysManual)
{
    // The stack path does not pay Sac<X> yet (Radiant Lotus).
    EXPECT_EQ(reasonsOf("AB$ Mana | Cost$ T Sac<X/Artifact> | XMin$ 1 | Chooser$ You | ValidTgts$ Player | "
                        "Produced$ Any | Amount$ Y",
                        "SVar:X:Count$xPaid\nSVar:Y:SVar$X/Times.3"),
              QStringList{QStringLiteral("mana-cost:Sac<X/Artifact>")});
}

TEST(T8ExtraCosts, ForageStaysManual)
{
    EXPECT_EQ(reasonsOf("AB$ Mana | Cost$ T Forage | Produced$ Any | Amount$ 2"),
              QStringList{QStringLiteral("mana-cost:Forage")});
}
