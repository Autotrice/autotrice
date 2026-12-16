// E4: players as trigger subjects: Mode$ BecomesTarget with ValidTarget$ You / Opponent / Player. Made-up scripts.
// ValidTgts$ with a player for PutCounter, RemoveCounter, Pump, Destroy and Counter stays manual (see the PR).

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/trigger_mode.h>
#include <libcockatrice/rules/trigger_spec.h>

using namespace rules;

namespace
{
TriggerSpec specOf(const char *target)
{
    return TriggerSpec::parse(ScriptAbility::parse(QStringLiteral("Mode$ BecomesTarget | ValidTarget$ ") +
                                                   QString::fromLatin1(target) +
                                                   QStringLiteral(" | TriggerZones$ Battlefield | Execute$ X")));
}

TriggerContext playerTarget(bool yours)
{
    TriggerContext c;
    c.targetIsPlayer = true;
    c.targetPlayerIsYou = yours;
    return c;
}

TriggerContext permanentTarget()
{
    TriggerContext c;
    c.facts.typesKnown = true;
    c.facts.types = {QStringLiteral("Creature")};
    c.facts.youControl = true;
    return c;
}

bool matches(const TriggerSpec &spec, const TriggerContext &c)
{
    const TriggerEventRule *rule = TriggerModeRegistry::instance().ruleFor(TriggerSpec::Event::BecomesTarget);
    return rule && rule->matches(spec, c);
}
} // namespace

TEST(PlayersAsTargetsSpecTest, PlayerTermsAreSupported)
{
    for (const char *form :
         {"You", "Opponent", "Player", "You,Permanent.YouCtrl+inZoneBattlefield", "Player,Permanent"}) {
        const TriggerSpec spec = specOf(form);
        EXPECT_TRUE(spec.unsupported.isEmpty()) << form << ": " << spec.unsupported.join(",").toStdString();
        EXPECT_TRUE(spec.targetsPlayers) << form;
    }
    EXPECT_FALSE(specOf("Card.Self").targetsPlayers);
}

TEST(PlayersAsTargetsSpecTest, YouMatchesOnlyYourself)
{
    const TriggerSpec spec = specOf("You");
    EXPECT_TRUE(matches(spec, playerTarget(true)));
    EXPECT_FALSE(matches(spec, playerTarget(false)));
    EXPECT_FALSE(matches(spec, permanentTarget())) << "`You` alone names no permanent";
}

TEST(PlayersAsTargetsSpecTest, OpponentAndPlayerTerms)
{
    EXPECT_TRUE(matches(specOf("Opponent"), playerTarget(false)));
    EXPECT_FALSE(matches(specOf("Opponent"), playerTarget(true)));
    EXPECT_TRUE(matches(specOf("Player"), playerTarget(true)));
    EXPECT_TRUE(matches(specOf("Player"), playerTarget(false)));
    EXPECT_FALSE(matches(specOf("Player"), permanentTarget()));
}

TEST(PlayersAsTargetsSpecTest, YouAlongsideACardSelector)
{
    const TriggerSpec spec = specOf("You,Creature.YouCtrl+inZoneBattlefield");
    EXPECT_TRUE(matches(spec, playerTarget(true)));
    EXPECT_FALSE(matches(spec, playerTarget(false)));
    EXPECT_TRUE(matches(spec, permanentTarget()));
}

TEST(PlayersAsTargetsSpecTest, CardSelectorNeverMatchesAPlayer)
{
    const TriggerSpec spec = specOf("Card.Self");
    EXPECT_FALSE(matches(spec, playerTarget(true)));
}

TEST(PlayersAsTargetsSpecTest, InZoneBattlefieldIsRead)
{
    const TriggerSpec spec = specOf("Creature.YouCtrl+inZoneBattlefield");
    EXPECT_TRUE(spec.unsupported.isEmpty());
    EXPECT_FALSE(spec.targetsPlayers);
    EXPECT_TRUE(matches(spec, permanentTarget()));
}

TEST(PlayersAsTargetsSpecTest, UnknownTermStillRefuses)
{
    EXPECT_FALSE(specOf("You,Bogus.Thing").unsupported.isEmpty());
}

namespace
{
QStringList linkReasons(const char *line)
{
    return checkAbilityLink(ScriptAbility::parse(QString::fromLatin1(line)));
}
} // namespace

TEST(PlayersAsTargetsSpecTest, PlayerCounterOnTargetedPlayerIsSupported)
{
    for (const char *line : {"DB$ PutCounter | ValidTgts$ Player | CounterType$ POISON | CounterNum$ 2",
                             "DB$ PutCounter | ValidTgts$ Opponent | CounterType$ POISON | CounterNum$ 1",
                             "DB$ PutCounter | ValidTgts$ Player | CounterType$ ENERGY | CounterNum$ 3"}) {
        EXPECT_TRUE(linkReasons(line).isEmpty()) << line << ": " << linkReasons(line).join(",").toStdString();
    }
}

TEST(PlayersAsTargetsSpecTest, PlayerCounterOnPlayerOrCreatureStaysManual)
{
    EXPECT_FALSE(linkReasons("DB$ PutCounter | ValidTgts$ Any | CounterType$ POISON | CounterNum$ 1").isEmpty());
    EXPECT_FALSE(linkReasons("DB$ PutCounter | ValidTgts$ Player | CounterType$ P1P1 | CounterNum$ 1").isEmpty())
        << "a card counter kind can't go on a player";
    EXPECT_FALSE(linkReasons("DB$ PutCounter | ValidTgts$ Player | CounterType$ Any | CounterNum$ 1").isEmpty());
}
