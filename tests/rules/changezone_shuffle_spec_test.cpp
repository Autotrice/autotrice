// CHANGEZONE-SHUFFLE: `Shuffle$ True` on a remembered library move and on a spell shuffling itself into its library.
// Ability lines below are copied from Forge scripts as test input; the cards are not copied.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

static QStringList reasons(const char *text)
{
    return checkAbilityLink(ScriptAbility::parse(QString::fromLatin1(text)));
}

TEST(ChangeZoneShuffle, RememberedLibraryMoveShuffles)
{
    const QStringList r = reasons("DB$ ChangeZone | Defined$ Remembered | Origin$ Library | Destination$ Hand | "
                                  "Shuffle$ True | StackDescription$ None");
    EXPECT_TRUE(r.isEmpty()) << r.join(',').toStdString();
}

TEST(ChangeZoneShuffle, RememberedLibraryMoveRejectsOddShuffle)
{
    const QStringList r = reasons("DB$ ChangeZone | Defined$ Remembered | Origin$ Library | Destination$ Hand | "
                                  "Shuffle$ Maybe");
    EXPECT_TRUE(r.contains(QStringLiteral("param:ChangeZone.Shuffle")));
}

TEST(ChangeZoneShuffle, RememberedLibraryMoveAcceptsShuffleFalse)
{
    const QStringList r = reasons("DB$ ChangeZone | Defined$ Remembered | Origin$ Library | Destination$ Hand | "
                                  "Shuffle$ False");
    EXPECT_TRUE(r.isEmpty()) << r.join(',').toStdString();
}
