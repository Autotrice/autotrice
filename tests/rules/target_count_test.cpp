// TargetMin$ / TargetMax$ on the effects that act on each of several targets (Animate, Goad, GainControl,
// CopyPermanent, Protection): which counts are accepted, and why the others stay manual.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{

std::string reasons(const QString &line)
{
    CardFace face;
    face.svars.insert("X", "Count$xPaid");
    face.svars.insert("All", "Count$Valid Creature");
    face.svars.insert("Odd", "Count$NoSuchThing");
    face.svars.insert("Cost", "Targeted$CardManaCost");
    face.abilities.append(ScriptAbility::parse(line));
    return checkSupport(face).abilities[0].reasons.join(',').toStdString();
}

const char *kEffects[] = {
    "SP$ Animate | ValidTgts$ Creature | Types$ Elf",
    "SP$ Goad | ValidTgts$ Creature",
    "SP$ Protection | ValidTgts$ Creature | Gains$ Choice | Choices$ AnyColor",
};

} // namespace

TEST(TargetCount, SeveralTargetsAreAccepted)
{
    for (const char *effect : kEffects) {
        for (const char *counts : {"TargetMin$ 0 | TargetMax$ 2", "TargetMin$ 2 | TargetMax$ 2", "TargetMax$ 3",
                                   "TargetMin$ X | TargetMax$ X", "TargetMin$ 0 | TargetMax$ All",
                                   "TargetMin$ 0 | TargetMax$ 2 | TargetsForEachPlayer$ True",
                                   "TargetMin$ 0 | TargetMax$ 2 | TargetsWithSameController$ True",
                                   "TargetMin$ 2 | TargetMax$ 2 | TargetsWithDifferentControllers$ True"}) {
            EXPECT_EQ(reasons(QStringLiteral("%1 | %2").arg(effect, counts)), "") << effect << " | " << counts;
        }
    }
    EXPECT_EQ(reasons("SP$ GainControl | ValidTgts$ Permanent | TargetMin$ 0 | TargetMax$ 10"), "");
    EXPECT_EQ(reasons("SP$ CopyPermanent | ValidTgts$ Creature | TargetMin$ 0 | TargetMax$ 2"), "");
}

TEST(TargetCount, ACountThatCannotBeReadStaysManual)
{
    for (const char *effect : kEffects) {
        for (const char *counts : {"TargetMax$ 0", "TargetMin$ 3 | TargetMax$ 2", "TargetMin$ 2", "TargetMax$ Odd",
                                   "TargetMax$ 2 | TargetsForEachPlayer$ False"}) {
            EXPECT_NE(reasons(QStringLiteral("%1 | %2").arg(effect, counts)), "") << effect << " | " << counts;
        }
    }
    EXPECT_EQ(reasons("SP$ GainControl | ValidTgts$ Permanent | TargetMin$ 3 | TargetMax$ 2"), "targets:many");
}

TEST(TargetCount, OneValuePerTargetOrOneCardForSeveralPlayersStaysManual)
{
    EXPECT_EQ(reasons("SP$ Animate | ValidTgts$ Creature | TargetMax$ 2 | Power$ Cost | Toughness$ 1"),
              "targets:many");
    EXPECT_EQ(reasons("AB$ GainControl | Cost$ T | Defined$ Self | ValidTgts$ Opponent | TargetMax$ 2"),
              "targets:many");
    EXPECT_NE(reasons("SP$ CopyPermanent | ValidTgts$ Creature | TargetMax$ 2 | TokenAttacking$ True"), "");
    EXPECT_NE(reasons("AB$ Clone | Cost$ T | ValidTgts$ Creature | TargetMax$ 2"), "");
}

TEST(TargetCount, APaidXThatIsTheNumberOfTargetsStaysManual)
{
    CardFace face;
    face.svars.insert("X", "TargetedObjects$Amount");
    face.abilities.append(
        ScriptAbility::parse("AB$ Animate | Cost$ X G T | ValidTgts$ Land | TargetMin$ 0 | TargetMax$ 4 | Types$ Forest"));
    EXPECT_EQ(checkSupport(face).abilities[0].reasons, QStringList{"expr:Animate.Cost"});
}
