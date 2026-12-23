// T8-285 (part 2, part 3 of 5): card-valued references read through the one Defined$ reader.
// `ParentTarget` names the targets of the targeted link just before the reading link, however many
// it took: an Animate after a PutCounter taking X targets animates every one of them, and a Clone
// that copies a parent target while its own target becomes the copy. Scripts are the real cards'
// lines.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/copy_spec.h>
#include <libcockatrice/rules/defined_spec.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{

FaceSupport checkCard(const QString &lines)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\n") + lines + QLatin1Char('\n');
    return checkSupport(CardScript::parse(text).faces[0]);
}

QString reasonsOf(const FaceSupport &support, int index = 0)
{
    if (support.abilities.size() <= index) {
        return QStringLiteral("<no ability>");
    }
    return support.abilities[index].reasons.join(QLatin1Char(','));
}

} // namespace

// Argothian Uprooting: the PutCounter takes X target lands, and the Animate after it names every one
// of them (`Defined$ ParentTarget`). A parent link with several targets is not a refusal: the handler
// resolves the exact ParentTarget form, so each land is animated.
TEST(T8_285CardValuedReferencesPart2P3, AnimateReadsEveryParentTarget)
{
    const FaceSupport support = checkCard(
        QStringLiteral(
            "A:SP$ PutCounter | TargetMin$ X | TargetMax$ X | ValidTgts$ Land.YouCtrl | CounterType$ P1P1 | "
            "CounterNum$ 2 | SubAbility$ DBAnimate\n"
            "SVar:DBAnimate:DB$ Animate | Defined$ ParentTarget | Power$ 0 | Toughness$ 0 | "
            "Types$ Creature,Elemental | Keywords$ Haste & Reach | Duration$ Permanent | Triggers$ DiesTrig\n"
            "SVar:DiesTrig:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Any | ValidCard$ Card.Self | "
            "Execute$ TrigConjure\n"
            "SVar:TrigConjure:DB$ MakeCard | Conjure$ True | Name$ Forest | Zone$ Battlefield | Tapped$ True\n"
            "SVar:X:Count$xPaid"));
    ASSERT_EQ(support.abilities.size(), 1);
    EXPECT_TRUE(support.abilities[0].supported) << reasonsOf(support).toStdString();
}

// The Animus: the Clone's own target becomes the copy (`CloneTarget$ ThisTargetedCard`) of the card an
// earlier link targeted (`Defined$ ParentTarget`). The two name different permanents, so naming both is
// not ambiguous.
TEST(T8_285CardValuedReferencesPart2P3, CloneCopiesADefinedParentTargetBesideItsOwnTarget)
{
    const FaceSupport support = checkCard(QStringLiteral(
        "A:AB$ TargetOnly | Cost$ T | ValidTgts$ Creature.Legendary+counters_GE1_MEMORY | TgtZone$ Exile | "
        "SorcerySpeed$ True | SubAbility$ DBClone\n"
        "SVar:DBClone:DB$ Clone | Defined$ ParentTarget | ValidTgts$ Creature.Legendary+YouCtrl | "
        "CloneTarget$ ThisTargetedCard | Duration$ UntilYourNextTurn"));
    ASSERT_EQ(support.abilities.size(), 1);
    EXPECT_TRUE(support.abilities[0].supported) << reasonsOf(support).toStdString();
}

// The two names stay separate in the spec: `Defined$` is the card being copied, `CloneTarget$` the permanent
// that becomes the copy.
TEST(T8_285CardValuedReferencesPart2P3, CloneSpecKeepsDefinedAndCloneTargetSeparate)
{
    CopySpec spec;
    ASSERT_TRUE(CopySpec::parse(
        ScriptAbility::parse(QStringLiteral("DB$ Clone | Defined$ ParentTarget | ValidTgts$ Creature.Legendary+YouCtrl "
                                            "| CloneTarget$ ThisTargetedCard | Duration$ UntilYourNextTurn")),
        {}, spec));
    EXPECT_EQ(spec.defined, QStringLiteral("ParentTarget"));
    EXPECT_EQ(spec.cloneTarget, QStringLiteral("ThisTargetedCard"));
}

// A ParentTarget with no targeted link before it names nothing.
TEST(T8_285CardValuedReferencesPart2P3, AnimateParentTargetNeedsATargetedParent)
{
    const FaceSupport support = checkCard(
        QStringLiteral("A:SP$ Animate | Defined$ ParentTarget | Power$ 1 | Toughness$ 1 | Duration$ Permanent"));
    ASSERT_EQ(support.abilities.size(), 1);
    EXPECT_FALSE(support.abilities[0].supported);
    EXPECT_TRUE(support.abilities[0].reasons.join(QLatin1Char(',')).contains(QLatin1String("defined:Animate.ParentTarget")))
        << reasonsOf(support).toStdString();
}
