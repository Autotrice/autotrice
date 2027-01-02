// T5B-REPL-ETB-TAPPED-COUNTERS: ETB modifier bodies on ReplacedCard. A Moved replacement whose body is a Tap or a
// PutCounter may chain a conditional tap, a permanent Animate and the once-only self-exile tail; a Tap may be gated by
// a count expression, and a reveal may keep the card untapped when the revealed type is already controlled. Scripts
// are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
CardFace face(const QStringList &lines, const QMap<QString, QString> &svars = {})
{
    CardFace f;
    f.name = "Modifier Test";
    f.types = "Creature Human";
    f.pt = "1/1";
    for (const QString &line : lines) {
        f.replacements.append(ScriptAbility::parse(line));
    }
    for (auto it = svars.cbegin(); it != svars.cend(); ++it) {
        f.svars.insert(it.key(), it.value());
    }
    return f;
}

ReplacementSpec parse(const CardFace &f, int index = 0)
{
    return ReplacementSpec::parse(f, f.replacements.at(index));
}

const char *kSelfMoved =
    "Event$ Moved | ValidCard$ Card.Self | Destination$ Battlefield | ReplaceWith$ Body | ReplacementResult$ Updated";
} // namespace

// A kicked creature enters with counters and keeps a keyword from the Animate that follows (Pouncing Wurm).
TEST(T5ReplEtbTappedCounters, CounterThenPermanentKeywordAnimateIsApplied)
{
    const CardFace f =
        face({QString(kSelfMoved).replace("Card.Self", "Card.Self+kicked")},
             {{"Body", "DB$ PutCounter | ETB$ True | Defined$ Self | CounterType$ P1P1 | CounterNum$ 3 | "
                       "SubAbility$ DBPump"},
              {"DBPump", "DB$ Animate | Defined$ Self | Keywords$ Haste | Duration$ Permanent"}});
    const ReplacementSpec s = parse(f);
    EXPECT_EQ(s.kind, ReplacementSpec::SelfEntersWithCounters);
    EXPECT_TRUE(s.isApplied());
    EXPECT_EQ(s.rememberedCounters().counterTypes, QStringList{"P1P1"});
    EXPECT_EQ(s.rememberedCounters().counterNum, 3);
    EXPECT_EQ(s.rememberedCounters().animateKeywords, QStringList{"Haste"});
    EXPECT_FALSE(checkSupport(f).vetoed);
}

// The Animate may grant a static ability the card holds in one of its SVars (Prison Barricade's CanAttackDefender).
TEST(T5ReplEtbTappedCounters, CounterThenPermanentStaticAnimateIsApplied)
{
    const CardFace f = face({QString(kSelfMoved).replace("Card.Self", "Card.Self+kicked")},
                            {{"Body", "DB$ PutCounter | CounterType$ P1P1 | SubAbility$ DBAnimate"},
                             {"DBAnimate", "DB$ Animate | Defined$ Self | staticAbilities$ CanAttack | Duration$ "
                                           "Permanent"},
                             {"CanAttack", "Mode$ CanAttackDefender | ValidCard$ Card.Self | Description$ may "
                                           "attack"}});
    const ReplacementSpec s = parse(f);
    EXPECT_EQ(s.kind, ReplacementSpec::SelfEntersWithCounters);
    EXPECT_EQ(s.rememberedCounters().animateStatics, QStringList{"CanAttack"});
    EXPECT_FALSE(checkSupport(f).vetoed);
}

// A PutCounter whose amount and follow-up tap are count expressions (Slumbering Trudge: stun counters equal to three
// minus X, then tapped when X is 2 or less).
TEST(T5ReplEtbTappedCounters, CounterThenConditionalTapKeepsTheGate)
{
    const CardFace f =
        face({kSelfMoved}, {{"Body", "DB$ PutCounter | ETB$ True | CounterType$ STUN | CounterNum$ Y | SubAbility$ "
                                     "DBTap"},
                            {"DBTap", "DB$ Tap | ETB$ True | ConditionCheckSVar$ X | ConditionSVarCompare$ LE2"},
                            {"X", "Count$xPaid"},
                            {"Y", "Number$3/Minus.X"}});
    const ReplacementSpec s = parse(f);
    EXPECT_EQ(s.kind, ReplacementSpec::SelfEntersWithCounters);
    EXPECT_EQ(s.rememberedCounters().counterExpr, "Y");
    EXPECT_TRUE(s.rememberedCounters().tapAfter);
    EXPECT_EQ(s.rememberedCounters().tapCheckSvar, "X");
    EXPECT_EQ(s.rememberedCounters().tapCompare.value, 2);
    EXPECT_EQ(s.rememberedCounters().tapCompare.op, ConditionCompare::LE);
    EXPECT_FALSE(checkSupport(f).vetoed);
}

// An Effect's remembered card enters with a counter, is tapped, and the Effect is used up (Loch Larent's boon).
TEST(T5ReplEtbTappedCounters, RememberedCounterChainTapsAndRetiresTheEffect)
{
    const CardFace f =
        face({"Event$ Moved | Origin$ Stack | Destination$ Battlefield | ValidCard$ Card.IsRemembered | ReplaceWith$ "
              "Body | ReplacementResult$ Updated"},
             {{"Body", "DB$ PutCounter | ETB$ True | Defined$ ReplacedCard | CounterType$ STUN | CounterNum$ 1 | "
                       "SubAbility$ Tapped"},
              {"Tapped", "DB$ Tap | ETB$ True | Defined$ ReplacedCard | SubAbility$ Cleanup"},
              {"Cleanup", "DB$ ChangeZone | Origin$ Command | Destination$ Exile | Defined$ Self"}});
    const ReplacementSpec s = parse(f);
    EXPECT_EQ(s.kind, ReplacementSpec::RememberedEntersWithCounters);
    EXPECT_TRUE(s.rememberedCounters().tapAfter);
    EXPECT_TRUE(s.rememberedCounters().afterSelfExile);
    EXPECT_FALSE(checkSupport(f).vetoed);
}

// "You may reveal a Soldier; it enters tapped unless you revealed one or control one" (Fortified Beachhead).
TEST(T5ReplEtbTappedCounters, RevealOrControlKeepsItUntapped)
{
    const CardFace f = face(
        {kSelfMoved},
        {{"Body", "DB$ Reveal | RevealValid$ Soldier | Optional$ True | RememberRevealed$ True | SubAbility$ Tap"},
         {"Tap", "DB$ Tap | ETB$ True | Defined$ Self | ConditionCheckSVar$ Presence | ConditionSVarCompare$ EQ0 | "
                 "SubAbility$ Cleanup"},
         {"Cleanup", "DB$ Cleanup | ClearRemembered$ True"},
         {"Presence", "Count$RememberedSize/Plus.SoldierControlled"},
         {"SoldierControlled", "Count$Valid Soldier.inZoneBattlefield+YouCtrl"}});
    const ReplacementSpec s = parse(f);
    EXPECT_EQ(s.kind, ReplacementSpec::SelfEntersTapped);
    EXPECT_EQ(s.enterTapped().mode, ReplacementSpec::EnterTapped::UnlessRevealOrControl);
    CardFacts soldier;
    soldier.typesKnown = true;
    soldier.types = {"Creature", "Soldier"};
    EXPECT_EQ(s.enterTapped().selector.matches(soldier), Match::Yes);
    EXPECT_FALSE(checkSupport(f).vetoed);
}

// A tap gated by a count expression the count expressions read (Starting Town's turn check).
TEST(T5ReplEtbTappedCounters, CountExpressionTapGateIsKept)
{
    const CardFace f = face({kSelfMoved}, {{"Body", "DB$ Tap | Defined$ Self | ETB$ True | ConditionCheckSVar$ X | "
                                                    "ConditionSVarCompare$ GT3"},
                                           {"X", "Count$Compare Y GE1.Z.4"},
                                           {"Y", "PlayerCountPropertyYou$HasPropertyActive"},
                                           {"Z", "Count$YourTurns"}});
    const ReplacementSpec s = parse(f);
    EXPECT_EQ(s.kind, ReplacementSpec::SelfEntersTapped);
    EXPECT_EQ(s.enterTapped().mode, ReplacementSpec::EnterTapped::ConditionSVar);
    EXPECT_EQ(s.enterTapped().checkSvar, "X");
    EXPECT_EQ(s.enterTapped().compare.value, 3);
    EXPECT_EQ(s.enterTapped().compare.op, ConditionCompare::GT);
    EXPECT_FALSE(checkSupport(f).vetoed);
}

// A global enter-tapped line may restrict its origin; the server matches it against where the card entered from.
TEST(T5ReplEtbTappedCounters, GlobalLineWithOriginIsApplied)
{
    const CardFace f = face({"Event$ Moved | Origin$ Stack | ValidCard$ Card.IsRemembered | Destination$ Battlefield | "
                             "ReplacementResult$ Updated | ReplaceWith$ Body"},
                            {{"Body", "DB$ Tap | ETB$ True | Defined$ ReplacedCard | SubAbility$ Cleanup"},
                             {"Cleanup", "DB$ ChangeZone | Defined$ Self | Origin$ Command | Destination$ Exile"}});
    const ReplacementSpec s = parse(f);
    EXPECT_EQ(s.kind, ReplacementSpec::EntersTappedLine);
    EXPECT_TRUE(s.entersTappedSelfExile());
    EXPECT_EQ(s.origins, QStringList{"Stack"});
    EXPECT_FALSE(checkSupport(f).vetoed);
}

// Follow-ups the enter batch does not apply keep the whole line manual rather than dropping part of it.
TEST(T5ReplEtbTappedCounters, UnreadFollowUpsStayManual)
{
    // An Animate that only lasts the turn is not a permanent buff.
    const CardFace eot =
        face({kSelfMoved}, {{"Body", "DB$ PutCounter | ETB$ True | Defined$ Self | CounterType$ P1P1 | "
                                     "SubAbility$ DBPump"},
                            {"DBPump", "DB$ Animate | Defined$ Self | Keywords$ Haste"}});
    EXPECT_EQ(parse(eot).kind, ReplacementSpec::Unsupported);
    EXPECT_TRUE(checkSupport(eot).vetoed);

    // A trigger follow-up is not something the enter batch runs.
    const CardFace trigger =
        face({kSelfMoved}, {{"Body", "DB$ PutCounter | ETB$ True | Defined$ Self | CounterType$ P1P1 | "
                                     "SubAbility$ Trig"},
                            {"Trig", "DB$ ImmediateTrigger | Execute$ DBSac"}});
    EXPECT_EQ(parse(trigger).kind, ReplacementSpec::Unsupported);

    // An unknown amount is not read. (`CastSA>Returned$CardManaCost` is read on the card's own line since #4341:
    // the server records the creature a web-slinging cast returned. Other cost reads are still unknown.)
    const CardFace amount =
        face({kSelfMoved}, {{"Body", "DB$ PutCounter | ETB$ True | Defined$ Self | CounterType$ P1P1 | "
                                     "CounterNum$ X"},
                            {"X", "CastSA>Collected$Amount"}});
    EXPECT_EQ(parse(amount).kind, ReplacementSpec::Unsupported);

    // A tap condition the count expressions cannot read.
    const CardFace gate = face({kSelfMoved}, {{"Body", "DB$ Tap | Defined$ Self | ETB$ True | ConditionCheckSVar$ X | "
                                                       "ConditionSVarCompare$ EQ0"},
                                              {"X", "SomethingUnreadable$ 1"}});
    EXPECT_EQ(parse(gate).kind, ReplacementSpec::Unsupported);
}
