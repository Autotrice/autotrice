// t6-sel-numeric-var-b: the numeric Valid$ shapes left after the first pass: a stat compared with the chosen
// number (cmcEQChosen, powerEQChosen, toughnessEQChosen, cmcEQCount$ChosenNumber), the mana value's parity
// against the chosen even/odd quality (cmcChosenEvenOdd), and a stat against a built-in Count$ value
// (powerLTCount$CardPower). Facts are built by hand; no cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/trigger_spec.h>
#include <libcockatrice/rules/valid_selector.h>

using namespace rules;

namespace
{
CardFacts creature()
{
    CardFacts f;
    f.typesKnown = true;
    f.types = {QStringLiteral("Creature")};
    f.powerKnown = true;
    f.power = 2;
    f.toughness = 2;
    f.cmcKnown = true;
    f.cmc = 2;
    return f;
}

Match match(const char *form, const CardFacts &facts)
{
    return ValidSelector::parse(form).matches(facts);
}

bool supported(const char *form)
{
    return ValidSelector::parse(form).isSupported();
}
} // namespace

TEST(T6SelNumericVarB, ChosenNumberComparisonsNeedNoCallerX)
{
    // The chosen number is a built-in Count$ value read from the board or the event, so a caller does not have to
    // bind X for it.
    for (const char *form :
         {"Card.cmcEQChosen", "Card.powerEQChosen", "Card.toughnessEQChosen", "Card.cmcEQCount$ChosenNumber"}) {
        const ValidSelector s = ValidSelector::parse(form);
        EXPECT_TRUE(s.isSupported()) << form << " unsupported: " << s.unsupported.join(',').toStdString();
        EXPECT_EQ(s.xVar, QStringLiteral("ChosenNumber")) << form;
    }
    // A named SVar still needs a caller that evaluates it, and X still needs allowX.
    EXPECT_FALSE(supported("Card.cmcEQFoo"));
    EXPECT_FALSE(supported("Card.cmcLEX"));
    EXPECT_TRUE(ValidSelector::parse("Card.cmcLEX", {.allowX = true}).isSupported());
}

TEST(T6SelNumericVarB, ChosenNumberComparisonsMatch)
{
    CardFacts f = creature();
    EXPECT_EQ(match("Card.cmcEQChosen", f), Match::Unknown); // the chosen number is not known
    f.xValue = 2;
    EXPECT_EQ(match("Card.cmcEQChosen", f), Match::Yes);
    EXPECT_EQ(match("Card.cmcEQCount$ChosenNumber", f), Match::Yes);
    f.xValue = 3;
    EXPECT_EQ(match("Card.cmcEQChosen", f), Match::No);
    f.power = 3;
    EXPECT_EQ(match("Card.powerEQChosen", f), Match::Yes);
    EXPECT_EQ(match("Card.toughnessEQChosen", f), Match::No);
}

TEST(T6SelNumericVarB, ChosenEvenOddMatchesCmcParity)
{
    CardFacts f = creature();
    f.cmc = 4;
    EXPECT_TRUE(supported("Card.cmcChosenEvenOdd"));
    EXPECT_EQ(match("Card.cmcChosenEvenOdd", f), Match::Unknown); // nothing chosen yet
    f.chosenEvenOdd = true;
    EXPECT_EQ(match("Card.cmcChosenEvenOdd", f), Match::Yes);
    f.cmc = 3;
    EXPECT_EQ(match("Card.cmcChosenEvenOdd", f), Match::No);
    f.chosenEvenOdd = false;
    EXPECT_EQ(match("Card.cmcChosenEvenOdd", f), Match::Yes);
    f.cmcKnown = false;
    EXPECT_EQ(match("Card.cmcChosenEvenOdd", f), Match::Unknown);
}

TEST(T6SelNumericVarB, TriggerCardSelectorsReadTheSameShapes)
{
    for (const char *valid : {"Card.cmcEQChosen", "Card.cmcEQCount$ChosenNumber", "Card.cmcChosenEvenOdd"}) {
        const TriggerSpec s =
            TriggerSpec::parse(ScriptAbility::parse(QStringLiteral("Mode$ SpellCast | ValidCard$ ") +
                                                    QString::fromLatin1(valid) + QStringLiteral(" | Execute$ X")));
        EXPECT_FALSE(s.unsupported.contains(QStringLiteral("trigger-valid:") + QString::fromLatin1(valid)))
            << valid << " unsupported: " << s.unsupported.join(',').toStdString();
    }
}

TEST(T6SelNumericVarB, PowerAgainstABuiltinCountValue)
{
    CardFacts f = creature();
    f.power = 2;
    EXPECT_TRUE(supported("Card.powerLTCount$CardPower"));
    EXPECT_EQ(match("Card.powerLTCount$CardPower", f), Match::Unknown); // the source's power is not known
    f.xValue = 3;
    EXPECT_EQ(match("Card.powerLTCount$CardPower", f), Match::Yes);
    f.xValue = 2;
    EXPECT_EQ(match("Card.powerLTCount$CardPower", f), Match::No);
    f.powerKnown = false;
    EXPECT_EQ(match("Card.powerLTCount$CardPower", f), Match::Unknown);
}
