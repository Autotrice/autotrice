// t8-183: CopyPermanent subjects the handler now plans: Enchanted (the host of the source's attachment), Exiled
// (the card a cost exiled) and Imprinted (already planned since #2415). Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/copy_spec.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
const char *kCreature = "Name:Subject Test\nManaCost:1\nTypes:Creature Human\nPT:1/1\n";

bool supported(const char *ability, const char *extra = "")
{
    const QString text = QString::fromLatin1(kCreature) + QStringLiteral("A:SP$ ") + QString::fromLatin1(ability) +
                         QLatin1Char('\n') + QString::fromLatin1(extra);
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.abilities.size() == 1 && s.abilities[0].supported;
}

QStringList faceReasons(const QString &script)
{
    const FaceSupport s = checkSupport(CardScript::parse(script).faces[0]);
    QStringList out;
    for (const AbilitySupport &a : s.abilities) {
        out.append(a.reasons);
    }
    out.removeDuplicates();
    return out;
}
} // namespace

// Enchanted names the permanent the source is attached to (Endless Evil, Followed Footsteps, Mechanized Production,
// Ghastly Mimicry, Springheart Nantuko). The shared DefinedSpec reader and the resolver already name the host.
TEST(CopyPermanentSubjectsT8183, EnchantedIsSupported)
{
    EXPECT_TRUE(supported("CopyPermanent | Defined$ Enchanted"));
    EXPECT_TRUE(supported("CopyPermanent | Defined$ Enchanted | SetPower$ 1 | SetToughness$ 1"));
    EXPECT_TRUE(supported("CopyPermanent | Defined$ Enchanted | AddTypes$ Spirit"));
    // A targeted copy that also names a Defined$ subject is still refused: the arrows and the subject would name
    // two different cards.
    EXPECT_FALSE(supported("CopyPermanent | ValidTgts$ Creature | Defined$ Enchanted"));
}

// Exiled names the card a cost exiled to pay for this ability (Back from the Brink, Osgir, Tawnos, Dollhouse of
// Horrors). It is Forge's spelling of the exiled-with record.
TEST(CopyPermanentSubjectsT8183, ExiledIsSupported)
{
    EXPECT_TRUE(supported("CopyPermanent | Defined$ Exiled | Cost$ ExileFromGrave<1/Creature>"));
    EXPECT_TRUE(supported("CopyPermanent | Defined$ ExiledWith | Cost$ ExileFromGrave<1/Creature>"));
    EXPECT_TRUE(supported("CopyPermanent | Defined$ Exiled | Cost$ ExileFromGrave<1/Creature> | NumCopies$ 2"));
    // Clone reads the same subject.
    EXPECT_TRUE(supported("Clone | Defined$ Exiled | CloneTarget$ Self"));
}

// Imprinted copies the cards an earlier link imprinted (Arcane Artisan, Leonardo da Vinci). The two shapes that
// stayed in the dump are a Controller$ Targeted copy and a copy with exceptions after a Discard/Exile/Imprint chain.
TEST(CopyPermanentSubjectsT8183, ImprintedShapesAreSupported)
{
    EXPECT_TRUE(supported("CopyPermanent | Defined$ Imprinted"));
    const QString artisan =
        QString::fromLatin1(kCreature) +
        "A:AB$ Draw | Cost$ 2 U T | ValidTgts$ Player | SubAbility$ DBExile\n"
        "SVar:DBExile:DB$ ChangeZone | Origin$ Hand | Destination$ Exile | ChangeType$ Card | Mandatory$ True | "
        "Imprint$ True | DefinedPlayer$ Targeted | SubAbility$ DBToken\n"
        "SVar:DBToken:DB$ CopyPermanent | Defined$ Imprinted | Controller$ Targeted | ConditionDefined$ Imprinted | "
        "ConditionPresent$ Creature | RememberTokens$ True | SubAbility$ ClearImprinted\n"
        "SVar:ClearImprinted:DB$ Cleanup | ClearImprinted$ True\n";
    EXPECT_FALSE(faceReasons(artisan).contains(QStringLiteral("defined:CopyPermanent.Imprinted")))
        << faceReasons(artisan).join(",").toStdString();
    const QString leonardo =
        QString::fromLatin1(kCreature) +
        "A:AB$ Draw | Cost$ 2 U T | NumCards$ 1 | SubAbility$ DBDiscard\n"
        "SVar:DBDiscard:DB$ Discard | Defined$ You | NumCards$ 1 | Mode$ TgtChoose | RememberDiscarded$ True | "
        "SubAbility$ DBExile\n"
        "SVar:DBExile:DB$ ChangeZone | Defined$ Remembered | Origin$ Graveyard | Destination$ Exile | "
        "ConditionDefined$ Remembered | ConditionPresent$ Card.Artifact | ConditionCompare$ EQ1 | Imprint$ True | "
        "SubAbility$ DBToken\n"
        "SVar:DBToken:DB$ CopyPermanent | Defined$ Imprinted | SetPower$ 0 | SetToughness$ 2 | "
        "AddTypes$ Artifact & Creature & Thopter | AddKeywords$ Flying | ConditionDefined$ Remembered | "
        "ConditionPresent$ Card.IsImprinted+inZoneExile | ConditionCompare$ GE1 | SubAbility$ DBCleanup\n"
        "SVar:DBCleanup:DB$ Cleanup | ClearImprinted$ True | ClearRemembered$ True\n";
    EXPECT_FALSE(faceReasons(leonardo).contains(QStringLiteral("defined:CopyPermanent.Imprinted")))
        << faceReasons(leonardo).join(",").toStdString();
}
