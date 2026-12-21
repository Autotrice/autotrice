// Animate RemoveKeywords for non-combat keywords: Animate RemoveKeywords for non-combat keywords
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/animate_spec.h>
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

TEST(AnimateRemoveKeywordsSpecTest, NonCombatKeywordsAreSupported)
{
    for (const char *kw : {"Hexproof", "Shroud", "Indestructible", "Hexproof & Shroud", "Flying & Indestructible"}) {
        const std::string line =
            std::string("Animate | ValidTgts$ Creature | RemoveKeywords$ ") + kw + " | Duration$ Permanent";
        EXPECT_TRUE(supported(line.c_str())) << kw;
        const std::string eot = std::string("Animate | ValidTgts$ Creature | RemoveKeywords$ ") + kw;
        EXPECT_TRUE(supported(eot.c_str())) << kw;
    }
}

TEST(AnimateRemoveKeywordsSpecTest, ParsesIntoRemoveKeywords)
{
    const ScriptAbility ability =
        ScriptAbility::parse(QStringLiteral("AB$ Animate | Defined$ Self | RemoveKeywords$ Hexproof & Indestructible"));
    const AnimateSpec spec = AnimateSpec::parse(ability, {});
    EXPECT_TRUE(spec.unsupported.isEmpty());
    EXPECT_EQ(spec.removeKeywords, (QStringList{"Hexproof", "Indestructible"}));
}

TEST(AnimateRemoveKeywordsSpecTest, AnimateAllSupported)
{
    EXPECT_TRUE(supported("AnimateAll | ValidCards$ Creature.YouCtrl | RemoveKeywords$ Hexproof"));
}

TEST(AnimateRemoveKeywordsSpecTest, UnknownKeywordsStayManual)
{
    // ANIM-SPEC-KEYS: any keyword the walk carries is removable, parameterised forms included (Banding is a plain
    // keyword, Protection:Card.Red is matched by keywordRemovalMatches).
    EXPECT_TRUE(supported("Animate | ValidTgts$ Creature | RemoveKeywords$ Hexproof & Banding"));
    EXPECT_TRUE(supported("Animate | ValidTgts$ Creature | RemoveKeywords$ Protection:Card.Red"));
    // An enchant restriction is not one of the walk's keywords, and another unread key stays manual.
    EXPECT_FALSE(supported("Animate | ValidTgts$ Creature | RemoveKeywords$ Enchant:Creature"));
    EXPECT_FALSE(supported("Animate | ValidTgts$ Creature | RemoveKeywords$ Hexproof | staticAbilities$ X"));
}
