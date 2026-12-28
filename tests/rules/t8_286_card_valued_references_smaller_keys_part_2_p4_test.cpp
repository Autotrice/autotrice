// T8-286 (part 2, part 4 of 5): card-valued references read through the one Defined$ reader.
// `ParentTarget` names the target of the targeted link just before the reading link, and a
// player property carrying a count (`Opponent.LostLifeThisTurn GE3`) keeps only the players it
// measures. Scripts are the real cards' lines.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/defined_spec.h>
#include <libcockatrice/rules/player_spec.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{

FaceSupport checkCard(const QString &lines)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\n") + lines + QLatin1Char('\n');
    return checkSupport(CardScript::parse(text).faces[0]);
}

QString reasonsOf(const FaceSupport &support, int index = 0)
{
    if (support.abilities.size() <= index) {
        return QStringLiteral("<no ability>");
    }
    return support.abilities[index].reasons.join(QLatin1Char(','));
}

} // namespace

// Remorseless Punishment: a Repeat over one target opponent whose pass asks the choice, and every
// branch (the two modes and the fallback) names that opponent as `ParentTarget`. The fallback is
// spliced in after the link like a mode, so it reads the chain's earlier target too.
TEST(T8_286CardValuedReferencesPart2P4, RepeatTargetIsTheParentTargetOfItsPassAndFallback)
{
    const FaceSupport support = checkCard(QStringLiteral(
        "A:SP$ Repeat | ValidTgts$ Opponent | RepeatSubAbility$ DBChoose | MaxRepeat$ 2\n"
        "SVar:DBChoose:DB$ GenericChoice | Defined$ ParentTarget | Choices$ Discard,Sacrifice | "
        "FallbackAbility$ LoseLifeFallback | AILogic$ PayUnlessCost\n"
        "SVar:Discard:DB$ LoseLife | LifeAmount$ 5 | Defined$ ParentTarget | UnlessCost$ Discard<2/Card> | "
        "UnlessPayer$ ParentTarget\n"
        "SVar:Sacrifice:DB$ LoseLife | LifeAmount$ 5 | Defined$ ParentTarget | UnlessCost$ "
        "Sac<1/Creature;Planeswalker/creature or planeswalker> | UnlessPayer$ ParentTarget\n"
        "SVar:LoseLifeFallback:DB$ LoseLife | Defined$ ParentTarget | LifeAmount$ 5"));
    ASSERT_EQ(support.abilities.size(), 1);
    EXPECT_TRUE(support.abilities[0].supported) << reasonsOf(support).toStdString();
}

// A fallback with no targeted link before it has no parent target to name: the form stays manual.
TEST(T8_286CardValuedReferencesPart2P4, FallbackParentTargetNeedsATargetedParent)
{
    const FaceSupport support =
        checkCard(QStringLiteral("A:SP$ GenericChoice | Defined$ You | Choices$ Lose | FallbackAbility$ DBFallback\n"
                                 "SVar:Lose:DB$ LoseLife | Defined$ You | LifeAmount$ 5\n"
                                 "SVar:DBFallback:DB$ LoseLife | Defined$ ParentTarget | LifeAmount$ 5"));
    ASSERT_EQ(support.abilities.size(), 1);
    EXPECT_FALSE(support.abilities[0].supported);
    EXPECT_TRUE(support.abilities[0].reasons.contains(QStringLiteral("defined:LoseLife.ParentTarget")))
        << reasonsOf(support).toStdString();
}

// A parent that may take several targets is not a lone target: `ParentTarget` could name more than
// one player where the effect asks for one.
TEST(T8_286CardValuedReferencesPart2P4, FallbackParentTargetNeedsALoneParentTarget)
{
    const FaceSupport support = checkCard(
        QStringLiteral("A:SP$ TargetOnly | ValidTgts$ Player | TargetMax$ 2 | SubAbility$ DBChoose\n"
                       "SVar:DBChoose:DB$ GenericChoice | Defined$ You | Choices$ Lose | FallbackAbility$ DBFallback\n"
                       "SVar:Lose:DB$ LoseLife | Defined$ You | LifeAmount$ 5\n"
                       "SVar:DBFallback:DB$ LoseLife | Defined$ ParentTarget | LifeAmount$ 5"));
    ASSERT_EQ(support.abilities.size(), 1);
    EXPECT_FALSE(support.abilities[0].supported);
    EXPECT_TRUE(support.abilities[0].reasons.contains(QStringLiteral("defined:LoseLife.ParentTarget")))
        << reasonsOf(support).toStdString();
}

// Davros, Dalek Creator: the villainous choice is asked of each opponent who lost three or more
// life this turn (`Opponent.LostLifeThisTurn GE3`). VillainousChoice is the GenericChoice that
// remembers its chooser.
TEST(T8_286CardValuedReferencesPart2P4, GenericChoiceTakesThePlayersWhoLostEnoughLife)
{
    const FaceSupport support = checkCard(
        QStringLiteral("A:SP$ VillainousChoice | Defined$ Opponent.LostLifeThisTurn GE3 | Choices$ Draw,Discard\n"
                       "SVar:Draw:DB$ Draw | Defined$ You | NumCards$ 1\n"
                       "SVar:Discard:DB$ Discard | Defined$ Remembered | NumCards$ 1 | Mode$ TgtChoose"));
    ASSERT_EQ(support.abilities.size(), 1);
    EXPECT_TRUE(support.abilities[0].supported) << reasonsOf(support).toStdString();
}

// The form keeps its player base and the count it compares; without a suffix it names every
// player who lost any life.
TEST(T8_286CardValuedReferencesPart2P4, LostLifeThisTurnKeepsItsBaseAndCount)
{
    const PlayerSpec counted = PlayerSpec::parse(QStringLiteral("Opponent.LostLifeThisTurn GE3"));
    EXPECT_EQ(counted.kind, PlayerSpec::Kind::LostLifeThisTurn);
    EXPECT_EQ(counted.base, PlayerSpec::Kind::Opponents);
    EXPECT_EQ(counted.countCompare, PlayerSpec::CountCompare::AtLeast);
    EXPECT_EQ(counted.countAmount, 3);

    const PlayerSpec plain = PlayerSpec::parse(QStringLiteral("Player.LostLifeThisTurn"));
    EXPECT_EQ(plain.kind, PlayerSpec::Kind::LostLifeThisTurn);
    EXPECT_EQ(plain.base, PlayerSpec::Kind::Each);
    EXPECT_EQ(plain.countCompare, PlayerSpec::CountCompare::None);

    // A suffix that is not a comparison is not a count: the form stays unsupported.
    EXPECT_EQ(PlayerSpec::parse(QStringLiteral("Opponent.LostLifeThisTurn soon")).kind, PlayerSpec::Kind::Unsupported);
}

// Wheel of Potential / Turtles in Time: the noted-for-* players are Forge's Bookkeeping notes, which the server keeps
// by name (#3261). Both the note and the Draw that reads it are read.
TEST(T8_286CardValuedReferencesPart2P4, NotedForPlayersAreRead)
{
    for (const char *noter : {"Player.NotedForExileDraw", "Player.NotedForStargate"}) {
        const FaceSupport support =
            checkCard(QStringLiteral("A:SP$ Draw | Defined$ %1 | NumCards$ 1").arg(QString::fromLatin1(noter)));
        ASSERT_EQ(support.abilities.size(), 1);
        EXPECT_TRUE(support.abilities[0].supported) << noter << ": " << reasonsOf(support).toStdString();
    }
    const FaceSupport note =
        checkCard(QStringLiteral("A:SP$ Bookkeeping | Defined$ You | NoteCards$ Self | NoteCardsFor$ ExileDraw"));
    ASSERT_EQ(note.abilities.size(), 1);
    EXPECT_TRUE(note.abilities[0].supported) << reasonsOf(note).toStdString();
    // A note that names no player, and a Draw for players noted under no name, stay manual.
    for (const char *line :
         {"A:SP$ Bookkeeping | NoteCards$ Self | NoteCardsFor$ ExileDraw", "A:SP$ Draw | Defined$ Player.NotedFor"}) {
        const FaceSupport manual = checkCard(QString::fromLatin1(line));
        ASSERT_EQ(manual.abilities.size(), 1);
        EXPECT_FALSE(manual.abilities[0].supported) << line;
    }
}

// Gollum, Obsessed Stalker: the players who lost life are the opponents with a named Effect in the
// command zone, which the server does not track. The whole player property stays manual.
TEST(T8_286CardValuedReferencesPart2P4, NamedEffectInCommandStaysManual)
{
    const FaceSupport support = checkCard(
        QStringLiteral("A:SP$ LoseLife | LifeAmount$ X | Defined$ Opponent.HasCardsInCommand_Effect.namedDamaged by "
                       "Gollum; Obsessed Stalker_GE1\n"
                       "SVar:X:Count$LifeYouGainedThisTurn"));
    ASSERT_EQ(support.abilities.size(), 1);
    EXPECT_FALSE(support.abilities[0].supported);
    EXPECT_TRUE(support.abilities[0].reasons.contains(
        QStringLiteral("defined:LoseLife.Opponent.HasCardsInCommand_Effect.namedDamaged by Gollum; "
                       "Obsessed Stalker_GE1")))
        << reasonsOf(support).toStdString();
}
