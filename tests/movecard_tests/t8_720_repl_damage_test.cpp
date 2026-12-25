/** @file t8_720_repl_damage_test.cpp
 *  @brief t8-720: `Event$ DamageDone | Prevent$ True | RelativeToSource$ Creature.SharesColorWith` (Well-Laid Plans):
 *         the line is read, and only for a creature victim. Made-up card.
 *  @ingroup Tests
 */

#include <gtest/gtest.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/rules/script_support.h>

RNG_Abstract *rng = nullptr;

using namespace rules;

namespace
{
ReplacementSpec parseLine(const char *line)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1 W\nTypes:Enchantment\nR:") + QString::fromLatin1(line) +
                         QLatin1Char('\n');
    CardScript script = CardScript::parse(text);
    const CardFace &face = script.faces[0];
    return ReplacementSpec::parse(face, face.replacements[0]);
}
} // namespace

TEST(T8720ReplDamage, SharedColorPreventionIsReadAsAPermanentLine)
{
    const ReplacementSpec spec =
        parseLine("Event$ DamageDone | ActiveZones$ Battlefield | Prevent$ True | ValidTarget$ Creature | "
                  "ValidSource$ Creature.inZoneBattlefield | RelativeToSource$ Creature.SharesColorWith");
    EXPECT_TRUE(spec.prevention.present);
    EXPECT_TRUE(spec.prevention.sharesColorWithSource);
    EXPECT_TRUE(spec.prevention.permanentSupported());
}

TEST(T8720ReplDamage, OtherRelativeFormsStayUnsupported)
{
    const ReplacementSpec spec =
        parseLine("Event$ DamageDone | ActiveZones$ Battlefield | Prevent$ True | ValidTarget$ Creature | "
                  "ValidSource$ Creature | RelativeToSource$ Creature.Other");
    EXPECT_FALSE(spec.prevention.sharesColorWithSource);
    EXPECT_FALSE(spec.prevention.permanentSupported());
}

TEST(T8720ReplDamage, WholeCardIsNoLongerVetoed)
{
    const CardScript script = CardScript::parse(
        QStringLiteral("Name:Test\nManaCost:1 W\nTypes:Enchantment\n"
                       "R:Event$ DamageDone | ActiveZones$ Battlefield | Prevent$ True | ValidTarget$ Creature | "
                       "ValidSource$ Creature.inZoneBattlefield | RelativeToSource$ Creature.SharesColorWith\n"));
    const FaceSupport s = checkSupport(script.faces[0]);
    EXPECT_FALSE(s.vetoed) << s.vetoReasons.join(QLatin1Char(',')).toStdString();
}
