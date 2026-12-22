// t8-281 trigger matching small single-effect pieces (part 1): trigger modes whose event the server raises for a
// single small effect. Part 1 reads Foretell and PayLife; the modes the rest of the split owns stay refused with
// their own reason until their part lands. Scripts are made-up cards.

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
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nT:") + trigger + QLatin1Char('\n') +
                         svars;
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

// Dream Devourer: Mode$ Foretell | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigPump
TEST(T8_281TriggerMatchingSmallSingleEffectPiecesP1, ForetellJudgesThePlayerWhoForetold)
{
    const TriggerSpec spec =
        specOf("Mode$ Foretell | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigPump");
    EXPECT_TRUE(spec.unsupported.isEmpty()) << spec.unsupported.join(", ").toStdString();
    EXPECT_TRUE(spec.matches(TriggerSpec::Event::Foretell));
    EXPECT_FALSE(spec.matches(TriggerSpec::Event::PayLife));

    const TriggerEventRule &rule = ruleFor(TriggerSpec::Event::Foretell);
    TriggerContext context;
    context.subjectIsController = true; // the watcher's controller foretold the card
    EXPECT_TRUE(rule.matches(spec, context));
    context.subjectIsController = false; // another player did
    EXPECT_FALSE(rule.matches(spec, context));

    // Without ValidPlayer$ every player matches, like the other player-subject modes.
    const TriggerSpec any = specOf("Mode$ Foretell | Execute$ X");
    EXPECT_TRUE(any.unsupported.isEmpty()) << any.unsupported.join(", ").toStdString();
    EXPECT_EQ(any.player, TriggerSpec::PlayerFilter::Any);
    // A player word beyond You/Opponent keeps its parameter reason.
    EXPECT_EQ(specOf("Mode$ Foretell | ValidPlayer$ Player.Chosen | Execute$ X").unsupported,
              QStringList{"trigger-param:Foretell.ValidPlayer"});
}

TEST(T8_281TriggerMatchingSmallSingleEffectPiecesP1, ForetellCorpusLinePassesCheckSupport)
{
    const FaceSupport support = supportOf(
        "Mode$ Foretell | ValidPlayer$ You | Execute$ TrigPump | TriggerZones$ Battlefield",
        "SVar:TrigPump:DB$ Pump | Defined$ Self | NumAtt$ +2\n");
    ASSERT_FALSE(support.abilities.isEmpty());
    EXPECT_TRUE(support.abilities[0].supported) << support.abilities[0].reasons.join(", ").toStdString();
}

// Font of Agonies: Mode$ PayLife | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigPutCounter, with
// TriggerCount$LifeAmount as the counter amount.
TEST(T8_281TriggerMatchingSmallSingleEffectPiecesP1, PayLifeCarriesTheLifeAmount)
{
    const TriggerSpec spec =
        specOf("Mode$ PayLife | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigPutCounter");
    EXPECT_TRUE(spec.unsupported.isEmpty()) << spec.unsupported.join(", ").toStdString();
    EXPECT_TRUE(spec.matches(TriggerSpec::Event::PayLife));
    EXPECT_FALSE(spec.matches(TriggerSpec::Event::Foretell));

    const TriggerEventRule &rule = ruleFor(TriggerSpec::Event::PayLife);
    TriggerContext context;
    context.subjectIsController = true;
    EXPECT_TRUE(rule.matches(spec, context));
    context.subjectIsController = false;
    EXPECT_FALSE(rule.matches(spec, context));

    const FaceSupport support =
        supportOf("Mode$ PayLife | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigPutCounter",
                  "SVar:TrigPutCounter:DB$ PutCounter | Defined$ Self | CounterType$ BLOOD | CounterNum$ X\n"
                  "SVar:X:TriggerCount$LifeAmount\n");
    ASSERT_FALSE(support.abilities.isEmpty());
    EXPECT_TRUE(support.abilities[0].supported) << support.abilities[0].reasons.join(", ").toStdString();
}

// Elvish Champion Avatar / Worldknit: Mode$ NewGame | TriggerZones$ Command | Execute$ ... | Static$ True
TEST(T8_281TriggerMatchingSmallSingleEffectPiecesP1, NewGameIsTheStartOfTheGame)
{
    const TriggerSpec spec = specOf("Mode$ NewGame | TriggerZones$ Command | Execute$ TrigToken | Static$ True");
    EXPECT_TRUE(spec.unsupported.isEmpty()) << spec.unsupported.join(", ").toStdString();
    EXPECT_EQ(spec.event, TriggerSpec::Event::NewGame);
    EXPECT_TRUE(spec.watchZones.contains(QStringLiteral("command")));
    EXPECT_TRUE(spec.staticCleanup);
    // The server runs `Static$ True` NewGame lines at game start, without the stack.
    EXPECT_TRUE(spec.staticRuns);

    const TriggerEventRule &rule = ruleFor(TriggerSpec::Event::NewGame);
    TriggerContext context;
    EXPECT_TRUE(rule.matches(spec, context));

    // A line that uses the stack is offered like any other event.
    const TriggerSpec onStack = specOf("Mode$ NewGame | TriggerZones$ Command | Execute$ X");
    EXPECT_TRUE(onStack.unsupported.isEmpty()) << onStack.unsupported.join(", ").toStdString();
    EXPECT_TRUE(onStack.matches(TriggerSpec::Event::NewGame));
    EXPECT_FALSE(onStack.matches(TriggerSpec::Event::Foretell));
    EXPECT_TRUE(rule.matches(onStack, context));

    // The start of the game belongs to every player: You and any match, Opponent names nobody.
    EXPECT_TRUE(rule.matches(specOf("Mode$ NewGame | ValidPlayer$ You | Execute$ X"), context));
    EXPECT_FALSE(rule.matches(specOf("Mode$ NewGame | ValidPlayer$ Opponent | Execute$ X"), context));
}

// The reasons this part does not read stay refused with their own mode reason, never accepted as a trigger that
// could not fire. Each line is the shape of a real card (the cards are named per reason).
TEST(T8_281TriggerMatchingSmallSingleEffectPiecesP1, UnreadModesStayRefused)
{
    struct Case
    {
        const char *line;
        const char *mode;
        const char *cards; // the corpus cards raising it
    };
    const Case cases[] = {
        {"Mode$ Forage | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ X", "Forage",
         "Corpseberry Cultivator"},
        {"Mode$ PayCumulativeUpkeep | ValidCard$ Card.Self | Paid$ True | Execute$ X", "PayCumulativeUpkeep",
         "Balduvian Fallen, Heart of Bogardan, Hibernation's End"},
        {"Mode$ Vote | TriggerZones$ Battlefield | Execute$ X | List$ OppVotedSame,OppVotedDiff", "Vote",
         "Erestor of the Council, Grudge Keeper, Model of Unity"},
    };
    for (const Case &each : cases) {
        const TriggerSpec spec = specOf(QString::fromLatin1(each.line));
        EXPECT_FALSE(spec.unsupported.isEmpty()) << each.mode << " (" << each.cards << ") is supported now: flip it";
        EXPECT_TRUE(spec.unsupported.contains(QStringLiteral("trigger:") + QLatin1String(each.mode)))
            << each.mode << ": " << spec.unsupported.join(", ").toStdString();
    }
}
