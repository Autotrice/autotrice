// C2b: global and conditional ETBTapped / ETBUntapped / LandTapped lines. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
CardFace face(const QString &line, const QString &svarName, const QString &svar)
{
    CardFace f;
    f.replacements.append(ScriptAbility::parse(line));
    f.svars.insert(svarName, svar);
    return f;
}

ReplacementSpec parse(const CardFace &f)
{
    return ReplacementSpec::parse(f, f.replacements[0]);
}

QString global(const QString &extra, const QString &svar)
{
    return QStringLiteral("Event$ Moved | ValidCard$ Permanent | Destination$ Battlefield | ") + extra +
           QStringLiteral("ReplaceWith$ ") + svar +
           QStringLiteral(" | ReplacementResult$ Updated | ActiveZones$ Battlefield");
}
} // namespace

TEST(EtbTappedGlobalSpecTest, HolderTappedGatesGlobalTappedLine)
{
    const ReplacementSpec s = parse(face(global("IsPresent$ Card.Self+tapped | ", "ETBTapped"), "ETBTapped",
                                         "DB$ Tap | ETB$ True | Defined$ ReplacedCard"));
    EXPECT_EQ(s.kind, ReplacementSpec::EntersTappedLine);
    EXPECT_EQ(s.entersTappedHolder(), ReplacementSpec::HolderState::Tapped);
    EXPECT_TRUE(s.isApplied());
}

TEST(EtbTappedGlobalSpecTest, HolderUntappedGatesGlobalUntappedLine)
{
    const ReplacementSpec s = parse(face(global("IsPresent$ Card.Self+untapped | ", "ETBUntapped"), "ETBUntapped",
                                         "DB$ Untap | ETB$ True | Defined$ ReplacedCard"));
    EXPECT_EQ(s.kind, ReplacementSpec::EntersUntappedLine);
    EXPECT_EQ(s.entersTappedHolder(), ReplacementSpec::HolderState::Untapped);
}

TEST(EtbTappedGlobalSpecTest, UngatedGlobalLineHasNoHolderState)
{
    const ReplacementSpec s =
        parse(face(global("", "ETBTapped"), "ETBTapped", "DB$ Tap | ETB$ True | Defined$ ReplacedCard"));
    EXPECT_EQ(s.kind, ReplacementSpec::EntersTappedLine);
    EXPECT_EQ(s.entersTappedHolder(), ReplacementSpec::HolderState::Any);
}

TEST(EtbTappedGlobalSpecTest, OtherIsPresentStaysManual)
{
    const ReplacementSpec s = parse(face(global("IsPresent$ Creature.YouCtrl | ", "ETBTapped"), "ETBTapped",
                                         "DB$ Tap | ETB$ True | Defined$ ReplacedCard"));
    EXPECT_EQ(s.kind, ReplacementSpec::Unsupported);
}

TEST(EtbTappedGlobalSpecTest, NotYourTurnLandTapped)
{
    const QString line = "Event$ Moved | ValidCard$ Card.Self | Destination$ Battlefield | ReplaceWith$ LandTapped | "
                         "ReplacementResult$ Updated";
    const ReplacementSpec s =
        parse(face(line, "LandTapped", "DB$ Tap | Defined$ Self | ETB$ True | ConditionPlayerTurn$ False"));
    EXPECT_EQ(s.kind, ReplacementSpec::SelfEntersTapped);
    EXPECT_EQ(s.enterTapped().mode, ReplacementSpec::EnterTapped::ConditionNotYourTurn);

    // The "only on your turn" polarity and unknown extras stay manual.
    EXPECT_EQ(parse(face(line, "LandTapped", "DB$ Tap | Defined$ Self | ETB$ True | ConditionPlayerTurn$ True")).kind,
              ReplacementSpec::Unsupported);
    EXPECT_EQ(
        parse(face(line, "LandTapped", "DB$ Tap | Defined$ Self | ETB$ True | ConditionPlayerTurn$ False | Bogus$ 1"))
            .kind,
        ReplacementSpec::Unsupported);
}
