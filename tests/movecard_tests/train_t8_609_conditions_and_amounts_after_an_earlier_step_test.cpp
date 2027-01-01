/** @file train_t8_609_conditions_and_amounts_after_an_earlier_step_test.cpp
 *  @brief t8-609: conditions and amounts that read what an earlier link did (damage, counters, zone moves). Uses
 * made-up scripts only.
 *  @ingroup Tests
 */

#include <QString>
#include <QStringList>
#include <gtest/gtest.h>
#include <iostream>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

namespace
{
/// The reasons the support check raises for a one-spell script, "" when it is supported.
QString reasonsOf(const QString &abilities, const QString &extra = QString())
{
    const QString text =
        QStringLiteral("Name:Test\nManaCost:R\nTypes:Sorcery\n") + abilities + QLatin1Char('\n') + extra;
    const rules::FaceSupport s = rules::checkSupport(rules::CardScript::parse(text).faces[0]);
    QStringList out;
    for (const auto &a : s.abilities) {
        out += a.reasons;
    }
    return out.join(QLatin1Char(','));
}

const QString damage = QStringLiteral("A:SP$ DealDamage | ValidTgts$ Creature | NumDmg$ 6 | SubAbility$ DBNext\n");
} // namespace

// A named graveyard condition (Delirium) on a link after damage, without a Remember. Damage marks creatures and moves
// no card, so the graveyard it reads is the one the spell was cast with. (Impossible Inferno's own Dig remembers its
// card, so it was manual until T8-679-s3, see the last test.)
TEST(T8609, DeliriumGateAfterDamageIsSupported)
{
    const QString dig = QStringLiteral("SVar:DBNext:DB$ Dig | Condition$ Delirium | Defined$ You | DigNum$ 1 | "
                                       "ChangeNum$ All | DestinationZone$ Exile\n");
    EXPECT_EQ(reasonsOf(damage + dig), QString());
}

TEST(T8609, ThresholdGateAfterDamageIsSupported)
{
    const QString hit = QStringLiteral("SVar:DBNext:DB$ DealDamage | NumDmg$ 4 | Condition$ Threshold | "
                                       "Defined$ TargetedController\n");
    EXPECT_EQ(
        reasonsOf(QStringLiteral("A:SP$ DealDamage | NumDmg$ 4 | ValidTgts$ Creature | SubAbility$ DBNext\n") + hit),
        QString());
}

TEST(T8609, GatedRememberingProducerAfterDamageIsSupported)
{
    // The gate may skip the producer, leaving the ungated RememberedCard tail with nothing: the resolver reads that as
    // an empty list (T8-679-s3), so this form passes.
    // Damage, then a gated Dig that remembers its card, an Effect that lets the caster play it, and the cleanup.
    const QString script = QStringLiteral(
        "A:SP$ DealDamage | ValidTgts$ Creature | NumDmg$ 6 | SubAbility$ DBDig\n"
        "SVar:DBDig:DB$ Dig | Condition$ Delirium | Defined$ You | DigNum$ 1 | ChangeNum$ All | "
        "DestinationZone$ Exile | RememberChanged$ True | SubAbility$ DBEffect\n"
        "SVar:DBEffect:DB$ Effect | RememberObjects$ RememberedCard | StaticAbilities$ STPlay | SubAbility$ DBCleanup "
        "| "
        "ForgetOnMoved$ Exile | Duration$ UntilTheEndOfYourNextTurn\n"
        "SVar:STPlay:Mode$ Continuous | MayPlay$ True | Affected$ Card.IsRemembered | AffectedZone$ Exile | "
        "Description$ You may play it until the end of your next turn.\n"
        "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n");
    EXPECT_EQ(reasonsOf(script), QString());
}
