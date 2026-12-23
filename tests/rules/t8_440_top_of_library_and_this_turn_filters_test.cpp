// T8-440: top of library and this-turn filters.
// The card scripts: Kid Loki and La Forge (counters received this turn), Conspicuous Snoop and Skill
// Borrower (gaining the abilities of the top card of a library), Cloudstone Curio (`Triggered.Other+
// sharesPermanentTypeWith`). Lines are made up in Forge syntax (the cards' shapes only); no card text is copied.

#include <gtest/gtest.h>
#include <libcockatrice/rules/ability_grant.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/valid_selector.h>

using namespace rules;

namespace
{
/// A card sitting in a library, @p top deciding whether it is the first card.
CardFacts libraryCard(bool top, const QStringList &types, int controller = 1)
{
    CardFacts f;
    f.typesKnown = true;
    f.types = types;
    f.zoneName = QStringLiteral("deck");
    f.topOfZoneKnown = true;
    f.isTopOfZone = top;
    f.youControl = true;
    f.youControlKnown = true;
    f.controllerId = controller;
    return f;
}

GainedAbilities gains(const char *line)
{
    static const CardFace face;
    return GainedAbilities::parse(ScriptAbility::parse(QString::fromUtf8(line)), face);
}
} // namespace

TEST(T8_440TopOfLibraryAndThisTurnFilters, CountersReceivedSupported)
{
    EXPECT_TRUE(ValidSelector::parse("Creature.YouCtrl+countersReceivedThisTurn_GE1_P1P1_You").isSupported());
    EXPECT_TRUE(ValidSelector::parse("Permanent.YouCtrl+countersReceivedThisTurn_GE1_Any_You").isSupported());
    // Only the `You` putter is read.
    EXPECT_FALSE(ValidSelector::parse("Creature.countersReceivedThisTurn_GE1_P1P1_Opponent").isSupported());
}

TEST(T8_440TopOfLibraryAndThisTurnFilters, TopLibraryMatches)
{
    const ValidSelector top = ValidSelector::parse("Goblin.TopLibrary+YouCtrl");
    EXPECT_TRUE(top.isSupported());
    EXPECT_EQ(top.matches(libraryCard(true, {"Creature", "Goblin"})), Match::Yes);
    EXPECT_EQ(top.matches(libraryCard(false, {"Creature", "Goblin"})), Match::No);
    EXPECT_EQ(top.matches(libraryCard(true, {"Creature", "Elf"})), Match::No);
}

TEST(T8_440TopOfLibraryAndThisTurnFilters, GainsAbilitiesFromTopOfLibrary)
{
    // Snoop: the top card of your library, in the library.
    const GainedAbilities snoop = gains("Mode$ Continuous | AffectedDefined$ Self | EffectZone$ Battlefield | "
                                        "GainsAbilitiesOf$ Goblin.TopLibrary+YouCtrl | GainsAbilitiesOfZones$ Library");
    EXPECT_TRUE(snoop.supported()) << snoop.unsupported.join(QLatin1String(", ")).toStdString();
    EXPECT_TRUE(snoop.zones.contains(QStringLiteral("Library")));
    // Borrower: two alternatives separated by a comma.
    const GainedAbilities borrower =
        gains("Mode$ Continuous | AffectedDefined$ Self | EffectZone$ Battlefield | "
              "GainsAbilitiesOf$ Creature.TopLibrary+YouCtrl,Artifact.TopLibrary+YouCtrl | "
              "TopCardOfLibraryIs$ Creature,Artifact | GainsAbilitiesOfZones$ Library");
    EXPECT_TRUE(borrower.supported()) << borrower.unsupported.join(QLatin1String(", ")).toStdString();
    EXPECT_TRUE(borrower.hasTopCard);
    // A Library zone is read from its top card only: without TopLibrary the zone stays manual.
    const GainedAbilities noTop =
        gains("Mode$ Continuous | AffectedDefined$ Self | GainsAbilitiesOf$ Goblin.YouCtrl | GainsAbilitiesOfZones$ Library");
    EXPECT_FALSE(noTop.supported());
    // A top-of-library selector read from another zone is not a link the server can follow.
    const GainedAbilities elsewhere =
        gains("Mode$ Continuous | AffectedDefined$ Self | GainsAbilitiesOf$ Goblin.TopLibrary+YouCtrl");
    EXPECT_FALSE(elsewhere.supported());
}

TEST(T8_440TopOfLibraryAndThisTurnFilters, CountersReceivedMatches)
{
    CardFacts f;
    f.typesKnown = true;
    f.types = {"Creature"};
    f.youControl = true;
    f.youControlKnown = true;
    f.controllerId = 7;
    f.sourceControllerId = 7;
    f.countersReceivedThisTurnKnown = true;
    f.countersReceivedThisTurn = {{7, "P1P1", 1}, {7, "P1P1", 2}, {7, "CHARGE", 1}, {8, "P1P1", 5}};
    EXPECT_EQ(ValidSelector::parse("Creature.countersReceivedThisTurn_GE1_P1P1_You").matches(f), Match::Yes);
    EXPECT_EQ(ValidSelector::parse("Creature.countersReceivedThisTurn_GE3_P1P1_You").matches(f), Match::Yes);
    EXPECT_EQ(ValidSelector::parse("Creature.countersReceivedThisTurn_GE4_P1P1_You").matches(f), Match::No);
    EXPECT_EQ(ValidSelector::parse("Creature.countersReceivedThisTurn_GE1_Any_You").matches(f), Match::Yes);
    EXPECT_EQ(ValidSelector::parse("Creature.countersReceivedThisTurn_GE1_M1M1_You").matches(f), Match::No);
    // Another player's counters are not the ones you put.
    f.countersReceivedThisTurn = {{8, "P1P1", 5}};
    EXPECT_EQ(ValidSelector::parse("Creature.countersReceivedThisTurn_GE1_P1P1_You").matches(f), Match::No);
    // An unread (or truncated) history answers Unknown, never No.
    f.countersReceivedThisTurnKnown = false;
    EXPECT_EQ(ValidSelector::parse("Creature.countersReceivedThisTurn_GE1_P1P1_You").matches(f), Match::Unknown);
}

TEST(T8_440TopOfLibraryAndThisTurnFilters, TriggeredOtherSharesPermanentType)
{
    const ValidSelector s = ValidSelector::parse("Triggered.Other+sharesPermanentTypeWith");
    EXPECT_TRUE(s.isSupported()) << s.unsupported.join(QLatin1String(", ")).toStdString();

    CardFacts f;
    f.typesKnown = true;
    f.types = {"Artifact", "Creature"};
    // The trigger's card is known: another artifact.
    f.triggeredCardObject.known = true;
    f.triggeredCardObject.isObject = false;
    f.triggeredCardTypeRef.known = true;
    f.triggeredCardTypeRef.types = {"Artifact", "Land"};
    EXPECT_EQ(s.matches(f), Match::Yes);
    // The trigger's card itself is not `Other`.
    f.triggeredCardObject.isObject = true;
    EXPECT_EQ(s.matches(f), Match::No);
    // No shared card type.
    f.triggeredCardObject.isObject = false;
    f.triggeredCardTypeRef.types = {"Land"};
    EXPECT_EQ(s.matches(f), Match::No);
    // Without the trigger's card the selector cannot answer.
    f.triggeredCardObject.known = false;
    f.triggeredCardTypeRef.known = false;
    EXPECT_EQ(s.matches(f), Match::Unknown);
}

TEST(T8_440TopOfLibraryAndThisTurnFilters, OtherElsewhereIsStillNotTheSource)
{
    CardFacts f;
    f.typesKnown = true;
    f.types = {"Creature"};
    f.isSource = true;
    EXPECT_EQ(ValidSelector::parse("Card.Other").matches(f), Match::No);
    f.isSource = false;
    EXPECT_EQ(ValidSelector::parse("Card.Other").matches(f), Match::Yes);
}
