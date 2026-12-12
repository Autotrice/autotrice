#include <gtest/gtest.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList reasonsOf(const QString &link)
{
    CardFace face;
    face.abilities.append(ScriptAbility::parse("SP$ Draw | NumCards$ 1 | SubAbility$ DBX"));
    face.svars.insert("DBX", link);
    return checkSupport(face).abilities[0].reasons;
}
} // namespace

TEST(ZoneStackOrigin, ExplicitSelfExileIsSupported)
{
    EXPECT_TRUE(reasonsOf("DB$ ChangeZone | Defined$ Self | Origin$ Stack | Destination$ Exile").isEmpty());
    EXPECT_TRUE(reasonsOf("DB$ ChangeZone | Origin$ Stack | Destination$ Exile | Defined$ Self").isEmpty());
}

TEST(ZoneStackOrigin, ExplicitSelfExileWithCounters)
{
    EXPECT_TRUE(reasonsOf("DB$ ChangeZone | Defined$ Self | Origin$ Stack | Destination$ Exile | "
                          "WithCountersType$ TIME | WithCountersAmount$ 3")
                    .isEmpty());
}

TEST(ZoneStackOrigin, OtherDefinedFromTheStackStaysManual)
{
    EXPECT_FALSE(reasonsOf("DB$ ChangeZone | Defined$ Parent | Origin$ Stack | Destination$ Hand").isEmpty());
    EXPECT_FALSE(reasonsOf("DB$ ChangeZone | Defined$ ReplacedCard | Origin$ Stack | Destination$ Exile").isEmpty());
}
