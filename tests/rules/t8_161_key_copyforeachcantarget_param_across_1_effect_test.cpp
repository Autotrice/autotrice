// CopySpellAbility CopyForEachCanTarget$: one copy of the triggering spell per other legal target
// (effects/copy_spell.cpp). Made-up cards in the shape of Ink-Treader Nephilim and Zada, Hedron Grinder.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList reasonsOf(const QString &copyLink)
{
    const CardFace face =
        CardScript::parse("Name:T\nManaCost:R\nTypes:Creature Goblin\nPT:3/3\n"
                          "T:Mode$ SpellCast | ValidCard$ Instant,Sorcery | ValidActivatingPlayer$ You | "
                          "IsSingleTarget$ True | TargetsValid$ Card.Self | Execute$ TrigCopy | "
                          "TriggerZones$ Battlefield\n"
                          "SVar:TrigCopy:" +
                          copyLink + "\n")
            .faces.value(0);
    const FaceSupport s = checkSupport(face);
    return s.abilities.isEmpty() ? QStringList() : s.abilities.value(0).reasons;
}

bool mentions(const QStringList &reasons, const QString &needle)
{
    for (const QString &r : reasons) {
        if (r.contains(needle)) {
            return true;
        }
    }
    return false;
}
} // namespace

TEST(CopyForEachCanTarget, PlainCreatureSelectorsAreRead)
{
    for (const char *each : {"Creature", "Creature.YouCtrl"}) {
        const QStringList reasons = reasonsOf(
            QString(
                "DB$ CopySpellAbility | Defined$ TriggeredSpellAbility | Controller$ You | CopyForEachCanTarget$ %1")
                .arg(each));
        EXPECT_FALSE(mentions(reasons, "CopyForEachCanTarget")) << each << ": " << reasons.join(",").toStdString();
        EXPECT_TRUE(reasons.isEmpty()) << each << ": " << reasons.join(",").toStdString();
    }
}

TEST(CopyForEachCanTarget, FormsTheServerDoesNotReadStayManual)
{
    for (const char *each : {"Permanent.IsRemembered", "Permanent.inRealZoneBattlefield,Player",
                             "Creature.ControlledBy TriggeredActivator",
                             "Permanent.nonLand+OppCtrl+!ControlledBy TriggeredSpellAbilityTargetsOrController"}) {
        const QStringList reasons = reasonsOf(
            QString(
                "DB$ CopySpellAbility | Defined$ TriggeredSpellAbility | Controller$ You | CopyForEachCanTarget$ %1")
                .arg(each));
        EXPECT_FALSE(reasons.isEmpty()) << each;
    }
}

TEST(CopyForEachCanTarget, OtherLinkShapesStayManual)
{
    const QStringList amount =
        reasonsOf("DB$ CopySpellAbility | Defined$ TriggeredSpellAbility | Amount$ 2 | CopyForEachCanTarget$ Creature");
    EXPECT_TRUE(mentions(amount, "CopyForEachCanTarget"));
    const QStringList choose = reasonsOf("DB$ CopySpellAbility | Defined$ TriggeredSpellAbility | MayChooseTarget$ "
                                         "True | CopyForEachCanTarget$ Creature");
    EXPECT_TRUE(mentions(choose, "CopyForEachCanTarget"));
    const QStringList other = reasonsOf("DB$ CopySpellAbility | Defined$ Parent | CopyForEachCanTarget$ Creature");
    EXPECT_TRUE(mentions(other, "CopyForEachCanTarget"));
}
