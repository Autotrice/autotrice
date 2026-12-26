// T8-168: card-valued references, CloneTarget.
// `CloneTarget$ Valid <selector>` names the permanents that become a copy. The card they copy is
// named elsewhere on the link: this link's own target, or the target an earlier link of the chain
// chose (`Defined$ Targeted`). The selector goes through the shared DefinedSpec/ValidSelector
// vocabulary, and the optional "you may" form asks the caster before anything changes.
// Scripts are made-up cards modelled on Absorb Identity, Naga Fleshcrafter and Infinite Reflection.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
FaceSupport checkFace(const QString &script)
{
    return checkSupport(CardScript::parse(script).faces[0]);
}

AbilitySupport firstAbility(const QString &script)
{
    const FaceSupport support = checkFace(script);
    return support.abilities.isEmpty() ? AbilitySupport() : support.abilities[0];
}

QString reasonsOf(const QString &script)
{
    const AbilitySupport ability = firstAbility(script);
    return ability.reasons.isEmpty() ? QStringLiteral("<none>") : ability.reasons.join(QLatin1Char(','));
}

bool supported(const QString &script)
{
    return firstAbility(script).supported;
}

bool hasReason(const QString &script, const QString &reason)
{
    return firstAbility(script).reasons.contains(reason);
}

const char *kAbsorbIdentity =
    "Name:Absorb Test\nManaCost:1 U\nTypes:Instant\n"
    "A:SP$ ChangeZone | ValidTgts$ Creature | Origin$ Battlefield | Destination$ Hand | SubAbility$ CloneArmy\n"
    "SVar:CloneArmy:DB$ Clone | Defined$ Targeted | CloneTarget$ Valid Shapeshifter.YouCtrl | "
    "Duration$ UntilEndOfTurn | Optional$ True\n";

const char *kNagaFleshcrafter =
    "Name:Naga Test\nManaCost:3 U\nTypes:Creature Snake Shapeshifter\nPT:0/0\n"
    "A:AB$ Tap | ValidTgts$ Creature.YouCtrl | SubAbility$ DBClone\n"
    "SVar:DBClone:DB$ Clone | Defined$ Targeted | CloneTarget$ Valid Creature.YouCtrl+NotDefinedTargeted | "
    "Duration$ UntilEndOfTurn\n";
} // namespace

// Absorb Identity: the earlier ChangeZone link targets the creature that is copied; this link has no
// target of its own and reads it through Defined$ Targeted. The Shapeshifters are the ones that may
// become copies, so the form is optional. The form is read, but the copy step can't read a creature that is already
// back in a hand, so the card stays manual.
TEST(T8_168CardValuedReferencesCloneTarget, InheritedTargetWithOptionalValidIsReadButTheMovedTargetStaysManual)
{
    const QString script = QString::fromLatin1(kAbsorbIdentity);
    EXPECT_FALSE(supported(script));
    EXPECT_TRUE(hasReason(script, QStringLiteral("defined:Clone.Targeted-moved"))) << reasonsOf(script).toStdString();
    EXPECT_FALSE(hasReason(script, QStringLiteral("param:Clone.CloneTarget"))) << reasonsOf(script).toStdString();
}

// Naga Fleshcrafter: same inherited target, without the "may", and the selector excludes the target
// itself (`NotDefinedTargeted`) so each other creature becomes the copy.
TEST(T8_168CardValuedReferencesCloneTarget, InheritedTargetWithNotDefinedTargetedIsSupported)
{
    const QString script = QString::fromLatin1(kNagaFleshcrafter);
    EXPECT_TRUE(supported(script)) << reasonsOf(script).toStdString();
    EXPECT_FALSE(hasReason(script, QStringLiteral("param:Clone.CloneTarget"))) << reasonsOf(script).toStdString();
}

// A link with its own target and the Valid form is read the same way (the target is the copied card).
TEST(T8_168CardValuedReferencesCloneTarget, OwnTargetWithValidIsSupported)
{
    const QString script = QStringLiteral(
        "Name:Own Target Test\nManaCost:1\nTypes:Sorcery\n"
        "A:SP$ Clone | Defined$ Targeted | ValidTgts$ Creature.YouCtrl | CloneTarget$ Valid Creature.Other | "
        "NonLegendary$ True\n");
    EXPECT_TRUE(supported(script)) << reasonsOf(script).toStdString();
}

// The Valid form names the permanents that become copies; with nothing naming the card to copy, the
// link stays manual.
TEST(T8_168CardValuedReferencesCloneTarget, ValidWithoutACopiedCardStaysManual)
{
    const QString script = QStringLiteral("Name:No Source Test\nManaCost:1\nTypes:Sorcery\n"
                                          "A:SP$ Clone | CloneTarget$ Valid Creature.YouCtrl\n");
    EXPECT_FALSE(supported(script));
    EXPECT_TRUE(hasReason(script, QStringLiteral("param:Clone.CloneTarget"))) << reasonsOf(script).toStdString();
}

// A Choices$ pick beside the Valid form is a second source of cards (Sakashima's Will): the server
// plans the pick only for CloneTarget$ Targeted, so this stays manual.
TEST(T8_168CardValuedReferencesCloneTarget, ChoicesWithValidStaysManual)
{
    const QString script =
        QStringLiteral("Name:Choices Test\nManaCost:1\nTypes:Sorcery\n"
                       "A:SP$ Clone | Choices$ Creature.YouCtrl | CloneTarget$ Valid Creature.YouCtrl | "
                       "Duration$ UntilEndOfTurn\n");
    EXPECT_FALSE(supported(script));
    EXPECT_TRUE(hasReason(script, QStringLiteral("param:Clone.CloneTarget"))) << reasonsOf(script).toStdString();
}

// Infinite Reflection's trigger clones from a remembered card (`Defined$ Remembered`): the Valid
// selector is read, but the server's Clone plan names the copied card from a target only.
TEST(T8_168CardValuedReferencesCloneTarget, RememberedWithValidStaysManual)
{
    const QString script =
        QStringLiteral("Name:Remembered Test\nManaCost:1\nTypes:Enchantment\n"
                       "T:Mode$ ChangesZone | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigClone | "
                       "TriggerZones$ Battlefield\n"
                       "SVar:TrigClone:DB$ Clone | Defined$ Remembered | "
                       "CloneTarget$ Valid Creature.!token+YouCtrl+!IsRemembered\n");
    EXPECT_FALSE(supported(script));
    EXPECT_TRUE(hasReason(script, QStringLiteral("param:Clone.CloneTarget"))) << reasonsOf(script).toStdString();
}
