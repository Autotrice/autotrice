// Mode$ CounterAddedOnce | ValidSource$ You / Opponent filters on who put the counters.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/trigger_mode.h>
#include <libcockatrice/rules/trigger_spec.h>

using namespace rules;

namespace
{

TriggerSpec parseTrigger(const char *line)
{
    return TriggerSpec::parse(ScriptAbility::parse(QString::fromLatin1(line)));
}

bool offered(const TriggerSpec &spec, bool putterKnown, bool putterIsYou)
{
    const TriggerEventRule *rule = TriggerModeRegistry::instance().ruleFor(TriggerSpec::Event::CounterAddedOnce);
    TriggerContext context;
    context.counterType = "P1P1";
    context.sourceKnown = putterKnown;
    context.sourceIsController = putterIsYou;
    context.facts.typesKnown = true;
    context.facts.types = QStringList{"Creature"};
    context.facts.youControl = true;
    return rule && rule->matches(spec, context);
}

} // namespace

TEST(CounterAddedOnceSource, YouFilter)
{
    const TriggerSpec spec = parseTrigger(
        "Mode$ CounterAddedOnce | ValidCard$ Creature | ValidSource$ You | TriggerZones$ Battlefield | Execute$ Go");
    EXPECT_TRUE(spec.supported()) << spec.unsupported.join(", ").toStdString();
    EXPECT_TRUE(offered(spec, true, true));
    EXPECT_FALSE(offered(spec, true, false));
    EXPECT_FALSE(offered(spec, false, false));
}

TEST(CounterAddedOnceSource, OpponentFilterAndUnknownStaysManual)
{
    const TriggerSpec spec = parseTrigger(
        "Mode$ CounterAddedOnce | ValidCard$ Creature | ValidSource$ Opponent | TriggerZones$ Battlefield | Execute$ Go");
    EXPECT_TRUE(spec.supported());
    EXPECT_TRUE(offered(spec, true, false));
    EXPECT_FALSE(offered(spec, true, true));
    EXPECT_FALSE(parseTrigger("Mode$ CounterAddedOnce | ValidSource$ Card.Self | Execute$ Go | TriggerZones$ Battlefield")
                     .supported());
}
