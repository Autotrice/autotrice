// Ability lines below are copied from Forge scripts as test input; the cards are not copied.
// Phase `LifeTotal$ You | LifeAmount$ <op><n>` and SpellCast `ValidActivatingPlayer$ <who>.!Active`.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/trigger_mode.h>
#include <libcockatrice/rules/trigger_spec.h>

using namespace rules;

namespace
{
TriggerSpec specOf(const QString &line)
{
    return TriggerSpec::parse(ScriptAbility::parse(line));
}

const QString kPhase = QStringLiteral("Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ Battlefield | "
                                      "Execute$ TrigDo");
const QString kCast = QStringLiteral("Mode$ SpellCast | ValidCard$ Card | TriggerZones$ Battlefield | Execute$ TrigDo");
} // namespace

TEST(TriggerLifeGate, EachCompareOperatorIsReadAsAYourLifeTotalGate)
{
    for (const char *compare : {"GE40", "GT10", "LE5", "LT1", "EQ20", "NE0"}) {
        const TriggerSpec spec = specOf(kPhase + " | LifeTotal$ You | LifeAmount$ " + QLatin1String(compare));
        EXPECT_TRUE(spec.supported()) << compare;
        EXPECT_TRUE(spec.gate.conditional) << compare;
        EXPECT_TRUE(spec.gate.hasSVarCheck) << compare;
        EXPECT_EQ(spec.gate.svarName, "Count$YourLifeTotal") << compare;
        EXPECT_TRUE(spec.phaseReady) << compare;
    }
    const TriggerSpec spec = specOf(kPhase + " | LifeTotal$ You | LifeAmount$ LE5");
    EXPECT_EQ(spec.gate.svarCompare.op, ConditionCompare::LE);
    EXPECT_EQ(spec.gate.svarCompare.value, 5);
}

TEST(TriggerLifeGate, ARefusedFormKeepsATriggerParamReason)
{
    for (const char *line : {"LifeTotal$ Opponent | LifeAmount$ GE10", "LifeTotal$ You | LifeAmount$ GE10X",
                             "LifeTotal$ You | LifeAmount$ 10", "LifeTotal$ You", "LifeAmount$ GE10",
                             "LifeTotal$ TriggeredPlayer | LifeAmount$ GE10"}) {
        const TriggerSpec spec = specOf(kPhase + " | " + QLatin1String(line));
        EXPECT_FALSE(spec.supported()) << line;
        EXPECT_TRUE(spec.unsupported.contains("trigger-param:Phase.LifeTotal")) << line;
    }
    // An SVar operand is compared like a literal (automated by #1954).
    EXPECT_TRUE(specOf(kPhase + " | LifeTotal$ You | LifeAmount$ GEX").supported());
}

TEST(TriggerLifeGate, ACheckSVarOnTheSameLineIsStillJudged)
{
    const TriggerSpec both = specOf(kPhase + " | CheckSVar$ X | SVarCompare$ GE2 | LifeTotal$ You | LifeAmount$ GE40");
    EXPECT_TRUE(both.supported());
    EXPECT_TRUE(both.gate.hasSVarCheck);
    EXPECT_EQ(both.gate.svarName, "X");
    EXPECT_TRUE(both.gate.hasSecondSVarCheck);
    EXPECT_EQ(both.gate.secondSvarName, "Count$YourLifeTotal");
    EXPECT_EQ(both.gate.secondSvarCompare.value, 40);
}

TEST(TriggerLifeGate, OtherModesKeepTheirReason)
{
    // Every mode reads the life gate now (automated by #1954); a gate on another player's life stays manual.
    EXPECT_TRUE(
        specOf(QStringLiteral("Mode$ Always | LifeTotal$ You | LifeAmount$ GE40 | Execute$ TrigDo")).supported());
    EXPECT_FALSE(
        specOf(QStringLiteral("Mode$ Always | LifeTotal$ Opponent | LifeAmount$ GE40 | Execute$ TrigDo")).supported());
}

TEST(TriggerNotActiveCaster, BothWordsAreRead)
{
    const TriggerSpec any = specOf(kCast + " | ValidActivatingPlayer$ Player.!Active");
    EXPECT_TRUE(any.supported());
    EXPECT_TRUE(any.activatorNotActive);
    EXPECT_EQ(any.activator, TriggerSpec::PlayerFilter::Any);

    const TriggerSpec opponent = specOf(kCast + " | ValidActivatingPlayer$ Opponent.!Active");
    EXPECT_TRUE(opponent.supported());
    EXPECT_TRUE(opponent.activatorNotActive);
    EXPECT_EQ(opponent.activator, TriggerSpec::PlayerFilter::Opponent);
}

TEST(TriggerNotActiveCaster, OtherWordsStayManual)
{
    for (const char *who : {"You.!Active", "Player.!Activee"}) {
        const TriggerSpec spec = specOf(kCast + " | ValidActivatingPlayer$ " + QLatin1String(who));
        EXPECT_FALSE(spec.supported()) << who;
        EXPECT_FALSE(spec.activatorNotActive) << who;
    }
    EXPECT_FALSE(specOf(kCast + " | ValidActivatingPlayer$ Player").activatorNotActive);
}

TEST(TriggerNotActiveCaster, ActiveCasterIsRead)
{
    const TriggerSpec active = specOf(kCast + " | ValidActivatingPlayer$ Player.Active");
    EXPECT_TRUE(active.supported());
    EXPECT_TRUE(active.activatorActive);
    const TriggerEventRule *rule = TriggerModeRegistry::instance().ruleFor(TriggerSpec::Event::SpellCast);
    ASSERT_NE(rule, nullptr);
    TriggerContext context;
    context.turnPlayerKnown = true;
    context.casterIsTurnPlayer = true;
    EXPECT_TRUE(rule->matches(active, context));
    context.casterIsTurnPlayer = false;
    EXPECT_FALSE(rule->matches(active, context)) << "only the turn player's casts";
    context.turnPlayerKnown = false;
    EXPECT_FALSE(rule->matches(active, context)) << "no known turn player: not offered";
}

TEST(TriggerNotActiveCaster, OpponentActiveCasterIsRead)
{
    // An opponent who casts during their own turn.
    const TriggerSpec spec = specOf(kCast + " | ValidActivatingPlayer$ Opponent.Active");
    EXPECT_TRUE(spec.supported());
    EXPECT_EQ(spec.activator, TriggerSpec::PlayerFilter::Opponent);
    EXPECT_TRUE(spec.activatorActive);
    EXPECT_FALSE(spec.activatorNotActive);
    const TriggerEventRule *rule = TriggerModeRegistry::instance().ruleFor(TriggerSpec::Event::SpellCast);
    ASSERT_NE(rule, nullptr);
    TriggerContext context;
    context.turnPlayerKnown = true;
    context.casterIsController = false;
    context.casterIsTurnPlayer = true;
    EXPECT_TRUE(rule->matches(spec, context));
    context.casterIsTurnPlayer = false;
    EXPECT_FALSE(rule->matches(spec, context)) << "an opponent on someone else's turn";
    context.casterIsController = true;
    context.casterIsTurnPlayer = true;
    EXPECT_FALSE(rule->matches(spec, context)) << "you, on your own turn";
}

TEST(TriggerNotActiveCaster, EnchantedCasterIsRead)
{
    const TriggerSpec enchanted = specOf(kCast + " | ValidActivatingPlayer$ Player.EnchantedBy");
    EXPECT_TRUE(enchanted.supported());
    EXPECT_TRUE(enchanted.activatorEnchantedBy);
    const TriggerEventRule *rule = TriggerModeRegistry::instance().ruleFor(TriggerSpec::Event::SpellCast);
    ASSERT_NE(rule, nullptr);
    TriggerContext context;
    context.casterIsEnchantedPlayer = true;
    EXPECT_TRUE(rule->matches(enchanted, context));
    context.casterIsEnchantedPlayer = false;
    EXPECT_FALSE(rule->matches(enchanted, context)) << "only the player the Aura enchants";
}

TEST(TriggerNotActiveCaster, OtherCasterIsAnOpponent)
{
    const TriggerSpec other = specOf(kCast + " | ValidActivatingPlayer$ Player.Other");
    EXPECT_TRUE(other.supported());
    EXPECT_EQ(other.activator, TriggerSpec::PlayerFilter::Opponent);
}

TEST(TriggerNotActiveCaster, MatchesFromTheTurnFacts)
{
    const TriggerSpec spec = specOf(kCast + " | ValidActivatingPlayer$ Opponent.!Active");
    const TriggerEventRule *rule = TriggerModeRegistry::instance().ruleFor(TriggerSpec::Event::SpellCast);
    ASSERT_NE(rule, nullptr);
    TriggerContext context;
    context.turnPlayerKnown = true;
    context.casterIsController = false;
    context.casterIsTurnPlayer = false; // an opponent cast on someone else's turn
    EXPECT_TRUE(rule->matches(spec, context));
    context.casterIsTurnPlayer = true; // the caster has the turn
    EXPECT_FALSE(rule->matches(spec, context));
    context.casterIsTurnPlayer = false;
    context.turnPlayerKnown = false; // no active player known: not offered
    EXPECT_FALSE(rule->matches(spec, context));
    context.turnPlayerKnown = true;
    context.casterIsController = true; // the controller itself is not an opponent
    EXPECT_FALSE(rule->matches(spec, context));
}
