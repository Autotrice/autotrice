// t8-750: ChangeText ForbiddenNewTypes$ (Artificial Evolution) is read for a chosen creature type.
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
bool supported(const QString &ability)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:U\nTypes:Instant\nA:SP$ ") + ability + QLatin1Char('\n');
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.abilities.size() == 1 && s.abilities[0].supported;
}
const QString kTgt = QStringLiteral(
    "ChangeText | ValidTgts$ Card | TgtZone$ Stack,Battlefield | TgtPrompt$ Choose target | Duration$ Permanent | ");
} // namespace

TEST(T8_750ChangeTextKeys, ForbiddenNewTypesOnAChosenCreatureTypeIsRead)
{
    EXPECT_TRUE(supported(kTgt + QStringLiteral("ChangeTypeWord$ ChooseCreatureType ChooseCreatureType | "
                                                "ForbiddenNewTypes$ Wall")));
    EXPECT_TRUE(supported(kTgt + QStringLiteral("ChangeTypeWord$ ChooseCreatureType ChooseCreatureType | "
                                                "ForbiddenNewTypes$ Wall,Elf")));
}

TEST(T8_750ChangeTextKeys, ForbiddenNewTypesStaysManualElsewhere)
{
    EXPECT_FALSE(supported(kTgt + QStringLiteral("ChangeColorWord$ Choose Choose | ForbiddenNewTypes$ Wall")));
    EXPECT_FALSE(supported(kTgt + QStringLiteral("ChangeTypeWord$ ChooseBasicLandType ChooseBasicLandType | "
                                                 "ForbiddenNewTypes$ Wall")));
    // a fixed replacement is not a choice the key can limit
    EXPECT_FALSE(supported(kTgt + QStringLiteral("ChangeTypeWord$ ChooseCreatureType Vampire | "
                                                 "ForbiddenNewTypes$ Wall")));
    EXPECT_FALSE(supported(kTgt + QStringLiteral("ChangeTypeWord$ ChooseCreatureType ChooseCreatureType | "
                                                 "ForbiddenNewTypes$ ")));
}
