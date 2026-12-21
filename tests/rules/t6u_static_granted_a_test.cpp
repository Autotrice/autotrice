/**
 * @file t6u_static_granted_a_test.cpp
 * @brief u-static-granted-a: static modes, static parameters and granted-ability lines that no other slice owned.
 *
 * Each test is the shape a Forge card uses (the card is named in a comment), with made-up card names where a line
 * reads one; nothing here special-cases a card name.
 */

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
CardFace face(const char *text)
{
    return CardScript::parse(QString::fromUtf8(text)).faces.value(0);
}

const char *kHead = "Name:Test Permanent\nManaCost:2 G\nTypes:Enchantment\n";

CardFace card(const char *body)
{
    return face((QByteArray(kHead) + body).constData());
}

QString joined(const QStringList &reasons)
{
    return reasons.join(QLatin1Char(','));
}

/// The reasons of the face's first static line.
QStringList staticReasons(const CardFace &f)
{
    return checkStaticLine(f, f.statics.value(0));
}
} // namespace

// Inspirit, Flagship Vessel: a GenericChoice that takes up to one target of its own.
TEST(T6uStaticGrantedA, GenericChoiceTakesItsOwnTargetRange)
{
    const CardFace f = card("S:Mode$ Continuous | AffectedDefined$ Self | Station$ 1 | AddTrigger$ CombatTrig\n"
                            "SVar:CombatTrig:Mode$ Phase | Phase$ BeginCombat | ValidPlayer$ You | Execute$ "
                            "TrigChoose | TriggerZones$ Battlefield\n"
                            "SVar:TrigChoose:DB$ GenericChoice | ValidTgts$ Artifact.Other | TgtPrompt$ Select up "
                            "to one other target artifact | TargetMin$ 0 | TargetMax$ 1 | Choices$ "
                            "P1P1Counter,ChargeCounters | ConditionDefined$ Targeted | ConditionPresent$ Card | "
                            "Defined$ You\n"
                            "SVar:P1P1Counter:DB$ PutCounter | Defined$ Targeted | CounterType$ P1P1 | CounterNum$ "
                            "1\n"
                            "SVar:ChargeCounters:DB$ PutCounter | Defined$ Targeted | CounterType$ CHARGE | "
                            "CounterNum$ 2\n");
    const QStringList reasons = staticReasons(f);
    EXPECT_TRUE(reasons.isEmpty()) << joined(reasons).toStdString();
}

// The range is a normal target bound: several arrows are only read by the effects that act on each target.
TEST(T6uStaticGrantedA, GenericChoiceKeepsSeveralTargetsManual)
{
    const CardFace f = card("S:Mode$ Continuous | AffectedDefined$ Self | AddTrigger$ T\n"
                            "SVar:T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | Execute$ D | TriggerZones$ "
                            "Battlefield\n"
                            "SVar:D:DB$ GenericChoice | ValidTgts$ Artifact.Other | TargetMax$ 2 | Choices$ A,B | "
                            "Defined$ You\n"
                            "SVar:A:DB$ PutCounter | Defined$ Targeted | CounterType$ P1P1 | CounterNum$ 1\n"
                            "SVar:B:DB$ PutCounter | Defined$ Targeted | CounterType$ CHARGE | CounterNum$ 1\n");
    EXPECT_TRUE(staticReasons(f).contains(QStringLiteral("granted:targets:many")))
        << joined(staticReasons(f)).toStdString();
}

// Heliod's Punishment: the counter link and its follow-up both name the aura that granted them.
TEST(T6uStaticGrantedA, ConditionDefinedReadsTheGrantor)
{
    const CardFace f =
        card("S:Mode$ Continuous | AffectedDefined$ Enchanted | Affected$ Creature | RemoveAllAbilities$ True | "
             "AddAbility$ ABRemoveCounter | AddSVar$ DBHeliodsPunishment\n"
             "SVar:ABRemoveCounter:AB$ RemoveCounter | Cost$ T | CounterType$ TASK | CounterNum$ 1 | Defined$ "
             "OriginalHost | SubAbility$ DBHeliodsPunishment\n"
             "SVar:DBHeliodsPunishment:DB$ Destroy | Defined$ OriginalHost | ConditionDefined$ OriginalHost | "
             "ConditionPresent$ Card.counters_EQ0_TASK\n");
    // The RemoveCounter's own subject is still judged elsewhere; the condition on the grantor is not refused.
    const QStringList reasons = staticReasons(f);
    EXPECT_FALSE(reasons.contains(QStringLiteral("granted:defined:OriginalHost"))) << joined(reasons).toStdString();
}

// Shuriken: the equipment goes to the player the ability targeted, from the grantor.
TEST(T6uStaticGrantedA, GainControlNamesTheGrantor)
{
    const CardFace f = card("S:Mode$ Continuous | Affected$ Creature | AddAbility$ A\n"
                            "SVar:A:AB$ GainControl | NewController$ TargetedController | Defined$ OriginalHost | "
                            "ConditionDefined$ Self | ConditionPresent$ Ninja | ConditionCompare$ EQ0\n");
    EXPECT_TRUE(staticReasons(f).isEmpty()) << joined(staticReasons(f)).toStdString();
}

// A form the shared Defined reader can't name is still refused.
TEST(T6uStaticGrantedA, GainControlKeepsAnUnnamedSubjectManual)
{
    const CardFace f = card("S:Mode$ Continuous | Affected$ Creature | AddAbility$ A\n"
                            "SVar:A:AB$ GainControl | NewController$ You | Defined$ Valid Creature\n");
    EXPECT_TRUE(staticReasons(f).contains(QStringLiteral("granted:defined:Valid Creature")))
        << joined(staticReasons(f)).toStdString();
}

// Noble Heritage: inside RepeatEach over the players, ChooseCard is done by the iteration's player.
TEST(T6uStaticGrantedA, RepeatEachChooseCardReadsTheIterationPlayer)
{
    const CardFace f = card("S:Mode$ Continuous | Affected$ Creature | AddAbility$ A\n"
                            "SVar:A:AB$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ C\n"
                            "SVar:C:DB$ ChooseCard | Defined$ RememberedPlayer | Amount$ 1 | MinAmount$ 0 | "
                            "Choices$ Creature | RememberChosen$ True\n");
    const QStringList reasons = staticReasons(f);
    EXPECT_FALSE(reasons.contains(QStringLiteral("repeat:ChooseCard.Defined"))) << joined(reasons).toStdString();
}
