// SpellCast triggers with OrderDuplicates$ True alongside ActivatorThisTurnCast$ EQ1 (Arcane Bombardment shape).
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/trigger_spec.h>

using namespace rules;

namespace
{
TriggerSpec specOf(const QString &params)
{
    return TriggerSpec::parse(ScriptAbility::parse(params));
}

bool triggerSupported(const char *params)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:2\nTypes:Enchantment\nT:") + QString::fromLatin1(params) +
                         QStringLiteral("\nSVar:TrigDraw:DB$ Draw | NumCards$ 1\n");
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    for (const AbilitySupport &a : s.abilities) {
        if (a.source.startsWith(QLatin1Char('T'))) {
            return a.supported;
        }
    }
    return false;
}
} // namespace

TEST(SpellcastOrderduplicatesSpecTest, OrderDuplicatesTrueWithFirstSpellCountParses)
{
    const TriggerSpec s = specOf("Mode$ SpellCast | ValidCard$ Instant,Sorcery | "
                                 "ValidActivatingPlayer$ You | ActivatorThisTurnCast$ EQ1 | OrderDuplicates$ True | "
                                 "TriggerZones$ Battlefield | Execute$ TrigDraw");
    EXPECT_EQ(s.unsupported, QStringList{});
    EXPECT_TRUE(s.hasCastCount);
    EXPECT_EQ(s.castCountCompare.op, ConditionCompare::EQ);
    EXPECT_EQ(s.castCountCompare.value, 1);
}

TEST(SpellcastOrderduplicatesSpecTest, OrderDuplicatesAloneParses)
{
    EXPECT_EQ(specOf("Mode$ SpellCast | ValidCard$ Card | OrderDuplicates$ True | Execute$ X").unsupported,
              QStringList{});
}

TEST(SpellcastOrderduplicatesSpecTest, OtherOrderDuplicatesValuesStayManual)
{
    EXPECT_EQ(specOf("Mode$ SpellCast | ValidCard$ Card | OrderDuplicates$ False | Execute$ X").unsupported,
              (QStringList{"trigger-param:SpellCast.OrderDuplicates"}));
    EXPECT_EQ(specOf("Mode$ SpellCast | ValidCard$ Card | OrderDuplicates$ X | Execute$ X").unsupported,
              (QStringList{"trigger-param:SpellCast.OrderDuplicates"}));
}

TEST(SpellcastOrderduplicatesSpecTest, CheckSupportAcceptsTheTrigger)
{
    EXPECT_TRUE(triggerSupported("Mode$ SpellCast | ValidCard$ Card | ValidActivatingPlayer$ You | "
                                 "ActivatorThisTurnCast$ EQ1 | OrderDuplicates$ True | TriggerZones$ Battlefield | "
                                 "Execute$ TrigDraw"));
    EXPECT_FALSE(triggerSupported("Mode$ SpellCast | ValidCard$ Card | ValidActivatingPlayer$ You | "
                                  "ActivatorThisTurnCast$ EQ1 | OrderDuplicates$ False | TriggerZones$ Battlefield | "
                                  "Execute$ TrigDraw"));
}
