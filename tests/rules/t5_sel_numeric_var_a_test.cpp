// t5a-sel-numeric-var-a: cmc/power/toughness compared to X/Y/Z.
// The parser already reads a stat test against an SVar behind allowX / allowY / allowNamedVar; these tests pin the
// SVar scope (parseWithSVars) and the callers that now pass it instead of parsing without X.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/valid_selector.h>

using namespace rules;

namespace
{
bool supported(const char *line, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\n") + QString::fromLatin1(line) +
                         QLatin1Char('\n') + QString::fromLatin1(extra);
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.abilities.size() == 1 && s.abilities[0].supported;
}

QStringList reasonsOf(const char *line, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\n") + QString::fromLatin1(line) +
                         QLatin1Char('\n') + QString::fromLatin1(extra);
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.abilities.isEmpty() ? s.vetoReasons : s.abilities[0].reasons;
}

const QMap<QString, QString> kSvars = {
    {QStringLiteral("X"), QStringLiteral("Count$ChosenNumber")},
    {QStringLiteral("Y"), QStringLiteral("Count$ChosenNumber")},
    {QStringLiteral("Foo"), QStringLiteral("Count$ChosenNumber")},
};
} // namespace

TEST(T5SelNumericVarA, ParseWithSVarsReadsTheNamedValue)
{
    // X, Y and a named SVar each need their own flag; parseWithSVars passes all three and the SVar scope.
    const ValidSelector x = ValidSelector::parseWithSVars(QStringLiteral("Creature.cmcEQX"), &kSvars);
    EXPECT_TRUE(x.isSupported());
    EXPECT_TRUE(x.usesX());
    EXPECT_EQ(x.xVar, QStringLiteral("X"));
    const ValidSelector y = ValidSelector::parseWithSVars(QStringLiteral("Creature.powerLTY"), &kSvars);
    EXPECT_TRUE(y.isSupported());
    EXPECT_EQ(y.xVar, QStringLiteral("Y"));
    const ValidSelector named = ValidSelector::parseWithSVars(QStringLiteral("Creature.toughnessLEFoo"), &kSvars);
    EXPECT_TRUE(named.isSupported());
    EXPECT_EQ(named.xVar, QStringLiteral("Foo"));
    // A negated test binds the same value as the plain form.
    EXPECT_TRUE(ValidSelector::parseWithSVars(QStringLiteral("Creature.!cmcLEX"), &kSvars).isSupported());
}

TEST(T5SelNumericVarA, ParseWithSVarsKeepsUnreadableValuesUnsupported)
{
    const ValidSelector noScope = ValidSelector::parseWithSVars(QStringLiteral("Creature.cmcEQX"), nullptr);
    EXPECT_FALSE(noScope.isSupported());
    EXPECT_TRUE(noScope.unsupported.contains(QStringLiteral("cmcEQX")));
    EXPECT_EQ(ValidSelector::parseWithSVars(QStringLiteral("Creature.cmcEQX"), nullptr).unsupported,
              ValidSelector::unsupportedWithSVars(QStringLiteral("Creature.cmcEQX"), nullptr));
    // A named SVar the scope does not hold stays unsupported, even when X is there.
    EXPECT_FALSE(ValidSelector::parseWithSVars(QStringLiteral("Creature.cmcLEBar"), &kSvars).isSupported());
    // A value the count parser cannot read is not a scope either.
    const QMap<QString, QString> unreadable = {{QStringLiteral("X"), QStringLiteral("Nonsense$Unreadable")}};
    EXPECT_FALSE(ValidSelector::parseWithSVars(QStringLiteral("Creature.cmcEQX"), &unreadable).isSupported());
}

TEST(T5SelNumericVarA, BoundValueMatches)
{
    ValidSelector s = ValidSelector::parseWithSVars(QStringLiteral("Creature.cmcEQX"), &kSvars);
    ASSERT_TRUE(s.isSupported());
    CardFacts f;
    f.typesKnown = true;
    f.types = {QStringLiteral("Creature")};
    f.cmcKnown = true;
    f.cmc = 3;
    // The resolve binds the SVar's value; without it an X test is Unknown, never a wrong answer.
    EXPECT_EQ(s.matches(f), Match::Unknown);
    s.bindX(3);
    EXPECT_EQ(s.matches(f), Match::Yes);
    s.bindX(2);
    EXPECT_EQ(s.matches(f), Match::No);
}

TEST(T5SelNumericVarA, DiscardValidReadsTheSVarScope)
{
    const char *discard = "A:SP$ Discard | ValidTgts$ Player | NumCards$ 1 | DiscardValid$ Card.nonLand+cmcEQX | "
                          "Mode$ TgtChoose";
    EXPECT_TRUE(supported(discard, "SVar:X:Count$ChosenNumber"));
    EXPECT_FALSE(supported(discard));
    EXPECT_TRUE(reasonsOf(discard).contains(QStringLiteral("valid:cmcEQX")));
}

TEST(T5SelNumericVarA, SacValidReadsTheSVarScope)
{
    const char *sacrifice = "A:SP$ Sacrifice | ValidTgts$ Opponent | SacValid$ Creature.cmcEQX";
    EXPECT_TRUE(supported(sacrifice, "SVar:X:Count$ChosenNumber"));
    EXPECT_FALSE(supported(sacrifice));
    EXPECT_TRUE(reasonsOf(sacrifice).contains(QStringLiteral("valid:cmcEQX")));
}

TEST(T5SelNumericVarA, GroupValidCardsStaysManualWithoutABinding)
{
    // #2390 made PumpAll (and TapAll / UntapAll / DamageAll / PutCounterAll) bind the selector's SVar at resolve, so
    // it now accepts the filter. ProtectionAll still parses its selector without X and never binds it, so an
    // SVar-valued filter there is still reported manual even when the SVar is readable.
    const char *pump = "A:SP$ PumpAll | ValidCards$ Creature.YouCtrl+powerLTX | NumAtt$ +1";
    EXPECT_TRUE(supported(pump, "SVar:X:Count$ChosenNumber"));
    const char *protection = "A:SP$ ProtectionAll | ValidCards$ Creature.YouCtrl+powerLTX | Gains$ red";
    EXPECT_FALSE(supported(protection, "SVar:X:Count$ChosenNumber"));
    EXPECT_TRUE(reasonsOf(protection, "SVar:X:Count$ChosenNumber").contains(QStringLiteral("valid:powerLTX")));
}

TEST(T5SelNumericVarA, DestroyAllReadsTheSVarScope)
{
    // DestroyAll does bind the selector's SVar at resolve, so it accepts the same filter.
    const char *destroy = "A:SP$ DestroyAll | ValidCards$ Creature.cmcEQX";
    EXPECT_TRUE(supported(destroy, "SVar:X:Count$ChosenNumber"));
    EXPECT_FALSE(supported(destroy));
    EXPECT_TRUE(reasonsOf(destroy).contains(QStringLiteral("valid:cmcEQX")));
}

TEST(T5SelNumericVarA, TotalPowerAndToughnessCompares)
{
    // `totalPT_EQX` is power plus toughness, not a stat the parser used to know (Wild Pair).
    ValidSelector s = ValidSelector::parseWithSVars(QStringLiteral("Creature.totalPT_EQX"), &kSvars);
    ASSERT_TRUE(s.isSupported());
    CardFacts f;
    f.typesKnown = true;
    f.types = {QStringLiteral("Creature")};
    f.powerKnown = true;
    f.power = 2;
    f.toughness = 3;
    s.bindX(5);
    EXPECT_EQ(s.matches(f), Match::Yes);
    s.bindX(4);
    EXPECT_EQ(s.matches(f), Match::No);
    // Without a known P/T the answer is Unknown, never No.
    CardFacts unknown;
    unknown.typesKnown = true;
    unknown.types = {QStringLiteral("Creature")};
    s.bindX(5);
    EXPECT_EQ(s.matches(unknown), Match::Unknown);
}
