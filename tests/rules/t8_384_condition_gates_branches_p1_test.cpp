// t8-384 Condition gates: branches (part 1). A Branch that reads the cards an earlier link remembered (Hallowed
// Respite, Celestial Reunion, Unexpected Conversion, Caves of Chaos Adventurer) is measured when its first step is
// reached, from the set the plan hands the guard, so it no longer raises branch:after-<api>.

#include <QMap>
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList reasonsOf(const QString &text)
{
    const FaceSupport support = checkSupport(CardScript::parse(text).faces[0]);
    QStringList all;
    for (const AbilitySupport &ability : support.abilities) {
        all.append(ability.reasons);
    }
    return all;
}

bool hasBranchAfter(const QStringList &reasons)
{
    for (const QString &reason : reasons) {
        if (reason.startsWith(QLatin1String("branch:after-"))) {
            return true;
        }
    }
    return false;
}

const QString kRespite = QStringLiteral(
    "Name:Test Respite\nManaCost:W U\nTypes:Sorcery\n"
    "A:SP$ ChangeZone | ValidTgts$ Creature.nonLegendary | Origin$ Battlefield | Destination$ Exile | "
    "RememberTargets$ True | SubAbility$ DBReturn\n"
    "SVar:DBReturn:DB$ ChangeZone | Defined$ Remembered | Origin$ All | Destination$ Battlefield | SubAbility$ "
    "DBBranch\n"
    "SVar:DBBranch:DB$ Branch | BranchConditionSVar$ X | TrueSubAbility$ PutCounter | FalseSubAbility$ Tap\n"
    "SVar:PutCounter:DB$ PutCounter | Defined$ Remembered | CounterType$ P1P1 | CounterNum$ 1 | SubAbility$ DBCleanup\n"
    "SVar:Tap:DB$ Tap | Defined$ Remembered | SubAbility$ DBCleanup\n"
    "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
    "SVar:X:Remembered$Valid Creature.YouCtrl\n");
} // namespace

TEST(T8_384ConditionGatesBranchesP1, BranchOnRememberedCardsAfterAMoveIsNotRefusedForTheEarlierLink)
{
    EXPECT_FALSE(hasBranchAfter(reasonsOf(kRespite))) << reasonsOf(kRespite).join(' ').toStdString();
}

TEST(T8_384ConditionGatesBranchesP1, BranchOnARememberedSizeAfterADrawAndAMove)
{
    const QString text = QStringLiteral(
        "Name:Test Conversion\nManaCost:2 U\nTypes:Sorcery\n"
        "A:SP$ Draw | NumCards$ 2 | SubAbility$ DBExile\n"
        "SVar:DBExile:DB$ ChangeZone | Origin$ Hand | Destination$ Exile | Hidden$ True | ChangeType$ Instant,Sorcery "
        "| RememberChanged$ True | SubAbility$ DBBranch\n"
        "SVar:DBBranch:DB$ Branch | BranchConditionSVar$ X | TrueSubAbility$ Gain\n"
        "SVar:Gain:DB$ GainLife | LifeAmount$ 1 | SubAbility$ DBCleanup\n"
        "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
        "SVar:X:Count$RememberedSize\n");
    EXPECT_FALSE(hasBranchAfter(reasonsOf(text))) << "R:" << reasonsOf(text).join(' ').toStdString();
}

TEST(T8_384ConditionGatesBranchesP1, BranchOnARememberedSetStillRefusesWhenNothingPlansIt)
{
    // No earlier link remembers anything the plan can hand over: the count is not readable.
    const QString text = QStringLiteral("Name:Test Nothing\nManaCost:2 U\nTypes:Sorcery\n"
                                        "A:SP$ Draw | NumCards$ 2 | SubAbility$ DBBranch\n"
                                        "SVar:DBBranch:DB$ Branch | BranchConditionSVar$ X | TrueSubAbility$ Gain\n"
                                        "SVar:Gain:DB$ GainLife | LifeAmount$ 1\n"
                                        "SVar:X:Count$RememberedSize\n");
    EXPECT_TRUE(hasBranchAfter(reasonsOf(text)));
}

TEST(T8_384ConditionGatesBranchesP1, CelestialReunionStaysManualForItsChosenTypeAndLibraryMoves)
{
    const QString text = QStringLiteral(
        "Name:Test Reunion\nManaCost:X G\nTypes:Sorcery\n"
        "A:SP$ ChangeZone | Origin$ Library | Destination$ Library | ChangeType$ Creature.cmcLEX | ChangeNum$ 1 | "
        "NoShuffle$ True | RememberChanged$ True | SubAbility$ DBBranch\n"
        "SVar:DBBranch:DB$ Branch | BranchConditionSVar$ Y | TrueSubAbility$ DBChangeZoneAll1 | FalseSubAbility$ "
        "DBChangeZoneAll2\n"
        "SVar:DBChangeZoneAll1:DB$ ChangeZone | Defined$ Remembered | Origin$ Library | Destination$ Battlefield | "
        "SubAbility$ DBShuffle\n"
        "SVar:DBChangeZoneAll2:DB$ ChangeZone | Defined$ Remembered | Origin$ Library | Destination$ Hand | "
        "SubAbility$ "
        "DBShuffle\n"
        "SVar:DBShuffle:DB$ Shuffle | SubAbility$ DBCleanup\n"
        "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
        "SVar:X:Count$xPaid\nSVar:Y:Remembered$Valid Card.ChosenType\n");
    EXPECT_TRUE(hasBranchAfter(reasonsOf(text)));
}

TEST(T8_384ConditionGatesBranchesP1, CavesOfChaosShape)
{
    const QString text = QStringLiteral(
        "Name:Test Caves\nManaCost:3 R\nTypes:Creature Human\nPT:5/3\n"
        "T:Mode$ Attacks | ValidCard$ Card.Self | Execute$ TrigExile | TriggerDescription$ x\n"
        "SVar:TrigExile:DB$ Dig | Defined$ You | DigNum$ 1 | ChangeNum$ All | DestinationZone$ Exile | "
        "RememberChanged$ True | SubAbility$ DBBranch\n"
        "SVar:DBBranch:DB$ Branch | BranchConditionSVar$ X | TrueSubAbility$ DBEffect2 | FalseSubAbility$ DBEffect | "
        "SubAbility$ DBCleanup\n"
        "SVar:DBEffect2:DB$ Effect | StaticAbilities$ STPlay2 | RememberObjects$ Remembered | ForgetOnMoved$ Exile\n"
        "SVar:STPlay2:Mode$ Continuous | MayPlay$ True | MayPlayWithoutManaCost$ True | Affected$ Card.IsRemembered | "
        "AffectedZone$ Exile | Description$ x\n"
        "SVar:DBEffect:DB$ Effect | StaticAbilities$ STPlay | RememberObjects$ Remembered | ForgetOnMoved$ Exile\n"
        "SVar:STPlay:Mode$ Continuous | MayPlay$ True | Affected$ Card.IsRemembered | AffectedZone$ Exile | "
        "Description$ x\n"
        "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\nSVar:X:DungeonsCompleted$Amount\n");
    EXPECT_FALSE(hasBranchAfter(reasonsOf(text))) << "R:" << reasonsOf(text).join(' ').toStdString();
}
