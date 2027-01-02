// `AttachedTo <selector or Defined>`, `EnchantedBy`/`EquippedBy` <selector>,
// `CanEnchantSource` and kin read the nested selector against the host / attachment facts.

#include <gtest/gtest.h>
#include <libcockatrice/rules/valid_selector.h>
#include <memory>

using namespace rules;

namespace
{
CardFacts cardOf(const QStringList &types)
{
    CardFacts f;
    f.typesKnown = true;
    f.types = types;
    return f;
}

std::shared_ptr<const CardFacts> shared(const CardFacts &facts)
{
    return std::make_shared<const CardFacts>(facts);
}

Match test(const QString &selector, const CardFacts &card)
{
    const ValidSelector s = ValidSelector::parse(selector);
    EXPECT_TRUE(s.isSupported()) << selector.toStdString() << " -> "
                                 << s.unsupported.join(QLatin1Char(',')).toStdString();
    return s.matches(card);
}
} // namespace

TEST(T5SelAttachmentRefs, ParsesNestedSelectors)
{
    for (const char *text :
         {"Aura.AttachedTo Creature.YouCtrl", "Aura.AttachedTo Permanent.YouCtrl", "Aura.AttachedTo Targeted",
          "Aura.AttachedTo Creature.EnchantedBy", "Aura.AttachedTo Creature.EquippedBy", "Aura.AttachedTo Card.Self",
          "Aura.AttachedTo Creature.attacking", "Aura.AttachedTo Player.EnchantedBy", "Aura.AttachedTo You",
          "Creature.EnchantedBy Aura.YouCtrl", "Creature.EnchantedBy Aura.Other",
          "Creature.EquippedByValid Equipment.Legendary", "Card.FortifiedBy", "Card.EquippedByEnchanted",
          "Aura.CanEnchantSource", "Creature.CanBeEnchantedBy", "Aura.CanEnchantEquippedBy",
          "Aura.AttachedTo Creature.!EnchantedBy"}) {
        EXPECT_TRUE(ValidSelector::parse(text).isSupported()) << text;
    }
    // A nested selector the parser does not understand keeps the whole property unsupported.
    EXPECT_FALSE(ValidSelector::parse("Aura.AttachedTo Creature.bogusProp").isSupported());
    EXPECT_FALSE(ValidSelector::parse("Creature.EnchantedBy Aura.bogusProp").isSupported());
}

TEST(T5SelAttachmentRefs, AttachedToJudgesTheHostFacts)
{
    CardFacts aura = cardOf({"Enchantment", "Aura"});
    aura.attachedKnown = true;
    aura.attached = true;

    std::shared_ptr<CardFacts> host = std::make_shared<CardFacts>(cardOf({"Creature"}));
    host->youControl = true;
    aura.mutableCold().attachedToFacts = host;
    EXPECT_EQ(test("Aura.AttachedTo Creature.YouCtrl", aura), Match::Yes);
    EXPECT_EQ(test("Aura.AttachedTo Permanent.YouCtrl", aura), Match::Yes);
    EXPECT_EQ(test("Aura.AttachedTo Creature.Other", aura), Match::Yes);
    host->isSource = true;
    EXPECT_EQ(test("Aura.AttachedTo Creature.Other", aura), Match::No);
    host->isSource = false;

    host->youControl = false;
    EXPECT_EQ(test("Aura.AttachedTo Creature.YouCtrl", aura), Match::No);
    EXPECT_EQ(test("Aura.AttachedTo Creature.OppCtrl", aura), Match::Yes);

    host->attacking = true;
    EXPECT_EQ(test("Aura.AttachedTo Creature.attacking", aura), Match::Yes);

    // `Card.Self` is the host being the selector's source.
    host->isSource = true;
    EXPECT_EQ(test("Aura.AttachedTo Card.Self", aura), Match::Yes);
    host->isSource = false;
    EXPECT_EQ(test("Aura.AttachedTo Card.Self", aura), Match::No);
}

TEST(T5SelAttachmentRefs, AttachedToWithoutHostFacts)
{
    CardFacts loose = cardOf({"Enchantment", "Aura"});
    loose.attachedKnown = true;
    loose.attached = false;
    EXPECT_EQ(test("Aura.AttachedTo Creature.YouCtrl", loose), Match::No);
    // A host the caller did not read leaves the nested question open.
    CardFacts unread = cardOf({"Enchantment", "Aura"});
    unread.attachedKnown = true;
    unread.attached = true;
    EXPECT_EQ(test("Aura.AttachedTo Creature.YouCtrl", unread), Match::Unknown);
    EXPECT_EQ(test("Aura.AttachedTo Permanent", cardOf({"Enchantment", "Aura"})), Match::Unknown);
}

TEST(T5SelAttachmentRefs, AttachedToPlayerHosts)
{
    CardFacts curse = cardOf({"Enchantment", "Aura"});
    curse.attachedKnown = true;
    curse.attached = false; // attached to a player, not a permanent
    curse.attachedToPlayerKnown = true;
    curse.mutableCold().attachedToPlayerId = 7;
    curse.attachedToPlayerIsYou = true;
    EXPECT_EQ(test("Aura.AttachedTo You", curse), Match::Yes);
    EXPECT_EQ(test("Aura.AttachedTo Player", curse), Match::Yes);
    curse.attachedToPlayerIsYou = false;
    EXPECT_EQ(test("Aura.AttachedTo You", curse), Match::No);
    curse.attachedToPlayerEnchantedBySource = true;
    EXPECT_EQ(test("Aura.AttachedTo Player.EnchantedBy", curse), Match::Yes);
    // A player host is not a permanent host.
    EXPECT_EQ(test("Aura.AttachedTo Creature", curse), Match::No);
}

TEST(T5SelAttachmentRefs, EnchantedByJudgesTheAttachedAuras)
{
    CardFacts creature = cardOf({"Creature"});
    std::shared_ptr<CardFacts> aura = std::make_shared<CardFacts>(cardOf({"Enchantment", "Aura"}));
    aura->youControl = true;
    creature.mutableCold().attachedCardFacts = {aura};
    creature.attachedCardsKnown = true;
    EXPECT_EQ(test("Creature.EnchantedBy Aura.YouCtrl", creature), Match::Yes);
    EXPECT_EQ(test("Creature.EnchantedBy Aura.Other", creature), Match::Yes); // the Aura is not the source
    aura->isSource = true;
    EXPECT_EQ(test("Creature.EnchantedBy Aura.Other", creature), Match::No);

    aura->youControl = false;
    EXPECT_EQ(test("Creature.EnchantedBy Aura.YouCtrl", creature), Match::No);
    EXPECT_EQ(test("Creature.EnchantedBy Aura.OppCtrl", creature), Match::Yes);

    // An attachment whose type is unknown might be the Aura: never a firm No.
    std::shared_ptr<CardFacts> unknown = std::make_shared<CardFacts>();
    creature.mutableCold().attachedCardFacts = {unknown};
    EXPECT_EQ(test("Creature.EnchantedBy Aura.YouCtrl", creature), Match::Unknown);

    // No attachments read: only a tracked absence is certain.
    CardFacts bare = cardOf({"Creature"});
    bare.enchantedKnown = true;
    bare.enchanted = false;
    EXPECT_EQ(test("Creature.EnchantedBy Aura.YouCtrl", bare), Match::No);
    EXPECT_EQ(test("Creature.EnchantedBy Aura.YouCtrl", cardOf({"Creature"})), Match::Unknown);
}

TEST(T5SelAttachmentRefs, EquippedAndFortified)
{
    CardFacts creature = cardOf({"Creature"});
    std::shared_ptr<CardFacts> equipment = std::make_shared<CardFacts>(cardOf({"Artifact", "Equipment"}));
    equipment->youControl = true;
    creature.mutableCold().attachedCardFacts = {equipment};
    creature.attachedCardsKnown = true;
    EXPECT_EQ(test("Creature.EquippedByValid Equipment.YouCtrl", creature), Match::Yes);
    EXPECT_EQ(test("Creature.EquippedBy Equipment.Legendary", creature), Match::No);

    equipment->types = {"Artifact", "Equipment", "Legendary"};
    EXPECT_EQ(test("Creature.EquippedBy Equipment.Legendary", creature), Match::Yes);
    EXPECT_EQ(test("Creature.EnchantedBy Aura.YouCtrl", creature), Match::No);

    std::shared_ptr<CardFacts> fortification = std::make_shared<CardFacts>(cardOf({"Artifact", "Fortification"}));
    creature.mutableCold().attachedCardFacts = {fortification};
    EXPECT_EQ(test("Creature.FortifiedBy", creature), Match::No); // not the source
    creature.sourceAttachedTo = true;                             // the source Fortification is on this card
    EXPECT_EQ(test("Creature.FortifiedBy", creature), Match::Yes);
    creature.sourceAttachedTo = false;
    creature.mutableCold().attachedCardFacts = {equipment};
    EXPECT_EQ(test("Creature.FortifiedBy", creature), Match::No);
}

TEST(T5SelAttachmentRefs, EquippedByEnchanted)
{
    CardFacts creature = cardOf({"Creature"});
    std::shared_ptr<CardFacts> equipment = std::make_shared<CardFacts>(cardOf({"Artifact", "Equipment"}));
    creature.mutableCold().attachedCardFacts = {equipment};
    creature.attachedCardsKnown = true;
    EXPECT_EQ(test("Creature.EquippedByEnchanted", creature), Match::No);
    equipment->sourceAttachedTo = true; // the Aura enchants this Equipment
    EXPECT_EQ(test("Creature.EquippedByEnchanted", creature), Match::Yes);
}

TEST(T5SelAttachmentRefs, CanEnchantSourceAndKin)
{
    CardFacts aura = cardOf({"Enchantment", "Aura"});
    aura.keywordsKnown = true;
    aura.keywords = {"Enchant:Creature"};
    CardFacts host = cardOf({"Creature"});
    host.youControl = true;
    aura.mutableCold().sourceFacts = shared(host);
    EXPECT_EQ(test("Aura.CanEnchantSource", aura), Match::Yes);
    host.types = {"Land"};
    aura.mutableCold().sourceFacts = shared(host);
    EXPECT_EQ(test("Aura.CanEnchantSource", aura), Match::No);

    // CanBeEnchantedBy reads the source Aura's restriction against this card.
    CardFacts creature = cardOf({"Creature"});
    creature.mutableCold().sourceFacts = shared(aura);
    EXPECT_EQ(test("Creature.CanBeEnchantedBy", creature), Match::Yes);
    creature.types = {"Land"};
    EXPECT_EQ(test("Creature.CanBeEnchantedBy", creature), Match::No);

    // CanEnchantEquippedBy reads the restriction against the source's host.
    std::shared_ptr<CardFacts> sourceHost = std::make_shared<CardFacts>(cardOf({"Creature"}));
    std::shared_ptr<CardFacts> source = std::make_shared<CardFacts>(cardOf({"Artifact", "Equipment"}));
    source->mutableCold().attachedToFacts = sourceHost;
    aura.mutableCold().sourceFacts = source;
    EXPECT_EQ(test("Aura.CanEnchantEquippedBy", aura), Match::Yes);
    sourceHost->types = {"Land"};
    EXPECT_EQ(test("Aura.CanEnchantEquippedBy", aura), Match::No);
    // Without the source facts the question stays open.
    EXPECT_EQ(test("Aura.CanEnchantSource", cardOf({"Enchantment", "Aura"})), Match::Unknown);
}

TEST(T5SelAttachmentRefs, UnsupportedEnchantRestrictionStaysUnknown)
{
    // A restriction that parses but cannot be read (a counter check) is never a firm No: the host may still be
    // one this Aura can legally enchant, so the source-relative selectors must stay open.
    CardFacts aura = cardOf({"Enchantment", "Aura"});
    aura.keywordsKnown = true;
    aura.keywords = {"Enchant:Creature.withCounterP1P1"};
    CardFacts host = cardOf({"Creature"});
    host.youControl = true;
    aura.mutableCold().sourceFacts = shared(host);
    EXPECT_EQ(test("Aura.CanEnchantSource", aura), Match::Unknown);

    CardFacts creature = cardOf({"Creature"});
    creature.mutableCold().sourceFacts = shared(aura);
    EXPECT_EQ(test("Creature.CanBeEnchantedBy", creature), Match::Unknown);

    std::shared_ptr<CardFacts> sourceHost = std::make_shared<CardFacts>(cardOf({"Creature"}));
    std::shared_ptr<CardFacts> source = std::make_shared<CardFacts>(cardOf({"Artifact", "Equipment"}));
    source->mutableCold().attachedToFacts = sourceHost;
    aura.mutableCold().sourceFacts = source;
    EXPECT_EQ(test("Aura.CanEnchantEquippedBy", aura), Match::Unknown);
}

TEST(T5SelAttachmentRefs, EquipKeywordCountsAsCanEnchant)
{
    CardFacts equipment = cardOf({"Artifact", "Equipment"});
    equipment.keywordsKnown = true;
    equipment.keywords = {"Equip:2"};
    CardFacts host = cardOf({"Creature"});
    host.youControl = true;
    equipment.mutableCold().sourceFacts = shared(host);
    EXPECT_EQ(test("Equipment.CanEnchantSource", equipment), Match::Yes);
    host.youControl = false;
    equipment.mutableCold().sourceFacts = shared(host);
    EXPECT_EQ(test("Equipment.CanEnchantSource", equipment), Match::No);
}

TEST(T5SelAttachmentRefs, NestedYouCtrlUnknownWhenThePlayerIsNotRead)
{
    CardFacts host = cardOf({"Creature"});
    host.youControlKnown = false;
    CardFacts aura = cardOf({"Enchantment", "Aura"});
    aura.attachedKnown = true;
    aura.attached = true;
    aura.mutableCold().attachedToFacts = shared(host);
    EXPECT_EQ(test("Aura.AttachedTo Creature.YouCtrl", aura), Match::Unknown);
    EXPECT_EQ(test("Aura.AttachedTo Creature.OppCtrl", aura), Match::Unknown);
}
