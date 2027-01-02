// #4358: selector properties and script parameters checkSupport must not accept unless the resolver or the server
// runs them. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/cost.h>
#include <libcockatrice/rules/cost_modifier.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/valid_selector.h>

using namespace rules;

namespace
{
CardFace faceOf(const QString &line)
{
    return CardScript::parse(QStringLiteral("Name:Test\nManaCost:1\nTypes:Artifact\nA:") + line + QLatin1Char('\n'))
        .faces[0];
}

QStringList reasonsFor(const char *line)
{
    const FaceSupport support = checkSupport(faceOf(QString::fromLatin1(line)));
    return support.abilities.isEmpty() ? QStringList{} : support.abilities.first().reasons;
}

QStringList linkReasons(const char *line)
{
    return checkAbilityLink(ScriptAbility::parse(QString::fromLatin1(line)), false);
}

CardFacts creature()
{
    CardFacts facts;
    facts.typesKnown = true;
    facts.types = {QStringLiteral("Creature")};
    return facts;
}

Match match(const char *selector, const CardFacts &facts)
{
    return ValidSelector::parse(QString::fromLatin1(selector), {.allowCombatRefs = true}).matches(facts);
}

std::shared_ptr<const CardFacts> typed(const char *subtype)
{
    auto facts = std::make_shared<CardFacts>(creature());
    facts->types.append(QString::fromLatin1(subtype));
    return facts;
}
} // namespace

// attackingSame: the card attacks the same player, planeswalker or battle as the source.
TEST(SelectorScriptParams, AttackingSameReadsTheCombatFact)
{
    CardFacts facts = creature();
    EXPECT_EQ(match("Creature.attackingSame", facts), Match::Unknown);
    facts.combat.attackingSameKnown = true;
    EXPECT_EQ(match("Creature.attackingSame", facts), Match::No);
    facts.combat.attackingSame = true;
    EXPECT_EQ(match("Creature.attackingSame", facts), Match::Yes);
    // Refused where the combat is not read.
    EXPECT_FALSE(ValidSelector::parse(QStringLiteral("Creature.attackingSame")).isSupported());
}

// attackedBattleThisTurn: a turn record every fact builder fills, so no call site has to opt in.
TEST(SelectorScriptParams, AttackedBattleThisTurnReadsTheTurnRecord)
{
    EXPECT_TRUE(ValidSelector::parse(QStringLiteral("Creature.attackedBattleThisTurn")).isSupported());
    CardFacts facts = creature();
    EXPECT_EQ(match("Creature.attackedBattleThisTurn", facts), Match::Unknown);
    facts.attackedBattleKnown = true;
    EXPECT_EQ(match("Creature.attackedBattleThisTurn", facts), Match::No);
    facts.attackedBattleThisTurn = true;
    EXPECT_EQ(match("Creature.attackedBattleThisTurn", facts), Match::Yes);
}

// blockingValid / blockedValidThisTurn / blockedByValidThisTurn judge the partners of the card's blocks.
TEST(SelectorScriptParams, BlockPartnersAreJudged)
{
    CardFacts facts = creature();
    facts.blockPartnersKnown = true;
    facts.mutableCold().blockingNow = {typed("Goblin")};
    facts.mutableCold().blockedThisTurnPartners = {typed("Elf")};
    facts.mutableCold().blockedByThisTurnPartners = {typed("Wall")};
    EXPECT_EQ(match("Creature.blockingValid Creature.Goblin", facts), Match::Yes);
    EXPECT_EQ(match("Creature.blockingValid Creature.Elf", facts), Match::No);
    EXPECT_EQ(match("Creature.blockedValidThisTurn Creature.Elf", facts), Match::Yes);
    EXPECT_EQ(match("Creature.blockedByValidThisTurn Creature.Wall", facts), Match::Yes);
    EXPECT_EQ(match("Creature.blockedByValidThisTurn Creature.Goblin", facts), Match::No);
    // A partner that left the battlefield can't be judged.
    facts.mutableCold().blockingNow = {nullptr};
    EXPECT_EQ(match("Creature.blockingValid Creature.Goblin", facts), Match::Unknown);
}

// Block-partner facts load lazily: empty lists and target-reference tests never invoke the loader.
TEST(SelectorScriptParams, BlockPartnerFactsLoadLazily)
{
    struct CountingSource final : CardFacts::BlockPartnerSource
    {
        mutable int calls = 0;
        std::shared_ptr<const CardFacts> partner;
        QList<std::shared_ptr<const CardFacts>> load(const QList<CardFacts::ObjectRef> &refs) const override
        {
            ++calls;
            QList<std::shared_ptr<const CardFacts>> out;
            out.reserve(refs.size());
            for (const auto &ref : refs) {
                Q_UNUSED(ref);
                out.append(partner);
            }
            return out;
        }
    };
    auto source = std::make_shared<CountingSource>();
    source->partner = typed("Goblin");
    CardFacts facts = creature();
    facts.blockPartnersKnown = true;
    facts.mutableCold().blockPartnerSource = source;
    facts.mutableCold().blockedByThisTurnObjects = {{42, 1}};
    facts.mutableCold().parentTargetObjects = QList<CardFacts::ObjectRef>{{42, 1}};
    EXPECT_EQ(match("Creature.blockingValid Creature.Goblin", facts), Match::No);
    EXPECT_EQ(match("Creature.blockedByValidThisTurn ParentTarget", facts), Match::Yes);
    EXPECT_EQ(source->calls, 0);
    EXPECT_EQ(match("Creature.blockedByValidThisTurn Creature.Goblin", facts), Match::Yes);
    EXPECT_EQ(source->calls, 1);
    // Objects recorded without facts or a loader remain Unknown rather than a silent No.
    facts.mutableCold().blockPartnerSource.reset();
    EXPECT_EQ(match("Creature.blockedByValidThisTurn Creature.Goblin", facts), Match::Unknown);
}

// PlayerTurn$ / OpponentTurn$ on a spell: accepted only as True (the cast step enforces it), one of the two.
// The selector on the partners is parsed once with the term, not for every card it judges.
TEST(SelectorScriptParams, BlockPartnerSelectorsArePrecompiled)
{
    for (const char *prop : {"blockingValid", "blockedValidThisTurn", "!blockedByValidThisTurn"}) {
        const ValidSelector selector = ValidSelector::parse(
            QStringLiteral("Creature.%1 Creature.Goblin").arg(QString::fromLatin1(prop)), {.allowCombatRefs = true});
        EXPECT_TRUE(selector.precompiledNestedTexts().contains(QStringLiteral("Creature.Goblin"))) << prop;
    }
    // No partners is No whatever the nested selector can judge.
    CardFacts facts = creature();
    facts.blockPartnersKnown = true;
    EXPECT_EQ(match("Creature.blockingValid Creature.Goblin", facts), Match::No);
}

TEST(SelectorScriptParams, SpellTurnKeys)
{
    EXPECT_TRUE(linkReasons("SP$ GainLife | LifeAmount$ 1 | PlayerTurn$ True").isEmpty());
    EXPECT_TRUE(linkReasons("SP$ GainLife | LifeAmount$ 1 | OpponentTurn$ True").isEmpty());
    EXPECT_FALSE(linkReasons("SP$ GainLife | LifeAmount$ 1 | PlayerTurn$ False").isEmpty());
    EXPECT_FALSE(linkReasons("SP$ GainLife | LifeAmount$ 1 | PlayerTurn$ True | OpponentTurn$ True").isEmpty());
}

// A sub-ability keeps only restriction values Forge could read; anything else stays a reason.
TEST(SelectorScriptParams, ChainedLinkKeepsUnreadableRestrictions)
{
    EXPECT_TRUE(linkReasons("DB$ GainLife | LifeAmount$ 1 | PlayerTurn$ True").isEmpty());
    EXPECT_FALSE(linkReasons("DB$ GainLife | LifeAmount$ 1 | PlayerTurn$ Maybe").isEmpty());
    EXPECT_FALSE(linkReasons("DB$ GainLife | LifeAmount$ 1 | ActivationPhases$ Nowhere").isEmpty());
    EXPECT_FALSE(linkReasons("DB$ GainLife | LifeAmount$ 1 | AlternateCost$ U").isEmpty());
}

// ActivationZone$: only zones the activation command knows.
TEST(SelectorScriptParams, ActivationZoneMustNameKnownZones)
{
    for (const char *line : {"AB$ GainLife | Cost$ 1 | LifeAmount$ 1 | ActivationZone$ Graveyard",
                             "AB$ GainLife | Cost$ 1 | LifeAmount$ 1 | ActivationZone$ Hand,Exile"}) {
        EXPECT_TRUE(reasonsFor(line).isEmpty()) << line << reasonsFor(line).join(", ").toStdString();
    }
    for (const char *line : {"AB$ GainLife | Cost$ 1 | LifeAmount$ 1 | ActivationZone$ Library",
                             "AB$ GainLife | Cost$ 1 | LifeAmount$ 1 | ActivationZone$ Graveyard,Nowhere",
                             "SP$ GainLife | LifeAmount$ 1 | ActivationZone$ Nowhere",
                             "DB$ GainLife | LifeAmount$ 1 | ActivationZone$ Nowhere"}) {
        EXPECT_TRUE(reasonsFor(line).contains(QStringLiteral("param:GainLife.ActivationZone")))
            << line << ": " << reasonsFor(line).join(", ").toStdString();
    }
}

// XColor$: the X of a cast spell or activated ability may only be paid with the named colours.
TEST(SelectorScriptParams, XColorIsPaidWithItsColours)
{
    EXPECT_EQ(xColorLetters(QStringLiteral("Black")), QStringLiteral("B"));
    EXPECT_EQ(xColorLetters(QStringLiteral("R")), QStringLiteral("R"));
    EXPECT_EQ(xColorLetters(QStringLiteral("Red,Black")), QStringLiteral("BR"));
    EXPECT_TRUE(xColorLetters(QStringLiteral("Purple")).isEmpty());
    EXPECT_TRUE(xColorLetters(QString()).isEmpty());

    Cost cost = Cost::parse(QStringLiteral("X B"));
    cost.xColors = QStringLiteral("B");
    const Cost black = cost.withX(2);
    ASSERT_EQ(black.mana.shards.size(), 3);
    for (const ManaShard &shard : black.mana.shards) {
        EXPECT_EQ(shard.kind, ManaShard::Colored);
        EXPECT_EQ(shard.colors, QStringLiteral("B"));
    }
    cost.xColors = QStringLiteral("BR");
    EXPECT_EQ(cost.withX(2).mana.shards.first().kind, ManaShard::Hybrid);

    EXPECT_TRUE(linkReasons("SP$ DealDamage | ValidTgts$ Any | NumDmg$ 1 | XColor$ Black").isEmpty());
    EXPECT_TRUE(linkReasons("SP$ DealDamage | ValidTgts$ Any | NumDmg$ 1 | XColor$ Purple")
                    .contains(QStringLiteral("param:DealDamage.XColor")));
    // An X paid while something resolves is not held to a colour.
    EXPECT_TRUE(linkReasons("AB$ ImmediateTrigger | Cost$ 0 | XColor$ R")
                    .contains(QStringLiteral("param:ImmediateTrigger.XColor")));
    EXPECT_TRUE(linkReasons("DB$ DealDamage | ValidTgts$ Any | NumDmg$ 1 | XColor$ R")
                    .contains(QStringLiteral("param:DealDamage.XColor")));
}

// Generic reductions still reduce an `XColor$` X, and a MinMana$ floor keeps the removed shard's colour/restriction.
TEST(SelectorScriptParams, RestrictedXReductionAndFloorKeepColor)
{
    Cost cryptRats = Cost::parse(QStringLiteral("X"));
    cryptRats.xColors = QStringLiteral("B");
    CostModifier trainingGrounds;
    trainingGrounds.kind = CostModifier::Kind::Reduce;
    trainingGrounds.amount = 2;
    trainingGrounds.minMana = 1;

    const Cost reduced = applyCostModifiers(cryptRats.withX(2), {trainingGrounds});
    ASSERT_EQ(reduced.mana.shards.size(), 1);
    EXPECT_EQ(reduced.mana.shards.first().kind, ManaShard::Colored);
    EXPECT_EQ(reduced.mana.shards.first().colors, QStringLiteral("B"));
    EXPECT_TRUE(reduced.mana.shards.first().fromRestrictedX);

    const Cost reducedThree = applyCostModifiers(cryptRats.withX(3), {trainingGrounds});
    ASSERT_EQ(reducedThree.mana.shards.size(), 1);
    EXPECT_EQ(reducedThree.mana.shards.first().kind, ManaShard::Colored);
    EXPECT_EQ(reducedThree.mana.shards.first().colors, QStringLiteral("B"));
    EXPECT_TRUE(reducedThree.mana.shards.first().fromRestrictedX);

    // Hybrid `XColor$` restores the hybrid shard rather than generic mana.
    Cost soulBurn = Cost::parse(QStringLiteral("X"));
    soulBurn.xColors = QStringLiteral("BR");
    const Cost reducedHybrid = applyCostModifiers(soulBurn.withX(2), {trainingGrounds});
    ASSERT_EQ(reducedHybrid.mana.shards.size(), 1);
    EXPECT_EQ(reducedHybrid.mana.shards.first().kind, ManaShard::Hybrid);
    EXPECT_EQ(reducedHybrid.mana.shards.first().colors, QStringLiteral("BR"));
    EXPECT_TRUE(reducedHybrid.mana.shards.first().fromRestrictedX);

    // A minimumTotal floor above MinMana$ (e.g. Trinisphere) adds generic mana only for the extra amount.
    CostModifier trinisphere;
    trinisphere.kind = CostModifier::Kind::Raise;
    trinisphere.minimumTotal = true;
    trinisphere.amount = 3;
    const Cost floored = applyCostModifiers(cryptRats.withX(1), {trainingGrounds, trinisphere});
    EXPECT_EQ(floored.mana.manaValue(), 3);
    ASSERT_EQ(floored.mana.shards.size(), 2);
    EXPECT_EQ(floored.mana.shards.first().kind, ManaShard::Generic);
    EXPECT_EQ(floored.mana.shards.first().generic, 2);
    EXPECT_EQ(floored.mana.shards.last().kind, ManaShard::Colored);
    EXPECT_EQ(floored.mana.shards.last().colors, QStringLiteral("B"));
    EXPECT_TRUE(floored.mana.shards.last().fromRestrictedX);

    // A coloured reduction removing a restricted-X shard below MinMana$ also keeps its colour.
    CostModifier reduceBlack;
    reduceBlack.kind = CostModifier::Kind::Reduce;
    reduceBlack.amount = 2;
    reduceBlack.minMana = 1;
    reduceBlack.colors = ManaCost::parse(QStringLiteral("B"));
    const Cost reducedByBlack = applyCostModifiers(cryptRats.withX(2), {reduceBlack});
    ASSERT_EQ(reducedByBlack.mana.shards.size(), 1);
    EXPECT_EQ(reducedByBlack.mana.shards.first().kind, ManaShard::Colored);
    EXPECT_EQ(reducedByBlack.mana.shards.first().colors, QStringLiteral("B"));
    EXPECT_TRUE(reducedByBlack.mana.shards.first().fromRestrictedX);
}

// The effect readers skip activation keys, but they are not cosmetic: AlternateCost and Forecast are checked.
TEST(SelectorScriptParams, IgnoredKeysAreSplit)
{
    for (const char *key : {"SorcerySpeed", "Exhaust", "PowerUp", "Boast", "ActivationLimit", "AlternateCost",
                            "Forecast", "ActivationPhases"}) {
        EXPECT_FALSE(isCosmeticOrAiParam(QString::fromLatin1(key))) << key;
        EXPECT_TRUE(isActivationRestrictionKey(QString::fromLatin1(key))) << key;
        EXPECT_TRUE(isIgnoredParam(QString::fromLatin1(key))) << key;
    }
    for (const char *key : {"TgtPrompt", "SpellDescription", "AILogic", "NonBasicSpell", "RoomName"}) {
        EXPECT_TRUE(isCosmeticOrAiParam(QString::fromLatin1(key))) << key;
        EXPECT_TRUE(isIgnoredParam(QString::fromLatin1(key))) << key;
    }
    for (const char *key : {"ActivationZone", "Activator", "PlayerTurn", "OpponentTurn"}) {
        EXPECT_FALSE(isIgnoredParam(QString::fromLatin1(key))) << key;
    }
}

TEST(SelectorScriptParams, AlternateCostAndForecastAreChecked)
{
    // A card's AB$ line is split into two abilities, one per cost; a link on its own (or a spell) keeps the reason.
    const CardFace face = faceOf(QStringLiteral("AB$ GainLife | Cost$ T | LifeAmount$ 1 | AlternateCost$ U T"));
    ASSERT_EQ(face.abilities.size(), 2);
    EXPECT_EQ(face.abilities.first().param(QStringLiteral("Cost")), QStringLiteral("T"));
    EXPECT_EQ(face.abilities.last().param(QStringLiteral("Cost")), QStringLiteral("U T"));
    for (const auto &ability : checkSupport(face).abilities) {
        EXPECT_TRUE(ability.reasons.isEmpty()) << ability.reasons.join(", ").toStdString();
    }
    for (const char *line : {"AB$ GainLife | Cost$ T | LifeAmount$ 1 | AlternateCost$ U T",
                             "SP$ GainLife | LifeAmount$ 1 | AlternateCost$ U"}) {
        EXPECT_TRUE(linkReasons(line).contains(QStringLiteral("param:GainLife.AlternateCost")))
            << line << ": " << linkReasons(line).join(", ").toStdString();
    }
    EXPECT_TRUE(reasonsFor("SP$ GainLife | LifeAmount$ 1 | AlternateCost$ U")
                    .contains(QStringLiteral("param:GainLife.AlternateCost")));
    EXPECT_TRUE(reasonsFor("AB$ GainLife | Cost$ 1 | LifeAmount$ 1 | Forecast$ True").isEmpty());
    EXPECT_TRUE(reasonsFor("SP$ GainLife | LifeAmount$ 1 | Forecast$ True")
                    .contains(QStringLiteral("param:GainLife.Forecast")));
}
