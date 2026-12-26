// t5b-cont-addability: a Continuous `AddAbility$` grant reports the reason of the granted line's own reader, not a
// blanket "the server does not run abilities a static grants": a granted line the mana or activate path runs is not
// the line's blocker, and a granted mana line names the mana path's refusal.
// Scripts are made-up cards; the shapes are the ones Forge cards use.

#include <gtest/gtest.h>
#include <libcockatrice/rules/ability_grant.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
CardFace faceOf(const char *body)
{
    const QString text = QStringLiteral("Name:Test Lord\nManaCost:2\nTypes:Artifact\n") + QString::fromUtf8(body);
    return CardScript::parse(text).faces.value(0);
}

QStringList reasonsOf(const char *body)
{
    const CardFace face = faceOf(body);
    return checkStaticLine(face, face.statics.value(0));
}

AbilityGrant grantOf(const char *body)
{
    const CardFace face = faceOf(body);
    return AbilityGrant::parse(face.statics.value(0), face);
}

bool names(const QStringList &reasons, const char *reason)
{
    return reasons.contains(QLatin1String(reason));
}
} // namespace

// The mana path runs the granted mana ability; the line's other key is the refusal, so the AddAbility key must not
// be reported as one too.
TEST(T5ContAddabilitySpecTest, AManaGrantTheManaPathRunsIsNotNamedAsTheBlocker)
{
    const char *body = "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddAbility$ M | SetName$ Renamed\n"
                       "SVar:M:AB$ Mana | Cost$ T | Produced$ G\n";
    const QStringList reasons = reasonsOf(body);
    EXPECT_TRUE(names(reasons, "static-param:Continuous.SetName")) << reasons.join(',').toStdString();
    EXPECT_FALSE(names(reasons, "static-param:Continuous.AddAbility.Mana")) << reasons.join(',').toStdString();
    EXPECT_TRUE(grantOf(body).manaOnly);
    EXPECT_TRUE(grantOf(body).abilitiesRun);
}

TEST(T5ContAddabilitySpecTest, AnActivatedGrantTheActivatePathRunsIsNotNamedAsTheBlocker)
{
    const char *body = "S:Mode$ Continuous | Affected$ Card.Self | AddAbility$ D | SetName$ Renamed\n"
                       "SVar:D:AB$ Draw | Cost$ 3 T Discard<1/Card> | NumCards$ 1\n";
    const QStringList reasons = reasonsOf(body);
    EXPECT_TRUE(names(reasons, "static-param:Continuous.SetName")) << reasons.join(',').toStdString();
    EXPECT_FALSE(names(reasons, "static-param:Continuous.AddAbility.Draw")) << reasons.join(',').toStdString();
    EXPECT_TRUE(grantOf(body).activatedOnly);
    EXPECT_TRUE(grantOf(body).abilitiesRun);

    // The CDA flag beside an ability grant is only a marker since #2052 (CDA-MARKER), so it is not a blocker either.
    const char *cda = "S:Mode$ Continuous | Affected$ Card.Self | CharacteristicDefining$ True | AddAbility$ D\n"
                      "SVar:D:AB$ Draw | Cost$ 3 T Discard<1/Card> | NumCards$ 1\n";
    const QStringList cdaReasons = reasonsOf(cda);
    EXPECT_FALSE(names(cdaReasons, "static-param:Continuous.CharacteristicDefining"))
        << cdaReasons.join(',').toStdString();
    EXPECT_FALSE(names(cdaReasons, "static-param:Continuous.AddAbility.Draw")) << cdaReasons.join(',').toStdString();
}

// A granted mana line with a rider: the mana path is the reader that runs it, and its reason is the one reported.
TEST(T5ContAddabilitySpecTest, AGrantedManaLineNamesTheManaPathsRefusal)
{
    const char *body = "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddAbility$ M\n"
                       "SVar:M:AB$ Mana | Cost$ T | Produced$ G | SubAbility$ E\n"
                       "SVar:E:DB$ Effect | StaticAbilities$ St\n"
                       "SVar:St:Mode$ Continuous | Affected$ Card.Self | AddKeyword$ Flying\n";
    const QStringList reasons = reasonsOf(body);
    EXPECT_TRUE(names(reasons, "static-param:Continuous.AddAbility.Mana")) << reasons.join(',').toStdString();
    EXPECT_TRUE(names(reasons, "granted:grant:Mana.rider")) << reasons.join(',').toStdString();
    EXPECT_FALSE(grantOf(body).abilitiesRun);
}

// The activate path runs the activation, but the granted effect reads a parameter no handler does: still manual.
TEST(T5ContAddabilitySpecTest, AGrantedEffectParamNoHandlerReadsStaysManual)
{
    const char *body = "S:Mode$ Continuous | Affected$ Land.YouCtrl | AddAbility$ C\n"
                       "SVar:C:AB$ Counter | Cost$ T | TargetType$ Spell | ValidTgts$ Card | "
                       "ConditionWouldDestroy$ Land.YouCtrl\n";
    const QStringList reasons = reasonsOf(body);
    EXPECT_TRUE(names(reasons, "static-param:Continuous.AddAbility.Counter")) << reasons.join(',').toStdString();
    EXPECT_TRUE(names(reasons, "granted:param:Counter.ConditionWouldDestroy")) << reasons.join(',').toStdString();
    EXPECT_FALSE(grantOf(body).abilitiesRun);
}

// A cost the activate path cannot pay: no path runs the line, so its API stays named.
TEST(T5ContAddabilitySpecTest, AGrantedLineWithAnUnpayableCostStaysManual)
{
    const char *body = "S:Mode$ Continuous | AffectedDefined$ Equipped | AddAbility$ T\n"
                       "SVar:T:AB$ Tap | Cost$ T AddCounter<1/MATRIX> | ValidTgts$ Creature\n";
    const QStringList reasons = reasonsOf(body);
    EXPECT_TRUE(names(reasons, "static-param:Continuous.AddAbility.Tap")) << reasons.join(',').toStdString();
    EXPECT_FALSE(grantOf(body).abilitiesRun);
}

// #2539: unattaching the granting card is a cost the activate path pays, so the line runs.
TEST(T5ContAddabilitySpecTest, AGrantedLineWithAnUnattachCostRuns)
{
    const char *body = "S:Mode$ Continuous | AffectedDefined$ Equipped | AddAbility$ T\n"
                       "SVar:T:AB$ Tap | Cost$ T Unattach<OriginalHost/Test Rock> | ValidTgts$ Creature\n";
    const QStringList reasons = reasonsOf(body);
    EXPECT_FALSE(names(reasons, "static-param:Continuous.AddAbility.Tap")) << reasons.join(',').toStdString();
    EXPECT_TRUE(grantOf(body).abilitiesRun);
}

TEST(T5ContAddabilitySpecTest, ARunnableGrantReportsNothing)
{
    for (const char *body : {"S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddAbility$ D\n"
                             "SVar:D:AB$ DealDamage | Cost$ 1 | ValidTgts$ Any | NumDmg$ 1\n",
                             "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddAbility$ M\n"
                             "SVar:M:AB$ Mana | Cost$ T | Produced$ G\n",
                             // One mana and one activated line: each reader runs its part.
                             "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddAbility$ M & D\n"
                             "SVar:M:AB$ Mana | Cost$ T | Produced$ G\n"
                             "SVar:D:AB$ Draw | Cost$ 2 | NumCards$ 1\n"}) {
        const QStringList reasons = reasonsOf(body);
        EXPECT_TRUE(reasons.isEmpty()) << reasons.join(',').toStdString();
        const AbilityGrant g = grantOf(body);
        EXPECT_TRUE(g.runs) << g.unsupported.join(',').toStdString();
        EXPECT_TRUE(g.abilitiesRun);
    }
}

// An outer condition the server cannot measure is still the line's blocker, and is reported as itself.
TEST(T5ContAddabilitySpecTest, AnUnmeasurableOuterConditionKeepsItsOwnReason)
{
    const char *body = "S:Mode$ Continuous | Affected$ Creature.YouCtrl | Condition$ PlayerTurn | "
                       "CheckSVar$ Missing | SVarCompare$ EQ0 | AddAbility$ M\n"
                       "SVar:M:AB$ Mana | Cost$ T | Produced$ G\n";
    const QStringList reasons = reasonsOf(body);
    EXPECT_TRUE(names(reasons, "static-param:Continuous.CheckSVar")) << reasons.join(',').toStdString();
    EXPECT_FALSE(names(reasons, "static-param:Continuous.AddAbility.Mana")) << reasons.join(',').toStdString();
}
