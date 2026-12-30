/** @file restricted_mana_test.cpp
 *  @brief RestrictValid$ mana: parsing, three-valued matching, describe(), and the lot ledger.
 *  @ingroup Tests
 */
#include <gtest/gtest.h>
#include <libcockatrice/rules/restricted_mana.h>
#include <libcockatrice/rules/trigger_spec.h>
#include <libcockatrice/rules/trigger_spellcast.h>

using namespace rules;

namespace
{
SpendPurpose spell(const QStringList &types, int cmc = 0)
{
    SpendPurpose p;
    p.kind = SpendPurpose::Spell;
    p.facts.typesKnown = true;
    p.facts.types = types;
    p.facts.cmcKnown = true;
    p.facts.cmc = cmc;
    return p;
}

SpendPurpose ability(const QStringList &types, bool onBattlefield)
{
    SpendPurpose p = spell(types);
    p.kind = SpendPurpose::Ability;
    p.onBattlefield = onBattlefield;
    return p;
}

Match allows(const QString &text, const SpendPurpose &p)
{
    return ManaRestriction::parse(text).allows(p);
}

ManaLot lot(int type, int count, const QString &text, const QString &source = QStringLiteral("Src"))
{
    ManaLot l;
    l.type = type;
    l.count = count;
    l.restriction = ManaRestriction::parse(text);
    l.sourceName = source;
    return l;
}
} // namespace

TEST(RestrictedMana, SpellTypeTermMatchesOnlyThatSpell)
{
    EXPECT_EQ(allows("Spell.Creature", spell({"Creature"})), Match::Yes);
    EXPECT_EQ(allows("Spell.Creature", spell({"Instant"})), Match::No);
    EXPECT_EQ(allows("Spell.nonCreature", spell({"Instant"})), Match::Yes);
    EXPECT_EQ(allows("Spell.nonCreature", spell({"Creature"})), Match::No);
    EXPECT_EQ(allows("Spell.cmcGE4", spell({"Creature"}, 4)), Match::Yes);
    EXPECT_EQ(allows("Spell.cmcGE4", spell({"Creature"}, 3)), Match::No);
    EXPECT_EQ(allows("Spell.Ninja", spell({"Creature", "Ninja"})), Match::Yes);
    EXPECT_EQ(allows("Spell.Ninja", spell({"Creature", "Elf"})), Match::No);
    EXPECT_EQ(allows("Spell", spell({"Land"})), Match::Yes);
}

TEST(RestrictedMana, ActivatedTermNeedsAnAbility)
{
    EXPECT_EQ(allows("Activated", ability({"Artifact"}, true)), Match::Yes);
    EXPECT_EQ(allows("Activated", spell({"Creature"})), Match::No);
    EXPECT_EQ(allows("Spell.Creature", ability({"Creature"}, true)), Match::No);
    SpendPurpose none;
    EXPECT_EQ(allows("Spell.Creature", none), Match::Unknown) << "no stated purpose";
}

TEST(RestrictedMana, BattlefieldTermRejectsHandAbility)
{
    EXPECT_EQ(allows("Activated.Creature+inZoneBattlefield", ability({"Creature"}, true)), Match::Yes);
    EXPECT_EQ(allows("Activated.Creature+inZoneBattlefield", ability({"Creature"}, false)), Match::No);
    EXPECT_FALSE(ManaRestriction::parse("Spell.inZoneBattlefield").isReadable());
}

TEST(RestrictedMana, CommaMeansAnyTerm)
{
    const QString text = QStringLiteral("Spell.Instant,Spell.Sorcery");
    EXPECT_EQ(allows(text, spell({"Instant"})), Match::Yes);
    EXPECT_EQ(allows(text, spell({"Sorcery"})), Match::Yes);
    EXPECT_EQ(allows(text, spell({"Creature"})), Match::No);
}

TEST(RestrictedMana, UnreadableTermIsUnknownNotNo)
{
    for (const char *text : {"Static.Equip", "Spell.YouDontOwn", "", "Spell.Equip", "Spell.YouCtrl", "Spell.Other",
                             "Spell.Creature+powerGE4X", "Activated.Creature+Foo bar"}) {
        EXPECT_FALSE(ManaRestriction::parse(text).isReadable()) << text;
        EXPECT_EQ(allows(text, spell({"Creature"})), Match::Unknown) << text;
        EXPECT_EQ(allows(text, spell({"Instant"})), Match::Unknown) << text;
    }
}

TEST(RestrictedMana, ReadableTermStillWinsBesideUnreadable)
{
    const QString text = QStringLiteral("Spell.Disturb+Foo bar,Spell.Instant");
    EXPECT_FALSE(ManaRestriction::parse(text).isReadable());
    EXPECT_EQ(allows(text, spell({"Instant"})), Match::Yes);
    EXPECT_EQ(allows(text, spell({"Creature"})), Match::Unknown) << "the unreadable term may allow it";
}

TEST(RestrictedMana, UnknownTypeWordIsUnreadable)
{
    EXPECT_FALSE(ManaRestriction::parse("Spell.PowerUp").isReadable());
    EXPECT_EQ(allows("Spell.PowerUp", spell({"Creature"})), Match::Unknown);
    EXPECT_EQ(allows("Spell.nonPowerUp", spell({"Creature"})), Match::Unknown);
}

TEST(RestrictedMana, TypesNotKnownIsUnknown)
{
    SpendPurpose p = spell({});
    p.facts.typesKnown = false;
    EXPECT_EQ(allows("Spell.Creature", p), Match::Unknown);
    EXPECT_EQ(allows("Spell.Ninja", p), Match::Unknown);
    EXPECT_EQ(allows("Spell.nonCreature", p), Match::Unknown);
    p.facts.cmcKnown = false;
    EXPECT_EQ(allows("Spell.cmcGE4", p), Match::Unknown);
    SpendPurpose mutableTypes = spell({"Instant"});
    mutableTypes.facts.typesMutable = true;
    EXPECT_EQ(allows("Spell.Creature", mutableTypes), Match::Unknown);
    EXPECT_EQ(allows("Spell.Ninja", mutableTypes), Match::Unknown);
}

TEST(RestrictedMana, ChosenTypeUsesTheLotsCopy)
{
    ManaLot l = lot(0, 1, "Spell.Creature+ChosenType");
    l.chosenType = QStringLiteral("Elf");
    EXPECT_EQ(RestrictedMana::lotAllows(l, spell({"Creature", "Elf"})), Match::Yes);
    EXPECT_EQ(RestrictedMana::lotAllows(l, spell({"Creature", "Goblin"})), Match::No);
    l.chosenType.clear();
    EXPECT_EQ(RestrictedMana::lotAllows(l, spell({"Creature", "Elf"})), Match::Unknown) << "no recorded choice";
    EXPECT_EQ(allows("Spell.Creature+ChosenType", spell({"Creature", "Elf"})), Match::Unknown);
}

TEST(RestrictedMana, DescribeUsesWordsOrTheRawText)
{
    EXPECT_EQ(ManaRestriction::parse("Spell.Creature").describe(), "creature spells");
    EXPECT_EQ(ManaRestriction::parse("Spell.Instant,Spell.Sorcery").describe(), "instant spells or sorcery spells");
    EXPECT_EQ(ManaRestriction::parse("Spell.nonCreature").describe(), "noncreature spells");
    EXPECT_EQ(ManaRestriction::parse("Spell.cmcGE4").describe(), "spells with mana value 4 or more");
    EXPECT_EQ(ManaRestriction::parse("Spell.Creature+cmcGE4").describe(), "creature spells with mana value 4 or more");
    EXPECT_EQ(ManaRestriction::parse("Static.Equip").describe(), "\"Static.Equip\"");
    EXPECT_EQ(ManaRestriction::parse("Activated.Creature").describe(), "\"Activated.Creature\"");
}

TEST(RestrictedMana, ClampTakesFreeManaFirst)
{
    RestrictedMana r;
    r.add(lot(4, 2, "Spell.Creature", "A"));
    r.add(lot(4, 1, "Spell.Instant", "B"));
    r.clamp(4, 3); // counter 3: nothing to drop
    EXPECT_EQ(r.total(4), 3);
    r.clamp(4, 2); // the newest lot goes
    EXPECT_EQ(r.total(4), 2);
    ASSERT_EQ(r.lots().size(), 1);
    EXPECT_EQ(r.lots()[0].sourceName, "A");
    r.clamp(4, 0);
    EXPECT_TRUE(r.lots().isEmpty());
}

TEST(RestrictedMana, AddMergesIdenticalLots)
{
    RestrictedMana r;
    r.add(lot(4, 1, "Spell.Creature"));
    r.add(lot(4, 2, "Spell.Creature"));
    ASSERT_EQ(r.lots().size(), 1);
    EXPECT_EQ(r.lots()[0].count, 3);
}

TEST(RestrictedMana, UsableCountsFreeAndMatchingAndUnknown)
{
    RestrictedMana r;
    r.add(lot(4, 2, "Spell.Creature"));
    r.add(lot(4, 1, "Static.Equip")); // unreadable: Unknown
    ManaPool counters;
    counters.g = 4; // one free
    EXPECT_EQ(r.usable(counters, spell({"Instant"}), false).g, 1);
    EXPECT_EQ(r.usable(counters, spell({"Instant"}), true).g, 2);
    EXPECT_EQ(r.usable(counters, spell({"Creature"}), false).g, 3);
    EXPECT_EQ(r.usable(counters, spell({"Creature"}), true).g, 4);
}

TEST(RestrictedMana, TakeSpendsMatchingBeforeFree)
{
    RestrictedMana r;
    r.add(lot(4, 2, "Spell.Creature"));
    ManaPool counters;
    counters.g = 3; // one free
    ManaPool spend;
    spend.g = 2;
    const QList<ManaLot> taken = r.take(spend, counters, spell({"Creature"}));
    ASSERT_EQ(taken.size(), 1);
    EXPECT_EQ(taken[0].count, 2);
    EXPECT_TRUE(r.lots().isEmpty()) << "both matching mana went first, the free one is left";
}

TEST(RestrictedMana, TakeSpendsNonMatchingLast)
{
    RestrictedMana r;
    r.add(lot(4, 1, "Spell.Instant", "No"));
    r.add(lot(4, 1, "Static.Equip", "Unknown"));
    r.add(lot(4, 1, "Spell.Creature", "Yes"));
    ManaPool counters;
    counters.g = 4; // one free
    ManaPool spend;
    spend.g = 3; // yes, free, unknown
    QList<ManaLot> taken = r.take(spend, counters, spell({"Creature"}));
    ASSERT_EQ(taken.size(), 2);
    EXPECT_EQ(taken[0].sourceName, "Yes");
    EXPECT_EQ(taken[1].sourceName, "Unknown");
    ASSERT_EQ(r.lots().size(), 1);
    EXPECT_EQ(r.lots()[0].sourceName, "No");
    counters.g = 1;
    spend.g = 1;
    taken = r.take(spend, counters, spell({"Creature"}));
    ASSERT_EQ(taken.size(), 1) << "no free mana left: the non-matching lot is reached";
    EXPECT_EQ(taken[0].sourceName, "No");
}

TEST(RestrictedMana, RemoveUndoesATapAndRefusesWhenGone)
{
    RestrictedMana r;
    r.add(lot(4, 2, "Spell.Creature"));
    QList<ManaLot> mine = {lot(4, 1, "Spell.Creature")};
    EXPECT_TRUE(r.remove(mine));
    EXPECT_EQ(r.total(4), 1);
    mine = {lot(4, 2, "Spell.Creature")};
    EXPECT_FALSE(r.remove(mine));
    EXPECT_EQ(r.total(4), 1) << "a refused remove changes nothing";
    r.clear();
    EXPECT_EQ(r.total(4), 0);
}

// ---- MANA-FACTS: the kick, X, the zone a spell came from, and a few cost words ----

namespace
{
SpendPurpose cast(const QStringList &types, const char *from)
{
    SpendPurpose p = spell(types);
    p.facts.castFromKnown = from != nullptr;
    if (from) {
        p.facts.castFromZone = QString::fromLatin1(from);
    }
    p.facts.youControl = true;
    return p;
}
} // namespace

TEST(RestrictedManaFacts, KickedIsYesNoOrUnknown)
{
    SpendPurpose p = spell({"Instant"});
    EXPECT_EQ(allows("Spell.Kicked", p), Match::Unknown) << "the kick was not said";
    p.facts.kickedKnown = true;
    p.facts.kicked = true;
    EXPECT_EQ(allows("Spell.Kicked", p), Match::Yes);
    p.facts.kicked = false;
    EXPECT_EQ(allows("Spell.Kicked", p), Match::No);
    EXPECT_TRUE(ManaRestriction::parse("Spell.Kicked").isReadable());
    EXPECT_EQ(allows("Spell.Kicked", ability({"Artifact"}, true)), Match::No) << "an ability is not a kicked spell";
}

TEST(RestrictedManaFacts, XCostOfASpellReadsThePrintedCost)
{
    SpendPurpose p = spell({"Creature"});
    EXPECT_EQ(allows("Spell.hasXCost", p), Match::Unknown);
    p.facts.manaCostKnown = true;
    p.facts.manaCost = QStringLiteral("X G");
    EXPECT_EQ(allows("Spell.hasXCost", p), Match::Yes);
    EXPECT_EQ(allows("Spell.Creature+hasXCost", p), Match::Yes);
    EXPECT_EQ(allows("Spell.!hasXCost", p), Match::No);
    p.facts.manaCost = QStringLiteral("2 G");
    EXPECT_EQ(allows("Spell.hasXCost", p), Match::No);
    EXPECT_EQ(allows("Spell.Creature+hasXCost", p), Match::No);
    EXPECT_EQ(allows("Spell.!hasXCost", p), Match::Yes);
}

TEST(RestrictedManaFacts, NonColorlessWithoutXCost)
{
    SpendPurpose p = spell({"Sorcery"});
    p.facts.manaCostKnown = true;
    p.facts.manaCost = QStringLiteral("2 G");
    EXPECT_EQ(allows("Spell.nonColorless+!hasXCost", p), Match::Unknown) << "colours not known";
    p.facts.colorsKnown = true;
    p.facts.colors = {QStringLiteral("Green")};
    EXPECT_EQ(allows("Spell.nonColorless+!hasXCost", p), Match::Yes);
    p.facts.manaCost = QStringLiteral("X G");
    EXPECT_EQ(allows("Spell.nonColorless+!hasXCost", p), Match::No);
    p.facts.manaCost = QStringLiteral("3");
    p.facts.colors.clear();
    EXPECT_EQ(allows("Spell.nonColorless+!hasXCost", p), Match::No);
}

TEST(RestrictedManaFacts, CostContainsXAndC)
{
    SpendPurpose p = spell({"Instant"});
    EXPECT_EQ(allows("CostContainsX", p), Match::Unknown);
    p.costKnown = true;
    p.costHasX = true;
    EXPECT_EQ(allows("CostContainsX", p), Match::Yes);
    p.costHasX = false;
    EXPECT_EQ(allows("CostContainsX", p), Match::No);
    SpendPurpose a = ability({"Artifact"}, true);
    a.costKnown = true;
    a.costHasX = true;
    EXPECT_EQ(allows("CostContainsX", a), Match::Yes) << "abilities count too";
    EXPECT_EQ(allows("CostContainsC", p), Match::Unknown);
    p.costColorlessKnown = true;
    EXPECT_EQ(allows("CostContainsC", p), Match::No);
    p.costHasColorless = true;
    EXPECT_EQ(allows("CostContainsC", p), Match::Yes);
    SpendPurpose other = p;
    other.kind = SpendPurpose::Other;
    EXPECT_EQ(allows("CostContainsX", other), Match::Unknown);
    EXPECT_EQ(allows("CostContainsC", other), Match::Unknown);
}

TEST(RestrictedManaFacts, CastFromZoneTerms)
{
    EXPECT_EQ(allows("Spell.wasCastFromYourGraveyard", cast({"Creature"}, "grave")), Match::Yes);
    EXPECT_EQ(allows("Spell.wasCastFromYourGraveyard", cast({"Creature"}, "hand")), Match::No);
    EXPECT_EQ(allows("Spell.wasCastFromYourGraveyard", cast({"Creature"}, nullptr)), Match::Unknown);
    EXPECT_EQ(allows("Spell.wasCastFromGraveyard", cast({"Creature"}, "grave")), Match::Yes);
    EXPECT_EQ(allows("Spell.wasCastFromExile", cast({"Creature"}, "rfg")), Match::Yes);
    EXPECT_EQ(allows("Spell.wasCastFromExile", cast({"Creature"}, "hand")), Match::No);
    EXPECT_EQ(allows("Spell.!wasCastFromYourHand", cast({"Creature"}, "hand")), Match::No);
    EXPECT_EQ(allows("Spell.!wasCastFromYourHand", cast({"Creature"}, "command")), Match::Yes);
    EXPECT_EQ(allows("Spell.!wasCastFromYourHand", cast({"Creature"}, nullptr)), Match::Unknown);
    EXPECT_EQ(allows("CantCastSpellFromHand", cast({"Creature"}, "hand")), Match::No);
    EXPECT_EQ(allows("CantCastSpellFromHand", cast({"Creature"}, "grave")), Match::Yes);
    EXPECT_EQ(allows("CantCastSpellFromHand", cast({"Creature"}, nullptr)), Match::Unknown);
    EXPECT_EQ(allows("CantCastSpellFromHand", ability({"Artifact"}, true)), Match::Yes);
}

TEST(RestrictedManaFacts, FlashbackNeedsTheGraveyardAndTheKeyword)
{
    SpendPurpose p = cast({"Instant"}, "grave");
    p.facts.keywordsKnown = true;
    p.facts.keywords = {QStringLiteral("Flashback:2 R")};
    EXPECT_EQ(allows("Spell.wasCastFromGraveyard+withFlashback", p), Match::Yes);
    p.facts.keywords.clear();
    EXPECT_EQ(allows("Spell.wasCastFromGraveyard+withFlashback", p), Match::Unknown) << "flashback may be granted";
    EXPECT_EQ(allows("Spell.wasCastFromGraveyard+withFlashback", cast({"Instant"}, "hand")), Match::No);
}

TEST(RestrictedManaFacts, BareWordsAboutSpellsAndAbilities)
{
    EXPECT_EQ(allows("CantCastNonArtifactSpells", spell({"Artifact", "Creature"})), Match::Yes);
    EXPECT_EQ(allows("CantCastNonArtifactSpells", spell({"Creature"})), Match::No);
    EXPECT_EQ(allows("CantCastNonArtifactSpells", ability({"Creature"}, true)), Match::Yes);
    SpendPurpose unknownTypes = spell({});
    unknownTypes.facts.typesKnown = false;
    EXPECT_EQ(allows("CantCastNonArtifactSpells", unknownTypes), Match::Unknown);
    EXPECT_EQ(allows("nonSpell", ability({"Creature"}, true)), Match::Yes);
    EXPECT_EQ(allows("nonSpell", spell({"Creature"})), Match::No);
    SpendPurpose other = spell({"Creature"});
    other.kind = SpendPurpose::Other;
    for (const char *word : {"nonSpell", "CantCastNonArtifactSpells", "CantCastSpellFromHand", "Spell.Kicked"}) {
        EXPECT_EQ(allows(word, other), Match::Unknown) << word;
    }
}

TEST(RestrictedManaFacts, ColoursDevoidAndOutlaws)
{
    SpendPurpose p = spell({"Creature", "Pirate"});
    EXPECT_EQ(allows("Spell.numColorsEQ3", p), Match::Unknown);
    p.facts.colorsKnown = true;
    p.facts.colors = {QStringLiteral("White"), QStringLiteral("Blue"), QStringLiteral("Black")};
    EXPECT_EQ(allows("Spell.numColorsEQ3", p), Match::Yes);
    p.facts.colors.removeLast();
    EXPECT_EQ(allows("Spell.numColorsEQ3", p), Match::No);
    EXPECT_EQ(allows("Spell.withDevoid", p), Match::Unknown);
    p.facts.keywordsKnown = true;
    EXPECT_EQ(allows("Spell.withDevoid", p), Match::No);
    p.facts.keywords = {QStringLiteral("Devoid")};
    EXPECT_EQ(allows("Spell.withDevoid", p), Match::Yes);
    EXPECT_EQ(allows("Spell.Outlaw", p), Match::Yes);
    EXPECT_EQ(allows("Spell.Outlaw", spell({"Creature", "Elf"})), Match::No);
    EXPECT_EQ(allows("Spell.nonOutlaw", spell({"Creature", "Elf"})), Match::Yes);
}

TEST(RestrictedManaFacts, DescribeSaysTheNewTermsInWords)
{
    EXPECT_EQ(ManaRestriction::parse("Spell.Kicked").describe(), "kicked spells");
    EXPECT_EQ(ManaRestriction::parse("Spell.hasXCost").describe(), "spells with X in their cost");
    EXPECT_EQ(ManaRestriction::parse("Spell.wasCastFromYourGraveyard").describe(), "spells cast from your graveyard");
    EXPECT_EQ(ManaRestriction::parse("CantCastSpellFromHand").describe(), "anything except a spell cast from hand");
    EXPECT_EQ(ManaRestriction::parse("CantCastNonArtifactSpells").describe(), "anything except a nonartifact spell");
    EXPECT_EQ(ManaRestriction::parse("nonSpell").describe(), "anything but a spell");
    EXPECT_EQ(ManaRestriction::parse("CostContainsX").describe(), "a cost that contains {X}");
    EXPECT_EQ(ManaRestriction::parse("Spell.Creature+hasXCost").describe(), "creature spells with X in their cost");
}

TEST(RestrictedManaFacts, LeftUnreadable)
{
    for (const char *text : {"Static.Creature", "Spell.Equip", "Spell.ClassLevelUp", "Spell.PowerUp",
                             "Spell.CumulativeUpkeep", "CantPayGenericCosts", "Spell.IsRemembered",
                             "Spell.withFreerunning", "Spell.Disturb", "Spell.NoAbilities", "Spell.YouDontOwn"}) {
        EXPECT_FALSE(ManaRestriction::parse(text).isReadable()) << text;
        EXPECT_EQ(allows(text, spell({"Creature"})), Match::Unknown) << text;
    }
}

// CS8: mana provenance.
namespace
{
ProvenanceLot lotOf(int type, int count, int facts, int id)
{
    ProvenanceLot lot;
    lot.type = type;
    lot.count = count;
    lot.facts = facts;
    lot.sourceId = id;
    return lot;
}
ManaPool poolOf(int index, int n)
{
    ManaPool p;
    p.at(index) = n;
    return p;
}
} // namespace

TEST(ManaProvenance, MixedFloatingManaIsARange)
{
    RestrictedMana ledger;
    ledger.addProvenance(lotOf(2, 1, ManaOrigin::Treasure | ManaOrigin::Artifact, 7));
    ledger.addProvenance(lotOf(2, 1, 0, 8));
    SpentProvenance out;
    const QList<ProvenanceLot> taken = ledger.takeProvenance(poolOf(2, 1), poolOf(2, 2), {}, out);
    EXPECT_EQ(out.low[0], 0);
    EXPECT_EQ(out.high[0], 1);
    EXPECT_EQ(out.atLeastFrom(0, 1), Match::Unknown);
    EXPECT_EQ(out.atLeastFrom(2, 1), Match::No); // no creature mana in the pool
    EXPECT_EQ(taken.size(), 1);
    EXPECT_EQ(ledger.provenance().size(), 1);
}

TEST(ManaProvenance, SpendingEveryTreasureManaIsExact)
{
    RestrictedMana ledger;
    ledger.addProvenance(lotOf(2, 2, ManaOrigin::Treasure, 7));
    ledger.addProvenance(lotOf(2, 1, 0, 8));
    SpentProvenance out;
    ledger.takeProvenance(poolOf(2, 3), poolOf(2, 3), {}, out);
    EXPECT_EQ(out.atLeastFrom(0, 2), Match::Yes);
    EXPECT_EQ(out.atLeastFrom(0, 3), Match::No);
    EXPECT_TRUE(ledger.provenance().isEmpty());
}

TEST(ManaProvenance, FloatingManaKeepsItsSpentTriggerSvar)
{
    RestrictedMana ledger;
    ProvenanceLot lot = lotOf(2, 1, 0, 7);
    lot.spentSvar = QStringLiteral("TrigSpent");
    ledger.addProvenance(lot); // tapped before the payment, so it floats
    SpentProvenance out;
    ledger.takeProvenance(poolOf(2, 1), poolOf(2, 1), {}, out);
    ASSERT_EQ(out.sources.size(), 1);
    EXPECT_EQ(out.sources.first().spentSvar, QStringLiteral("TrigSpent"));
    EXPECT_EQ(out.sources.first().low, 1);
}

TEST(ManaProvenance, MixedFloatingPoolLeavesTheTriggerUncertain)
{
    RestrictedMana ledger;
    ProvenanceLot trig = lotOf(2, 1, 0, 7);
    trig.spentSvar = QStringLiteral("TrigSpent");
    ledger.addProvenance(trig);
    ledger.addProvenance(lotOf(2, 1, 0, 8)); // same type, but without the spent trigger svar

    SpentProvenance out;
    // Spend only 1 of the 2 floating mana: we cannot know whether it came from id 7.
    ledger.takeProvenance(poolOf(2, 1), poolOf(2, 2), {}, out);

    ASSERT_EQ(out.sources.size(), 2); // both lots are kept as candidates, even though only one is spent
    bool foundTrig = false;
    bool foundPlain = false;
    for (const auto &src : out.sources) {
        if (src.id == 7 && src.spentSvar == QStringLiteral("TrigSpent")) {
            foundTrig = true;
            EXPECT_EQ(src.low, 0) << "the spent trigger might not have been used";
            EXPECT_EQ(src.high, 1) << "or it might have been";
        } else if (src.id == 8 && src.spentSvar.isEmpty()) {
            foundPlain = true;
            EXPECT_EQ(src.low, 0);
            EXPECT_EQ(src.high, 1);
        }
    }
    EXPECT_TRUE(foundTrig) << "missing the TrigSpent candidate";
    EXPECT_TRUE(foundPlain) << "missing the plain candidate";
}

TEST(ManaProvenance, TwoSvarsFromOneSourceStaySeparateAndAddUpForSourceChecks)
{
    RestrictedMana ledger;
    ProvenanceLot lotA = lotOf(2, 1, 0, 7);
    lotA.spentSvar = QStringLiteral("A");
    ProvenanceLot lotB = lotOf(2, 1, 0, 7);
    lotB.spentSvar = QStringLiteral("B");
    ledger.addProvenance(lotA);
    ledger.addProvenance(lotB);

    SpentProvenance out;
    ledger.takeProvenance(poolOf(2, 2), poolOf(2, 2), {}, out);

    ASSERT_EQ(out.sources.size(), 2) << "the two svars must remain separate entries";
    bool foundA = false;
    bool foundB = false;
    for (const auto &src : out.sources) {
        EXPECT_EQ(src.id, 7);
        if (src.spentSvar == QStringLiteral("A")) {
            foundA = true;
            EXPECT_EQ(src.low, 1);
            EXPECT_EQ(src.high, 1);
        } else if (src.spentSvar == QStringLiteral("B")) {
            foundB = true;
            EXPECT_EQ(src.low, 1);
            EXPECT_EQ(src.high, 1);
        }
    }
    EXPECT_TRUE(foundA) << "missing spentSvar A";
    EXPECT_TRUE(foundB) << "missing spentSvar B";
    EXPECT_EQ(out.atLeastFromSource(7, 0, 2), Match::Yes) << "both entries count towards their source";
    EXPECT_EQ(out.atLeastFromSource(7, 0, 3), Match::No);
}

TEST(ManaProvenance, TwoTaggedManaTappedForOnePaymentKeepBothSvars)
{
    RestrictedMana ledger;
    ProvenanceLot lotA = lotOf(2, 1, 0, 7);
    lotA.spentSvar = QStringLiteral("A");
    ProvenanceLot lotB = lotOf(2, 1, 0, 7);
    lotB.spentSvar = QStringLiteral("B");
    ledger.addProvenance(lotA);
    ledger.addProvenance(lotB);

    SpentProvenance out;
    ledger.takeProvenance(poolOf(2, 2), poolOf(2, 2), {lotA, lotB}, out);

    ASSERT_EQ(out.sources.size(), 2);
    EXPECT_EQ(out.atLeastFromSource(7, 0, 2), Match::Yes);
    for (const auto &src : out.sources) {
        EXPECT_EQ(src.id, 7);
        EXPECT_EQ(src.low, 1);
        EXPECT_EQ(src.high, 1);
        EXPECT_TRUE(src.spentSvar == QStringLiteral("A") || src.spentSvar == QStringLiteral("B"));
    }
}

TEST(ManaProvenance, ManaTappedForThePaymentIsCountedFirst)
{
    RestrictedMana ledger;
    ledger.addProvenance(lotOf(2, 1, 0, 8)); // floating before
    const ProvenanceLot tapped = lotOf(2, 1, ManaOrigin::Treasure, 7);
    ledger.addProvenance(tapped);
    SpentProvenance out;
    ledger.takeProvenance(poolOf(2, 1), poolOf(2, 2), {tapped}, out);
    EXPECT_EQ(out.low[0], 1);
    EXPECT_EQ(out.high[0], 1);
    ASSERT_EQ(ledger.provenance().size(), 1);
    EXPECT_EQ(ledger.provenance().first().sourceId, 8);
}

TEST(ManaProvenance, ManaOfUnknownOriginWidensTheRange)
{
    RestrictedMana ledger; // the counter holds 1 but nothing was tapped for it
    SpentProvenance out;
    ledger.takeProvenance(poolOf(0, 1), poolOf(0, 1), {}, out);
    EXPECT_EQ(out.low[0], 0);
    EXPECT_EQ(out.high[0], 1);
    EXPECT_EQ(out.atLeastFrom(0, 1), Match::Unknown);
}

TEST(ManaProvenance, RemoveAndClampKeepTheLedgerInStep)
{
    RestrictedMana ledger;
    const ProvenanceLot lot = lotOf(1, 2, ManaOrigin::Snow, 3);
    ledger.addProvenance(lot);
    ledger.addProvenance(lot);
    ASSERT_EQ(ledger.provenance().size(), 1);
    EXPECT_EQ(ledger.provenance().first().count, 4);
    ledger.clamp(1, 3);
    EXPECT_EQ(ledger.provenance().first().count, 3);
    ledger.removeProvenance({lotOf(1, 3, ManaOrigin::Snow, 3)});
    EXPECT_TRUE(ledger.provenance().isEmpty());
}

namespace
{
SpellFacts paidSpell(int treasure, int creature)
{
    SpellFacts spell;
    spell.card.typesKnown = true;
    spell.card.types = {"Creature"};
    spell.paidKnown = true;
    spell.spentFrom.known = true;
    spell.spentFrom.low[0] = spell.spentFrom.high[0] = treasure;
    spell.spentFrom.low[2] = spell.spentFrom.high[2] = creature;
    spell.spentFrom.sources.append({5, 0, 1, 1});
    return spell;
}
} // namespace

TEST(ManaProvenanceFilter, TreasureAndCreatureCounts)
{
    const SpellFilter treasure = SpellFilter::parse("Card.ManaFromTreasure");
    EXPECT_TRUE(treasure.isSupported());
    EXPECT_EQ(treasure.matches(paidSpell(1, 0)), Match::Yes);
    EXPECT_EQ(treasure.matches(paidSpell(0, 0)), Match::No);
    const SpellFilter three = SpellFilter::parse("Card.ManaFromCreature_3");
    EXPECT_TRUE(three.isSupported());
    EXPECT_EQ(three.matches(paidSpell(0, 3)), Match::Yes);
    EXPECT_EQ(three.matches(paidSpell(0, 2)), Match::No);
    SpellFacts range = paidSpell(0, 0);
    range.spentFrom.high[2] = 3;
    EXPECT_EQ(three.matches(range), Match::Unknown);
    SpellFacts unpaid = paidSpell(1, 0);
    unpaid.spentFrom.known = false;
    EXPECT_EQ(treasure.matches(unpaid), Match::Unknown);
}

TEST(ManaProvenanceFilter, StrictlySelfReadsTheWatchersPermanent)
{
    const SpellFilter self = SpellFilter::parse("Card.ManaFromCard.StrictlySelf");
    EXPECT_TRUE(self.isSupported());
    SpellFacts spell = paidSpell(0, 0);
    EXPECT_EQ(self.matches(spell), Match::Unknown) << "no watcher said";
    spell.hostKnown = true;
    spell.hostId = 5;
    EXPECT_EQ(self.matches(spell), Match::Yes);
    spell.hostId = 6;
    EXPECT_EQ(self.matches(spell), Match::No);
}

TEST(ManaProvenanceFilter, TriggersWaitForThePaidEvent)
{
    const auto spec = [](const QString &params) { return TriggerSpec::parse(ScriptAbility::parse(params)); };
    const TriggerSpec valid = spec("Mode$ SpellCast | ValidCard$ Card | ValidSA$ Spell.ManaFromTreasure | Execute$ X");
    EXPECT_TRUE(valid.needsCostFacts);
    EXPECT_EQ(valid.unsupported, QStringList{});
    const TriggerSpec castSa = spec("Mode$ SpellCast | ValidCard$ Card.CastSa Spell.ManaFromArtifact | Execute$ X");
    EXPECT_TRUE(castSa.needsCostFacts);
    EXPECT_EQ(castSa.unsupported, QStringList{});
    const TriggerSpec creature =
        spec("Mode$ SpellCast | ValidCard$ Card | ValidSA$ Spell.ManaFromCreature_3 | Execute$ X");
    EXPECT_TRUE(creature.needsCostFacts);
    EXPECT_EQ(creature.unsupported, QStringList{});
    const TriggerSpec bad = spec("Mode$ SpellCast | ValidCard$ Card | ValidSA$ Spell.ManaFromGoblin | Execute$ X");
    EXPECT_FALSE(bad.unsupported.isEmpty());
}
