// t8-111: TapsForMana bonuses the mana path could not read: the trigger's intervening-if gate
// (`IsPresent$`, `PresentDefined$`, `CheckDefinedPlayer$`) and a counted fixed `Produced$` amount.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/mana_ability.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
CardFace faceWith(const QString &triggerExtra, const QString &effect)
{
    return CardScript::parse(
               QStringLiteral("Name:Test\nTypes:Artifact\n"
                              "T:Mode$ TapsForMana | ValidCard$ Land | Execute$ TrigMana | Static$ True") +
               triggerExtra + QStringLiteral("\nSVar:TrigMana:") + effect + QLatin1Char('\n'))
        .faces[0];
}

ManaBonus bonusOf(const CardFace &face)
{
    const QList<ManaBonus> bonuses = manaBonuses(face);
    EXPECT_EQ(bonuses.size(), 1);
    return bonuses.value(0);
}

QStringList supportReasons(const CardFace &face)
{
    const FaceSupport support = checkSupport(face);
    return support.abilities.isEmpty() ? QStringList{QStringLiteral("no ability")} : support.abilities[0].reasons;
}
} // namespace

TEST(T8_111_TriggeredManaBonus, IsPresentGateIsRead)
{
    const CardFace face =
        faceWith(QStringLiteral(" | IsPresent$ Card.Self+counters_GE3_TIDE"), QStringLiteral("DB$ Mana | Produced$ U"));
    const ManaBonus bonus = bonusOf(face);
    EXPECT_TRUE(bonus.gate.conditional);
    EXPECT_TRUE(bonus.gate.hasPresence);
    EXPECT_TRUE(bonus.unsupported.isEmpty()) << bonus.unsupported.join(',').toStdString();
    EXPECT_TRUE(supportReasons(face).isEmpty()) << supportReasons(face).join(',').toStdString();
}

TEST(T8_111_TriggeredManaBonus, PresentDefinedSelfGateIsRead)
{
    const CardFace face = faceWith(QStringLiteral(" | IsPresent$ Card.tapped | PresentDefined$ Self"),
                                   QStringLiteral("DB$ Mana | Produced$ R"));
    const ManaBonus bonus = bonusOf(face);
    EXPECT_TRUE(bonus.gate.conditional);
    EXPECT_TRUE(bonus.gate.presentSelfOnly);
    EXPECT_TRUE(bonus.unsupported.isEmpty()) << bonus.unsupported.join(',').toStdString();
    EXPECT_TRUE(supportReasons(face).isEmpty()) << supportReasons(face).join(',').toStdString();
}

TEST(T8_111_TriggeredManaBonus, CheckDefinedPlayerDesignationIsRead)
{
    const CardFace face = faceWith(QStringLiteral(" | CheckDefinedPlayer$ You.isMonarch"),
                                   QStringLiteral("DB$ ManaReflected | ColorOrType$ Type | ReflectProperty$ Produced"));
    const ManaBonus bonus = bonusOf(face);
    EXPECT_EQ(bonus.checkDefinedPlayer, QStringLiteral("You.isMonarch"));
    EXPECT_TRUE(bonus.unsupported.isEmpty()) << bonus.unsupported.join(',').toStdString();
    EXPECT_TRUE(supportReasons(face).isEmpty()) << supportReasons(face).join(',').toStdString();

    // A word no designation reader knows keeps its reason.
    const CardFace unknown =
        faceWith(QStringLiteral(" | CheckDefinedPlayer$ You.bogus"), QStringLiteral("DB$ Mana | Produced$ G"));
    EXPECT_TRUE(bonusOf(unknown).unsupported.contains(QStringLiteral("param:TapsForMana.CheckDefinedPlayer")));
}

TEST(T8_111_TriggeredManaBonus, CountedFixedProducedIsRead)
{
    // Elvish Guidance shape: `Produced$ G | Amount$ X`, X counted from the board when the permanent is tapped.
    const CardFace face =
        CardScript::parse(QStringLiteral("Name:Test Aura\nTypes:Enchantment Aura\n"
                                         "T:Mode$ TapsForMana | ValidCard$ Forest | Execute$ TrigMana | Static$ True\n"
                                         "SVar:TrigMana:DB$ Mana | Produced$ G | Amount$ X\n"
                                         "SVar:X:Count$Valid Forest.YouCtrl\n"))
            .faces[0];
    const ManaBonus bonus = bonusOf(face);
    EXPECT_TRUE(bonus.counted);
    EXPECT_EQ(bonus.fixed, QStringLiteral("G"));
    EXPECT_TRUE(bonus.count.isSupported());
    EXPECT_TRUE(bonus.unsupported.isEmpty()) << bonus.unsupported.join(',').toStdString();
    EXPECT_TRUE(supportReasons(face).isEmpty()) << supportReasons(face).join(',').toStdString();
}

TEST(T8_111_TriggeredManaBonus, UnreadableGateKeepsItsReason)
{
    const CardFace face =
        faceWith(QStringLiteral(" | IsPresent$ Bogus.Unreadable"), QStringLiteral("DB$ Mana | Produced$ G"));
    EXPECT_FALSE(bonusOf(face).unsupported.isEmpty());
    EXPECT_FALSE(supportReasons(face).isEmpty());
}

TEST(T8_111_TriggeredManaBonus, ShapesStillManual)
{
    // A SubAbility on the Mana link and a RestrictValid$ are not run by the mana path yet.
    const CardFace sub = faceWith(QString(), QStringLiteral("DB$ Mana | Produced$ G | SubAbility$ Other"));
    EXPECT_TRUE(bonusOf(sub).unsupported.contains(QStringLiteral("param:Mana.SubAbility")));
    const CardFace restricted =
        faceWith(QString(), QStringLiteral("DB$ Mana | Produced$ G | RestrictValid$ CumulativeUpkeep"));
    EXPECT_TRUE(bonusOf(restricted).unsupported.contains(QStringLiteral("param:Mana.RestrictValid")));
    // An optional bonus would need a prompt.
    const CardFace optional = faceWith(QStringLiteral(" | OptionalDecider$ TriggeredCardController"),
                                       QStringLiteral("DB$ Mana | Produced$ G"));
    EXPECT_TRUE(bonusOf(optional).unsupported.contains(QStringLiteral("param:TapsForMana.OptionalDecider")));
}
