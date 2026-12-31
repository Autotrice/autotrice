// `TriggeredSpellAbility$CardManaCost` on a final chapter trigger is the mana value of the Saga the chapter came from.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/trigger_spec.h>

using namespace rules;

namespace
{
FaceSupport supportOf(const QString &trigger, const QString &amount)
{
    const CardScript script =
        CardScript::parse(QStringLiteral("Name:Test Drainer\nManaCost:2\nTypes:Enchantment\nT:") + trigger +
                          QStringLiteral(" | TriggerZones$ Battlefield | Execute$ TrigDrain\n"
                                         "SVar:TrigDrain:DB$ LoseLife | Defined$ Opponent | LifeAmount$ X\nSVar:X:") +
                          amount + QLatin1Char('\n'));
    return checkSupport(script.faces[0]);
}

const QString kResolves =
    QStringLiteral("Mode$ AbilityResolves | ValidSource$ Saga.YouCtrl | ValidSpellAbility$ Triggered.LastChapter");
const QString kTriggers =
    QStringLiteral("Mode$ AbilityTriggered | ValidMode$ CounterAdded | ValidSource$ Saga.YouCtrl | "
                   "ValidSpellAbility$ Triggered.LastChapter");

bool automated(const QString &trigger, const QString &amount)
{
    const FaceSupport support = supportOf(trigger, amount);
    return support.abilities.size() == 1 && support.abilities[0].supported;
}
} // namespace

TEST(FinalChapterAmountSpecTest, TheSagasManaValueIsReadable)
{
    for (const QString &trigger : {kResolves, kTriggers}) {
        EXPECT_TRUE(automated(trigger, QStringLiteral("TriggeredSpellAbility$CardManaCost")));
        EXPECT_TRUE(automated(trigger, QStringLiteral("TriggeredSpellAbility$CardManaCostLKI/Twice")));
    }
}

TEST(FinalChapterAmountSpecTest, OtherReadsOfTheTriggerStayManual)
{
    EXPECT_FALSE(automated(kResolves, QStringLiteral("TriggeredCard$CardManaCost")));
    EXPECT_FALSE(automated(kResolves, QStringLiteral("TriggeredCard$CastTotalManaSpent")));
    EXPECT_FALSE(automated(kResolves, QStringLiteral("TriggerCount$DamageAmount")));
}

TEST(FinalChapterAmountSpecTest, TriggersWithNoSpellOrSagaStillCannotReadIt)
{
    EXPECT_FALSE(automated(QStringLiteral("Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You"),
                           QStringLiteral("TriggeredSpellAbility$CardManaCost")));
}

TEST(FinalChapterAmountSpecTest, ALimitIsCountedLikeAnyOtherTriggers)
{
    const QString manaValue = QStringLiteral("TriggeredSpellAbility$CardManaCost");
    for (const QString &trigger : {kResolves, kTriggers}) {
        const auto limited = [&](const QString &limit) {
            return trigger + QStringLiteral(" | ActivationLimit$ ") + limit;
        };
        const ScriptAbility line = ScriptAbility::parse(limited(QStringLiteral("1")));
        EXPECT_EQ(TriggerSpec::parse(line).activationLimit, 1);
        EXPECT_TRUE(automated(limited(QStringLiteral("1")), manaValue));
        EXPECT_FALSE(automated(limited(QStringLiteral("X")), manaValue)) << "not a count the server can keep";
    }
}
