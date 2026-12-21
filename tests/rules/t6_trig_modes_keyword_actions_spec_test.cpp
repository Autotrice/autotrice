// T6-TRIG-MODES-KEYWORD-ACTIONS: the second pass over the keyword-action trigger modes. GiveGift reads the player
// who gave the gift (the gift a spell promised at cast time is given during its resolve). The modes whose keyword
// action the server still does not perform (plot, solve a Case, champion, bend, enlist, evolve, mentor, a new game,
// train) stay refused with their mode reason until the mechanic exists; the last test records exactly that and is
// meant to be flipped by the slice that implements each one. Scripts are made-up cards.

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

} // namespace

// Jolly Gerbils: Mode$ GiveGift with ValidPlayer$ You.
TEST(TrainT6TrigModesKeywordActions, GiveGiftJudgesTheGivingPlayer)
{
    const TriggerSpec spec = specOf("Mode$ GiveGift | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ X");
    EXPECT_TRUE(spec.unsupported.isEmpty()) << spec.unsupported.join(", ").toStdString();
    EXPECT_TRUE(spec.matches(TriggerSpec::Event::GiveGift));
    EXPECT_FALSE(spec.matches(TriggerSpec::Event::Proliferate));

    TriggerContext context;
    context.subjectIsController = true; // the watcher's controller gave the gift
    EXPECT_TRUE(ruleFor(TriggerSpec::Event::GiveGift).matches(spec, context));
    context.subjectIsController = false; // another player did
    EXPECT_FALSE(ruleFor(TriggerSpec::Event::GiveGift).matches(spec, context));

    // Without ValidPlayer$ every player matches, like the other player-subject modes.
    const TriggerSpec any = specOf("Mode$ GiveGift | Execute$ X");
    EXPECT_TRUE(any.unsupported.isEmpty()) << any.unsupported.join(", ").toStdString();
    EXPECT_EQ(any.player, TriggerSpec::PlayerFilter::Any);
    // A player word beyond You/Opponent keeps its parameter reason.
    EXPECT_EQ(specOf("Mode$ GiveGift | ValidPlayer$ Player.Chosen | Execute$ X").unsupported,
              QStringList{"trigger-param:GiveGift.ValidPlayer"});
}

// The whole corpus line passes the support check (parser plus Execute$ chain).
TEST(TrainT6TrigModesKeywordActions, GiveGiftCorpusLinePassesCheckSupport)
{
    const QString text = QStringLiteral("Name:Test Gerbils\nManaCost:1 W\nTypes:Creature Hamster\nPT:2/3\n"
                                        "T:Mode$ GiveGift | ValidPlayer$ You | TriggerZones$ Battlefield | "
                                        "Execute$ TrigDraw\nSVar:TrigDraw:DB$ Draw\n");
    const FaceSupport support = checkSupport(CardScript::parse(text).faces[0]);
    ASSERT_EQ(support.abilities.size(), 1);
    EXPECT_TRUE(support.abilities[0].supported) << support.abilities[0].reasons.join(", ").toStdString();
}

// A mode whose keyword action the server does not perform yet is refused with its mode reason, never accepted as a
// trigger that could not fire. Each line is the shape of a real card (the cards are named per reason).
TEST(TrainT6TrigModesKeywordActions, ModesNeedingUnheldKeywordStateStayRefused)
{
    struct Case
    {
        const char *line;
        const char *mode;
        const char *cards; // the corpus cards raising it
    };
    const Case cases[] = {
        {"Mode$ BecomesPlotted | ValidCard$ Card.Self | TriggerZones$ Exile | Execute$ X", "BecomesPlotted",
         "Aloe Alchemist, Longhorn Sharpshooter"},
        {"Mode$ CaseSolved | ValidPlayer$ You | ValidCard$ Case | Execute$ X | Secondary$ True | "
         "TriggerZones$ Battlefield",
         "CaseSolved", "Case File Auditor"},
        {"Mode$ Championed | ValidCard$ Faerie | ValidSource$ Card.Self | TriggerZones$ Battlefield | Execute$ X",
         "Championed", "Mistbind Clique"},
        {"Mode$ ElementalBend | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ X", "ElementalBend",
         "Avatar Aang"},
        {"Mode$ Enlisted | ValidCard$ Card.Self | TriggerZones$ Battlefield | Execute$ X", "Enlisted",
         "Benalish Knight-Counselor, Goblin Morale Sergeant, Guardian of New Benalia"},
        {"Mode$ Evolved | ValidCard$ Card.Self | TriggerZones$ Battlefield | Execute$ X", "Evolved",
         "Renegade Krasis, Watchful Radstag"},
        {"Mode$ Mentored | ValidSource$ Creature.EquippedBy | Execute$ X | TriggerZones$ Battlefield", "Mentored",
         "Aegis of the Legion"},
        {"Mode$ NewGame | TriggerZones$ Command | Execute$ X", "NewGame",
         "Elvish Champion Avatar, Ink-Eyes Servant of Oni Avatar, Maralen of the Mornsong Avatar, Seshiro the "
         "Anointed Avatar, Worldknit"},
        {"Mode$ Trains | ValidCard$ Card.Self | Execute$ X | TriggerZones$ Battlefield", "Trains",
         "Savior of Ollenbock"},
    };
    for (const Case &each : cases) {
        const TriggerSpec spec = specOf(QString::fromLatin1(each.line));
        EXPECT_FALSE(spec.unsupported.isEmpty()) << each.mode << " (" << each.cards << ") is supported now: flip it";
        EXPECT_TRUE(spec.unsupported.contains(QStringLiteral("trigger:") + QLatin1String(each.mode)))
            << each.mode << ": " << spec.unsupported.join(", ").toStdString();
    }
}
