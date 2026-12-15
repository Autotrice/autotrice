// A1: targets:none in flashback_grant.cpp: a Pump that gives Flashback with no ValidTgts$ reads its card from
// `Defined$` (Self, Targeted, Remembered, TriggeredCard). Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList reasons(const char *ability)
{
    return checkAbilityLink(ScriptAbility::parse(QString::fromLatin1(ability)));
}
const char *kTail = " | PumpZone$ Graveyard | KW$ Flashback";
QStringList pump(const char *head)
{
    return reasons((QString::fromLatin1(head) + QString::fromLatin1(kTail)).toLatin1().constData());
}
} // namespace

TEST(TargetsNoneFlashbackSpecTest, UntargetedDefinedFormsAreSupported)
{
    EXPECT_TRUE(pump("SP$ Pump | Defined$ Self").isEmpty());
    EXPECT_TRUE(pump("SP$ Pump | Defined$ Targeted").isEmpty());
    EXPECT_TRUE(pump("SP$ Pump | Defined$ Remembered").isEmpty());
}

TEST(TargetsNoneFlashbackSpecTest, NoCardNamedReadsAsSelf)
{
    // The parser writes a missing Defined$ out as Self, so a bare flashback grant is the Self form.
    EXPECT_TRUE(pump("SP$ Pump").isEmpty());
}

TEST(TargetsNoneFlashbackSpecTest, OtherDefinedFormsStayManual)
{
    for (const char *head :
         {"SP$ Pump | Defined$ Equipped", "SP$ Pump | Defined$ Imprinted", "SP$ Pump | Defined$ You"}) {
        EXPECT_FALSE(pump(head).isEmpty()) << head;
    }
}

TEST(TargetsNoneFlashbackSpecTest, TargetedFormIsUnchanged)
{
    EXPECT_TRUE(
        reasons("SP$ Pump | ValidTgts$ Sorcery.YouCtrl | TgtZone$ Graveyard | PumpZone$ Graveyard | KW$ Flashback")
            .isEmpty());
}

TEST(TargetsNoneFlashbackSpecTest, TriggeredCardIsSupportedWhereATriggerFillsIt)
{
    const char *script = "Name:Test Watcher\nManaCost:2\nTypes:Creature Test\nPT:1/1\n"
                         "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Creature.YouCtrl | "
                         "TriggerZones$ Battlefield | Execute$ TrigGrant\n"
                         "SVar:TrigGrant:DB$ Pump | Defined$ TriggeredCard | PumpZone$ Graveyard | KW$ Flashback\n";
    const FaceSupport s = checkSupport(CardScript::parse(QString::fromLatin1(script)).faces[0]);
    EXPECT_FALSE(s.vetoed);
    EXPECT_FALSE(s.abilities.isEmpty());
    for (const auto &entry : s.abilities) {
        EXPECT_TRUE(entry.supported) << entry.reasons.join(',').toStdString();
    }
}
