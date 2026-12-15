// A1: PutCounter/RemoveCounter with no ValidTgts$ (missing Defined$, Targeted, Remembered).
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
bool supported(const char *ability, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") + QString::fromLatin1(ability) +
                         QLatin1Char('\n') + QString::fromLatin1(extra);
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.abilities.size() == 1 && s.abilities[0].supported;
}
// An ETB-style chain: the first link names what the second one reads.
bool supportedChain(const char *abilities)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\n") + QString::fromLatin1(abilities);
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    for (const auto &a : s.abilities) {
        if (!a.supported) {
            return false;
        }
    }
    return !s.abilities.isEmpty();
}
} // namespace

TEST(TargetsNoneCoreSpecTest, CounterWithNeitherDefinedNorTargetActsOnItself)
{
    EXPECT_TRUE(supported("PutCounter | CounterType$ P1P1 | CounterNum$ 1"));
    EXPECT_TRUE(supported("RemoveCounter | CounterType$ P1P1 | CounterNum$ 1"));
}

TEST(TargetsNoneCoreSpecTest, MoveCounterWithoutSubjectStaysManual)
{
    EXPECT_FALSE(supported("MoveCounter | CounterType$ P1P1 | CounterNum$ 1"));
}

TEST(TargetsNoneCoreSpecTest, CounterDefinedSelfStillWorks)
{
    EXPECT_TRUE(supported("PutCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ 1"));
}

TEST(TargetsNoneCoreSpecTest, CounterDefinedRememberedNeedsAProducer)
{
    EXPECT_FALSE(supported("PutCounter | Defined$ Remembered | CounterType$ P1P1 | CounterNum$ 1"));
    EXPECT_FALSE(supported("RemoveCounter | Defined$ Targeted | CounterType$ P1P1 | CounterNum$ 1"));
}

TEST(TargetsNoneCoreSpecTest, CounterDefinedTargetedCarriesAnEarlierTarget)
{
    EXPECT_TRUE(supportedChain("A:SP$ Pump | ValidTgts$ Creature | NumAtt$ +1 | SubAbility$ DBPut\n"
                               "SVar:DBPut:DB$ PutCounter | Defined$ Targeted | CounterType$ P1P1 | CounterNum$ 1\n"));
    EXPECT_TRUE(
        supportedChain("A:SP$ Pump | ValidTgts$ Creature | NumAtt$ +1 | SubAbility$ DBRem\n"
                       "SVar:DBRem:DB$ RemoveCounter | Defined$ Targeted | CounterType$ P1P1 | CounterNum$ 1\n"));
}

TEST(TargetsNoneCoreSpecTest, DestroyAndDealDamageWithoutSubjectActOnTheirOwnPermanent)
{
    EXPECT_TRUE(supported("Destroy"));
    EXPECT_TRUE(supported("DealDamage | NumDmg$ 2"));
    EXPECT_TRUE(supported("DealDamage | Defined$ Self | NumDmg$ 2"));
}

TEST(TargetsNoneCoreSpecTest, DealDamageStillNeedsItsAmount)
{
    EXPECT_FALSE(supported("DealDamage"));
}

TEST(TargetsNoneCoreSpecTest, CounterWithoutSubjectStaysManual)
{
    // Counter.Defined is slice A2; ChangeZone with no subject is a pick the zone handler owns, not a Self default.
    EXPECT_FALSE(supported("Counter"));
}

TEST(TargetsNoneCoreSpecTest, CounterDefinedYouStaysManual)
{
    // `You` names a player; the server's counter arm resolves cards only, so the parser must not accept it.
    EXPECT_FALSE(supported("PutCounter | Defined$ You | CounterType$ P1P1 | CounterNum$ 1"));
    EXPECT_FALSE(supported("RemoveCounter | Defined$ You | CounterType$ P1P1 | CounterNum$ 1"));
}

TEST(TargetsNoneCoreSpecTest, MoveCounterAndPutCounterAllUnchanged)
{
    EXPECT_FALSE(supported("PutCounterAll | CounterType$ P1P1"));
}
