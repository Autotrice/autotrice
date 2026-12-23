// S1-I: Retire legacy ignored-replacements list (Counter, LoseMana, BeginPhase, BeginTurn are no longer inert;
// only GameLoss and GameWin stay inert).
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
ReplacementSpec parseReplacement(const char *line)
{
    CardFace face;
    face.replacements.append(ScriptAbility::parse(QString::fromLatin1(line)));
    return ReplacementSpec::parse(face, face.replacements[0]);
}

FaceSupport supportForReplacement(const char *line)
{
    CardFace face;
    face.replacements.append(ScriptAbility::parse(QString::fromLatin1(line)));
    return checkSupport(face);
}
} // namespace

TEST(ReplacementIgnoreRetireTest, OnlyGameLossAndGameWinRemainInert)
{
    const QSet<QString> &inert = ReplacementSpec::inertEvents();
    EXPECT_EQ(inert.size(), 2);
    EXPECT_TRUE(inert.contains(QStringLiteral("GameLoss")));
    EXPECT_TRUE(inert.contains(QStringLiteral("GameWin")));

    for (const char *retired : {"Counter", "LoseMana", "BeginPhase", "BeginTurn", "ProduceMana"}) {
        EXPECT_FALSE(inert.contains(QString::fromLatin1(retired))) << retired;
    }
}

TEST(ReplacementIgnoreRetireTest, RetiredEventsAreUnsupportedAndVetoFaces)
{
    struct Case
    {
        const char *line;
        int expectedEvent;
        const char *expectedReason;
        bool expectedSelfOnly;
    };
    const Case cases[] = {
        {"Event$ Counter | ActiveZones$ Battlefield | ValidSA$ Spell | ReplaceWith$ Nothing",
         ReplacementSpec::CounterEvent, "replacement:Counter.Nothing", false},
        // A self can't-be-countered line outside the battlefield stays manual (the IsPresent$ form on the
        // battlefield is automated by #1793; see below).
        {"Event$ Counter | ValidCard$ Card.Self | ValidSA$ Spell | ActiveZones$ Graveyard | Layer$ CantHappen",
         ReplacementSpec::CounterEvent, "replacement:Counter", true},
        {"Event$ LoseMana | ValidPlayer$ You | ReplaceWith$ ConvertMana | ActiveZones$ Battlefield",
         ReplacementSpec::LoseManaEvent, "replacement:LoseMana.ConvertMana", false},
        // A skip gated on an unread CheckSVar$ stays manual (the plain skip is automated by #1810; see below).
        {"Event$ BeginPhase | ActiveZones$ Battlefield | ValidPlayer$ You | Phase$ Untap | Skip$ True | CheckSVar$ X",
         ReplacementSpec::BeginPhaseEvent, "replacement:BeginPhase", false},
        // A turn skip with a body stays manual (the plain extra-turn skip is automated by #2424; see below).
        {"Event$ BeginTurn | ActiveZones$ Battlefield | ValidPlayer$ You | Optional$ True | ReplaceWith$ DBUntap",
         ReplacementSpec::BeginTurnEvent, "replacement:BeginTurn.DBUntap", false},
    };

    for (const Case &c : cases) {
        const ReplacementSpec spec = parseReplacement(c.line);
        EXPECT_FALSE(spec.isInert()) << c.line;
        EXPECT_FALSE(spec.isApplied()) << c.line;
        EXPECT_EQ(spec.kind, ReplacementSpec::Unsupported) << c.line;
        EXPECT_EQ(spec.events, c.expectedEvent) << c.line;
        EXPECT_EQ(spec.selfOnly, c.expectedSelfOnly) << c.line;
        EXPECT_EQ(spec.reason(), QString::fromLatin1(c.expectedReason)) << c.line;

        const FaceSupport s = supportForReplacement(c.line);
        EXPECT_TRUE(s.vetoed) << c.line;
        EXPECT_TRUE(s.vetoedByReplacement) << c.line;
        EXPECT_FALSE(s.vetoedByStatic) << c.line;
        EXPECT_TRUE(s.vetoReasons.contains(QString::fromLatin1(c.expectedReason))) << c.line;
    }

    // automated by #1793: a conditional self can't-be-countered line is applied by the counter gate.
    {
        const char *line =
            "Event$ Counter | ValidCard$ Card.Self | ValidSA$ Spell | IsPresent$ Card | Layer$ CantHappen";
        const ReplacementSpec spec = parseReplacement(line);
        EXPECT_EQ(spec.kind, ReplacementSpec::SelfCantBeCountered) << line;
        EXPECT_TRUE(spec.isApplied()) << line;
        EXPECT_FALSE(supportForReplacement(line).vetoed) << line;
    }
    // automated by #1810: a plain "skip your untap step" line stays Unsupported as a spec but is applied by
    // Server_Game::takePhaseSkip (BeginPhaseSkip), so it does not veto the face.
    {
        const char *line =
            "Event$ BeginPhase | ActiveZones$ Battlefield | ValidPlayer$ You | Phase$ Untap | Skip$ True";
        EXPECT_EQ(parseReplacement(line).kind, ReplacementSpec::Unsupported) << line;
        const FaceSupport s = supportForReplacement(line);
        EXPECT_FALSE(s.vetoed) << line;
        EXPECT_FALSE(s.vetoedByReplacement) << line;
    }
    // automated by #2424: an extra-turn skip is an ExtraTurnSkipLine, applied by Server_Game::nextTurn.
    {
        const char *line = "Event$ BeginTurn | ActiveZones$ Battlefield | ExtraTurn$ True | Skip$ True";
        const ReplacementSpec spec = parseReplacement(line);
        EXPECT_EQ(spec.kind, ReplacementSpec::ExtraTurnSkipLine) << line;
        EXPECT_FALSE(supportForReplacement(line).vetoed) << line;
    }
}

TEST(ReplacementIgnoreRetireTest, GameLossAndGameWinStayInertAndDoNotVeto)
{
    // A GameLoss line the shield reader does not read (outside the battlefield) stays an inert notice, and so does a
    // GameWin line it does not read.
    for (const char *line : {"Event$ GameLoss | ActiveZones$ Graveyard | ValidPlayer$ You | Layer$ CantHappen",
                             "Event$ GameWin | ActiveZones$ Graveyard | ValidPlayer$ Opponent | Layer$ CantHappen"}) {
        const ReplacementSpec spec = parseReplacement(line);
        EXPECT_TRUE(spec.isInert()) << line;
        EXPECT_EQ(spec.kind, ReplacementSpec::Inert) << line;
        EXPECT_EQ(spec.events, 0) << line;

        const FaceSupport s = supportForReplacement(line);
        EXPECT_FALSE(s.vetoed) << line;
        EXPECT_FALSE(s.vetoedByReplacement) << line;
        EXPECT_TRUE(s.vetoReasons.isEmpty()) << line;
    }

    // automated by #1810: a battlefield "you can't lose the game" line is the applied GameLoss shield.
    {
        const char *line = "Event$ GameLoss | ActiveZones$ Battlefield | ValidPlayer$ You | Layer$ CantHappen";
        const ReplacementSpec spec = parseReplacement(line);
        EXPECT_EQ(spec.kind, ReplacementSpec::GameLossShieldLine) << line;
        EXPECT_TRUE(spec.isApplied()) << line;
        EXPECT_FALSE(supportForReplacement(line).vetoed) << line;
    }

    // the same for a battlefield "your opponents can't win the game" line and the GameWin shield.
    {
        const char *line = "Event$ GameWin | ActiveZones$ Battlefield | ValidPlayer$ Opponent | Layer$ CantHappen";
        const ReplacementSpec spec = parseReplacement(line);
        EXPECT_EQ(spec.kind, ReplacementSpec::GameWinShieldLine) << line;
        EXPECT_TRUE(spec.isApplied()) << line;
        EXPECT_FALSE(supportForReplacement(line).vetoed) << line;
    }
}

TEST(ReplacementIgnoreRetireTest, UnreadableOtherEventsAreUnsupportedAndVeto)
{
    for (const char *line :
         {"Event$ Transform | ValidCard$ Card.Self | Layer$ CantHappen",
          "Event$ RollDice | ValidPlayer$ You | ReplaceWith$ Reroll",
          "Event$ CreateToken | ActiveZones$ Battlefield | ValidToken$ Creature | ReplaceWith$ Other",
          "Event$ AddCounter | ActiveZones$ Battlefield | ValidPlayer$ Opponent | ReplaceWith$ Rep"}) {
        const ReplacementSpec spec = parseReplacement(line);
        EXPECT_FALSE(spec.isInert()) << line;
        EXPECT_EQ(spec.kind, ReplacementSpec::Unsupported) << line;

        const FaceSupport s = supportForReplacement(line);
        EXPECT_TRUE(s.vetoed) << line;
        EXPECT_TRUE(s.vetoedByReplacement) << line;
    }
}
