// T5B-GRANTS-ANIMATE: what an Animate's grant parameters may hand the animated permanent.
// Abilities$ mana lines are read by the mana path, a per-turn limit / loyalty cost / turn gate is
// enforced by the activate path, sVars$ only names SVars of the animating face, and the forms no
// reader takes (Replacements$, triggers from exile, cost statics) stay manual with their reason.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/animate_spec.h>
#include <libcockatrice/rules/card_script.h>

using namespace rules;

namespace
{
AnimateSpec parseAnimate(const QString &line, const QString &extra = {})
{
    const CardScript script = CardScript::parse(QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") + line +
                                                QLatin1Char('\n') + extra);
    return AnimateSpec::parse(script.faces[0].abilities.value(0), script.faces[0].svars);
}

QStringList reasons(const QString &line, const QString &extra = {})
{
    return parseAnimate(line, extra).unsupported;
}

bool supported(const QString &line, const QString &extra = {})
{
    const AnimateSpec spec = parseAnimate(line, extra);
    return spec.isSupported() && spec.unsupported.isEmpty();
}
} // namespace

TEST(T5GrantsAnimateSpec, GrantedManaAbilityIsReadByTheManaPath)
{
    const AnimateSpec spec = parseAnimate("Animate | Defined$ Self | Types$ Creature | Abilities$ M",
                                          "SVar:M:AB$ Mana | Cost$ T | Produced$ G");
    EXPECT_TRUE(spec.unsupported.isEmpty()) << spec.unsupported.join(",").toStdString();
    EXPECT_EQ(spec.abilities, QStringList{"M"});
}

TEST(T5GrantsAnimateSpec, GrantedManaAbilityWithARiderIsRead)
{
    // The server resolves the rider from the granting card's text (#3592).
    const AnimateSpec spec =
        parseAnimate("Animate | Defined$ Self | Types$ Creature | Abilities$ M",
                     "SVar:M:AB$ Mana | Cost$ T | Produced$ G | SubAbility$ D\nSVar:D:DB$ Draw | NumCards$ 1");
    EXPECT_TRUE(spec.unsupported.isEmpty()) << spec.unsupported.join(",").toStdString();
    EXPECT_EQ(spec.abilities, QStringList{"M"});
}

TEST(T5GrantsAnimateSpec, GrantedManaAbilityWithAnActivationLimitStaysManual)
{
    EXPECT_TRUE(reasons("Animate | Defined$ Self | Types$ Creature | Abilities$ M",
                        "SVar:M:AB$ Mana | Cost$ T | Produced$ G | ActivationLimit$ 1")
                    .contains("grants:Abilities.mana"));
}

TEST(T5GrantsAnimateSpec, GrantedAbilityWithAPerTurnLimitRuns)
{
    const AnimateSpec spec = parseAnimate("Animate | Defined$ Self | Types$ Creature | Abilities$ A",
                                          "SVar:A:AB$ GainLife | Cost$ T | LifeAmount$ 1 | ActivationLimit$ 2");
    EXPECT_TRUE(spec.unsupported.isEmpty()) << spec.unsupported.join(",").toStdString();
    EXPECT_EQ(spec.abilities, QStringList{"A"});
}

TEST(T5GrantsAnimateSpec, GrantedLoyaltyAbilityRunsOnlyWithALoyaltyOnlyCost)
{
    EXPECT_TRUE(supported("Animate | Defined$ Self | Types$ Creature | Abilities$ A",
                          "SVar:A:AB$ Pump | Cost$ AddCounter<1/LOYALTY> | Planeswalker$ True | NumAtt$ 1"));
    EXPECT_FALSE(supported("Animate | Defined$ Self | Types$ Creature | Abilities$ A",
                           "SVar:A:AB$ Pump | Cost$ 1 AddCounter<1/LOYALTY> | Planeswalker$ True | NumAtt$ 1"));
    EXPECT_FALSE(supported("Animate | Defined$ Self | Types$ Creature | Abilities$ A",
                           "SVar:A:AB$ Pump | Cost$ T | Planeswalker$ True | NumAtt$ 1"));
}

TEST(T5GrantsAnimateSpec, GrantedAbilityTurnGateIsJudgedByTheOffer)
{
    const AnimateSpec spec =
        parseAnimate("Animate | Defined$ Self | Types$ Creature | Abilities$ A",
                     "SVar:A:AB$ DealDamage | Cost$ T | ValidTgts$ Any | NumDmg$ 1 | PlayerTurn$ True");
    EXPECT_TRUE(spec.unsupported.isEmpty()) << spec.unsupported.join(",").toStdString();
    // A gate that can't be measured from the animating face stays manual.
    EXPECT_FALSE(supported("Animate | Defined$ Self | Types$ Creature | Abilities$ A",
                           "SVar:A:AB$ DealDamage | Cost$ T | ValidTgts$ Any | NumDmg$ 1 | CheckSVar$ Missing"));
}

TEST(T5GrantsAnimateSpec, GrantedAbilityRestrictionsTheActivatePathDoesNotEnforceStayManual)
{
    for (const char *svar : {"AB$ Draw | Cost$ T | NumCards$ 1 | Boast$ True",
                             "AB$ Draw | Cost$ T | NumCards$ 1 | ActivationZone$ Graveyard",
                             "AB$ Draw | Cost$ T | NumCards$ 1 | ActivationLimit$ X"}) {
        EXPECT_TRUE(reasons("Animate | Defined$ Self | Types$ Creature | Abilities$ A",
                            QStringLiteral("SVar:A:") + QLatin1String(svar))
                        .contains("grants:Abilities.restricted"))
            << svar;
    }
    // Cost parts the payer can't pay keep the cost reason (an Unattach<OriginalHost> cost is paid since #2539).
    EXPECT_TRUE(reasons("Animate | Defined$ Self | Types$ Creature | Abilities$ A",
                        "SVar:A:AB$ Draw | Cost$ AddCounter<1/MATRIX> | NumCards$ 1")
                    .contains("grants:Abilities.cost"));
}

TEST(T5GrantsAnimateSpec, SvarGrantOnlyNamesSvarsOfTheAnimatingFace)
{
    const AnimateSpec spec =
        parseAnimate("Animate | Defined$ Self | Types$ Creature | Power$ 2 | Toughness$ 2 | sVars$ X",
                     "SVar:X:Count$Valid Creature.YouCtrl");
    EXPECT_TRUE(spec.unsupported.isEmpty()) << spec.unsupported.join(",").toStdString();
    EXPECT_TRUE(reasons("Animate | Defined$ Self | Types$ Creature | sVars$ Missing").contains("svar-missing:Missing"));
}

TEST(T5GrantsAnimateSpec, ReplacementGrantStaysManual)
{
    // No per-object replacement grant from an animation buff is read by the server.
    EXPECT_TRUE(reasons("Animate | Defined$ Self | Types$ Creature | Replacements$ R",
                        "SVar:R:R$ Event$ Moved | ValidCard$ Card.Self | Destination$ Exile")
                    .contains("grants:Replacements"));
}

TEST(T5GrantsAnimateSpec, TriggerZonesOtherThanBattlefieldAndExileStayManual)
{
    // A granted trigger is offered from the battlefield, and since #2964 from exile, but from no other zone.
    const QString grant = "Animate | Defined$ Remembered | Duration$ Permanent | Triggers$ T";
    const QString trigger = "SVar:T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ %1 | Execute$ D\n"
                            "SVar:D:DB$ GainLife | LifeAmount$ 1";
    for (const char *zones : {"Battlefield", "Exile", "Battlefield,Exile"}) {
        EXPECT_TRUE(supported(grant, trigger.arg(zones))) << zones;
    }
    for (const char *zones : {"Graveyard", "Hand", "Exile,Graveyard"}) {
        EXPECT_TRUE(reasons(grant, trigger.arg(zones)).contains(QStringLiteral("grants:Triggers.zone:") + zones))
            << zones;
    }
}

TEST(T5GrantsAnimateSpec, TriggerEffectZoneIsReadAsTheZoneWithoutTriggerZones)
{
    const QString grant = "Animate | Defined$ Remembered | Duration$ Permanent | Triggers$ T";
    const QString trigger = "SVar:T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | EffectZone$ %1 | Execute$ D\n"
                            "SVar:D:DB$ GainLife | LifeAmount$ 1";
    EXPECT_TRUE(supported(grant, trigger.arg("Battlefield")));
    EXPECT_TRUE(reasons(grant, trigger.arg("Command")).contains("grants:Triggers.zone:Command"));
}

TEST(T5GrantsAnimateSpec, CombatStaticRunsAndUnreadModesNameTheMode)
{
    EXPECT_TRUE(supported("Animate | ValidTgts$ Creature | staticAbilities$ St",
                          "SVar:St:Mode$ MustAttack | ValidCreature$ Card.Self"));
    EXPECT_TRUE(supported("Animate | ValidTgts$ Creature | staticAbilities$ St",
                          "SVar:St:Mode$ CantRegenerate | ValidCard$ Card.Self"));
    EXPECT_TRUE(supported("Animate | ValidTgts$ Creature | staticAbilities$ St",
                          "SVar:St:Mode$ CantSacrifice | ValidCard$ Card.Self"));
    // Only the receiver reads a granted CantSacrifice, so one about other permanents names the mode. ReduceCost from an
    // animation buff has no reader.
    EXPECT_TRUE(reasons("Animate | ValidTgts$ Creature | staticAbilities$ St",
                        "SVar:St:Mode$ CantSacrifice | ValidCard$ Creature.YouCtrl")
                    .contains("grants:staticAbilities.CantSacrifice"));
    EXPECT_TRUE(reasons("Animate | ValidTgts$ Creature | staticAbilities$ St",
                        "SVar:St:Mode$ Continuous | Affected$ Card.Self | ReduceCost$ 1")
                    .join(",")
                    .startsWith("grants:staticAbilities"));
}
