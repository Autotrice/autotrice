// T5b-REPL-MANA: the ProduceMana `ReplaceMana` reader (ReplaceMana/ReplaceType/ReplaceColor/ReplaceAmount/ReplaceOnly,
// ValidCard/ValidSA filters) and the LoseMana `ReplaceMana` leftovers (`ReplacementResult$ Replaced`). Scripts are
// made-up cards except where a real line and body are quoted.

#include <gtest/gtest.h>
#include <libcockatrice/rules/effects/effect_static.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
ReplacementSpec parseLine(const QString &line, const QMap<QString, QString> &svars = {})
{
    CardFace f;
    f.replacements.append(ScriptAbility::parse(line));
    for (auto it = svars.cbegin(); it != svars.cend(); ++it) {
        f.svars.insert(it.key(), it.value());
    }
    return ReplacementSpec::parse(f, f.replacements[0]);
}
} // namespace

TEST(T5ReplMana, TypeBodiesAreRead)
{
    // Contamination: "If a land is tapped for mana, it produces {B} instead of any other type and amount."
    const ReplacementSpec b =
        parseLine("Event$ ProduceMana | ActiveZones$ Battlefield | ValidCard$ Land | ReplaceWith$ ProduceB",
                  {{"ProduceB", "DB$ ReplaceMana | ReplaceMana$ B"}});
    EXPECT_EQ(b.kind, ReplacementSpec::ManaProduceLine);
    EXPECT_TRUE(b.isApplied());
    EXPECT_TRUE(b.events & ReplacementSpec::ManaEvent);
    EXPECT_TRUE(b.manaProduce().present);
    EXPECT_TRUE(b.manaProduce().hasValidCard);
    EXPECT_TRUE(b.manaProduce().validCard.isSupported());
    EXPECT_TRUE(b.manaProduce().bodyRead);
    EXPECT_EQ(b.manaProduce().type, 2); // WUBRGC
    EXPECT_FALSE(b.manaProduce().unreadable);
    EXPECT_TRUE(b.manaProduce().replacesMana());
    EXPECT_TRUE(b.manaProduce().singleMana) << "a type and an amount: one mana";

    // Ritual of Subdual: ReplaceType$ C.
    const ReplacementSpec c = parseLine("Event$ ProduceMana | ActiveZones$ Battlefield | ValidCard$ Land | "
                                        "ReplaceWith$ ProduceC",
                                        {{"ProduceC", "DB$ ReplaceMana | ReplaceType$ C"}});
    EXPECT_EQ(c.kind, ReplacementSpec::ManaProduceLine);
    EXPECT_EQ(c.manaProduce().type, 5);
    EXPECT_FALSE(c.manaProduce().singleMana) << "only a type: the amount stays";

    // A colour name is read like its letter.
    EXPECT_EQ(
        parseLine("Event$ ProduceMana | ReplaceWith$ ProduceW", {{"ProduceW", "DB$ ReplaceMana | ReplaceType$ White"}})
            .manaProduce()
            .type,
        0);
}

TEST(T5ReplMana, ColorBodiesAndOnlyFiltersAreRead)
{
    // False Dawn: "Spells and abilities you control that would add colored mana add that much white mana instead."
    const ReplacementSpec white =
        parseLine("Event$ ProduceMana | ValidSA$ SpellAbility.YouCtrl | ReplaceWith$ ProduceW",
                  {{"ProduceW", "DB$ ReplaceMana | ReplaceColor$ White"}});
    EXPECT_EQ(white.kind, ReplacementSpec::ManaProduceLine);
    EXPECT_TRUE(white.manaProduce().controllerOnly);
    EXPECT_FALSE(white.manaProduce().spellOnly);
    EXPECT_EQ(white.manaProduce().color, 0);

    // Quarum Trench Gnomes: "it produces colorless mana instead of white mana."
    const ReplacementSpec gnomes =
        parseLine("Event$ ProduceMana | ValidCard$ Card.IsRemembered | ReplaceWith$ QuarumProduce",
                  {{"QuarumProduce", "DB$ ReplaceMana | ReplaceColor$ C | ReplaceOnly$ W"}});
    EXPECT_EQ(gnomes.kind, ReplacementSpec::ManaProduceLine);
    EXPECT_EQ(gnomes.manaProduce().color, 5);
    EXPECT_EQ(gnomes.manaProduce().only, 0);
}

TEST(T5ReplMana, AmountBodiesAreRead)
{
    // Mana Reflection: "If you tap a permanent for mana, it produces twice as much of that mana instead."
    const ReplacementSpec twice =
        parseLine("Event$ ProduceMana | ActiveZones$ Battlefield | ValidActivator$ You | ValidCard$ Permanent | "
                  "ReplaceWith$ ProduceTwice",
                  {{"ProduceTwice", "DB$ ReplaceMana | ReplaceAmount$ 2"}});
    EXPECT_EQ(twice.kind, ReplacementSpec::ManaProduceLine);
    EXPECT_EQ(twice.manaProduce().amountMultiplier, 2);
    EXPECT_EQ(twice.manaProduce().activator, ReplacementSpec::ManaProduce::You);

    // Nyxbloom Ancient: three times.
    EXPECT_EQ(parseLine("Event$ ProduceMana | ReplaceWith$ ProduceThrice",
                        {{"ProduceThrice", "DB$ ReplaceMana | ReplaceAmount$ 3"}})
                  .manaProduce()
                  .amountMultiplier,
              3);
    // A multiplier of zero or an unreadable one is not applied.
    EXPECT_EQ(parseLine("Event$ ProduceMana | ReplaceWith$ Bad", {{"Bad", "DB$ ReplaceMana | ReplaceAmount$ 0"}}).kind,
              ReplacementSpec::Unsupported);
    EXPECT_EQ(parseLine("Event$ ProduceMana | ReplaceWith$ Bad", {{"Bad", "DB$ ReplaceMana | ReplaceAmount$ X"}}).kind,
              ReplacementSpec::Unsupported);
}

TEST(T5ReplMana, ChoiceBodies)
{
    // Mirri / Pulse of Llanowar: "produces mana of a color of your choice": the tap asks which colour.
    const ReplacementSpec any =
        parseLine("Event$ ProduceMana | ValidCard$ Land.Basic+YouCtrl | ReplaceWith$ ProduceAny",
                  {{"ProduceAny", "DB$ ReplaceMana | ReplaceType$ Any"}});
    EXPECT_EQ(any.kind, ReplacementSpec::ManaProduceLine);
    EXPECT_TRUE(any.manaProduce().chooseAny);
    EXPECT_TRUE(any.manaProduce().replacesMana());

    // Harvest Mage: ReplaceMana$ Any makes a single mana; Pulse's ReplaceType$ Any keeps the amount.
    const ReplacementSpec one = parseLine("Event$ ProduceMana | ValidCard$ Land | ReplaceWith$ ProduceOne",
                                          {{"ProduceOne", "DB$ ReplaceMana | ReplaceMana$ Any"}});
    EXPECT_TRUE(one.manaProduce().singleMana);
    EXPECT_FALSE(any.manaProduce().singleMana);

    // Mirri (a Vanguard card, ActiveZones$ Command): the server scans no Vanguard cards, so the line stays unread.
    EXPECT_EQ(parseLine("Event$ ProduceMana | ActiveZones$ Command | ValidCard$ Land.Basic+YouCtrl | "
                        "ReplaceWith$ ProduceAny",
                        {{"ProduceAny", "DB$ ReplaceMana | ReplaceType$ Any"}})
                  .kind,
              ReplacementSpec::Unsupported);

    // Harvest Mage: the same ActiveZones$ Command line, named by an AB$ Effect's ReplacementEffects$, is read.
    {
        CardFace f;
        f.abilities.append(ScriptAbility::parse("AB$ Effect | Cost$ T | ReplacementEffects$ Harvest"));
        f.svars.insert("Harvest",
                       "Event$ ProduceMana | ActiveZones$ Command | ValidCard$ Land | ReplaceWith$ ProduceOne");
        f.svars.insert("ProduceOne", "DB$ ReplaceMana | ReplaceMana$ Any");
        f.replacements.append(ScriptAbility::parse(f.svars.value("Harvest")));
        const ReplacementSpec mage = ReplacementSpec::parse(f, f.replacements[0]);
        EXPECT_EQ(mage.kind, ReplacementSpec::ManaProduceLine);
        EXPECT_TRUE(mage.manaProduce().replacesMana());
    }

    // The same Effect, read the way the support audit and the resolver read it (EffectStaticSpec::parse).
    {
        const QMap<QString, QString> svars = {
            {"HarvestReplacement",
             "Event$ ProduceMana | ActiveZones$ Command | ValidActivator$ You | ValidCard$ Land | "
             "ReplaceWith$ HarvestProduce"},
            {"HarvestProduce", "DB$ ReplaceMana | ReplaceMana$ Any"}};
        const ScriptAbility link = ScriptAbility::parse(
            "AB$ Effect | Cost$ G T Discard<1/Card> | ReplacementEffects$ HarvestReplacement | AILogic$ Never | "
            "Stackable$ False");
        EXPECT_TRUE(EffectStaticSpec::parse(link, svars).supported());
    }

    // Hall of Gemstone (a chosen colour the server does not keep): ReplaceColor$ Chosen.
    EXPECT_EQ(parseLine("Event$ ProduceMana | ValidCard$ Land | ReplaceWith$ ProduceChosen",
                        {{"ProduceChosen", "DB$ ReplaceMana | ReplaceColor$ Chosen"}})
                  .kind,
              ReplacementSpec::Unsupported);

    // A body that is not a ReplaceMana, or no body at all, is unreadable.
    EXPECT_EQ(parseLine("Event$ ProduceMana | ReplaceWith$ Other", {{"Other", "DB$ Mana | Produced$ G"}}).kind,
              ReplacementSpec::Unsupported);
    EXPECT_EQ(parseLine("Event$ ProduceMana | ReplaceWith$ Missing").kind, ReplacementSpec::Unsupported);
}

TEST(T5ReplMana, LineFiltersAreRead)
{
    const QString body = "DB$ ReplaceMana | ReplaceType$ B";
    const ReplacementSpec activators =
        parseLine("Event$ ProduceMana | ValidActivator$ Opponent | ReplaceWith$ X", {{"X", body}});
    EXPECT_EQ(activators.manaProduce().activator, ReplacementSpec::ManaProduce::Opponent);
    EXPECT_EQ(parseLine("Event$ ProduceMana | ValidActivator$ Player | ReplaceWith$ X", {{"X", body}})
                  .manaProduce()
                  .activator,
              ReplacementSpec::ManaProduce::AnyActivator);
    EXPECT_EQ(parseLine("Event$ ProduceMana | ValidActivator$ Strange | ReplaceWith$ X", {{"X", body}})
                  .manaProduce()
                  .activator,
              ReplacementSpec::ManaProduce::Other);

    const ReplacementSpec big = parseLine("Event$ ProduceMana | ManaAmount$ GE2 | ReplaceWith$ X", {{"X", body}});
    EXPECT_TRUE(big.manaProduce().hasAmount);
    EXPECT_EQ(big.manaProduce().amount.op, ConditionCompare::GE);
    EXPECT_EQ(big.manaProduce().amount.value, 2);

    EXPECT_TRUE(
        parseLine("Event$ ProduceMana | ValidSA$ Spell | ReplaceWith$ X", {{"X", body}}).manaProduce().spellOnly);
    EXPECT_TRUE(parseLine("Event$ ProduceMana | ValidSA$ Spell.Creature | ReplaceWith$ X", {{"X", body}})
                    .manaProduce()
                    .spellOnly);
    const ReplacementSpec unreadable =
        parseLine("Event$ ProduceMana | ValidSA$ Activated.YouCtrl | ReplaceWith$ X", {{"X", body}});
    EXPECT_TRUE(unreadable.manaProduce().saUnreadable);
    EXPECT_FALSE(unreadable.manaProduce().spellOnly);
}

TEST(T5ReplMana, SecondaryAndZonesDoNotMakeALineUnreadable)
{
    // Naked Singularity: Secondary$ True on every line.
    const ReplacementSpec secondary =
        parseLine("Event$ ProduceMana | ActiveZones$ Battlefield | ValidCard$ Plains | ReplaceWith$ ProduceR | "
                  "Secondary$ True",
                  {{"ProduceR", "DB$ ReplaceMana | ReplaceType$ R"}});
    EXPECT_EQ(secondary.kind, ReplacementSpec::ManaProduceLine);
    EXPECT_FALSE(secondary.manaProduce().unreadable);
    EXPECT_EQ(secondary.manaProduce().activeZones, QStringList{QStringLiteral("Battlefield")});

    // A parameter the server does not read keeps it manual.
    EXPECT_EQ(
        parseLine("Event$ ProduceMana | Mystery$ 1 | ReplaceWith$ X", {{"X", "DB$ ReplaceMana | ReplaceType$ B"}}).kind,
        ReplacementSpec::Unsupported);
}

TEST(T5ReplMana, LoseManaReadsReplacementResult)
{
    // Horizon Stone: "If you would lose unspent mana, that mana becomes colorless instead."
    const ReplacementSpec stone =
        parseLine("Event$ LoseMana | ValidPlayer$ You | ReplacementResult$ Replaced | ReplaceWith$ ConvertMana | "
                  "ActiveZones$ Battlefield",
                  {{"ConvertMana", "DB$ ReplaceMana | ReplaceType$ C"}});
    EXPECT_EQ(stone.kind, ReplacementSpec::LoseManaConvertLine);
    EXPECT_TRUE(stone.isApplied());
    EXPECT_TRUE(stone.events & ReplacementSpec::LoseManaEvent);
    EXPECT_TRUE(stone.loseManaConvert().present);
    EXPECT_EQ(stone.loseManaConvert().type, 5);
    EXPECT_FALSE(stone.loseManaConvert().anyPlayer);

    // ValidPlayer$ Player covers every pool; a colour name is read.
    const ReplacementSpec all = parseLine("Event$ LoseMana | ValidPlayer$ Player | ReplacementResult$ Replaced | "
                                          "ReplaceWith$ ConvertMana",
                                          {{"ConvertMana", "DB$ ReplaceMana | ReplaceType$ Red"}});
    EXPECT_EQ(all.kind, ReplacementSpec::LoseManaConvertLine);
    EXPECT_EQ(all.loseManaConvert().type, 3);
    EXPECT_TRUE(all.loseManaConvert().anyPlayer);

    // Another ValidPlayer$ is not read, and a body with more than a type is not this shape.
    EXPECT_EQ(parseLine("Event$ LoseMana | ValidPlayer$ Opponent | ReplaceWith$ ConvertMana",
                        {{"ConvertMana", "DB$ ReplaceMana | ReplaceType$ C"}})
                  .kind,
              ReplacementSpec::Unsupported);
    EXPECT_EQ(parseLine("Event$ LoseMana | ValidPlayer$ You | ReplaceWith$ ConvertMana",
                        {{"ConvertMana", "DB$ ReplaceMana | ReplaceAmount$ 2"}})
                  .kind,
              ReplacementSpec::Unsupported);
}
