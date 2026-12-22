// T8-283 (part 2, part 1 of 5): card-valued references read through the one Defined$ reader.
// The effects that name their subject with Defined$ share DefinedSpec: a Combined value whose only
// target-naming part is the link's own `Targeted` may sit beside ValidTgts$, and a zone-scoped
// `Valid<Zone>` form is read by the effect that works in that zone (Pump reaches a library card for a
// perpetual pump). Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/defined_spec.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/valid_selector.h>

using namespace rules;

namespace
{

FaceSupport checkFace(const QString &ability)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") + ability + QLatin1Char('\n');
    return checkSupport(CardScript::parse(text).faces[0]);
}

QString reasonsOf(const FaceSupport &support)
{
    if (support.abilities.isEmpty()) {
        return QStringLiteral("<no ability>");
    }
    return support.abilities[0].reasons.join(QLatin1Char(','));
}

} // namespace

// Drillworks Mole: "Put a +1/+1 counter on CARDNAME and on up to one target commander creature you control."
// `Self & Targeted` beside the link's own ValidTgts$ names the source and the arrows it just drew.
TEST(T8_283CardValuedReferencesPart2, PutCounterReadsSelfAndItsOwnTarget)
{
    const FaceSupport support = checkFace(
        QStringLiteral("PutCounter | Defined$ Self & Targeted | ValidTgts$ Creature | TargetMin$ 0 | TargetMax$ 1 | "
                       "CounterType$ P1P1 | CounterNum$ 1"));
    ASSERT_EQ(support.abilities.size(), 1);
    EXPECT_TRUE(support.abilities[0].supported) << reasonsOf(support).toStdString();
}

// A ParentTarget part names the link before this one, not this link's arrows: the pair stays manual.
TEST(T8_283CardValuedReferencesPart2, PutCounterKeepsAParentTargetPartManual)
{
    const FaceSupport support =
        checkFace(QStringLiteral("PutCounter | Defined$ Self & ParentTarget | CounterType$ P1P1 | SubAbility$ DBPump\n"
                                 "SVar:DBPump:DB$ Pump | Defined$ Self"));
    ASSERT_EQ(support.abilities.size(), 1);
    EXPECT_FALSE(support.abilities[0].supported);
    EXPECT_TRUE(support.abilities[0].reasons.join(QLatin1Char(',')).contains(QLatin1String("defined:PutCounter")))
        << reasonsOf(support).toStdString();
}

// Improvising Aerialist reads the top creature card of the library: the same zone-edge word as the bottom card,
// at the other end.
TEST(T8_283CardValuedReferencesPart2, TopLibraryTypeWordMatchesTheTopCard)
{
    CardFacts card;
    card.types = {QStringLiteral("Creature")};
    card.zoneName = QStringLiteral("deck");
    const ValidSelector top = ValidSelector::parse(QStringLiteral("Creature.TopLibrary_Creature"));
    EXPECT_TRUE(top.isSupported()) << top.unsupported.join(QLatin1Char(',')).toStdString();
    EXPECT_EQ(top.matches(card), Match::Unknown); // the order of the library is not read
    card.topOfZoneKnown = true;
    card.isTopOfZone = true;
    EXPECT_EQ(top.matches(card), Match::Yes);
    card.isTopOfZone = false;
    EXPECT_EQ(top.matches(card), Match::No);
    card.zoneName = QStringLiteral("grave");
    EXPECT_EQ(top.matches(card), Match::No); // a firm No outside the library
}

// Improvising Aerialist: the perpetual pump reaches the battlefield and the library, so the library half of the
// Combined value is a form the effect reads.
TEST(T8_283CardValuedReferencesPart2, PumpReadsALibraryCardForAPerpetualPump)
{
    const FaceSupport support = checkFace(
        QStringLiteral("Pump | PumpZone$ Battlefield,Library | Defined$ Self & ValidLibrary "
                       "Creature.YouOwn+TopLibrary_Creature.withoutFlying | KW$ Flying | Duration$ Perpetual"));
    ASSERT_EQ(support.abilities.size(), 1);
    EXPECT_TRUE(support.abilities[0].supported) << reasonsOf(support).toStdString();
}

// The zone-scoped form is the pump's word: another effect that names cards keeps it manual.
TEST(T8_283CardValuedReferencesPart2, ValidLibraryStaysAPumpWord)
{
    const DefinedSpec spec = DefinedSpec::parse(QStringLiteral("ValidLibrary Creature.YouOwn"));
    EXPECT_TRUE(spec.reasons(QStringLiteral("Pump"), true).isEmpty());
    EXPECT_EQ(spec.reasons(QStringLiteral("Destroy"), true).join(QLatin1Char(',')).toStdString(),
              "defined:Destroy.ValidLibrary Creature.YouOwn");
}

// A pump that names library cards without working in the library has nothing to pump.
TEST(T8_283CardValuedReferencesPart2, PumpLibraryFormNeedsTheLibraryZone)
{
    const FaceSupport support = checkFace(
        QStringLiteral("Pump | Defined$ ValidLibrary Creature.TopLibrary_Creature | NumAtt$ +1 | Duration$ Perpetual"));
    ASSERT_EQ(support.abilities.size(), 1);
    EXPECT_FALSE(support.abilities[0].supported);
}
