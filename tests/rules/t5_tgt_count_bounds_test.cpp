// t5a-tgt-count-bounds: a TargetMin$ / TargetMax$ is read on more APIs than takesSeveralTargets'
// built-in list, and a bound that is a count the resolve works out is read too (computed TargetMax).
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList reasonsFor(const char *ability, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") + QString::fromLatin1(ability) +
                         QLatin1Char('\n') + QString::fromLatin1(extra);
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.abilities.isEmpty() ? QStringList() : s.abilities[0].reasons;
}

bool supported(const char *ability, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") + QString::fromLatin1(ability) +
                         QLatin1Char('\n') + QString::fromLatin1(extra);
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.abilities.size() == 1 && s.abilities[0].supported;
}

bool hasReason(const char *ability, const char *reason, const char *extra = "")
{
    return reasonsFor(ability, extra).contains(QString::fromLatin1(reason));
}
} // namespace

TEST(T5TgtCountBoundsTest, EffectActsOnEveryArrow)
{
    // effect_static_handler plans one Effect per arrow (multipleTargets).
    EXPECT_TRUE(supported("Effect | ValidTgts$ Creature | TargetMin$ 0 | TargetMax$ N | RememberObjects$ Targeted | "
                          "StaticAbilities$ Unblockable",
                          "SVar:N:Count$Valid Creature.YouCtrl\n"
                          "SVar:Unblockable:Mode$ CantBlockBy | ValidAttacker$ Card.IsRemembered | Description$ x\n"));
    EXPECT_FALSE(hasReason("Effect | ValidTgts$ Creature | TargetMax$ N | StaticAbilities$ Unblockable", "targets:many",
                           "SVar:N:Count$Valid Creature.YouCtrl\n"
                           "SVar:Unblockable:Mode$ CantBlockBy | ValidAttacker$ Card.IsRemembered | Description$ x\n"));
}

TEST(T5TgtCountBoundsTest, GainControlReadsSeveralTargets)
{
    // gain_control_handler declares multipleTargets and plans one move per arrow.
    EXPECT_TRUE(supported("GainControl | ValidTgts$ Artifact.OppCtrl | TargetMin$ 1 | TargetMax$ 3"));
    EXPECT_TRUE(supported("GainControl | ValidTgts$ Artifact.OppCtrl | TargetMin$ 0 | TargetMax$ OneEach | "
                          "TargetsForEachPlayer$ True",
                          "SVar:OneEach:PlayerCountOpponents$Amount\n"));
    EXPECT_FALSE(hasReason("GainControl | ValidTgts$ Artifact.OppCtrl | TargetMax$ OneEach",
                           "param:GainControl.TargetMax", "SVar:OneEach:PlayerCountOpponents$Amount\n"));
    EXPECT_FALSE(
        hasReason("GainControl | ValidTgts$ Artifact.OppCtrl | TargetMax$ OneEach | TargetsForEachPlayer$ True",
                  "param:GainControl.TargetsForEachPlayer", "SVar:OneEach:PlayerCountOpponents$Amount\n"));
}

TEST(T5TgtCountBoundsTest, GainControlStillRefusesAnUnreadableBound)
{
    EXPECT_FALSE(supported("GainControl | ValidTgts$ Artifact.OppCtrl | TargetMax$ NotACount"));
}

TEST(T5TgtCountBoundsTest, AttachTakesUpToOneTarget)
{
    // attach_handler reads TargetMin$ 0 ("up to one") and one target at most.
    EXPECT_TRUE(supported("Attach | ValidTgts$ Creature.YouCtrl | TargetMin$ 0 | TargetMax$ 1"));
    EXPECT_FALSE(supported("Attach | ValidTgts$ Creature.YouCtrl | TargetMax$ 2"));
}

TEST(T5TgtCountBoundsTest, BranchForwardsItsOptionalTarget)
{
    EXPECT_TRUE(supported("Branch | ValidTgts$ Creature | TargetMin$ 0 | TargetMax$ 1 | BranchConditionSVar$ X | "
                          "BranchConditionSVarCompare$ EQ1 | TrueSubAbility$ T | FalseSubAbility$ F",
                          "SVar:X:Count$Valid Creature.YouCtrl\n"
                          "SVar:T:DB$ Tap | Defined$ Targeted\n"
                          "SVar:F:DB$ Tap | Defined$ Targeted\n"));
    EXPECT_FALSE(supported("Branch | ValidTgts$ Creature | TargetMax$ 2 | BranchConditionSVar$ X | "
                           "BranchConditionSVarCompare$ EQ1 | TrueSubAbility$ T | FalseSubAbility$ F",
                           "SVar:X:Count$Valid Creature.YouCtrl\n"
                           "SVar:T:DB$ Tap | Defined$ Targeted\n"
                           "SVar:F:DB$ Tap | Defined$ Targeted\n"));
}

TEST(T5TgtCountBoundsTest, CopyPermanentReadsAXPaidBound)
{
    EXPECT_TRUE(supported("CopyPermanent | ValidTgts$ Permanent | TargetMin$ X | TargetMax$ X | NumCopies$ 1",
                          "SVar:X:Count$xPaid\n"));
    EXPECT_FALSE(hasReason("CopyPermanent | ValidTgts$ Permanent | TargetMin$ X | TargetMax$ X | NumCopies$ 1",
                           "expr:TargetMin", "SVar:X:Count$xPaid\n"));
    EXPECT_FALSE(supported("CopyPermanent | ValidTgts$ Permanent | TargetMin$ Y | TargetMax$ Y | NumCopies$ 1"));
}

TEST(T5TgtCountBoundsTest, RepeatEachOwnTargetsStayManual)
{
    // Repeating over a RepeatEach's own targets (RepeatTargeted$) is a separate seam: still manual.
    EXPECT_FALSE(supported("RepeatEach | ValidTgts$ Creature | TargetMin$ 0 | TargetMax$ 2 | "
                           "RepeatSubAbility$ S",
                           "SVar:S:DB$ Tap | Defined$ Remembered\n"));
}

TEST(T5TgtCountBoundsTest, AnUnreadableBoundIsStillNamed)
{
    EXPECT_FALSE(supported("DealDamage | ValidTgts$ Creature | TargetMax$ NotACount"));
    EXPECT_TRUE(hasReason("DealDamage | ValidTgts$ Creature | TargetMax$ NotACount", "expr:DealDamage.TargetMax"));
}

TEST(T5TgtCountBoundsTest, TargetMinAboveTargetMaxIsRefused)
{
    EXPECT_FALSE(supported("DealDamage | ValidTgts$ Creature | TargetMin$ 3 | TargetMax$ 2"));
}
