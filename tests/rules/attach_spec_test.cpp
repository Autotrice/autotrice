// Script lines below are copied from Forge card scripts as written; the cards are not copied.

#include <gtest/gtest.h>
#include <libcockatrice/rules/attach_spec.h>
#include <libcockatrice/rules/card_script.h>

using namespace rules;

namespace
{
CardFace faceOf(const QString &text)
{
    return CardScript::parse(text).faces.value(0);
}
} // namespace

TEST(AttachSpecEnchant, PlainCreature)
{
    AttachSpec::Enchant e;
    ASSERT_TRUE(AttachSpec::parseEnchant("Enchant:Creature", e));
    EXPECT_EQ(e.valid, "Creature");
    EXPECT_TRUE(e.description.isEmpty());
    EXPECT_FALSE(e.playerTarget);
    EXPECT_TRUE(e.isSupported());
    CardFacts creature;
    creature.typesKnown = true;
    creature.types = {"Creature"};
    EXPECT_EQ(e.selector.matches(creature), Match::Yes);
}

TEST(AttachSpecEnchant, ControlledAndDescription)
{
    AttachSpec::Enchant e;
    ASSERT_TRUE(AttachSpec::parseEnchant("Enchant:Creature.YouCtrl:creature you control", e));
    EXPECT_EQ(e.valid, "Creature.YouCtrl");
    EXPECT_EQ(e.description, "creature you control");
    EXPECT_TRUE(e.isSupported());
    CardFacts theirs;
    theirs.typesKnown = true;
    theirs.types = {"Creature"};
    EXPECT_EQ(e.selector.matches(theirs), Match::No);
    theirs.youControl = true;
    EXPECT_EQ(e.selector.matches(theirs), Match::Yes);
}

TEST(AttachSpecEnchant, LandAndAlternatives)
{
    AttachSpec::Enchant land;
    ASSERT_TRUE(AttachSpec::parseEnchant("Enchant:Land", land));
    EXPECT_TRUE(land.isSupported());
    AttachSpec::Enchant either;
    ASSERT_TRUE(AttachSpec::parseEnchant("Enchant:Artifact,Creature:artifact or creature", either));
    EXPECT_TRUE(either.isSupported());
    EXPECT_EQ(either.description, "artifact or creature");
    AttachSpec::Enchant permanent;
    ASSERT_TRUE(AttachSpec::parseEnchant("Enchant:Permanent.nonLand:nonland permanent", permanent));
    EXPECT_TRUE(permanent.isSupported());
}

TEST(AttachSpecEnchant, Players)
{
    AttachSpec::Enchant player;
    ASSERT_TRUE(AttachSpec::parseEnchant("Enchant:Player", player));
    EXPECT_TRUE(player.playerTarget);
    EXPECT_FALSE(player.opponentOnly);
    EXPECT_TRUE(player.isSupported());
    AttachSpec::Enchant opponent;
    ASSERT_TRUE(AttachSpec::parseEnchant("Enchant:Opponent", opponent));
    EXPECT_TRUE(opponent.playerTarget);
    EXPECT_TRUE(opponent.opponentOnly);
}

TEST(AttachSpecEnchant, UnsupportedRestrictions)
{
    AttachSpec::Enchant e;
    ASSERT_TRUE(AttachSpec::parseEnchant("Enchant:Creature.withCounterP1P1:creature with a +1/+1 counter", e));
    EXPECT_FALSE(e.isSupported());
    ASSERT_TRUE(AttachSpec::parseEnchant(
        "Enchant:Creature.EnchantedBy Aura.Other:creature with another Aura attached to it", e));
    EXPECT_TRUE(e.isSupported()); // the nested attachment selector is read
}

TEST(AttachSpecEnchant, NotEnchantLines)
{
    AttachSpec::Enchant e;
    EXPECT_FALSE(AttachSpec::parseEnchant("Flying", e));
    EXPECT_FALSE(AttachSpec::parseEnchant("Enchant", e));
    EXPECT_FALSE(AttachSpec::parseEnchant("Equip:2", e));
}

TEST(AttachSpecEquip, ManaCosts)
{
    AttachSpec::Equip e;
    ASSERT_TRUE(AttachSpec::parseEquip("Equip:2", e));
    EXPECT_EQ(e.cost.mana.genericAmount(), 2);
    EXPECT_TRUE(e.valid.isEmpty());
    EXPECT_TRUE(e.isSupported());
    ASSERT_TRUE(AttachSpec::parseEquip("Equip:W W", e));
    EXPECT_EQ(e.cost.mana.coloredCount('W'), 2);
    ASSERT_TRUE(AttachSpec::parseEquip("Equip:0", e));
    EXPECT_EQ(e.cost.mana.manaValue(), 0);
    ASSERT_TRUE(AttachSpec::parseEquip("Equip:2 R", e));
    EXPECT_EQ(e.cost.mana.genericAmount(), 1 + 1);
    EXPECT_EQ(e.cost.mana.coloredCount('R'), 1);
}

TEST(AttachSpecEquip, NonManaCosts)
{
    AttachSpec::Equip e;
    ASSERT_TRUE(AttachSpec::parseEquip("Equip:Sac<1/Creature>", e));
    ASSERT_NE(e.cost.part("Sac"), nullptr);
    EXPECT_FALSE(e.isSupported()); // paying a sacrifice is not v1
    ASSERT_TRUE(AttachSpec::parseEquip("Equip:PayLife<3>", e));
    ASSERT_NE(e.cost.part("PayLife"), nullptr);
    EXPECT_EQ(e.cost.part("PayLife")->amount, 3);
    EXPECT_TRUE(e.isSupported());
}

TEST(AttachSpecEquip, Restriction)
{
    AttachSpec::Equip e;
    ASSERT_TRUE(AttachSpec::parseEquip("Equip:3:Creature.YouCtrl+Legendary:legendary creature", e));
    EXPECT_EQ(e.cost.mana.genericAmount(), 3);
    EXPECT_EQ(e.valid, "Creature.YouCtrl+Legendary");
    EXPECT_EQ(e.description, "legendary creature");
    EXPECT_TRUE(e.selector.isSupported());
    ASSERT_TRUE(AttachSpec::parseEquip("Equip:3:Creature.IsCommander+YouCtrl:commander", e));
    EXPECT_TRUE(e.selector.isSupported());
    EXPECT_TRUE(e.isSupported());
    ASSERT_TRUE(AttachSpec::parseEquip("Equip:3:Creature.White+YouCtrl:white creature", e));
    EXPECT_TRUE(e.selector.isSupported());
    EXPECT_TRUE(e.isSupported());
    ASSERT_TRUE(AttachSpec::parseEquip("Equip:3:Creature.nonPurple+YouCtrl:purple creature", e));
    EXPECT_FALSE(e.selector.isSupported());
    EXPECT_FALSE(e.isSupported());
}

TEST(AttachSpecEquip, Extras)
{
    AttachSpec::Equip limited;
    ASSERT_TRUE(AttachSpec::parseEquip(
        "Equip:PayLife<3>:::ActivationLimit$ 1:Activate only once each turn:Flavor Chaosbringer", limited));
    EXPECT_EQ(limited.activationLimit, 1);
    EXPECT_EQ(limited.extras, "ActivationLimit$ 1");
    ASSERT_EQ(limited.trailing.size(), 2);
    EXPECT_EQ(limited.trailing.at(0), "Activate only once each turn");
    AttachSpec::Equip reduced;
    ASSERT_TRUE(AttachSpec::parseEquip(
        "Equip:3:::ReduceCost$ Y:This ability costs {1} less to activate for each other Equipment you control",
        reduced));
    EXPECT_TRUE(reduced.hasReduceCost);
    EXPECT_EQ(reduced.cost.mana.genericAmount(), 3);
    EXPECT_FALSE(reduced.isSupported());
}

TEST(AttachSpecEquip, NotEquipLines)
{
    AttachSpec::Equip e;
    EXPECT_FALSE(AttachSpec::parseEquip("Equip", e));
    EXPECT_FALSE(AttachSpec::parseEquip("Enchant:Creature", e));
    EXPECT_FALSE(AttachSpec::parseEquip("Equipped:2", e));
}

TEST(AttachSpecAbility, ReattachEquipment)
{
    const CardFace face = faceOf(
        "Name:Test Blade\nManaCost:2\nTypes:Artifact Equipment\nK:Equip:2\n"
        "A:AB$ Attach | Cost$ 1 W | ValidTgts$ Creature.YouCtrl | TgtPrompt$ Select target creature you control | "
        "SpellDescription$ Attach CARDNAME to target creature you control.\n");
    const AttachSpec spec = AttachSpec::parse(face);
    ASSERT_EQ(spec.equips.size(), 1);
    ASSERT_EQ(spec.abilities.size(), 1);
    const AttachSpec::Ability &a = spec.abilities.first();
    EXPECT_EQ(a.kind, "AB");
    EXPECT_EQ(a.validTgts, "Creature.YouCtrl");
    EXPECT_EQ(a.cost.mana.genericAmount(), 1);
    EXPECT_EQ(a.cost.mana.coloredCount('W'), 1);
    EXPECT_TRUE(a.isSimple());
    EXPECT_TRUE(spec.isSupported());
}

TEST(AttachSpecAbility, SorceryAndCurse)
{
    const ScriptAbility line = ScriptAbility::parse(
        "AB$ Attach | Cost$ 1 | ValidTgts$ Creature.OppCtrl | TgtPrompt$ Select target creature an opponent controls | "
        "IsCurse$ True | SorcerySpeed$ True | SpellDescription$ Attach CARDNAME to target creature an opponent "
        "controls. "
        "Activate only as a sorcery.");
    AttachSpec::Ability a;
    ASSERT_TRUE(AttachSpec::parseAbility(nullptr, line, a));
    EXPECT_TRUE(a.sorcerySpeed);
    EXPECT_TRUE(a.isCurse);
    EXPECT_TRUE(a.isSimple());
}

TEST(AttachSpecAbility, MoveAuraIsNotSimple)
{
    const CardFace face = faceOf(
        "Name:Test Move\nManaCost:2 U\nTypes:Instant\n"
        "A:SP$ Attach | ValidTgts$ Aura.AttachedTo Creature,Aura.AttachedTo Land | TgtPrompt$ Select target Aura | "
        "Object$ Targeted | Choices$ Creature,Land | Move$ True | AILogic$ MoveTgtAura\n");
    const AttachSpec spec = AttachSpec::parse(face);
    ASSERT_EQ(spec.abilities.size(), 1);
    const AttachSpec::Ability &a = spec.abilities.first();
    EXPECT_EQ(a.kind, "SP");
    EXPECT_TRUE(a.move);
    EXPECT_EQ(a.object, "Targeted");
    EXPECT_EQ(a.cost.mana.manaValue(), 3); // SP without Cost$ uses the face's mana cost
    EXPECT_FALSE(a.isSimple());
    EXPECT_FALSE(spec.isSupported());
}

TEST(AttachSpecAbility, SubAbilityUpToOne)
{
    const ScriptAbility line =
        ScriptAbility::parse("DB$ Attach | ValidTgts$ Equipment | TargetMin$ 0 | TargetMax$ 1 | TgtPrompt$ Select up "
                             "to one target Equipment "
                             "to attach to CARDNAME | Object$ ThisTargetedCard | Defined$ Self | SubAbility$ DBPump");
    AttachSpec::Ability a;
    ASSERT_TRUE(AttachSpec::parseAbility(nullptr, line, a));
    EXPECT_EQ(a.kind, "DB");
    EXPECT_EQ(a.targetMin, 0);
    EXPECT_EQ(a.targetMax, 1);
    EXPECT_EQ(a.defined, "Self");
    EXPECT_FALSE(a.isSimple());
}

TEST(AttachSpecAbility, OtherApisIgnored)
{
    AttachSpec::Ability a;
    EXPECT_FALSE(AttachSpec::parseAbility(nullptr, ScriptAbility::parse("AB$ Draw | Cost$ T | NumCards$ 1"), a));
    EXPECT_FALSE(AttachSpec::parseAbility(nullptr, ScriptAbility::parse("Count$Valid Creature.YouCtrl"), a));
}

TEST(AttachSpecFace, AuraCard)
{
    const CardFace face = faceOf("Name:Test Aura\nManaCost:1 U\nTypes:Enchantment Aura\nK:Enchant:Creature\nS:Mode$ "
                                 "Continuous | Affected$ Card.EnchantedBy | AddPower$ 1\n");
    const AttachSpec spec = AttachSpec::parse(face);
    EXPECT_EQ(spec.enchants.size(), 1);
    EXPECT_TRUE(spec.equips.isEmpty());
    EXPECT_TRUE(spec.abilities.isEmpty());
    EXPECT_FALSE(spec.isEmpty());
    EXPECT_TRUE(spec.isSupported());
    EXPECT_TRUE(AttachSpec::parse(faceOf("Name:Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n")).isEmpty());
}
