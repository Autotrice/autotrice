// Only one branch of a "choose one" / die / coin effect runs, so a later branch does not follow an earlier one.
// Fixtures are made-up scripts in Forge's syntax.

#include <QMap>
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList reasonsOf(const QString &spell, const QMap<QString, QString> &svars)
{
    CardFace face;
    face.abilities.append(ScriptAbility::parse(spell));
    for (auto it = svars.begin(); it != svars.end(); ++it) {
        face.svars.insert(it.key(), it.value());
    }
    return checkSupport(face).abilities[0].reasons;
}

const QString kToken = QStringLiteral("DB$ Token | TokenScript$ w_1_1_soldier");
const QString kSacrifice = QStringLiteral("DB$ Sacrifice | SacValid$ Creature");
} // namespace

TEST(OneOfBranches, CharmChooseOneModesAreIndependent)
{
    EXPECT_TRUE(reasonsOf("SP$ Charm | Choices$ A,B", {{"A", kToken}, {"B", kSacrifice}}).isEmpty());
    EXPECT_TRUE(reasonsOf("SP$ Charm | CharmNum$ 1 | Choices$ A,B", {{"A", kToken}, {"B", kSacrifice}}).isEmpty());
}

TEST(OneOfBranches, CharmChooseTwoStillReportsPromptAfter)
{
    const QStringList reasons = reasonsOf("SP$ Charm | CharmNum$ 2 | Choices$ A,B", {{"A", kToken}, {"B", kSacrifice}});
    EXPECT_TRUE(reasons.contains("prompt:after-token")) << reasons.join(",").toStdString();
}

TEST(OneOfBranches, CharmNonLiteralNumberKeepsItsReason)
{
    for (const char *spell : {"SP$ Charm | CharmNum$ X | Choices$ A,B", "SP$ Charm | MinCharmNum$ 0 | Choices$ A,B",
                              "SP$ Charm | CharmNum$ 1 | MinCharmNum$ X | Choices$ A,B"}) {
        const QStringList reasons = reasonsOf(spell, {{"A", kToken}, {"B", kSacrifice}});
        EXPECT_TRUE(reasons.contains("prompt:after-token")) << spell;
    }
}

TEST(OneOfBranches, CharmRepeatableStillReports)
{
    const QStringList reasons =
        reasonsOf("SP$ Charm | CanRepeatModes$ True | Choices$ A,B", {{"A", kToken}, {"B", kSacrifice}});
    EXPECT_TRUE(reasons.contains("prompt:after-token")) << reasons.join(",").toStdString();
}

TEST(OneOfBranches, LinkAfterCharmStillSeesEveryMode)
{
    const QStringList reasons = reasonsOf("SP$ Charm | Choices$ A,B | SubAbility$ C",
                                          {{"A", kToken}, {"B", "DB$ Pump | NumAtt$ 1"}, {"C", kSacrifice}});
    EXPECT_TRUE(reasons.contains("prompt:after-token")) << reasons.join(",").toStdString();
}

TEST(OneOfBranches, GenericChoiceForEachOpponentStillReports)
{
    EXPECT_TRUE(reasonsOf("SP$ GenericChoice | Choices$ A,B", {{"A", kToken}, {"B", kSacrifice}}).isEmpty());
    const QStringList reasons =
        reasonsOf("SP$ GenericChoice | Defined$ Player.Opponent | Choices$ A,B", {{"A", kToken}, {"B", kSacrifice}});
    EXPECT_TRUE(reasons.contains("prompt:after-token")) << reasons.join(",").toStdString();
}

TEST(OneOfBranches, DiceBranchMaySacrifice)
{
    EXPECT_TRUE(
        reasonsOf("SP$ FlipCoin | WinSubAbility$ A | LoseSubAbility$ B", {{"A", kToken}, {"B", kSacrifice}}).isEmpty());
    EXPECT_TRUE(
        reasonsOf("SP$ RollDice | Sides$ 6 | ResultSubAbilities$ 1-3:A,Else:B", {{"A", kToken}, {"B", kSacrifice}})
            .isEmpty());
}

TEST(OneOfBranches, DiceBranchInnerDependencyStillReports)
{
    const QStringList reasons = reasonsOf("SP$ FlipCoin | WinSubAbility$ A | LoseSubAbility$ B",
                                          {{"A", kToken + " | SubAbility$ C"}, {"B", kToken}, {"C", kSacrifice}});
    EXPECT_TRUE(reasons.contains("prompt:after-token")) << reasons.join(",").toStdString();
}

TEST(OneOfBranches, VoteWithTieAbilityAlternatives)
{
    EXPECT_TRUE(reasonsOf("SP$ Vote | Defined$ Player | Choices$ A,B | VoteTiedAbility$ T",
                          {{"A", kToken}, {"B", kSacrifice}, {"T", kSacrifice}})
                    .isEmpty());
    const QStringList reasons =
        reasonsOf("SP$ Vote | Defined$ Player | Choices$ A,B", {{"A", kToken}, {"B", kSacrifice}});
    EXPECT_TRUE(reasons.contains("prompt:after-token")) << reasons.join(",").toStdString();
}
