// CopyPermanent: Defined Targeted copies an earlier link's target; Defined TriggeredCards copies a batch.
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

// Defined$ Targeted with no ValidTgts$ copies the permanent an earlier link of the chain targeted.
TEST(CopypermanentDefinedSpecTest, TargetedFromParentLinkSupported)
{
    EXPECT_TRUE(supported("Tap | ValidTgts$ Creature | SubAbility$ DBCopy",
                          "SVar:DBCopy:DB$ CopyPermanent | Defined$ Targeted"));
    EXPECT_TRUE(supported("Tap | ValidTgts$ Creature | SubAbility$ DBCopy",
                          "SVar:DBCopy:DB$ CopyPermanent | Defined$ Targeted | TokenTapped$ True"));
}

TEST(CopypermanentDefinedSpecTest, TargetedWithoutAnyTargetStaysManual)
{
    EXPECT_FALSE(supported("CopyPermanent | Defined$ Targeted"));
    EXPECT_FALSE(
        supported("Draw | NumCards$ 1 | SubAbility$ DBCopy", "SVar:DBCopy:DB$ CopyPermanent | Defined$ Targeted"));
}

TEST(CopypermanentDefinedSpecTest, TargetedFromParentStillRefusesAttackingAndControllerPlayer)
{
    EXPECT_FALSE(supported("Tap | ValidTgts$ Creature | SubAbility$ DBCopy",
                           "SVar:DBCopy:DB$ CopyPermanent | Defined$ Targeted | TokenAttacking$ True"));
    EXPECT_FALSE(supported("Tap | ValidTgts$ Creature | SubAbility$ DBCopy",
                           "SVar:DBCopy:DB$ CopyPermanent | Defined$ Targeted | Controller$ TargetedPlayer"));
}

// TokenAttacking$ is refused only for the copy-from-parent form; with its own ValidTgts$ it is still supported.
TEST(CopypermanentDefinedSpecTest, AttackingOnlyRefusedForTargetedFromParent)
{
    EXPECT_TRUE(supported("CopyPermanent | ValidTgts$ Creature | TokenAttacking$ True"));
    EXPECT_TRUE(supported("CopyPermanent | Defined$ Self | TokenAttacking$ True"));
    EXPECT_FALSE(supported("CopyPermanent | Defined$ Targeted | TokenAttacking$ True"));
    EXPECT_FALSE(supported("Tap | ValidTgts$ Creature | SubAbility$ DBCopy",
                           "SVar:DBCopy:DB$ CopyPermanent | Defined$ Targeted | TokenAttacking$ True | "
                           "TokenTapped$ True"));
}

TEST(CopypermanentDefinedSpecTest, OwnTargetStillSupported)
{
    EXPECT_TRUE(supported("CopyPermanent | ValidTgts$ Creature | Defined$ Targeted"));
    EXPECT_TRUE(supported("CopyPermanent | ValidTgts$ Creature"));
}

// Defined$ TriggeredCards needs a ChangesZoneAll trigger; its Controller$ stays manual.
TEST(CopypermanentDefinedSpecTest, TriggeredCardsNeedsBatchTrigger)
{
    const auto supportOf = [](const char *trigger) {
        const QString text = QStringLiteral("Name:T\nManaCost:1\nTypes:Creature Human\nPT:1/1\n") +
                             QString::fromLatin1(trigger) + QLatin1Char('\n');
        const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
        for (const AbilitySupport &a : s.abilities) {
            if (a.source.startsWith("T:")) {
                return a.supported;
            }
        }
        return false;
    };
    EXPECT_TRUE(supportOf("T:Mode$ ChangesZoneAll | ValidCards$ Card.token+OppCtrl | Origin$ Any | "
                          "Destination$ Battlefield | TriggerZones$ Battlefield | Execute$ C\n"
                          "SVar:C:DB$ CopyPermanent | Defined$ TriggeredCards | TokenTapped$ True"));
    EXPECT_FALSE(supportOf("T:Mode$ ChangesZoneAll | ValidCards$ Card.token+OppCtrl | Origin$ Any | "
                           "Destination$ Battlefield | TriggerZones$ Battlefield | Execute$ C\n"
                           "SVar:C:DB$ CopyPermanent | Defined$ TriggeredCards | Controller$ You"));
    EXPECT_FALSE(supportOf("T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | "
                           "TriggerZones$ Battlefield | Execute$ C\n"
                           "SVar:C:DB$ CopyPermanent | Defined$ TriggeredCards"));
}
