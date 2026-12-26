// Fight damage with lifelink, deathtouch, wither and infect: the support side accepts fights whose fighter has one
// of these keywords, printed or granted (the server applies them as it resolves). Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
/// Whether the one ability of a card with @p head (types, P/T, keywords) and @p ability is supported.
bool supported(const char *head, const char *ability, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\n") + QString::fromLatin1(head) + QStringLiteral("A:") +
                         QString::fromLatin1(ability) + QLatin1Char('\n') + QString::fromLatin1(extra);
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.abilities.size() == 1 && s.abilities[0].supported;
}
} // namespace

TEST(FightKeywordsSpecTest, PrintedKeywordOnTheFighterIsSupported)
{
    for (const char *keyword : {"Lifelink", "Deathtouch", "Wither", "Infect"}) {
        const QByteArray head = QByteArray("Types:Creature Beast\nPT:3/3\nK:") + keyword + "\n";
        EXPECT_TRUE(supported(head.constData(), "AB$ Fight | Cost$ 1 G | Defined$ Self | ValidTgts$ Creature.OppCtrl"))
            << keyword;
    }
}

TEST(FightKeywordsSpecTest, TwoTargetFightIsSupported)
{
    EXPECT_TRUE(supported("Types:Sorcery\n", "SP$ Fight | ValidTgts$ Creature | TargetMin$ 2 | TargetMax$ 2"));
}

TEST(FightKeywordsSpecTest, GrantedKeywordThenFightIsSupported)
{
    for (const char *keyword : {"Lifelink", "Deathtouch", "Wither", "Infect"}) {
        const QByteArray ability = QByteArray("SP$ Pump | ValidTgts$ Creature.YouCtrl | TgtPrompt$ Select target "
                                              "creature you control | KW$ ") +
                                   keyword + " | SubAbility$ DBFight";
        EXPECT_TRUE(supported("Types:Sorcery\n", ability.constData(),
                              "SVar:DBFight:DB$ Fight | Defined$ ParentTarget | ValidTgts$ Creature.OppCtrl\n"))
            << keyword;
    }
}

TEST(FightKeywordsSpecTest, ExcessDamageOnDealDamageIsSupported)
{
    EXPECT_TRUE(supported("Types:Sorcery\n", "SP$ DealDamage | ValidTgts$ Creature | NumDmg$ 5 | ExcessSVar$ Excess"));
    EXPECT_TRUE(supported("Types:Sorcery\n", "SP$ DealDamage | ValidTgts$ Creature | NumDmg$ 5 | ExcessSVar$ Excess "
                                             "| ExcessSVarCondition$ Card.targetedBy"));
    EXPECT_TRUE(supported("Types:Sorcery\n",
                          "SP$ DealDamage | ValidTgts$ Creature | NumDmg$ 5 | ExcessDamage$ TargetedController"));
    EXPECT_TRUE(supported("Types:Sorcery\n",
                          "SP$ DealDamage | ValidTgts$ Creature | NumDmg$ 5 | ExcessDamage$ ThisTargetedController "
                          "| ExcessDamageCondition$ Card.withTrample"));
    // the excess a link stores is read by the links after it
    EXPECT_TRUE(supported("Types:Sorcery\n",
                          "SP$ DealDamage | ValidTgts$ Creature | NumDmg$ 5 | ExcessSVar$ Excess | SubAbility$ DBDraw",
                          "SVar:DBDraw:DB$ Draw | Defined$ You | NumCards$ Excess\n"));
    EXPECT_TRUE(supported("Types:Sorcery\n",
                          "SP$ DealDamage | ValidTgts$ Creature | NumDmg$ 5 | ExcessSVar$ Excess | SubAbility$ DBToken",
                          "SVar:DBToken:DB$ Token | TokenScript$ c_a_treasure_sac | TokenAmount$ Excess\n"));
    EXPECT_TRUE(supported("Types:Sorcery\n",
                          "SP$ DealDamage | ValidTgts$ Creature | NumDmg$ 5 | ExcessSVar$ Excess | SubAbility$ DBGain",
                          "SVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ Excess\n"));
    EXPECT_TRUE(supported("Types:Sorcery\n",
                          "SP$ DealDamage | ValidTgts$ Creature | NumDmg$ 5 | ExcessSVar$ Excess | SubAbility$ DBMana",
                          "SVar:DBMana:DB$ Mana | Produced$ R | Amount$ Excess\n"));
    EXPECT_TRUE(supported("Types:Sorcery\n",
                          "SP$ DealDamage | ValidTgts$ Creature | NumDmg$ 5 | ExcessSVar$ X | SubAbility$ DBBranch",
                          "SVar:DBBranch:DB$ Branch | BranchConditionSVar$ X | TrueSubAbility$ DBTrue\n"
                          "SVar:DBTrue:DB$ GainLife | Defined$ You | LifeAmount$ 1\n"));
    EXPECT_TRUE(supported("Types:Sorcery\n",
                          "SP$ DealDamage | ValidTgts$ Creature | NumDmg$ 5 | ExcessSVar$ Excess | SubAbility$ DBTrig",
                          "SVar:DBTrig:DB$ ImmediateTrigger | ConditionCheckSVar$ Excess | Execute$ DBGain\n"
                          "SVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ 1\n"));
}

TEST(FightKeywordsSpecTest, ExcessDamageOnFightIsSupported)
{
    EXPECT_TRUE(supported("Types:Sorcery\n",
                          "SP$ Fight | ValidTgts$ Creature | TargetMin$ 2 | TargetMax$ 2 | ExcessSVar$ Excess"));
    EXPECT_TRUE(supported("Types:Sorcery\n",
                          "SP$ Fight | ValidTgts$ Creature | TargetMin$ 2 | TargetMax$ 2 | ExcessSVar$ Excess "
                          "| ExcessSVarCondition$ Creature.targetedBy+OppCtrl | SubAbility$ DBMana",
                          "SVar:DBMana:DB$ Mana | Produced$ R | Amount$ Excess\n"));
}

TEST(FightKeywordsSpecTest, UnreadableExcessFormsStayRefused)
{
    EXPECT_FALSE(
        supported("Types:Sorcery\n", "SP$ DealDamage | ValidTgts$ Creature | NumDmg$ 5 | ExcessDamage$ Bogus"));
    EXPECT_FALSE(supported("Types:Sorcery\n", "SP$ DealDamage | ValidTgts$ Creature | NumDmg$ 5 | ExcessSVar$ Excess "
                                              "| ExcessSVarCondition$ Card.bogusProp"));
    EXPECT_FALSE(supported("Types:Sorcery\n",
                           "SP$ DealDamage | ValidTgts$ Creature | NumDmg$ 5 | RememberRedirectedExcess$ False"));
}

TEST(FightKeywordsSpecTest, OutOfScopeFightParamsStayRefused)
{
    EXPECT_FALSE(supported("Types:Sorcery\n", "SP$ Fight | ValidTgts$ Creature | TargetMin$ 2 | TargetMax$ 2 | "
                                              "ReplaceDyingDefined$ Self"));
    // The fight's own targets are exiled instead of dying since #3273.
    EXPECT_TRUE(supported("Types:Sorcery\n", "SP$ Fight | ValidTgts$ Creature | TargetMin$ 2 | TargetMax$ 2 | "
                                             "ReplaceDyingDefined$ Targeted"));
    EXPECT_TRUE(supported("Types:Sorcery\n", "SP$ Fight | ValidTgts$ Creature | TargetMin$ 2 | TargetMax$ 2 | "
                                             "TargetsAtRandom$ True"));
}
