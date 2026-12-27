// G6-L1: rules::asksAtResolve, the link fact built on plainBeforePause plus Optional$ / UnlessCost$ / Charm /
// GenericChoice, and rules::voteWaitsFor, which replaced #4251's seven-API whitelist (neverAsksAtResolveTime). The
// switch is behaviour-neutral: voteWaitsFor gives the old whitelist's answer for every API the whitelist named and
// every API plainBeforePause lists, and the APIs where asksAtResolve alone would answer differently are pinned here.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/paused_pick.h>

using namespace rules;

namespace
{
/// The seven APIs #4251's whitelist called quiet.
const QStringList kWhitelist = {"BlankLine", "GainLife", "LoseLife", "Draw", "Planeswalk", "ChaosEnsues", "Cleanup"};

/// Every API plainBeforePause lists at the time of G6-L1.
const QStringList kPlain = {
    "ChangeZone",
    "ChangeZoneAll",
    "Destroy",
    "DestroyAll",
    "Token",
    "DealDamage",
    "DamageAll",
    "Draw",
    "GainLife",
    "Tap",
    "LoseLife",
    "Untap",
    "Pump",
    "PumpAll",
    "Cleanup",
    "PutCounter",
    "PutCounterAll",
    "RemoveCounter",
    "Mill",
    "Dig",
    "Discard",
    "Sacrifice",
    "Scry",
    "Surveil",
    "DamageResolve",
    "Nothing",
    "TargetOnly",
    "BecomeMonarch",
    "TakeInitiative",
    "MakeCard",
    "Draft",
    "Seek",
    "CopySpellAbility",
    "CopyPermanent",
    "Goad",
    "Animate",
    "ChooseCard",
    "ImmediateTrigger",
    "DigUntil",
    "Play",
};

/// A few APIs neither list names: both must call them asking.
const QStringList kNeither = {"Charm",    "GenericChoice", "Vote",   "FlipACoin",
                              "RollDice", "ChooseNumber",  "Repeat", "NoSuchApi"};

/// #4251's whitelist exactly as it was (server_card_effects.cpp, neverAsksAtResolveTime), negated: the oracle.
bool oldAsks(const ScriptAbility &earlier)
{
    return !(kWhitelist.contains(earlier.api) && !earlier.has(QStringLiteral("Optional")) &&
             !earlier.has(QStringLiteral("UnlessCost")));
}

QList<ScriptAbility> variants(const QString &api)
{
    QList<ScriptAbility> out;
    out.append(ScriptAbility::parse(QStringLiteral("DB$ %1").arg(api)));
    out.append(ScriptAbility::parse(QStringLiteral("DB$ %1 | Optional$ True").arg(api)));
    out.append(ScriptAbility::parse(QStringLiteral("DB$ %1 | UnlessCost$ 2").arg(api)));
    out.append(ScriptAbility::parse(QStringLiteral("DB$ %1 | Optional$ True | UnlessCost$ 2").arg(api)));
    return out;
}

QString describe(const ScriptAbility &link)
{
    QStringList keys;
    for (const auto &p : link.params) {
        keys << p.first;
    }
    return link.api + QLatin1Char('[') + keys.join(',') + QLatin1Char(']');
}
} // namespace

TEST(AsksAtResolve, PlainListIsCurrent)
{
    for (const QString &api : kPlain) {
        EXPECT_TRUE(plainBeforePause(api)) << api.toStdString();
    }
    for (const QString &api : kNeither) {
        EXPECT_FALSE(plainBeforePause(api)) << api.toStdString();
    }
}

TEST(AsksAtResolve, FactReadsPlainBeforePauseAndModifiers)
{
    for (const QString &api : kPlain) {
        const auto v = variants(api);
        EXPECT_FALSE(asksAtResolve(v.at(0))) << api.toStdString();
        for (int i = 1; i < v.size(); ++i) {
            EXPECT_TRUE(asksAtResolve(v.at(i))) << describe(v.at(i)).toStdString();
        }
    }
    for (const QString &api : kNeither + QStringList{"BlankLine", "Planeswalk", "ChaosEnsues"}) {
        for (const auto &link : variants(api)) {
            EXPECT_TRUE(asksAtResolve(link)) << describe(link).toStdString();
        }
    }
}

TEST(AsksAtResolve, VoteWaitsForMatchesOldWhitelistEverywhere)
{
    QStringList apis = kWhitelist + kPlain + kNeither;
    apis.removeDuplicates();
    for (const QString &api : apis) {
        for (const auto &link : variants(api)) {
            EXPECT_EQ(voteWaitsFor(link), oldAsks(link)) << describe(link).toStdString();
        }
    }
}

/// The APIs where asksAtResolve alone would change the vote's answer. Each keeps the whitelist's answer until a
/// behaviour slice decides it with a test; this pins the list so a change to either side shows up here.
TEST(AsksAtResolve, DifferencesFromOldWhitelistArePinned)
{
    QStringList apis = kWhitelist + kPlain;
    apis.removeDuplicates();
    QStringList differ;
    for (const QString &api : apis) {
        const ScriptAbility bare = ScriptAbility::parse(QStringLiteral("DB$ %1").arg(api));
        if (asksAtResolve(bare) != oldAsks(bare)) {
            differ << api;
        }
        // With Optional$ or UnlessCost$ both always ask.
        for (const auto &link : variants(api).mid(1)) {
            EXPECT_TRUE(asksAtResolve(link) && oldAsks(link)) << describe(link).toStdString();
        }
    }
    QStringList expected = {"BlankLine", "Planeswalk", "ChaosEnsues"}; // quiet to the whitelist, not plain
    for (const QString &api : kPlain) {
        if (!QStringList{"GainLife", "LoseLife", "Draw", "Cleanup"}.contains(api)) {
            expected << api; // plain, but the whitelist made the vote wait for it
        }
    }
    differ.sort();
    expected.sort();
    EXPECT_EQ(differ, expected) << differ.join(' ').toStdString();
    EXPECT_EQ(expected.size(), 39);
}
