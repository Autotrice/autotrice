// Attachment selectors answer from full nested facts, honest Unknowns and ORed restrictions.

#include <gtest/gtest.h>
#include <libcockatrice/rules/valid_selector.h>
#include <memory>

using namespace rules;

namespace
{
CardFacts creatureFacts(bool targetKnown, bool targetControls)
{
    CardFacts f;
    f.typesKnown = true;
    f.types = {"Creature"};
    f.targetPlayerKnown = targetKnown;
    f.controlledByTarget = targetControls;
    return f;
}

CardFacts cardOf(const QStringList &types, const QStringList &keywords = {})
{
    CardFacts f;
    f.typesKnown = true;
    f.types = types;
    f.keywordsKnown = true;
    f.keywords = keywords;
    return f;
}

std::shared_ptr<const CardFacts> shared(const CardFacts &facts)
{
    return std::make_shared<const CardFacts>(facts);
}

Match test(const QString &selector, const CardFacts &card)
{
    const ValidSelector s = ValidSelector::parse(selector);
    EXPECT_TRUE(s.isSupported()) << selector.toStdString();
    return s.matches(card);
}
} // namespace

TEST(ValidSelectorControlledBy, TargetedPlayerForms)
{
    for (const char *text : {"Creature.ControlledBy Targeted", "Creature.ControlledBy TargetedPlayer"}) {
        const ValidSelector s = ValidSelector::parse(QString::fromLatin1(text));
        ASSERT_TRUE(s.isSupported()) << text;
        EXPECT_EQ(s.matches(creatureFacts(true, true)), Match::Yes);
        EXPECT_EQ(s.matches(creatureFacts(true, false)), Match::No);
        EXPECT_EQ(s.matches(creatureFacts(false, false)), Match::Unknown);
    }
}

// (1) The host facts are full facts: a nested power/toughness or granted-keyword read sees them.
TEST(ValidSelectorAttachmentFacts, NestedHostReadsPowerAndGrantedKeywords)
{
    CardFacts host = cardOf({"Creature"}, {"Flying"});
    host.powerKnown = true;
    host.power = 3;
    host.toughness = 2;

    CardFacts aura = cardOf({"Enchantment", "Aura"}, {"Flying"});
    aura.attachedKnown = true;
    aura.attached = true;
    aura.mutableCold().attachedToFacts = shared(host);

    EXPECT_EQ(test("Aura.AttachedTo Creature.powerGE3", aura), Match::Yes);
    EXPECT_EQ(test("Aura.AttachedTo Creature.toughnessLE1", aura), Match::No);
    EXPECT_EQ(test("Aura.AttachedTo Creature.withFlying", aura), Match::Yes);
    EXPECT_EQ(test("Aura.AttachedTo Creature.withoutFlying", aura), Match::No);

    // The same through the attachment list of the other side.
    CardFacts enchanted = cardOf({"Creature"});
    enchanted.attachedCardsKnown = true;
    enchanted.mutableCold().attachedCardFacts = {shared(aura)};
    EXPECT_EQ(test("Creature.EnchantedBy Aura.withFlying", enchanted), Match::Yes);
}

// (2) An unresolved "you" id leaves AttachedTo You / Player.You / Opponent open, like YouCtrl / OppCtrl.
TEST(ValidSelectorAttachmentFacts, UnresolvedYouStaysUnknown)
{
    CardFacts curse = cardOf({"Enchantment", "Aura"});
    curse.attachedToPlayerKnown = true;
    curse.mutableCold().attachedToPlayerId = 7;
    curse.attachedToPlayerIsYouKnown = false;

    EXPECT_EQ(test("Aura.AttachedTo You", curse), Match::Unknown);
    EXPECT_EQ(test("Aura.AttachedTo Player.You", curse), Match::Unknown);
    EXPECT_EQ(test("Aura.AttachedTo Opponent", curse), Match::Unknown);
    EXPECT_EQ(test("Aura.AttachedTo Player.Opponent", curse), Match::Unknown);
    // Naming any player is still answerable without knowing which one.
    EXPECT_EQ(test("Aura.AttachedTo Player", curse), Match::Yes);

    curse.attachedToPlayerIsYouKnown = true;
    curse.attachedToPlayerIsYou = false;
    EXPECT_EQ(test("Aura.AttachedTo You", curse), Match::No);
    EXPECT_EQ(test("Aura.AttachedTo Opponent", curse), Match::Yes);
    EXPECT_EQ(test("Aura.AttachedTo Player.Other", curse), Match::Yes);
}

// (3) Attachment-kind checks honour a mutable type line instead of reading raw types.
TEST(ValidSelectorAttachmentFacts, MutableAttachmentTypesAreUnknown)
{
    CardFacts creature = cardOf({"Creature"});
    creature.attachedCardsKnown = true;
    CardFacts aura = cardOf({"Enchantment", "Aura"});
    aura.typesMutable = true;
    creature.mutableCold().attachedCardFacts = {shared(aura)};
    EXPECT_EQ(test("Creature.EnchantedBy Aura", creature), Match::Unknown);

    CardFacts equipment = cardOf({"Artifact", "Equipment"});
    equipment.typesMutable = true;
    creature.mutableCold().attachedCardFacts = {shared(equipment)};
    EXPECT_EQ(test("Creature.EquippedBy Equipment", creature), Match::Unknown);
    EXPECT_EQ(test("Creature.EquippedByEnchanted", creature), Match::Unknown);

    CardFacts fortification = cardOf({"Artifact", "Fortification"});
    fortification.typesMutable = true;
    creature.mutableCold().attachedCardFacts = {shared(fortification)};
    EXPECT_EQ(test("Creature.FortifiedBy", creature), Match::Unknown);
}

// (3) Player host words that the reader cannot answer are no longer accepted.
TEST(ValidSelectorAttachmentFacts, UnreadPlayerHostWordsStayUnsupported)
{
    EXPECT_FALSE(ValidSelector::parse("Aura.AttachedTo Player.EquippedBy").isSupported());
    EXPECT_FALSE(ValidSelector::parse("Aura.AttachedTo Player.AttachedBy").isSupported());
}

// (5) The plain FortifiedBy is source-relative like the plain EnchantedBy / EquippedBy.
TEST(ValidSelectorAttachmentFacts, PlainFortifiedByIsSourceRelative)
{
    CardFacts creature = cardOf({"Creature"});
    creature.attachedCardsKnown = true;
    creature.mutableCold().attachedCardFacts = {shared(cardOf({"Artifact", "Fortification"}))};
    EXPECT_EQ(test("Creature.FortifiedBy", creature), Match::No);
    creature.sourceAttachedTo = true;
    EXPECT_EQ(test("Creature.FortifiedBy", creature), Match::Yes);
}

// (6) Several Enchant lines are ORed: one that matches wins over one that does not.
TEST(ValidSelectorAttachmentFacts, EnchantRestrictionsAreOred)
{
    CardFacts aura = cardOf({"Enchantment", "Aura"}, {"Enchant:Creature", "Enchant:Land"});
    CardFacts land = cardOf({"Land"});
    aura.mutableCold().sourceFacts = shared(land);
    EXPECT_EQ(test("Aura.CanEnchantSource", aura), Match::Yes);

    CardFacts artifact = cardOf({"Artifact"});
    aura.mutableCold().sourceFacts = shared(artifact);
    EXPECT_EQ(test("Aura.CanEnchantSource", aura), Match::No);

    // An unreadable line does not hide a later line that matches.
    aura.keywords = {"Enchant:Creature.withCounterP1P1", "Enchant:Land"};
    aura.mutableCold().sourceFacts = shared(land);
    EXPECT_EQ(test("Aura.CanEnchantSource", aura), Match::Yes);

    // Nothing matches, but one line is unreadable: never a firm No.
    aura.mutableCold().sourceFacts = shared(artifact);
    EXPECT_EQ(test("Aura.CanEnchantSource", aura), Match::Unknown);
}

// (7) An Aura on a creature (or attached to nothing) is a known No for AttachedTo Player.
TEST(ValidSelectorAttachmentFacts, AuraOnCreatureIsNotAttachedToAPlayer)
{
    CardFacts aura = cardOf({"Enchantment", "Aura"});
    aura.attachedKnown = true;
    aura.attached = true;
    aura.attachedToPlayerKnown = true;
    aura.mutableCold().attachedToPlayerId = -1;
    aura.attachedToPlayerIsYouKnown = true;

    EXPECT_EQ(test("Aura.AttachedTo Player", aura), Match::No);
    EXPECT_EQ(test("Aura.AttachedTo You", aura), Match::No);
    EXPECT_EQ(test("Aura.AttachedTo Opponent", aura), Match::No);
    EXPECT_EQ(test("Aura.AttachedTo Player.EnchantedBy", aura), Match::No);

    // Not read at all stays open.
    aura.attachedToPlayerKnown = false;
    EXPECT_EQ(test("Aura.AttachedTo Player", aura), Match::Unknown);
}
