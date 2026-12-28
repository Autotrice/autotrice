// t8-802: conditions, branches and prompts that read the result of the previous link. Made-up scripts only.

#include <QMap>
#include <gtest/gtest.h>
#include <iostream>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList reasonsOf(const QString &spell, const QMap<QString, QString> &svars = {})
{
    CardFace face;
    face.abilities.append(ScriptAbility::parse(spell));
    for (auto it = svars.begin(); it != svars.end(); ++it) {
        face.svars.insert(it.key(), it.value());
    }
    return checkSupport(face).abilities[0].reasons;
}

void expectEmptyReasons(const QStringList &reasons)
{
    if (!reasons.isEmpty()) {
        std::cerr << "reasons: " << reasons.join(' ').toStdString() << std::endl;
    }
    EXPECT_TRUE(reasons.isEmpty());
}
} // namespace

TEST(AfterEffectResults, BranchOnDungeonsCompletedAfterDigIsStable)
{
    // Caves of Chaos Adventurer: exile the top card, then branch on dungeons completed (no link changes that).
    expectEmptyReasons(reasonsOf(
        QStringLiteral("SP$ Dig | Defined$ You | DigNum$ 1 | ChangeNum$ All | DestinationZone$ Exile | "
                       "RememberChanged$ True | SubAbility$ DBBranch"),
        {{QStringLiteral("DBBranch"), QStringLiteral("DB$ Branch | BranchConditionSVar$ X | TrueSubAbility$ DBA | "
                                                     "FalseSubAbility$ DBB | SubAbility$ DBCleanup")},
         {QStringLiteral("DBA"), QStringLiteral("DB$ Effect | StaticAbilities$ STPlay2 | RememberObjects$ Remembered | "
                                                "ForgetOnMoved$ Exile")},
         {QStringLiteral("DBB"), QStringLiteral("DB$ Effect | StaticAbilities$ STPlay | RememberObjects$ Remembered | "
                                                "ForgetOnMoved$ Exile")},
         {QStringLiteral("STPlay2"), QStringLiteral("Mode$ Continuous | MayPlay$ True | MayPlayWithoutManaCost$ True | "
                                                    "Affected$ Card.IsRemembered | AffectedZone$ Exile")},
         {QStringLiteral("STPlay"), QStringLiteral("Mode$ Continuous | MayPlay$ True | Affected$ Card.IsRemembered | "
                                                   "AffectedZone$ Exile")},
         {QStringLiteral("DBCleanup"), QStringLiteral("DB$ Cleanup | ClearRemembered$ True")},
         {QStringLiteral("X"), QStringLiteral("DungeonsCompleted$Amount")}}));
}
