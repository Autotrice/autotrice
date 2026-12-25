// T8-618: attach choices that name the card the Aura is attached to. Scripts are real-card Forge syntax.

#include <gtest/gtest.h>
#include <libcockatrice/rules/attach_spec.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList reasonsOf(const QString &lines)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:B\nTypes:Instant\n") + lines;
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    QStringList all;
    for (const auto &a : s.abilities) {
        all += a.reasons;
    }
    return all;
}

QString moveAura(const QString &choices)
{
    return QStringLiteral(
               "A:SP$ Attach | ValidTgts$ Aura.AttachedTo Creature,Aura.AttachedTo Land | Object$ Targeted | "
               "Choices$ ") +
           choices + QStringLiteral(" | Move$ True\n");
}
} // namespace

TEST(T8618AttachChoices, EnchantmentAlterationMovesAnAuraToAPermanentOfTheHostsType)
{
    EXPECT_TRUE(reasonsOf(moveAura(QStringLiteral("Creature.sharesCardTypeWith AttachedBy Targeted.Creature,Land."
                                                  "sharesCardTypeWith AttachedBy Targeted.Land")))
                    .isEmpty());
}

TEST(T8618AttachChoices, ASelectorTheReaderCannotJudgeStaysManual)
{
    EXPECT_TRUE(reasonsOf(moveAura(QStringLiteral("Creature.sharesCardTypeWith AttachedBy Targeted.Creature,Bogus$"
                                                  ".sharesCardTypeWith AttachedBy Targeted.Land")))
                    .contains(QStringLiteral("attach:choices")));
    // Not every alternative names the host's type: the plain reader refuses it.
    EXPECT_TRUE(reasonsOf(moveAura(QStringLiteral("Creature.sharesCardTypeWith AttachedBy Targeted.Creature,Land")))
                    .contains(QStringLiteral("attach:choices")));
}

TEST(T8618AttachChoices, ParserReadsEachAlternative)
{
    const auto alts = parseSharesTypeWithHostChoices(
        QStringLiteral("Creature.sharesCardTypeWith AttachedBy Targeted.Creature,Land.sharesCardTypeWith AttachedBy "
                       "Targeted.Land"));
    ASSERT_EQ(alts.size(), 2);
    EXPECT_EQ(alts[0].selector, QStringLiteral("Creature"));
    EXPECT_EQ(alts[1].hostType, QStringLiteral("Land"));
    EXPECT_TRUE(parseSharesTypeWithHostChoices(QStringLiteral("Permanent")).isEmpty());
}

TEST(T8618AttachChoices, AuraGraftStillRefusesAMoveOfAnAuraAnEarlierLinkTakes)
{
    EXPECT_TRUE(reasonsOf("A:SP$ GainControl | ValidTgts$ Aura.AttachedTo Permanent | SubAbility$ ReEnchant\n"
                          "SVar:ReEnchant:DB$ Attach | Object$ ParentTarget | Move$ True | Choices$ Permanent\n")
                    .contains(QStringLiteral("attach:choices-parent-target")));
}
