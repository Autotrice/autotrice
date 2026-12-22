// T6-COPY-SUBJECT: the second pass over CopyPermanent's and Clone's subject forms. The copy names its subject
// through the shared DefinedSpec vocabulary: Equipped, ChosenCard, Imprinted, Remembered[.<filter>],
// RememberedLKI, Sacrificed, ParentTarget / ThisTargetedCard, TriggeredSpellAbilityTargets and the Triggered*
// forms (LKICopy on `Defined$`, any on `CloneTarget$`). Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/copy_spec.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
const char *kCreature = "Name:Subject Test\nManaCost:1\nTypes:Creature Human\nPT:1/1\n";

CopySpec parseLine(const QString &abilityText)
{
    CopySpec spec;
    EXPECT_TRUE(CopySpec::parse(ScriptAbility::parse(abilityText), {}, spec)) << abilityText.toStdString();
    return spec;
}

/// The reasons CopySpec itself keeps for one ability line.
QStringList parseReasons(const QString &abilityText)
{
    return parseLine(abilityText).unsupported;
}

/// The reasons the support check keeps for the whole face of @p script (all abilities, deduplicated).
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

bool supported(const char *ability, const char *extra = "")
{
    const QString text = QString::fromLatin1(kCreature) + QStringLiteral("A:SP$ ") + QString::fromLatin1(ability) +
                         QLatin1Char('\n') + QString::fromLatin1(extra);
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.abilities.size() == 1 && s.abilities[0].supported;
}
} // namespace

// The forms the first pass read stay read (Enchanted, Exiled / ExiledWith, Valid <sel>, Triggered*LKICopy).
// t8-183: CopyPermanent's handler plans Enchanted and Exiled / ExiledWith too, so the support check claims them.
TEST(CopyCloneSubjectT6, KeepsTheFirstPassForms)
{
    EXPECT_TRUE(parseReasons("DB$ CopyPermanent | Defined$ Enchanted").isEmpty());
    EXPECT_TRUE(parseReasons("DB$ CopyPermanent | Defined$ Exiled").isEmpty());
    EXPECT_TRUE(supported("CopyPermanent | Defined$ Enchanted"));
    EXPECT_TRUE(supported("CopyPermanent | Defined$ Exiled"));
    EXPECT_FALSE(faceReasons(QString::fromLatin1(kCreature) + "A:SP$ CopyPermanent | Defined$ Enchanted\n")
                     .contains(QStringLiteral("defined:CopyPermanent.Enchanted")));
    EXPECT_TRUE(supported("Clone | Defined$ ExiledWith"));
    EXPECT_TRUE(supported("CopyPermanent | Defined$ Valid Creature"));
    EXPECT_TRUE(supported("Clone | Defined$ Self | CloneTarget$ TriggeredTargetLKICopy"));
}

// Equipped names the host of the source's attachment (Helm of the Host, Dinosaur Headdress).
TEST(CopyCloneSubjectT6, EquippedIsASubject)
{
    EXPECT_TRUE(parseReasons("DB$ CopyPermanent | Defined$ Equipped").isEmpty());
    EXPECT_TRUE(parseReasons("DB$ Clone | Defined$ Equipped").isEmpty());
    // #2508: the CopyPermanent handler plans Equipped like Enchanted (the host of the source's attachment).
    EXPECT_TRUE(supported("CopyPermanent | Defined$ Equipped"));
    EXPECT_TRUE(supported("Clone | Defined$ Equipped | CloneTarget$ Self"));
    EXPECT_TRUE(supported("Clone | Defined$ ChosenCard | CloneTarget$ Equipped"));
}

// ChosenCard names a card an earlier ChooseCard link picked (Sakashima the Impostor Avatar).
TEST(CopyCloneSubjectT6, ChosenCardIsASubject)
{
    EXPECT_TRUE(parseReasons("DB$ CopyPermanent | Defined$ ChosenCard").isEmpty());
    EXPECT_TRUE(parseReasons("DB$ Clone | Defined$ ChosenCard | CloneTarget$ Self").isEmpty());
    EXPECT_TRUE(supported("Clone | ValidTgts$ Creature | CloneTarget$ ChosenCard"));
    EXPECT_TRUE(supported("Clone | Defined$ ChosenCard | CloneTarget$ Self"));
}

// ParentTarget is the target of the link just before, ThisTargetedCard this link's own target (The Animus).
TEST(CopyCloneSubjectT6, TargetedFormsAreSubjects)
{
    EXPECT_TRUE(parseReasons("DB$ Clone | Defined$ ParentTarget | CloneTarget$ Self").isEmpty());
    EXPECT_TRUE(parseReasons("DB$ Clone | Defined$ Self | CloneTarget$ ThisTargetedCard").isEmpty());
    EXPECT_TRUE(parseReasons("DB$ CopyPermanent | Defined$ ParentTarget").isEmpty());
}

// Triggered* forms name the object a trigger's event hands over. Defined$ keeps the LKICopy spelling, which the
// trigger-context slices own; CloneTarget$ names the permanent that becomes the copy, so it reads live ones too.
TEST(CopyCloneSubjectT6, TriggeredFormsAreSubjects)
{
    EXPECT_TRUE(parseReasons("DB$ Clone | Defined$ Self | CloneTarget$ TriggeredTarget").isEmpty());
    EXPECT_TRUE(parseReasons("DB$ Clone | Defined$ Self | CloneTarget$ TriggeredAttacker").isEmpty());
    EXPECT_TRUE(parseReasons("DB$ CopyPermanent | Defined$ TriggeredCardLKICopy").isEmpty());
    EXPECT_TRUE(parseReasons("DB$ Clone | Defined$ TriggeredCardLKICopy").isEmpty());
    EXPECT_FALSE(parseReasons("DB$ CopyPermanent | Defined$ TriggeredTarget").isEmpty());
}

// Remembered[.<filter>] and RememberedLKI name cards an earlier link remembered (Lazav, Saw in Half).
TEST(CopyCloneSubjectT6, RememberedFormsAreSubjects)
{
    EXPECT_TRUE(parseReasons("DB$ CopyPermanent | Defined$ RememberedLKI").isEmpty());
    EXPECT_TRUE(parseReasons("DB$ Clone | Defined$ Remembered.Creature | CloneTarget$ Self").isEmpty());
    EXPECT_TRUE(parseReasons("DB$ CopyPermanent | Defined$ Remembered.Creature").isEmpty());
    // An unreadable filter is still reported.
    EXPECT_TRUE(parseReasons("DB$ Clone | Defined$ Remembered.inRealZone Graveyard")
                    .contains(QStringLiteral("valid:inRealZone Graveyard")));
}

// Imprinted and Sacrificed name the source's imprinted cards and a cost's sacrificed card (Mirror Match,
// Cleaver Skaab, The Ever-Changing 'Dane).
TEST(CopyCloneSubjectT6, ImprintedAndSacrificedAreSubjects)
{
    EXPECT_TRUE(parseReasons("DB$ CopyPermanent | Defined$ Imprinted").isEmpty());
    EXPECT_TRUE(supported("CopyPermanent | Defined$ Imprinted"));
    EXPECT_TRUE(parseReasons("DB$ CopyPermanent | Defined$ Sacrificed").isEmpty());
    EXPECT_TRUE(parseReasons("DB$ Clone | Defined$ Sacrificed").isEmpty());
    EXPECT_TRUE(parseReasons("DB$ CopyPermanent | Defined$ TriggeredSpellAbilityTargets").isEmpty());
}

// Zone-scoped Valid forms name the cards of a zone, like Valid names battlefield permanents (Phantom Steed,
// Grist, the Plague Swarm, Altaïr).
TEST(CopyCloneSubjectT6, ValidZoneFormsAreSubjects)
{
    EXPECT_TRUE(parseReasons("DB$ CopyPermanent | Defined$ ValidExile Card").isEmpty());
    EXPECT_TRUE(parseReasons("DB$ CopyPermanent | Defined$ ValidExile Card.ExiledWithSource").isEmpty());
    EXPECT_TRUE(parseReasons("DB$ CopyPermanent | Defined$ ValidGraveyard Creature").isEmpty());
    // #2508: CopyPermanent's handler copies the zone-scoped forms' cards as public-zone cards; an unreadable
    // selector still keeps it manual.
    EXPECT_TRUE(supported("CopyPermanent | Defined$ ValidExile Card"));
    EXPECT_TRUE(supported("CopyPermanent | Defined$ ValidGraveyard Creature"));
    EXPECT_FALSE(supported("CopyPermanent | Defined$ ValidGraveyard Creature.NoSuchProperty"));
    EXPECT_TRUE(supported("CopyPermanent | Defined$ Valid Creature"));
    // An unreadable Valid selector part is still reported.
    EXPECT_TRUE(parseReasons("DB$ CopyPermanent | Defined$ Valid Creature.NoSuchProperty")
                    .contains(QStringLiteral("valid:NoSuchProperty")));
}

// Shapes the copy family can't name in this seam stay manual.
TEST(CopyCloneSubjectT6, OtherFormsStayManual)
{
    EXPECT_FALSE(parseReasons("DB$ Clone | Defined$ TopOfLibrary").isEmpty());
    EXPECT_FALSE(parseReasons("DB$ CopyPermanent | Defined$ CounterPutCards").isEmpty());
    EXPECT_FALSE(parseReasons("DB$ CopyPermanent | Defined$ Revealed").isEmpty());
    // #2381 reads Imprinted.ExiledWithSource as the Imprinted record (Mimic Vat), so the shared reader takes it, but
    // CopyPermanent's handler plans only the plain `Imprinted` word: the face stays manual.
    EXPECT_TRUE(parseReasons("DB$ CopyPermanent | Defined$ Imprinted.ExiledWithSource").isEmpty());
    EXPECT_FALSE(supported("CopyPermanent | Defined$ Imprinted.ExiledWithSource"));
}

// The exact shapes of the two TriggeredCardLKICopy faces still blocked in the coverage dump (The Myriad Pools,
// The Magic Bandit). The forms are read; The Myriad Pools' targeted pairing is still refused (#2397 cleared Bandit).
TEST(CopyCloneSubjectT6, TriggeredCardLKICopyShapes)
{
    const QString pools =
        QString::fromLatin1(kCreature) +
        "T:Mode$ SpellCast | ValidCard$ Permanent | ValidActivatingPlayer$ You | Execute$ TrigCopy\n"
        "SVar:TrigCopy:DB$ Clone | Defined$ TriggeredCardLKICopy | CloneTarget$ Targeted | "
        "ValidTgts$ Permanent.YouCtrl+Other | TargetMin$ 0 | TargetMax$ 1 | Duration$ UntilEndOfTurn\n";
    EXPECT_TRUE(faceReasons(pools).contains(QStringLiteral("defined:Clone.TriggeredCardLKICopy")))
        << faceReasons(pools).join(",").toStdString();
    const QString bandit =
        QString::fromLatin1(kCreature) +
        "T:Mode$ LandPlayed | ValidCard$ Land.YouCtrl+YouDontOwn | TriggerZones$ Battlefield | Execute$ TrigCopyLand\n"
        "SVar:TrigCopyLand:DB$ CopyPermanent | Defined$ TriggeredCardLKICopy\n";
    // #2397 gave LandPlayed the event card in the trigger scope table, so The Magic Bandit's copy of the land played
    // is no longer refused by script_support's trigger-scope check.
    EXPECT_FALSE(faceReasons(bandit).contains(QStringLiteral("defined:CopyPermanent.TriggeredCardLKICopy")))
        << faceReasons(bandit).join(",").toStdString();
}
