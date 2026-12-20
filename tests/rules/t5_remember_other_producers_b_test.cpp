// t5a-remember-other-producers-b: the remaining Remember*/Forget*/Imprint* keys on other APIs. Each producer is read
// by the next link of the same resolve (Count$RememberedNumber, Defined$ Remembered, Remembered$Amount).
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
AbilitySupport abilitySupport(const char *ability, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") + QString::fromLatin1(ability) +
                         QLatin1Char('\n') + QString::fromLatin1(extra);
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.abilities.isEmpty() ? AbilitySupport() : s.abilities[0];
}

bool supported(const char *ability, const char *extra = "")
{
    return abilitySupport(ability, extra).supported;
}

QStringList reasons(const char *ability, const char *extra = "")
{
    return abilitySupport(ability, extra).reasons;
}
} // namespace

TEST(T5RememberOtherProducersB, ExchangeLifeRemembersTheDifference)
{
    EXPECT_TRUE(supported("ExchangeLife | ValidTgts$ Player | TargetMin$ 2 | TargetMax$ 2 | RememberDifference$ True"));
    EXPECT_TRUE(supported("ExchangeLife | ValidTgts$ Player | TargetMin$ 2 | TargetMax$ 2 | RememberDifference$ True | "
                          "SubAbility$ DBDraw",
                          "SVar:DBDraw:DB$ Draw | NumCards$ X\nSVar:X:Count$RememberedNumber"));
    // Anything but a flag is not read.
    EXPECT_FALSE(
        supported("ExchangeLife | ValidTgts$ Player | TargetMin$ 2 | TargetMax$ 2 | RememberDifference$ Maybe"));
    EXPECT_TRUE(reasons("ExchangeLife | ValidTgts$ Player | TargetMin$ 2 | TargetMax$ 2 | RememberDifference$ Maybe")
                    .contains(QStringLiteral("param:ExchangeLife.RememberDifference")));
}

TEST(T5RememberOtherProducersB, ExchangeLifeRemembersTheCastersOwnLoss)
{
    EXPECT_TRUE(supported("ExchangeLife | ValidTgts$ Opponent | RememberOwnLoss$ True | SubAbility$ DBDraw",
                          "SVar:DBDraw:DB$ Draw | NumCards$ X\nSVar:X:Count$RememberedNumber"));
    // One remembered number: both flags together would overwrite each other.
    EXPECT_FALSE(supported("ExchangeLife | ValidTgts$ Opponent | RememberDifference$ True | RememberOwnLoss$ True"));
}

TEST(T5RememberOtherProducersB, GoadRemembersTheGoadedPermanents)
{
    EXPECT_TRUE(supported("Goad | ValidTgts$ Creature | RememberGoaded$ True"));
    EXPECT_TRUE(supported("Goad | ValidTgts$ Creature | RememberGoaded$ True | SubAbility$ DBPut",
                          "SVar:DBPut:DB$ PutCounter | Defined$ Remembered | CounterType$ P1P1 | CounterNum$ 1"));
    EXPECT_FALSE(supported("Goad | ValidTgts$ Creature | RememberGoaded$ Maybe"));
    EXPECT_TRUE(reasons("Goad | ValidTgts$ Creature | RememberGoaded$ Maybe")
                    .contains(QStringLiteral("param:Goad.RememberGoaded")));
}

TEST(T5RememberOtherProducersB, PutCounterAllRemembersWhatItPut)
{
    EXPECT_TRUE(supported("PutCounterAll | ValidCards$ Creature.YouCtrl | CounterType$ P1P1 | CounterNum$ 1 | "
                          "RememberPut$ True"));
    EXPECT_TRUE(supported("PutCounterAll | ValidCards$ Creature.YouCtrl | CounterType$ P1P1 | CounterNum$ 1 | "
                          "RememberPut$ True | SubAbility$ DBGoad",
                          "SVar:DBGoad:DB$ Goad | Defined$ Remembered"));
    EXPECT_FALSE(supported("PutCounterAll | ValidCards$ Creature.YouCtrl | CounterType$ P1P1 | CounterNum$ 1 | "
                           "RememberPut$ Maybe"));
    EXPECT_TRUE(reasons("PutCounterAll | ValidCards$ Creature.YouCtrl | CounterType$ P1P1 | CounterNum$ 1 | "
                        "RememberPut$ Maybe")
                    .contains(QStringLiteral("param:PutCounterAll.RememberPut")));
}

TEST(T5RememberOtherProducersB, AddOrRemoveCounterRemembersTheCardsItTookFrom)
{
    EXPECT_TRUE(supported("AddOrRemoveCounter | Defined$ Self | CounterType$ CHARGE | CounterNum$ 1 | "
                          "RememberRemovedCards$ True"));
    EXPECT_TRUE(supported("AddOrRemoveCounter | Defined$ Self | CounterType$ CHARGE | CounterNum$ 1 | "
                          "RememberRemovedCards$ True | SubAbility$ DBImm",
                          "SVar:DBImm:DB$ ImmediateTrigger | ConditionDefined$ Remembered | ConditionPresent$ "
                          "Card.Self | ConditionCompare$ GE1 | Execute$ DBPump\nSVar:DBPump:DB$ Pump | Defined$ Self"));
    EXPECT_FALSE(supported("AddOrRemoveCounter | Defined$ Self | CounterType$ CHARGE | CounterNum$ 1 | "
                           "RememberRemovedCards$ Maybe"));
    EXPECT_TRUE(reasons("AddOrRemoveCounter | Defined$ Self | CounterType$ CHARGE | CounterNum$ 1 | "
                        "RememberRemovedCards$ Maybe")
                    .contains(QStringLiteral("param:AddOrRemoveCounter.RememberRemovedCards")));
}

TEST(T5RememberOtherProducersB, ImmediateTriggerCarriesAnSVarAmount)
{
    // The number an SVar holds rides into the reflexive trigger, whose chain reads it as TriggerRememberAmount.
    EXPECT_TRUE(supported("ImmediateTrigger | Execute$ TrigDraw | RememberSVarAmount$ X",
                          "SVar:X:Count$ValidGraveyard Creature\n"
                          "SVar:TrigDraw:DB$ Draw | NumCards$ Y\nSVar:Y:Count$TriggerRememberAmount"));
    // A name the server can't count is not read.
    EXPECT_FALSE(supported("ImmediateTrigger | Execute$ TrigDraw | RememberSVarAmount$ NoSuchSVar",
                           "SVar:TrigDraw:DB$ Draw | NumCards$ 1"));
    EXPECT_TRUE(reasons("ImmediateTrigger | Execute$ TrigDraw | RememberSVarAmount$ NoSuchSVar",
                        "SVar:TrigDraw:DB$ Draw | NumCards$ 1")
                    .contains(QStringLiteral("param:ImmediateTrigger.RememberSVarAmount")));
    // One carried number: TriggerAmount$ and RememberSVarAmount$ together are not read.
    EXPECT_FALSE(supported("ImmediateTrigger | Execute$ TrigDraw | TriggerAmount$ 1 | RememberSVarAmount$ X",
                           "SVar:X:Count$ValidGraveyard Creature\nSVar:TrigDraw:DB$ Draw | NumCards$ 1"));
    // RememberSVarAmount$ is a remembered number only: TriggerCount$Amount still needs TriggerAmount$.
    EXPECT_FALSE(supported("ImmediateTrigger | Execute$ TrigDraw | RememberSVarAmount$ X",
                           "SVar:X:Count$ValidGraveyard Creature\n"
                           "SVar:TrigDraw:DB$ Draw | NumCards$ Y\nSVar:Y:TriggerCount$Amount"));
}

TEST(T5RememberOtherProducersB, SurveilRemembersMovedAndKeptCards)
{
    EXPECT_TRUE(supported("Surveil | Amount$ 1 | RememberMoved$ True | SubAbility$ DBChangeZoneAll",
                          "SVar:DBChangeZoneAll:DB$ ChangeZoneAll | Origin$ Graveyard | Destination$ Hand | "
                          "ChangeType$ Card.nonCreature+nonLand+IsRemembered"));
    EXPECT_TRUE(supported("Surveil | Amount$ 2 | RememberKept$ True | SubAbility$ DBDraw",
                          "SVar:DBDraw:DB$ Draw | NumCards$ X\nSVar:X:Remembered$Amount"));
    // One card goes one way: both flags together are not a form the server reads.
    EXPECT_FALSE(supported("Surveil | Amount$ 1 | RememberMoved$ True | RememberKept$ True"));
    EXPECT_FALSE(supported("Surveil | Amount$ 1 | RememberKept$ Maybe"));
    EXPECT_TRUE(
        reasons("Surveil | Amount$ 1 | RememberKept$ Maybe").contains(QStringLiteral("param:Surveil.RememberKept")));
}
