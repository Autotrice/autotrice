// Fight ReplaceDyingDefined$: "if that creature would die this turn, exile it instead" on a fight's target.
// Made-up scripts shaped like Faunsbane Troll, Mawloc and Unnatural Aggression.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList reasonsOf(const char *text)
{
    const FaceSupport s = checkSupport(CardScript::parse(QString::fromLatin1(text)).faces[0]);
    QStringList all;
    for (const auto &ability : s.abilities) {
        all.append(ability.reasons);
    }
    return all;
}
} // namespace

TEST(T8137FightReplaceDyingTest, SelfFightsTargetWithTargetedExile)
{
    const QStringList reasons = reasonsOf("Name:Test\nManaCost:2 G\nTypes:Creature Troll\nPT:4/4\n"
                                          "A:AB$ Fight | Defined$ Self | Cost$ 1 | ValidTgts$ Creature.YouDontCtrl | "
                                          "ReplaceDyingDefined$ Targeted | SorcerySpeed$ True\n");
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(",").toStdString();
}

TEST(T8137FightReplaceDyingTest, ParentTargetFightWithThisTargetedCard)
{
    const QStringList reasons =
        reasonsOf("Name:Test\nManaCost:2 G\nTypes:Instant\n"
                  "A:SP$ TargetOnly | ValidTgts$ Creature.YouCtrl | SubAbility$ DBFight\n"
                  "SVar:DBFight:DB$ Fight | Defined$ ParentTarget | ValidTgts$ Creature.OppCtrl | "
                  "ReplaceDyingDefined$ ThisTargetedCard\n");
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(",").toStdString();
}

TEST(T8137FightReplaceDyingTest, TriggeredFightUpToOneTarget)
{
    const QStringList reasons = reasonsOf(
        "Name:Test\nManaCost:X R G\nTypes:Creature Beast\nPT:2/2\n"
        "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigFight\n"
        "SVar:TrigFight:DB$ Fight | Defined$ TriggeredCardLKICopy | ValidTgts$ Creature.OppCtrl | TargetMin$ 0 | "
        "TargetMax$ 1 | ReplaceDyingDefined$ Targeted\n");
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(",").toStdString();
}

TEST(T8137FightReplaceDyingTest, OtherFormsStayManual)
{
    const QStringList reasons = reasonsOf("Name:Test\nManaCost:2 G\nTypes:Creature Troll\nPT:4/4\n"
                                          "A:AB$ Fight | Defined$ Self | Cost$ 1 | ValidTgts$ Creature | "
                                          "ReplaceDyingDefined$ Self\n");
    EXPECT_TRUE(reasons.contains(QStringLiteral("param:Fight.ReplaceDyingDefined"))) << reasons.join(",").toStdString();
}
