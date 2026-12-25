// t8-779: ChangeZone AdditionalActivationZone (an ability that also works from a second zone).
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
bool supportedAb(const char *ability)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Creature Bear\nPT:2/1\nA:AB$ ") +
                         QString::fromLatin1(ability) + QLatin1Char('\n');
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.abilities.size() == 1 && s.abilities[0].supported;
}
} // namespace

TEST(T8779ChangeZoneSingletonsSpecTest, AdditionalActivationZoneNamedZoneIsAutomated)
{
    EXPECT_TRUE(supportedAb("ChangeZone | Cost$ 2 G | ValidTgts$ Creature | Origin$ Battlefield | Destination$ Hand | "
                            "ActivationZone$ Graveyard | AdditionalActivationZone$ Exile"));
}

TEST(T8779ChangeZoneSingletonsSpecTest, AdditionalActivationZoneUnknownZoneStaysManual)
{
    EXPECT_FALSE(supportedAb("ChangeZone | Cost$ 2 G | ValidTgts$ Creature | Origin$ Battlefield | Destination$ Hand | "
                             "ActivationZone$ Graveyard | AdditionalActivationZone$ Nowhere"));
}
