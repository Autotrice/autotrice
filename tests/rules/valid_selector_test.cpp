#include <gtest/gtest.h>
#include <libcockatrice/rules/target_spec.h>
#include <libcockatrice/rules/valid_selector.h>

using namespace rules;

namespace
{
CardFacts creature(int power, int toughness, int cmc, const QStringList &keywords = {})
{
    CardFacts f;
    f.typesKnown = true;
    f.types = {"Creature"};
    f.powerKnown = true;
    f.power = power;
    f.toughness = toughness;
    f.cmcKnown = true;
    f.cmc = cmc;
    f.keywordsKnown = true;
    f.keywords = keywords;
    f.tokenKnown = true;
    return f;
}

Match test(const QString &selector, const CardFacts &card)
{
    const ValidSelector s = ValidSelector::parse(selector);
    EXPECT_TRUE(s.isSupported()) << selector.toStdString();
    return s.matches(card);
}
} // namespace

TEST(ValidSelectorNumeric, PowerToughnessCmc)
{
    const CardFacts c = creature(3, 2, 4);
    EXPECT_EQ(test("Creature.powerGE3", c), Match::Yes);
    EXPECT_EQ(test("Creature.powerGE4", c), Match::No);
    EXPECT_EQ(test("Creature.powerLE3", c), Match::Yes);
    EXPECT_EQ(test("Creature.powerLE2", c), Match::No);
    EXPECT_EQ(test("Creature.toughnessGE2+toughnessLE2", c), Match::Yes);
    EXPECT_EQ(test("Creature.toughnessGE3", c), Match::No);
    EXPECT_EQ(test("Creature.cmcLE3", c), Match::No);
    EXPECT_EQ(test("Permanent.cmcGE4+YouCtrl", c), Match::No); // not controlled
}

TEST(ValidSelectorNumeric, UnknownWhenFactMissing)
{
    CardFacts c = creature(3, 2, 4);
    c.powerKnown = false;
    c.cmcKnown = false;
    EXPECT_EQ(test("Creature.powerGE3", c), Match::Unknown);
    EXPECT_EQ(test("Creature.cmcLE3", c), Match::Unknown);
    EXPECT_EQ(test("Creature.powerGE3+untapped", c), Match::Unknown);
    c.tapped = true;
    EXPECT_EQ(test("Creature.powerGE3+untapped", c), Match::No); // a definite No wins
}

TEST(ValidSelectorKeyword, WithAndWithout)
{
    const CardFacts c = creature(1, 1, 1, {"Flying", "Protection:Card.Red"});
    EXPECT_EQ(test("Creature.withFlying", c), Match::Yes);
    EXPECT_EQ(test("Creature.withProtection", c), Match::Yes);
    EXPECT_EQ(test("Creature.withTrample", c), Match::No);
    EXPECT_EQ(test("Creature.withoutFlying", c), Match::No);
    EXPECT_EQ(test("Creature.withoutTrample", c), Match::Yes);
    CardFacts unknown = c;
    unknown.keywordsKnown = false;
    EXPECT_EQ(test("Creature.withFlying", unknown), Match::Unknown);
}

TEST(ValidSelectorKeyword, CounterFormsStayUnsupported)
{
    EXPECT_FALSE(ValidSelector::parse("Creature.withCounterP1P1").isSupported());
    EXPECT_FALSE(ValidSelector::parse("Creature.cmcZZ3").isSupported());
}

TEST(ValidSelectorState, AttackingBlockingTokenTapped)
{
    CardFacts c = creature(1, 1, 1);
    EXPECT_EQ(test("Creature.attacking", c), Match::No);
    c.attacking = true;
    EXPECT_EQ(test("Creature.attacking", c), Match::Yes);
    EXPECT_EQ(test("Creature.blocking", c), Match::Unknown); // combat state not known
    c.blockingKnown = true;
    EXPECT_EQ(test("Creature.blocking", c), Match::No);
    c.blocking = true;
    EXPECT_EQ(test("Creature.blocking", c), Match::Yes);
    EXPECT_EQ(test("Creature.blocked", c), Match::Unknown); // Needs the combat state
    c.blockedKnown = true;
    EXPECT_EQ(test("Creature.blocked", c), Match::No);
    c.blocked = true;
    EXPECT_EQ(test("Creature.blocked", c), Match::Yes);
    for (const char *ref :
         {"Creature.blockingSource", "Creature.blockedBySource", "Creature.blockingTriggeredAttacker"}) {
        // Unsupported unless the caller opts in, so an ability reading them anywhere else stays manual.
        EXPECT_FALSE(ValidSelector::parse(ref).isSupported()) << ref;
        const ValidSelector opted = ValidSelector::parse(ref, {.allowCombatRefs = true});
        EXPECT_TRUE(opted.isSupported()) << ref;
        EXPECT_EQ(opted.matches(c), Match::Unknown) << ref; // the facts carry no reference
    }
    EXPECT_EQ(test("Creature.nonToken", c), Match::Yes);
    EXPECT_EQ(test("Creature.!token", c), Match::Yes);
    EXPECT_EQ(test("Creature.token", c), Match::No);
    c.isToken = true;
    EXPECT_EQ(test("Creature.nonToken", c), Match::No);
    EXPECT_EQ(test("Creature.!token", c), Match::No);
    EXPECT_EQ(test("Creature.token", c), Match::Yes);
    c.tokenKnown = false;
    EXPECT_EQ(test("Creature.nonToken", c), Match::Unknown);
    EXPECT_EQ(test("Creature.!token", c), Match::Unknown);
    EXPECT_EQ(test("Creature.token", c), Match::Unknown);
    c.tapped = true;
    EXPECT_EQ(test("Creature.tapped", c), Match::Yes);
    EXPECT_EQ(test("Creature.untapped", c), Match::No);
}

TEST(ValidSelectorTest, IsCommander)
{
    CardFacts c = creature(2, 2, 3);
    c.youControl = true;
    c.commanderKnown = true;
    c.isCommander = true;
    EXPECT_EQ(test("Creature.IsCommander", c), Match::Yes);
    EXPECT_EQ(test("Creature.IsNotCommander", c), Match::No);
    EXPECT_EQ(test("Creature.IsCommander+YouCtrl+nonToken", c), Match::Yes);
    EXPECT_EQ(test("Creature.IsCommander+OppCtrl", c), Match::No);
    c.isCommander = false;
    EXPECT_EQ(test("Creature.IsCommander", c), Match::No);
    EXPECT_EQ(test("Creature.IsNotCommander", c), Match::Yes);
    c.commanderKnown = false;
    EXPECT_EQ(test("Creature.IsCommander", c), Match::Unknown);
    EXPECT_EQ(test("Creature.IsNotCommander", c), Match::Unknown);
    EXPECT_TRUE(ValidSelector::parse("Permanent.IsCommander+YouOwn").unsupported.isEmpty());
    EXPECT_FALSE(ValidSelector::parse("Creature.IsCommander+Bogus").isSupported());
}

TEST(ValidSelectorNumeric, DynamicXThreshold)
{
    EXPECT_FALSE(ValidSelector::parse("Creature.cmcLEX").isSupported());
    EXPECT_FALSE(ValidSelector::parse("Creature.powerGEX").isSupported());

    const ValidSelector cmcSel = ValidSelector::parse("Instant.OppOwn+cmcLEX", {.allowX = true});
    ASSERT_TRUE(cmcSel.isSupported());
    EXPECT_TRUE(cmcSel.usesX());

    CardFacts bolt;
    bolt.typesKnown = true;
    bolt.types = {"Instant"};
    bolt.ownerKnown = true;
    bolt.youOwn = false;
    bolt.cmcKnown = true;
    bolt.cmc = 2;

    EXPECT_EQ(cmcSel.matches(bolt), Match::Unknown);
    bolt.xValue = 3;
    EXPECT_EQ(cmcSel.matches(bolt), Match::Yes);
    bolt.xValue = 2;
    EXPECT_EQ(cmcSel.matches(bolt), Match::Yes);
    bolt.xValue = 1;
    EXPECT_EQ(cmcSel.matches(bolt), Match::No);

    const ValidSelector powSel = ValidSelector::parse("Creature.powerGEX", {.allowX = true});
    ASSERT_TRUE(powSel.isSupported());
    EXPECT_TRUE(powSel.usesX());
    CardFacts bear = creature(3, 3, 2);
    bear.xValue = 3;
    EXPECT_EQ(powSel.matches(bear), Match::Yes);
    bear.xValue = 4;
    EXPECT_EQ(powSel.matches(bear), Match::No);
}

TEST(ValidSelectorOther, StrictlyOtherExcludesSource)
{
    CardFacts c = creature(1, 1, 1);
    c.isSource = true;
    EXPECT_EQ(test("Creature.StrictlyOther", c), Match::No);
    c.isSource = false;
    EXPECT_EQ(test("Creature.StrictlyOther", c), Match::Yes);
}

TEST(ValidSelectorColor, NonColorAndMultiColor)
{
    CardFacts c = creature(1, 1, 1);
    EXPECT_EQ(test("Creature.nonBlack", c), Match::Unknown);
    c.colorsKnown = true;
    c.colors = {"Black"};
    EXPECT_EQ(test("Creature.nonBlack", c), Match::No);
    EXPECT_EQ(test("Creature.nonRed", c), Match::Yes);
    EXPECT_EQ(test("Creature.MultiColor", c), Match::No);
    c.colors = {"Black", "Red"};
    EXPECT_EQ(test("Creature.MultiColor", c), Match::Yes);
    EXPECT_FALSE(ValidSelector::parse("Creature.nonPurple").isSupported());
}

TEST(ValidSelectorColor, PositiveColorsAndColorless)
{
    CardFacts c = creature(1, 1, 1);
    EXPECT_EQ(test("Creature.White", c), Match::Unknown);
    c.colorsKnown = true;
    c.colors = {"White"};
    EXPECT_EQ(test("Creature.White", c), Match::Yes);
    EXPECT_EQ(test("Creature.Black", c), Match::No);
    EXPECT_EQ(test("Creature.White+YouCtrl", c), Match::No); // youControl is false in these facts
    EXPECT_EQ(test("Creature.Colorless", c), Match::No);
    EXPECT_EQ(test("Creature.White,Creature.Green", c), Match::Yes);
    c.colors = {"White", "Blue"};
    EXPECT_EQ(test("Creature.Blue", c), Match::Yes);
    c.colors = {};
    EXPECT_EQ(test("Creature.Colorless", c), Match::Yes);
    EXPECT_EQ(test("Creature.White", c), Match::No);
    EXPECT_EQ(test("Creature.nonWhite", c), Match::Yes);
}

TEST(ValidSelectorColor, MonoColor)
{
    CardFacts c = creature(1, 1, 1);
    // colorsKnown = false -> Match::Unknown
    EXPECT_EQ(test("Creature.MonoColor", c), Match::Unknown);
    // colors = {} (colorless) -> Match::No
    c.colorsKnown = true;
    c.colors = {};
    EXPECT_EQ(test("Creature.MonoColor", c), Match::No);
    // colors = {"White"} -> Match::Yes
    c.colors = {"White"};
    EXPECT_EQ(test("Creature.MonoColor", c), Match::Yes);
    // colors = {"White", "Blue"} -> Match::No
    c.colors = {"White", "Blue"};
    EXPECT_EQ(test("Creature.MonoColor", c), Match::No);
}

TEST(ValidSelectorNumeric, EqualsX)
{
    CardFacts c = creature(1, 1, 3);
    const ValidSelector s = ValidSelector::parse("Creature.cmcEQX", {.allowX = true});
    EXPECT_TRUE(s.isSupported());
    EXPECT_EQ(s.matches(c), Match::Unknown);
    c.xValue = 3;
    EXPECT_EQ(s.matches(c), Match::Yes);
    c.xValue = 2;
    EXPECT_EQ(s.matches(c), Match::No);
    EXPECT_EQ(test("Creature.cmcEQ3", c), Match::Yes);
}

// Card-state properties. Real-card shapes: Creature.wasDealtDamageThisTurn (Fatal Blow style
// removal), Creature.YouCtrl+equipped (Armed Assailant style attack triggers), Equipment.Attached (Kor Spiritdancer).
TEST(ValidSelectorState, WasDealtDamageThisTurn)
{
    CardFacts c = creature(2, 2, 2);
    const ValidSelector s = ValidSelector::parse("Creature.YouDontCtrl+wasDealtDamageThisTurn");
    EXPECT_TRUE(s.isSupported());
    c.youControl = false;
    EXPECT_EQ(s.matches(c), Match::Unknown); // damage not known
    c.dealtDamageKnown = true;
    EXPECT_EQ(s.matches(c), Match::No);
    c.dealtDamage = true;
    EXPECT_EQ(s.matches(c), Match::Yes);
    c.youControl = true;
    EXPECT_EQ(s.matches(c), Match::No);
}

// Selector properties the server answers from its facts.
TEST(ValidSelectorState, FaceUpIsTheOtherSideOfFaceDown)
{
    CardFacts c = creature(2, 2, 2);
    EXPECT_EQ(test("Creature.faceUp", c), Match::Unknown);
    c.faceDownKnown = true;
    EXPECT_EQ(test("Creature.faceUp", c), Match::Yes);
    EXPECT_EQ(test("Creature.!faceUp", c), Match::No);
    c.faceDown = true;
    EXPECT_EQ(test("Creature.faceUp", c), Match::No);
    EXPECT_EQ(test("Creature.!faceUp", c), Match::Yes);
}

TEST(ValidSelectorState, DealtDamageThisTurnReadsTheHistory)
{
    CardFacts c = creature(2, 2, 2);
    EXPECT_EQ(test("Creature.dealtDamageThisTurn", c), Match::Unknown);
    c.dealtDamageByKnown = true;
    EXPECT_EQ(test("Creature.dealtDamageThisTurn", c), Match::No);
    c.dealtDamageByThisTurn = true;
    EXPECT_EQ(test("Creature.dealtDamageThisTurn", c), Match::Yes);
}

TEST(ValidSelectorState, TopOfZoneProps)
{
    CardFacts c = creature(2, 2, 2);
    EXPECT_EQ(test("Creature.TopLibrary", c), Match::Unknown); // no zone read
    c.zoneName = "deck";
    EXPECT_EQ(test("Creature.TopLibrary", c), Match::Unknown); // order not read
    c.topOfZoneKnown = true;
    EXPECT_EQ(test("Creature.TopLibrary", c), Match::No);
    c.isTopOfZone = true;
    EXPECT_EQ(test("Creature.TopLibrary", c), Match::Yes);
    c.zoneName = "grave";
    EXPECT_EQ(test("Creature.TopLibrary", c), Match::No); // a firm No outside the library
    EXPECT_EQ(test("Creature.TopGraveyard", c), Match::Yes);
    EXPECT_EQ(test("Creature.TopGraveyardCreature", c), Match::Unknown); // creature order not read
    c.topCreatureKnown = true;
    c.isTopCreatureOfZone = true;
    EXPECT_EQ(test("Creature.TopGraveyardCreature", c), Match::Yes);
    CardFacts land = c;
    land.types = {"Land"};
    EXPECT_EQ(test("Card.TopGraveyardCreature", land), Match::No); // not a creature
    // A creature below noncreature cards is still the topmost creature card.
    c.isTopOfZone = false;
    EXPECT_EQ(test("Creature.TopGraveyard", c), Match::No);
    EXPECT_EQ(test("Creature.TopGraveyardCreature", c), Match::Yes);
    c.isTopCreatureOfZone = false;
    EXPECT_EQ(test("Creature.TopGraveyardCreature", c), Match::No);
    c.zoneName = "hand";
    EXPECT_EQ(test("Creature.TopGraveyard", c), Match::No);
}

TEST(ValidSelectorState, DesignationProps)
{
    CardFacts c = creature(2, 2, 2);
    EXPECT_EQ(test("Creature.SaddledThisTurn", c), Match::Unknown);
    c.saddledThisTurnKnown = true;
    EXPECT_EQ(test("Creature.SaddledThisTurn", c), Match::No);
    c.saddledThisTurn = true;
    EXPECT_EQ(test("Creature.SaddledThisTurn", c), Match::Yes);
    EXPECT_EQ(test("Creature.IsSuspected", c), Match::Unknown);
    EXPECT_EQ(test("Creature.!IsSuspected", c), Match::Unknown);
    c.suspectedKnown = true;
    EXPECT_EQ(test("Creature.IsSuspected", c), Match::No);
    EXPECT_EQ(test("Creature.!IsSuspected", c), Match::Yes);
    c.isSuspected = true;
    EXPECT_EQ(test("Creature.IsSuspected", c), Match::Yes);
    EXPECT_EQ(test("Creature.!IsSuspected", c), Match::No);
    EXPECT_EQ(test("Creature.prepared", c), Match::Unknown);
    c.preparedKnown = true;
    EXPECT_EQ(test("Creature.prepared", c), Match::No);
    EXPECT_EQ(test("Creature.IsPrepared", c), Match::No);
    c.prepared = true;
    EXPECT_EQ(test("Creature.IsPrepared", c), Match::Yes);
    EXPECT_EQ(test("Creature.foretold", c), Match::Unknown);
    c.foretoldKnown = true;
    c.foretold = true;
    EXPECT_EQ(test("Creature.foretold", c), Match::Yes);
}

TEST(ValidSelectorState, ActivePlayerAndRememberedPlayerCtrl)
{
    CardFacts c = creature(2, 2, 2);
    EXPECT_EQ(test("Creature.ActivePlayerCtrl", c), Match::Unknown);
    c.activePlayerKnown = true;
    EXPECT_EQ(test("Creature.ActivePlayerCtrl", c), Match::No);
    c.controlledByActivePlayer = true;
    EXPECT_EQ(test("Creature.ActivePlayerCtrl", c), Match::Yes);
    EXPECT_EQ(test("Creature.RememberedPlayerCtrl", c), Match::Unknown);
    c.rememberedPlayerKnown = true;
    c.controlledByRememberedPlayer = true;
    EXPECT_EQ(test("Creature.RememberedPlayerCtrl", c), Match::Yes);
}

TEST(ValidSelector, PlayerWordForms)
{
    using W = ValidSelector::PlayerWord;
    EXPECT_EQ(ValidSelector::parsePlayerWord("You"), W::You);
    EXPECT_EQ(ValidSelector::parsePlayerWord("Player.You"), W::You);
    EXPECT_EQ(ValidSelector::parsePlayerWord("Opponent"), W::Opponent);
    EXPECT_EQ(ValidSelector::parsePlayerWord("Player.Opponent"), W::Opponent);
    EXPECT_EQ(ValidSelector::parsePlayerWord("Player.Other"), W::Opponent);
    EXPECT_EQ(ValidSelector::parsePlayerWord("Player"), W::Player);
    EXPECT_EQ(ValidSelector::parsePlayerWord("Player.withMostLife"), W::None);
}

TEST(ValidSelectorState, EquippedAndAttached)
{
    CardFacts c = creature(2, 2, 2);
    c.youControl = true;
    const ValidSelector equipped = ValidSelector::parse("Creature.YouCtrl+equipped");
    EXPECT_TRUE(equipped.isSupported());
    EXPECT_EQ(equipped.matches(c), Match::Unknown);
    c.equippedKnown = true;
    EXPECT_EQ(equipped.matches(c), Match::No);
    c.equipped = true;
    EXPECT_EQ(equipped.matches(c), Match::Yes);

    const ValidSelector attached = ValidSelector::parse("Equipment.Attached,Aura.Attached");
    EXPECT_TRUE(attached.isSupported());
    CardFacts e;
    e.typesKnown = true;
    e.types = {"Artifact", "Equipment"};
    e.attachedKnown = true;
    EXPECT_EQ(attached.matches(e), Match::No);
    e.attached = true;
    EXPECT_EQ(attached.matches(e), Match::Yes);
    EXPECT_EQ(ValidSelector::parse("Equipment.!Attached").matches(e), Match::No);
}

TEST(ValidSelector, VariableYOnlyWhenAllowed)
{
    // Most X readers compute SVar X, so `powerLTY` stays unsupported unless the caller reads Y too.
    EXPECT_FALSE(ValidSelector::parse(QStringLiteral("Creature.powerLTY"), {.allowX = true}).unsupported.isEmpty());
    const ValidSelector y = ValidSelector::parse(QStringLiteral("Creature.powerLTY"), {.allowX = true, .allowY = true});
    EXPECT_TRUE(y.unsupported.isEmpty());
    EXPECT_EQ(y.xVar, QStringLiteral("Y"));
    // X and Y in one selector: only one value is read.
    EXPECT_FALSE(
        ValidSelector::parse(QStringLiteral("Creature.powerLTX+toughnessGTY"), {.allowX = true, .allowY = true})
            .unsupported.isEmpty());
    EXPECT_TRUE(ValidSelector::parse(QStringLiteral("Creature.cmcLT3")).unsupported.isEmpty());
}

TEST(ValidSelectorState, HasABasicLandType)
{
    EXPECT_TRUE(ValidSelector::parse(QStringLiteral("Land.hasABasicLandType")).unsupported.isEmpty());
    CardFacts dual;
    dual.typesKnown = true;
    dual.types = {"Land", "Forest", "Island"};
    EXPECT_EQ(test(QStringLiteral("Land.hasABasicLandType"), dual), Match::Yes);
    CardFacts utility;
    utility.typesKnown = true;
    utility.types = {"Land"};
    EXPECT_EQ(test(QStringLiteral("Land.hasABasicLandType"), utility), Match::No);
    CardFacts dryad = creature(1, 1, 1);
    dryad.types.append(QStringLiteral("Forest")); // Dryad Arbor: a creature land with a basic type
    EXPECT_EQ(test(QStringLiteral("Card.hasABasicLandType"), dryad), Match::Yes);
    CardFacts shifter = creature(1, 1, 1);
    shifter.changeling = true; // changeling grants creature types only
    EXPECT_EQ(test(QStringLiteral("Card.hasABasicLandType"), shifter), Match::No);
    CardFacts unknown;
    EXPECT_EQ(test(QStringLiteral("Card.hasABasicLandType"), unknown), Match::Unknown);
}

TEST(ValidSelectorState, HasCountersAndEnchanted)
{
    CardFacts c = creature(2, 2, 2);
    c.countersKnown = true;
    EXPECT_EQ(test(QStringLiteral("Creature.HasCounters"), c), Match::No);
    EXPECT_EQ(test(QStringLiteral("Creature.!HasCounters"), c), Match::Yes);
    c.counters.insert(QStringLiteral("LORE"), 1);
    EXPECT_EQ(test(QStringLiteral("Creature.YouCtrl+HasCounters"), c), Match::No); // not controlled: facts say so
    EXPECT_EQ(test(QStringLiteral("Creature.HasCounters"), c), Match::Yes);
    CardFacts unnamed = creature(2, 2, 2); // an unnamed counter may be on it: only "has some" is certain
    EXPECT_EQ(test(QStringLiteral("Creature.HasCounters"), unnamed), Match::Unknown);
    CardFacts e = creature(2, 2, 2);
    EXPECT_EQ(test(QStringLiteral("Creature.enchanted"), e), Match::Unknown);
    e.enchantedKnown = true;
    EXPECT_EQ(test(QStringLiteral("Creature.enchanted"), e), Match::No);
    EXPECT_EQ(test(QStringLiteral("Creature.!enchanted"), e), Match::Yes);
    e.enchanted = true;
    EXPECT_EQ(test(QStringLiteral("Creature.enchanted"), e), Match::Yes);
}

TEST(ValidSelectorNumeric, BoundXFillsInForTheFacts)
{
    ValidSelector s = ValidSelector::parse(QStringLiteral("Creature.cmcLEX"), {.allowX = true});
    ASSERT_TRUE(s.isSupported());
    const CardFacts c = creature(2, 2, 3);
    EXPECT_EQ(s.matches(c), Match::Unknown); // no X anywhere
    s.bindX(2);
    EXPECT_EQ(s.matches(c), Match::No);
    s.bindX(3);
    EXPECT_EQ(s.matches(c), Match::Yes);
    CardFacts own = c;
    own.xValue = 1; // the facts' own X wins
    EXPECT_EQ(s.matches(own), Match::No);
}

TEST(ValidSelectorExiledWithSource, UnknownUntilAnEffectGrantSetsIt)
{
    EXPECT_TRUE(ValidSelector::parse("Card.ExiledWithSource").isSupported());
    EXPECT_TRUE(ValidSelector::parse("Card.!ExiledWithSource").isSupported());
    CardFacts c = creature(1, 1, 1);
    EXPECT_EQ(test("Card.ExiledWithSource", c), Match::Unknown);
    c.exiledWithSourceKnown = true;
    EXPECT_EQ(test("Card.ExiledWithSource", c), Match::No);
    EXPECT_EQ(test("Card.!ExiledWithSource", c), Match::Yes);
    c.exiledWithSource = true;
    EXPECT_EQ(test("Card.ExiledWithSource", c), Match::Yes);
    EXPECT_EQ(test("Card.!ExiledWithSource", c), Match::No);
}

// `Creature.IsNotChosenType` (Raise the Palisade, Kindred Dominance): the card lacks the type its source chose.
TEST(ValidSelectorIsNotChosenType, ReadsTheSourcesChoiceAndStaysUnknownWithoutOne)
{
    EXPECT_TRUE(ValidSelector::parse("Creature.IsNotChosenType").isSupported());
    EXPECT_TRUE(ValidSelector::parse("Creature.YouCtrl+IsNotChosenType").isSupported());
    CardFacts elf;
    elf.typesKnown = true;
    elf.types = {QStringLiteral("Creature"), QStringLiteral("Elf")};
    // No source to read: unknown, never a match.
    EXPECT_EQ(test("Creature.IsNotChosenType", elf), Match::Unknown);
    // A source that has chosen nothing: unknown (the plain ChosenType selector says No here; "not" must not say Yes).
    elf.sourceChosenKnown = true;
    EXPECT_EQ(test("Creature.IsNotChosenType", elf), Match::Unknown);
    EXPECT_EQ(test("Creature.ChosenType", elf), Match::No);
    elf.mutableCold().sourceChosenType = QStringLiteral("Elf");
    EXPECT_EQ(test("Creature.IsNotChosenType", elf), Match::No);
    EXPECT_EQ(test("Creature.ChosenType", elf), Match::Yes);
    elf.mutableCold().sourceChosenType = QStringLiteral("Bear");
    EXPECT_EQ(test("Creature.IsNotChosenType", elf), Match::Yes);
    // The other terms still apply: a non-creature never matches.
    CardFacts relic;
    relic.typesKnown = true;
    relic.types = {QStringLiteral("Artifact")};
    relic.sourceChosenKnown = true;
    relic.mutableCold().sourceChosenType = QStringLiteral("Bear");
    EXPECT_EQ(test("Creature.IsNotChosenType", relic), Match::No);
    // A card whose types a static may have changed is unknown.
    elf.typesMutable = true;
    EXPECT_EQ(test("Creature.IsNotChosenType", elf), Match::Unknown);
}

TEST(ValidSelectorIsNotChosenType, AChangelingIsOfEveryChosenType)
{
    CardFacts shifter;
    shifter.typesKnown = true;
    shifter.types = {QStringLiteral("Creature")};
    shifter.changeling = true;
    shifter.sourceChosenKnown = true;
    shifter.mutableCold().sourceChosenType = QStringLiteral("Elf");
    EXPECT_EQ(test("Creature.IsNotChosenType", shifter), Match::No);
}

TEST(ValidSelectorTargeted, NotDefinedTargetedExcludesTheTargetAndIsUnknownWithoutOne)
{
    CardFacts bear = creature(2, 2, 2);
    EXPECT_EQ(test("Creature.NotDefinedTargeted", bear), Match::Unknown);
    bear.targetedCardKnown = true;
    EXPECT_EQ(test("Creature.NotDefinedTargeted", bear), Match::Yes);
    EXPECT_EQ(test("Creature.YouCtrl+NotDefinedTargeted", bear), Match::No); // not yours
    bear.isTargetedCard = true;
    EXPECT_EQ(test("Creature.NotDefinedTargeted", bear), Match::No);
}

TEST(ValidSelectorTargeted, TargetedByMatchesOnlyTheTarget)
{
    CardFacts bear = creature(2, 2, 2);
    EXPECT_EQ(test("Creature.targetedBy", bear), Match::Unknown);
    bear.targetedCardKnown = true;
    EXPECT_EQ(test("Creature.targetedBy", bear), Match::No);
    bear.isTargetedCard = true;
    EXPECT_EQ(test("Creature.targetedBy", bear), Match::Yes);
    EXPECT_EQ(test("Artifact.targetedBy", bear), Match::No);
}

TEST(ValidSelectorTargeted, TargetedBaseIsTheTargetCardItself)
{
    CardFacts bear = creature(2, 2, 2);
    bear.targetedCardKnown = true;
    EXPECT_EQ(test("Targeted", bear), Match::No);
    EXPECT_EQ(test("TargetedCard.Self,Creature.NotDefinedTargeted", bear), Match::Yes);
    bear.isTargetedCard = true;
    EXPECT_EQ(test("Targeted.Other+YouCtrl+Creature", bear), Match::No); // YouCtrl unset
    bear.youControl = true;
    EXPECT_EQ(test("Targeted.Other+YouCtrl+Creature", bear), Match::Yes);
    EXPECT_EQ(test("TargetedCard.Self,Creature.NotDefinedTargeted", bear), Match::No);
}

TEST(ValidSelectorTargeted, ControlledByTargetedOrController)
{
    CardFacts bear = creature(2, 2, 2);
    EXPECT_EQ(test("Creature.ControlledBy TargetedOrController", bear), Match::Unknown);
    bear.targetedOrControllerKnown = true;
    EXPECT_EQ(test("Creature.ControlledBy TargetedOrController", bear), Match::No);
    bear.controlledByTargetedOrController = true;
    EXPECT_EQ(test("Creature.ControlledBy TargetedOrController", bear), Match::Yes);
}

TEST(ValidSelectorTargeted, TargetedPlayerOwnReadsTheOwner)
{
    CardFacts bear = creature(2, 2, 2);
    EXPECT_EQ(test("Creature.TargetedPlayerOwn", bear), Match::Unknown);
    bear.ownedByTargetKnown = true;
    EXPECT_EQ(test("Creature.TargetedPlayerOwn", bear), Match::No);
    bear.ownedByTarget = true;
    EXPECT_EQ(test("Creature.TargetedPlayerOwn", bear), Match::Yes);
}

// X / Y comparisons read through one value lookup; an unknown value is never read as 0.
TEST(ValidSelectorXY, YAndPowerXMatchOnceBound)
{
    const QMap<QString, QString> svars{{"Y", "Count$xPaid"}};
    ValidSelector le = ValidSelector::parse("Creature.cmcLEY", {.allowX = true, .allowY = true, .allowNamedVar = true});
    ASSERT_TRUE(le.isSupported());
    EXPECT_EQ(le.xVar, QString("Y"));
    EXPECT_EQ(le.matches(creature(1, 1, 3)), Match::Unknown);
    le.bindX(3);
    EXPECT_EQ(le.matches(creature(1, 1, 3)), Match::Yes);
    EXPECT_EQ(le.matches(creature(1, 1, 4)), Match::No);

    ValidSelector eq = ValidSelector::parse("Creature.cmcEQY", {.allowX = true, .allowY = true, .allowNamedVar = true});
    eq.bindX(0);
    EXPECT_EQ(eq.matches(creature(1, 1, 0)), Match::Yes);
    EXPECT_EQ(eq.matches(creature(1, 1, 2)), Match::No);

    ValidSelector pw = ValidSelector::parse("Creature.powerLEX");
    pw.bindX(2);
    EXPECT_EQ(pw.matches(creature(2, 5, 9)), Match::Yes);
    EXPECT_EQ(pw.matches(creature(3, 5, 9)), Match::No);

    EXPECT_TRUE(ValidSelector::unsupportedWithSVars("Creature.cmcEQY", &svars).isEmpty());
    EXPECT_FALSE(ValidSelector::unsupportedWithSVars("Creature.cmcEQY", nullptr).isEmpty());
    EXPECT_FALSE(ValidSelector::parse("Creature.cmcEQY", {.allowX = true}).isSupported());
}

// The combat references are opt-in through every selector entry point, so a caller that cannot fill them refuses.
TEST(ValidSelectorCombatRefs, TargetSpecAndSVarParsersForwardTheOptIn)
{
    for (const char *ref : {"Creature.blockingSource", "Creature.blockedBySource", "Creature.Green+blockingSource"}) {
        EXPECT_FALSE(TargetSpec::parse(ref).isSupported()) << ref;
        EXPECT_TRUE(TargetSpec::parse(ref, false, true).isSupported()) << ref;
        EXPECT_FALSE(ValidSelector::unsupportedWithSVars(ref, nullptr).isEmpty()) << ref;
        EXPECT_TRUE(ValidSelector::unsupportedWithSVars(ref, nullptr, true).isEmpty()) << ref;
    }
    // Opting in still reports what is unreadable.
    EXPECT_FALSE(TargetSpec::parse("Creature.blockingSource+bogusProp", false, true).isSupported());
    // The references answer from the facts a board fills; with nothing filled they are Unknown, never "everything".
    const TargetSpec spec = TargetSpec::parse("Creature.blockingSource", false, true);
    CardFacts c = creature(2, 2, 2);
    EXPECT_EQ(spec.cards.matches(c), Match::Unknown);
    c.blockingSourceKnown = true;
    EXPECT_EQ(spec.cards.matches(c), Match::No);
    c.blockingSource = true;
    EXPECT_EQ(spec.cards.matches(c), Match::Yes);
    c.blockingSource = false;
    EXPECT_EQ(TargetSpec::parse("Creature.Green+blockingSource", false, true).cards.matches(c), Match::No);
}

// Chosen-card, zone, colour and keyword selectors.
TEST(ValidSelectorJ5d, NonChosenCardIsTheNegatedChosenCard)
{
    for (const char *sel : {"Creature.nonChosenCard", "Permanent.nonLand+OppCtrl+nonChosenCard",
                            "Creature.nonChosenCard+TargetedPlayerCtrl"}) {
        EXPECT_TRUE(ValidSelector::parse(sel).isSupported()) << sel;
    }
    CardFacts c = creature(1, 1, 1);
    EXPECT_EQ(test("Creature.nonChosenCard", c), Match::Unknown); // no source: nothing is chosen
    c.chosenCardKnown = true;
    EXPECT_EQ(test("Creature.nonChosenCard", c), Match::Yes);
    c.isChosenCard = true;
    EXPECT_EQ(test("Creature.nonChosenCard", c), Match::No);
}

TEST(ValidSelectorJ5d, ChosenCtrlReadsTheChosenPlayer)
{
    CardFacts c = creature(1, 1, 1);
    EXPECT_EQ(test("Creature.ChosenCtrl", c), Match::Unknown);
    c.chosenPlayerKnown = true;
    EXPECT_EQ(test("Creature.ChosenCtrl", c), Match::No);
    c.controlledByChosenPlayer = true;
    EXPECT_EQ(test("Creature.ChosenCtrl", c), Match::Yes);
    EXPECT_EQ(test("Permanent.!token+ChosenCtrl", c), Match::Yes);
    EXPECT_EQ(test("Creature.!ChosenCtrl", c), Match::No);
}

TEST(ValidSelectorJ5d, InZoneBattlefieldExcludesStackAndOtherZones)
{
    CardFacts c = creature(1, 1, 1);
    EXPECT_EQ(test("Creature.YouCtrl+inZoneBattlefield", c), Match::No); // not controlled
    c.youControl = true;
    EXPECT_EQ(test("Creature.YouCtrl+inZoneBattlefield", c), Match::Yes);
    c.offBattlefield = true; // counted from a graveyard or hand
    EXPECT_EQ(test("Creature.inZoneBattlefield", c), Match::No);
    c.offBattlefield = false;
    c.onStackZone = true;
    EXPECT_EQ(test("Creature.inZoneBattlefield", c), Match::No);
}

TEST(ValidSelectorJ5d, NonColorlessNeedsAColour)
{
    CardFacts c = creature(1, 1, 1);
    EXPECT_EQ(test("Permanent.nonColorless", c), Match::Unknown);
    c.colorsKnown = true;
    EXPECT_EQ(test("Permanent.nonColorless", c), Match::No);
    EXPECT_EQ(test("Permanent.Colorless", c), Match::Yes);
    c.colors = {"Red"};
    EXPECT_EQ(test("Permanent.nonColorless", c), Match::Yes);
    c.colors = {"Red", "Blue"};
    EXPECT_EQ(test("Artifact.nonColorless+cmcLE3", c), Match::No); // not an artifact
}

TEST(ValidSelectorJ5d, KeywordNamesWithASpace)
{
    const CardFacts c = creature(1, 1, 1, {"First Strike", "Flying"});
    EXPECT_EQ(test("Creature.withFirst Strike", c), Match::Yes);
    EXPECT_EQ(test("Creature.withoutFirst Strike", c), Match::No);
    EXPECT_EQ(test("Creature.withDouble Strike", c), Match::No);
    EXPECT_EQ(test("Creature.withoutDouble Strike", c), Match::Yes);
    EXPECT_EQ(test("Creature.YouCtrl+withFirst Strike,Creature.withFlying", c), Match::Yes);
    EXPECT_EQ(ValidSelector::parse("Creature.withFirst Strike,Creature.withDouble Strike").keywordsRead(),
              (QStringList{"First Strike", "Double Strike"}));
    // Player and card-set tests that share the prefix are not keywords.
    for (const char *sel : {"Creature.withMostLife", "Creature.withSharedCardType"}) {
        EXPECT_FALSE(ValidSelector::parse(sel).isSupported()) << sel;
    }
    // Type cycling is a keyword (`K:TypeCycling:Basic:2`), like Cycling.
    EXPECT_TRUE(ValidSelector::parse("Land.withTypeCycling").isSupported());
}

TEST(ValidSelectorJ5d, DrawnThisTurnReadsTheTurnHistoryFact)
{
    CardFacts c = creature(1, 1, 1);
    c.ownerKnown = true;
    c.youOwn = true;
    EXPECT_EQ(test("Card.YouOwn+DrawnThisTurn", c), Match::Unknown);
    c.drawnKnown = true;
    EXPECT_EQ(test("Card.YouOwn+DrawnThisTurn", c), Match::No);
    c.drawnThisTurn = true;
    EXPECT_EQ(test("Card.YouOwn+DrawnThisTurn", c), Match::Yes);
    c.youOwn = false;
    EXPECT_EQ(test("Card.OppOwn+DrawnThisTurn", c), Match::Yes);
    EXPECT_EQ(test("Card.YouOwn+DrawnThisTurn", c), Match::No);
}

// `Spell` and `Any` as bases. Cards are made up.
namespace
{
/// Matches @p selector the way a link's ConditionPresent$ gate reads it.
Match gate(const QString &selector, const CardFacts &card)
{
    const ValidSelector s = ValidSelector::parse(selector, {.allowX = true});
    EXPECT_TRUE(s.isSupported()) << selector.toStdString();
    return s.matches(card);
}
} // namespace

TEST(ValidSelectorJ5e, SpellBaseIsReadByEveryCaller)
{
    // A cost modifier or static may judge a card that is still in hand, but `Spell` is still
    // meaningful there (Forge writes it for an instant or sorcery card away from the stack), so it parses everywhere.
    EXPECT_TRUE(ValidSelector::parse("Spell.Blue").isSupported());
    EXPECT_TRUE(ValidSelector::parse("Spell.Blue", {.allowX = true}).isSupported());
}

TEST(ValidSelectorJ5e, SpellBaseIsACardSpellOnTheStackNotAnAbilityToken)
{
    CardFacts spell = creature(2, 2, 3);
    spell.types = {"Legendary", "Creature"};
    spell.colorsKnown = true;
    spell.colors = {"Blue"};
    EXPECT_EQ(gate("Spell.Blue", spell), Match::No); // on the battlefield: not a spell
    spell.onStackZone = true;
    EXPECT_EQ(gate("Spell", spell), Match::Yes);
    EXPECT_EQ(gate("Spell.Blue", spell), Match::Yes);
    EXPECT_EQ(gate("Spell.Red", spell), Match::No);
    EXPECT_EQ(gate("Spell.Legendary", spell), Match::Yes);
    EXPECT_EQ(gate("Spell.Instant", spell), Match::No);
    EXPECT_EQ(gate("Spell.nonCreature", spell), Match::No);
    spell.abilityOnStack = true;
    EXPECT_EQ(gate("Spell", spell), Match::No);
    spell.abilityOnStack = false;
    spell.kickedKnown = true;
    spell.kicked = true;
    EXPECT_EQ(gate("Spell.kicked", spell), Match::Yes);
    spell.kicked = false;
    EXPECT_EQ(gate("Spell.kicked", spell), Match::No);
    CardFacts emblem;
    emblem.isEmblem = true;
    emblem.onStackZone = true;
    EXPECT_EQ(gate("Spell", emblem), Match::No);
}

TEST(ValidSelectorJ5e, AnyBaseMatchesEveryCard)
{
    CardFacts c = creature(1, 1, 1);
    EXPECT_EQ(test("Any", c), Match::Yes);
    c.onStackZone = true;
    EXPECT_EQ(test("Any", c), Match::Yes);
    CardFacts emblem;
    emblem.isEmblem = true;
    EXPECT_EQ(test("Any", emblem), Match::No);
    EXPECT_FALSE(ValidSelector::parse("Any.bogusWord").isSupported());
}

TEST(ValidSelectorJ5e, AnyTargetsWithNegatedTypeKeepPlayersAndFilterCards)
{
    const TargetSpec spec = TargetSpec::parse("Any.!Dinosaur");
    EXPECT_TRUE(spec.isSupported());
    EXPECT_EQ(spec.players, TargetSpec::Any);
    CardFacts dino = creature(3, 3, 3);
    dino.types = {"Creature", "Dinosaur"};
    EXPECT_EQ(spec.cards.matches(dino), Match::No);
    CardFacts cat = creature(1, 1, 1);
    cat.types = {"Creature", "Cat"};
    EXPECT_EQ(spec.cards.matches(cat), Match::Yes);
    CardFacts land;
    land.typesKnown = true;
    land.types = {"Land"};
    EXPECT_EQ(spec.cards.matches(land), Match::No); // not a creature, planeswalker or battle
    EXPECT_TRUE(TargetSpec::parse("Any.!EnchantedBy").isSupported());
    EXPECT_EQ(TargetSpec::parse("Any.!EnchantedBy").players, TargetSpec::Any);
}

TEST(ValidSelectorJ5e, AnyTargetsWithNegatedCommanderKeepPlayers)
{
    // A player is never a commander, so `!IsCommander` holds for one and the players stay.
    const TargetSpec spec = TargetSpec::parse("Any.!IsCommander");
    EXPECT_TRUE(spec.isSupported());
    EXPECT_EQ(spec.players, TargetSpec::Any);
    CardFacts c = creature(1, 1, 1);
    EXPECT_EQ(spec.cards.matches(c), Match::Unknown); // not known to be a commander or not
    c.commanderKnown = true;
    EXPECT_EQ(spec.cards.matches(c), Match::Yes);
    c.isCommander = true;
    EXPECT_EQ(spec.cards.matches(c), Match::No);
}

TEST(ValidSelectorJ5e, AnyTargetsWithACardOnlyPropertyStayManual)
{
    // `dealtDamageThisTurn` (damage the card dealt) is only a card's record, so keeping the players would
    // silently drop them.
    const TargetSpec spec = TargetSpec::parse("Any.dealtDamageThisTurn");
    EXPECT_FALSE(spec.isSupported());
    EXPECT_EQ(spec.unsupported, QStringList{"ValidTgts.Any.dealtDamageThisTurn"});
    EXPECT_FALSE(TargetSpec::parse("Any.bogus").isSupported());
}

// greatestPower: the card's power is the greatest among the board's creatures. The board read is filled by the
// server; a hand-built CardFacts carries it directly.
namespace
{
PowerExtremes extremesWith(int allMax, const QMap<int, int> &byController = {}, const QList<int> &unknown = {})
{
    PowerExtremes extremes;
    extremes.allKnown = true;
    extremes.allMax = allMax;
    for (auto it = byController.cbegin(); it != byController.cend(); ++it) {
        extremes.maxByController.insert(it.key(), it.value());
    }
    for (const int controller : unknown) {
        extremes.unknownControllers.insert(controller);
    }
    return extremes;
}
} // namespace

TEST(ValidSelectorGreatestPower, UnqualifiedComparesAgainstEveryCreatureAndTiesMatch)
{
    EXPECT_TRUE(ValidSelector::parse("Creature.greatestPower").isSupported());
    EXPECT_TRUE(ValidSelector::parse("Permanent.EnchantedBy+greatestPower").isSupported());
    EXPECT_TRUE(ValidSelector::parse("Creature.greatestPower+YouDontCtrl").isSupported());
    EXPECT_FALSE(ValidSelector::parse("Creature.greatestPowerControlledByBogus").isSupported());

    CardFacts biggest = creature(4, 4, 2);
    biggest.mutableBoardRead().powerExtremes = extremesWith(4);
    EXPECT_EQ(test("Creature.greatestPower", biggest), Match::Yes);
    // A tie for the greatest power matches too: only a strictly greater creature fails.
    biggest.mutableBoardRead().powerExtremes.maxByController.insert(2, 4);
    EXPECT_EQ(test("Creature.greatestPower", biggest), Match::Yes);
    CardFacts smaller = creature(3, 3, 2);
    smaller.mutableBoardRead().powerExtremes = biggest.mutableBoardRead().powerExtremes;
    EXPECT_EQ(test("Creature.greatestPower", smaller), Match::No);
    EXPECT_EQ(test("Creature.!greatestPower", smaller), Match::Yes);
    EXPECT_EQ(test("Creature.!greatestPower", biggest), Match::No);
    // YouCtrl is an ordinary property beside it: it narrows the card, not the compared set.
    EXPECT_EQ(test("Creature.greatestPower+YouDontCtrl", biggest), Match::Yes);
    biggest.youControl = true;
    EXPECT_EQ(test("Creature.greatestPower+YouDontCtrl", biggest), Match::No);
}

TEST(ValidSelectorGreatestPower, UnqualifiedIsUnknownWithoutAPowerOrABoard)
{
    CardFacts c = creature(4, 4, 2);
    EXPECT_EQ(test("Creature.greatestPower", c), Match::Unknown); // no board read
    c.mutableBoardRead().powerExtremes = extremesWith(4);
    EXPECT_EQ(test("Creature.greatestPower", c), Match::Yes);
    c.mutableBoardRead().powerExtremes.allKnown = false; // a creature's power might be greater
    EXPECT_EQ(test("Creature.greatestPower", c), Match::Unknown);
    EXPECT_EQ(test("Creature.!greatestPower", c), Match::Unknown); // negation keeps Unknown
    c.mutableBoardRead().powerExtremes = extremesWith(4);
    c.powerKnown = false;
    EXPECT_EQ(test("Creature.greatestPower", c), Match::Unknown);
}

TEST(ValidSelectorGreatestPower, ControlledByYouNeedsMembershipAndAReadableSet)
{
    EXPECT_TRUE(ValidSelector::parse("Creature.greatestPowerControlledByYou").isSupported());
    CardFacts mine = creature(4, 4, 2);
    mine.youControl = true;
    mine.controllerId = 1;
    mine.mutableBoardRead().powerExtremes = extremesWith(5, {{1, 4}});
    EXPECT_EQ(test("Creature.greatestPowerControlledByYou", mine), Match::Yes);
    mine.power = 3;
    EXPECT_EQ(test("Creature.greatestPowerControlledByYou", mine), Match::No);
    mine.power = 4;
    mine.youControl = false;
    EXPECT_EQ(test("Creature.greatestPowerControlledByYou", mine), Match::No); // not in the compared set
    mine.youControl = true;
    mine.mutableBoardRead().powerExtremes.unknownControllers.insert(1);
    EXPECT_EQ(test("Creature.greatestPowerControlledByYou", mine), Match::Unknown);
}

TEST(ValidSelectorGreatestPower, ControlledByTargetedAndRememberedNeedTheirPlayer)
{
    for (const char *sel :
         {"Creature.greatestPowerControlledByTargeted", "Creature.greatestPowerControlledByRemembered"}) {
        CardFacts c = creature(4, 4, 2);
        c.controllerId = 2;
        c.mutableBoardRead().powerExtremes = extremesWith(4, {{2, 4}});
        EXPECT_EQ(test(sel, c), Match::Unknown) << sel; // the effect's player is not known
    }
    CardFacts targeted = creature(4, 4, 2);
    targeted.controllerId = 2;
    targeted.mutableBoardRead().powerExtremes = extremesWith(4, {{2, 4}});
    targeted.targetPlayerKnown = true;
    EXPECT_EQ(test("Creature.greatestPowerControlledByTargeted", targeted), Match::No);
    targeted.controlledByTarget = true;
    EXPECT_EQ(test("Creature.greatestPowerControlledByTargeted", targeted), Match::Yes);

    CardFacts remembered = targeted;
    remembered.rememberedPlayerKnown = true;
    remembered.controlledByRememberedPlayer = true;
    EXPECT_EQ(test("Creature.greatestPowerControlledByRemembered", remembered), Match::Yes);
    remembered.mutableBoardRead().powerExtremes.unknownControllers.insert(2);
    EXPECT_EQ(test("Creature.greatestPowerControlledByRemembered", remembered), Match::Unknown);
}

TEST(ValidSelectorGreatestPower, ControlledByCardControllerReadsTheSource)
{
    EXPECT_TRUE(ValidSelector::parse("Creature.greatestPowerControlledByCardController").isSupported());
    CardFacts c = creature(4, 4, 2);
    c.controllerId = 2;
    c.mutableBoardRead().powerExtremes = extremesWith(4, {{2, 4}});
    EXPECT_EQ(test("Creature.greatestPowerControlledByCardController", c), Match::Unknown); // no source read
    c.sourceControllerId = 2;
    EXPECT_EQ(test("Creature.greatestPowerControlledByCardController", c), Match::Yes);
    c.sourceControllerId = 3;
    EXPECT_EQ(test("Creature.greatestPowerControlledByCardController", c), Match::No);
}

TEST(ValidSelectorH9a, AttackedAndBlockedThisCombat)
{
    EXPECT_TRUE(ValidSelector::parse("Creature.attackedThisCombat").isSupported());
    EXPECT_TRUE(ValidSelector::parse("Creature.blockedThisCombat").isSupported());
    CardFacts f;
    f.typesKnown = true;
    f.types = {"Creature"};
    f.attacking = true;
    EXPECT_EQ(ValidSelector::parse("Creature.attackedThisCombat").matches(f), Match::Yes);
    f.attacking = false;
    EXPECT_EQ(ValidSelector::parse("Creature.attackedThisCombat").matches(f), Match::No);
    EXPECT_EQ(ValidSelector::parse("Creature.blockedThisCombat").matches(f), Match::Unknown);
    f.blockingKnown = true;
    EXPECT_EQ(ValidSelector::parse("Creature.blockedThisCombat").matches(f), Match::No);
    f.blocking = true;
    EXPECT_EQ(ValidSelector::parse("Creature.blockedThisCombat").matches(f), Match::Yes);
}

// What a selector rules out before any facts of the card are known.
TEST(ValidSelectorSourceOnly, OnlySelectorsThatAlwaysAskForTheSourceNameItAlone)
{
    for (const char *text : {"Card.Self", "Card.ChosenModeTemur+Self", "Creature.StrictlySelf", "Card.EffectSource",
                             "Creature.Self+attacking,Artifact.Self"}) {
        const ValidSelector selector = ValidSelector::parse(text);
        EXPECT_TRUE(selector.namesOnlySource()) << text;
        EXPECT_EQ(selector.matches(CardFacts{}), Match::No) << text; // facts of a card that is not the source
    }
    for (const char *text :
         {"", "Card", "Creature.YouCtrl", "Card.Other", "Card.!Self", "Card.Self,Creature.YouCtrl"}) {
        EXPECT_FALSE(ValidSelector::parse(text).namesOnlySource()) << text;
    }
}

TEST(ValidSelectorSourceOnly, AnotherChosenModeRulesEveryCardOut)
{
    const ValidSelector temur = ValidSelector::parse("Card.ChosenModeTemur+Self");
    EXPECT_TRUE(temur.ruledOutByChosenMode(QString()));
    EXPECT_TRUE(temur.ruledOutByChosenMode("Jeskai"));
    EXPECT_FALSE(temur.ruledOutByChosenMode("Temur"));
    const ValidSelector either = ValidSelector::parse("Card.ChosenModeTemur,Card.ChosenModeJeskai");
    EXPECT_TRUE(either.ruledOutByChosenMode(QString()));
    EXPECT_FALSE(either.ruledOutByChosenMode("Jeskai"));
    for (const char *text : {"", "Card.Self", "Card.!ChosenModeTemur", "Card.ChosenModeTemur,Creature.YouCtrl"}) {
        EXPECT_FALSE(ValidSelector::parse(text).ruledOutByChosenMode(QString())) << text;
    }
}

// Each ValidSelectorParseOptions field opens one form and nothing opens it by default, so a caller that names the
// wrong field, or none, leaves the card manual.
TEST(ValidSelector, ParseOptionsMatchesBools)
{
    struct Case
    {
        const char *selector;
        ValidSelector::ParseOptions without;
        ValidSelector::ParseOptions with;
    };
    const Case cases[] = {
        {"Creature.powerGEX", {}, {.allowX = true}},
        {"Creature.powerLTY", {.allowX = true}, {.allowX = true, .allowY = true}},
        {"Creature.blockingSource", {}, {.allowCombatRefs = true}},
        {"Creature.cmcLEFoo",
         {.allowX = true, .allowY = true},
         {.allowX = true, .allowY = true, .allowNamedVar = true}},
        {"Creature.attacking Opponent", {}, {.allowAttackingRefs = true}},
    };
    for (const Case &c : cases) {
        EXPECT_FALSE(ValidSelector::parse(QString::fromLatin1(c.selector), c.without).isSupported()) << c.selector;
        EXPECT_TRUE(ValidSelector::parse(QString::fromLatin1(c.selector), c.with).isSupported()) << c.selector;
    }
    // `Activated` parses either way; only with the field does it mean the ability on the stack.
    CardFacts ability;
    ability.onStackZone = true;
    ability.abilityOnStack = true;
    ability.activatedAbilityOnStack = true;
    EXPECT_EQ(ValidSelector::parse(QStringLiteral("Activated")).matches(ability), Match::Unknown);
    EXPECT_EQ(ValidSelector::parse(QStringLiteral("Activated"), {.allowStackAbilityBase = true}).matches(ability),
              Match::Yes);
}
