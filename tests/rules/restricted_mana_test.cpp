/** @file restricted_mana_test.cpp
 *  @brief RestrictValid$ mana: parsing, three-valued matching, describe(), and the lot ledger.
 *  @ingroup Tests
 */
#include <gtest/gtest.h>
#include <libcockatrice/rules/restricted_mana.h>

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
    for (const char *text : {"Static.isTurnFaceUp", "CantCastNonArtifactSpells", "", "Spell.Equip", "Spell.YouCtrl",
                             "Spell.Other", "Spell.Creature+powerGE4X", "Activated.Creature+Foo bar"}) {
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
    EXPECT_EQ(ManaRestriction::parse("Static.isTurnFaceUp").describe(), "\"Static.isTurnFaceUp\"");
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
    r.add(lot(4, 1, "Static.isTurnFaceUp"));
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
    r.add(lot(4, 1, "Static.isTurnFaceUp", "Unknown"));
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
