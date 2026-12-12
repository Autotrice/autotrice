#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/trigger_spec.h>

using namespace rules;

namespace
{

TriggerSpec specOf(const QString &params)
{
    return TriggerSpec::parse(ScriptAbility::parse(params));
}

} // namespace

TEST(PhaseRevoltDelirium, RevoltTrueIsReadyAndFlagged)
{
    const TriggerSpec spec = specOf("Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | Revolt$ True | Execute$ X");
    EXPECT_TRUE(spec.phaseReady) << spec.unsupported.join(",").toStdString();
    EXPECT_TRUE(spec.revolt);
    EXPECT_FALSE(specOf("Mode$ Phase | Phase$ Upkeep | Execute$ X").revolt);
    EXPECT_FALSE(specOf("Mode$ Phase | Phase$ Upkeep | Revolt$ False | Execute$ X").phaseReady);
}

TEST(PhaseRevoltDelirium, DeliriumTrueBecomesTheGate)
{
    const TriggerSpec spec = specOf("Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | Delirium$ True | Execute$ X");
    EXPECT_TRUE(spec.phaseReady) << spec.unsupported.join(",").toStdString();
    EXPECT_TRUE(spec.gate.conditional);
    EXPECT_TRUE(spec.unsupported.isEmpty());
    EXPECT_FALSE(specOf("Mode$ Phase | Phase$ Upkeep | Delirium$ False | Execute$ X").phaseReady);
    EXPECT_FALSE(
        specOf("Mode$ Phase | Phase$ Upkeep | Delirium$ True | Condition$ Hellbent | Execute$ X").phaseReady);
}
