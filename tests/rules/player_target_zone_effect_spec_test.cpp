/** @file player_target_zone_effect_spec_test.cpp
 *  @brief M2-1: player targets on ChangeZone and Effect. Scripts are made-up cards.
 *  @ingroup Tests
 */

#include <QString>
#include <QStringList>
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList reasonsOf(const QString &api, const char *ability)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") + api + QStringLiteral(" | ") +
                         QString::fromLatin1(ability) + QLatin1Char('\n');
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.abilities.size() == 1 ? s.abilities[0].reasons : QStringList{QStringLiteral("no ability")};
}

QStringList zoneReasons(const char *ability)
{
    return reasonsOf(QStringLiteral("ChangeZone"), ability);
}

QStringList effectReasons(const char *ability)
{
    return reasonsOf(QStringLiteral("Effect"), ability);
}

const char *kHandOrGrave = "Origin$ Hand,Graveyard | Destination$ Exile | ValidTgts$ Opponent | "
                           "DefinedPlayer$ Targeted | Chooser$ You | ChangeType$ Card.nonLand | ChangeNum$ 1";
const char *kAnyRemember = "ValidTgts$ Any | RememberObjects$ Targeted | StaticAbilities$ Mark | Duration$ EndOfTurn";
} // namespace

TEST(PlayerTargetZoneEffectSpecTest, HandOrGraveyardPickOnATargetPlayerIsSupported)
{
    EXPECT_TRUE(zoneReasons(kHandOrGrave).isEmpty());
    // The hand-only form was already supported before this slice.
    EXPECT_TRUE(zoneReasons("Origin$ Hand | Destination$ Exile | ValidTgts$ Opponent | DefinedPlayer$ Targeted | "
                            "Chooser$ You | ChangeType$ Card.nonLand | ChangeNum$ 1")
                    .isEmpty());
    // Q2a also supports searching the target's hand, graveyard, and library into exile.
    EXPECT_TRUE(zoneReasons("Origin$ Hand,Graveyard,Library | Destination$ Exile | ValidTgts$ Opponent | "
                            "DefinedPlayer$ Targeted | Chooser$ You | ChangeType$ Card.nonLand | ChangeNum$ 1")
                    .isEmpty());
}

TEST(PlayerTargetZoneEffectSpecTest, HandOrGraveyardPickStaysManualForOtherShapes)
{
    // Only exile is carried out; another destination or an entering-state parameter stays manual.
    EXPECT_FALSE(zoneReasons("Origin$ Hand,Graveyard | Destination$ Battlefield | ValidTgts$ Opponent | "
                             "DefinedPlayer$ Targeted | Chooser$ You | ChangeType$ Card.nonLand | ChangeNum$ 1")
                     .isEmpty());
    EXPECT_FALSE(
        zoneReasons((QString::fromLatin1(kHandOrGrave) + QStringLiteral(" | Tapped$ True")).toLatin1()).isEmpty());
    EXPECT_FALSE(zoneReasons((QString::fromLatin1(kHandOrGrave) + QStringLiteral(" | Bogus$ 1")).toLatin1()).isEmpty());
    // Including another zone such as Battlefield stays manual.
    EXPECT_FALSE(zoneReasons("Origin$ Hand,Graveyard,Battlefield | Destination$ Exile | ValidTgts$ Opponent | "
                             "DefinedPlayer$ Targeted | Chooser$ You | ChangeType$ Card.nonLand | ChangeNum$ 1")
                     .isEmpty());
}

TEST(PlayerTargetZoneEffectSpecTest, AnyTargetRememberedByAnEffectIsSupported)
{
    const QStringList r = effectReasons(kAnyRemember);
    EXPECT_FALSE(r.contains(QStringLiteral("valid:Player")));
}

TEST(PlayerTargetZoneEffectSpecTest, AnyTargetStaysManualWhenACardLeavingIsWatched)
{
    EXPECT_TRUE(
        effectReasons((QString::fromLatin1(kAnyRemember) + QStringLiteral(" | ExileOnMoved$ Battlefield")).toLatin1())
            .contains(QStringLiteral("valid:Player")));
}
