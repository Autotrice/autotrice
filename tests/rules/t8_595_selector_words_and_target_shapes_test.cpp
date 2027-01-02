// Host-stat X in a ChangesZone trigger's card selector: `ValidCard$ Creature.powerGTX` with `SVar:X:Count$CardPower`
// compares the moved creature's power with the watcher's own power. The selector keeps X; the server binds it to the
// watcher's power when it judges the event (server_trigger_offers.cpp).
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/trigger_spec.h>
#include <libcockatrice/rules/valid_selector.h>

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

// `ControlledBy Player.wasDealtCombatDamageThisTurnBy <sel> GE<n>`: the controller was dealt combat damage by
// at least n matching creatures. The server fills CardFacts::controllerDamagers from the damage record.
namespace
{
CardFacts attackerFacts(bool pirate)
{
    CardFacts f;
    f.typesKnown = true;
    f.types = {QStringLiteral("Creature"), pirate ? QStringLiteral("Pirate") : QStringLiteral("Elf")};
    return f;
}
const QString kDamaged = QStringLiteral("Permanent.nonLand+ControlledBy Player.wasDealtCombatDamageThisTurnBy "
                                        "Creature.Pirate GE3");
} // namespace

TEST(T8_595DamagedController, ScriptIsSupported)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Creature Human Pirate\nPT:3/3\n"
                                        "T:Mode$ Phase | Phase$ End of Turn | ValidPlayer$ You | TriggerZones$ "
                                        "Battlefield | Execute$ TrigGainCtrl\n"
                                        "SVar:TrigGainCtrl:DB$ GainControl | ValidTgts$ ") +
                         kDamaged + QStringLiteral("\n");
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    ASSERT_FALSE(s.abilities.isEmpty());
    for (const auto &a : s.abilities) {
        EXPECT_TRUE(a.supported) << a.reasons.join(QLatin1Char(',')).toStdString();
    }
}

TEST(T8_595DamagedController, MatchesOnlyAfterEnoughPirates)
{
    const ValidSelector sel = ValidSelector::parse(kDamaged);
    ASSERT_TRUE(sel.isSupported());
    CardFacts target;
    target.typesKnown = true;
    target.types = {QStringLiteral("Creature")};
    target.controllerId = 1;
    EXPECT_EQ(sel.matches(target), Match::Unknown); // history not read
    target.controllerDamagersKnown = true;
    target.mutableCold().controllerDamagers = {attackerFacts(true), attackerFacts(true), attackerFacts(false)};
    EXPECT_EQ(sel.matches(target), Match::No);
    target.mutableCold().controllerDamagers.push_back(attackerFacts(true));
    EXPECT_EQ(sel.matches(target), Match::Yes);
}
