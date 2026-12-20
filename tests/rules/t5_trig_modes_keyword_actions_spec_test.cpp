// T5B-TRIG-MODES-KEYWORD-ACTIONS: the keyword-action trigger modes. Saddled watches a creature that saddles a Mount
// or crews a Vehicle, BecomesSaddled the Mount, Stationed the Spacecraft a creature stationed, and Devoured each card
// sacrificed to a Devour question. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/trigger_mode.h>
#include <libcockatrice/rules/trigger_spec.h>

using namespace rules;

namespace
{

TriggerSpec specOf(const QString &params)
{
    return TriggerSpec::parse(ScriptAbility::parse(params));
}

const TriggerEventRule &ruleFor(TriggerSpec::Event event)
{
    const TriggerEventRule *rule = TriggerModeRegistry::instance().ruleFor(event);
    EXPECT_NE(rule, nullptr);
    static const TriggerEventRule none;
    return rule ? *rule : none;
}

CardFacts creature(bool youControl = true, bool isSource = false)
{
    CardFacts facts;
    facts.typesKnown = true;
    facts.types = {QStringLiteral("Creature")};
    facts.youControl = youControl;
    facts.isSource = isSource;
    return facts;
}

} // namespace

// Canyon Vaulter / Reckless Velocitaur: Mode$ Saddled with ValidCrew$ Card.Self, Phase$ and PlayerTurn$.
TEST(TrainT5bTrigModesKeywordActions, SaddledJudgesTheSaddlingCreature)
{
    const TriggerSpec spec =
        specOf("Mode$ Saddled | ValidCrew$ Card.Self | Execute$ X | PlayerTurn$ True | Phase$ Main1,Main2");
    EXPECT_TRUE(spec.unsupported.isEmpty()) << spec.unsupported.join(", ").toStdString();
    EXPECT_TRUE(spec.matches(TriggerSpec::Event::Saddled));
    EXPECT_FALSE(spec.matches(TriggerSpec::Event::Crewed));
    EXPECT_EQ(spec.turn, TriggerSpec::TurnFilter::YourTurn);
    EXPECT_EQ(spec.eventPhases, QList<int>({3, 9}));

    TriggerContext context;
    context.controllerIsTurnPlayer = true;
    context.crew = creature(true, true); // the watcher saddled
    EXPECT_TRUE(ruleFor(TriggerSpec::Event::Saddled).matches(spec, context));
    context.crew = creature(true, false); // another creature saddled
    EXPECT_FALSE(ruleFor(TriggerSpec::Event::Saddled).matches(spec, context));
    context.crew = creature(true, true);
    context.controllerIsTurnPlayer = false; // PlayerTurn$ True
    EXPECT_FALSE(ruleFor(TriggerSpec::Event::Saddled).matches(spec, context));
}

TEST(TrainT5bTrigModesKeywordActions, SaddledWithoutACrewSelectorTakesEveryCreature)
{
    const TriggerSpec spec = specOf("Mode$ Saddled | Execute$ X");
    EXPECT_TRUE(spec.unsupported.isEmpty()) << spec.unsupported.join(", ").toStdString();
    EXPECT_TRUE(spec.anyCrew);
    TriggerContext context;
    context.crew = creature(false, false);
    EXPECT_TRUE(ruleFor(TriggerSpec::Event::Saddled).matches(spec, context));
    // A phase the server can't name keeps its reason.
    EXPECT_EQ(specOf("Mode$ Saddled | Execute$ X | Phase$ Nonsense").unsupported,
              QStringList{"trigger-param:Saddled.Phase"});
}

// Stubborn Burrowfiend: Mode$ BecomesSaddled with ValidSaddled$ Card.Self and FirstTimeSaddled$ True.
TEST(TrainT5bTrigModesKeywordActions, BecomesSaddledJudgesTheMount)
{
    const TriggerSpec spec =
        specOf("Mode$ BecomesSaddled | ValidSaddled$ Card.Self | FirstTimeSaddled$ True | Execute$ X");
    EXPECT_TRUE(spec.unsupported.isEmpty()) << spec.unsupported.join(", ").toStdString();
    EXPECT_TRUE(spec.matches(TriggerSpec::Event::BecomesSaddled));
    EXPECT_TRUE(spec.firstTimeSaddled);

    TriggerContext context;
    context.facts.typesKnown = true;
    context.facts.types = {QStringLiteral("Creature")};
    context.facts.isSource = true;
    context.firstTimeSaddled = true;
    EXPECT_TRUE(ruleFor(TriggerSpec::Event::BecomesSaddled).matches(spec, context));
    context.firstTimeSaddled = false;
    EXPECT_FALSE(ruleFor(TriggerSpec::Event::BecomesSaddled).matches(spec, context));
    context.firstTimeSaddled = true;
    context.facts.isSource = false; // another Mount was saddled
    EXPECT_FALSE(ruleFor(TriggerSpec::Event::BecomesSaddled).matches(spec, context));

    EXPECT_EQ(specOf("Mode$ BecomesSaddled | FirstTimeSaddled$ Sometimes | Execute$ X").unsupported,
              QStringList{"trigger-param:BecomesSaddled.FirstTimeSaddled"});
}

// Monoist Gravliner: Mode$ Stationed with ValidCard$ Card.Self and ValidCrew$ Creature.
TEST(TrainT5bTrigModesKeywordActions, StationedJudgesTheSpacecraftAndTheCreature)
{
    const TriggerSpec spec = specOf("Mode$ Stationed | ValidCard$ Card.Self | ValidCrew$ Creature | Execute$ X");
    EXPECT_TRUE(spec.unsupported.isEmpty()) << spec.unsupported.join(", ").toStdString();
    EXPECT_TRUE(spec.matches(TriggerSpec::Event::Stationed));
    EXPECT_FALSE(spec.anyCrew);

    TriggerContext context;
    context.facts.typesKnown = true;
    context.facts.types = {QStringLiteral("Artifact")};
    context.facts.isSource = true; // the watcher is the Spacecraft
    context.crew = creature(true, false);
    EXPECT_TRUE(ruleFor(TriggerSpec::Event::Stationed).matches(spec, context));
    context.crew.types = {QStringLiteral("Artifact")}; // not a creature
    EXPECT_FALSE(ruleFor(TriggerSpec::Event::Stationed).matches(spec, context));
    context.crew = creature(true, false);
    context.facts.isSource = false; // another Spacecraft was stationed
    EXPECT_FALSE(ruleFor(TriggerSpec::Event::Stationed).matches(spec, context));
    EXPECT_EQ(specOf("Mode$ Stationed | Execute$ X | Origin$ Battlefield").unsupported,
              QStringList{"trigger-param:Stationed.Origin"});
}

// Kresh the Bloodbraided avatar: Mode$ Devoured with ValidDevoured$ Creature.YouCtrl from the command zone.
TEST(TrainT5bTrigModesKeywordActions, DevouredJudgesTheSacrificedCard)
{
    const TriggerSpec spec =
        specOf("Mode$ Devoured | ValidDevoured$ Creature.YouCtrl | TriggerZones$ Command | Execute$ X");
    EXPECT_TRUE(spec.unsupported.isEmpty()) << spec.unsupported.join(", ").toStdString();
    EXPECT_TRUE(spec.matches(TriggerSpec::Event::Devoured));
    EXPECT_EQ(spec.watchZones, QStringList{"command"});

    TriggerContext context;
    context.facts = creature(true, false);
    EXPECT_TRUE(ruleFor(TriggerSpec::Event::Devoured).matches(spec, context));
    context.facts.youControl = false;
    EXPECT_FALSE(ruleFor(TriggerSpec::Event::Devoured).matches(spec, context));
    context.facts = creature(true, false);
    context.facts.types = {QStringLiteral("Artifact")};
    EXPECT_FALSE(ruleFor(TriggerSpec::Event::Devoured).matches(spec, context));
    EXPECT_EQ(specOf("Mode$ Devoured | Execute$ X | ValidDevoured$ Creature | Damage$ True").unsupported,
              QStringList{"trigger-param:Devoured.Damage"});
}

// The corpus lines pass the whole support check (parser plus Execute$ chain).
TEST(TrainT5bTrigModesKeywordActions, TheCorpusTriggerLinesPassCheckSupport)
{
    for (const char *line :
         {"T:Mode$ Saddled | ValidCrew$ Card.Self | Execute$ TrigLife | TriggerZones$ Battlefield | PlayerTurn$ True | "
          "Phase$ Main1,Main2",
          "T:Mode$ BecomesSaddled | ValidSaddled$ Card.Self | FirstTimeSaddled$ True | TriggerZones$ Battlefield | "
          "Execute$ TrigLife",
          "T:Mode$ Stationed | ValidCard$ Card.Self | ValidCrew$ Creature | TriggerZones$ Battlefield | "
          "Execute$ TrigLife",
          "T:Mode$ Devoured | ValidDevoured$ Creature.YouCtrl | TriggerZones$ Command | Execute$ TrigLife"}) {
        const QString text = QStringLiteral("Name:Test Watcher\nManaCost:1\nTypes:Creature Human\nPT:1/1\n%1\n"
                                            "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n")
                                 .arg(QLatin1String(line));
        const FaceSupport support = checkSupport(CardScript::parse(text).faces[0]);
        ASSERT_EQ(support.abilities.size(), 1) << line;
        EXPECT_TRUE(support.abilities[0].supported)
            << line << ": " << support.abilities[0].reasons.join(", ").toStdString();
    }
}
