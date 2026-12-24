/** @file train_t8_629_zone_moves_with_counters_test.cpp
 *  @brief T8-629: zone moves that enter with counters of a fixed type: a targeted card returning from exile to the
 *  battlefield with counters (The Darkness Crystal), and a picked permanent exiled with a counter (The Master,
 *  Formed Anew). The server's planFromExile / planChosen already place the counters; these tests pin the reader.
 *  @ingroup Tests
 */

#include <gtest/gtest.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{
bool supported(const char *ability)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:B\nTypes:Sorcery\nA:SP$ ChangeZone | ") +
                         QString::fromLatin1(ability) + QLatin1Char('\n');
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.abilities.size() == 1 && s.abilities[0].supported;
}
} // namespace

TEST(ZoneMovesWithCounters, TargetedExileCardReturnsWithCounters)
{
    EXPECT_TRUE(supported("ValidTgts$ Creature.ExiledWithSource | TgtZone$ Exile | Tapped$ True | "
                          "WithCountersType$ P1P1 | WithCountersAmount$ 2 | GainControl$ True | Origin$ Exile | "
                          "Destination$ Battlefield"));
    EXPECT_TRUE(supported("ValidTgts$ Creature.YouOwn | TgtZone$ Exile | WithCountersType$ P1P1 | Origin$ Exile | "
                          "Destination$ Battlefield"));
}

TEST(ZoneMovesWithCounters, TargetedExileCardWithCountersStillRefusesOtherShapes)
{
    // Counters only mean something on the battlefield (or in exile); a hand or graveyard destination stays manual.
    EXPECT_FALSE(supported("ValidTgts$ Creature | TgtZone$ Exile | WithCountersType$ P1P1 | Origin$ Exile | "
                           "Destination$ Hand"));
    // A keyword counter on a returning card, and a zero amount, are not read.
    EXPECT_FALSE(supported("ValidTgts$ Creature | TgtZone$ Exile | WithCountersType$ DECAYED | Origin$ Exile | "
                           "Destination$ Battlefield"));
    EXPECT_FALSE(supported("ValidTgts$ Creature | TgtZone$ Exile | WithCountersType$ P1P1 | WithCountersAmount$ 0 | "
                           "Origin$ Exile | Destination$ Battlefield"));
}

TEST(ZoneMovesWithCounters, PickedPermanentIsExiledWithACounter)
{
    EXPECT_TRUE(supported("Origin$ Battlefield | Destination$ Exile | Hidden$ True | ChangeType$ Creature.YouCtrl | "
                          "WithCountersType$ TAKEOVER"));
    EXPECT_TRUE(supported("Origin$ Battlefield | Destination$ Exile | Hidden$ True | ChangeType$ Creature.YouCtrl | "
                          "WithCountersType$ TAKEOVER | WithCountersAmount$ 2"));
}

TEST(ZoneMovesWithCounters, PickedPermanentWithCountersToAnotherZoneStaysManual)
{
    EXPECT_FALSE(supported("Origin$ Battlefield | Destination$ Hand | Hidden$ True | ChangeType$ Creature.YouCtrl | "
                           "WithCountersType$ TAKEOVER"));
    EXPECT_FALSE(supported("Origin$ Battlefield | Destination$ Exile | Hidden$ True | ChangeType$ Creature.YouCtrl | "
                           "WithCountersAmount$ 0 | WithCountersType$ TAKEOVER"));
}
