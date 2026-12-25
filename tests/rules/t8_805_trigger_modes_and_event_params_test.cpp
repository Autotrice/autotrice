// t8-805: a trigger an Animate or Effect grants may read the memory its own chain filled (Kellan, Predators' Hour).
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
FaceSupport grant(const char *chain)
{
    const QString text =
        QStringLiteral(
            "Name:Test\nManaCost:1 R\nTypes:Creature Scout\nPT:1/1\n"
            "A:AB$ Animate | Cost$ 1 R | Triggers$ Hit | Duration$ Permanent\n"
            "SVar:Hit:Mode$ DamageDone | ValidSource$ Card.Self | ValidTarget$ Player | CombatDamage$ True | "
            "Execute$ TrigExile | TriggerZones$ Battlefield | TriggerDescription$ Hit.\n") +
        QString::fromLatin1(chain);
    return checkSupport(CardScript::parse(text).faces[0]);
}

bool refusedAsRemembered(const FaceSupport &s)
{
    for (const AbilitySupport &a : s.abilities) {
        for (const QString &reason : a.reasons) {
            if (reason == QLatin1String("trigger:remembered")) {
                return true;
            }
        }
    }
    return false;
}
} // namespace

TEST(T8805GrantedTriggerMemory, ChainFilledMemoryIsReadAfterTheLinkThatMadeIt)
{
    const FaceSupport s =
        grant("SVar:TrigExile:DB$ Dig | Defined$ You | DigNum$ 1 | ChangeNum$ All | DestinationZone$ Exile | "
              "RememberChanged$ True | SubAbility$ DBEffect\n"
              "SVar:DBEffect:DB$ Effect | StaticAbilities$ STPlay | RememberObjects$ Remembered | "
              "ForgetOnMoved$ Exile | SubAbility$ DBCleanup\n"
              "SVar:STPlay:Mode$ Continuous | MayPlay$ True | Affected$ Card.IsRemembered | AffectedZone$ Exile | "
              "Description$ Play.\n"
              "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n");
    EXPECT_FALSE(refusedAsRemembered(s));
}

TEST(T8805GrantedTriggerMemory, ReadWithNothingRememberedEarlierStaysRefused)
{
    const FaceSupport s = grant("SVar:TrigExile:DB$ Effect | StaticAbilities$ STPlay | RememberObjects$ Remembered\n"
                                "SVar:STPlay:Mode$ Continuous | MayPlay$ True | Affected$ Card.IsRemembered | "
                                "AffectedZone$ Exile | Description$ Play.\n");
    EXPECT_TRUE(refusedAsRemembered(s));
}

TEST(T8805GrantedTriggerMemory, ExileFaceDownDigWithMayLookIsReadByTheEffectThatFollowsIt)
{
    // Predators' Hour: the server grants the play permission for a card exiled face down (grantsFor keeps a
    // face-down card that is in exile), so the chain is read.
    const FaceSupport s =
        grant("SVar:TrigExile:DB$ Dig | Defined$ You | DigNum$ 1 | ChangeNum$ All | DestinationZone$ Exile | "
              "ExileFaceDown$ True | WithMayLook$ True | RememberChanged$ True | SubAbility$ DBEffect\n"
              "SVar:DBEffect:DB$ Effect | StaticAbilities$ STPlay | RememberObjects$ Remembered | "
              "ForgetOnMoved$ Exile | SubAbility$ DBCleanup\n"
              "SVar:STPlay:Mode$ Continuous | MayPlay$ True | MayPlayIgnoreType$ True | Affected$ Card.IsRemembered | "
              "AffectedZone$ Exile | Description$ Play.\n"
              "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n");
    EXPECT_FALSE(refusedAsRemembered(s));
}

TEST(T8805GrantedTriggerMemory, ABlinkChainReadingItsOwnRememberedCardIsReadToo)
{
    // Lae'zel, Githyanki Warrior: the exile link remembers the card the return link then moves.
    const FaceSupport s =
        grant("SVar:TrigExile:DB$ ChangeZone | Defined$ Self | Origin$ Battlefield | Destination$ Exile | "
              "RememberChanged$ True | SubAbility$ DBReturn\n"
              "SVar:DBReturn:DB$ ChangeZone | Defined$ Remembered | Origin$ Exile | Destination$ Battlefield | "
              "SubAbility$ DBCleanup\n"
              "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n");
    EXPECT_FALSE(refusedAsRemembered(s));
}
