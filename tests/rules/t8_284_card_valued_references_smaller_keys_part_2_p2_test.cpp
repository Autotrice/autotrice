// T8-284 (part 2, part 2 of 5): card-valued references read through the one Defined$ reader.
// The effects that name their subject with Defined$ share DefinedSpec, and the player words share
// PlayerSpec: a Protection may protect the target an earlier link took, a LosesGame may name the
// players the source attacked this turn, and a prevention shield may cover every card or player a
// Valid selector names. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/defined_spec.h>
#include <libcockatrice/rules/player_spec.h>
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

// Feat of Resistance: the Protection link has no ValidTgts$ of its own; it protects what the earlier
// PutCounter link targeted (`Defined$ Targeted`).
TEST(T8_284CardValuedReferencesPart2P2, ProtectionReadsAnEarlierLinksTarget)
{
    const FaceSupport support = checkCard(
        QStringLiteral("A:SP$ PutCounter | ValidTgts$ Creature.YouCtrl | CounterType$ P1P1 | SubAbility$ DBProtection\n"
                       "SVar:DBProtection:DB$ Protection | Defined$ Targeted | Gains$ Choice | Choices$ AnyColor"));
    ASSERT_EQ(support.abilities.size(), 1);
    EXPECT_TRUE(support.abilities[0].supported) << reasonsOf(support).toStdString();
}

// A Protection that names a target no link took has nothing to protect.
TEST(T8_284CardValuedReferencesPart2P2, ProtectionKeepsATargetedFormWithoutTargetManual)
{
    const FaceSupport support =
        checkCard(QStringLiteral("A:SP$ Protection | Defined$ Targeted | Gains$ Choice | Choices$ AnyColor"));
    ASSERT_EQ(support.abilities.size(), 1);
    EXPECT_FALSE(support.abilities[0].supported);
    EXPECT_TRUE(support.abilities[0].reasons.join(QLatin1Char(',')).contains(QLatin1String("defined:Protection")))
        << reasonsOf(support).toStdString();
}

// U.S.S. Defiant, Mirror Migrant: `Self & Targeted` beside an optional target is still the link's own
// arrow (part 1 read the Combined form); the Phases link needs no target for the optional part.
TEST(T8_284CardValuedReferencesPart2P2, PhasesReadsSelfAndItsOwnOptionalTarget)
{
    const FaceSupport support =
        checkCard(QStringLiteral("A:SP$ Phases | ValidTgts$ Creature.YouCtrl | TargetMin$ 0 | TargetMax$ 1 | "
                                 "Defined$ Self & Targeted"));
    ASSERT_EQ(support.abilities.size(), 1);
    EXPECT_TRUE(support.abilities[0].supported) << reasonsOf(support).toStdString();
}

// Angel of Destiny: `Defined$ Player.attackedBySourceThisTurn` is the players the source attacked.
TEST(T8_284CardValuedReferencesPart2P2, LosesGameReadsPlayerAttackedBySourceThisTurn)
{
    const FaceSupport support =
        checkCard(QStringLiteral("T:Mode$ Phase | Phase$ End of Turn | ValidPlayer$ You | TriggerZones$ Battlefield | "
                                 "Execute$ TrigLose\n"
                                 "SVar:TrigLose:DB$ LosesGame | Defined$ Player.attackedBySourceThisTurn"));
    ASSERT_EQ(support.abilities.size(), 1);
    EXPECT_TRUE(support.abilities[0].supported) << reasonsOf(support).toStdString();
    EXPECT_EQ(PlayerSpec::parse(QStringLiteral("Player.attackedBySourceThisTurn")).kind,
              PlayerSpec::Kind::AttackedBySourceThisTurn);
}

// Kitsune Palliator: one shield per creature and per player the Combined value names.
TEST(T8_284CardValuedReferencesPart2P2, PreventDamageReadsValidCardsAndPlayers)
{
    const FaceSupport support =
        checkCard(QStringLiteral("A:AB$ PreventDamage | Cost$ T | Defined$ Valid Creature & Player | Amount$ 1"));
    ASSERT_EQ(support.abilities.size(), 1);
    EXPECT_TRUE(support.abilities[0].supported) << reasonsOf(support).toStdString();
}

// Samite Censer-Bearer: one shield per matching permanent.
TEST(T8_284CardValuedReferencesPart2P2, PreventDamageReadsAValidSelector)
{
    const FaceSupport support =
        checkCard(QStringLiteral("A:AB$ PreventDamage | Cost$ W Sac<1/CARDNAME> | Defined$ Valid Creature.YouCtrl | "
                                 "Amount$ 1"));
    ASSERT_EQ(support.abilities.size(), 1);
    EXPECT_TRUE(support.abilities[0].supported) << reasonsOf(support).toStdString();
}

// The player part of a Combined value is read only by the effects that act on players too: another
// effect still refuses it.
TEST(T8_284CardValuedReferencesPart2P2, PlayerPartStaysLimitedToTheEffectsThatReadIt)
{
    const DefinedSpec combined = DefinedSpec::parse(QStringLiteral("Valid Creature & Player"));
    EXPECT_TRUE(combined.reasons(QStringLiteral("PreventDamage"), true).isEmpty());
    EXPECT_FALSE(combined.reasons(QStringLiteral("Destroy"), true).isEmpty());
}
