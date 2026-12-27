/** @file ability_facts_test.cpp
 *  @brief #2579: AbilityFacts reads which activated and mana abilities a face has: `A:` lines with their whole
 *  SubAbility$ chain, `K:` lines and triggered mana abilities. Made-up scripts only.
 *  @ingroup Tests
 */

#include <gtest/gtest.h>
#include <libcockatrice/rules/ability_facts.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/parsed_specs.h>

using namespace rules;

namespace
{
CardFace faceOf(const char *lines)
{
    return CardScript::parse(QStringLiteral("Name:Test\nManaCost:1\nTypes:Artifact\n") + QString::fromUtf8(lines))
        .faces[0];
}

AbilityFacts factsOf(const char *lines)
{
    return AbilityFacts::ofFace(faceOf(lines));
}
} // namespace

TEST(AbilityFacts, KeywordsAreClassified)
{
    for (const char *keyword : {"Equip:2", "Crew:3", "Cycling:2", "TypeCycling:Swamp:2", "Level up:W", "Class:2:G:x",
                                "Station:7", "Unearth:B", "Reconfigure:1", "Ninjutsu:U B"}) {
        EXPECT_EQ(keywordAbility(QString::fromLatin1(keyword)), KeywordAbility::Activated) << keyword;
    }
    EXPECT_EQ(keywordAbility(QStringLiteral("Outlast:1 W")), KeywordAbility::ActivatedTap);
    for (const char *keyword : {"Flying", "Ward:2", "Morph:3", "Suspend:4:R", "Protection from black", "Kicker:2",
                                "Protection:Card.Red", "CARDNAME can't block.", "Affinity:Artifact", "First Strike"}) {
        EXPECT_EQ(keywordAbility(QString::fromLatin1(keyword)), KeywordAbility::None) << keyword;
    }
    EXPECT_EQ(keywordAbility(QStringLiteral("Brand New Word:2")), KeywordAbility::Unknown);
}

TEST(AbilityFacts, UnknownKeywordAnswersNothingForSure)
{
    const AbilityFacts facts = factsOf("K:Brand New Word:2\n");
    EXPECT_FALSE(facts.hasActivated);
    EXPECT_FALSE(facts.activatedKnown);
    EXPECT_FALSE(facts.manaKnown);
}

TEST(AbilityFacts, ManaIsFollowedThroughTheChain)
{
    const AbilityFacts facts = factsOf("A:AB$ Reveal | Cost$ T | SubAbility$ DBA\nSVar:DBA:DB$ Draw | SubAbility$ DBB\n"
                                       "SVar:DBB:DB$ Mana | Produced$ Combo R G\n");
    EXPECT_TRUE(facts.hasMana);
    EXPECT_TRUE(facts.producedKnown);
    EXPECT_EQ(facts.produced, QStringList({"R", "G"}));
}

TEST(AbilityFacts, DieRollBranchesAreFollowed)
{
    // Jack-in-the-Mox
    const AbilityFacts facts =
        factsOf("A:AB$ RollDice | Cost$ T | ResultSubAbilities$ 1:DBSac,2:AddW,3-6:AddU | SubAbility$ Add0\n"
                "SVar:DBSac:DB$ Sacrifice\nSVar:AddW:DB$ Mana | Produced$ W\nSVar:AddU:DB$ Mana | Produced$ U\n"
                "SVar:Add0:DB$ Mana | Produced$ C | Amount$ 0\n");
    EXPECT_TRUE(facts.hasMana);
    EXPECT_EQ(facts.produced, QStringList({"W", "U"}));
}

TEST(AbilityFacts, TargetsAndLoyaltyAreNoManaAbilities)
{
    // CR 605.1a: a target anywhere in the ability, or a loyalty ability.
    for (const char *lines :
         {"A:AB$ Mana | Cost$ T | ValidTgts$ Player | Produced$ G\n",
          "A:AB$ ChooseColor | Cost$ T | SubAbility$ DBMana\nSVar:DBMana:DB$ Mana | ValidTgts$ Player | Produced$ G\n",
          "A:AB$ Mana | Cost$ AddCounter<1/LOYALTY> | Planeswalker$ True | Produced$ G\n"}) {
        const AbilityFacts facts = factsOf(lines);
        EXPECT_FALSE(facts.hasMana) << lines;
        EXPECT_TRUE(facts.manaKnown) << lines;
        EXPECT_TRUE(facts.hasActivated) << lines;
        EXPECT_FALSE(facts.producedKnown) << lines; // it can still make mana
    }
}

TEST(AbilityFacts, DelayedManaIsNotAManaAbility)
{
    const AbilityFacts facts = factsOf("A:AB$ DelayedTrigger | Cost$ T | Mode$ Phase | Execute$ DBMana\n"
                                       "SVar:DBMana:DB$ Mana | Produced$ G\n");
    EXPECT_FALSE(facts.hasMana);
    EXPECT_TRUE(facts.manaKnown);
}

TEST(AbilityFacts, MissingLinkIsUnknown)
{
    const AbilityFacts facts = factsOf("A:AB$ Draw | Cost$ T | SubAbility$ Gone\n");
    EXPECT_TRUE(facts.hasTap);
    EXPECT_FALSE(facts.hasMana);
    EXPECT_FALSE(facts.manaKnown);
}

TEST(AbilityFacts, TriggeredManaAbilityCounts)
{
    const AbilityFacts facts = factsOf("T:Mode$ TapsForMana | ValidCard$ Land | Execute$ TrigMana\n"
                                       "SVar:TrigMana:DB$ Mana | Produced$ G\n");
    EXPECT_TRUE(facts.hasMana);
    EXPECT_FALSE(facts.hasActivated);
    EXPECT_TRUE(facts.activatedKnown);
}

TEST(AbilityFacts, UncertainLineClearsOnlyWhatItCouldChange)
{
    const CardFace face = faceOf("SVar:Ping:AB$ DealDamage | Cost$ T | ValidTgts$ Any | NumDmg$ 1\n"
                                 "SVar:Mana:AB$ Mana | Cost$ T | Produced$ G\n");
    AbilityFacts facts = AbilityFacts::none();
    facts.addLine(face, ScriptAbility::parse(face.svars.value("Ping")), false);
    EXPECT_TRUE(facts.manaKnown);
    EXPECT_FALSE(facts.activatedKnown);
    facts.addLine(face, ScriptAbility::parse(face.svars.value("Mana")), false);
    EXPECT_FALSE(facts.manaKnown);
    EXPECT_FALSE(facts.producedKnown);
    EXPECT_FALSE(facts.hasMana);
}

TEST(AbilityFacts, StaticsThatChangeAbilitiesAreFound)
{
    const CardFace face = faceOf("SVar:Mana:AB$ Mana | Cost$ T | Produced$ G\n"
                                 "SVar:Nested:Mode$ Continuous | Affected$ Land.AttachedBy | AddAbility$ Mana\n"
                                 "SVar:Plain:Mode$ Continuous | Affected$ Creature | AddKeyword$ Flying\n");
    const auto changes = [&face](const char *line) {
        return changesAbilityFacts(face, ScriptAbility::parse(QString::fromUtf8(line)));
    };
    EXPECT_TRUE(changes("Mode$ Continuous | Affected$ Creature | AddAbility$ Mana"));
    EXPECT_TRUE(changes("Mode$ Continuous | Affected$ Creature | AddKeyword$ Haste & Outlast:1"));
    EXPECT_TRUE(changes("Mode$ Continuous | Affected$ Card.Self | AddStaticAbility$ Nested"));
    EXPECT_TRUE(changes("Mode$ Continuous | Affected$ Land | AddType$ Swamp"));
    EXPECT_TRUE(changes("Mode$ Continuous | Affected$ Card.Self | GainsAbilitiesOf$ Creature"));
    EXPECT_TRUE(changes("Mode$ Continuous | Affected$ Land | RemoveNonManaAbilities$ True"));
    // Ashiok, Dream Render: the player has the keyword, no card does.
    EXPECT_FALSE(changes("Mode$ Continuous | Affected$ Opponent | AddKeyword$ NobodyKnowsThis"));
    EXPECT_FALSE(changes("Mode$ Continuous | Affected$ You,Player.Opponent | AddKeyword$ NobodyKnowsThis"));
    EXPECT_TRUE(changes("Mode$ Continuous | Affected$ You,Permanent.YouCtrl | AddKeyword$ NobodyKnowsThis"));
    EXPECT_FALSE(changes("Mode$ Continuous | Affected$ Card.Self | AddStaticAbility$ Plain"));
    EXPECT_FALSE(changes("Mode$ Continuous | Affected$ Creature | AddKeyword$ Flying & Ward:2 | AddPower$ 1"));
    EXPECT_FALSE(changes("Mode$ Continuous | Affected$ Creature | AddType$ Angel"));
}

// Tazri, Stalwart Survivor's granted line asks for another activated ability: it doesn't count itself.
TEST(AbilityFacts, AskingLineIsNotItsOwnOtherAbility)
{
    const CardFace face =
        faceOf("SVar:Ask:AB$ Mana | Cost$ T | Produced$ G | IsPresent$ Card.Self+hasAbility "
               "Activated.otherAbility\nSVar:Ping:AB$ DealDamage | Cost$ T | ValidTgts$ Any | NumDmg$ 1\n");
    const ScriptAbility ask = ScriptAbility::parse(face.svars.value("Ask"));
    AbilityFacts facts = AbilityFacts::none();
    facts.addLine(face, ask);
    EXPECT_TRUE(facts.hasActivated);
    EXPECT_FALSE(facts.hasOther);
    EXPECT_TRUE(facts.activatedKnown);
    AbilityFacts twice = facts;
    twice.addLine(face, ask); // each of two is the other's "another"
    EXPECT_TRUE(twice.hasOther);
    AbilityFacts keyword = facts;
    keyword.addKeyword("Outlast:1 W");
    EXPECT_TRUE(keyword.hasOther);
    facts.addLine(face, ScriptAbility::parse(face.svars.value("Ping")));
    EXPECT_TRUE(facts.hasOther);
}

// The line kept on the face reads the same as one parsed afresh, and is parsed once.
TEST(AbilityFacts, CachedAbilityChangeMatchesAFreshParse)
{
    const CardFace face = faceOf("S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddPower$ 1\n"
                                 "S:Mode$ Continuous | Affected$ Creature.EquippedBy | AddAbility$ Tap\n"
                                 "SVar:Tap:AB$ Mana | Cost$ T | Produced$ G\n");
    ASSERT_EQ(face.statics.size(), 2);
    EXPECT_EQ(cachedAbilityChange(face, face.statics[0]), nullptr);
    const auto cached = cachedAbilityChange(face, face.statics[1]);
    const auto fresh = AbilityChangeSpec::of(face, face.statics[1]);
    ASSERT_TRUE(cached && fresh);
    EXPECT_EQ(cached, cachedAbilityChange(face, face.statics[1]));
    EXPECT_EQ(cached->pointer, AbilityChangeSpec::Host);
    EXPECT_EQ(cached->pointer, fresh->pointer);
    EXPECT_EQ(cached->cardTypes, fresh->cardTypes);
    EXPECT_EQ(cached->abilities, QStringList{QStringLiteral("Tap")});
    EXPECT_EQ(cached->abilities, fresh->abilities);
    EXPECT_TRUE(cached->readable);
    EXPECT_EQ(cached->readable, fresh->readable);
}

// Caged Sun: CR 605.1b counts a trigger on mana being added.
TEST(AbilityFacts, ManaAddedTriggerIsAManaAbility)
{
    const AbilityFacts facts = AbilityFacts::ofFace(
        faceOf("T:Mode$ ManaAdded | ValidSource$ Land | Player$ You | Static$ True | Execute$ TrigMana\n"
               "SVar:TrigMana:DB$ Mana | Produced$ Chosen\n"));
    EXPECT_TRUE(facts.hasMana);
    EXPECT_FALSE(facts.producedKnown);
    EXPECT_FALSE(facts.hasActivated);
}

TEST(AbilityFacts, CacheFollowsAnEditedFace)
{
    CardFace face = faceOf("K:Flying\n");
    EXPECT_FALSE(cachedAbilityFacts(face).hasActivated);
    face.keywords.append(QStringLiteral("Equip:2"));
    EXPECT_TRUE(cachedAbilityFacts(face).hasActivated);
}

// #4319: only a line that has the key, may grant a static with it, or names a static that can't be read counts.
TEST(AbilityFacts, StaticMayCarryFollowsGrantedStatics)
{
    const CardFace face = faceOf("SVar:Boost:Mode$ Continuous | Affected$ Creature.YouCtrl | AddKeyword$ Trample\n"
                                 "SVar:Urge:Mode$ Continuous | Affected$ Creature.OppCtrl | Goad$ True\n"
                                 "SVar:Lender:Mode$ Continuous | Affected$ Card.Self | AddStaticAbility$ Urge\n"
                                 "SVar:Loop:Mode$ Continuous | Affected$ Card.Self | AddStaticAbility$ Loop\n");
    const auto may = [&face](const char *line) {
        return staticMayCarry(face, ScriptAbility::parse(QString::fromUtf8(line)), QStringLiteral("Goad"));
    };
    EXPECT_FALSE(may("Mode$ Continuous | Affected$ Creature | AddPower$ 1"));
    EXPECT_FALSE(may("Mode$ Continuous | Affected$ Card.Self | AddStaticAbility$ Boost"));
    EXPECT_TRUE(may("Mode$ Continuous | Affected$ Creature | Goad$ True"));
    EXPECT_TRUE(may("Mode$ Continuous | Affected$ Card.Self | AddStaticAbility$ Urge"));
    EXPECT_TRUE(may("Mode$ Continuous | Affected$ Card.Self | AddStaticAbility$ Boost & Urge"));
    EXPECT_TRUE(may("Mode$ Continuous | Affected$ Card.Self | AddStaticAbility$ Lender")) << "a grant in a grant";
    EXPECT_TRUE(may("Mode$ Continuous | Affected$ Card.Self | AddStaticAbility$ Boost & Nowhere")) << "unreadable";
    EXPECT_TRUE(may("Mode$ Continuous | Affected$ Card.Self | AddStaticAbility$ Loop")) << "never ends: undecided";
}
