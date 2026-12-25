// T8-374 (part 2 of 4): Effect memory, Remembered and Imprinted, RememberObjects.
// Four forms: an attack trigger's defending player, `Valid <selector>` with combat references, a Play link that
// re-remembers what it was given, and a Regenerate that remembers its targeted player. Scripts are made-up cards
// built from the real shapes; the reasons are what the coverage dump reports.

#include <QStringList>
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList reasonsOf(const QString &text)
{
    const CardScript script = CardScript::parse(QStringLiteral("Name:Test\nManaCost:1\nTypes:Creature\n") + text);
    QStringList all;
    for (const AbilitySupport &a : checkSupport(script.faces[0]).abilities) {
        all.append(a.reasons);
    }
    return all;
}
} // namespace

TEST(T8374RememberObjectsP2, TriggeredDefendingPlayerOnAttackTrigger)
{
    const QStringList reasons = reasonsOf(QStringLiteral(
        "T:Mode$ Attacks | ValidCard$ Card.Self | TriggerZones$ Battlefield | Execute$ TrigEffect\n"
        "SVar:TrigEffect:DB$ Effect | RememberObjects$ TriggeredDefendingPlayer | StaticAbilities$ CantBeCast\n"
        "SVar:CantBeCast:Mode$ CantBeCast | ValidCard$ Card | Caster$ Player.IsRemembered\n"));
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(QLatin1Char(';')).toStdString();
}

TEST(T8374RememberObjectsP2, ValidWithCombatReferences)
{
    const QStringList reasons = reasonsOf(QStringLiteral(
        "T:Mode$ Phase | Phase$ EndCombat | Execute$ TrigCounter | TriggerZones$ Battlefield\n"
        "SVar:TrigCounter:DB$ PutCounterAll | CounterType$ PARALYZATION | CounterNum$ 1 | ValidCards$ "
        "Creature.blockedBySource,Creature.blockingSource | SubAbility$ DBTap\n"
        "SVar:DBTap:DB$ TapAll | ValidCards$ Creature.blockedBySource,Creature.blockingSource | SubAbility$ DBEffect\n"
        "SVar:DBEffect:DB$ Effect | RememberObjects$ Valid Creature.blockedBySource,Creature.blockingSource | "
        "ReplacementEffects$ DontUntap | Duration$ Permanent | ForgetOnMoved$ Battlefield | ForgetCounter$ "
        "PARALYZATION\n"
        "SVar:DontUntap:Event$ Untap | ValidCard$ Card.IsRemembered | ValidStepTurnToController$ You | Layer$ "
        "CantHappen\n"));
    for (const QString &r : reasons) {
        EXPECT_FALSE(r.contains(QLatin1String("RememberObjects"))) << reasons.join(QLatin1Char(';')).toStdString();
    }
}

TEST(T8374RememberObjectsP2, PlayRemembersWhatItWasGiven)
{
    const QStringList reasons = reasonsOf(QStringLiteral(
        "T:Mode$ DamageDone | ValidSource$ Card.Self | ValidTarget$ Player | CombatDamage$ True | Execute$ "
        "TrigDigUntil | "
        "TriggerZones$ Battlefield\n"
        "SVar:TrigDigUntil:DB$ DigUntil | Defined$ TriggeredTarget | Valid$ Instant,Sorcery | FoundDestination$ Exile "
        "| "
        "RevealedDestination$ Exile | RememberFound$ True | RememberRevealed$ True | IsCurse$ True | SubAbility$ "
        "DBPlay\n"
        "SVar:DBPlay:DB$ Play | Defined$ Remembered | ValidZone$ Exile | Valid$ "
        "Instant.IsRemembered,Sorcery.IsRemembered | "
        "ValidSA$ Spell | WithoutManaCost$ True | RememberObjects$ Remembered | Optional$ True | ForgetPlayed$ True | "
        "SubAbility$ DBRest\n"
        "SVar:DBRest:DB$ ChangeZoneAll | ChangeType$ Card.IsRemembered | Origin$ Exile | Destination$ Library | "
        "LibraryPosition$ -1 | RandomOrder$ True | SubAbility$ DBCleanup\n"
        "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"));
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(QLatin1Char(';')).toStdString();
}

// The shield cannot carry a remembered player into its follow-up yet: it stays manual with its own reason.
TEST(T8374RememberObjectsP2, RegenerateRemembersTargetedPlayerStaysManual)
{
    const QStringList reasons = reasonsOf(QStringLiteral(
        "A:AB$ Regenerate | Cost$ 1 | ValidTgts$ Opponent | Defined$ Self | RegenerationAbility$ DBImmediateTrigger | "
        "RememberObjects$ TargetedPlayer | StackDescription$ SpellDescription\n"
        "SVar:DBImmediateTrigger:DB$ ImmediateTrigger | RememberObjects$ Remembered | Execute$ TrigDraw\n"
        "SVar:TrigDraw:DB$ Draw | Defined$ DelayTriggerRemembered | NumCards$ 1 | OptionalDecider$ True\n"));
    EXPECT_TRUE(reasons.contains(QStringLiteral("param:Regenerate.RememberObjects")));
}

TEST(T8374RememberObjectsP2, PlayRememberingOtherObjectsStaysManual)
{
    const QStringList reasons = reasonsOf(QStringLiteral("A:AB$ Play | Cost$ 1 | Defined$ Remembered | ValidZone$ "
                                                         "Exile | RememberObjects$ Targeted | ValidTgts$ Card\n"));
    EXPECT_TRUE(reasons.contains(QStringLiteral("param:Play.RememberObjects")));
}
