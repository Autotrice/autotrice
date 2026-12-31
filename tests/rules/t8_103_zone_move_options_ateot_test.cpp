// t8-103 zone-move options: AtEOT.
// One shared end-step reader for every ChangeZone-family option: TokenEffect::endStepFromName names the action
// (return to hand, sacrifice at the next upkeep, ...) and the server's EndStepDuty runs it. Scripts are made-up cards.

#include "test_helpers.h"

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/token_effect.h>

using namespace rules;

namespace
{
using rules_test::abilitySupport;

using rules_test::first_ability::supported;

QStringList reasons(const char *ability, const char *extra = "")
{
    return abilitySupport(ability, extra).reasons;
}
} // namespace

TEST(T8_103ZoneMoveOptionsAtEot, EndStepNamesAreSharedByEveryKey)
{
    // The words every AtEOT reader (Token/Animate/ChangeZone/CopyPermanent/Pump/EndOfTurn) resolves through.
    EXPECT_EQ(TokenEffect::endStepFromName(QStringLiteral("Hand")), TokenEffect::EndStep::ReturnToHand);
    EXPECT_EQ(TokenEffect::endStepFromName(QStringLiteral("SacrificeUpkeep")), TokenEffect::EndStep::SacrificeUpkeep);
    // SacrificeCtrl is the same action as Sacrifice.
    EXPECT_EQ(TokenEffect::endStepFromName(QStringLiteral("SacrificeCtrl")), TokenEffect::EndStep::Sacrifice);
    // A library shuffle is still no action the duty runner knows.
    EXPECT_EQ(TokenEffect::endStepFromName(QStringLiteral("Library")), TokenEffect::EndStep::None);
}

TEST(T8_103ZoneMoveOptionsAtEot, ChangeZoneReturnsThePermanentAtTheEndStep)
{
    // Greasefang/Ilharg/Anzrag: a reanimation or sneak whose permanent goes back to hand at the next end step.
    EXPECT_TRUE(supported("ChangeZone | Origin$ Graveyard | Destination$ Battlefield | ValidTgts$ Creature | "
                          "RememberChanged$ True | AtEOT$ Hand"));
    // Not onto the battlefield: there is no permanent to return.
    EXPECT_FALSE(supported("ChangeZone | Origin$ Battlefield | Destination$ Graveyard | Defined$ Remembered | "
                           "AtEOT$ Hand"));
}

TEST(T8_103ZoneMoveOptionsAtEot, ChangeZoneAllReturnsEveryMovedPermanent)
{
    EXPECT_TRUE(
        supported("ChangeZoneAll | ChangeType$ Creature | Origin$ Graveyard | Destination$ Battlefield | AtEOT$ Hand"));
}

TEST(T8_103ZoneMoveOptionsAtEot, AnimateReturnsThePermanentAtTheEndStep)
{
    // Cauldron Dance: haste for good, back to hand at the next end step.
    EXPECT_TRUE(supported("Animate | ValidTgts$ Creature | Keywords$ Haste | Duration$ Permanent | AtEOT$ Hand"));
    // The sacrifice form was already read and keeps working.
    EXPECT_TRUE(
        supported("Animate | ValidTgts$ Creature | Keywords$ Haste | Duration$ Permanent | AtEOT$ SacrificeCtrl"));
}

TEST(T8_103ZoneMoveOptionsAtEot, AnimateAllLeavesOneDutyPerPermanent)
{
    // The server arms one duty per animated permanent, so a mass animation runs like a single one.
    EXPECT_TRUE(supported("AnimateAll | ValidCards$ Creature | Keywords$ Haste | AtEOT$ Exile"));
}

TEST(T8_103ZoneMoveOptionsAtEot, CopyPermanentSacrificesAtTheNextUpkeep)
{
    // Firion: the token copy is sacrificed at the beginning of the next upkeep.
    EXPECT_TRUE(supported("CopyPermanent | ValidTgts$ Creature | AtEOT$ SacrificeUpkeep"));
}

TEST(T8_103ZoneMoveOptionsAtEot, PumpReturnsThePermanentAtTheEndStep)
{
    EXPECT_TRUE(supported("Pump | ValidTgts$ Creature | NumAtt$ +1 | AtEOT$ Hand"));
}

TEST(T8_103ZoneMoveOptionsAtEot, EffectCombatFormAtEotStaysManual)
{
    // t8-624: the Effect link reads Exile / Sacrifice / Destroy; the combat forms are still manual.
    const QStringList why = reasons(
        "Effect | StaticAbilities$ CanAttack | AtEOT$ ExileCombat",
        "SVar:CanAttack:Mode$ CanAttackDefender | ValidCard$ Card.EffectSource | Description$ It can attack.\n");
    EXPECT_TRUE(why.contains(QStringLiteral("param:Effect.AtEOT"))) << why.join(QLatin1Char(',')).toStdString();
}
