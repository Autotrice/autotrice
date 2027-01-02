// CopySpellAbility Controller$ / RememberNewCard$ support judgement (effects/copy_spell.cpp). Made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
FaceSupport judge(const QString &line)
{
    const CardFace face = CardScript::parse("Name:T\nManaCost:U\nTypes:Instant\nA:" + line + "\n").faces.value(0);
    return checkSupport(face);
}

bool mentions(const FaceSupport &s, const QString &needle)
{
    for (const QString &r : s.abilities.value(0).reasons) {
        if (r.contains(needle)) {
            return true;
        }
    }
    return false;
}
} // namespace

TEST(CopySpellController, YouIsSupported)
{
    const FaceSupport s =
        judge("SP$ CopySpellAbility | ValidTgts$ Instant,Sorcery | TargetType$ Spell | Controller$ You");
    EXPECT_FALSE(mentions(s, "CopySpellAbility.Controller")) << s.abilities.value(0).reasons.join(",").toStdString();
}

TEST(CopySpellController, TriggeredCardControllerIsReadForATriggeredOrTargetedSpell)
{
    const FaceSupport ok =
        judge("SP$ CopySpellAbility | Defined$ TriggeredSpellAbility | Controller$ TriggeredCardController");
    EXPECT_FALSE(mentions(ok, "CopySpellAbility.Controller")) << ok.abilities.value(0).reasons.join(",").toStdString();
    // The trigger names the player, so the copied spell may be a target too.
    const CardFace watcher =
        CardScript::parse("Name:T\nManaCost:U\nTypes:Enchantment\n"
                          "T:Mode$ SpellCast | ValidCard$ Instant | TriggerZones$ Battlefield | Execute$ TrigCopy\n"
                          "SVar:TrigCopy:DB$ CopySpellAbility | ValidTgts$ Instant | TargetType$ Spell | "
                          "Controller$ TriggeredCardController\n")
            .faces.value(0);
    const FaceSupport targeted = checkSupport(watcher);
    ASSERT_EQ(targeted.abilities.size(), 1);
    EXPECT_FALSE(mentions(targeted, "CopySpellAbility.Controller"))
        << targeted.abilities.value(0).reasons.join(",").toStdString();
    const FaceSupport several =
        judge("SP$ CopySpellAbility | ValidTgts$ Instant | TargetType$ Spell | Controller$ Opponent");
    EXPECT_TRUE(mentions(several, "CopySpellAbility.Controller"));
}

TEST(CopySpellController, SharedPlayerWordsAreReadAndUnknownFormsStayManual)
{
    // The shared PlayerSpec reader names these, and the server resolves them (the target's controller, the seat to
    // your left, each other player, the triggering spell's controller).
    for (const char *who : {"TargetedController", "NextOpponentToYourLeft", "NonTriggeredCardController",
                            "TriggeredSpellAbilityController"}) {
        const FaceSupport s =
            judge(QString("SP$ CopySpellAbility | Defined$ TriggeredSpellAbility | Controller$ %1").arg(who));
        EXPECT_FALSE(mentions(s, "CopySpellAbility.Controller")) << who;
    }
    // A word the reader does not know, or one that names several players the copy doesn't plan for, stays manual.
    for (const char *who : {"Opponent", "BogusPlayer"}) {
        const FaceSupport s =
            judge(QString("SP$ CopySpellAbility | Defined$ TriggeredSpellAbility | Controller$ %1").arg(who));
        EXPECT_TRUE(mentions(s, "CopySpellAbility.Controller")) << who;
    }
    // RememberNewCard$ is read as a plain boolean; what a later link does with the copy is not covered here.
    const FaceSupport r =
        judge("SP$ CopySpellAbility | ValidTgts$ Instant | TargetType$ Spell | RememberNewCard$ True");
    EXPECT_FALSE(mentions(r, "CopySpellAbility.RememberNewCard"))
        << r.abilities.value(0).reasons.join(",").toStdString();
    const FaceSupport odd = judge("SP$ CopySpellAbility | ValidTgts$ Instant | TargetType$ Spell | RememberNewCard$ X");
    EXPECT_TRUE(mentions(odd, "CopySpellAbility.RememberNewCard"))
        << odd.abilities.value(0).reasons.join(",").toStdString();
}

TEST(CopySpellController, TargetedPlayerControllerKeepsPlayerValidTgtsSupported)
{
    for (const char *line : {"SP$ CopySpellAbility | ValidTgts$ Player | Controller$ TargetedPlayer",
                             "SP$ CopySpellAbility | ValidTgts$ Opponent | Controller$ Targeted"}) {
        const FaceSupport s = judge(QLatin1String(line));
        ASSERT_EQ(s.abilities.size(), 1) << line;
        EXPECT_TRUE(s.abilities.value(0).reasons.isEmpty())
            << line << " -> " << s.abilities.value(0).reasons.join(",").toStdString();
    }
}
