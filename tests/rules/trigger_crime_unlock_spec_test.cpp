// W20-14 CRIME-UNLOCK: Mode$ CommitCrime and Mode$ FullyUnlock parse into their own events.
// Trigger lines are shaped like Forge's; the cards are made up.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/trigger_mode.h>
#include <libcockatrice/rules/trigger_spec.h>

using namespace rules;

namespace
{
TriggerSpec specOf(const QString &line)
{
    return TriggerSpec::parse(ScriptAbility::parse(line));
}
} // namespace

TEST(TriggerCrimeUnlock, CommitCrimeFormsAreSupported)
{
    const TriggerSpec you = specOf("Mode$ CommitCrime | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ X");
    EXPECT_EQ(you.event, TriggerSpec::Event::CommitCrime);
    EXPECT_TRUE(you.supported());
    EXPECT_EQ(you.player, TriggerSpec::PlayerFilter::You);

    const TriggerSpec limited =
        specOf("Mode$ CommitCrime | ValidPlayer$ You | TriggerZones$ Battlefield | ActivationLimit$ 1 | Execute$ X");
    EXPECT_TRUE(limited.supported());
    EXPECT_EQ(limited.activationLimit, 1);

    const TriggerSpec grave = specOf("Mode$ CommitCrime | ValidPlayer$ You | TriggerZones$ Graveyard | Execute$ X");
    EXPECT_TRUE(grave.supported());
    EXPECT_TRUE(grave.watchesFrom("grave"));
    EXPECT_FALSE(grave.watchesFrom("table"));

    const TriggerSpec turn = specOf("Mode$ CommitCrime | ValidPlayer$ You | PlayerTurn$ True | "
                                    "TriggerZones$ Battlefield | Execute$ X");
    EXPECT_TRUE(turn.supported());
    EXPECT_EQ(turn.turn, TriggerSpec::TurnFilter::YourTurn);

    const TriggerSpec opponent = specOf("Mode$ CommitCrime | ValidPlayer$ Opponent | TriggerZones$ Battlefield | "
                                        "Execute$ X");
    EXPECT_TRUE(opponent.supported());
    EXPECT_EQ(opponent.player, TriggerSpec::PlayerFilter::Opponent);

    const TriggerSpec any = specOf("Mode$ CommitCrime | TriggerZones$ Command | Execute$ X");
    EXPECT_TRUE(any.supported());
    EXPECT_EQ(any.player, TriggerSpec::PlayerFilter::Any);
    EXPECT_TRUE(any.watchesFrom("command"));
}

TEST(TriggerCrimeUnlock, CommitCrimeOddFormsStayManualWithAReason)
{
    // Player.Other is the opponents, the same word the ValidPlayer$ reader already accepts.
    const TriggerSpec who = specOf("Mode$ CommitCrime | ValidPlayer$ Player.Other | Execute$ X");
    EXPECT_EQ(who.player, TriggerSpec::PlayerFilter::Opponent);
    EXPECT_TRUE(who.supported()) << who.unsupported.join(",").toStdString();
    const TriggerSpec extra = specOf("Mode$ CommitCrime | ValidPlayer$ You | ValidCause$ Card | Execute$ X");
    EXPECT_TRUE(extra.unsupported.contains("trigger-param:CommitCrime.ValidCause"));
    // #2721 watches the hand; the ante zone has no watcher.
    const TriggerSpec hand = specOf("Mode$ CommitCrime | ValidPlayer$ You | TriggerZones$ Hand | Execute$ X");
    EXPECT_TRUE(hand.supported()) << hand.unsupported.join(",").toStdString();
    const TriggerSpec zone = specOf("Mode$ CommitCrime | ValidPlayer$ You | TriggerZones$ Ante | Execute$ X");
    EXPECT_TRUE(zone.unsupported.contains("trigger-param:CommitCrime.TriggerZones"))
        << zone.unsupported.join(",").toStdString();
}

TEST(TriggerCrimeUnlock, CommitCrimeMatchesByWhoAndWhoseTurn)
{
    const TriggerSpec you = specOf("Mode$ CommitCrime | ValidPlayer$ You | PlayerTurn$ True | Execute$ X");
    const TriggerEventRule *rule = TriggerModeRegistry::instance().ruleFor(TriggerSpec::Event::CommitCrime);
    ASSERT_NE(rule, nullptr);
    EXPECT_TRUE(rule->subjectIsPlayer);
    TriggerContext context;
    context.subjectIsController = true;
    context.controllerIsTurnPlayer = true;
    EXPECT_TRUE(rule->matches(you, context));
    context.controllerIsTurnPlayer = false;
    EXPECT_FALSE(rule->matches(you, context)) << "PlayerTurn$ True";
    context.controllerIsTurnPlayer = true;
    context.subjectIsController = false;
    EXPECT_FALSE(rule->matches(you, context)) << "another player's crime";
    const TriggerSpec opp = specOf("Mode$ CommitCrime | ValidPlayer$ Opponent | Execute$ X");
    EXPECT_TRUE(rule->matches(opp, context));
}

TEST(TriggerCrimeUnlock, FullyUnlockFormsAndItsOwnEvent)
{
    const TriggerSpec room = specOf("Mode$ FullyUnlock | ValidCard$ Card.Room | ValidPlayer$ You | Secondary$ True | "
                                    "TriggerZones$ Battlefield | Execute$ X");
    EXPECT_EQ(room.event, TriggerSpec::Event::FullyUnlock);
    EXPECT_TRUE(room.supported()) << room.unsupported.join(",").toStdString();
    const TriggerSpec grave = specOf("Mode$ FullyUnlock | ValidCard$ Card.Room | ValidPlayer$ You | Secondary$ True | "
                                     "TriggerZones$ Graveyard | OptionalDecider$ You | Execute$ X");
    EXPECT_TRUE(grave.supported());
    EXPECT_TRUE(grave.watchesFrom("grave"));

    const TriggerEventRule *rule = TriggerModeRegistry::instance().ruleFor(TriggerSpec::Event::FullyUnlock);
    ASSERT_NE(rule, nullptr);
    const TriggerEventRule *door = TriggerModeRegistry::instance().ruleFor(TriggerSpec::Event::DoorUnlocked);
    ASSERT_NE(door, nullptr);
    EXPECT_NE(rule, door);

    EXPECT_TRUE(specOf("Mode$ FullyUnlock | ValidCard$ Card.Room | ValidPlayer$ Opponent | Execute$ X")
                    .unsupported.contains("trigger-param:FullyUnlock.ValidPlayer"));
    EXPECT_FALSE(specOf("Mode$ FullyUnlock | ValidPlayer$ You | Execute$ X").supported()) << "no card filter";
    EXPECT_TRUE(specOf("Mode$ FullyUnlock | ValidCard$ Card.Room | Foo$ Bar | Execute$ X")
                    .unsupported.contains("trigger-param:FullyUnlock.Foo"));
}
