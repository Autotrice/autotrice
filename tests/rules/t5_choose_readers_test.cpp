// T5B choose readers: land type choices, random type picks, the colour read only by an Animate, the name a MakeCard
// takes, and the later spell links that read a chosen type/colour/name. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/choose_spec.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
ChooseSpec
specOf(const char *link, const QMap<QString, QString> *svars = nullptr, const QStringList *landTypes = nullptr)
{
    return ChooseSpec::parse(ScriptAbility::parse(QString::fromLatin1(link)), nullptr, svars, landTypes);
}

QStringList typeReaderReasons(const char *choose, const QMap<QString, QString> &svars)
{
    return chosenTypeSpellReaderReasons(ScriptAbility::parse(QString::fromLatin1(choose)), &svars);
}

QStringList nameReaderReasons(const char *choose, const QMap<QString, QString> &svars)
{
    return chosenNameSpellReaderReasons(ScriptAbility::parse(QString::fromLatin1(choose)), &svars);
}
} // namespace

// Type$ Land / Nonbasic Land: the land subtypes the card scripts use.
TEST(T5ChooseReaders, LandTypeChoicesComeFromTheLibrarySubtypes)
{
    const QStringList lands = {"Desert", "Forest", "Gate", "Island"};
    const ChooseSpec land = specOf("DB$ ChooseType | Type$ Land", nullptr, &lands);
    EXPECT_TRUE(land.reasons.isEmpty());
    EXPECT_EQ(land.options, lands);
    const ChooseSpec nonbasic = specOf("DB$ ChooseType | Type$ Nonbasic Land", nullptr, &lands);
    EXPECT_TRUE(nonbasic.reasons.isEmpty());
    EXPECT_EQ(nonbasic.options, (QStringList{"Desert", "Gate"}));
    // The support check has no library: it assumes the list exists.
    EXPECT_TRUE(specOf("DB$ ChooseType | Type$ Land").reasons.isEmpty());
    // An indexed list without land subtypes can't offer the choice.
    const QStringList noLands;
    EXPECT_TRUE(
        specOf("DB$ ChooseType | Type$ Land", nullptr, &noLands).reasons.contains("choose:land-types-unavailable"));
}

TEST(T5ChooseReaders, TheLibraryIndexesLandSubtypes)
{
    CardScriptLibrary library;
    library.addScript("a", QStringLiteral("Name:Test Gate\nTypes:Land Gate\n"));
    library.addScript("b", QStringLiteral("Name:Test Forest\nTypes:Basic Land Forest\n"));
    library.addScript("c", QStringLiteral("Name:Test Bear\nTypes:Creature Bear\n"));
    // A creature land's Dryad is a creature type, not a land type.
    library.addScript("d", QStringLiteral("Name:Test Arbor\nTypes:Creature Land Forest Dryad\n"));
    library.addScript("e", QStringLiteral("Name:Test Dryad\nTypes:Creature Dryad\n"));
    EXPECT_EQ(library.landTypes(), (QStringList{"Forest", "Gate"}));
}

// AtRandom$ True on a type pick: the server draws from the same closed list.
TEST(T5ChooseReaders, ARandomTypePickIsRead)
{
    const ChooseSpec random = specOf("DB$ ChooseType | Type$ Basic Land | AtRandom$ True");
    EXPECT_TRUE(random.reasons.isEmpty());
    EXPECT_TRUE(random.random);
    EXPECT_TRUE(specOf("DB$ ChooseType | Type$ Basic Land | AtRandom$ False").reasons.isEmpty());
    EXPECT_TRUE(specOf("DB$ ChooseType | Type$ Basic Land | Secretly$ True").reasons.contains("choose:type-shape"));
    EXPECT_TRUE(specOf("DB$ ChooseType | Type$ Basic Land | AtRandom$ Maybe").reasons.contains("choose:type-shape"));
}

// A colour stored for several picks is fine when only an Animate reads it; unrelated later links are ignored.
TEST(T5ChooseReaders, TheStoredColoursAreJudgedByTheirRealReaders)
{
    const QMap<QString, QString> animateThenDraw = {
        {"Animate", "DB$ Animate | Colors$ ChosenColor | SubAbility$ DBDraw"},
        {"DBDraw", "DB$ Draw | NumCards$ 1"},
    };
    const ChooseSpec ok = specOf("DB$ ChooseColor | OrColors$ True | SubAbility$ Animate", &animateThenDraw);
    EXPECT_TRUE(ok.reasons.isEmpty()) << ok.reasons.join(",").toStdString();

    const QMap<QString, QString> animateThenPump = {
        {"Animate", "DB$ Animate | Colors$ ChosenColor | SubAbility$ DBPump"},
        {"DBPump", "DB$ Pump | Defined$ Self | KW$ Protection from ChosenColor"},
    };
    EXPECT_TRUE(specOf("DB$ ChooseColor | OrColors$ True | SubAbility$ Animate", &animateThenPump)
                    .reasons.contains("choose:color-shape"));

    const QMap<QString, QString> animateThenCleanup = {
        {"Animate", "DB$ Animate | Colors$ ChosenColor | SubAbility$ DBCleanup"},
        {"DBCleanup", "DB$ Cleanup | ClearChosenColor$ True"},
    };
    EXPECT_TRUE(specOf("DB$ ChooseColor | Random$ True | SubAbility$ Animate", &animateThenCleanup).reasons.isEmpty());
}

// MakeCard is the link the server hands the chosen name to, whatever zone it builds the card in.
TEST(T5ChooseReaders, AMakeCardReadsTheChosenName)
{
    const QMap<QString, QString> token = {{"DBM", "DB$ MakeCard | Name$ ChosenName | Zone$ None"}};
    EXPECT_TRUE(specOf("DB$ NameCard | ChooseFromList$ Alpha,Beta", &token).reasons.isEmpty());
    const QMap<QString, QString> hand = {{"DBM", "DB$ MakeCard | Name$ ChosenName | Zone$ Hand"}};
    EXPECT_TRUE(specOf("DB$ NameCard | ChooseFromList$ Alpha,Beta", &hand).reasons.isEmpty());
    // A display-only mention is not a reader.
    const QMap<QString, QString> described = {
        {"DBP", "DB$ Play | CopyFromChosenName$ True | DescriptionFromChosenName$ True"}};
    EXPECT_TRUE(specOf("DB$ NameCard | ChooseFromList$ Alpha,Beta", &described).reasons.isEmpty());
    // A real value reader still is one.
    const QMap<QString, QString> value = {{"DBX", "DB$ Pump | KW$ ChosenName"}};
    EXPECT_TRUE(specOf("DB$ NameCard | ChooseFromList$ Alpha,Beta", &value).reasons.contains("choose:name-reader"));
    // Excluding earlier names is not read yet.
    EXPECT_TRUE(specOf("DB$ NameCard | ChooseFromList$ Alpha,Beta | ExcludeChosen$ True")
                    .reasons.contains("choose:name-excludechosen"));
    // The MakeCard link itself may still keep the face manual for its own reasons (zone, conjure): this is only
    // about the name being read.
}

// A later link of a spell reads the name: the chain's own reads are judged one link at a time, and conditions and
// amounts are worked out at resolve time.
TEST(T5ChooseReaders, ASpellsLaterNameLinks)
{
    EXPECT_TRUE(
        nameReaderReasons("SP$ NameCard | SubAbility$ DBD", {{"DBD", "DB$ Discard | DiscardValid$ Card.NamedCard"}})
            .isEmpty());
    EXPECT_TRUE(nameReaderReasons("SP$ NameCard | SubAbility$ DBD",
                                  {{"DBD", "DB$ GainLife | LifeAmount$ Count$Valid Card.NamedCard"}})
                    .isEmpty());
    EXPECT_TRUE(nameReaderReasons("SP$ NameCard | SubAbility$ DBD",
                                  {{"DBD", "DB$ GainLife | LifeAmount$ X"}, {"X", "Count$Valid Card.NamedCard"}})
                    .isEmpty());
    EXPECT_TRUE(nameReaderReasons("SP$ NameCard | SubAbility$ DBD", {{"DBD", "DB$ Play | CopyFromChosenName$ True"}})
                    .isEmpty());
    // A SubAbility$ value is a link to walk, not a read of this link.
    EXPECT_TRUE(
        nameReaderReasons("SP$ NameCard | SubAbility$ DBR", {{"DBR", "DB$ RevealHand | SubAbility$ DBD"},
                                                             {"DBD", "DB$ Discard | DiscardValid$ Card.NamedCard"}})
            .isEmpty());
    // The Pump handler is not handed the name.
    EXPECT_TRUE(nameReaderReasons("SP$ NameCard | SubAbility$ DBD", {{"DBD", "DB$ Pump | ValidTgts$ Card.NamedCard"}})
                    .contains("choose:spell-reader"));
}

// A later link of a spell reads the type or colour.
TEST(T5ChooseReaders, ASpellsLaterTypeLinks)
{
    EXPECT_TRUE(
        typeReaderReasons("SP$ ChooseType | Type$ Creature | SubAbility$ DBD",
                          {{"DBD", "DB$ DealDamage | NumDmg$ X"}, {"X", "Count$Valid Permanent.ChosenType+YouCtrl"}})
            .isEmpty());
    EXPECT_TRUE(typeReaderReasons("SP$ ChooseType | Type$ Creature | SubAbility$ DBD",
                                  {{"DBD", "DB$ ChangeZone | ChangeType$ Creature.ChosenType | Origin$ Graveyard | "
                                           "Destination$ Battlefield"}})
                    .isEmpty());
    // Play is not handed a spell's chosen type.
    EXPECT_TRUE(typeReaderReasons("SP$ ChooseType | Type$ Creature | SubAbility$ DBD",
                                  {{"DBD", "DB$ Play | Valid$ Card.ChosenType | Amount$ 1"}})
                    .contains("choose:spell-reader"));
    // #2378: AnimateAll takes Types$ ChosenType into its buff the way Animate does, so it reads the spell's choice.
    EXPECT_TRUE(typeReaderReasons("SP$ ChooseType | Type$ Creature | SubAbility$ DBD",
                                  {{"DBD", "DB$ AnimateAll | ValidCards$ Creature | Types$ ChosenType"}})
                    .isEmpty());
    // A mass GainControl is not a reader the server applies the choice to.
    EXPECT_TRUE(typeReaderReasons("SP$ ChooseType | Type$ Creature | SubAbility$ DBD",
                                  {{"DBD", "DB$ GainControl | AllValid$ Creature.ChosenType"}})
                    .contains("choose:spell-reader"));
}

// ChooseNumber: a lone Min$ is a free number from it up; bounds and the later read are still checked.
TEST(T5ChooseReaders, ChooseNumberBoundsAndUse)
{
    const QMap<QString, QString> read = {{"Y", "Count$ChosenNumber"}};
    const ChooseNumberSpec lone =
        ChooseNumberSpec::parse(ScriptAbility::parse("DB$ ChooseNumber | Min$ 1 | SubAbility$ DBNext"), &read);
    EXPECT_TRUE(lone.reasons.isEmpty()) << lone.reasons.join(",").toStdString();
    EXPECT_TRUE(lone.unbounded);
    EXPECT_EQ(lone.min, 1);
    const ChooseNumberSpec range =
        ChooseNumberSpec::parse(ScriptAbility::parse("DB$ ChooseNumber | Min$ 1 | Max$ 3 | SubAbility$ DBNext"), &read);
    EXPECT_TRUE(range.reasons.isEmpty());
    EXPECT_FALSE(range.unbounded);
    EXPECT_TRUE(ChooseNumberSpec::parse(ScriptAbility::parse("DB$ ChooseNumber | Min$ 3 | Max$ 1"), &read)
                    .reasons.contains("choosenumber:range"));
    EXPECT_TRUE(
        ChooseNumberSpec::parse(ScriptAbility::parse("DB$ ChooseNumber | Min$ 1 | Max$ 3 | Defined$ Opponent"), &read)
            .reasons.contains("choosenumber:defined"));
    // The number must be read by a later link of the resolve.
    const QMap<QString, QString> none;
    EXPECT_TRUE(
        checkAbilityLink(ScriptAbility::parse("DB$ ChooseNumber | Min$ 1 | Max$ 3 | SubAbility$ DBNext"), false, &none)
            .contains("choosenumber:unused"));
    EXPECT_TRUE(
        checkAbilityLink(ScriptAbility::parse("DB$ ChooseNumber | Min$ 1 | Max$ 3 | SubAbility$ DBNext"), false, &read)
            .isEmpty());
}
