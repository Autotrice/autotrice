// t8-359 (part 4 of 4): Continuous static keys. An `AddAbility$` name that is also the `Execute$` of a same-line
// `AddTrigger$` is the granted trigger's body, not an activated ability (Decaying Soil). Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/ability_grant.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
const char *kSoil = "Name:Test Soil\nManaCost:1 B B\nTypes:Enchantment\n"
                    "S:Mode$ Continuous | AffectedDefined$ Self | AddTrigger$ TrigDies | AddAbility$ TrigReturn | "
                    "Condition$ Threshold\n"
                    "SVar:TrigDies:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ "
                    "Creature.!token+YouOwn | Execute$ TrigReturn | TriggerZones$ Battlefield\n"
                    "SVar:TrigReturn:AB$ ChangeZone | Cost$ 1 | Defined$ TriggeredNewCardLKICopy | Origin$ Graveyard "
                    "| Destination$ Hand\n";

CardFace soilFace()
{
    return CardScript::parse(QString::fromUtf8(kSoil)).faces.value(0);
}
} // namespace

TEST(T8_359_ContinuousStaticKeys, TriggerBodyNamedInAddAbilityIsNotAnActivatedAbility)
{
    const CardFace face = soilFace();
    const AbilityGrant grant = AbilityGrant::parse(face.statics.value(0), face);
    EXPECT_TRUE(grant.abilities.isEmpty());
    EXPECT_EQ(grant.triggers, QStringList{QStringLiteral("TrigDies")});
    for (const QString &r : grant.unsupported) {
        ADD_FAILURE() << r.toStdString();
    }
}

TEST(T8_359_ContinuousStaticKeys, NoAddAbilityReasonForTheGrant)
{
    const QStringList reasons = checkStaticLine(soilFace(), soilFace().statics.value(0));
    for (const QString &r : reasons) {
        EXPECT_FALSE(r.startsWith(QStringLiteral("static-param:Continuous.AddAbility"))) << r.toStdString();
    }
}

TEST(T8_359_ContinuousStaticKeys, AnAbilityNotUsedByATriggerStillCounts)
{
    const CardScript script =
        CardScript::parse(QStringLiteral("Name:T\nManaCost:2\nTypes:Artifact\n"
                                         "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddAbility$ Ping\n"
                                         "SVar:Ping:AB$ DealDamage | Cost$ T | ValidTgts$ Any | NumDmg$ 1\n"));
    const CardFace face = script.faces.value(0);
    EXPECT_EQ(AbilityGrant::parse(face.statics.value(0), face).abilities, QStringList{QStringLiteral("Ping")});
}
