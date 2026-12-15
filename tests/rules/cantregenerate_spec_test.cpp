// Static CantRegenerate: Mode$ CantRegenerate statics are supported with a readable ValidCard$ selector.
// Anything the server can't read stays manual. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/cant_regenerate.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
FaceSupport check(const char *staticLine)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:2\nTypes:Enchantment\nS:") +
                         QString::fromLatin1(staticLine) + QLatin1Char('\n');
    return checkSupport(CardScript::parse(text).faces[0]);
}

bool supported(const char *staticLine)
{
    const FaceSupport s = check(staticLine);
    return !s.vetoedByStatic;
}
} // namespace

TEST(CantregenerateSpecTest, ValidCardSelectorIsSupported)
{
    EXPECT_TRUE(supported("Mode$ CantRegenerate | ValidCard$ Creature | Description$ Creatures can't be regenerated."));
    EXPECT_TRUE(supported("Mode$ CantRegenerate | ValidCard$ Creature.YouCtrl"));
    EXPECT_TRUE(supported("Mode$ CantRegenerate | ValidCard$ Creature.Other"));
    EXPECT_TRUE(supported("Mode$ CantRegenerate | ValidCard$ Card.Self"));
    EXPECT_TRUE(supported("Mode$ CantRegenerate"));
}

TEST(CantregenerateSpecTest, UnreadableFormsStayManual)
{
    EXPECT_FALSE(supported("Mode$ CantRegenerate | ValidCard$ Creature | Bogus$ x"));
    EXPECT_FALSE(supported("Mode$ CantRegenerate | ValidCard$ Creature | EffectZone$ Graveyard"));
    EXPECT_FALSE(supported("Mode$ CantRegenerate | ValidCard$ Creature.NoSuchProperty"));
}

TEST(CantregenerateSpecTest, ParseReadsTheSelector)
{
    const CantRegenerateStatic spec =
        CantRegenerateStatic::parse(ScriptAbility::parse("Mode$ CantRegenerate | ValidCard$ Creature.YouCtrl"));
    EXPECT_TRUE(spec.isSupported());
    EXPECT_TRUE(spec.hasCard);
    EXPECT_FALSE(CantRegenerateStatic::parse(ScriptAbility::parse("Mode$ CantAttach")).present);
}
