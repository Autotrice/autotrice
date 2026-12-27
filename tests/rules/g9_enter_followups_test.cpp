// review-G9: the follow-up chain of an enters-with-counters body. The links the enter batch applies itself (a tap, a
// permanent Animate, the self-exile tail) stay fields of the read; the rest of the chain is checked by the same
// replacement-body chain check the Moved follow-ups use, and the server plans it through planReplacementBody. These
// pin which chains are read and which stay manual. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
CardFace face(const QString &line, const QMap<QString, QString> &svars)
{
    CardFace f;
    f.name = "Follow-up Test";
    f.types = "Creature Snake";
    f.pt = "1/1";
    f.replacements.append(ScriptAbility::parse(line));
    for (auto it = svars.cbegin(); it != svars.cend(); ++it) {
        f.svars.insert(it.key(), it.value());
    }
    return f;
}

ReplacementSpec parse(const CardFace &f)
{
    return ReplacementSpec::parse(f, f.replacements.at(0));
}

bool readAsEnteringCounters(const ReplacementSpec &s)
{
    return (s.kind == ReplacementSpec::SelfEntersWithCounters ||
            s.kind == ReplacementSpec::RememberedEntersWithCounters) &&
           s.isApplied();
}

const char *kSelfMoved = "Event$ Moved | ValidCard$ Card.Self+escaped | Destination$ Battlefield | ReplaceWith$ Body "
                         "| ReplacementResult$ Updated";
const char *kOthersMoved = "Event$ Moved | ActiveZones$ Battlefield | ValidCard$ Creature.Other+YouCtrl | "
                           "Destination$ Battlefield | ReplaceWith$ Body | ReplacementResult$ Updated";

QMap<QString, QString> reflexBody(const QString &triggerLine)
{
    return {{"Body", "DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | ETB$ True | CounterNum$ 2 | "
                     "SubAbility$ DBTrigger"},
            {"DBTrigger", triggerLine},
            {"DBSac", "DB$ Sacrifice | Defined$ Player.Opponent | SacValid$ Creature.nonGorgon"},
            {"DBToken", "DB$ Token | TokenScript$ g_1_1_snake | TokenOwner$ You"}};
}
} // namespace

// The card's own line may end with a reflexive trigger (Pharika's Spawn): the chain is read from that link.
TEST(G9EnterFollowUps, OwnLineReflexiveTriggerIsRead)
{
    const CardFace f = face(kSelfMoved, reflexBody("DB$ ImmediateTrigger | Execute$ DBSac | TriggerDescription$ "
                                                   "each opponent sacrifices a non-Gorgon creature"));
    const ReplacementSpec s = parse(f);
    EXPECT_EQ(s.kind, ReplacementSpec::SelfEntersWithCounters);
    EXPECT_TRUE(s.isApplied());
    EXPECT_EQ(s.rememberedCounters.followUpSvar, QStringLiteral("DBTrigger"));
    EXPECT_EQ(s.rememberedCounters.counterTypes, QStringList{"P1P1"});
    EXPECT_EQ(s.rememberedCounters.counterNum, 2);
    EXPECT_FALSE(checkSupport(f).vetoed);
}

// A tap the enter batch applies may come before the reflexive trigger; both are read. (A `Card.Self+props` line that
// also taps stays manual, so this one has no property.)
TEST(G9EnterFollowUps, TapThenReflexiveTriggerIsRead)
{
    QMap<QString, QString> svars = reflexBody("DB$ ImmediateTrigger | Execute$ DBSac");
    svars.insert("Body", "DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | ETB$ True | CounterNum$ 2 | "
                         "SubAbility$ DBTap");
    svars.insert("DBTap", "DB$ Tap | Defined$ Self | ETB$ True | SubAbility$ DBTrigger");
    const ReplacementSpec s = parse(face(QString(kSelfMoved).replace("Card.Self+escaped", "Card.Self"), svars));
    EXPECT_TRUE(readAsEnteringCounters(s));
    EXPECT_TRUE(s.rememberedCounters.tapAfter);
    EXPECT_EQ(s.rememberedCounters.followUpSvar, QStringLiteral("DBTrigger"));
}

// A reflexive trigger whose Execute$ names no SVar is not read: the line stays manual.
TEST(G9EnterFollowUps, ReflexiveTriggerWithMissingExecuteIsRefused)
{
    const ReplacementSpec s = parse(face(kSelfMoved, reflexBody("DB$ ImmediateTrigger | Execute$ DBNothing")));
    EXPECT_FALSE(readAsEnteringCounters(s));
    EXPECT_TRUE(s.rememberedCounters.followUpSvar.isEmpty());
}

// A reflexive trigger followed by another link is not read.
TEST(G9EnterFollowUps, ReflexiveTriggerFollowedByTokenIsRefused)
{
    const ReplacementSpec s =
        parse(face(kSelfMoved, reflexBody("DB$ ImmediateTrigger | Execute$ DBSac | SubAbility$ DBToken")));
    EXPECT_FALSE(readAsEnteringCounters(s));
}

// A link the enter batch does not apply and the follow-up planner is not offered (a token) is not read.
TEST(G9EnterFollowUps, TokenFollowUpIsRefused)
{
    QMap<QString, QString> svars = reflexBody("DB$ ImmediateTrigger | Execute$ DBSac");
    svars.insert("Body", "DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | ETB$ True | CounterNum$ 2 | "
                         "SubAbility$ DBToken");
    const ReplacementSpec s = parse(face(kSelfMoved, svars));
    EXPECT_FALSE(readAsEnteringCounters(s));
}

// A permanent's line about other entering cards does not read a reflexive trigger: only the card's own line does.
TEST(G9EnterFollowUps, ReflexiveTriggerOnOthersLineIsRefused)
{
    QMap<QString, QString> svars = reflexBody("DB$ ImmediateTrigger | Execute$ DBSac");
    svars.insert("Body", "DB$ PutCounter | Defined$ ReplacedCard | CounterType$ P1P1 | ETB$ True | CounterNum$ 1 | "
                         "SubAbility$ DBTrigger");
    const ReplacementSpec s = parse(face(kOthersMoved, svars));
    EXPECT_FALSE(readAsEnteringCounters(s));
}

// Without the reflexive link the same line on others is read (the refusal above is about the trigger alone).
TEST(G9EnterFollowUps, OthersLineWithoutFollowUpIsRead)
{
    QMap<QString, QString> svars;
    svars.insert("Body", "DB$ PutCounter | Defined$ ReplacedCard | CounterType$ P1P1 | ETB$ True | CounterNum$ 1");
    const ReplacementSpec s = parse(face(kOthersMoved, svars));
    EXPECT_EQ(s.kind, ReplacementSpec::RememberedEntersWithCounters);
    EXPECT_TRUE(s.isApplied());
    EXPECT_TRUE(s.rememberedCounters.followUpSvar.isEmpty());
}
