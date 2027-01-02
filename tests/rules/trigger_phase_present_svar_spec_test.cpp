/** @file trigger_phase_present_svar_spec_test.cpp
 *  @brief Phase-trigger IsPresent gates over counter kinds written in mixed case, newer subtypes, damage marked on a
 *         card and power compared with toughness; forms that still need data the server does not carry stay refused.
 *  @ingroup Tests
 */

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/trigger_spec.h>
#include <libcockatrice/rules/valid_selector.h>

using rules::TriggerSpec;

namespace
{

TriggerSpec parsePhase(const QString &gate)
{
    const rules::CardScript script = rules::CardScript::parse(
        QStringLiteral("Name:Sample\nManaCost:1\nTypes:Creature Test\nPT:1/1\n"
                       "T:Mode$ Phase | Phase$ Upkeep | TriggerZones$ Battlefield | %1 | Execute$ Trig\n"
                       "SVar:Trig:DB$ Draw\n")
            .arg(gate));
    return TriggerSpec::parse(script.faces.first().triggers.first());
}

std::string reasons(const TriggerSpec &spec)
{
    return spec.unsupported.join(QStringLiteral(", ")).toStdString();
}

rules::CardFacts creature(int power, int toughness)
{
    rules::CardFacts card;
    card.powerKnown = true;
    card.power = power;
    card.toughness = toughness;
    return card;
}

TEST(PhasePresentSpec, MixedCaseCounterKindParses)
{
    for (const char *gate : {"IsPresent$ Creature.YouCtrl+counters_GE1_Flying | PresentCompare$ GE1",
                             "IsPresent$ Creature.Self+counters_EQ0_Flying | PresentCompare$ GE1"}) {
        const TriggerSpec spec = parsePhase(QString::fromLatin1(gate));
        EXPECT_TRUE(spec.unsupported.isEmpty()) << gate << ": " << reasons(spec);
    }
}

TEST(PhasePresentSpec, MixedCaseCounterKindMatchesUpperCaseFacts)
{
    using rules::Match;
    const rules::ValidSelector has = rules::ValidSelector::parse(QStringLiteral("Creature.counters_GE1_Flying"));
    const rules::ValidSelector none = rules::ValidSelector::parse(QStringLiteral("Creature.counters_EQ0_Flying"));
    ASSERT_TRUE(has.unsupported.isEmpty());
    ASSERT_TRUE(none.unsupported.isEmpty());
    rules::CardFacts card = creature(1, 1);
    card.typesKnown = true;
    card.types = {"Creature"};
    card.countersKnown = true;
    EXPECT_EQ(has.matches(card), Match::No);
    EXPECT_EQ(none.matches(card), Match::Yes);
    card.counters.insert(QStringLiteral("FLYING"), 1);
    EXPECT_EQ(has.matches(card), Match::Yes);
    EXPECT_EQ(none.matches(card), Match::No);
}

TEST(PhasePresentSpec, NewerSubtypesParse)
{
    for (const char *gate : {"IsPresent$ Creature.Pest+token+YouCtrl | PresentCompare$ GE1",
                             "IsPresent$ Permanent.Robot+YouCtrl | PresentCompare$ GE1",
                             "IsPresent$ Creature.Employee+YouCtrl | PresentCompare$ GE1",
                             "IsPresent$ Creature.Performer+YouCtrl | PresentCompare$ GE1"}) {
        const TriggerSpec spec = parsePhase(QString::fromLatin1(gate));
        EXPECT_TRUE(spec.unsupported.isEmpty()) << gate << ": " << reasons(spec);
    }
}

TEST(PhasePresentSpec, IsDamagedParsesAndEvaluates)
{
    for (const char *gate : {"IsPresent$ Creature.YouCtrl+isDamaged | PresentCompare$ GE1",
                             "IsPresent$ Creature.YouCtrl+!isDamaged | PresentCompare$ GE1"}) {
        const TriggerSpec spec = parsePhase(QString::fromLatin1(gate));
        EXPECT_TRUE(spec.unsupported.isEmpty()) << gate << ": " << reasons(spec);
    }
    using rules::Match;
    const rules::ValidSelector damaged = rules::ValidSelector::parse(QStringLiteral("Creature.isDamaged"));
    const rules::ValidSelector clean = rules::ValidSelector::parse(QStringLiteral("Creature.!isDamaged"));
    rules::CardFacts card = creature(2, 2);
    card.typesKnown = true;
    card.types = {"Creature"};
    EXPECT_EQ(damaged.matches(card), Match::Unknown);
    card.dealtDamageKnown = true;
    EXPECT_EQ(damaged.matches(card), Match::No);
    EXPECT_EQ(clean.matches(card), Match::Yes);
    card.dealtDamage = true;
    EXPECT_EQ(damaged.matches(card), Match::Yes);
    EXPECT_EQ(clean.matches(card), Match::No);
}

TEST(PhasePresentSpec, PowerVersusToughnessParses)
{
    for (const char *op : {"LT", "GT", "LE", "GE", "EQ"}) {
        const TriggerSpec spec =
            parsePhase(QStringLiteral("IsPresent$ Creature.YouCtrl+power%1toughness | PresentCompare$ GE1")
                           .arg(QLatin1String(op)));
        EXPECT_TRUE(spec.unsupported.isEmpty()) << op << ": " << reasons(spec);
    }
    using rules::Match;
    rules::CardFacts card = creature(1, 3);
    card.typesKnown = true;
    card.types = {"Creature"};
    const auto verdict = [&](const char *op) {
        return rules::ValidSelector::parse(QStringLiteral("Creature.power%1toughness").arg(QLatin1String(op)))
            .matches(card);
    };
    EXPECT_EQ(verdict("LT"), Match::Yes);
    EXPECT_EQ(verdict("LE"), Match::Yes);
    EXPECT_EQ(verdict("GT"), Match::No);
    EXPECT_EQ(verdict("EQ"), Match::No);
    card.power = 3;
    EXPECT_EQ(verdict("EQ"), Match::Yes);
    EXPECT_EQ(verdict("GE"), Match::Yes);
    card.powerKnown = false;
    EXPECT_EQ(verdict("EQ"), Match::Unknown);
}

TEST(PhasePresentSpec, UnknownPropsStillRefused)
{
    for (const char *gate : {"IsPresent$ Creature.YouCtrl+startedTheTurnUntapped | PresentCompare$ GE1",
                             "IsPresent$ Creature.YouCtrl+powerLTfoo | PresentCompare$ GE1"}) {
        const TriggerSpec spec = parsePhase(QString::fromLatin1(gate));
        EXPECT_FALSE(spec.unsupported.isEmpty()) << gate;
    }
    // A stat compared with another stat is read from the facts.
    const TriggerSpec statVsStat =
        parsePhase(QStringLiteral("IsPresent$ Creature.YouCtrl+powerGTbasePower | PresentCompare$ GE1"));
    EXPECT_TRUE(statVsStat.unsupported.isEmpty()) << reasons(statVsStat);
    // blockedThisTurn is a fact the combat fills (unknown outside it), so the gate parses.
    const TriggerSpec blocked =
        parsePhase(QStringLiteral("IsPresent$ Creature.YouCtrl+blockedThisTurn | PresentCompare$ GE1"));
    EXPECT_TRUE(blocked.unsupported.isEmpty()) << reasons(blocked);
}

TEST(PhasePresentSpec, RingbearerGateParsesAndEvaluates)
{
    const TriggerSpec spec = parsePhase(QStringLiteral("IsPresent$ Card.YouCtrl+IsRingbearer | PresentCompare$ EQ0"));
    EXPECT_TRUE(spec.unsupported.isEmpty()) << reasons(spec);
    using rules::Match;
    const rules::ValidSelector bearer = rules::ValidSelector::parse(QStringLiteral("Card.IsRingbearer"));
    const rules::ValidSelector other = rules::ValidSelector::parse(QStringLiteral("Card.!IsRingbearer"));
    ASSERT_TRUE(bearer.unsupported.isEmpty());
    rules::CardFacts card = creature(1, 1);
    EXPECT_EQ(bearer.matches(card), Match::Unknown) << "unknown designation never decides a gate";
    card.ringbearerKnown = true;
    EXPECT_EQ(bearer.matches(card), Match::No);
    EXPECT_EQ(other.matches(card), Match::Yes);
    card.isRingbearer = true;
    EXPECT_EQ(bearer.matches(card), Match::Yes);
    EXPECT_EQ(other.matches(card), Match::No);
}

TEST(PhasePresentSpec, SharedGateFormsParseOnEveryMode)
{
    const char *lines[] = {
        "Mode$ Phase | Phase$ End of Turn | ValidPlayer$ You | IsPresent$ Permanent.YouCtrl | PresentCompare$ GE3 | "
        "Execute$ T",
        "Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | CheckSVar$ Count$YourLifeTotal | SVarCompare$ GE20 | "
        "Execute$ T",
        "Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | IsPresent$ Card.YouOwn | PresentZone$ Graveyard | "
        "PresentCompare$ GE15 | Execute$ T",
        "Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | CheckSVar$ "
        "Count$YourLifeTotal | SVarCompare$ GE5 | Execute$ T",
        "Mode$ Attacks | ValidCard$ Card.Self | IsPresent$ Creature.YouCtrl | PresentCompare$ GE2 | Execute$ T",
        "Mode$ AttackersDeclared | AttackingPlayer$ You | CheckSVar$ Count$YourLifeTotal | SVarCompare$ GE5 | Execute$ "
        "T",
    };
    for (const char *line : lines) {
        const TriggerSpec spec = TriggerSpec::parse(rules::ScriptAbility::parse(QString::fromLatin1(line)));
        EXPECT_TRUE(spec.unsupported.isEmpty()) << line << ": " << reasons(spec);
        EXPECT_TRUE(spec.gate.conditional) << line;
    }
}

TEST(PhasePresentSpec, GreatestPowerGateParsesAndEvaluates)
{
    const TriggerSpec spec =
        parsePhase(QStringLiteral("IsPresent$ Creature.YouCtrl+greatestPower | PresentCompare$ GE1"));
    EXPECT_TRUE(spec.unsupported.isEmpty()) << reasons(spec);
    using rules::Match;
    const rules::ValidSelector greatest = rules::ValidSelector::parse(QStringLiteral("Creature.greatestPower"));
    rules::CardFacts card = creature(4, 4);
    card.typesKnown = true;
    card.types = {"Creature"};
    EXPECT_EQ(greatest.matches(card), Match::Unknown); // no board read was filled
    card.mutableBoardRead().powerExtremes.allKnown = true;
    card.mutableBoardRead().powerExtremes.allMax = 4;
    EXPECT_EQ(greatest.matches(card), Match::Yes);
    card.power = 3;
    EXPECT_EQ(greatest.matches(card), Match::No);
}

TEST(PhasePresentSpec, FormsNeedingNewDataStayRefused)
{
    for (const char *gate : {"IsPresent$ Card.Self+startedTheTurnUntapped"}) {
        const TriggerSpec spec = parsePhase(QString::fromLatin1(gate));
        EXPECT_FALSE(spec.unsupported.isEmpty()) << gate;
    }
}

TEST(PhasePresentSpec, TheChosenPlayersPhaseIsReadAndAnUnknownPlayerWordIsNot)
{
    // Read: the turn player is the one the source chose (The Rack).
    const TriggerSpec chosen = TriggerSpec::parse(rules::ScriptAbility::parse(
        QStringLiteral("Mode$ Phase | Phase$ Upkeep | ValidPlayer$ Player.Chosen | Execute$ T")));
    EXPECT_TRUE(chosen.unsupported.isEmpty()) << reasons(chosen);
    EXPECT_EQ(chosen.player, TriggerSpec::PlayerFilter::Chosen);
    const TriggerSpec unknown = TriggerSpec::parse(rules::ScriptAbility::parse(
        QStringLiteral("Mode$ Phase | Phase$ Upkeep | ValidPlayer$ Player.Bogus | Execute$ T")));
    EXPECT_TRUE(unknown.unsupported.contains(QStringLiteral("trigger-param:Phase.ValidPlayer")));
}

} // namespace
