// T5A-COPY-SUBJECT: CopyPermanent and Clone read their subject (Defined$ / CloneTarget$) through the shared
// DefinedSpec vocabulary: Enchanted, Exiled / ExiledWith, Valid <selector> and Triggered*LKICopy. Scripts are
// made-up cards.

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

bool supported(const char *ability, const char *extra = "")
{
    const QString text = QString::fromLatin1(kCreature) + QStringLiteral("A:SP$ ") + QString::fromLatin1(ability) +
                         QLatin1Char('\n') + QString::fromLatin1(extra);
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.abilities.size() == 1 && s.abilities[0].supported;
}

/// The support of the trigger's own line when it runs @p copyLink through Execute$.
bool triggerSupported(const char *trigger, const char *copyLink)
{
    const QString text = QString::fromLatin1(kCreature) + QString::fromLatin1(trigger) +
                         QStringLiteral(" | Execute$ TrigCopy\nSVar:TrigCopy:") + QString::fromLatin1(copyLink) +
                         QLatin1Char('\n');
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    for (const AbilitySupport &a : s.abilities) {
        if (a.source.startsWith(QLatin1String("T:"))) {
            return a.supported;
        }
    }
    return false;
}
} // namespace

// Enchanted names the permanent the copy source is attached to.
TEST(CopyCloneSubject, EnchantedIsASubject)
{
    const CopySpec copy = parseLine("DB$ CopyPermanent | Defined$ Enchanted");
    EXPECT_EQ(copy.defined, QStringLiteral("Enchanted"));
    EXPECT_TRUE(copy.isSupported()) << copy.unsupported.join(",").toStdString();
    // t8-183: the CopyPermanent handler plans Enchanted (the host of the source's attachment); Clone still reads it.
    EXPECT_TRUE(supported("CopyPermanent | Defined$ Enchanted"));
    EXPECT_TRUE(supported("Clone | Defined$ Enchanted"));
    EXPECT_TRUE(supported("Clone | Defined$ ChosenCard | CloneTarget$ Enchanted"));
}

// Exiled (Forge's spelling) and ExiledWith name the cards the source exiled, e.g. a cost's card.
TEST(CopyCloneSubject, ExiledIsASubject)
{
    // t8-183: CopyPermanent plans these too (the card a cost exiled, or the source's exiled-with record).
    EXPECT_TRUE(supported("CopyPermanent | Defined$ Exiled"));
    EXPECT_TRUE(supported("Clone | Defined$ Exiled"));
    EXPECT_TRUE(supported("CopyPermanent | Defined$ ExiledWith"));
    EXPECT_TRUE(supported("Clone | Defined$ ExiledWith"));
}

// Valid <selector> names every matching permanent.
TEST(CopyCloneSubject, ValidIsASubject)
{
    EXPECT_TRUE(supported("CopyPermanent | Defined$ Valid Creature"));
    EXPECT_TRUE(supported("CopyPermanent | Defined$ Valid Creature.TargetedPlayerCtrl"));
    EXPECT_TRUE(supported("Clone | Defined$ Valid Creature"));
    EXPECT_TRUE(supported("Clone | ValidTgts$ Creature | Defined$ Targeted | CloneTarget$ Valid Creature.Other"));
    // An unreadable selector part still stays manual.
    EXPECT_FALSE(supported("CopyPermanent | Defined$ Valid Creature.NoSuchProperty"));
}

// Triggered*LKICopy names the object the trigger's event handed over.
TEST(CopyCloneSubject, TriggeredLKICopyIsASubject)
{
    EXPECT_TRUE(triggerSupported("T:Mode$ Attacks | ValidCard$ Card.Self",
                                 "DB$ CopyPermanent | Defined$ TriggeredAttackerLKICopy"));
    EXPECT_TRUE(triggerSupported("T:Mode$ DamageDone | ValidSource$ Card.Self | ValidTarget$ Creature",
                                 "DB$ CopyPermanent | Defined$ TriggeredTargetLKICopy"));
    EXPECT_TRUE(triggerSupported("T:Mode$ DamageDone | ValidSource$ Card.Self | ValidTarget$ Creature",
                                 "DB$ Clone | Defined$ TriggeredTargetLKICopy"));
    EXPECT_TRUE(triggerSupported("T:Mode$ DamageDone | ValidSource$ Card.Self | ValidTarget$ Creature",
                                 "DB$ Clone | Defined$ Self | CloneTarget$ TriggeredTargetLKICopy"));
    const CopySpec clone = parseLine("DB$ Clone | Defined$ Self | CloneTarget$ TriggeredTargetLKICopy");
    EXPECT_EQ(clone.cloneTarget, QStringLiteral("TriggeredTargetLKICopy"));
    EXPECT_TRUE(clone.isSupported()) << clone.unsupported.join(",").toStdString();
}

// Forms outside this slice keep their own reasons.
TEST(CopyCloneSubject, OtherSubjectFormsStayManual)
{
    // T6-COPY-SUBJECT widened the subject list: RememberedLKI, the triggering spell's targets, zone forms and a
    // ChosenCard CloneTarget are read now.
    // #2348 (#2305) narrowed CopyPermanent to the subjects its handler plans; Clone keeps the widened list. #2508
    // taught the CopyPermanent handler RememberedLKI and the zone-scoped Valid forms.
    EXPECT_TRUE(supported("CopyPermanent | Defined$ RememberedLKI"));
    EXPECT_TRUE(supported("Clone | Defined$ RememberedLKI"));
    EXPECT_TRUE(supported("Clone | Defined$ TopOfLibrary"));  // T8-343: the top card of the library
    EXPECT_FALSE(supported("CopyPermanent | Defined$ TriggeredSpellAbilityTargets"));
    EXPECT_TRUE(supported("Clone | Defined$ TriggeredSpellAbilityTargets"));
    EXPECT_TRUE(supported("CopyPermanent | Defined$ ValidExile Card"));
    EXPECT_TRUE(supported("Clone | Defined$ ValidExile Card"));
    EXPECT_TRUE(supported("Clone | ValidTgts$ Creature | CloneTarget$ ChosenCard"));
    // Triggered* without LKICopy is another slice's form.
    EXPECT_FALSE(supported("CopyPermanent | Defined$ TriggeredTarget"));
}
