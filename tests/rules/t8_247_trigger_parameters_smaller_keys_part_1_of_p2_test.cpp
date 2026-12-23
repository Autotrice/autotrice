// t8-247: trigger parameters, smaller keys (part 2 of 5): the Phase mode reads Forge's own step names, the
// Sacrificed mode accepts Forge's inert Origin$/Destination$ boilerplate, and the RolledDie and LifeLost modes read
// the smaller keys their events carry (Number$ and LifeAmount$). Scripts are made-up cards in Forge syntax; no card
// names are branched on.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/trigger_mode.h>
#include <libcockatrice/rules/trigger_spec.h>

using namespace rules;

namespace
{

TriggerSpec parseTrigger(const char *line)
{
    return TriggerSpec::parse(ScriptAbility::parse(QString::fromUtf8(line)));
}

bool hasModeReason(const TriggerSpec &spec, const QString &key)
{
    return spec.unsupported.contains(QStringLiteral("trigger-param:") + spec.mode + QLatin1Char('.') + key);
}

QString joined(const QStringList &reasons)
{
    return reasons.join(QLatin1Char(','));
}

const TriggerEventRule *ruleFor(TriggerSpec::Event event)
{
    return TriggerModeRegistry::instance().ruleFor(event);
}

} // namespace

// Forge writes its own step names with spaces ("Begin Combat", "End Combat", "Postcombat Main"), which the Phase mode
// reads as the same numbers as the joined spellings.
TEST(T8247TriggerParameters, PhaseReadsForgeStepNames)
{
    for (const auto &[name, number] : {std::pair{"Begin Combat", 4}, std::pair{"End Combat", 8},
                                       std::pair{"Precombat Main", 3}, std::pair{"Postcombat Main", 9}}) {
        const TriggerSpec spec =
            parseTrigger(QStringLiteral("Mode$ Phase | Phase$ %1 | Execute$ X").arg(QLatin1String(name)).toUtf8());
        EXPECT_TRUE(spec.supported()) << name << ": " << joined(spec.unsupported).toStdString();
        EXPECT_EQ(spec.eventPhases, QList<int>{number}) << name;
    }
    // The joined spellings keep working, and both name the same step.
    const TriggerSpec joined4 = parseTrigger("Mode$ Phase | Phase$ BeginCombat | Execute$ X");
    EXPECT_TRUE(joined4.supported()) << joined(joined4.unsupported).toStdString();
    EXPECT_EQ(joined4.eventPhases, QList<int>{4});

    const TriggerSpec beginCombat = parseTrigger("Mode$ Phase | Phase$ Begin Combat | Execute$ X");
    const TriggerEventRule *rule = ruleFor(TriggerSpec::Event::Phase);
    ASSERT_NE(rule, nullptr);
    TriggerContext context;
    context.phase = 4;
    EXPECT_TRUE(rule->matches(beginCombat, context));
    context.phase = 5;
    EXPECT_FALSE(rule->matches(beginCombat, context));
}

// Burdened Aerialist / Eloise, Nephalia Sleuth / The Sackville-Bagginses / Trail of Crumbs write
// `Origin$ Any | Destination$ Battlefield`, which Forge ignores: its Sacrificed trigger takes only ValidPlayer$ and
// ValidCard$. The keys are accepted and never filter the sacrifice.
TEST(T8247TriggerParameters, SacrificedOriginAndDestinationAreInert)
{
    const TriggerSpec spec = parseTrigger("Mode$ Sacrificed | ValidCard$ Creature | Origin$ Any | "
                                          "Destination$ Battlefield | Execute$ X");
    EXPECT_TRUE(spec.supported()) << joined(spec.unsupported).toStdString();
    EXPECT_TRUE(spec.originZones.isEmpty());
    EXPECT_TRUE(spec.destinationZones.isEmpty());

    const TriggerEventRule *rule = ruleFor(TriggerSpec::Event::Sacrificed);
    ASSERT_NE(rule, nullptr);
    TriggerContext context;
    context.originZone = QStringLiteral("table");
    context.destinationZone = QStringLiteral("grave"); // an ordinary sacrifice lands in the graveyard
    context.facts.typesKnown = true;
    context.facts.types = {QStringLiteral("Creature")};
    EXPECT_TRUE(rule->matches(spec, context));

    // A destination the card did not reach does not matter either: Destination$ Exile still matches this sacrifice.
    const TriggerSpec exile = parseTrigger("Mode$ Sacrificed | ValidCard$ Creature | Destination$ Exile | Execute$ X");
    EXPECT_TRUE(exile.supported()) << joined(exile.unsupported).toStdString();
    EXPECT_TRUE(rule->matches(exile, context));

    // A zone the server cannot name is boilerplate too, not a reason.
    const TriggerSpec ante = parseTrigger("Mode$ Sacrificed | ValidCard$ Creature | Origin$ Ante | Execute$ X");
    EXPECT_TRUE(ante.supported()) << joined(ante.unsupported).toStdString();

    // What the trigger does read still narrows: the card selector.
    context.facts.types = {QStringLiteral("Land")};
    EXPECT_FALSE(rule->matches(spec, context));
}

// Resolute Veggiesaur: `Number$ 3` is the third die this player rolled this turn, the ordinal the server counts.
TEST(T8247TriggerParameters, RolledDieReadsTheRollNumber)
{
    const TriggerSpec spec = parseTrigger("Mode$ RolledDie | ValidPlayer$ You | Number$ 3 | Execute$ X");
    EXPECT_TRUE(spec.supported()) << joined(spec.unsupported).toStdString();
    const TriggerEventRule *rule = ruleFor(TriggerSpec::Event::RolledDie);
    ASSERT_NE(rule, nullptr);
    TriggerContext context;
    context.subjectIsController = true;
    context.rolledResult = 4;
    context.rollNumber = 3;
    EXPECT_TRUE(rule->matches(spec, context));
    context.rollNumber = 2;
    EXPECT_FALSE(rule->matches(spec, context));
    // An uncounted roll (no history) never matches a named ordinal.
    context.rollNumber = -1;
    EXPECT_FALSE(rule->matches(spec, context));

    // A non-literal number is not a count the server can compare.
    const TriggerSpec bad = parseTrigger("Mode$ RolledDie | ValidPlayer$ You | Number$ X | Execute$ X");
    EXPECT_TRUE(hasModeReason(bad, QStringLiteral("Number"))) << joined(bad.unsupported).toStdString();
}

// Sahir, Visitor in Darkness: `LifeAmount$ EQ1` narrows a LifeLost trigger to a loss of exactly the amount.
TEST(T8247TriggerParameters, LifeLostReadsLifeAmount)
{
    const TriggerSpec spec = parseTrigger("Mode$ LifeLost | ValidPlayer$ You | LifeAmount$ EQ1 | Execute$ X");
    EXPECT_TRUE(spec.supported()) << joined(spec.unsupported).toStdString();
    const TriggerEventRule *rule = ruleFor(TriggerSpec::Event::LifeLost);
    ASSERT_NE(rule, nullptr);
    TriggerContext context;
    context.subjectIsController = true;
    context.lifeLostAmount = 1;
    EXPECT_TRUE(rule->matches(spec, context));
    context.lifeLostAmount = 3;
    EXPECT_FALSE(rule->matches(spec, context));

    // GE2 accepts two or more.
    const TriggerSpec atLeast = parseTrigger("Mode$ LifeLost | ValidPlayer$ You | LifeAmount$ GE2 | Execute$ X");
    EXPECT_TRUE(atLeast.supported()) << joined(atLeast.unsupported).toStdString();
    context.lifeLostAmount = 2;
    EXPECT_TRUE(rule->matches(atLeast, context));
    context.lifeLostAmount = 1;
    EXPECT_FALSE(rule->matches(atLeast, context));

    // A compare with an SVar operand is not a literal the event can settle.
    const TriggerSpec bad = parseTrigger("Mode$ LifeLost | ValidPlayer$ You | LifeAmount$ GTX | Execute$ X");
    EXPECT_TRUE(hasModeReason(bad, QStringLiteral("LifeAmount"))) << joined(bad.unsupported).toStdString();
}
