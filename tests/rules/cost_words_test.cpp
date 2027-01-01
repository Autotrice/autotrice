// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#include <QFile>
#include <QSet>
#include <gtest/gtest.h>
#include <libcockatrice/rules/cost.h>
#include <libcockatrice/rules/cost_words.h>

using namespace rules;

namespace
{

struct Case
{
    const char *cost;
    const char *words;
};

QString utf(const char *text)
{
    return QString::fromUtf8(text);
}

// The cases below are the web client's (costWords.spec.ts), with the same strings.
const Case COSTS[] = {
    {"", ""},
    {"T", "{T}"},
    {"Q", "{Q}"},
    {"U T", "{U}, {T}"},
    {"2 G T", "{2}{G}, {T}"},
    {"X X S C 0", "{X}{X}{S}{C}{0}"},
    {"WB 2W UP", "{W/B}{2/W}{U/P}"},
    {"{2}{W/U} T", "{2}{W/U}, {T}"},
    {"T Sac<1/CARDNAME>", "{T}, Sacrifice Beacon"},
    {"Sac<1/CARDNAME/this land>", "Sacrifice this land"},
    {"Sac<1/NICKNAME>", "Sacrifice Beacon"},
    {"Sac<1/OriginalHost/Blazing Torch>", "Sacrifice Blazing Torch"},
    {"Sac<1/Creature>", "Sacrifice a creature"},
    {"Sac<1/Artifact>", "Sacrifice an artifact"},
    {"Sac<1/Food>", "Sacrifice a Food"},
    {"Sac<1/Creature.Other/another creature>", "Sacrifice another creature"},
    {"Sac<1/Artifact;Creature/artifact or creature>", "Sacrifice an artifact or creature"},
    {"Sac<1/Creature.Other+Black>", "Sacrifice another black creature"},
    {"Sac<1/Permanent.nonLand>", "Sacrifice a nonland permanent"},
    {"Sac<1/Creature.nonOoze>", "Sacrifice a non-Ooze creature"},
    {"Sac<1/Aura.Attached/Aura attached to CARDNAME>", "Sacrifice an Aura attached to Beacon"},
    {"Sac<1/Card.Eldrazi+Scion>", "Sacrifice an Eldrazi Scion"},
    {"Sac<1/Creature.cmcGT3>", "Sacrifice a creature with mana value 4 or greater"},
    {"Sac<1/Creature.White/White Creature>", "Sacrifice a white creature"},
    {"Sac<2/Land>", "Sacrifice 2 lands"},
    {"Sac<13/Blood.token>", "Sacrifice 13 Blood tokens"},
    {"Sac<3/Creature.Other/other creature>", "Sacrifice 3 other creatures"},
    {"Sac<X/Land/land(s)>", "Sacrifice X lands"},
    {"Sac<X/Creature/any number of creatures>", "Sacrifice any number of creatures"},
    {"Sac<All/Permanent>", "Sacrifice all permanents"},
    {"Discard<1/Card>", "Discard a card"},
    {"Discard<1/CARDNAME>", "Discard Beacon"},
    {"Discard<1/CARDNAME/this card>", "Discard this card"},
    {"Discard<1/Hand>", "Discard your hand"},
    {"Discard<0/Hand>", "Discard your hand"},
    {"Discard<1/Random>", "Discard a card at random"},
    {"Discard<1/Land>", "Discard a land card"},
    {"Discard<1/Card.namedPage, Loose Leaf>", "Discard a card named Page, Loose Leaf"},
    {"Discard<X/Creature/creature(s)>", "Discard X creature cards"},
    {"Discard<3/Card+WithDifferentNames>", "Discard 3 cards with different names"},
    {"PayLife<2>", "Pay 2 life"},
    {"PayLife<X/half your life, rounded up>", "Pay half your life, rounded up"},
    {"PayLife<ConvertedManaCost>", "Pay X life"},
    {"PayEnergy<3>", "Pay 3 energy"},
    {"SubCounter<3/LOYALTY>", "−3"},
    {"AddCounter<1/LOYALTY>", "+1"},
    {"AddCounter<0/LOYALTY>", "0"},
    {"SubCounter<1/CHARGE>", "Remove a charge counter from Beacon"},
    {"SubCounter<1/OIL/NICKNAME>", "Remove an oil counter from Beacon"},
    {"SubCounter<2/P1P1>", "Remove 2 +1/+1 counters from Beacon"},
    {"SubCounter<All/PAIN>", "Remove all pain counters from Beacon"},
    {"SubCounter<X1+/DREAM/NICKNAME>", "Remove one or more dream counters from Beacon"},
    {"SubCounter<1/P1P1/Creature.YouCtrl/a creature you Control>",
     "Remove a +1/+1 counter from a creature you control"},
    {"AddCounter<1/M1M1>", "Put a -1/-1 counter on Beacon"},
    {"AddCounter<1/Stun/Card.targetedBy/stun counter on targeted creature>", "Put a stun counter on targeted creature"},
    {"RemoveAnyCounter<1/Any/CARDNAME/this creature>", "Remove a counter from this creature"},
    {"RemoveAnyCounter<2/P1P1/Creature>", "Remove 2 +1/+1 counters from among creatures you control"},
    {"tapXType<1/Creature>", "Tap an untapped creature you control"},
    {"tapXType<1/Creature.Other>", "Tap another untapped creature you control"},
    {"tapXType<2/Artifact;Creature/artifacts and/or creatures>",
     "Tap 2 untapped artifacts and/or creatures you control"},
    {"tapXType<5/Elf>", "Tap 5 untapped Elves you control"},
    {"tapXType<1/Card.Self/CARDNAME>", "Tap Beacon"},
    {"untapYType<1/Land.OppCtrl/land>", "Untap a tapped land an opponent controls"},
    {"Exile<1/CARDNAME>", "Exile Beacon"},
    {"Exile<1/Creature>", "Exile a creature you control"},
    {"ExileFromGrave<1/CARDNAME>", "Exile Beacon from your graveyard"},
    {"ExileFromGrave<5/Card.Other/other>", "Exile 5 other cards from your graveyard"},
    {"ExileFromGrave<1/Instant;Sorcery>", "Exile an instant or sorcery card from your graveyard"},
    {"ExileFromGrave<1/Card.TopGraveyardCreature>", "Exile the top creature card of your graveyard"},
    {"ExileFromHand<1/Card.Blue+Other>", "Exile another blue card from your hand"},
    {"ExileFromHand<1/All>", "Exile all cards from your hand"},
    {"ExileFromTop<1/Card>", "Exile the top card of your library"},
    {"ExileFromTop<10/Card>", "Exile the top 10 cards of your library"},
    {"ExileAnyGrave<1/Fungus>", "Exile a Fungus card from a graveyard"},
    {"ExileSameGrave<2/Creature>", "Exile 2 creature cards from a single graveyard"},
    {"ExileFromStack<1/Card.YouCtrl/spell you control>", "Exile a spell you control from the stack"},
    {"ExileCtrlOrGrave<1/Artifact.Other>", "Exile another artifact from the battlefield or your graveyard"},
    {"ExiledMoveToGrave<1/Card.OppOwn/card an opponent owns>",
     "Put a card an opponent owns from exile into its owner's graveyard"},
    {"Return<1/CARDNAME>", "Return Beacon to its owner's hand"},
    {"Return<1/Land>", "Return a land you control to its owner's hand"},
    {"Return<2/Forest>", "Return 2 Forests you control to their owners' hands"},
    {"PutCardToLibFromHand<1/0/Card>", "Put a card from your hand on the top of its owner's library"},
    {"PutCardToLibFromGrave<1/-1/CARDNAME/this card>",
     "Put this card from your graveyard on the bottom of its owner's library"},
    {"Reveal<1/Dragon>", "Reveal a Dragon card from your hand"},
    {"Reveal<1/Hand>", "Reveal your hand"},
    {"RevealChosen<Type/creature type>", "Reveal the chosen creature type"},
    {"Behold<1/Elemental>", "Behold an Elemental"},
    {"Draw<1/You>", "Draw a card"},
    {"Draw<3/Player.targetedBy>", "That player draws 3 cards"},
    {"Mill<4>", "Mill 4 cards"},
    {"Exert<1/CARDNAME>", "Exert Beacon"},
    {"Waterbend<5>", "Waterbend {5}"},
    {"Blight<1>", "Blight 1"},
    {"CollectEvidence<8>", "Collect evidence 8"},
    {"Forage", "Forage"},
    {"Mana<1 G\\NumTimes>", "Pay {1}{G}"},
    {"GainLife<3/Player.Opponent>", "An opponent gains 3 life"},
    {"DamageYou<4>", "Beacon deals 4 damage to you"},
    {"GainControl<1/Land.YouDontCtrl/land you don't control>", "Gain control of a land you don't control"},
    {"Unattach<OriginalHost/Leonin Bola>", "Unattach Leonin Bola"},
    {"FlipCoin<1>", "Flip a coin"},
    {"RollDice<1/8/X>", "Roll a d8"},
    {"1 T Mandatory", "{1}, {T}"},
    {"X SubCounter<X/CHARGE> XMin1", "{X}, Remove X charge counters from Beacon"},
    {"ShuffleAway<2/Creature.Other/other creatures>", "Shuffle away 2 other creatures"},
    {"ChooseColor<2>", "Choose color 2"},
    {"SpendFavour<Player.Opponent>", "Spend favour player.opponent"},
    {"PonderDeeply", "Ponder deeply"},
    {"Sacrifice a creature", "Sacrifice a creature"},
    {"2 B T Discard<1/Card> PayLife<1>", "{2}{B}, {T}, Discard a card, Pay 1 life"},
};

const Case PROSE[] = {
    {"Add {G}.", "Add {G}."},
    {"x < 3 and y > 2", "x < 3 and y > 2"},
    {"PayLife<1> ExileFromHand<1/Card.Blue+Other/blue card>", "Pay 1 life, Exile a blue card from your hand"},
    {"2 B Discard<1/Card>", "2 B, Discard a card"},
    {"Cycling PayLife<2>", "Cycling—Pay 2 life"},
    {"Cycling {1}PayLife<2>", "Cycling {1}, Pay 2 life"},
    {"Alternative cost: Return<3/Island>", "Alternative cost: Return 3 Islands you control to their owners' hands"},
    {"Pay Discard<1/Card>, or Bolt is countered?", "Discard a card, or Bolt is countered?"},
    {"Pay PayLife<3>", "Pay 3 life"},
    {"Cast it for PayLife<3>", "Cast it for pay 3 life"},
    {"Splice (Sac<1/Land>)", "Splice (Sacrifice a land)"},
};

const Case SELECTORS[] = {
    {"Creature", "creature"},
    {"Goblin", "Goblin"},
    {"Creature.Other", "another creature"},
    {"Artifact;Creature.Red", "artifact or red creature"},
    {"another creature or artifact", "another creature or artifact"},
    {"untapped Creature.White", "untapped white creature"},
    {"card to discard: Card.nonLand", "card to discard: nonland card"},
    {"cards to exile: total mana value 4 or more", "cards to exile: total mana value 4 or more"},
    {"CARDNAME", "Beacon"},
};

struct ScriptCase
{
    CostPartKind kind;
    const char *card;
    const char *file; ///< below FORGE_CARDSFOLDER
    const char *cost;
    const char *words;
};

// One real Forge script per cost part kind the server names (rules::CostPartKind).
const ScriptCase SCRIPTS[] = {
    {CostPartKind::PayLife, "Adanto Vanguard", "a/adanto_vanguard.txt", "PayLife<4>", "Pay 4 life"},
    {CostPartKind::PayEnergy, "Aether Hub", "a/aether_hub.txt", "T PayEnergy<1>", "{T}, Pay 1 energy"},
    {CostPartKind::GainLife, "Skyshroud Cutter", "s/skyshroud_cutter.txt", "GainLife<5/Player.Other/*>",
     "Another player gains 5 life"},
    {CostPartKind::Sacrifice, "Abandoned Outpost", "a/abandoned_outpost.txt", "T Sac<1/CARDNAME>",
     "{T}, Sacrifice Abandoned Outpost"},
    {CostPartKind::Discard, "Aeromoeba", "a/aeromoeba.txt", "Discard<1/Card>", "Discard a card"},
    {CostPartKind::ReturnToHand, "Attunement", "a/attunement.txt", "Return<1/CARDNAME>",
     "Return Attunement to its owner's hand"},
    {CostPartKind::Exile, "Aeon Engine", "a/aeon_engine.txt", "T Exile<1/CARDNAME>", "{T}, Exile Aeon Engine"},
    {CostPartKind::ExileFromGrave, "Adorned Crocodile", "a/adorned_crocodile.txt", "B ExileFromGrave<1/CARDNAME>",
     "{B}, Exile Adorned Crocodile from your graveyard"},
    {CostPartKind::ExileFromHand, "Elvish Spirit Guide", "e/elvish_spirit_guide.txt", "ExileFromHand<1/CARDNAME>",
     "Exile Elvish Spirit Guide from your hand"},
    {CostPartKind::TapType, "Aboshan, Cephalid Emperor", "a/aboshan_cephalid_emperor.txt", "tapXType<1/Octopus>",
     "Tap an untapped Octopus you control"},
    {CostPartKind::UntapType, "Benthic Explorers", "b/benthic_explorers.txt", "T untapYType<1/Land.OppCtrl/land>",
     "{T}, Untap a tapped land an opponent controls"},
    {CostPartKind::Reveal, "Illuminated Folio", "i/illuminated_folio.txt", "1 T Reveal<2/SameColor>",
     "{1}, {T}, Reveal 2 cards that share a color from your hand"},
    {CostPartKind::RevealHand, "Land Grant", "l/land_grant.txt", "Reveal<1/Hand>", "Reveal your hand"},
    {CostPartKind::Behold, "Dispelling Exhale", "d/dispelling_exhale.txt", "Behold<1/Dragon>", "Behold a Dragon"},
    {CostPartKind::Unattach, "Sunforger", "s/sunforger.txt", "R W Unattach<CARDNAME/CARDNAME>",
     "{R}{W}, Unattach Sunforger"},
    {CostPartKind::AddCounter, "Ajani Goldmane", "a/ajani_goldmane.txt", "AddCounter<1/LOYALTY>", "+1"},
    {CostPartKind::SubCounter, "Academy Elite", "a/academy_elite.txt", "2 U SubCounter<1/P1P1>",
     "{2}{U}, Remove a +1/+1 counter from Academy Elite"},
    {CostPartKind::Mill, "Charmed Pendant", "c/charmed_pendant.txt", "T Mill<1>", "{T}, Mill a card"},
    {CostPartKind::Exert, "Angel of Condemnation", "a/angel_of_condemnation.txt", "2 W T Exert<1/CARDNAME>",
     "{2}{W}, {T}, Exert Angel of Condemnation"},
};

} // namespace

TEST(CostWords, WholeCosts)
{
    for (const Case &c : COSTS) {
        EXPECT_EQ(costInWords(utf(c.cost), "Beacon"), utf(c.words)) << c.cost;
    }
    EXPECT_EQ(costInWords("T Sac<1/CARDNAME>", {}), "{T}, Sacrifice this card");
    EXPECT_EQ(costInWords("T Sac<1/Creature.Other/another crea", "Beacon"), "{T}, Sacrifice another crea");
}

TEST(CostWords, CostsInProse)
{
    for (const Case &c : PROSE) {
        EXPECT_EQ(proseCostInWords(utf(c.cost), "Beacon"), utf(c.words)) << c.cost;
    }
}

TEST(CostWords, Selectors)
{
    for (const Case &c : SELECTORS) {
        EXPECT_EQ(costSelectorInWords(utf(c.cost), "Beacon"), utf(c.words)) << c.cost;
    }
}

TEST(CostWords, EveryCostPartKindFromARealScript)
{
    QSet<CostPartKind> kinds;
    for (const ScriptCase &c : SCRIPTS) {
        const Cost cost = Cost::parse(utf(c.cost));
        ASSERT_FALSE(cost.parts.isEmpty()) << c.cost;
        const CostPart &part = cost.parts.last();
        EXPECT_EQ(classifyCostPart(part).kind, c.kind) << c.cost;
        kinds.insert(c.kind);
        EXPECT_EQ(costInWords(utf(c.cost), utf(c.card)), utf(c.words)) << c.cost;
        EXPECT_TRUE(utf(c.words).endsWith(costPartInWords(part, utf(c.card)))) << c.cost;
    }
    // Every kind but Other.
    EXPECT_EQ(kinds.size(), static_cast<int>(CostPartKind::Exert));
}

TEST(CostWords, ScriptCostsAreInTheForgeScripts)
{
    const QString folder = qEnvironmentVariable("FORGE_CARDSFOLDER");
    if (folder.isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    for (const ScriptCase &c : SCRIPTS) {
        QFile file(folder + '/' + c.file);
        ASSERT_TRUE(file.open(QIODevice::ReadOnly)) << c.file;
        EXPECT_TRUE(QString::fromUtf8(file.readAll()).contains("Cost$ " + utf(c.cost))) << c.file;
    }
}

TEST(CostWords, PartsWithNoKindStillReadAsWords)
{
    EXPECT_EQ(costPartInWords(Cost::parse("Forage").parts.value(0), {}), "Forage");
    // A note for the rules engine is nothing to pay.
    EXPECT_EQ(costPartInWords(Cost::parse("Mandatory").parts.value(0), {}), "");
}
