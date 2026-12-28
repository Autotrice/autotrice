// t8-825: PutCounter `Defined$ Convoked` (the creatures that convoked the spell). Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/defined_spec.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
AbilitySupport etbOf(const char *body)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:4 W\nTypes:Creature Elephant\nPT:4/4\nK:Convoke\n"
                                        "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | "
                                        "ValidCard$ Card.Self | Execute$ Trig\nSVar:Trig:") +
                         QString::fromLatin1(body) + QLatin1Char('\n');
    return checkSupport(CardScript::parse(text).faces.value(0)).abilities.value(0);
}
} // namespace

TEST(T8825PutCounterTest, ConvokedParsesAsItsOwnKind)
{
    EXPECT_EQ(DefinedSpec::parse(QStringLiteral("Convoked")).kind, DefinedSpec::Convoked);
}

TEST(T8825PutCounterTest, PutCounterReadsTheConvokingCreatures)
{
    const AbilitySupport support = etbOf("DB$ PutCounter | Defined$ Convoked | CounterType$ P1P1 | CounterNum$ 1");
    EXPECT_TRUE(support.supported) << support.reasons.join(",").toStdString();
}

TEST(T8825PutCounterTest, OtherApisStillRefuseConvoked)
{
    const AbilitySupport support = etbOf("DB$ Tap | Defined$ Convoked");
    EXPECT_FALSE(support.supported);
}
