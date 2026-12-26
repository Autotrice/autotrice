// T8-175: Bookkeeping NoteCards / NoteCardsFor / ClearNotedCardsFor and the Player.NotedFor<name> word.
// Scripts are copies of the printed shapes (Borderland Explorer) and made-up variants.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/player_spec.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
FaceSupport support(const QString &text)
{
    return checkSupport(CardScript::parse(text).faces[0]);
}

QString borderland(const QString &note, const QString &clear)
{
    return QStringLiteral(
               "Name:Test\nManaCost:1 G\nTypes:Creature Elf\nPT:3/1\n"
               "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ "
               "TrigChoose | TriggerDescription$ x\n"
               "SVar:TrigChoose:DB$ GenericChoice | TempRemember$ Chooser | ShowChoice$ ExceptSelf | Defined$ Player | "
               "Choices$ Discard,No | SubAbility$ DBDiscard\n"
               "SVar:Discard:DB$ Bookkeeping | Defined$ Remembered | ") +
           note +
           QStringLiteral(
               " | SpellDescription$ Discard a card.\n"
               "SVar:No:DB$ Nothing | SpellDescription$ Do not discard a card.\n"
               "SVar:DBDiscard:DB$ Discard | Defined$ Player.NotedForDiscard | Mode$ TgtChoose | SubAbility$ "
               "DBClearNotes\n"
               "SVar:DBClearNotes:DB$ Bookkeeping | Defined$ Player | ") +
           clear + QStringLiteral("\n");
}

bool allSupported(const FaceSupport &s)
{
    for (const auto &a : s.abilities) {
        if (!a.supported) {
            return false;
        }
    }
    return !s.abilities.isEmpty();
}
} // namespace

TEST(NotedPlayers, PlayerWordParsesTheNoteName)
{
    const PlayerSpec spec = PlayerSpec::parse(QStringLiteral("Player.NotedForDiscard"));
    EXPECT_EQ(spec.kind, PlayerSpec::Kind::NotedFor);
    EXPECT_EQ(spec.notedName, QStringLiteral("Discard"));
    EXPECT_EQ(PlayerSpec::parse(QStringLiteral("Player.NotedFor")).kind, PlayerSpec::Kind::Unsupported);
}

TEST(NotedPlayers, SelfNoteWithNameAndClearIsSupported)
{
    const FaceSupport s = support(borderland(QStringLiteral("NoteCards$ Self | NoteCardsFor$ Discard"),
                                             QStringLiteral("ClearNotedCardsFor$ Discard")));
    for (const auto &a : s.abilities) {
        EXPECT_TRUE(a.supported) << a.reasons.join(",").toStdString();
    }
}

TEST(NotedPlayers, ClearTakesSeveralNames)
{
    EXPECT_TRUE(allSupported(support(borderland(QStringLiteral("NoteCards$ Self | NoteCardsFor$ Diversion"),
                                                QStringLiteral("ClearNotedCardsFor$ Diversion,Intelligence")))));
}

TEST(NotedPlayers, OtherNoteSourcesStayManual)
{
    const FaceSupport s = support(borderland(QStringLiteral("NoteCards$ TriggeredSource | NoteCardsFor$ Discard"),
                                             QStringLiteral("ClearNotedCardsFor$ Discard")));
    bool refused = false;
    for (const auto &a : s.abilities) {
        refused = refused || a.reasons.contains(QStringLiteral("param:Bookkeeping.NoteCards"));
    }
    EXPECT_TRUE(refused);
}

TEST(NotedPlayers, NoteWithoutANameIsRefused)
{
    const FaceSupport s =
        support(borderland(QStringLiteral("NoteCards$ Self"), QStringLiteral("ClearNotedCardsFor$ Discard")));
    bool refused = false;
    for (const auto &a : s.abilities) {
        refused = refused || a.reasons.contains(QStringLiteral("param:Bookkeeping.NoteCards"));
    }
    EXPECT_TRUE(refused);
}
