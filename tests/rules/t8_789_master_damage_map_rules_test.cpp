// T8-789 S1: Master of the Wild Hunt shape (RepeatEach over remembered tapped Wolves with DamageMap$, then
// DamageResolve; Imprinted$CardPower / Targeted$CardPower amounts). The script is the Forge shape, written out here.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/repeat_each.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
const char *kMaster =
    "Name:Test Hunter\nManaCost:2 G G\nTypes:Creature Wolf\nPT:3/3\n"
    "A:AB$ DealDamage | Cost$ T | ValidTgts$ Creature | TgtPrompt$ Select target creature | NumDmg$ 0 | "
    "SubAbility$ DBTapAll\n"
    "SVar:DBTapAll:DB$ TapAll | ValidCards$ Creature.Wolf+YouCtrl+untapped | RememberTapped$ True | "
    "SubAbility$ DBRepeat\n"
    "SVar:DBRepeat:DB$ RepeatEach | UseImprinted$ True | RepeatCards$ Creature.IsRemembered | "
    "RepeatSubAbility$ WolfStrike | DamageMap$ True | SubAbility$ DBResolve\n"
    "SVar:WolfStrike:DB$ DealDamage | DamageSource$ Imprinted | NumDmg$ X | Defined$ ParentTarget | DamageMap$ True\n"
    "SVar:DBResolve:DB$ DamageResolve | SubAbility$ DBCleanup\n"
    "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
    "SVar:X:Imprinted$CardPower\n";

QString reasons(const char *script)
{
    const FaceSupport s = checkSupport(CardScript::parse(QString::fromLatin1(script)).faces[0]);
    QString out;
    for (const auto &a : s.abilities) {
        if (!a.supported) {
            out += a.reasons.join(QLatin1Char('|')) + QLatin1Char(';');
        }
    }
    return out;
}
} // namespace

TEST(T8789MasterDamageMap, WolfStrikeChainIsSupported)
{
    const QString r = reasons(kMaster);
    EXPECT_TRUE(r.isEmpty());
}

TEST(T8789MasterDamageMap, MemoryFromAnotherProducerStaysManual)
{
    QString text = QString::fromLatin1(kMaster);
    text.replace(QStringLiteral("DB$ TapAll | ValidCards$ Creature.Wolf+YouCtrl+untapped | RememberTapped$ True"),
                 QStringLiteral("DB$ Tap | ValidTgts$ Creature | RememberTapped$ True"));
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    bool memory = false;
    for (const auto &a : s.abilities) {
        memory = memory || a.reasons.contains(QStringLiteral("param:RepeatEach.RepeatCards:memory"));
    }
    EXPECT_TRUE(memory);
}

namespace
{
RepeatEachPlan wolfPlan(bool useImprinted)
{
    const QMap<QString, QString> svars{
        {"WolfStrike", "DB$ DealDamage | DamageSource$ Imprinted | NumDmg$ X | Defined$ ParentTarget"},
        {"X", "Imprinted$CardPower"}};
    return RepeatEachPlan::parse(
        ScriptAbility::parse(
            QString("DB$ RepeatEach | %1RepeatCards$ Creature.Wolf+YouCtrl | RepeatSubAbility$ WolfStrike")
                .arg(useImprinted ? "UseImprinted$ True | " : "")),
        svars);
}
} // namespace

TEST(T8789MasterDamageMap, ImprintedCardPowerIsBakedPerCard)
{
    const RepeatEachPlan plan = wolfPlan(true);
    ASSERT_TRUE(plan.isSupported()) << plan.reasons.join(",").toStdString();
    ASSERT_EQ(plan.amounts.size(), 1);
    EXPECT_TRUE(plan.amounts.first().card);
    EXPECT_EQ(plan.amounts.first().stat, QStringLiteral("CardPower"));
    EXPECT_EQ(plan.amounts.first().key, QStringLiteral("NumDmg"));
}

TEST(T8789MasterDamageMap, ImprintedAmountWithoutUseImprintedRefuses)
{
    EXPECT_FALSE(wolfPlan(false).isSupported());
}
