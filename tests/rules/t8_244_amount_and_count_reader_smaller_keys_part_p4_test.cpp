// TRAIN-T8-244-AMOUNT-AND-COUNT-READER-SMALLER-KEYS-PART-P4: Focused slice tests
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>
#include <string>

using namespace rules;

namespace
{
bool faceSupported(const char *text)
{
    const FaceSupport s = checkSupport(CardScript::parse(QString::fromLatin1(text)).faces[0]);
    if (s.abilities.isEmpty()) {
        return false;
    }
    for (const AbilitySupport &a : s.abilities) {
        if (!a.supported) {
            return false;
        }
    }
    return true;
}
} // namespace

TEST(T8244AmountAndCountReaderSmallerKeysPartP4Test, ConniveNumFromTriggerDamage)
{
    EXPECT_TRUE(faceSupported(
        "Name:Test Mask\nManaCost:2\nTypes:Artifact Equipment\n"
        "T:Mode$ DamageDone | ValidSource$ Creature.EquippedBy | ValidTarget$ Player | CombatDamage$ True | "
        "Execute$ TrigConnive | TriggerZones$ Battlefield\n"
        "SVar:TrigConnive:DB$ Connive | Defined$ TriggeredSourceLKICopy | ConniveNum$ X\n"
        "SVar:X:TriggerCount$DamageAmount\n"));
}

TEST(T8244AmountAndCountReaderSmallerKeysPartP4Test, ConniveNumDamageNeedsDamageTrigger)
{
    EXPECT_FALSE(faceSupported("Name:Test Mask\nManaCost:2\nTypes:Creature Bear\nPT:1/1\n"
                               "T:Mode$ ChangesZone | ValidCard$ Card.Self | Origin$ Any | Destination$ Battlefield | "
                               "Execute$ TrigConnive | TriggerZones$ Battlefield\n"
                               "SVar:TrigConnive:DB$ Connive | Defined$ Self | ConniveNum$ X\n"
                               "SVar:X:TriggerCount$DamageAmount\n"));
}

TEST(T8244AmountAndCountReaderSmallerKeysPartP4Test, LibrarySearchToTopRemembered)
{
    EXPECT_TRUE(faceSupported(
        "Name:Test Forger\nManaCost:3\nTypes:Artifact Equipment\n"
        "A:AB$ ChangeZone | Cost$ R W | ChangeType$ Instant.White+cmcLE4 | ChangeNum$ 1 | Origin$ Library | "
        "Destination$ Library | LibraryPosition$ 0 | RememberChanged$ True | Shuffle$ False | SubAbility$ CastFound\n"
        "SVar:CastFound:DB$ Play | Defined$ Remembered | Controller$ You | WithoutManaCost$ True | SubAbility$ "
        "YouShuffle\n"
        "SVar:YouShuffle:DB$ Shuffle | Defined$ You | SubAbility$ DBCleanup\n"
        "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"));
}

TEST(T8244AmountAndCountReaderSmallerKeysPartP4Test, SearchPositionRememberOnlyTopOrBottom)
{
    const char *tail = "SVar:CastFound:DB$ Play | Defined$ Remembered | Controller$ You | WithoutManaCost$ True | "
                       "SubAbility$ YouShuffle\n"
                       "SVar:YouShuffle:DB$ Shuffle | Defined$ You\n";
    const std::string base = "Name:T\nManaCost:3\nTypes:Artifact\nA:AB$ ChangeZone | Cost$ R | ChangeType$ Card | "
                             "ChangeNum$ 1 | Origin$ Library | Destination$ Library | RememberChanged$ True | "
                             "Shuffle$ False | SubAbility$ CastFound | LibraryPosition$ ";
    EXPECT_TRUE(faceSupported((base + "-1\n" + tail).c_str()));
    EXPECT_FALSE(faceSupported((base + "2\n" + tail).c_str()));
}
