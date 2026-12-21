// S1-I: Retire legacy ignored-replacements list (Counter, LoseMana, BeginPhase, BeginTurn are no longer inert;
// only GameLoss and GameWin stay inert).
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/begin_phase_skip.h>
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
        {"Event$ LoseMana | ValidPlayer$ You | ReplaceWith$ ConvertMana | ActiveZones$ Battlefield",
         ReplacementSpec::LoseManaEvent, "replacement:LoseMana.ConvertMana", false},
        {"Event$ BeginTurn | ActiveZones$ Battlefield | ExtraTurn$ True | Skip$ True", ReplacementSpec::BeginTurnEvent,
         "replacement:BeginTurn", false},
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
}

TEST(ReplacementIgnoreRetireTest, SelfCantBeCounteredIsAnAppliedLine)
{
    const char *line = "Event$ Counter | ValidCard$ Card.Self | ValidSA$ Spell | IsPresent$ Card | Layer$ CantHappen";
    const ReplacementSpec spec = parseReplacement(line);
    EXPECT_FALSE(spec.isInert()) << line;
    EXPECT_TRUE(spec.isApplied()) << line;
    EXPECT_EQ(spec.kind, ReplacementSpec::SelfCantBeCountered) << line;
    EXPECT_EQ(spec.events, ReplacementSpec::CounterEvent) << line;
    EXPECT_TRUE(spec.selfOnly) << line;

    const FaceSupport s = supportForReplacement(line);
    EXPECT_FALSE(s.vetoed) << line;
    EXPECT_FALSE(s.vetoedByReplacement) << line;
    EXPECT_TRUE(s.vetoReasons.isEmpty()) << line;
}

TEST(ReplacementIgnoreRetireTest, BeginPhaseSkipIsReadByItsOwnReaderAndDoesNotVeto)
{
    const char *line = "Event$ BeginPhase | ActiveZones$ Battlefield | ValidPlayer$ You | Phase$ Untap | Skip$ True";
    const ReplacementSpec spec = parseReplacement(line);
    EXPECT_FALSE(spec.isInert()) << line;
    // ReplacementSpec leaves the skip to BeginPhaseSkip, so the spec stays Unsupported but the face does not veto.
    EXPECT_FALSE(spec.isApplied()) << line;
    EXPECT_EQ(spec.kind, ReplacementSpec::Unsupported) << line;
    EXPECT_EQ(spec.events, ReplacementSpec::BeginPhaseEvent) << line;
    EXPECT_TRUE(BeginPhaseSkip::parse(ScriptAbility::parse(QString::fromLatin1(line))).supported) << line;

    const FaceSupport s = supportForReplacement(line);
    EXPECT_FALSE(s.vetoed) << line;
    EXPECT_FALSE(s.vetoedByReplacement) << line;
    EXPECT_TRUE(s.vetoReasons.isEmpty()) << line;
}

TEST(ReplacementIgnoreRetireTest, GameLossShieldIsReadAndGameWinStaysInert)
{
    const char *loss = "Event$ GameLoss | ActiveZones$ Battlefield | ValidPlayer$ You | Layer$ CantHappen";
    const ReplacementSpec shield = parseReplacement(loss);
    EXPECT_FALSE(shield.isInert()) << loss;
    EXPECT_TRUE(shield.isApplied()) << loss; // the can't-lose layer, S5c
    EXPECT_EQ(shield.kind, ReplacementSpec::GameLossShieldLine) << loss;
    EXPECT_EQ(shield.events, 0) << loss;
    {
        const FaceSupport s = supportForReplacement(loss);
        EXPECT_FALSE(s.vetoed) << loss;
        EXPECT_FALSE(s.vetoedByReplacement) << loss;
        EXPECT_TRUE(s.vetoReasons.isEmpty()) << loss;
    }

    const char *win = "Event$ GameWin | ActiveZones$ Battlefield | ValidPlayer$ Opponent | Layer$ CantHappen";
    const ReplacementSpec notice = parseReplacement(win);
    EXPECT_TRUE(notice.isInert()) << win;
    EXPECT_EQ(notice.kind, ReplacementSpec::Inert) << win;
    EXPECT_EQ(notice.events, 0) << win;
    {
        const FaceSupport s = supportForReplacement(win);
        EXPECT_FALSE(s.vetoed) << win;
        EXPECT_FALSE(s.vetoedByReplacement) << win;
        EXPECT_TRUE(s.vetoReasons.isEmpty()) << win;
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
