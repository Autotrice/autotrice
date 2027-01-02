#include <gtest/gtest.h>
#include <libcockatrice/rules/replacement_spec.h>

using namespace rules;

namespace
{
CardFace face(const QString &line, const QString &putCounter, const QString &exile = {})
{
    CardFace f;
    f.replacements.append(ScriptAbility::parse(line));
    f.svars.insert("Boon", putCounter);
    if (!exile.isEmpty()) {
        f.svars.insert("Cleanup", exile);
    }
    return f;
}

ReplacementSpec parse(const CardFace &f)
{
    return ReplacementSpec::parse(f, f.replacements[0]);
}

const char *kMoved = "Event$ Moved | Origin$ Stack | Destination$ Battlefield | ValidCard$ Creature.IsRemembered | "
                     "ReplaceWith$ Boon | ReplacementResult$ Updated";
const char *kPutCounter = "DB$ PutCounter | Defined$ ReplacedCard | ETB$ True | CounterType$ P1P1 | CounterNum$ 2";
} // namespace

/// The "boon" idiom: an Effect remembers a card about to resolve and grants it extra counters as it enters
/// the battlefield (dark_intimations.txt, hundred_battle_veteran.txt, communal_brewing.txt style shapes).
TEST(ReplacementRememberedCounters, RememberedTypeGetsCounters)
{
    const ReplacementSpec s = parse(face(kMoved, kPutCounter));
    EXPECT_EQ(s.kind, ReplacementSpec::RememberedEntersWithCounters);
    EXPECT_TRUE(s.isApplied());
    EXPECT_FALSE(s.isInert());
    EXPECT_EQ(s.rememberedCounters().counterTypes, QStringList{"P1P1"});
    EXPECT_EQ(s.rememberedCounters().counterNum, 2);
    EXPECT_FALSE(s.rememberedCounters().validCard.unsupported.size() > 0);
}

/// Multiple counter types (`CounterTypes$`) on the same remembered card.
TEST(ReplacementRememberedCounters, MultipleCounterTypes)
{
    const char *put = "DB$ PutCounter | Defined$ ReplacedCard | ETB$ True | CounterTypes$ P1P1,LOYALTY | CounterNum$ 1";
    const ReplacementSpec s = parse(face(kMoved, put));
    EXPECT_EQ(s.kind, ReplacementSpec::RememberedEntersWithCounters);
    EXPECT_TRUE(s.isApplied());
    EXPECT_EQ(s.rememberedCounters().counterTypes, (QStringList{"P1P1", "LOYALTY"}));
}

/// A trailing self-exile (`SubAbility$` clearing the Effect from the command zone) is still applied.
TEST(ReplacementRememberedCounters, WithSelfExileSubAbility)
{
    const char *put = "DB$ PutCounter | Defined$ ReplacedCard | ETB$ True | CounterType$ P1P1 | CounterNum$ 3 | "
                      "SubAbility$ Cleanup";
    const char *exile = "DB$ ChangeZone | Defined$ Self | Origin$ Command | Destination$ Exile";
    const ReplacementSpec s = parse(face(kMoved, put, exile));
    EXPECT_EQ(s.kind, ReplacementSpec::RememberedEntersWithCounters);
    EXPECT_TRUE(s.isApplied());
}

/// A variable amount the count expressions read (`CounterNum$ Count$ChosenNumber`) is kept as an expression: the
/// server reads it against the Effect's chosen number when it applies the counters.
TEST(ReplacementRememberedCounters, ChosenNumberCounterNumIsRead)
{
    const char *put =
        "DB$ PutCounter | Defined$ ReplacedCard | ETB$ True | CounterType$ P1P1 | CounterNum$ Count$ChosenNumber";
    const ReplacementSpec s = parse(face(kMoved, put));
    EXPECT_EQ(s.kind, ReplacementSpec::RememberedEntersWithCounters);
    EXPECT_TRUE(s.isApplied());
    EXPECT_EQ(s.rememberedCounters().counterExpr, "Count$ChosenNumber");
}

/// A variable amount the count expressions cannot read stays manual.
TEST(ReplacementRememberedCounters, VariableCounterNumStaysManual)
{
    CardFace f;
    f.replacements.append(ScriptAbility::parse(kMoved));
    f.svars.insert("Boon", "DB$ PutCounter | Defined$ ReplacedCard | ETB$ True | CounterType$ P1P1 | CounterNum$ X");
    f.svars.insert("X", "CastSA>Returned$CardManaCost");
    const ReplacementSpec s = parse(f);
    EXPECT_EQ(s.kind, ReplacementSpec::Unsupported);
    EXPECT_FALSE(s.isApplied());
}

/// The same `CastSA>Returned$CardManaCost` amount on the card's own line (web-slinging, Scarlet Spider style) is the
/// card's own cast, which the server records: that line is applied.
TEST(ReplacementRememberedCounters, ReturnedManaValueIsReadOnTheCardsOwnLine)
{
    CardFace f;
    f.replacements.append(ScriptAbility::parse("Event$ Moved | ValidCard$ Card.Self+webSlinged+wasCast | "
                                               "Destination$ Battlefield | ReplacementResult$ Updated | "
                                               "ReplaceWith$ Boon"));
    f.svars.insert("Boon", "DB$ PutCounter | ETB$ True | Defined$ Self | CounterType$ P1P1 | CounterNum$ X");
    f.svars.insert("X", "CastSA>Returned$CardManaCost");
    const ReplacementSpec s = parse(f);
    EXPECT_EQ(s.kind, ReplacementSpec::SelfEntersWithCounters);
    EXPECT_TRUE(s.rememberedCounters().counterReturnedMv);
}

/// A bare `ValidCard$ Remembered` (no type word, no `.IsRemembered` suffix) is Forge's shorthand for
/// `Card.IsRemembered`: the entering card is one the Effect remembered (Ainok Wayfarer, Airlift Chaplain).
TEST(ReplacementRememberedCounters, BareRememberedWordIsTheRememberedSet)
{
    const char *line = "Event$ Moved | Origin$ Stack | Destination$ Battlefield | ValidCard$ Remembered | "
                       "ReplaceWith$ Boon | ReplacementResult$ Updated";
    const ReplacementSpec s = parse(face(line, kPutCounter));
    EXPECT_EQ(s.kind, ReplacementSpec::RememberedEntersWithCounters);
    EXPECT_TRUE(s.isApplied());
    EXPECT_TRUE(s.rememberedCounters().needsRemembered);
    EXPECT_FALSE(s.rememberedCounters().effectSource);
    EXPECT_EQ(s.rememberedCounters().counterTypes, QStringList{"P1P1"});
}

/// `Card.EffectSource` still names the Effect's own source card, not its remembered set.
TEST(ReplacementRememberedCounters, EffectSourceStaysTheSourceCard)
{
    const char *line = "Event$ Moved | Origin$ Stack | Destination$ Battlefield | ValidCard$ Card.EffectSource | "
                       "ReplaceWith$ Boon | ReplacementResult$ Updated";
    const ReplacementSpec s = parse(face(line, kPutCounter));
    EXPECT_EQ(s.kind, ReplacementSpec::RememberedEntersWithCounters);
    EXPECT_TRUE(s.isApplied());
    EXPECT_FALSE(s.rememberedCounters().needsRemembered);
    EXPECT_TRUE(s.rememberedCounters().effectSource);
}

/// A plain selector is judged against the entering card directly and needs no remembered set.
TEST(ReplacementRememberedCounters, PlainSelectorNeedsNoRememberedSet)
{
    const char *line = "Event$ Moved | Origin$ Stack | Destination$ Battlefield | ValidCard$ Creature.YouCtrl | "
                       "ReplaceWith$ Boon | ReplacementResult$ Updated";
    const ReplacementSpec s = parse(face(line, kPutCounter));
    EXPECT_EQ(s.kind, ReplacementSpec::RememberedEntersWithCounters);
    EXPECT_TRUE(s.isApplied());
    EXPECT_FALSE(s.rememberedCounters().needsRemembered);
    EXPECT_FALSE(s.rememberedCounters().effectSource);
}

/// A `DB$ Tap`-bodied remembered-ETB line is the global enter-tapped line: the Effect's remembered card is tapped as
/// it enters (the server reads the remembered set).
TEST(ReplacementRememberedCounters, TapBodyIsTheEntersTappedLine)
{
    const char *put = "DB$ Tap | Defined$ ReplacedCard | ETB$ True";
    const ReplacementSpec s = parse(face(kMoved, put));
    EXPECT_EQ(s.kind, ReplacementSpec::EntersTappedLine);
    EXPECT_TRUE(s.isApplied());
}
