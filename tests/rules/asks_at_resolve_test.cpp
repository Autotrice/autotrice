// G6-L1: rules::asksAtResolve, the link fact built on plainBeforePause plus Optional$ / UnlessCost$ / Charm /
// GenericChoice and a chosen Discard / Sacrifice / ChangeZone pick (CR 608.2c), and rules::voteWaitsFor, which replaced
// #4251's seven-API whitelist. The switch is behaviour-neutral: voteWaitsFor gives the old whitelist's answer for every
// API the whitelist named and every API plainBeforePause lists, and the APIs where asksAtResolve alone would answer
// differently are pinned here.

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

/// #4251's whitelist exactly as it was (the deleted server_card_effects.cpp helper), negated: the oracle.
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
        // A bare Discard names no Mode$ Hand / Random, so someone picks the cards: see ChosenPicksAskAtResolve.
        EXPECT_EQ(asksAtResolve(v.at(0)), api == QLatin1String("Discard")) << api.toStdString();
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
        // A bare Discard is a chosen pick, so both ask; the rest of plain runs straight through.
        if (!QStringList{"GainLife", "LoseLife", "Draw", "Cleanup", "Discard"}.contains(api)) {
            expected << api; // plain, but the whitelist made the vote wait for it
        }
    }
    differ.sort();
    expected.sort();
    EXPECT_EQ(differ, expected) << differ.join(' ').toStdString();
    EXPECT_EQ(expected.size(), 38);
}

/// CR 608.2c: a Discard, Sacrifice or ChangeZone whose cards are chosen when it resolves asks its question then, though
/// it runs straight through a pause (plainBeforePause). One that asks nobody (a whole hand, a literal random discard,
/// the source itself, a defined card moved) stays quiet.
TEST(AsksAtResolve, ChosenPicksAskAtResolve)
{
    const QStringList asking = {
        "DB$ Discard | Defined$ You | NumCards$ 1 | Mode$ TgtChoose",
        "DB$ Discard | ValidTgts$ Opponent | NumCards$ 1 | Mode$ RevealYouChoose",
        "DB$ Sacrifice | Defined$ Player | SacValid$ Creature",
        "DB$ Sacrifice | Defined$ You | SacValid$ Permanent | Amount$ 2",
        "DB$ ChangeZone | Origin$ Library | Destination$ Hand | ChangeType$ Land.Basic | ChangeNum$ 1",
        "DB$ ChangeZone | Origin$ Hand | Destination$ Battlefield | ChangeType$ Creature | Hidden$ True",
        "DB$ ChangeZone | Origin$ Graveyard | Destination$ Hand | Hidden$ True | Chooser$ Opponent",
    };
    for (const QString &text : asking) {
        const ScriptAbility link = ScriptAbility::parse(text);
        EXPECT_TRUE(asksAtResolve(link)) << text.toStdString();
        EXPECT_TRUE(voteWaitsFor(link)) << text.toStdString(); // the vote waited for these before, and still does
    }
    const QStringList quiet = {
        "DB$ Discard | Defined$ You | Mode$ Hand",
        "DB$ Discard | Defined$ Player.Opponent | NumCards$ 1 | Mode$ Random",
        "DB$ Sacrifice | SacValid$ Self",
        "DB$ Sacrifice | Defined$ You | SacValid$ Creature | Random$ True | Amount$ 1",
        "DB$ ChangeZone | Defined$ Self | Origin$ Battlefield | Destination$ Hand",
        "DB$ ChangeZone | Defined$ Targeted | Origin$ Battlefield | Destination$ Exile",
    };
    for (const QString &text : quiet) {
        const ScriptAbility link = ScriptAbility::parse(text);
        EXPECT_FALSE(asksAtResolve(link)) << text.toStdString();
        EXPECT_TRUE(voteWaitsFor(link)) << text.toStdString(); // unchanged: the vote still waits (old whitelist)
    }
}
