// t8-612: `Event$ RemoveCounter` stun-counter protection (Fear of Sleep Paralysis) on made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
FaceSupport supportOf(const char *replacement)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Creature Bear\nPT:1/1\n") +
                         QString::fromLatin1(replacement) + QLatin1Char('\n');
    return checkSupport(CardScript::parse(text).faces[0]);
}

ReplacementSpec specOf(const char *replacement)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Creature Bear\nPT:1/1\n") +
                         QString::fromLatin1(replacement) + QLatin1Char('\n');
    const CardScript script = CardScript::parse(text);
    return ReplacementSpec::parse(script.faces[0], script.faces[0].replacements[0]);
}
} // namespace

TEST(T8_612StunRemoval, StunCountersOnOpponentPermanentsLineIsSupported)
{
    const char *line = "R:Event$ RemoveCounter | ActiveZones$ Battlefield | ValidCard$ Permanent.OppCtrl | "
                       "ValidCounterType$ STUN | Layer$ CantHappen | Description$ x";
    EXPECT_EQ(specOf(line).kind, ReplacementSpec::StunRemovalPrevention);
    EXPECT_FALSE(supportOf(line).vetoed);
}

TEST(T8_612StunRemoval, OtherCounterTypesAndShapesStayManual)
{
    EXPECT_TRUE(supportOf("R:Event$ RemoveCounter | ActiveZones$ Battlefield | ValidCard$ Permanent.OppCtrl | "
                          "ValidCounterType$ P1P1 | Layer$ CantHappen | Description$ x")
                    .vetoed);
    EXPECT_TRUE(supportOf("R:Event$ RemoveCounter | ActiveZones$ Graveyard | ValidCard$ Permanent.OppCtrl | "
                          "ValidCounterType$ STUN | Layer$ CantHappen | Description$ x")
                    .vetoed);
}
