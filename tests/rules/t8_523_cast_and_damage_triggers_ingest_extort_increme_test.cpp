// t8-523: cast and damage triggers written from keywords. `K:Ingest` expands to the combat-damage trigger that
// exiles the damaged player's top card; `K:Increment` to the spell-cast trigger gated on the mana spent against the
// creature's power, capped at its toughness. `K:Extort` expands too: the gain-life amount Forge writes
// (AFLifeLost, the life the drain lost) is read from the LoseLife link's record. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
CardScript parse(const char *keywords)
{
    return CardScript::parse(QStringLiteral("Name:Test Trigger\nManaCost:1 W\nTypes:Creature Human Cleric\nPT:1/2\n") +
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

TEST(T8523CastAndDamageTriggers, IngestExilesTheTopCardOfTheDamagedPlayer)
{
    const CardScript script = parse("K:Ingest");
    const ScriptAbility &trigger = triggerAt(script);
    EXPECT_EQ(trigger.kind, QStringLiteral("Mode"));
    EXPECT_EQ(trigger.api, QStringLiteral("DamageDone"));
    EXPECT_EQ(trigger.param(QStringLiteral("ValidSource")), QStringLiteral("Card.Self"));
    EXPECT_EQ(trigger.param(QStringLiteral("ValidTarget")), QStringLiteral("Player"));
    EXPECT_EQ(trigger.param(QStringLiteral("CombatDamage")), QStringLiteral("True"));
    EXPECT_EQ(trigger.param(QStringLiteral("TriggerZones")), QStringLiteral("Battlefield"));
    const ScriptAbility dig = effectOf(script, trigger);
    EXPECT_EQ(dig.api, QStringLiteral("Dig"));
    EXPECT_EQ(dig.param(QStringLiteral("Defined")), QStringLiteral("TriggeredTarget"));
    EXPECT_EQ(dig.param(QStringLiteral("DigNum")), QStringLiteral("1"));
    EXPECT_EQ(dig.param(QStringLiteral("ChangeNum")), QStringLiteral("All"));
    EXPECT_EQ(dig.param(QStringLiteral("DestinationZone")), QStringLiteral("Exile"));
    expectSupported(script);
}

TEST(T8523CastAndDamageTriggers, IncrementCountersWhenTheSpellCostMoreThanItsPower)
{
    const CardScript script = parse("K:Increment");
    const ScriptAbility &trigger = triggerAt(script);
    EXPECT_EQ(trigger.api, QStringLiteral("SpellCast"));
    EXPECT_EQ(trigger.param(QStringLiteral("ValidActivatingPlayer")), QStringLiteral("You"));
    EXPECT_EQ(trigger.param(QStringLiteral("TriggerZones")), QStringLiteral("Battlefield"));
    EXPECT_EQ(trigger.param(QStringLiteral("CheckSVar")), rules::keywordSVar(u"IncMana"));
    EXPECT_EQ(trigger.param(QStringLiteral("SVarCompare")), QStringLiteral("GT") + rules::keywordSVar(u"IncMin"));
    const QMap<QString, QString> &svars = script.faces[0].svars;
    EXPECT_EQ(svars.value(rules::keywordSVar(u"IncMana")), QStringLiteral("TriggeredCard$CastTotalManaSpent"));
    EXPECT_EQ(svars.value(rules::keywordSVar(u"IncMin")), QStringLiteral("Count$CardPower/LimitMax.__kw_IncTough"));
    EXPECT_EQ(svars.value(rules::keywordSVar(u"IncTough")), QStringLiteral("Count$CardToughness"));
    const ScriptAbility counter = effectOf(script, trigger);
    EXPECT_EQ(counter.api, QStringLiteral("PutCounter"));
    EXPECT_EQ(counter.param(QStringLiteral("Defined")), QStringLiteral("Self"));
    EXPECT_EQ(counter.param(QStringLiteral("CounterType")), QStringLiteral("P1P1"));
    EXPECT_EQ(counter.param(QStringLiteral("CounterNum")), QStringLiteral("1"));
    expectSupported(script);
}

TEST(T8523CastAndDamageTriggers, ExtortDrainsOnSpellCastAndGainsTheLifeLost)
{
    // Extort: whenever you cast a spell you may pay {W/B}; each opponent loses 1 and you gain what the drain took
    // (AFLifeLost).
    const CardScript script = parse("K:Extort");
    ASSERT_EQ(script.faces[0].triggers.size(), 1);
    const ScriptAbility &trigger = triggerAt(script);
    EXPECT_EQ(trigger.api, QStringLiteral("SpellCast"));
    EXPECT_EQ(trigger.param(QStringLiteral("ValidActivatingPlayer")), QStringLiteral("You"));
    const ScriptAbility drain = effectOf(script, trigger);
    EXPECT_EQ(drain.api, QStringLiteral("LoseLife"));
    EXPECT_EQ(drain.param(QStringLiteral("UnlessCost")), QStringLiteral("W/B"));
    const ScriptAbility gain =
        ScriptAbility::parse(script.faces[0].svars.value(drain.param(QStringLiteral("SubAbility"))));
    EXPECT_EQ(gain.api, QStringLiteral("GainLife"));
    EXPECT_EQ(script.faces[0].svars.value(gain.param(QStringLiteral("LifeAmount"))),
              QStringLiteral("Count$AFLifeLost"));
    expectSupported(script);
}

TEST(T8523CastAndDamageTriggers, SeveralInstancesAreSeparateTriggers)
{
    const CardScript script = parse("K:Ingest\nK:Ingest");
    ASSERT_EQ(script.faces[0].triggers.size(), 2);
    EXPECT_EQ(script.faces[0].triggers[0].param(QStringLiteral("Execute")), rules::keywordSVar(u"IngestTrig"));
    EXPECT_EQ(script.faces[0].triggers[1].param(QStringLiteral("Execute")), rules::keywordSVar(u"IngestTrig1"));
}

TEST(T8523CastAndDamageTriggers, ShapesWithParametersStayManual)
{
    expectManual("K:Ingest:Extra", "keyword:Ingest.shape");
    expectManual("K:Increment:Extra", "keyword:Increment.shape");
    expectManual("K:Extort:Extra", "keyword:Extort.shape");
}
