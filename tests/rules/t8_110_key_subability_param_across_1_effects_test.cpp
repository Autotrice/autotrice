// T8-110: a Mana line that is a loyalty ability (CR 605.1a) or whose rider chain targets is not a mana ability; it
// resolves on the stack. Scripts are made-up cards modelled on the blocked faces.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/mana_ability.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
FaceSupport check(const char *body)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Planeswalker\nLoyalty:3\n") +
                         QString::fromLatin1(body) + QLatin1Char('\n');
    return checkSupport(CardScript::parse(text).faces[0]);
}

bool supported(const char *body)
{
    const FaceSupport s = check(body);
    return !s.abilities.isEmpty() && s.abilities[0].supported;
}

bool isManaAbility(const char *body)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Planeswalker\nLoyalty:3\n") +
                         QString::fromLatin1(body) + QLatin1Char('\n');
    return !manaAbilities(CardScript::parse(text).faces[0]).isEmpty();
}
} // namespace

TEST(T8110ManaSubAbility, LoyaltyManaWithTargetedDamageRiderGoesToTheStack)
{
    const char *chandra = "A:AB$ Mana | Cost$ AddCounter<1/LOYALTY> | Planeswalker$ True | Produced$ R | Amount$ 2 | "
                          "SubAbility$ DBDealDamage\n"
                          "SVar:DBDealDamage:DB$ DealDamage | ValidTgts$ Player | NumDmg$ 2";
    EXPECT_TRUE(supported(chandra));
    EXPECT_FALSE(isManaAbility(chandra));
    const char *upTo =
        "A:AB$ Mana | Cost$ AddCounter<1/LOYALTY> | Planeswalker$ True | Produced$ R | SubAbility$ DBDealDamage\n"
        "SVar:DBDealDamage:DB$ DealDamage | ValidTgts$ Player,Planeswalker | TargetMin$ 0 | TargetMax$ 1 | NumDmg$ 1";
    EXPECT_TRUE(supported(upTo));
    EXPECT_FALSE(isManaAbility(upTo));
}

TEST(T8110ManaSubAbility, TargetedRiderOnATapAbilityGoesToTheStack)
{
    const char *engine = "A:AB$ Mana | Cost$ T | Produced$ B | Amount$ 4 | SubAbility$ DBControl\n"
                         "SVar:DBControl:DB$ GainControl | Defined$ Self | ValidTgts$ Opponent";
    EXPECT_TRUE(supported(engine));
    EXPECT_FALSE(isManaAbility(engine));
}

TEST(T8110ManaSubAbility, UnrunnableRiderStillRefused)
{
    EXPECT_FALSE(
        supported("A:AB$ Mana | Cost$ AddCounter<1/LOYALTY> | Planeswalker$ True | Produced$ R | SubAbility$ DBX\n"
                  "SVar:DBX:DB$ Draft | ValidTgts$ Player"));
}

TEST(T8110ManaUnlessCost, LoyaltyManaWithUnlessSwitchedSacrificeIsSupported)
{
    const char *thomil =
        "A:AB$ Mana | Cost$ SubCounter<0/LOYALTY> | Planeswalker$ True | Produced$ B | Amount$ 3 | UnlessCost$ "
        "Sac<1/Creature> | UnlessSwitched$ True | UnlessPayer$ You";
    EXPECT_TRUE(supported(thomil));
    EXPECT_FALSE(isManaAbility(thomil));
}

TEST(T8110ManaSubAbility, PlainTapManaUnlessCostStaysManual)
{
    EXPECT_FALSE(supported("A:AB$ Mana | Cost$ T | Produced$ B | UnlessCost$ Sac<1/Creature>"));
}

TEST(T8110ManaSubAbility, LoyaltyManaWithAddsKeywordsRiotIsSupported)
{
    const char *domri = "A:AB$ Mana | Cost$ AddCounter<1/LOYALTY> | Planeswalker$ True | Produced$ Combo R G | "
                        "AddsKeywords$ Riot | AddsKeywordsValid$ Spell.Creature";
    EXPECT_TRUE(supported(domri));
    EXPECT_FALSE(isManaAbility(domri));
    EXPECT_FALSE(supported("A:AB$ Mana | Cost$ AddCounter<1/LOYALTY> | Planeswalker$ True | Produced$ R | "
                           "AddsKeywords$ Riot | AddsKeywordsUntil$ NextTurn"));
    EXPECT_FALSE(supported("A:AB$ Mana | Cost$ AddCounter<1/LOYALTY> | Planeswalker$ True | Produced$ R | "
                           "AddsKeywordsValid$ Spell.Creature"));
}
