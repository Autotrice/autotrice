#include <gtest/gtest.h>
#include <libcockatrice/rules/valid_selector.h>
#include <memory>
#include <set>
#include <thread>
#include <vector>

using namespace rules;

// ValidSelector parses the selectors nested inside its properties (`DamagedBy <sel>`, `EnchantedBy <sel>`) once, when
// the outer selector is parsed. These tests pin that a parsed selector answers like the text says, for a mix of
// property kinds, and that one parsed selector answers the same on every card it is asked about.
namespace
{
CardFacts creature(int power, int cmc)
{
    CardFacts f;
    f.typesKnown = true;
    f.types = {"Creature"};
    f.powerKnown = true;
    f.power = power;
    f.toughness = 2;
    f.cmcKnown = true;
    f.cmc = cmc;
    f.keywordsKnown = true;
    f.tokenKnown = true;
    return f;
}
} // namespace

TEST(ValidSelectorPrecompile, PropertyMixAnswersLikeTheText)
{
    CardFacts c = creature(3, 4);
    c.countersKnown = true;
    c.counters.insert(QStringLiteral("LORE"), 1);
    c.rememberedPlayerKnown = true;
    c.controlledByRememberedPlayer = true;

    const struct
    {
        const char *text;
        Match expected;
    } cases[] = {
        {"Creature.powerGE3+cmcLE4", Match::Yes},
        {"Creature.powerGE4", Match::No},
        {"Creature.cmcGE5,Creature.powerLE3", Match::Yes},
        {"Creature.HasCounters", Match::Yes},
        {"Creature.!HasCounters", Match::No},
        {"Creature.nonCreature", Match::No},
        {"Creature.!Dinosaur+powerGE1", Match::Yes},
        {"Creature.RememberedPlayerCtrl", Match::Yes},
    };
    for (const auto &k : cases) {
        const ValidSelector s = ValidSelector::parse(QString::fromLatin1(k.text));
        ASSERT_TRUE(s.isSupported()) << k.text;
        EXPECT_EQ(s.matches(c), k.expected) << k.text;
        EXPECT_EQ(s.matches(c), k.expected) << k.text; // asked again: same answer
    }
}

TEST(ValidSelectorPrecompile, NestedSelectorsAnswerForEveryCard)
{
    const ValidSelector enchanted = ValidSelector::parse("Creature.EnchantedBy Aura.cmcGE2");
    const ValidSelector damaged = ValidSelector::parse("Creature.DamagedBy Creature.powerGE3");
    ASSERT_TRUE(enchanted.isSupported());
    ASSERT_TRUE(damaged.isSupported());

    const auto aura = [](int cmc) {
        auto a = std::make_shared<CardFacts>();
        a->typesKnown = true;
        a->types = {"Enchantment", "Aura"};
        a->cmcKnown = true;
        a->cmc = cmc;
        return a;
    };
    CardFacts cheap = creature(1, 1);
    cheap.attachedCardsKnown = true;
    cheap.mutableCold().attachedCardFacts = {aura(1)};
    CardFacts dear = creature(1, 1);
    dear.attachedCardsKnown = true;
    dear.mutableCold().attachedCardFacts = {aura(3)};
    for (int round = 0; round < 3; ++round) {
        EXPECT_EQ(enchanted.matches(cheap), Match::No);
        EXPECT_EQ(enchanted.matches(dear), Match::Yes);
    }

    CardFacts hurt = creature(1, 1);
    hurt.damagedByKnown = true;
    hurt.mutableCold().damagedBySources = {std::make_shared<CardFacts>(creature(4, 1))};
    CardFacts scratched = creature(1, 1);
    scratched.damagedByKnown = true;
    scratched.mutableCold().damagedBySources = {std::make_shared<CardFacts>(creature(2, 1))};
    for (int round = 0; round < 3; ++round) {
        EXPECT_EQ(damaged.matches(hurt), Match::Yes);
        EXPECT_EQ(damaged.matches(scratched), Match::No);
    }
}

namespace
{
std::shared_ptr<CardFacts> shared(CardFacts f)
{
    return std::make_shared<CardFacts>(std::move(f));
}

/// A spread of cards: facts with every nested reader answered, facts with none answered, and in-between ones, so
/// Yes, No and Unknown all show up on the nested paths.
QList<CardFacts> cardSpread()
{
    QList<CardFacts> out;
    for (const int power : {1, 4}) {
        for (const bool answered : {false, true}) {
            CardFacts c = creature(power, power + 1);
            c.name = QStringLiteral("Grizzly Bears");
            c.toughness = power;
            if (answered) {
                c.stackTargetsKnown = true;
                c.mutableCold().targetCardFacts = {shared(creature(power, 1))};
                c.attachedKnown = true;
                c.attached = true;
                c.mutableCold().attachedToFacts = shared(creature(power, 1));
                c.attachedCardsKnown = true;
                c.mutableCold().attachedCardFacts = {shared(creature(power, 3))};
                c.damagedByKnown = true;
                c.mutableCold().damagedBySources = {shared(creature(power, 1))};
                c.controllerDamagersKnown = true;
                c.mutableCold().controllerDamagers = {creature(power, 1), creature(power + 1, 1)};
                c.sourceChosenKnown = true;
                c.mutableCold().sourceChosenType = QStringLiteral("Elf");
                c.nameKnown = true;
                CardFacts::CardSetRef setRef;
                setRef.names.known = true;
                if (power >= 4) {
                    setRef.names.names = {QStringLiteral("Grizzly Bears")};
                }
                c.mutableCold().selectorRefs.insert(QStringLiteral("Valid Creature.powerGE3"), setRef);
            }
            out.append(c);
        }
    }
    CardFacts other = creature(2, 2);
    other.name = QStringLiteral("Llanowar Elves");
    other.nameKnown = true;
    other.attachedKnown = true; // attached to nothing
    out.append(other);
    return out;
}
} // namespace

// The precompiled path (nested selectors parsed once with the outer selector) must answer exactly as the path that
// parses each nested selector's text on every match.
TEST(ValidSelectorPrecompile, PrecompiledPathMatchesTheUnprecompiledPath)
{
    // {selector, the nested text matching looks up ("" when the selector holds no nested selector), negated nested
    // form}
    const struct
    {
        const char *text;
        const char *key;
        bool negatedNested;
    } forms[] = {
        {"Card.IsTargeting Creature.powerGE3", "Creature.powerGE3", false},
        {"Card.!IsTargeting Creature.powerGE3", "Creature.powerGE3", true},
        {"Creature.AttachedTo Creature.powerGE3", "Creature.powerGE3", false},
        {"Creature.!AttachedTo Creature.powerGE3", "Creature.powerGE3", true},
        {"Creature.EnchantedBy Aura.cmcGE2", "Aura.cmcGE2", false},
        {"Creature.!EnchantedBy Aura.cmcGE2", "Aura.cmcGE2", true},
        {"Creature.DamagedBy Creature.powerGE3", "Creature.powerGE3", false},
        {"Creature.!DamagedBy Creature.powerGE3", "Creature.powerGE3", true},
        {"Creature.ControlledBy Player.wasDealtCombatDamageThisTurnBy Creature.powerGE2 GE2", "Creature.powerGE2",
         false},
        {"Creature.!ControlledBy Player.wasDealtCombatDamageThisTurnBy Creature.powerGE2 GE1", "Creature.powerGE2",
         true},
        {"Creature.toughnessGE2", "", false},
        {"Creature.powerLEX", "", false},
        {"Creature.cmcLEY", "", false},
        {"Creature.ChosenType", "", false},
        {"Creature.IsNotChosenType", "", false},
        {"Creature.namedGrizzly Bears", "", false},
        {"Creature.!namedGrizzly Bears", "", false},
        {"Creature.sharesNameWith Valid Creature.powerGE3", "Creature.powerGE3", false},
        {"Creature.!sharesNameWith Valid Creature.powerGE3", "Creature.powerGE3", true},
    };
    const QList<CardFacts> cards = cardSpread();
    const CardFacts unanswered = creature(2, 2); // no nested reader answered
    std::set<Match> seen;
    for (const auto &form : forms) {
        ValidSelector pre = ValidSelector::parse(QString::fromLatin1(form.text),
                                                 {.allowX = true, .allowY = true, .allowNamedVar = true});
        ASSERT_TRUE(pre.isSupported()) << form.text;
        // A lookup miss would fall back to parsing and still answer the same, so pin the key itself.
        const QStringList compiled = pre.precompiledNestedTexts();
        if (*form.key) {
            EXPECT_TRUE(compiled.contains(QString::fromLatin1(form.key)))
                << form.text << ": " << compiled.join('|').toStdString();
        } else {
            EXPECT_TRUE(compiled.isEmpty()) << form.text;
        }
        ValidSelector plain = pre.withoutPrecompiledNested();
        EXPECT_TRUE(plain.precompiledNestedTexts().isEmpty()) << form.text;
        pre.bindX(3);
        plain.bindX(3);
        if (form.negatedNested) {
            EXPECT_EQ(pre.matches(unanswered), Match::Unknown) << form.text;
        }
        for (const CardFacts &card : cards) {
            const Match expected = plain.matches(card);
            seen.insert(expected);
            EXPECT_EQ(pre.matches(card), expected) << form.text;
        }
    }
    EXPECT_TRUE(seen.count(Match::Yes) && seen.count(Match::No) && seen.count(Match::Unknown));
}

TEST(ValidSelectorPrecompile, CompiledPropEdgeCasesAndMetadata)
{
    // Positive ControlledBy TriggeredDefendingPlayer does not fall back to defenderKnown/defenderCtrl,
    // while negated !ControlledBy TriggeredDefendingPlayer does.
    CardFacts def;
    def.typesKnown = true;
    def.types = {"Creature"};
    def.triggeredDefenderKnown = false;
    def.defenderKnown = true;
    def.defenderCtrl = true;
    EXPECT_EQ(ValidSelector::parse("Creature.ControlledBy TriggeredDefendingPlayer").matches(def), Match::Unknown);
    EXPECT_EQ(ValidSelector::parse("Creature.DefendingPlayerCtrl").matches(def), Match::Unknown);
    EXPECT_EQ(ValidSelector::parse("Creature.!ControlledBy TriggeredDefendingPlayer").matches(def), Match::No);
    EXPECT_EQ(ValidSelector::parse("Creature.!DefendingPlayerCtrl").matches(def), Match::No);

    // keywordsRead() excludes leading-bang negations but keeps with*/without*.
    const ValidSelector kwSel = ValidSelector::parse("Creature.withFlying+withoutHaste+!withTrample+!withoutReach");
    EXPECT_EQ(kwSel.keywordsRead(), (QStringList{QStringLiteral("Flying"), QStringLiteral("Haste")}));

    // shareValidRefs() includes single-negated Valid refs and preserves the full ref text.
    const ValidSelector shSel = ValidSelector::parse(
        "Creature.sharesNameWith Valid Creature.powerGE3,Creature.!sharesColorWith ValidExile Artifact.YouCtrl");
    EXPECT_EQ(shSel.shareValidRefs(),
              (QStringList{QStringLiteral("Valid Creature.powerGE3"), QStringLiteral("ValidExile Artifact.YouCtrl")}));

    // requiredWords(), namesOnlySource(), and ruledOutByChosenMode().
    const ValidSelector reqSel = ValidSelector::parse("Creature.YouCtrl+nonToken,Creature.YouCtrl+!tapped");
    EXPECT_EQ(reqSel.requiredWords(), (QStringList{QStringLiteral("Creature"), QStringLiteral("YouCtrl")}));
    EXPECT_TRUE(ValidSelector::parse("Card.Self,Creature.EffectSource").namesOnlySource());
    EXPECT_FALSE(ValidSelector::parse("Card.!Self").namesOnlySource());
    EXPECT_TRUE(ValidSelector::parse("Card.ChosenModeTemur,Card.ChosenModeJeskai").ruledOutByChosenMode("Abzan"));
    EXPECT_FALSE(ValidSelector::parse("Card.ChosenModeTemur").ruledOutByChosenMode("Temur"));
    EXPECT_FALSE(ValidSelector::parse("Card.!ChosenModeTemur").ruledOutByChosenMode("Abzan"));

    // Numeric, color-source, counter, and modulo properties.
    CardFacts rich = creature(3, 4);
    rich.colorsKnown = true;
    rich.colors = {"Red"};
    rich.basePowerKnown = true;
    rich.basePower = 2;
    rich.baseToughness = 2;
    rich.chosenEvenOdd = true;
    rich.countersKnown = true;
    rich.counters.insert(QStringLiteral("CHARGE"), 3);
    rich.xValue = 5;
    EXPECT_EQ(ValidSelector::parse("Card.RedSource").matches(rich), Match::Yes);
    EXPECT_EQ(ValidSelector::parse("Card.ColorlessSource").matches(rich), Match::No);
    EXPECT_EQ(ValidSelector::parse("Creature.totalPT_EQX", {.allowX = true}).matches(rich), Match::Yes);
    EXPECT_EQ(ValidSelector::parse("Card.cmcM20").matches(rich), Match::Yes);
    EXPECT_EQ(ValidSelector::parse("Card.cmcM21").matches(rich), Match::No);
    EXPECT_EQ(ValidSelector::parse("Card.cmcChosenEvenOdd").matches(rich), Match::Yes);
    EXPECT_EQ(ValidSelector::parse("Creature.powerGTbasePower").matches(rich), Match::Yes);
    EXPECT_EQ(ValidSelector::parse("Card.numTypesGE1").matches(rich), Match::Yes);
    EXPECT_EQ(ValidSelector::parse("Card.numColorsEQ1").matches(rich), Match::Yes);
    EXPECT_EQ(ValidSelector::parse("Card.counters_GEX_CHARGE", {.allowX = true}).matches(rich), Match::No);
    rich.xValue = 3;
    EXPECT_EQ(ValidSelector::parse("Card.counters_GEX_CHARGE", {.allowX = true}).matches(rich), Match::Yes);

    // boardReadMissCount() must still increment when an earlier property in the term returns Match::No.
    CardFacts land;
    land.typesKnown = true;
    land.types = {"Land"};
    land.powerKnown = true;
    land.power = 0;
    const quint64 beforeMiss = boardReadMissCount();
    EXPECT_EQ(ValidSelector::parse("Creature.greatestPower").matches(land), Match::No);
    EXPECT_EQ(boardReadMissCount(), beforeMiss + 1);

    // Extra nested-selector forms remain identical with and without precompiled nested selectors.
    const ValidSelector attachSel = ValidSelector::parse("Card.AttachedTo Player.EnchantedBy");
    EXPECT_TRUE(attachSel.precompiledNestedTexts().isEmpty());
    const ValidSelector blockSel =
        ValidSelector::parse("Creature.blockingValid Creature.Goblin", {.allowCombatRefs = true});
    EXPECT_TRUE(blockSel.precompiledNestedTexts().contains(QStringLiteral("Creature.Goblin")));
    CardFacts blocker = creature(2, 2);
    blocker.blockPartnersKnown = true;
    CardFacts goblin = creature(1, 1);
    goblin.types.append(QStringLiteral("Goblin"));
    blocker.mutableCold().blockingNow = {shared(goblin)};
    EXPECT_EQ(blockSel.matches(blocker), Match::Yes);
    EXPECT_EQ(blockSel.withoutPrecompiledNested().matches(blocker), Match::Yes);
}

TEST(ValidSelectorPrecompile, CopySafetyAndConcurrentMatches)
{
    ValidSelector original = ValidSelector::parse("Creature.powerLEX+EnchantedBy Aura.cmcGE2", {.allowX = true});
    ValidSelector stripped = original.withoutPrecompiledNested();
    original.bindX(3);
    stripped.bindX(1);

    // Mutating stripped/bound copies must not affect the original.
    EXPECT_EQ(original.precompiledNestedTexts(), (QStringList{QStringLiteral("Aura.cmcGE2")}));
    EXPECT_TRUE(stripped.precompiledNestedTexts().isEmpty());

    CardFacts card = creature(2, 2);
    card.attachedCardsKnown = true;
    auto aura = std::make_shared<CardFacts>();
    aura->typesKnown = true;
    aura->types = {"Enchantment", "Aura"};
    aura->cmcKnown = true;
    aura->cmc = 3;
    card.mutableCold().attachedCardFacts = {aura};

    EXPECT_EQ(original.matches(card), Match::Yes);
    EXPECT_EQ(stripped.matches(card), Match::No);

    // Concurrent const matches() across threads must agree cleanly.
    std::vector<std::thread> threads;
    std::vector<bool> ok(4, false);
    for (size_t i = 0; i < ok.size(); ++i) {
        threads.emplace_back([&original, &stripped, &card, &ok, i]() {
            bool allGood = true;
            for (int r = 0; r < 200; ++r) {
                allGood = allGood && original.matches(card) == Match::Yes && stripped.matches(card) == Match::No;
            }
            ok[i] = allGood;
        });
    }
    for (std::thread &t : threads) {
        t.join();
    }
    for (bool result : ok) {
        EXPECT_TRUE(result);
    }
}

TEST(ValidSelectorPrecompile, ColdSplitSemanticsAndCopySafety)
{
    static_assert(sizeof(CardFacts) <= 512, "CardFacts must stay compact");
    CardFacts empty;
    EXPECT_FALSE(static_cast<bool>(empty.cold));
    EXPECT_FALSE(static_cast<bool>(empty.boardContext));
    EXPECT_FALSE(static_cast<bool>(empty.boardRead));

    // Reading cold/boardContext/boardData on a default CardFacts must not allocate.
    EXPECT_TRUE(empty.coldData().sourceChosenType.isEmpty());
    EXPECT_TRUE(empty.boardContextData().sourceNameRef.names.isEmpty());
    EXPECT_FALSE(empty.boardData().powerExtremes.allKnown);
    EXPECT_FALSE(static_cast<bool>(empty.cold));
    EXPECT_FALSE(static_cast<bool>(empty.boardContext));
    EXPECT_FALSE(static_cast<bool>(empty.boardRead));

    // A default-constructed cold tail or board read must still compare equal to a null handle, and two separate
    // BoardReadFacts allocations with the same values must compare equal (undo/redo snapshot fidelity).
    CardFacts materialized;
    (void)materialized.mutableCold();
    (void)materialized.mutableBoardContext();
    (void)materialized.mutableBoardRead();
    EXPECT_TRUE(static_cast<bool>(materialized.cold));
    EXPECT_TRUE(static_cast<bool>(materialized.boardContext));
    EXPECT_TRUE(static_cast<bool>(materialized.boardRead));
    EXPECT_EQ(empty, materialized);

    CardFacts brA = creature(2, 2);
    CardFacts brB = creature(2, 2);
    brA.mutableBoardRead().powerExtremes.allKnown = true;
    brA.mutableBoardRead().powerExtremes.allMax = 4;
    brB.mutableBoardRead().powerExtremes.allKnown = true;
    brB.mutableBoardRead().powerExtremes.allMax = 4;
    EXPECT_NE(brA.boardRead.get(), brB.boardRead.get());
    EXPECT_EQ(brA, brB);

    // Copy shares cold tail; mutating the copy COW-detaches without disturbing the original.
    CardFacts original = creature(2, 2);
    original.sourceChosenKnown = true;
    original.mutableCold().sourceChosenType = QStringLiteral("Elf");
    original.mutableBoardContext().sourceNameRef.known = true;
    original.mutableBoardContext().sourceNameRef.names = {QStringLiteral("Llanowar Elves")};
    original.mutableBoardRead().powerExtremes.allKnown = true;
    original.mutableBoardRead().powerExtremes.allMax = 2;

    CardFacts copy = original;
    EXPECT_EQ(&copy.coldData(), &original.coldData());
    EXPECT_EQ(&copy.boardContextData(), &original.boardContextData());
    EXPECT_EQ(copy.boardRead.get(), original.boardRead.get());

    copy.mutableCold().sourceChosenType = QStringLiteral("Goblin");
    copy.mutableBoardContext().sourceNameRef.names = {QStringLiteral("Goblin Guide")};
    copy.mutableBoardRead().powerExtremes.allMax = 5;
    EXPECT_EQ(original.coldData().sourceChosenType, QStringLiteral("Elf"));
    EXPECT_EQ(copy.coldData().sourceChosenType, QStringLiteral("Goblin"));
    EXPECT_EQ(original.boardContextData().sourceNameRef.names, (QStringList{QStringLiteral("Llanowar Elves")}));
    EXPECT_EQ(copy.boardContextData().sourceNameRef.names, (QStringList{QStringLiteral("Goblin Guide")}));
    EXPECT_EQ(original.boardData().powerExtremes.allMax, 2);
    EXPECT_EQ(copy.boardData().powerExtremes.allMax, 5);
    EXPECT_NE(original, copy);
}
