// T5B-TRIG-COMBAT-PARAMS (blocks.cpp part): ValidBlockerAmount$ on AttackerBlocked, ValidBlocked$ on
// AttackerBlockedByCreature and ValidDefender$ on AttackerUnblocked, and the server facts they judge. Scripts are
// made-up cards.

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

/// The event rule the server offers that event with.
const TriggerEventRule &ruleFor(TriggerSpec::Event event)
{
    const TriggerEventRule *rule = TriggerModeRegistry::instance().ruleFor(event);
    EXPECT_NE(rule, nullptr);
    return *rule;
}

/// A creature with @p subtype, controlled by the watcher's controller unless said otherwise.
CardFacts creature(const QString &subtype = QString(), bool youControl = true, bool isSource = false)
{
    CardFacts facts;
    facts.typesKnown = true;
    facts.types = QStringList{QStringLiteral("Creature")} + (subtype.isEmpty() ? QStringList() : QStringList{subtype});
    facts.youControl = youControl;
    facts.isSource = isSource;
    return facts;
}

} // namespace

TEST(TrainT5bTrigCombatParamsBlocks, EveryBlockParamFormTheCorpusUsesParses)
{
    // Seifer, Balamb Rival: ValidBlockerAmount$ GE2 on AttackerBlocked.
    const TriggerSpec amount =
        specOf("Mode$ AttackerBlocked | ValidCard$ Creature | ValidBlocker$ Creature | ValidBlockerAmount$ GE2 | "
               "TriggerZones$ Battlefield | Execute$ X");
    EXPECT_TRUE(amount.unsupported.isEmpty());
    EXPECT_TRUE(amount.hasBlockerAmount);

    // Cave Tiger: ValidBlocked$ Creature on AttackerBlockedByCreature.
    const TriggerSpec blocked =
        specOf("Mode$ AttackerBlockedByCreature | ValidCard$ Card.Self | ValidBlocked$ Creature | "
               "TriggerZones$ Battlefield | Execute$ X");
    EXPECT_TRUE(blocked.unsupported.isEmpty());
    EXPECT_EQ(blocked.validBlocked.source, QStringLiteral("Creature"));

    // Master of Cruelties and Nature Shields Its Own: ValidDefender$ Player / You,Planeswalker.YouCtrl.
    for (const char *defender : {"Player", "You,Planeswalker.YouCtrl"}) {
        const TriggerSpec spec =
            specOf(QStringLiteral("Mode$ AttackerUnblocked | ValidCard$ Card.Self | ValidDefender$ %1 | "
                                  "Execute$ X")
                       .arg(QLatin1String(defender)));
        EXPECT_TRUE(spec.unsupported.isEmpty()) << defender;
        EXPECT_FALSE(spec.validDefender.any) << defender;
    }
}

TEST(TrainT5bTrigCombatParamsBlocks, TheCorpusTriggerLinesPassCheckSupport)
{
    for (const char *line :
         {"T:Mode$ AttackerBlocked | ValidCard$ Creature | ValidBlocker$ Creature | ValidBlockerAmount$ GE2 | "
          "TriggerZones$ Battlefield | Execute$ TrigLife",
          "T:Mode$ AttackerBlockedByCreature | ValidCard$ Card.Self | ValidBlocked$ Creature | TriggerZones$ "
          "Battlefield | Execute$ TrigLife",
          "T:Mode$ AttackerUnblocked | ValidCard$ Creature | ValidDefender$ You | TriggerZones$ Battlefield | "
          "Execute$ TrigLife"}) {
        const QString text = QStringLiteral("Name:Test Watcher\nManaCost:1\nTypes:Creature Human\nPT:1/1\n%1\n"
                                            "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n")
                                 .arg(QLatin1String(line));
        const FaceSupport support = checkSupport(CardScript::parse(text).faces[0]);
        ASSERT_EQ(support.abilities.size(), 1) << line;
        EXPECT_TRUE(support.abilities[0].supported)
            << line << ": " << support.abilities[0].reasons.join(", ").toStdString();
    }
}

TEST(TrainT5bTrigCombatParamsBlocks, UnreadableValuesStayManual)
{
    EXPECT_EQ(specOf("Mode$ AttackerBlocked | ValidCard$ Card.Self | ValidBlockerAmount$ X | Execute$ X").unsupported,
              QStringList{"trigger-param:AttackerBlocked.ValidBlockerAmount"});
    // No compare prefix is not an amount either.
    EXPECT_EQ(specOf("Mode$ AttackerBlocked | ValidCard$ Card.Self | ValidBlockerAmount$ 2 | Execute$ X").unsupported,
              QStringList{"trigger-param:AttackerBlocked.ValidBlockerAmount"});
    EXPECT_EQ(
        specOf("Mode$ AttackerUnblocked | ValidCard$ Card.Self | ValidDefender$ Creature | Execute$ X").unsupported,
        QStringList{"trigger-param:AttackerUnblocked.ValidDefender"});
    // A life compare stays manual: the AttackerUnblocked offer never reads the defender's life (it would never fire).
    EXPECT_EQ(specOf("Mode$ AttackerUnblocked | ValidCard$ Card.Self | ValidDefender$ Opponent.lifeGTX | Execute$ X")
                  .unsupported,
              QStringList{"trigger-param:AttackerUnblocked.ValidDefender"});
}

TEST(TrainT5bTrigCombatParamsBlocks, BlockerAmountCountsOnlyTheBlockersValidBlockerPasses)
{
    const TriggerSpec spec = specOf("Mode$ AttackerBlocked | ValidCard$ Creature | ValidBlocker$ Wall | "
                                    "ValidBlockerAmount$ GE2 | Execute$ X");
    const TriggerEventRule &rule = ruleFor(TriggerSpec::Event::AttackerBlocked);
    TriggerContext context;
    context.facts = creature();
    context.blocker = creature(QStringLiteral("Wall"));
    EXPECT_FALSE(rule.matches(spec, context)) << "no blocker list: nothing to count";
    context.blockers = {creature(QStringLiteral("Wall")), creature(QStringLiteral("Bear"))};
    EXPECT_FALSE(rule.matches(spec, context)) << "one Wall and one Bear is one matching blocker";
    context.blockers.append(creature(QStringLiteral("Wall")));
    EXPECT_TRUE(rule.matches(spec, context)) << "two Walls";

    // Without the amount the single matching blocker is enough.
    const TriggerSpec plain = specOf("Mode$ AttackerBlocked | ValidCard$ Creature | ValidBlocker$ Wall | Execute$ X");
    TriggerContext one;
    one.facts = creature();
    one.blocker = creature(QStringLiteral("Wall"));
    EXPECT_TRUE(rule.matches(plain, one));
}

TEST(TrainT5bTrigCombatParamsBlocks, ValidBlockedJudgesTheBlockedAttacker)
{
    const TriggerSpec spec =
        specOf("Mode$ AttackerBlockedByCreature | ValidCard$ Card.Self | ValidBlocked$ Creature | Execute$ X");
    const TriggerEventRule &rule = ruleFor(TriggerSpec::Event::AttackerBlockedByCreature);
    TriggerContext context;
    context.facts = creature(QString(), true, true);
    context.blocker = creature();
    EXPECT_TRUE(rule.matches(spec, context));

    // A blocker that is not a creature still does not make the attacker a creature.
    CardFacts wall;
    wall.typesKnown = true;
    wall.types = {QStringLiteral("Artifact")};
    wall.isSource = true;
    context.facts = wall;
    EXPECT_FALSE(rule.matches(spec, context));

    // Absent ValidBlocked$ names any attacker.
    context.facts = wall;
    EXPECT_TRUE(rule.matches(specOf("Mode$ AttackerBlockedByCreature | ValidCard$ Card.Self | Execute$ X"), context));
}

TEST(TrainT5bTrigCombatParamsBlocks, ValidDefenderJudgesTheAttackedPlayerOrPlaneswalker)
{
    const TriggerEventRule &rule = ruleFor(TriggerSpec::Event::AttackerUnblocked);
    TriggerContext context;
    context.facts = creature(QString(), true, true);
    context.attackedKnown = true;

    const TriggerSpec you = specOf("Mode$ AttackerUnblocked | ValidCard$ Card.Self | ValidDefender$ You | Execute$ X");
    EXPECT_FALSE(rule.matches(you, context));
    context.attackedYours = true;
    EXPECT_TRUE(rule.matches(you, context));

    // Player matches an attacked player but not an attacked planeswalker.
    const TriggerSpec anyPlayer =
        specOf("Mode$ AttackerUnblocked | ValidCard$ Card.Self | ValidDefender$ Player | Execute$ X");
    EXPECT_TRUE(rule.matches(anyPlayer, context));
    context.attackedIsPlaneswalker = true;
    EXPECT_FALSE(rule.matches(anyPlayer, context));

    const TriggerSpec walker =
        specOf("Mode$ AttackerUnblocked | ValidCard$ Card.Self | ValidDefender$ Planeswalker.YouCtrl | Execute$ X");
    EXPECT_TRUE(rule.matches(walker, context)) << "you control the attacked planeswalker";
    context.attackedYours = false;
    EXPECT_FALSE(rule.matches(walker, context));

    // A trigger that names no defender is offered for every attack.
    context.attackedKnown = false;
    EXPECT_TRUE(rule.matches(specOf("Mode$ AttackerUnblocked | ValidCard$ Card.Self | Execute$ X"), context));
}
