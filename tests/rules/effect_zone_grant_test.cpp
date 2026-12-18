/** @file effect_zone_grant_test.cpp
 *  @brief EffectZone$ on keyword and ability grants: only the zones the server reads hosts from are supported.
 *  @ingroup Tests
 */

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/keyword_grant.h>

using namespace rules;

namespace
{

KeywordGrant grantIn(const QString &zones)
{
    return KeywordGrant::parse(ScriptAbility::parse(
        QStringLiteral("Mode$ Continuous | Affected$ Creature.YouCtrl | AddKeyword$ Flying | EffectZone$ ") + zones));
}

} // namespace

TEST(EffectZoneGrant, GraveyardAndExileHostsAreSupported)
{
    EXPECT_TRUE(grantIn("Battlefield").supported());
    EXPECT_TRUE(grantIn("Graveyard").supported());
    EXPECT_TRUE(grantIn("Exile").supported());
    EXPECT_TRUE(grantIn("Exile,Graveyard").supported());
    EXPECT_TRUE(grantIn("Command").supported());
    EXPECT_TRUE(grantIn("Battlefield,Command").supported());
}

TEST(EffectZoneGrant, ZonesTheServerDoesNotReadStayManual)
{
    for (const char *zone : {"Stack", "All", "Hand", "Battlefield,Stack"}) {
        EXPECT_TRUE(grantIn(zone).unsupported.contains(QStringLiteral("param:EffectZone"))) << zone;
    }
}
