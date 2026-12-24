// t8-282 trigger matching small single-effect pieces (part 2): trigger modes whose event the server raises for a
// single small effect. Part 2 reads CollectEvidence; the modes the rest of the split owns stay refused with their
// own reason until their part lands. Scripts are made-up cards.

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

/// The face support of a made-up card whose only line is @p trigger, with @p svars after it.
FaceSupport supportOf(const QString &trigger, const QString &svars = "")
{
    const QString text =
        QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nT:") + trigger + QLatin1Char('\n') + svars;
    return checkSupport(CardScript::parse(text).faces[0]);
}

/// The face support of a made-up card whose only line is the spell @p spell, with @p svars after it.
FaceSupport spellSupportOf(const QString &spell, const QString &svars = "")
{
    const QString text =
        QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") + spell + QLatin1Char('\n') + svars;
    return checkSupport(CardScript::parse(text).faces[0]);
}

const TriggerEventRule &ruleFor(TriggerSpec::Event event)
{
    const TriggerEventRule *rule = TriggerModeRegistry::instance().ruleFor(event);
    EXPECT_NE(rule, nullptr);
    static const TriggerEventRule none;
    return rule ? *rule : none;
}

} // namespace

// Evidence Examiner and Surveillance Monitor: Mode$ CollectEvidence | ValidPlayer$ You | Execute$ ...
TEST(T8_282TriggerMatchingSmallSingleEffectPiecesP2, CollectEvidenceJudgesThePlayerWhoCollected)
{
    const TriggerSpec spec = specOf("Mode$ CollectEvidence | ValidPlayer$ You | Execute$ TrigInvestigate");
    EXPECT_TRUE(spec.unsupported.isEmpty()) << spec.unsupported.join(", ").toStdString();
    EXPECT_TRUE(spec.matches(TriggerSpec::Event::CollectEvidence));
    EXPECT_FALSE(spec.matches(TriggerSpec::Event::PayLife));

    const TriggerEventRule &rule = ruleFor(TriggerSpec::Event::CollectEvidence);
    TriggerContext context;
    context.subjectIsController = true; // the watcher's controller collected the evidence
    EXPECT_TRUE(rule.matches(spec, context));
    context.subjectIsController = false; // another player did
    EXPECT_FALSE(rule.matches(spec, context));

    // Without ValidPlayer$ every player matches, like the other player-subject modes.
    const TriggerSpec any = specOf("Mode$ CollectEvidence | Execute$ X");
    EXPECT_TRUE(any.unsupported.isEmpty()) << any.unsupported.join(", ").toStdString();
    EXPECT_EQ(any.player, TriggerSpec::PlayerFilter::Any);
    // A player word beyond You/Opponent keeps its parameter reason.
    EXPECT_EQ(specOf("Mode$ CollectEvidence | ValidPlayer$ Player.Chosen | Execute$ X").unsupported,
              QStringList{"trigger-param:CollectEvidence.ValidPlayer"});
}

TEST(T8_282TriggerMatchingSmallSingleEffectPiecesP2, CollectEvidenceCorpusLinePassesCheckSupport)
{
    const FaceSupport support =
        supportOf("Mode$ CollectEvidence | ValidPlayer$ You | Execute$ TrigInvestigate | TriggerZones$ Battlefield",
                  "SVar:TrigInvestigate:DB$ Investigate\n");
    ASSERT_FALSE(support.abilities.isEmpty());
    EXPECT_TRUE(support.abilities[0].supported) << support.abilities[0].reasons.join(", ").toStdString();
}

// The reasons this part does not read stay refused with their own mode reason, never accepted as a trigger that
// could not fire. Each line is the shape of a real card (the cards are named per reason).
TEST(T8_282TriggerMatchingSmallSingleEffectPiecesP2, UnreadModesStayRefused)
{
    struct Case
    {
        const char *line;
        const char *mode;
        const char *cards; // the corpus cards raising it
    };
    const Case cases[] = {
        {"Mode$ Evolved | ValidCard$ Card.Self | TriggerZones$ Battlefield | Execute$ X", "Evolved",
         "Renegade Krasis, Watchful Radstag"},
        {"Mode$ Enlisted | ValidCard$ Card.Self | TriggerZones$ Battlefield | Execute$ X", "Enlisted",
         "Benalish Knight-Counselor, Goblin Morale Sergeant, Guardian of New Benalia"},
        {"Mode$ ExcessDamage | ValidTarget$ Creature.OppCtrl | CombatDamage$ False | TriggerZones$ Battlefield | "
         "Execute$ X",
         "ExcessDamage", "Aegar, the Freezing Flame, Fall of Cair Andros, Toralf, God of Fury"},
    };
    for (const Case &each : cases) {
        const TriggerSpec spec = specOf(QString::fromLatin1(each.line));
        EXPECT_FALSE(spec.unsupported.isEmpty()) << each.mode << " (" << each.cards << ") is supported now: flip it";
        EXPECT_TRUE(spec.unsupported.contains(QStringLiteral("trigger:") + QLatin1String(each.mode)))
            << each.mode << ": " << spec.unsupported.join(", ").toStdString();
    }
}

// World at War: the extra combat's delayed trigger has no Static$ True or ValidPlayer$ You, so it would use the
// stack; the AddPhase handler runs such a chain directly today, so it stays refused.
TEST(T8_282TriggerMatchingSmallSingleEffectPiecesP2, AddPhaseDelayedTriggerThatUsesTheStackStaysRefused)
{
    const FaceSupport support =
        spellSupportOf("AddPhase | ExtraPhase$ Combat | AfterPhase$ Main2 | FollowedBy$ Main2 | "
                       "ExtraPhaseDelayedTrigger$ DelTrigUntap | ExtraPhaseDelayedTriggerExecute$ TrigUntapAll",
                       "SVar:DelTrigUntap:Mode$ Phase | Phase$ BeginCombat\n"
                       "SVar:TrigUntapAll:DB$ UntapAll | ValidCards$ Creature.attackedThisTurn\n");
    ASSERT_FALSE(support.abilities.isEmpty());
    EXPECT_FALSE(support.abilities[0].supported);
    EXPECT_TRUE(
        support.abilities[0].reasons.contains(QStringLiteral("trigger:AddPhase.ExtraPhaseDelayedTrigger.stack")))
        << support.abilities[0].reasons.join(", ").toStdString();
}
