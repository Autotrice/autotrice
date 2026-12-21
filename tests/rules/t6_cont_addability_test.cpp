// t6-cont-addability: a Continuous `AddAbility$` grant whose granted line is an ordinary activated or mana
// ability must be judged by the same readers the activation path uses. Two shared seams are covered here:
//  - `ConditionDefined$ Self | ConditionPresent$ <selector> | ConditionCompare$` on a granted line is the
//    activation gate of the permanent that received the ability, so StaticCondition reads it.
//  - `AB$ ManaReflected | Valid$ Defined.Self` reflects the permanent's own colours, so the mana path reads it.
// Scripts are made-up cards; the shapes are the ones Forge cards use.

#include <gtest/gtest.h>
#include <libcockatrice/rules/ability_grant.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/mana_ability.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/static_condition.h>
#include <libcockatrice/rules/valid_selector.h>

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

CardFacts cardFacts(bool source, const QStringList &types)
{
    CardFacts facts;
    facts.typesKnown = true;
    facts.types = types;
    facts.isSource = source;
    facts.youControl = true;
    return facts;
}
} // namespace

// Sorcerer's Wand shape: the granted damage ability is gated on the receiver being a non-Wizard creature.
TEST(T6ContAddabilityTest, AGrantedAbilityGateOnTheReceiverIsRead)
{
    const char *body = "S:Mode$ Continuous | AffectedDefined$ Equipped | Affected$ Creature | AddAbility$ A\n"
                       "SVar:A:AB$ DealDamage | Cost$ T | ValidTgts$ Planeswalker,Player | NumDmg$ 1 | "
                       "ConditionDefined$ Self | ConditionPresent$ Creature.nonWizard | SubAbility$ B\n"
                       "SVar:B:DB$ DealDamage | Defined$ Targeted | NumDmg$ 2 | ConditionDefined$ Self | "
                       "ConditionPresent$ Creature.Wizard\n";
    const QStringList reasons = reasonsOf(body);
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(',').toStdString();
    const AbilityGrant grant = grantOf(body);
    EXPECT_TRUE(grant.abilitiesRun);
    EXPECT_TRUE(grant.activatedOnly);

    const CardFace face = faceOf(body);
    const StaticCondition gate = StaticCondition::parseParams(grantedAbilityLine(face, QStringLiteral("A")));
    ASSERT_TRUE(gate.isSupported()) << gate.reasons.join(',').toStdString();
    EXPECT_TRUE(gate.conditional);
    EXPECT_TRUE(gate.hasPresence);
    EXPECT_TRUE(gate.presentSelfOnly);
    BoardView plain;
    plain.battlefield = {cardFacts(true, {QStringLiteral("Creature")})};
    EXPECT_EQ(gate.evaluate(gate.measure(plain, face.svars)), Match::Yes);
    BoardView wizard;
    wizard.battlefield = {cardFacts(true, {QStringLiteral("Creature"), QStringLiteral("Wizard")})};
    EXPECT_EQ(gate.evaluate(gate.measure(wizard, face.svars)), Match::No);
}

// Frenetic Sliver shape: `ConditionPresent$ Card.Self` with no ConditionDefined$ counts the battlefield, where
// only the source matches Card.Self.
TEST(T6ContAddabilityTest, AGrantedFlipCoinGateOnTheSourceIsRead)
{
    const char *body = "S:Mode$ Continuous | Affected$ Sliver | AddAbility$ A\n"
                       "SVar:A:AB$ FlipCoin | Cost$ 0 | ConditionPresent$ Card.Self | ConditionCompare$ EQ1 | "
                       "WinSubAbility$ B | LoseSubAbility$ C\n"
                       "SVar:B:DB$ ChangeZone | Origin$ Battlefield | Destination$ Exile | Defined$ Self\n"
                       "SVar:C:DB$ Sacrifice\n";
    const QStringList reasons = reasonsOf(body);
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(',').toStdString();
    const AbilityGrant grant = grantOf(body);
    EXPECT_TRUE(grant.abilitiesRun);

    const CardFace face = faceOf(body);
    const StaticCondition gate = StaticCondition::parseParams(grantedAbilityLine(face, QStringLiteral("A")));
    ASSERT_TRUE(gate.isSupported()) << gate.reasons.join(',').toStdString();
    EXPECT_FALSE(gate.presentSelfOnly);
    BoardView here;
    here.battlefield = {cardFacts(true, {QStringLiteral("Creature")}), cardFacts(false, {QStringLiteral("Creature")})};
    EXPECT_EQ(gate.evaluate(gate.measure(here, face.svars)), Match::Yes);
    BoardView gone;
    gone.battlefield = {cardFacts(false, {QStringLiteral("Creature")})};
    EXPECT_EQ(gate.evaluate(gate.measure(gone, face.svars)), Match::No);
}

// Katilda, Dawnhart Prime shape: the granted mana ability reflects the permanent's own colours.
TEST(T6ContAddabilityTest, AReflectedManaGrantOnItselfIsRead)
{
    const char *body = "S:Mode$ Continuous | Affected$ Creature.Human+YouCtrl | AddAbility$ A\n"
                       "SVar:A:AB$ ManaReflected | Cost$ T | Valid$ Defined.Self | ColorOrType$ Color | "
                       "ReflectProperty$ Is\n";
    const QStringList reasons = reasonsOf(body);
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(',').toStdString();
    const AbilityGrant grant = grantOf(body);
    EXPECT_TRUE(grant.manaOnly);

    const CardFace face = faceOf(body);
    const ManaAbility mana = parseGrantedMana(face, grantedAbilityLine(face, QStringLiteral("A")), QStringLiteral("A"));
    EXPECT_TRUE(mana.unsupported.isEmpty()) << mana.unsupported.join(',').toStdString();
    EXPECT_TRUE(mana.reflected);
    EXPECT_TRUE(mana.reflectIs);
    EXPECT_EQ(mana.reflectValid.matches(cardFacts(true, {QStringLiteral("Creature")})), Match::Yes);
    EXPECT_EQ(mana.reflectValid.matches(cardFacts(false, {QStringLiteral("Creature")})), Match::No);
}

// A line carrying both presence spellings keeps `IsPresent$` for its own reader: the `Condition*` keys are not read
// over it, so no count silently replaces another gate.
TEST(T6ContAddabilityTest, IsPresentAndConditionPresentTogetherStayManual)
{
    const StaticCondition gate = StaticCondition::parseParams(
        ScriptAbility::parse(QStringLiteral("AB$ DealDamage | IsPresent$ Creature.YouCtrl | "
                                            "ConditionDefined$ Self | ConditionPresent$ Card.Self")));
    EXPECT_TRUE(gate.hasPresence);
    EXPECT_FALSE(gate.presentSelfOnly); // IsPresent's count is kept, not replaced by ConditionPresent's
    EXPECT_FALSE(gate.isSupported());
    // The kept selector is IsPresent$ Creature.YouCtrl: it matches a creature that is not the source.
    EXPECT_EQ(gate.presentSelector.matches(cardFacts(false, {QStringLiteral("Creature")})), Match::Yes);
}

// A gate on an object the granted line doesn't carry (an earlier link's remembering) stays manual.
TEST(T6ContAddabilityTest, AGateOnAnotherObjectStaysManual)
{
    const char *body = "S:Mode$ Continuous | AffectedDefined$ Equipped | Affected$ Creature | AddAbility$ A\n"
                       "SVar:A:AB$ DealDamage | Cost$ T | ValidTgts$ Any | NumDmg$ 1 | "
                       "ConditionDefined$ Remembered | ConditionPresent$ Creature\n";
    const QStringList reasons = reasonsOf(body);
    EXPECT_TRUE(reasons.contains(QStringLiteral("static-param:Continuous.AddAbility.DealDamage")))
        << reasons.join(',').toStdString();
    EXPECT_FALSE(grantOf(body).abilitiesRun);
    EXPECT_FALSE(StaticCondition::parseParams(grantedAbilityLine(faceOf(body), QStringLiteral("A"))).isSupported());
}

// A zone other than the battlefield is not one the activation gate counts.
TEST(T6ContAddabilityTest, AGateInAnotherZoneStaysManual)
{
    const char *body = "S:Mode$ Continuous | AffectedDefined$ Equipped | Affected$ Creature | AddAbility$ A\n"
                       "SVar:A:AB$ DealDamage | Cost$ T | ValidTgts$ Any | NumDmg$ 1 | "
                       "ConditionPresent$ Card.Self | ConditionZone$ Graveyard\n";
    EXPECT_FALSE(grantOf(body).abilitiesRun);
    EXPECT_FALSE(StaticCondition::parseParams(grantedAbilityLine(faceOf(body), QStringLiteral("A"))).isSupported());
}

// The selector's own unreadable part is named, not swallowed by the gate.
TEST(T6ContAddabilityTest, ARefusedSelectorPartIsNamed)
{
    const StaticCondition gate =
        StaticCondition::parseParams(ScriptAbility::parse(QStringLiteral("AB$ DealDamage | ConditionDefined$ Self | "
                                                                         "ConditionPresent$ Creature.NotAThing")));
    EXPECT_FALSE(gate.isSupported());
    EXPECT_FALSE(gate.reasons.isEmpty());
}

// A reflected mana ability whose `Valid$` form is still unread stays manual.
TEST(T6ContAddabilityTest, AReflectedManaGrantWithAnUnreadValidStaysManual)
{
    const char *body = "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddAbility$ A\n"
                       "SVar:A:AB$ ManaReflected | Cost$ T | Valid$ Defined.ChosenCard | ColorOrType$ Color | "
                       "ReflectProperty$ Is\n";
    const CardFace face = faceOf(body);
    const ManaAbility mana = parseGrantedMana(face, grantedAbilityLine(face, QStringLiteral("A")), QStringLiteral("A"));
    EXPECT_FALSE(mana.unsupported.isEmpty());
    EXPECT_FALSE(grantOf(body).manaOnly);
}
