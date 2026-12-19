#include <gtest/gtest.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList reasonsOf(const QString &link, const char *parent = "SP$ Draw | NumCards$ 1 | SubAbility$ DBX")
{
    CardFace face;
    face.abilities.append(ScriptAbility::parse(QString::fromLatin1(parent)));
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

TEST(ZoneStackOrigin, ParentFromTheStackIsSupported)
{
    // B4: the resolving spell moves itself.
    EXPECT_TRUE(reasonsOf("DB$ ChangeZone | Defined$ Parent | Origin$ Stack | Destination$ Hand").isEmpty());
}

TEST(ZoneStackOrigin, SelfExileCanRememberTheSpell)
{
    EXPECT_TRUE(reasonsOf("DB$ ChangeZone | Defined$ Parent | Origin$ Stack | Destination$ Exile | "
                          "RememberChanged$ True")
                    .isEmpty());
}

TEST(ZoneStackOrigin, NamedSpellsFromTheStackAreSupported)
{
    // L474: an earlier target or the spell a SpellCast trigger is about.
    const char *targetedParent = "SP$ TargetOnly | ValidTgts$ Card | SubAbility$ DBX";
    EXPECT_TRUE(
        reasonsOf("DB$ ChangeZone | Defined$ Targeted | Origin$ Stack | Destination$ Hand", targetedParent).isEmpty())
        << reasonsOf("DB$ ChangeZone | Defined$ Targeted | Origin$ Stack | Destination$ Hand", targetedParent)
               .join(QLatin1Char(','))
               .toStdString();
    EXPECT_TRUE(
        reasonsOf("DB$ ChangeZone | Defined$ TriggeredSpellAbility | Origin$ Stack | Destination$ Exile").isEmpty());
}

TEST(ZoneStackOrigin, OtherDefinedFromTheStackStaysManual)
{
    EXPECT_FALSE(reasonsOf("DB$ ChangeZone | Defined$ ReplacedCard | Origin$ Stack | Destination$ Exile").isEmpty());
    // A spell is not put onto the battlefield off the stack.
    EXPECT_FALSE(reasonsOf("DB$ ChangeZone | Defined$ Targeted | Origin$ Stack | Destination$ Battlefield",
                           "SP$ TargetOnly | ValidTgts$ Card | SubAbility$ DBX")
                     .isEmpty());
}
