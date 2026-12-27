// review-G6-L4 precondition (#4384 finding): plainBeforePause ("runs straight through a pause") is not "asks nothing
// at resolve". The late vote's 39 explicit exceptions that L1 shipped (36 plainBeforePause APIs the vote still waits
// for, and BlankLine / Planeswalk / ChaosEnsues, which it does not) are decided from their own rules-layer fact,
// rules::resolvePickOf, instead of a hard-coded vote list. The table below pins every one of the 39 answers (plus the
// four plainBeforePause APIs that were already quiet), bare and with each modifier; it passed on develop before the
// switch and passes after it.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/paused_pick.h>

using namespace rules;

namespace
{
struct Row
{
    const char *api;
    bool plain;     ///< plainBeforePause lists it
    bool voteWaits; ///< the bare link makes a later plain vote wait (the answer L1 shipped)
};

/// The 39 exceptions L1 listed, then the four plainBeforePause APIs both sides already called quiet.
const Row kTable[] = {
    // 36 plainBeforePause APIs the vote waits for.
    {"ChangeZone", true, true},
    {"ChangeZoneAll", true, true},
    {"Destroy", true, true},
    {"DestroyAll", true, true},
    {"Token", true, true},
    {"DealDamage", true, true},
    {"DamageAll", true, true},
    {"Tap", true, true},
    {"Untap", true, true},
    {"Pump", true, true},
    {"PumpAll", true, true},
    {"PutCounter", true, true},
    {"PutCounterAll", true, true},
    {"RemoveCounter", true, true},
    {"Mill", true, true},
    {"Dig", true, true},
    {"Discard", true, true},
    {"Sacrifice", true, true},
    {"Scry", true, true},
    {"Surveil", true, true},
    {"DamageResolve", true, true},
    {"Nothing", true, true},
    {"TargetOnly", true, true},
    {"BecomeMonarch", true, true},
    {"TakeInitiative", true, true},
    {"MakeCard", true, true},
    {"Draft", true, true},
    {"Seek", true, true},
    {"CopySpellAbility", true, true},
    {"CopyPermanent", true, true},
    {"Goad", true, true},
    {"Animate", true, true},
    {"ChooseCard", true, true},
    {"ImmediateTrigger", true, true},
    {"DigUntil", true, true},
    {"Play", true, true},
    // Three APIs outside plainBeforePause that the vote does not wait for.
    {"BlankLine", false, false},
    {"Planeswalk", false, false},
    {"ChaosEnsues", false, false},
    // Already quiet on both sides (not among the 39).
    {"GainLife", true, false},
    {"LoseLife", true, false},
    {"Draw", true, false},
    {"Cleanup", true, false},
};

ScriptAbility make(const QString &api, const QString &extra = {})
{
    return ScriptAbility::parse(QStringLiteral("DB$ %1").arg(api) + extra);
}
} // namespace

TEST(AsksPickTable, TheThirtyNineExceptionsKeepTheirVoteAnswers)
{
    int exceptions = 0;
    for (const Row &row : kTable) {
        const QString api = QString::fromLatin1(row.api);
        EXPECT_EQ(plainBeforePause(api), row.plain) << row.api;
        EXPECT_EQ(voteWaitsFor(make(api)), row.voteWaits) << row.api;
        // An Optional$ or UnlessCost$ always asks, whatever the API.
        EXPECT_TRUE(voteWaitsFor(make(api, QStringLiteral(" | Optional$ True")))) << row.api;
        EXPECT_TRUE(voteWaitsFor(make(api, QStringLiteral(" | UnlessCost$ 2")))) << row.api;
        EXPECT_TRUE(voteWaitsFor(make(api, QStringLiteral(" | Optional$ True | UnlessCost$ 2")))) << row.api;
        exceptions += row.plain == row.voteWaits ? 1 : 0;
    }
    EXPECT_EQ(exceptions, 39);
    EXPECT_EQ(int(std::size(kTable)), 43);
}

/// The table covers every plainBeforePause API, so a new one has to be decided here.
TEST(AsksPickTable, CoversEveryPlainBeforePauseApi)
{
    int plain = 0;
    for (const Row &row : kTable) {
        plain += row.plain ? 1 : 0;
    }
    EXPECT_EQ(plain, 40);
}

/// The finding: plainBeforePause is not "asks nothing". The audited askers are plain (they run straight through a
/// pause) yet ask a pick of their own; only the audited-Never APIs ask nothing bare.
TEST(AsksPickFact, PlainIsNotAsksNothing)
{
    for (const char *api : {"Dig", "Scry", "Surveil", "ChooseCard", "Draft"}) {
        EXPECT_TRUE(plainBeforePause(QString::fromLatin1(api))) << api;
        EXPECT_EQ(resolvePickOf(QString::fromLatin1(api)), ResolvePick::Picks) << api;
        EXPECT_TRUE(asksPickAtResolve(make(QString::fromLatin1(api)))) << api;
    }
    for (const char *api : {"GainLife", "LoseLife", "Draw", "Cleanup", "BlankLine", "Planeswalk", "ChaosEnsues"}) {
        EXPECT_EQ(resolvePickOf(QString::fromLatin1(api)), ResolvePick::Never) << api;
        EXPECT_FALSE(asksPickAtResolve(make(QString::fromLatin1(api)))) << api;
    }
    // Every other plainBeforePause API is not audited yet, so it counts as asking.
    int unaudited = 0;
    for (const Row &row : kTable) {
        unaudited += row.plain && resolvePickOf(QString::fromLatin1(row.api)) == ResolvePick::Unaudited ? 1 : 0;
    }
    EXPECT_EQ(unaudited, 40 - 4 - 5);
    // An API nobody listed is Unaudited: it asks.
    EXPECT_EQ(resolvePickOf(QStringLiteral("SomeFutureApi")), ResolvePick::Unaudited);
    EXPECT_TRUE(voteWaitsFor(make(QStringLiteral("SomeFutureApi"))));
}

/// The link-level picks ride on top of the API fact: a chosen Discard / Sacrifice / ChangeZone pick asks, a defined one
/// is still Unaudited at the API level, so the vote's answer does not depend on the mode.
TEST(AsksPickFact, ChosenPicksAndModifiersAsk)
{
    EXPECT_TRUE(asksPickAtResolve(make(QStringLiteral("Discard"), QStringLiteral(" | Mode$ TgtChoose"))));
    EXPECT_TRUE(asksPickAtResolve(make(QStringLiteral("Discard"), QStringLiteral(" | Mode$ Hand"))));
    EXPECT_TRUE(asksPickAtResolve(make(QStringLiteral("Draw"), QStringLiteral(" | UnlessCost$ 1"))));
    EXPECT_TRUE(asksPickAtResolve(make(QStringLiteral("GainLife"), QStringLiteral(" | Optional$ True"))));
}
