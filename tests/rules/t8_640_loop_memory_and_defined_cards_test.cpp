// t8-640 loop memory and defined cards: `ClearRememberedBeforeLoop$ True` on a RepeatEach over players. A pass over
// players frames its own player as the remembered one, so the cleared set is never read by the body. Scripts are
// made-up Forge syntax.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
FaceSupport support(const QString &repeat)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:2 U\nTypes:Sorcery\nA:SP$ RepeatEach | ") + repeat +
                         QStringLiteral(" | RepeatSubAbility$ Sub\nSVar:Sub:DB$ Draw | NumCards$ 1 | Defined$ "
                                        "Player.IsRemembered\n");
    return checkSupport(CardScript::parse(text).faces[0]);
}

bool supported(const QString &repeat)
{
    const FaceSupport s = support(repeat);
    return s.abilities.size() == 1 && s.abilities[0].supported;
}

QString reasonsOf(const QString &repeat)
{
    const FaceSupport s = support(repeat);
    return s.abilities.isEmpty() ? QString() : s.abilities[0].reasons.join(QLatin1Char(' '));
}
} // namespace

TEST(T8_640LoopMemoryAndDefinedCards, ClearRememberedBeforeAPlayerLoopIsSupported)
{
    EXPECT_TRUE(supported(QStringLiteral("RepeatPlayers$ Player | ClearRememberedBeforeLoop$ True")));
    EXPECT_TRUE(supported(QStringLiteral("RepeatPlayers$ Opponent | ClearRememberedBeforeLoop$ True")));
}

TEST(T8_640LoopMemoryAndDefinedCards, ClearRememberedBeforeLoopNeedsTrue)
{
    EXPECT_FALSE(supported(QStringLiteral("RepeatPlayers$ Player | ClearRememberedBeforeLoop$ False")));
    EXPECT_TRUE(reasonsOf(QStringLiteral("RepeatPlayers$ Player | ClearRememberedBeforeLoop$ False"))
                    .contains(QStringLiteral("param:RepeatEach.ClearRememberedBeforeLoop")));
}

TEST(T8_640LoopMemoryAndDefinedCards, ARememberedPlayerLoopOutsideAssignGroupStaysManual)
{
    // The group is filled by a Subgame / Bookkeeping link the server does not run: the loop keeps its own reason.
    EXPECT_FALSE(supported(QStringLiteral("RepeatPlayers$ Remembered | ClearRememberedBeforeLoop$ True")));
}

TEST(T8_640LoopMemoryAndDefinedCards, ALoopOverCardsKeepsTheReason)
{
    EXPECT_FALSE(supported(QStringLiteral("RepeatCards$ Creature | ClearRememberedBeforeLoop$ True")));
}

TEST(T8_640LoopMemoryAndDefinedCards, ASubAbilityLoopAfterEarlierLinksKeepsTheReason)
{
    // A DB$ RepeatEach follows links that may have remembered objects; the server does not clear them first.
    const QString text =
        QStringLiteral("Name:Test\nManaCost:2 U\nTypes:Sorcery\n"
                       "A:SP$ Draw | NumCards$ 1 | RememberDrawn$ True | SubAbility$ Loop\n"
                       "SVar:Loop:DB$ RepeatEach | RepeatPlayers$ Player | ClearRememberedBeforeLoop$ True"
                       " | RepeatSubAbility$ Sub\n"
                       "SVar:Sub:DB$ Draw | NumCards$ 1 | Defined$ Player.IsRemembered\n");
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    ASSERT_EQ(s.abilities.size(), 1);
    EXPECT_TRUE(s.abilities[0]
                    .reasons.join(QLatin1Char(' '))
                    .contains(QStringLiteral("param:RepeatEach.ClearRememberedBeforeLoop")));
}

// t8-977: a loop over `Player.NotedFor<name>` with ClearRememberedBeforeLoop$ no longer reports either tag.
TEST(T8_640LoopMemoryAndDefinedCards, NotedForLoopReportsNeitherNotedForTag)
{
    const QString text = QStringLiteral(
        "Name:Test Fortune Loop\nManaCost:1 B\nTypes:Sorcery\n"
        "A:SP$ GenericChoice | Defined$ Opponent | TempRemember$ Chooser | Choices$ DBFame,DBFortune | "
        "SubAbility$ DBLoop\n"
        "SVar:DBFame:DB$ Bookkeeping | Defined$ Remembered | NoteCards$ Self | NoteCardsFor$ Fame | "
        "SpellDescription$ Fame\n"
        "SVar:DBFortune:DB$ Bookkeeping | Defined$ Remembered | NoteCards$ Self | NoteCardsFor$ Fortune | "
        "SpellDescription$ Fortune\n"
        "SVar:DBLoop:DB$ RepeatEach | RepeatPlayers$ Player.NotedForFortune | RepeatSubAbility$ DBLose | "
        "ClearRememberedBeforeLoop$ True | SubAbility$ DBGain\n"
        "SVar:DBLose:DB$ LoseLife | Defined$ Player.IsRemembered | LifeAmount$ 2\n"
        "SVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ 1\n");
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    QStringList reasons;
    for (const auto &ability : s.abilities) {
        reasons += ability.reasons;
    }
    const QString all = reasons.join(QLatin1Char(' '));
    EXPECT_FALSE(all.contains(QStringLiteral("param:RepeatEach.RepeatPlayers:Player.NotedFor"))) << all.toStdString();
    EXPECT_FALSE(all.contains(QStringLiteral("param:RepeatEach.ClearRememberedBeforeLoop"))) << all.toStdString();
}
