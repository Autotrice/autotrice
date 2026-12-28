// G6-L1: rules::asksPickAtResolve, the one "asks at resolve" link fact (an audited-quiet API, Optional$ / UnlessCost$
// and a chosen Discard / Sacrifice / ChangeZone pick, CR 608.2c), and rules::voteWaitsFor, which replaced #4251's
// seven-API whitelist. The switch is behaviour-neutral: voteWaitsFor gives the old whitelist's answer for every API the
// whitelist named and every API plainBeforePause lists, and the APIs where plainBeforePause alone would answer
// differently are pinned here. review-G6: L1's separate asksAtResolve fact (no production caller) is retired; its
// cases are checked on asksPickAtResolve and chosenPickAtResolve.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/paused_pick.h>
#include <libcockatrice/rules/script_support.h>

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
    // A Discard always names a Mode$ in Forge's cardsfolder; TgtChoose is the form that asks.
    const QString base = api == QLatin1String("Discard") ? QStringLiteral("DB$ Discard | Mode$ TgtChoose")
                                                         : QStringLiteral("DB$ %1").arg(api);
    out.append(ScriptAbility::parse(base));
    out.append(ScriptAbility::parse(base + QStringLiteral(" | Optional$ True")));
    out.append(ScriptAbility::parse(base + QStringLiteral(" | UnlessCost$ 2")));
    out.append(ScriptAbility::parse(base + QStringLiteral(" | Optional$ True | UnlessCost$ 2")));
    return out;
}

/// The support check's reasons for @p link as a sorcery's spell ability (empty: supported).
QStringList spellReasons(const QString &link)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") + link + QLatin1Char('\n');
    QStringList out;
    for (const AbilitySupport &a : checkSupport(CardScript::parse(text).faces[0]).abilities) {
        out.append(a.reasons);
    }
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

TEST(AsksAtResolve, FactReadsAuditedApisAndModifiers)
{
    for (const QString &api : kWhitelist + kPlain + kNeither) {
        const auto v = variants(api);
        // Bare, only an audited-quiet API asks nothing; a Mode$ TgtChoose Discard has someone pick the cards.
        EXPECT_EQ(asksPickAtResolve(v.at(0)), !kWhitelist.contains(api)) << api.toStdString();
        for (int i = 1; i < v.size(); ++i) {
            EXPECT_TRUE(asksPickAtResolve(v.at(i))) << describe(v.at(i)).toStdString();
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
            EXPECT_EQ(asksPickAtResolve(link), oldAsks(link)) << describe(link).toStdString();
        }
    }
}

/// The APIs where plainBeforePause alone ("runs straight through") would change the vote's answer: the 39 exceptions
/// L1 shipped. Each keeps the whitelist's answer until a behaviour slice decides it with a test; this pins the list so
/// a change to either side shows up here.
TEST(AsksAtResolve, DifferencesFromPlainBeforePauseArePinned)
{
    QStringList apis = kWhitelist + kPlain;
    apis.removeDuplicates();
    QStringList differ;
    for (const QString &api : apis) {
        const ScriptAbility bare = variants(api).at(0);
        if (asksPickAtResolve(bare) == plainBeforePause(api)) {
            differ << api;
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

/// CR 608.2c: a Discard, Sacrifice or ChangeZone whose cards are chosen when it resolves asks its question then, though
/// it runs straight through a pause (plainBeforePause). One where nobody picks (a whole hand, a literal random discard,
/// the source itself, a defined card moved) is no chosen pick (the vote still waits for it: its API is not audited
/// quiet).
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
        "DB$ Discard | ValidTgts$ Opponent | Mode$ YouChoose | NumCards$ 1",
        "DB$ Discard | Defined$ You | Mode$ TgtChoose | NumCards$ X",
        "DB$ ChangeZone | Hidden$ True | ChangeType$ Card | ChooseFromDefined$ AttachedTo TriggeredCardLKICopy.Aura | "
        "OptionalPrompt$ Select any number of Aura cards | Origin$ Graveyard | Destination$ Battlefield",
        "DB$ ChangeZone | ChooseFromDefined$ Targeted.cmcLE4 | OptionalPrompt$ Put one onto the battlefield? | "
        "Optional$ True | Origin$ Graveyard | Destination$ Battlefield | Hidden$ True | ChangeNum$ 1",
        "DB$ ChangeZone | Origin$ Exile | Destination$ Battlefield | Hidden$ True | ChooseFromDefined$ "
        "ReplacedCards.Land | "
        "ChangeNum$ 1",
    };
    for (const QString &text : asking) {
        const ScriptAbility link = ScriptAbility::parse(text);
        EXPECT_TRUE(chosenPickAtResolve(link)) << text.toStdString();
        EXPECT_TRUE(asksPickAtResolve(link)) << text.toStdString();
        EXPECT_TRUE(voteWaitsFor(link)) << text.toStdString(); // the vote waited for these before, and still does
    }
    const QStringList quiet = {
        "DB$ Discard | Defined$ You | Mode$ Hand",
        "DB$ Discard | Defined$ Player.Opponent | NumCards$ 1 | Mode$ Random",
        // Shapes from Forge's cardsfolder: a Defined discard, a RevealDiscardAll, a Random discard of X cards or by a
        // trigger's / target's player, a Hidden$-only move of a defined card.
        "DB$ Discard | Defined$ Targeted | Mode$ Defined | DefinedCards$ Remembered",
        "DB$ Discard | ValidTgts$ Opponent | Mode$ RevealDiscardAll | DiscardValid$ Card.nonLand",
        "DB$ Discard | Defined$ You | Mode$ Random | NumCards$ X",
        "DB$ Discard | Defined$ TriggeredTarget | Mode$ Random | NumCards$ ChosenInitiation",
        "DB$ Discard | ValidTgts$ Player | Mode$ Random | NumCards$ 2 | Defined$ Targeted",
        "DB$ ChangeZone | Hidden$ True | Origin$ All | Destination$ Exile | Defined$ ReplacedCard",
        "DB$ ChangeZone | Hidden$ True | Origin$ All | Destination$ Battlefield | Defined$ ReplacedCard | "
        "GainControl$ ChosenPlayer",
        "DB$ Sacrifice | SacValid$ Self",
        "DB$ Sacrifice | Defined$ You | SacValid$ Creature | Random$ True | Amount$ 1",
        "DB$ ChangeZone | Defined$ Self | Origin$ Battlefield | Destination$ Hand",
        "DB$ ChangeZone | Defined$ Targeted | Origin$ Battlefield | Destination$ Exile",
    };
    for (const QString &text : quiet) {
        const ScriptAbility link = ScriptAbility::parse(text);
        // No one picks: neither a chosen pick nor a modifier asks.
        EXPECT_FALSE(chosenPickAtResolve(link) || asksByModifier(link)) << text.toStdString();
        // Discard, Sacrifice and ChangeZone are not audited quiet, so the link still asks at resolve: because of its
        // API, not because of a pick.
        EXPECT_FALSE(apiQuietAtResolve(link.api)) << text.toStdString();
        EXPECT_TRUE(asksPickAtResolve(link)) << text.toStdString();
        EXPECT_TRUE(voteWaitsFor(link)) << text.toStdString(); // unchanged: the vote still waits (old whitelist)
    }
}

/// The shared Discard Mode$ table: every row says whether the link asks, is quiet, or is quiet only with literal
/// parameters; unpromptedPick, pausedPick, discardModeAsks and the server pick-arm flags all read the same row.
TEST(AsksAtResolve, DiscardModeTableIsSharedByEveryReader)
{
    EXPECT_EQ(discardModeRules().size(), 9);
    for (const DiscardModeRule &row : discardModeRules()) {
        const QString text = QStringLiteral("DB$ Discard | Mode$ %1").arg(QLatin1String(row.mode));
        const ScriptAbility link = ScriptAbility::parse(text);
        EXPECT_EQ(discardModeRule(link), &row) << row.mode;
        EXPECT_EQ(discardModeIs(link, row.mode), true) << row.mode;
        EXPECT_EQ(discardModeAsks(link), row.rule == PickRule::Asks) << row.mode;
        EXPECT_EQ(chosenPickAtResolve(link), row.rule == PickRule::Asks) << row.mode;
        EXPECT_EQ(unpromptedPick(link), row.unprompted) << row.mode;
        EXPECT_EQ(pausedPick(link), row.paused) << row.mode;
    }
    const DiscardModeRule *defined = discardModeRule(QStringLiteral("Defined"));
    ASSERT_NE(defined, nullptr);
    EXPECT_EQ(defined->rule, PickRule::Quiet);
    EXPECT_FALSE(defined->unprompted); // quiet at resolve, but never an unprompted late pick
    const DiscardModeRule *revealAll = discardModeRule(QStringLiteral("RevealDiscardAll"));
    ASSERT_NE(revealAll, nullptr);
    EXPECT_EQ(revealAll->rule, PickRule::Quiet);
    EXPECT_FALSE(revealAll->unprompted);
    const DiscardModeRule *random = discardModeRule(QStringLiteral("Random"));
    ASSERT_NE(random, nullptr);
    EXPECT_EQ(random->rule, PickRule::QuietWithLiteralParams);
    EXPECT_FALSE(discardModeAsks(ScriptAbility::parse(QStringLiteral("DB$ Discard | Mode$ Random | NumCards$ X"))));
    EXPECT_TRUE(unpromptedPick(ScriptAbility::parse(QStringLiteral("DB$ Discard | Mode$ Random | NumCards$ 1"))));
    EXPECT_FALSE(unpromptedPick(ScriptAbility::parse(QStringLiteral("DB$ Discard | Mode$ Random | NumCards$ X"))));
    // The server arm facts ride on the same rows.
    const DiscardModeRule *revealYou = discardModeRule(QStringLiteral("RevealYouChoose"));
    ASSERT_NE(revealYou, nullptr);
    EXPECT_TRUE(revealYou->casterChooses);
    EXPECT_TRUE(revealYou->revealsHand);
    EXPECT_TRUE(revealYou->showsHand);
    const DiscardModeRule *lookYou = discardModeRule(QStringLiteral("LookYouChoose"));
    ASSERT_NE(lookYou, nullptr);
    EXPECT_TRUE(lookYou->casterChooses);
    EXPECT_FALSE(lookYou->revealsHand);
    EXPECT_TRUE(lookYou->showsHand);
    const DiscardModeRule *revealTgt = discardModeRule(QStringLiteral("RevealTgtChoose"));
    ASSERT_NE(revealTgt, nullptr);
    EXPECT_TRUE(revealTgt->targetChooses);
    EXPECT_FALSE(revealTgt->casterChooses);
    const DiscardModeRule *hand = discardModeRule(QStringLiteral("Hand"));
    ASSERT_NE(hand, nullptr);
    EXPECT_TRUE(hand->wholeHand);
    EXPECT_FALSE(hand->random);
}

TEST(AsksAtResolve, UnknownOrMissingDiscardModeAsksAndNeverPausesOrUnprompts)
{
    for (const char *text :
         {"DB$ Discard | Defined$ You | NumCards$ 1", "DB$ Discard | Defined$ You | NumCards$ 1 | Mode$ NoSuchMode"}) {
        const ScriptAbility link = ScriptAbility::parse(QString::fromLatin1(text));
        EXPECT_EQ(discardModeRule(link), nullptr) << text;
        EXPECT_TRUE(discardModeAsks(link)) << text;
        EXPECT_TRUE(chosenPickAtResolve(link)) << text;
        EXPECT_FALSE(unpromptedPick(link)) << text;
        EXPECT_FALSE(pausedPick(link)) << text;
    }
}

/// The shared ChangeZone pick key table: ChangeType$, Chooser$ and ChooseFromDefined$ ask, Hidden$ or AtRandom$
/// alone are quiet, and ChangeType$ with AtRandom$ True still asks (the key is present though the server draws).
TEST(AsksAtResolve, ChangeZonePickKeyTableAsksForEveryPickKey)
{
    for (const char *key : {"ChangeType", "Chooser", "ChooseFromDefined"}) {
        const QString text =
            QStringLiteral("DB$ ChangeZone | Origin$ Hand | Destination$ Exile | %1$ Card").arg(QLatin1String(key));
        const ScriptAbility link = ScriptAbility::parse(text);
        EXPECT_TRUE(changeZoneModeAsks(link)) << key;
        EXPECT_TRUE(chosenPickAtResolve(link)) << key;
        EXPECT_TRUE(asksPickAtResolve(link)) << key;
        EXPECT_TRUE(voteWaitsFor(link)) << key;
    }
    for (const char *text :
         {"DB$ ChangeZone | Origin$ All | Destination$ Exile | Hidden$ True | Defined$ ReplacedCard",
          "DB$ ChangeZone | Origin$ Graveyard | Destination$ Hand | AtRandom$ True | ChangeNum$ 1"}) {
        const ScriptAbility link = ScriptAbility::parse(QString::fromLatin1(text));
        EXPECT_FALSE(changeZoneModeAsks(link)) << text;
        EXPECT_FALSE(chosenPickAtResolve(link)) << text;
    }
    for (const char *text : {"DB$ ChangeZone | Origin$ Hand | Destination$ Exile | ChangeType$ Card | AtRandom$ True",
                             "DB$ ChangeZone | Origin$ Hand | Destination$ Exile | Chooser$ Opponent | AtRandom$ True",
                             "DB$ ChangeZone | Origin$ Graveyard | Destination$ Battlefield | ChooseFromDefined$ "
                             "Remembered | AtRandom$ True"}) {
        const ScriptAbility link = ScriptAbility::parse(QString::fromLatin1(text));
        EXPECT_TRUE(changeZoneModeAsks(link)) << text;
        EXPECT_TRUE(chosenPickAtResolve(link)) << text;
        EXPECT_TRUE(asksPickAtResolve(link)) << text;
        EXPECT_TRUE(voteWaitsFor(link)) << text;
    }
    // Hidden$ does not mask a pick key.
    EXPECT_TRUE(changeZoneModeAsks(
        ScriptAbility::parse(QStringLiteral("DB$ ChangeZone | Hidden$ True | ChangeType$ Creature"))));
    // ChangeZoneAll has no pick-key classification of its own.
    EXPECT_FALSE(changeZoneModeAsks(ScriptAbility::parse(QStringLiteral("DB$ ChangeZoneAll | ChangeType$ Card"))));
}

/// review-G6: the Discard Mode$ forms the list above leaves out. LookYouChoose and RevealTgtChoose leave the cards to
/// someone's choice (Forge's DiscardEffect), so they ask at resolve and the vote waits for them; both are supported.
/// A missing Mode$ and a mode with no reader ask too (discardModeAsks: the safe default), and the support check refuses
/// both with param:Discard.Mode. Only RevealTgtChoose pauses cleanly behind an earlier link (pausedPick); LookYouChoose
/// stays manual there.
TEST(AsksAtResolve, ChosenPicksAskAtResolveDiscardModes)
{
    struct Form
    {
        const char *link;
        bool supported;
        bool paused;
    };
    const Form forms[] = {
        {"Discard | ValidTgts$ Opponent | NumCards$ 1 | Mode$ LookYouChoose", true, false},
        {"Discard | Defined$ You | ValidTgts$ Opponent | NumCards$ 1 | Mode$ RevealTgtChoose", true, true},
        {"Discard | Defined$ You | NumCards$ 1", false, false},
        {"Discard | Defined$ You | NumCards$ 1 | Mode$ NoSuchMode", false, false},
    };
    for (const Form &form : forms) {
        const QString text = QString::fromLatin1(form.link);
        const ScriptAbility link = ScriptAbility::parse(QStringLiteral("DB$ ") + text);
        EXPECT_TRUE(chosenPickAtResolve(link)) << form.link;
        EXPECT_TRUE(asksPickAtResolve(link)) << form.link;
        EXPECT_TRUE(voteWaitsFor(link)) << form.link;
        EXPECT_EQ(pausedPick(link), form.paused) << form.link;
        const QStringList reasons = spellReasons(text);
        if (form.supported) {
            EXPECT_TRUE(reasons.isEmpty()) << form.link << ": " << reasons.join(' ').toStdString();
        } else {
            EXPECT_EQ(reasons, QStringList{QStringLiteral("param:Discard.Mode")})
                << form.link << ": " << reasons.join(' ').toStdString();
        }
    }
}
