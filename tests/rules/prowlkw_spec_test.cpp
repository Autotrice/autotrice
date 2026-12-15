// Prowl keyword: Prowl keyword
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/alt_cast_spec.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
bool supported(const char *ability, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") + QString::fromLatin1(ability) +
                         QLatin1Char('\n') + QString::fromLatin1(extra);
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.abilities.size() == 1 && s.abilities[0].supported;
}
} // namespace

namespace
{
CardFacts facts(const QStringList &types, bool changeling = false)
{
    CardFacts f;
    f.typesKnown = true;
    f.types = types;
    f.changeling = changeling;
    return f;
}
} // namespace

TEST(ProwlkwSpecTest, KeywordParsesAsAnAlternativeCost)
{
    const AltCastSpec spec = AltCastSpec::parse("Prowl:1 B");
    EXPECT_EQ(spec.kind, AltCastSpec::Prowl);
    EXPECT_TRUE(spec.isSupported());
    EXPECT_FALSE(AltCastSpec::parse("Prowl").isSupported()) << "no cost";
    EXPECT_FALSE(AltCastSpec::parse("Prowl:Sac<1/Creature>").isSupported()) << "non-mana cost stays manual";
}

TEST(ProwlkwSpecTest, KeywordIsRecognisedAndSupported)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:3 B\nTypes:Creature Goblin Rogue\nPT:2/2\nK:Prowl:1 B\n");
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    ASSERT_EQ(s.keywordLines.size(), 1);
    EXPECT_TRUE(s.keywordLines[0].recognised);
    EXPECT_TRUE(s.keywordLines[0].reasons.isEmpty());
    const QString bad =
        QStringLiteral("Name:Test\nManaCost:3 B\nTypes:Creature Goblin\nPT:2/2\nK:Prowl:Sac<1/Creature>\n");
    const FaceSupport b = checkSupport(CardScript::parse(bad).faces[0]);
    ASSERT_EQ(b.keywordLines.size(), 1);
    EXPECT_FALSE(b.keywordLines[0].reasons.isEmpty());
}

TEST(ProwlkwSpecTest, ForSpellListsTheProwlCostFromHandOnly)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:3 B\nTypes:Creature Goblin\nPT:2/2\nK:Prowl:B\n");
    const auto alts = AlternativeCostStatic::forSpell(CardScript::parse(text).faces[0]);
    ASSERT_EQ(alts.size(), 1);
    EXPECT_TRUE(alts[0].prowl);
    EXPECT_TRUE(alts[0].isSupported());
    EXPECT_EQ(alts[0].effectZone, QStringLiteral("Hand"));
}

TEST(ProwlkwSpecTest, HoldsOnASharedCreatureType)
{
    TurnHistory h;
    h.combatDamageTypesTaken[1] = {"Goblin"};
    EXPECT_EQ(prowlHolds(h, facts({"Creature", "Goblin", "Rogue"})), Match::Yes);
    EXPECT_EQ(prowlHolds(h, facts({"Creature", "Elf"})), Match::No);
    EXPECT_EQ(prowlHolds(TurnHistory(), facts({"Creature", "Goblin"})), Match::No);
}

TEST(ProwlkwSpecTest, ChangelingAndUnknownSources)
{
    TurnHistory any;
    any.combatDamageTypesTaken[0] = {kProwlAnyType};
    EXPECT_EQ(prowlHolds(any, facts({"Creature", "Elf"})), Match::Yes);
    EXPECT_EQ(prowlHolds(any, facts({"Creature"})), Match::No) << "no creature type to share";
    TurnHistory goblin;
    goblin.combatDamageTypesTaken[0] = {"Goblin"};
    EXPECT_EQ(prowlHolds(goblin, facts({"Creature", "Elf"}, true)), Match::Yes) << "a changeling spell shares any type";
    TurnHistory unknown;
    unknown.combatDamageTypesTaken[0] = {kProwlUnknownType};
    EXPECT_EQ(prowlHolds(unknown, facts({"Creature", "Elf"})), Match::Unknown);
    unknown.combatDamageTypesTaken[1] = {"Elf"};
    EXPECT_EQ(prowlHolds(unknown, facts({"Creature", "Elf"})), Match::Yes);
}
