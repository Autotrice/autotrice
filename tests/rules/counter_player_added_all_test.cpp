// Mode$ CounterPlayerAddedAll parses onto the CounterAddedOnce event. Made-up cards in Forge's syntax.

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

bool offered(const TriggerSpec &spec, bool putterKnown, bool putterIsYou, bool creature, const QString &kind, bool isSource = false)
{
    const TriggerEventRule *rule = TriggerModeRegistry::instance().ruleFor(TriggerSpec::Event::CounterAddedOnce);
    TriggerContext context;
    context.counterType = kind;
    context.sourceKnown = putterKnown;
    context.sourceIsController = putterIsYou;
    context.facts.typesKnown = true;
    context.facts.types = creature ? QStringList{"Creature"} : QStringList{"Artifact"};
    context.facts.youControl = true;
    context.facts.isSource = isSource;
    return rule && rule->matches(spec, context);
}

} // namespace

TEST(CounterPlayerAddedAll, YouPutCountersOnPermanentOrPlayer)
{
    const TriggerSpec spec = parseTrigger(
        "Mode$ CounterPlayerAddedAll | ValidObject$ Permanent.inRealZoneBattlefield,Player | TriggerZones$ "
        "Battlefield | ValidSource$ You | Execute$ TrigDamage | TriggerDescription$ x");
    EXPECT_TRUE(spec.supported()) << spec.unsupported.join(", ").toStdString();
    EXPECT_TRUE(spec.matches(TriggerSpec::Event::CounterAddedOnce));
    EXPECT_TRUE(offered(spec, true, true, true, "+1/+1"));
    EXPECT_FALSE(offered(spec, true, false, true, "+1/+1")) << "an opponent put them on";
    EXPECT_FALSE(offered(spec, false, false, true, "+1/+1")) << "unknown putter never offers";
}

TEST(CounterPlayerAddedAll, SelfOnlyAndCounterType)
{
    const TriggerSpec spec = parseTrigger(
        "Mode$ CounterPlayerAddedAll | ValidObject$ Card.Self+inRealZoneBattlefield | ValidSource$ You | "
        "CounterType$ P1P1 | TriggerZones$ Battlefield | Execute$ Go");
    EXPECT_TRUE(spec.supported()) << spec.unsupported.join(", ").toStdString();
    EXPECT_TRUE(spec.selfOnly);
    EXPECT_TRUE(offered(spec, true, true, true, "+1/+1", true));
    EXPECT_FALSE(offered(spec, true, true, true, "loyalty", true));
}

TEST(CounterPlayerAddedAll, BattlefieldQualifierBesideOtherQualifiers)
{
    for (const char *valid : {"Permanent.inRealZoneBattlefield+YouCtrl", "Permanent.YouCtrl+inRealZoneBattlefield"}) {
        const QByteArray line = QByteArray("Mode$ CounterPlayerAddedAll | ValidObject$ ") + valid +
                                " | ValidSource$ You | TriggerZones$ Battlefield | Execute$ Go";
        const TriggerSpec spec = parseTrigger(line.constData());
        EXPECT_TRUE(spec.supported()) << valid << ": " << spec.unsupported.join(", ").toStdString();
        EXPECT_TRUE(spec.matches(TriggerSpec::Event::CounterAddedOnce));
    }
}

TEST(CounterPlayerAddedAll, OpponentSourceFilter)
{
    const TriggerSpec spec = parseTrigger(
        "Mode$ CounterPlayerAddedAll | ValidSource$ Opponent | ValidObject$ Creature.inRealZoneBattlefield | "
        "TriggerZones$ Battlefield | Execute$ Go");
    EXPECT_TRUE(spec.supported()) << spec.unsupported.join(", ").toStdString();
    EXPECT_TRUE(offered(spec, true, false, true, "+1/+1"));
    EXPECT_FALSE(offered(spec, true, true, true, "+1/+1"));
    EXPECT_FALSE(offered(spec, true, false, false, "+1/+1")) << "not a creature";
}

TEST(CounterPlayerAddedAll, UnmodelledShapesStayManual)
{
    EXPECT_FALSE(parseTrigger("Mode$ CounterPlayerAddedAll | ValidSource$ Opponent | ValidObjectToSource$ "
                              "Creature.YouCtrl | Execute$ Go | TriggerZones$ Battlefield")
                     .supported());
    EXPECT_FALSE(parseTrigger("Mode$ CounterPlayerAddedAll | ValidObject$ Player | ValidSource$ You | "
                              "Execute$ Go | TriggerZones$ Battlefield")
                     .supported())
        << "players only: counters on players are not tracked";
}
