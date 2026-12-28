// Pump/PumpAll PumpZone$ for non-battlefield zones
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
bool supported(const char *ability, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") + QString::fromLatin1(ability) +
                         QLatin1Char('\n') + QString::fromLatin1(extra);
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.abilities.size() == 1 && s.abilities[0].supported;
}
} // namespace

TEST(PumpZoneSpecTest, PumpOffBattlefieldZonesSupported)
{
    for (const char *zone : {"Hand", "Graveyard", "Library", "Exile", "Hand,Graveyard", "Battlefield,Exile"}) {
        const std::string text = std::string("Pump | Defined$ Self | NumAtt$ 1 | PumpZone$ ") + zone;
        EXPECT_TRUE(supported(text.c_str())) << zone;
    }
}

TEST(PumpZoneSpecTest, PumpAllOffBattlefieldZonesSupported)
{
    for (const char *zone : {"Hand", "Graveyard", "Library", "Exile", "Hand,Graveyard"}) {
        const std::string text = std::string("PumpAll | ValidCards$ Creature.YouOwn | NumAtt$ 1 | PumpZone$ ") + zone;
        EXPECT_TRUE(supported(text.c_str())) << zone;
    }
}

TEST(PumpZoneSpecTest, PerpetualAndDurationsStillSupported)
{
    EXPECT_TRUE(supported("Pump | Defined$ Self | NumAtt$ 1 | PumpZone$ Hand | Duration$ Perpetual"));
    EXPECT_TRUE(supported("Pump | Defined$ Self | KW$ Haste | PumpZone$ Graveyard | Duration$ UntilEndOfTurn"));
}

TEST(PumpZoneSpecTest, StackIsReadAndUnknownZonesStayManual)
{
    // M5c: a Pump on a spell reads Stack; the command zone is not a pump zone.
    EXPECT_TRUE(supported("Pump | Defined$ Self | NumAtt$ 1 | PumpZone$ Stack"));
    EXPECT_TRUE(supported("Pump | Defined$ Self | NumAtt$ 1 | PumpZone$ Hand,Stack"));
    EXPECT_FALSE(supported("PumpAll | ValidCards$ Creature | NumAtt$ 1 | PumpZone$ Command"));
}

TEST(PumpZoneSpecTest, TargetedPumpOffBattlefieldStaysManual)
{
    EXPECT_FALSE(supported("Pump | ValidTgts$ Creature | TgtZone$ Hand | NumAtt$ 1 | PumpZone$ Hand"));
}

TEST(PumpZoneSpecTest, GrantedPersistUndyingMyriadAreSupported)
{
    for (const char *kw : {"Persist", "Undying", "Myriad"}) {
        const std::string one = std::string("Pump | ValidTgts$ Creature | KW$ ") + kw;
        EXPECT_TRUE(supported(one.c_str())) << kw;
        const std::string all = std::string("PumpAll | ValidCards$ Creature.YouCtrl | KW$ ") + kw;
        EXPECT_TRUE(supported(all.c_str())) << kw;
        const std::string self = std::string("Pump | Defined$ Self | KW$ ") + kw + " & Flying";
        EXPECT_TRUE(supported(self.c_str())) << kw;
    }
}

TEST(PumpZoneSpecTest, GrantedSuspendAndReboundReportTheirManualReason)
{
    // PUMP-KW-MANUAL: the keyword is granted (shown on the card); its cast permission or trigger is the player's to
    // apply, so the face no longer counts as automated.
    EXPECT_FALSE(supported("Pump | Defined$ Self | KW$ Suspend | PumpZone$ Exile | Duration$ Permanent"));
    EXPECT_FALSE(supported("Pump | ValidTgts$ Creature | KW$ Rebound"));
    EXPECT_TRUE(
        rules::checkAbilityLink(rules::ScriptAbility::parse(
                                    "SP$ Pump | Defined$ Self | KW$ Suspend | PumpZone$ Exile | Duration$ Permanent"))
            .contains(QStringLiteral("pump-kw-manual:Suspend")));
    EXPECT_TRUE(rules::checkAbilityLink(rules::ScriptAbility::parse("SP$ Pump | ValidTgts$ Creature | KW$ Rebound"))
                    .contains(QStringLiteral("pump-kw-manual:Rebound")));
    EXPECT_FALSE(supported("Pump | ValidTgts$ Creature | KW$ NotAKeyword"));
}
