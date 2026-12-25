// T8-287 (part 2, part 5 of 5): `Player.NotedForDiscard` on Discard, as the each-player-may-discard
// cards (Borderland Explorer, Mog) write it. Scripts are the real cards' lines.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{

FaceSupport checkCard(const QString &lines)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\n") + lines + QLatin1Char('\n');
    return checkSupport(CardScript::parse(text).faces[0]);
}

QString reasonsOf(const FaceSupport &support)
{
    QStringList all = support.vetoReasons;
    for (const auto &a : support.abilities) {
        all += a.api + QLatin1Char(':') + a.reasons.join(QLatin1Char(';'));
    }
    return all.join(QLatin1Char(','));
}

} // namespace

TEST(T8_287CardValuedReferencesPart2P5, DiscardReadsNotedPlayers)
{
    const FaceSupport support = checkCard(QStringLiteral(
        "A:SP$ GenericChoice | TempRemember$ Chooser | ShowChoice$ ExceptSelf | Defined$ Player | "
        "Choices$ Discard,No | SubAbility$ DBDiscard\n"
        "SVar:Discard:DB$ Pump | Defined$ Remembered | NoteCards$ Self | NoteCardsFor$ Discard\n"
        "SVar:No:DB$ Pump\n"
        "SVar:DBDiscard:DB$ Discard | Defined$ Player.NotedForDiscard | Mode$ TgtChoose | RememberDiscarded$ True | "
        "SubAbility$ DBCleanup\n"
        "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True | SubAbility$ DBClearNotes\n"
        "SVar:DBClearNotes:DB$ Pump | Defined$ Player | ClearNotedCardsFor$ Discard"));
    ASSERT_EQ(support.abilities.size(), 1);
    EXPECT_TRUE(support.abilities[0].supported) << reasonsOf(support).toStdString();
}

// A Pump that really pumps stays a Pump: only a note-only link becomes Bookkeeping.
TEST(T8_287CardValuedReferencesPart2P5, NoteWithoutNoteParamsStaysPump)
{
    const CardScript script = CardScript::parse(
        QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ Pump | Defined$ Self | NumAtt$ 1\n"));
    ASSERT_EQ(script.faces[0].abilities.size(), 1);
    EXPECT_EQ(script.faces[0].abilities[0].api, QStringLiteral("Pump"));
}
