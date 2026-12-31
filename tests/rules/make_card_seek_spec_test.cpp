// MakeCard and Seek remaining shapes: MakeCard and Seek remaining shapes
// Scripts are made-up cards.

#include "test_helpers.h"

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/effects/seek_make_card.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
using rules_test::supported;
} // namespace

TEST(MakeCardSeekSpecTest, SeekTypesList)
{
    EXPECT_TRUE(supported("Seek | Types$ Card.Land,Card.nonLand"));
    EXPECT_TRUE(supported("Seek | Num$ 2 | Types$ Creature,Instant"));
    EXPECT_TRUE(supported("Seek | Type$ Card.Instant,Card.Sorcery")); // the one-selector form still works
}

TEST(MakeCardSeekSpecTest, SeekTypesListStillRefusesWhatItCannotRead)
{
    EXPECT_FALSE(supported("Seek | Types$ Card.Land,Card.Bogus$Thing"));
    EXPECT_FALSE(supported("Seek | Type$ Land | Types$ Card.Land,Card.nonLand"));
    EXPECT_FALSE(supported("Seek | Types$ Card.Land,Card.nonLand | Defined$ Opponent"));
}

TEST(MakeCardSeekSpecTest, SeekNumFromACountSVar)
{
    EXPECT_TRUE(supported("Seek | Num$ X | Type$ Card.nonLand", "SVar:X:Count$Valid Land.YouCtrl\n"));
    EXPECT_TRUE(supported("Seek | Num$ Y | Types$ Land,Creature", "SVar:Y:Count$Valid Land.YouCtrl\n"));
    EXPECT_FALSE(supported("Seek | Num$ Y | Type$ Land")); // no SVar: nothing to compute
}

TEST(MakeCardSeekSpecTest, MakeCardIntoTheLibrary)
{
    EXPECT_TRUE(supported("MakeCard | Conjure$ True | Name$ Test Flyer | Zone$ Library | Amount$ 4"));
    EXPECT_TRUE(supported("MakeCard | Conjure$ True | Name$ Test Flyer | Zone$ Library | LibraryPosition$ 0"));
    EXPECT_FALSE(supported("MakeCard | Conjure$ True | Name$ Test Flyer | Zone$ Library | LibraryPosition$ -1"));
    EXPECT_FALSE(supported("MakeCard | Conjure$ True | Name$ Test Flyer | Zone$ Hand | LibraryPosition$ 0"));
}

TEST(MakeCardSeekSpecTest, ChosenNameAndSpellbookStayManual)
{
    EXPECT_FALSE(supported("MakeCard | Conjure$ True | Name$ ChosenName | Zone$ Battlefield"));
    EXPECT_FALSE(supported("MakeCard | Conjure$ True | DefinedName$ ChosenCard | Zone$ Hand"));
    EXPECT_FALSE(supported("MakeCard | Conjure$ True | Spellbook$ A,B | Zone$ Hand"));
}

TEST(MakeCardSeekSpecTest, DraftSpellbookUnescapesSemicolonCommas)
{
    const QStringList names =
        draftSpellbook(QStringLiteral("Jor Kadeen; the Prevailer,Boseiju; Who Endures, Plain Card"));
    EXPECT_EQ(names, (QStringList{QStringLiteral("Jor Kadeen, the Prevailer"), QStringLiteral("Boseiju, Who Endures"),
                                  QStringLiteral("Plain Card")}));
}
