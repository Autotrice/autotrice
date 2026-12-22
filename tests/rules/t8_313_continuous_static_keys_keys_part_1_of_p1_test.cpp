// Made-up Forge-syntax cards (no card names are special-cased); the shapes are the ones the
// continuous AddAbility$ lines of the slice use.

#include <gtest/gtest.h>
#include <libcockatrice/rules/ability_grant.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
CardFace face(const char *text)
{
    return CardScript::parse(QString::fromUtf8(text)).faces.value(0);
}

const char *kRelicHead = "Name:Test Relic\nManaCost:1\nTypes:Artifact\n";

CardFace relic(const char *body)
{
    return face((QByteArray(kRelicHead) + body).constData());
}

AbilityGrant grantOf(const CardFace &f)
{
    return AbilityGrant::parse(f.statics.value(0), f);
}

/// The reasons of the card's continuous line, with the grant's own parse state for a readable failure.
QStringList reasonsOf(const CardFace &f)
{
    const AbilityGrant grant = grantOf(f);
    const QStringList reasons = checkStaticLine(f, f.statics.value(0));
    if (reasons.isEmpty()) {
        return reasons;
    }
    QStringList detail = reasons;
    detail << QStringLiteral("[grant unsupported=") + grant.unsupported.join(QLatin1Char(',')) +
                  QStringLiteral(" abilitiesRun=") +
                  (grant.abilitiesRun ? QStringLiteral("yes") : QStringLiteral("no")) +
                  QStringLiteral(" activatedOnly=") +
                  (grant.activatedOnly ? QStringLiteral("yes") : QStringLiteral("no")) + QStringLiteral("]");
    return detail;
}
} // namespace

// A Destroy granted by an Equipment: the granted cost is `T Unattach<OriginalHost/...>`.
TEST(ContinuousGrantedAbility, DestroyWithUnattachCost)
{
    const CardFace f =
        relic("S:Mode$ Continuous | AffectedDefined$ Equipped | Affected$ Creature | AddPower$ 2 | "
              "AddToughness$ 1 | AddAbility$ Kill\n"
              "SVar:Kill:AB$ Destroy | Cost$ T Unattach<OriginalHost/Test Relic> | ValidTgts$ Creature\n");
    const QStringList reasons = reasonsOf(f);
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(",").toStdString();
}

// A DealDamage granted by an Equipment: the same Unattach cost, a plain damage amount and any target.
TEST(ContinuousGrantedAbility, DealDamageWithUnattachCost)
{
    const CardFace f = relic(
        "S:Mode$ Continuous | AffectedDefined$ Equipped | Affected$ Creature | AddAbility$ Hit | AddSVar$ Catch\n"
        "SVar:Hit:AB$ DealDamage | Cost$ T Unattach<OriginalHost/Test Relic> | NumDmg$ 1 | DamageSource$ OriginalHost "
        "| ValidTgts$ Any | SubAbility$ Catch\n"
        "SVar:Catch:DB$ ChangeZone | Origin$ Battlefield | Destination$ Hand | Defined$ OriginalHost\n");
    const QStringList reasons = reasonsOf(f);
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(",").toStdString();
}

// A granted DealDamage whose rider gives the granting card to the damaged creature's controller, gated on a type.
TEST(ContinuousGrantedAbility, DealDamageWithGatedGainControlRider)
{
    const CardFace f = relic(
        "S:Mode$ Continuous | AffectedDefined$ Equipped | Affected$ Creature | AddAbility$ Hit\n"
        "SVar:Hit:AB$ DealDamage | Cost$ T Unattach<OriginalHost/Test Relic> | NumDmg$ 2 | DamageSource$ OriginalHost "
        "| ValidTgts$ Creature | SubAbility$ Take\n"
        "SVar:Take:DB$ GainControl | NewController$ TargetedController | Defined$ OriginalHost | ConditionDefined$ "
        "Self "
        "| ConditionPresent$ Ninja | ConditionCompare$ EQ0\n");
    const QStringList reasons = reasonsOf(f);
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(",").toStdString();
}

// A DealDamage whose amount is an SVar counting the host's power.
TEST(ContinuousGrantedAbility, DealDamageWithCountedAmount)
{
    const CardFace f =
        relic("S:Mode$ Continuous | AffectedDefined$ Equipped | Affected$ Creature | AddAbility$ Hit | AddSVar$ HitX\n"
              "SVar:Hit:AB$ DealDamage | Cost$ T Unattach<OriginalHost/Test Relic> | NumDmg$ HitX | ValidTgts$ "
              "Player,Planeswalker\n"
              "SVar:HitX:Count$CardPower\n");
    const QStringList reasons = reasonsOf(f);
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(",").toStdString();
}

// A DealDamage whose cost sacrifices another creature or an artifact (a two-type selector).
TEST(ContinuousGrantedAbility, DealDamageWithTwoTypeSacrificeCost)
{
    const CardFace f =
        relic("S:Mode$ Continuous | Affected$ Creature.IsCommander+YouOwn | AddAbility$ Hit\n"
              "SVar:Hit:AB$ DealDamage | Cost$ 1 Sac<1/Creature.Other;Artifact/another creature or an artifact> | "
              "ValidTgts$ Any | NumDmg$ 1\n");
    const QStringList reasons = reasonsOf(f);
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(",").toStdString();
}

// A Draw granted at max speed, paid with a two-type sacrifice.
TEST(ContinuousGrantedAbility, DrawAtMaxSpeedWithTwoTypeSacrificeCost)
{
    const CardFace f =
        relic("S:Mode$ Continuous | AffectedDefined$ Self | Condition$ MaxSpeed | AddAbility$ Draw\n"
              "SVar:Draw:AB$ Draw | Cost$ B Sac<1/Vehicle.Other;Creature.Other/another creature or Vehicle> | "
              "Secondary$ True\n");
    const QStringList reasons = reasonsOf(f);
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(",").toStdString();
}
