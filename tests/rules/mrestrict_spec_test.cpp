// Mana RestrictValid forms: the comma-joined Spell / Activated forms on mana abilities and Mana effects are read into
// the restricted-mana record; a restriction on a triggered (TapsForMana) bonus stays manual.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/mana_ability.h>
#include <libcockatrice/rules/restricted_mana.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
bool supported(const char *ability)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") + QString::fromLatin1(ability) +
                         QLatin1Char('\n');
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.abilities.size() == 1 && s.abilities[0].supported;
}

QStringList reasonsOf(const char *restrictValid)
{
    const QString text = QStringLiteral("Name:Test Rock\nManaCost:2\nTypes:Artifact\n"
                                        "A:AB$ Mana | Cost$ T | Produced$ G | RestrictValid$ ") +
                         QString::fromLatin1(restrictValid) + QLatin1Char('\n');
    const QList<ManaAbility> abilities = manaAbilities(CardScript::parse(text).faces[0]);
    return abilities.isEmpty() ? QStringList{QStringLiteral("no-ability")} : abilities[0].unsupported;
}

SpendPurpose spell(const QStringList &types)
{
    SpendPurpose p;
    p.kind = SpendPurpose::Spell;
    p.facts.typesKnown = true;
    p.facts.types = types;
    return p;
}

SpendPurpose ability(const QStringList &types, bool battlefield = true)
{
    SpendPurpose p;
    p.kind = SpendPurpose::Ability;
    p.onBattlefield = battlefield;
    p.facts.typesKnown = true;
    p.facts.types = types;
    return p;
}
} // namespace

TEST(MrestrictSpecTest, NamedFormsOnManaAbilityAreSupported)
{
    for (const char *form : {"Spell.Creature", "Spell.Goblin", "Spell.Creature,Activated.Creature+inZoneBattlefield",
                             "Spell.Artifact,Activated.Artifact+inZoneBattlefield", "Activated", "Spell,Activated"}) {
        EXPECT_TRUE(reasonsOf(form).isEmpty()) << form;
    }
}

TEST(MrestrictSpecTest, ManaEffectAcceptsCombinedForms)
{
    EXPECT_TRUE(supported("Mana | Produced$ G | RestrictValid$ Spell.Creature,Activated.Creature+inZoneBattlefield"));
    EXPECT_TRUE(supported("Mana | Produced$ G | RestrictValid$ Spell.Artifact,Activated.Artifact+inZoneBattlefield"));
}

TEST(MrestrictSpecTest, SpellTypeAllowsOnlyMatchingSpells)
{
    const ManaRestriction r = ManaRestriction::parse(QStringLiteral("Spell.Creature"));
    EXPECT_TRUE(r.isReadable());
    EXPECT_EQ(r.allows(spell({"Creature", "Elf"})), Match::Yes);
    EXPECT_EQ(r.allows(spell({"Sorcery"})), Match::No);
    EXPECT_EQ(r.allows(ability({"Creature"})), Match::No);
}

TEST(MrestrictSpecTest, CreatureTypeSpell)
{
    const ManaRestriction r = ManaRestriction::parse(QStringLiteral("Spell.Goblin"));
    EXPECT_TRUE(r.isReadable());
    EXPECT_EQ(r.allows(spell({"Creature", "Goblin"})), Match::Yes);
    EXPECT_EQ(r.allows(spell({"Creature", "Elf"})), Match::No);
}

TEST(MrestrictSpecTest, SpellOrActivatedAbilityOfPermanent)
{
    const ManaRestriction r =
        ManaRestriction::parse(QStringLiteral("Spell.Artifact,Activated.Artifact+inZoneBattlefield"));
    EXPECT_TRUE(r.isReadable());
    EXPECT_EQ(r.allows(spell({"Artifact"})), Match::Yes);
    EXPECT_EQ(r.allows(spell({"Creature"})), Match::No);
    EXPECT_EQ(r.allows(ability({"Artifact"})), Match::Yes);
    EXPECT_EQ(r.allows(ability({"Land"})), Match::No);
    // An ability of a card that is not on the battlefield does not count.
    EXPECT_NE(r.allows(ability({"Artifact"}, false)), Match::Yes);
}

TEST(MrestrictSpecTest, UnreadableTermNeverAnswersNo)
{
    const ManaRestriction r = ManaRestriction::parse(QStringLiteral("Spell.Creature,Mystery.Thing"));
    EXPECT_FALSE(r.isReadable());
    EXPECT_NE(r.allows(spell({"Sorcery"})), Match::No);
}

TEST(MrestrictSpecTest, TriggeredBonusWithRestrictionStaysManual)
{
    const CardScript s = CardScript::parse(
        QStringLiteral("Name:Test\nManaCost:2\nTypes:Artifact\n"
                       "T:Mode$ TapsForMana | ValidCard$ Land | Activator$ You | Execute$ M | Static$ True\n"
                       "SVar:M:DB$ Mana | Produced$ G | RestrictValid$ Spell.Creature\n"));
    const QList<ManaBonus> bonuses = manaBonuses(s.faces[0]);
    ASSERT_EQ(bonuses.size(), 1);
    EXPECT_TRUE(bonuses[0].unsupported.contains(QStringLiteral("param:RestrictValid")));
}
