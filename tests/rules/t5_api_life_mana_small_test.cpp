// LIFE-MANA-SMALL: the long-tail Forge APIs BidLife, ChangeX, ChooseEvenOdd, DrainMana, ExchangeLifeVariant and
// ExchangePower. ChangeX, DrainMana, ExchangeLifeVariant, ExchangePower and ChooseEvenOdd have handlers now;
// BidLife stays manual (#2286) even in the shapes its parameter reader accepts. Balance has its own family now
// (effects/balance.cpp). Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
AbilitySupport abilitySupport(const char *ability, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") + QString::fromLatin1(ability) +
                         QLatin1Char('\n') + QString::fromLatin1(extra);
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.abilities.isEmpty() ? AbilitySupport() : s.abilities[0];
}
} // namespace

TEST(LifeManaSmall, ApisWithoutAHandlerStayManual)
{
    const struct
    {
        const char *api;
        const char *ability;
        const char *extra;
    } cases[] = {
        {"BidLife", "BidLife | StartBidding$ 0 | BidSubAbility$ DBLose", "SVar:DBLose:DB$ LoseLife | LifeAmount$ 1\n"},
    };
    for (const auto &c : cases) {
        const AbilitySupport support = abilitySupport(c.ability, c.extra);
        EXPECT_FALSE(support.supported) << c.ability;
        EXPECT_TRUE(support.reasons.contains(QStringLiteral("api:") + QLatin1String(c.api)))
            << c.ability << ": " << support.reasons.join(QLatin1String(", ")).toStdString();
    }
}

TEST(LifeManaSmall, ChooseEvenOddIsSupportedForTheCasterOnly)
{
    // CHOOSE-EVEN-ODD: the caster picks odd or even for the later links of the resolve. Another player choosing
    // stays manual.
    EXPECT_TRUE(abilitySupport("ChooseEvenOdd").supported);
    const AbilitySupport withSub = abilitySupport("ChooseEvenOdd | SubAbility$ DBNext", "SVar:DBNext:DB$ Cleanup\n");
    EXPECT_TRUE(withSub.supported) << withSub.reasons.join(QLatin1String(", ")).toStdString();
    const AbilitySupport definedYou =
        abilitySupport("ChooseEvenOdd | Defined$ You | SubAbility$ DBNext", "SVar:DBNext:DB$ Cleanup\n");
    EXPECT_TRUE(definedYou.supported) << definedYou.reasons.join(QLatin1String(", ")).toStdString();
    const AbilitySupport other =
        abilitySupport("ChooseEvenOdd | Defined$ Player | SubAbility$ DBNext", "SVar:DBNext:DB$ Cleanup\n");
    EXPECT_FALSE(other.supported);
    EXPECT_TRUE(other.reasons.contains(QStringLiteral("param:ChooseEvenOdd.Defined")))
        << other.reasons.join(QLatin1String(", ")).toStdString();
}

TEST(LifeManaSmall, ExchangeShapesWithAHandlerAreSupported)
{
    EXPECT_TRUE(abilitySupport("ExchangeLifeVariant | Defined$ You | Mode$ Power").supported);
    EXPECT_TRUE(abilitySupport("ExchangeLifeVariant | Defined$ You | Mode$ Toughness").supported);
    EXPECT_TRUE(abilitySupport("ExchangeLifeVariant | ValidTgts$ Opponent | Mode$ Toughness").supported);
    EXPECT_TRUE(
        abilitySupport("ExchangePower | ValidTgts$ Creature | Defined$ Self | Duration$ UntilEndOfCombat").supported);
    // Shapes the server can't run stay refused with their own reason.
    const AbilitySupport defined = abilitySupport("ExchangeLifeVariant | Defined$ Opponent | Mode$ Power");
    EXPECT_FALSE(defined.supported);
    EXPECT_TRUE(defined.reasons.contains(QStringLiteral("param:ExchangeLifeVariant.Defined")));
    const AbilitySupport mode = abilitySupport("ExchangeLifeVariant | Defined$ You | Mode$ Life");
    EXPECT_FALSE(mode.supported);
    EXPECT_TRUE(mode.reasons.contains(QStringLiteral("param:ExchangeLifeVariant.Mode")));
    const AbilitySupport pair =
        abilitySupport("ExchangePower | ValidTgts$ Creature | TargetMin$ 2 | TargetMax$ 2 | Defined$ Self | "
                       "Duration$ UntilEndOfCombat");
    EXPECT_FALSE(pair.supported) << pair.reasons.join(", ").toStdString();
    EXPECT_TRUE(pair.reasons.contains(QStringLiteral("param:ExchangePower.TargetMin")));
    const AbilitySupport perpetual = abilitySupport("ExchangePower | ValidTgts$ Creature | Defined$ Self | "
                                                    "Duration$ Perpetual");
    EXPECT_FALSE(perpetual.supported);
    EXPECT_TRUE(perpetual.reasons.contains(QStringLiteral("param:ExchangePower.Duration")));
}

TEST(LifeManaSmall, ChangeXReadsOnlyTheSpellATriggerIsAbout)
{
    // ChangeX is the X of the spell ability a trigger is about, so its natural home is a trigger's Execute$ line.
    auto triggerSupport = [](const char *changeXLine) {
        const QString trigger = QStringLiteral("Name:Test\nManaCost:1\nTypes:Creature\n"
                                               "T:Mode$ SpellCast | ValidCard$ Card | Execute$ TrigChangeX\n"
                                               "SVar:TrigChangeX:DB$ ") +
                                QString::fromLatin1(changeXLine) + QLatin1Char('\n');
        const FaceSupport s = checkSupport(CardScript::parse(trigger).faces[0]);
        return s.abilities.isEmpty() ? AbilitySupport() : s.abilities[0];
    };
    const AbilitySupport ok = triggerSupport("ChangeX | Defined$ TriggeredSpellAbility | Value$ 5");
    EXPECT_TRUE(ok.supported) << ok.reasons.join(", ").toStdString();
    // Twice the paid X (Unbound Flourishing) is the one expression read.
    const AbilitySupport twice =
        triggerSupport("ChangeX | Defined$ TriggeredSpellAbility | Value$ TriggeredSpellAbility>Count$xPaid/Twice");
    EXPECT_TRUE(twice.supported) << twice.reasons.join(", ").toStdString();
    // Another subject, a missing one, or another expression stays manual.
    const AbilitySupport other = triggerSupport("ChangeX | Defined$ You | Value$ 5");
    EXPECT_FALSE(other.supported);
    EXPECT_TRUE(other.reasons.contains(QStringLiteral("defined:ChangeX.You")));
    const AbilitySupport missing = triggerSupport("ChangeX | Value$ 5");
    EXPECT_FALSE(missing.supported);
    EXPECT_TRUE(missing.reasons.contains(QStringLiteral("defined:ChangeX.")));
    const AbilitySupport expr = triggerSupport("ChangeX | Defined$ TriggeredSpellAbility | Value$ Count$xPaid");
    EXPECT_FALSE(expr.supported);
    EXPECT_TRUE(expr.reasons.contains(QStringLiteral("expr:ChangeX.Value")));
}

TEST(LifeManaSmall, DrainManaReadsThePoolEmptyingForms)
{
    EXPECT_TRUE(abilitySupport("DrainMana | Defined$ You").supported);
    EXPECT_TRUE(abilitySupport("DrainMana | Defined$ Player").supported);
    EXPECT_TRUE(abilitySupport("DrainMana | Defined$ Opponent").supported);
    EXPECT_TRUE(abilitySupport("DrainMana | Defined$ Targeted | ValidTgts$ Player").supported);
    EXPECT_TRUE(abilitySupport("DrainMana | Defined$ TargetedController | ValidTgts$ Creature").supported);
    // A form the handler can't name a player with, or the forms that give the mana to the caster or read it later.
    const AbilitySupport other = abilitySupport("DrainMana | Defined$ ChosenPlayer");
    EXPECT_FALSE(other.supported);
    EXPECT_TRUE(other.reasons.contains(QStringLiteral("defined:DrainMana.ChosenPlayer")));
    // `DrainMana$ True` gives the lost mana to the caster (t8-775); any other value stays manual.
    EXPECT_TRUE(abilitySupport("DrainMana | Defined$ You | DrainMana$ True").supported);
    const AbilitySupport gain = abilitySupport("DrainMana | Defined$ You | DrainMana$ Maybe");
    EXPECT_FALSE(gain.supported);
    EXPECT_TRUE(gain.reasons.contains(QStringLiteral("param:DrainMana.DrainMana")));
    const AbilitySupport remember = abilitySupport("DrainMana | Defined$ You | RememberDrainedMana$ True");
    EXPECT_FALSE(remember.supported);
    EXPECT_TRUE(remember.reasons.contains(QStringLiteral("param:DrainMana.RememberDrainedMana")));
}

TEST(LifeManaSmall, ChainedApisWithoutAHandlerStayManual)
{
    // The API can sit behind an otherwise supported parent: the whole card is manual too, so the removal from the
    // whitelist must hold for every link of a chain (#2286).
    for (const char *api : {"BidLife"}) {
        const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\n"
                                            "A:SP$ Draw | NumCards$ 1 | SubAbility$ DBTest\n"
                                            "SVar:DBTest:DB$ %1\n")
                                 .arg(QString::fromLatin1(api));
        const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
        ASSERT_FALSE(s.abilities.isEmpty()) << api;
        EXPECT_FALSE(s.abilities[0].supported) << api;
        EXPECT_TRUE(s.abilities[0].reasons.contains(QStringLiteral("api:") + QLatin1String(api)))
            << api << ": " << s.abilities[0].reasons.join(QLatin1String(", ")).toStdString();
    }
}
