/** @file t5_api_airbend_spec_test.cpp
 *  @brief Airbend: the API, its target forms and the parameters it refuses.
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
bool supported(const char *ability, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:U\nTypes:Instant\nA:SP$ ") + QString::fromLatin1(ability) +
                         QLatin1Char('\n') + QString::fromLatin1(extra);
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.abilities.size() == 1 && s.abilities[0].supported;
}
} // namespace

TEST(Airbend, TargetFormsAreSupported)
{
    EXPECT_TRUE(supported("Airbend | ValidTgts$ Permanent.nonLand | TgtPrompt$ Select target nonland permanent"));
    EXPECT_TRUE(supported("Airbend | ValidTgts$ Creature | TargetMin$ 0 | TargetMax$ 1"));
    EXPECT_TRUE(
        supported("Airbend | ValidTgts$ Creature.Other,Card.inZoneStack | TgtZone$ Battlefield,Stack | TargetMin$ 0"));
    EXPECT_TRUE(supported("Airbend | Defined$ Valid Creature.NotDefinedTargeted"));
    // TargetMax$ as a computed SVar is read with the face's SVars.
    EXPECT_TRUE(supported("Airbend | ValidTgts$ Permanent.nonLand+YouCtrl | TargetMin$ 0 | TargetMax$ MaxTgts",
                          "SVar:MaxTgts:Count$Valid Permanent.nonLand+YouCtrl\n"));
}

TEST(Airbend, RefusesWhatItCannotRead)
{
    EXPECT_FALSE(supported("Airbend | ValidTgts$ Player"));
    EXPECT_FALSE(supported("Airbend"));
    EXPECT_FALSE(supported("Airbend | ValidTgts$ Creature | TgtZone$ Graveyard"));
    EXPECT_FALSE(supported("Airbend | ValidTgts$ Creature | Duration$ Permanent"));
}
