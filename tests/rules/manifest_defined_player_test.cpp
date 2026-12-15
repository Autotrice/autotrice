// Manifest DefinedPlayer$ You / TargetedController (the controller of an earlier link's target).

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

TEST(ManifestDefinedPlayer, TargetedControllerAfterTargetedLink)
{
    CardFace face;
    face.abilities.append(ScriptAbility::parse("SP$ ChangeZone | Origin$ Battlefield | Destination$ Exile | "
                                               "ValidTgts$ Creature | SubAbility$ DBManifest"));
    face.svars.insert("DBManifest", "DB$ Manifest | DefinedPlayer$ TargetedController");
    EXPECT_TRUE(checkSupport(face).abilities[0].supported);
}

TEST(ManifestDefinedPlayer, TargetedControllerNeedsATarget)
{
    CardFace face;
    face.abilities.append(ScriptAbility::parse("SP$ Manifest | DefinedPlayer$ TargetedController"));
    EXPECT_FALSE(checkSupport(face).abilities[0].supported);

    CardFace dread;
    dread.abilities.append(ScriptAbility::parse("SP$ ManifestDread | DefinedPlayer$ TargetedController"));
    EXPECT_FALSE(checkSupport(dread).abilities[0].supported);
}

TEST(ManifestDefinedPlayer, TargetedControllerRejectedWhenSubAbilityHasOwnValidTgts)
{
    CardFace face;
    face.abilities.append(ScriptAbility::parse("SP$ ChangeZone | Origin$ Battlefield | Destination$ Exile | "
                                               "ValidTgts$ Creature | SubAbility$ DBManifest"));
    face.svars.insert("DBManifest", "DB$ Manifest | ValidTgts$ Player | DefinedPlayer$ TargetedController");
    EXPECT_FALSE(checkSupport(face).abilities[0].supported);

    CardFace dread;
    dread.abilities.append(ScriptAbility::parse("SP$ ChangeZone | Origin$ Battlefield | Destination$ Exile | "
                                                "ValidTgts$ Creature | SubAbility$ DBDread"));
    dread.svars.insert("DBDread", "DB$ ManifestDread | ValidTgts$ Player | DefinedPlayer$ TargetedController");
    EXPECT_FALSE(checkSupport(dread).abilities[0].supported);
}

TEST(ManifestDefinedPlayer, DreadAndIncubateDefinedPlayerRules)
{
    CardFace dreadAfterTarget;
    dreadAfterTarget.abilities.append(ScriptAbility::parse("SP$ ChangeZone | Origin$ Battlefield | Destination$ Exile | "
                                                           "ValidTgts$ Creature | SubAbility$ DBDread"));
    dreadAfterTarget.svars.insert("DBDread", "DB$ ManifestDread | DefinedPlayer$ TargetedController");
    EXPECT_TRUE(checkSupport(dreadAfterTarget).abilities[0].supported);

    CardFace dreadYou;
    dreadYou.abilities.append(ScriptAbility::parse("SP$ ManifestDread | DefinedPlayer$ You"));
    EXPECT_TRUE(checkSupport(dreadYou).abilities[0].supported);

    CardFace incubateYou;
    incubateYou.abilities.append(ScriptAbility::parse("SP$ Incubate | Amount$ 2 | DefinedPlayer$ You"));
    EXPECT_FALSE(checkSupport(incubateYou).abilities[0].supported);
}

TEST(ManifestDefinedPlayer, YouAllowedOtherFormsManual)
{
    CardFace you;
    you.abilities.append(ScriptAbility::parse("SP$ Manifest | DefinedPlayer$ You"));
    EXPECT_TRUE(checkSupport(you).abilities[0].supported);

    CardFace other;
    other.abilities.append(ScriptAbility::parse("SP$ Manifest | DefinedPlayer$ ChosenPlayer"));
    EXPECT_FALSE(checkSupport(other).abilities[0].supported);
}
