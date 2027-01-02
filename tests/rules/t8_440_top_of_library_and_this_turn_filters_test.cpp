// Top of library and this-turn filters.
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
    const GainedAbilities noTop = gains(
        "Mode$ Continuous | AffectedDefined$ Self | GainsAbilitiesOf$ Goblin.YouCtrl | GainsAbilitiesOfZones$ Library");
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
    f.mutableCold().countersReceivedThisTurn = {{7, "P1P1", 1}, {7, "P1P1", 2}, {7, "CHARGE", 1}, {8, "P1P1", 5}};
    EXPECT_EQ(ValidSelector::parse("Creature.countersReceivedThisTurn_GE1_P1P1_You").matches(f), Match::Yes);
    EXPECT_EQ(ValidSelector::parse("Creature.countersReceivedThisTurn_GE3_P1P1_You").matches(f), Match::Yes);
    EXPECT_EQ(ValidSelector::parse("Creature.countersReceivedThisTurn_GE4_P1P1_You").matches(f), Match::No);
    EXPECT_EQ(ValidSelector::parse("Creature.countersReceivedThisTurn_GE1_Any_You").matches(f), Match::Yes);
    EXPECT_EQ(ValidSelector::parse("Creature.countersReceivedThisTurn_GE1_M1M1_You").matches(f), Match::No);
    // Another player's counters are not the ones you put.
    f.mutableCold().countersReceivedThisTurn = {{8, "P1P1", 5}};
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
    f.mutableCold().triggeredCardTypeRef.known = true;
    f.mutableCold().triggeredCardTypeRef.types = {"Artifact", "Land"};
    EXPECT_EQ(s.matches(f), Match::Yes);
    // The trigger's card itself is not `Other`.
    f.triggeredCardObject.isObject = true;
    EXPECT_EQ(s.matches(f), Match::No);
    // No shared card type.
    f.triggeredCardObject.isObject = false;
    f.mutableCold().triggeredCardTypeRef.types = {"Land"};
    EXPECT_EQ(s.matches(f), Match::No);
    // Without the trigger's card the selector cannot answer.
    f.triggeredCardObject.known = false;
    f.mutableCold().triggeredCardTypeRef.known = false;
    EXPECT_EQ(s.matches(f), Match::Unknown);
}

TEST(T8_440TopOfLibraryAndThisTurnFilters, SharedPermanentTypeIsNotASharedSupertypeOrKindred)
{
    const ValidSelector permanentType = ValidSelector::parse("Triggered.Other+sharesPermanentTypeWith");
    const ValidSelector cardType = ValidSelector::parse("Card.sharesCardTypeWith TriggeredCard");
    ASSERT_TRUE(permanentType.isSupported());
    ASSERT_TRUE(cardType.isSupported());

    CardFacts f;
    f.typesKnown = true;
    f.triggeredCardObject.known = true;
    f.triggeredCardObject.isObject = false;
    f.mutableCold().triggeredCardTypeRef.known = true;
    const auto expectBoth = [&](const QStringList &card, const QStringList &entered, Match permanent, Match any) {
        f.types = card;
        f.mutableCold().triggeredCardTypeRef.types = entered;
        const std::string what = (card.join(QLatin1Char(' ')) + " / " + entered.join(QLatin1Char(' '))).toStdString();
        EXPECT_EQ(permanentType.matches(f), permanent) << what;
        EXPECT_EQ(cardType.matches(f), any) << what;
    };

    // Supertypes are neither permanent types nor card types.
    expectBoth({"Legendary", "Enchantment"}, {"Legendary", "Creature", "Elf"}, Match::No, Match::No);
    expectBoth({"Snow", "Land"}, {"Snow", "Creature"}, Match::No, Match::No);
    expectBoth({"World", "Enchantment"}, {"World", "Artifact"}, Match::No, Match::No);
    expectBoth({"Basic", "Land", "Forest"}, {"Basic", "Creature"}, Match::No, Match::No);
    // Neither is a shared subtype.
    expectBoth({"Artifact", "Elf"}, {"Creature", "Elf"}, Match::No, Match::No);
    // Kindred (once Tribal) is a card type, but not a permanent type.
    expectBoth({"Kindred", "Enchantment", "Faerie"}, {"Kindred", "Artifact", "Faerie"}, Match::No, Match::Yes);
    expectBoth({"Tribal", "Enchantment", "Faerie"}, {"Kindred", "Artifact", "Faerie"}, Match::No, Match::Yes);
    expectBoth({"Kindred", "Enchantment", "Faerie"}, {"Kindred", "Enchantment", "Rogue"}, Match::Yes, Match::Yes);
    // Instant and sorcery are card types only.
    expectBoth({"Instant"}, {"Instant"}, Match::No, Match::Yes);
    expectBoth({"Sorcery"}, {"Legendary", "Sorcery"}, Match::No, Match::Yes);
    expectBoth({"Instant"}, {"Sorcery"}, Match::No, Match::No);
    // One permanent type in common is enough.
    expectBoth({"Artifact", "Creature", "Golem"}, {"Artifact"}, Match::Yes, Match::Yes);
    expectBoth({"Artifact"}, {"Legendary", "Artifact", "Creature"}, Match::Yes, Match::Yes);
    for (const char *type : {"Artifact", "Battle", "Creature", "Enchantment", "Land", "Planeswalker"}) {
        expectBoth({type}, {"Legendary", type}, Match::Yes, Match::Yes);
    }

    // Types that aren't known answer Unknown, on either side.
    f.typesKnown = false;
    expectBoth({}, {"Artifact"}, Match::Unknown, Match::Unknown);
    f.typesKnown = true;
    f.typesMutable = true;
    expectBoth({"Artifact"}, {"Artifact"}, Match::Unknown, Match::Unknown);
    f.typesMutable = false;
    f.mutableCold().triggeredCardTypeRef.typesMutable = true;
    expectBoth({"Artifact"}, {"Artifact"}, Match::Unknown, Match::Unknown);
    f.mutableCold().triggeredCardTypeRef.typesMutable = false;
    f.mutableCold().triggeredCardTypeRef.known = false;
    expectBoth({"Artifact"}, {}, Match::Unknown, Match::Unknown);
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
