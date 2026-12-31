// t8-522: attack triggers written from keywords. `K:Battle cry`, `K:Annihilator:N`, `K:Afflict:N`, `K:Mentor`,
// `K:Training` and `K:Dethrone` each expand to the trigger (and effect SVars) Forge scripts, so the generic
// Attacks / AttackerBlocked trigger paths and the effects they run play them. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
CardScript parse(const char *keywords)
{
    return CardScript::parse(QStringLiteral("Name:Test Attacker\nManaCost:2 R\nTypes:Creature Human\nPT:2/3\n") +
                             QString::fromLatin1(keywords) + QLatin1Char('\n'));
}

const ScriptAbility &triggerAt(const CardScript &script, int index = 0)
{
    static const ScriptAbility empty;
    const QList<ScriptAbility> &triggers = script.faces[0].triggers;
    if (index >= triggers.size()) {
        ADD_FAILURE() << "no trigger " << index;
        return empty;
    }
    return triggers[index];
}

ScriptAbility effectOf(const CardScript &script, const ScriptAbility &trigger)
{
    return ScriptAbility::parse(script.faces[0].svars.value(trigger.param(QStringLiteral("Execute"))));
}

void expectSupported(const CardScript &script)
{
    const FaceSupport s = checkSupport(script.faces[0]);
    ASSERT_EQ(s.keywordLines.size(), 1);
    EXPECT_TRUE(s.keywordLines[0].recognised);
    EXPECT_TRUE(s.keywordLines[0].reasons.isEmpty()) << s.keywordLines[0].reasons.join(QLatin1Char(',')).toStdString();
    ASSERT_EQ(s.abilities.size(), 1);
    EXPECT_TRUE(s.abilities[0].supported) << "abilitiesVetoed=" << s.abilitiesVetoed
                                          << " vetoReasons=" << s.vetoReasons.join(QLatin1Char(',')).toStdString()
                                          << " reasons=" << s.abilities[0].reasons.join(QLatin1Char(',')).toStdString();
}

void expectManual(const char *keywords, const char *reason)
{
    const CardScript script = parse(keywords);
    EXPECT_TRUE(script.faces[0].triggers.isEmpty()) << keywords;
    const FaceSupport s = checkSupport(script.faces[0]);
    ASSERT_EQ(s.keywordLines.size(), 1) << keywords;
    EXPECT_FALSE(s.keywordLines[0].reasons.isEmpty()) << keywords;
    EXPECT_TRUE(s.keywordLines[0].reasons.contains(QString::fromLatin1(reason)))
        << keywords << ": " << s.keywordLines[0].reasons.join(QLatin1Char(',')).toStdString();
}
} // namespace

TEST(T8522AttackTriggers, BattleCryPumpsEachOtherAttacker)
{
    const CardScript script = parse("K:Battle cry");
    const ScriptAbility &trigger = triggerAt(script);
    EXPECT_EQ(trigger.kind, QStringLiteral("Mode"));
    EXPECT_EQ(trigger.api, QStringLiteral("Attacks"));
    EXPECT_EQ(trigger.param(QStringLiteral("ValidCard")), QStringLiteral("Card.Self"));
    EXPECT_EQ(trigger.param(QStringLiteral("TriggerZones")), QStringLiteral("Battlefield"));
    const ScriptAbility pump = effectOf(script, trigger);
    EXPECT_EQ(pump.api, QStringLiteral("PumpAll"));
    EXPECT_EQ(pump.param(QStringLiteral("ValidCards")), QStringLiteral("Creature.attacking+Other"));
    EXPECT_EQ(pump.param(QStringLiteral("NumAtt")), QStringLiteral("+1"));
    expectSupported(script);
}

TEST(T8522AttackTriggers, AnnihilatorMakesTheDefenderSacrifice)
{
    const CardScript script = parse("K:Annihilator:2");
    const ScriptAbility &trigger = triggerAt(script);
    EXPECT_EQ(trigger.api, QStringLiteral("Attacks"));
    EXPECT_EQ(trigger.param(QStringLiteral("ValidCard")), QStringLiteral("Card.Self"));
    const ScriptAbility sac = effectOf(script, trigger);
    EXPECT_EQ(sac.api, QStringLiteral("Sacrifice"));
    EXPECT_EQ(sac.param(QStringLiteral("Defined")), QStringLiteral("TriggeredDefendingPlayer"));
    EXPECT_EQ(sac.param(QStringLiteral("SacValid")), QStringLiteral("Permanent"));
    EXPECT_EQ(sac.param(QStringLiteral("Amount")), QStringLiteral("2"));
    expectSupported(script);
}

TEST(T8522AttackTriggers, AfflictMakesTheDefenderLoseLife)
{
    const CardScript script = parse("K:Afflict:2");
    const ScriptAbility &trigger = triggerAt(script);
    EXPECT_EQ(trigger.api, QStringLiteral("AttackerBlocked"));
    EXPECT_EQ(trigger.param(QStringLiteral("ValidCard")), QStringLiteral("Card.Self"));
    const ScriptAbility lose = effectOf(script, trigger);
    EXPECT_EQ(lose.api, QStringLiteral("LoseLife"));
    EXPECT_EQ(lose.param(QStringLiteral("Defined")), QStringLiteral("TriggeredDefendingPlayer"));
    EXPECT_EQ(lose.param(QStringLiteral("LifeAmount")), QStringLiteral("2"));
    expectSupported(script);
}

TEST(T8522AttackTriggers, MentorCountersASmallerAttacker)
{
    const CardScript script = parse("K:Mentor");
    const ScriptAbility &trigger = triggerAt(script);
    EXPECT_EQ(trigger.api, QStringLiteral("Attacks"));
    EXPECT_EQ(trigger.param(QStringLiteral("ValidCard")), QStringLiteral("Card.Self"));
    EXPECT_EQ(trigger.param(QStringLiteral("IsPresent")),
              QStringLiteral("Creature.attacking+Other+powerLT__kw_MentorX"));
    const ScriptAbility counter = effectOf(script, trigger);
    EXPECT_EQ(counter.api, QStringLiteral("PutCounter"));
    EXPECT_EQ(counter.param(QStringLiteral("ValidTgts")), QStringLiteral("Creature.attacking+powerLT__kw_MentorX"));
    EXPECT_EQ(counter.param(QStringLiteral("CounterType")), QStringLiteral("P1P1"));
    EXPECT_EQ(counter.param(QStringLiteral("CounterNum")), QStringLiteral("1"));
    EXPECT_EQ(script.faces[0].svars.value(rules::keywordSVar(u"MentorX")), QStringLiteral("Count$CardPower"));
    expectSupported(script);
}

TEST(T8522AttackTriggers, TrainingCountersItselfWithABiggerAttacker)
{
    const CardScript script = parse("K:Training");
    const ScriptAbility &trigger = triggerAt(script);
    EXPECT_EQ(trigger.api, QStringLiteral("Attacks"));
    EXPECT_EQ(trigger.param(QStringLiteral("ValidCard")), QStringLiteral("Card.Self"));
    EXPECT_EQ(trigger.param(QStringLiteral("IsPresent")),
              QStringLiteral("Creature.attacking+Other+powerGT__kw_TrainingX"));
    const ScriptAbility counter = effectOf(script, trigger);
    EXPECT_EQ(counter.api, QStringLiteral("PutCounter"));
    EXPECT_EQ(counter.param(QStringLiteral("Defined")), QStringLiteral("Self"));
    EXPECT_EQ(counter.param(QStringLiteral("CounterType")), QStringLiteral("P1P1"));
    EXPECT_EQ(counter.param(QStringLiteral("CounterNum")), QStringLiteral("1"));
    EXPECT_EQ(script.faces[0].svars.value(rules::keywordSVar(u"TrainingX")), QStringLiteral("Count$CardPower"));
    expectSupported(script);
}

TEST(T8522AttackTriggers, DethroneCountersWhenAttackingTheMostLifePlayer)
{
    const CardScript script = parse("K:Dethrone");
    const ScriptAbility &trigger = triggerAt(script);
    EXPECT_EQ(trigger.api, QStringLiteral("Attacks"));
    EXPECT_EQ(trigger.param(QStringLiteral("ValidCard")), QStringLiteral("Card.Self"));
    EXPECT_EQ(trigger.param(QStringLiteral("Attacked")), QStringLiteral("Player.withMostLife"));
    const ScriptAbility counter = effectOf(script, trigger);
    EXPECT_EQ(counter.api, QStringLiteral("PutCounter"));
    EXPECT_EQ(counter.param(QStringLiteral("Defined")), QStringLiteral("Self"));
    EXPECT_EQ(counter.param(QStringLiteral("CounterType")), QStringLiteral("P1P1"));
    EXPECT_EQ(counter.param(QStringLiteral("CounterNum")), QStringLiteral("1"));
    expectSupported(script);
}

TEST(T8522AttackTriggers, SeveralInstancesAreSeparateTriggers)
{
    const CardScript script = parse("K:Annihilator:1\nK:Annihilator:2");
    ASSERT_EQ(script.faces[0].triggers.size(), 2);
    EXPECT_NE(script.faces[0].triggers[0].param(QStringLiteral("Execute")),
              script.faces[0].triggers[1].param(QStringLiteral("Execute")));
    EXPECT_EQ(effectOf(script, script.faces[0].triggers[0]).param(QStringLiteral("Amount")), QStringLiteral("1"));
    EXPECT_EQ(effectOf(script, script.faces[0].triggers[1]).param(QStringLiteral("Amount")), QStringLiteral("2"));
}

TEST(T8522AttackTriggers, ShapesWithoutAPlainAmountStayManual)
{
    expectManual("K:Annihilator", "keyword:Annihilator.amount");
    expectManual("K:Annihilator:X", "keyword:Annihilator.amount");
    expectManual("K:Annihilator:0", "keyword:Annihilator.amount");
    expectManual("K:Annihilator:2:Extra", "keyword:Annihilator.amount");
    expectManual("K:Afflict", "keyword:Afflict.amount");
    expectManual("K:Afflict:X", "keyword:Afflict.amount");
    expectManual("K:Battle cry:Extra", "keyword:Battle cry.shape");
    expectManual("K:Dethrone:Extra", "keyword:Dethrone.shape");
    expectManual("K:Mentor:Extra", "keyword:Mentor.shape");
    expectManual("K:Training:Extra", "keyword:Training.shape");
}
