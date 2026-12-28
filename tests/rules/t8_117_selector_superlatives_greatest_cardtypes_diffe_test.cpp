// T8-117 SELECTOR-SUPERLATIVES: the aggregate suffixes inside a Count$ card filter ($Greatest over several
// zones, $CardTypes over exile, $CardTypesPermanent, $DifferentColorPair). One case per example card's exact
// Count$ line; a form that stays manual is asserted as such and carried in the PR's `## Next` / `## Still
// manual` sections. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/count_expr.h>

using rules::BoardView;
using rules::CardFacts;
using rules::CountExpr;

namespace
{

CountExpr parse(const char *text)
{
    return CountExpr::parseAmount(QString::fromLatin1(text), {});
}

void expectSupported(const CountExpr &expr, const char *text)
{
    EXPECT_TRUE(expr.isSupported()) << text << ": " << expr.unsupported.join(';').toStdString();
}

/// A card with a known type line and colour.
CardFacts card(QStringList types, QStringList colors = {})
{
    CardFacts facts;
    facts.typesKnown = true;
    facts.types = types;
    facts.colorsKnown = true;
    facts.colors = colors;
    return facts;
}

/// A card in a zone that belongs to its owner: owned and controlled by the caster, off the battlefield.
CardFacts owned(QStringList types)
{
    CardFacts facts = card(types);
    facts.ownerKnown = true;
    facts.youOwn = true;
    facts.youControl = true;
    facts.offBattlefield = true;
    return facts;
}

/// A permanent you control.
CardFacts permanent(QStringList types, QStringList colors = {})
{
    CardFacts facts = card(types, colors);
    facts.youControl = true;
    return facts;
}

} // namespace

// Dragon Man, Reformed Robot: the greatest mana value among noncreature permanents you control and
// noncreature cards in your graveyard.
TEST(T8SelectorSuperlatives, GreatestSpansBattlefieldAndGraveyard)
{
    const char *text = "Count$ValidBattlefield,Graveyard Card.nonCreature+YouCtrl$GreatestCardManaCost";
    const CountExpr dragonMan = parse(text);
    expectSupported(dragonMan, text);
    BoardView board;
    CardFacts door = permanent({"Artifact"});
    door.cmcKnown = true;
    door.cmc = 4;
    CardFacts spell = owned({"Sorcery"});
    spell.cmcKnown = true;
    spell.cmc = 7;
    board.battlefield = {door};
    board.yourGraveyard = {spell};
    EXPECT_EQ(dragonMan.evaluate(board), 7);
    // Both sides are read: the graveyard card alone is 7, the battlefield card alone is 4.
    board.yourGraveyard.clear();
    EXPECT_EQ(dragonMan.evaluate(board), 4);
    board.yourGraveyard = {spell};
    board.battlefield.clear();
    EXPECT_EQ(dragonMan.evaluate(board), 7);
    // A creature's mana value is not one of them, in either zone.
    board.battlefield = {door};
    board.battlefield.first().types = {"Artifact", "Creature"};
    board.yourGraveyard.first().types = {"Creature", "Sorcery"};
    EXPECT_EQ(dragonMan.evaluate(board), 0);
    // An unreadable mana value could be the greatest, so the count stays manual.
    board.battlefield.first().types = {"Artifact"};
    board.yourGraveyard.first().types = {"Sorcery"};
    board.yourGraveyard.first().cmcKnown = false;
    EXPECT_EQ(dragonMan.evaluate(board), std::nullopt);
}

// Skanos Dragonheart: the greatest power among other Dragons you control and Dragon cards in your
// graveyard; the source itself is not one of them.
TEST(T8SelectorSuperlatives, GreatestPowerSpansZonesAndSkipsTheSource)
{
    const char *text = "Count$ValidGraveyard,Battlefield Dragon.YouCtrl+Other$GreatestCardPower";
    const CountExpr skanos = parse(text);
    expectSupported(skanos, text);
    BoardView board;
    CardFacts dragon = permanent({"Creature", "Dragon"});
    dragon.powerKnown = true;
    dragon.power = 5;
    CardFacts self = dragon;
    self.power = 9;
    self.isSource = true;
    CardFacts graveDragon = owned({"Creature", "Dragon"});
    graveDragon.powerKnown = true;
    graveDragon.power = 3;
    board.battlefield = {dragon, self};
    board.yourGraveyard = {graveDragon};
    EXPECT_EQ(skanos.evaluate(board), 5);
    board.battlefield.removeFirst();
    EXPECT_EQ(skanos.evaluate(board), 3);
}

// Szat's Will: the greatest power among the remembered creature cards in exile.
TEST(T8SelectorSuperlatives, GreatestReadsExile)
{
    const char *text = "Count$ValidExile Creature.IsRemembered$GreatestCardPower";
    const CountExpr szat = parse(text);
    expectSupported(szat, text);
    BoardView board;
    board.exileKnown = true;
    CardFacts remembered = card({"Creature"});
    remembered.rememberedKnown = true;
    remembered.isRemembered = true;
    remembered.powerKnown = true;
    remembered.power = 4;
    CardFacts other = card({"Creature"});
    other.rememberedKnown = true;
    other.powerKnown = true;
    other.power = 9;
    board.yourExile = {remembered, other};
    EXPECT_EQ(szat.evaluate(board), 4);
    board.exileKnown = false; // the server did not list exile: manual, not 0
    EXPECT_EQ(szat.evaluate(board), std::nullopt);
}

// Keen-Eyed Curator: the card types of the cards it exiled with itself.
TEST(T8SelectorSuperlatives, CardTypesReadsExile)
{
    const char *text = "Count$ValidExile Card.ExiledWithSource$CardTypes";
    const CountExpr curator = parse(text);
    expectSupported(curator, text);
    BoardView board;
    board.exileKnown = true;
    CardFacts artifact = card({"Artifact"});
    artifact.exiledWithSourceKnown = true;
    artifact.exiledWithSource = true;
    CardFacts creature = card({"Creature", "Elf"});
    creature.exiledWithSourceKnown = true;
    creature.exiledWithSource = true;
    CardFacts otherCard = card({"Land"});
    otherCard.exiledWithSourceKnown = true;
    board.yourExile = {artifact, creature, otherCard};
    EXPECT_EQ(curator.evaluate(board), 2);                  // Artifact, Creature
    board.yourExile.append(card({"Artifact", "Creature"})); // unknown where it was exiled from: manual
    EXPECT_EQ(curator.evaluate(board), std::nullopt);
}

// Matzalantli, the Great Door / Korvold, Gleeful Glutton: permanent types only (artifact, battle,
// creature, enchantment, land, planeswalker); an instant or sorcery in the graveyard does not count.
TEST(T8SelectorSuperlatives, CardTypesPermanentCountsOnlyPermanentTypes)
{
    const char *text = "Count$ValidGraveyard Card.YouOwn$CardTypesPermanent";
    const CountExpr matzalantli = parse(text);
    expectSupported(matzalantli, text);
    BoardView board;
    board.yourGraveyard = {owned({"Artifact"}), owned({"Creature", "Elf"}),   owned({"Land"}),
                           owned({"Instant"}),  owned({"Kindred", "Dragon"}), owned({"Tribal", "Dragon"})};
    EXPECT_EQ(matzalantli.evaluate(board), 3); // Artifact, Creature, Land
    board.yourGraveyard.append(owned({"Battle"}));
    EXPECT_EQ(matzalantli.evaluate(board), 4);
    board.yourGraveyard.append(owned({"Enchantment", "Planeswalker"}));
    EXPECT_EQ(matzalantli.evaluate(board), 6);
    board.yourGraveyard.last().typesKnown = false;
    EXPECT_EQ(matzalantli.evaluate(board), std::nullopt);
}

// Niv-Mizzet, Guildpact: the number of different color pairs among permanents you control that are
// exactly two colors.
TEST(T8SelectorSuperlatives, DifferentColorPairCountsExactlyTwoColorCards)
{
    const char *text = "Count$Valid Card.YouCtrl$DifferentColorPair";
    const CountExpr nivMizzet = parse(text);
    expectSupported(nivMizzet, text);
    BoardView board;
    board.battlefield = {
        permanent({"Creature"}, {"White", "Blue"}),          permanent({"Creature"}, {"Blue", "White"}),
        permanent({"Creature"}, {"Red", "Green"}),           permanent({"Creature"}, {"White"}),
        permanent({"Creature"}, {"White", "Blue", "Black"}), permanent({"Creature"})};
    EXPECT_EQ(nivMizzet.evaluate(board), 2); // {W,U} and {R,G}; one color or three colors is no pair
    board.battlefield.append(permanent({"Creature"}, {"Green", "Red"}));
    EXPECT_EQ(nivMizzet.evaluate(board), 2); // the same pair in the other order
    board.battlefield.last().colorsKnown = false;
    EXPECT_EQ(nivMizzet.evaluate(board), std::nullopt);
}

// Kianne, Dean of Substance: the different mana values among the exiled nonland cards that have a
// study counter.
TEST(T8SelectorSuperlatives, DifferentManaCostReadsExile)
{
    const char *text = "Count$ValidExile Card.YouOwn+nonLand+counters_GE1_STUDY$DifferentCardManaCost";
    const CountExpr kianne = parse(text);
    expectSupported(kianne, text);
    BoardView board;
    board.exileKnown = true;
    CardFacts one = owned({"Sorcery"});
    one.cmcKnown = true;
    one.cmc = 1;
    one.countersKnown = true;
    one.counters = {{"STUDY", 1}};
    CardFacts anotherOne = one;
    CardFacts three = owned({"Instant"});
    three.cmcKnown = true;
    three.cmc = 3;
    three.countersKnown = true;
    three.counters = {{"STUDY", 2}};
    CardFacts unmarked = owned({"Sorcery"});
    unmarked.cmcKnown = true;
    unmarked.cmc = 5;
    unmarked.countersKnown = true;
    board.yourExile = {one, anotherOne, three, unmarked};
    EXPECT_EQ(kianne.evaluate(board), 2); // mana values 1 and 3; the card without a study counter is out
    board.yourExile.last().counters = {{"STUDY", 1}};
    EXPECT_EQ(kianne.evaluate(board), 3);
    board.yourExile.last().cmcKnown = false;
    EXPECT_EQ(kianne.evaluate(board), std::nullopt);
}

// A zone the board does not carry keeps the whole count manual, whatever the suffix.
TEST(T8SelectorSuperlatives, UnknownZonesStayManual)
{
    // The command zone is carried since t8-004, so the greatest over battlefield and command zone is read.
    const CountExpr command = parse("Count$ValidBattlefield,Command Card.IsCommander+YouOwn$GreatestCardManaCost");
    EXPECT_TRUE(command.isSupported()) << command.unsupported.join(';').toStdString();
    // Another player's sideboard is not carried (t8-748 lists the controller's own).
    const CountExpr sideboard = parse("Count$ValidSideboard Card.OppOwn$GreatestCardManaCost");
    EXPECT_FALSE(sideboard.isSupported());
    EXPECT_TRUE(sideboard.unsupported.contains("count:ValidSideboard"))
        << sideboard.unsupported.join(';').toStdString();
    // The unsupported statistic is still named, now for any zone.
    const CountExpr loyalty = parse("Count$ValidExile Creature$GreatestCardLoyalty");
    EXPECT_FALSE(loyalty.isSupported());
    EXPECT_TRUE(loyalty.unsupported.contains("valid:$GreatestCardLoyalty"))
        << loyalty.unsupported.join(';').toStdString();
}
