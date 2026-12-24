// Host-stat X in a ChangesZone trigger's card selector: `ValidCard$ Creature.powerGTX` with `SVar:X:Count$CardPower`
// compares the moved creature's power with the watcher's own power. The selector keeps X; the server binds it to the
// watcher's power when it judges the event (server_trigger_offers.cpp).
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/trigger_spec.h>

using namespace rules;

namespace
{
bool supported(const QString &trigger, const QString &xSvar, QString *why = nullptr)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Creature Elf\nPT:1/1\n") + trigger +
                         QStringLiteral("\nSVar:TrigPut:DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | "
                                        "CounterNum$ 1\n") +
                         xSvar + QLatin1Char('\n');
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    if (s.abilities.isEmpty()) {
        return false;
    }
    if (why) {
        *why = s.abilities[0].reasons.join(QLatin1Char(',')) + QLatin1Char('/') + s.vetoReasons.join(QLatin1Char(','));
    }
    return s.abilities[0].supported;
}

const QString kTrigger = QStringLiteral(
    "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Creature.powerGTX | "
    "TriggerZones$ Battlefield | Execute$ TrigPut");
} // namespace

TEST(T8_595HostStatX, TriggerSelectorKeepsXWhenTheSVarReadsTheHostPower)
{
    QString why;
    EXPECT_TRUE(supported(kTrigger, QStringLiteral("SVar:X:Count$CardPower"), &why)) << why.toStdString();
}

TEST(T8_595HostStatX, ASelectorWithAnUnreadableXStaysManual)
{
    EXPECT_FALSE(supported(kTrigger, QStringLiteral("SVar:X:Count$DraftNotesHighest")));
}

TEST(T8_595HostStatX, ASelectorWithNoXSVarStaysManual)
{
    EXPECT_FALSE(supported(kTrigger, QStringLiteral("SVar:Q:Count$CardPower")));
}
