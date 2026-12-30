// #2880: CopySpec reads X target bounds and canonicalizes Clone's Choices + ValidTgts shape.
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/copy_spec.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
CopySpec parseSpec(const char *line, const QMap<QString, QString> &svars = {})
{
    CopySpec spec;
    CopySpec::parse(ScriptAbility::parse(QString::fromLatin1(line)), svars, spec);
    return spec;
}
} // namespace

TEST(Fix2880CopySpecTest, ComputedTargetBoundsAreReadForPerTargetCopies)
{
    const QMap<QString, QString> svars{{"X", "Count$xPaid"}};
    const CopySpec doppel =
        parseSpec("SP$ CopyPermanent | ValidTgts$ Permanent | TargetMin$ X | TargetMax$ X | NumCopies$ X", svars);
    EXPECT_TRUE(doppel.isSupported()) << doppel.unsupported.join(',').toStdString();
    EXPECT_TRUE(doppel.targetMinIsExpr);
    EXPECT_TRUE(doppel.targetMaxIsExpr);

    const CopySpec missing = parseSpec("SP$ CopyPermanent | ValidTgts$ Permanent | TargetMin$ X | TargetMax$ X");
    EXPECT_TRUE(missing.unsupported.contains("expr:CopyPermanent.TargetMin"));
    EXPECT_TRUE(missing.unsupported.contains("expr:CopyPermanent.TargetMax"));

    const CopySpec clone = parseSpec("SP$ Clone | ValidTgts$ Creature | TargetMin$ 0 | TargetMax$ X", svars);
    EXPECT_TRUE(clone.unsupported.contains("targets:many"));

    const CopySpec untargeted = parseSpec("SP$ CopyPermanent | Defined$ Self | TargetMax$ X", svars);
    EXPECT_TRUE(untargeted.unsupported.contains("targets:many"));
}

TEST(Fix2880CopySpecTest, CloneChoicesWithATargetIsTheTargetedCloneForm)
{
    const CopySpec cyto = parseSpec("SP$ Clone | Choices$ Creature.nonLegendary | ValidTgts$ Creature | "
                                    "Duration$ UntilEndOfTurn");
    EXPECT_TRUE(cyto.isSupported()) << cyto.unsupported.join(',').toStdString();
    EXPECT_EQ(cyto.cloneTarget, QStringLiteral("Targeted"));
    EXPECT_TRUE(cyto.choicesSelector.isSupported());

    const CopySpec explicitTarget =
        parseSpec("AB$ Clone | CloneTarget$ Targeted | Choices$ Creature.Other | ValidTgts$ Creature.YouCtrl");
    EXPECT_TRUE(explicitTarget.isSupported());

    // A Choices + target Clone still keeps the rest of its restrictions (ChoiceZone$ is refused).
    const QStringList withZone =
        checkAbilityLink(ScriptAbility::parse(QStringLiteral("DB$ Clone | Choices$ Creature | "
                                                             "ChoiceZone$ Graveyard | ValidTgts$ Creature")),
                         false, nullptr);
    EXPECT_TRUE(withZone.contains("param:Clone.ChoiceZone"));
}
