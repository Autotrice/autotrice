#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/trigger_mode.h>
#include <libcockatrice/rules/trigger_spec.h>

using namespace rules;

namespace
{

TriggerSpec specOf(const QString &params)
{
    return TriggerSpec::parse(ScriptAbility::parse(params));
}

const TriggerEventRule *phaseRule()
{
    return TriggerModeRegistry::instance().ruleFor(TriggerSpec::Event::Phase);
}

} // namespace

TEST(PhaseCount, LiteralCountIsReady)
{
    const TriggerSpec spec = specOf("Mode$ Phase | Phase$ EndCombat | PhaseCount$ 1 | ValidPlayer$ You | Execute$ X");
    EXPECT_TRUE(spec.phaseReady);
    EXPECT_EQ(spec.phaseCount, 1);
    EXPECT_FALSE(specOf("Mode$ Phase | Phase$ Upkeep | Execute$ X").phaseCount);
}

TEST(PhaseCount, ComputedOrBogusCountStaysUnsupported)
{
    for (const char *value : {"X", "0", "-1", "Count$Foo"}) {
        const TriggerSpec spec =
            specOf(QStringLiteral("Mode$ Phase | Phase$ Main1 | PhaseCount$ %1 | Execute$ X").arg(value));
        EXPECT_FALSE(spec.phaseReady) << value;
        EXPECT_TRUE(spec.unsupported.contains("trigger-param:Phase.PhaseCount")) << value;
    }
}

TEST(PhaseCount, UnknownPhaseParamsStillRefused)
{
    const TriggerSpec spec = specOf("Mode$ Phase | Phase$ Main1 | PhaseCount$ 1 | Bogus$ Yes | Execute$ X");
    EXPECT_FALSE(spec.phaseReady);
    EXPECT_TRUE(spec.unsupported.contains("trigger-param:Phase.Bogus"));
}

TEST(PhaseCount, MatchesTheNthOccurrenceOnly)
{
    const TriggerSpec second = specOf("Mode$ Phase | Phase$ BeginCombat | PhaseCount$ 2 | Execute$ X");
    ASSERT_NE(phaseRule(), nullptr);
    TriggerContext context;
    context.phase = 4;
    context.phaseCount = 1;
    EXPECT_FALSE(phaseRule()->matches(second, context));
    context.phaseCount = 2;
    EXPECT_TRUE(phaseRule()->matches(second, context));
    context.phaseCount = -1;
    EXPECT_FALSE(phaseRule()->matches(second, context)) << "unknown count never matches";
    // Without PhaseCount every occurrence matches.
    EXPECT_TRUE(phaseRule()->matches(specOf("Mode$ Phase | Phase$ BeginCombat | Execute$ X"), context));
}

TEST(PhaseCount, CombinedMainsCountTogether)
{
    const TriggerSpec second = specOf("Mode$ Phase | Phase$ Main | PhaseCount$ 2 | Execute$ X");
    ASSERT_TRUE(second.phaseReady);
    TriggerContext context;
    context.phase = 9;
    context.phaseCount = 1;
    context.mainPhaseCount = 2;
    EXPECT_TRUE(phaseRule()->matches(second, context));
    context.phase = 3;
    context.mainPhaseCount = 1;
    EXPECT_FALSE(phaseRule()->matches(second, context));
}
