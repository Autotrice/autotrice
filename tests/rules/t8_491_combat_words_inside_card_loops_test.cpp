/** @file t8_491_combat_words_inside_card_loops_test.cpp
 *  @brief t8-491: combat words inside a RepeatCards loop.
 *  - `RepeatCards$ Creature.attacking Player` / `Creature.attackingYouOrYourPW` parse (the pool is matched on the
 *    battlefield, where the resolver fills the combat facts and refuses an Unknown answer).
 *  - a pump amount counted per iteration (`NumAtt$ +X`, `X:Count$Valid Creature.DefenderCtrlForRemembered`) is left
 *    to the resolver instead of refused.
 *  - `DefenderCtrlForRemembered` reads the remembered attacker's defender: only a caller that allows combat refs may
 *    parse it, and it answers Unknown until the facts are read.
 *  - `CopyPermanent | TokenBlocking$ Imprinted` parses and is supported (Mirror Match).
 *  Made-up cards only.
 *  @ingroup Tests
 */

#include <QMap>
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/copy_spec.h>
#include <libcockatrice/rules/repeat_each.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/valid_selector.h>

using namespace rules;

namespace
{

RepeatEachPlan planFor(const QString &repeatCards, const QMap<QString, QString> &svars)
{
    return RepeatEachPlan::parse(
        ScriptAbility::parse(
            QStringLiteral("DB$ RepeatEach | RepeatCards$ %1 | RepeatSubAbility$ DBSub").arg(repeatCards)),
        svars);
}

CardFacts creatureFacts()
{
    CardFacts facts;
    facts.typesKnown = true;
    facts.types = {QStringLiteral("Creature")};
    return facts;
}

} // namespace

TEST(T8_491CombatWordsInsideCardLoops, HolgaPoolAndPumpCountAreSupported)
{
    // Holga, Relentless Rager: RepeatCards over every creature attacking a player, then a pump for each creature that
    // player controls. The count names the pass's attacker as Remembered.
    const QMap<QString, QString> svars{
        {QStringLiteral("DBSub"), QStringLiteral("DB$ Pump | Defined$ Remembered | NumAtt$ +X")},
        {QStringLiteral("X"), QStringLiteral("Count$Valid Creature.DefenderCtrlForRemembered")}};
    const RepeatEachPlan plan = planFor(QStringLiteral("Creature.attacking Player"), svars);
    EXPECT_TRUE(plan.isSupported()) << plan.reasons.join(QLatin1Char(',')).toStdString();
}

TEST(T8_491CombatWordsInsideCardLoops, MirrorMatchPoolIsSupported)
{
    // Mirror Match: one pass per creature attacking the caster or their planeswalker, the pass card imprinted, and
    // the copy made blocking it.
    const QMap<QString, QString> svars{
        {QStringLiteral("DBSub"), QStringLiteral("DB$ CopyPermanent | Defined$ Imprinted | "
                                                 "TokenBlocking$ Imprinted | RememberTokens$ True")}};
    const RepeatEachPlan plan = planFor(QStringLiteral("Creature.attackingYouOrYourPW"), svars);
    EXPECT_TRUE(plan.isSupported()) << plan.reasons.join(QLatin1Char(',')).toStdString();
}

TEST(T8_491CombatWordsInsideCardLoops, MirrorMatchFullLineMarksTheTokensTheDelayedExileReads)
{
    // The whole printed chain: a cast-timing restriction on the loop, and a delayed trigger after it that reads the
    // tokens every pass remembered.
    const QMap<QString, QString> svars{
        {QStringLiteral("DBSub"), QStringLiteral("DB$ CopyPermanent | Defined$ Imprinted | "
                                                 "TokenBlocking$ Imprinted | RememberTokens$ True")},
        {QStringLiteral("DelTrig"), QStringLiteral("DB$ DelayedTrigger | Mode$ Phase | Phase$ EndCombat | "
                                                   "Execute$ TrigExile | RememberObjects$ Remembered")}};
    const RepeatEachPlan plan = RepeatEachPlan::parse(
        ScriptAbility::parse(QStringLiteral("SP$ RepeatEach | ActivationPhases$ Declare Blockers | "
                                            "RepeatCards$ Creature.attackingYouOrYourPW | UseImprinted$ True | "
                                            "RepeatSubAbility$ DBSub | SubAbility$ DelTrig")),
        svars);
    ASSERT_TRUE(plan.isSupported()) << plan.reasons.join(QLatin1Char(',')).toStdString();
    ASSERT_EQ(plan.chain.size(), 1);
    CopySpec spec;
    ASSERT_TRUE(CopySpec::parse(plan.chain.first(), svars, spec));
    EXPECT_TRUE(spec.unsupported.isEmpty()) << spec.unsupported.join(QLatin1Char(',')).toStdString();
    EXPECT_TRUE(spec.tokensReadLater);
}

TEST(T8_491CombatWordsInsideCardLoops, PoolCombatWordsStillRefusedForOtherForms)
{
    // attacking <player spec> is only as readable as the facts: a form the facts can't name stays unsupported.
    const RepeatEachPlan plan =
        planFor(QStringLiteral("Creature.attacking Player.SomeoneOdd"), QMap<QString, QString>());
    EXPECT_FALSE(plan.isSupported());
}

TEST(T8_491CombatWordsInsideCardLoops, DefenderCtrlForRememberedNeedsCombatRefs)
{
    EXPECT_TRUE(ValidSelector::parse(QStringLiteral("Creature.DefenderCtrlForRemembered"), {.allowCombatRefs = true})
                    .isSupported());
    // Everywhere else it stays unsupported, so the ability is reported manual instead of answering Unknown forever.
    const ValidSelector plain = ValidSelector::parse(QStringLiteral("Creature.DefenderCtrlForRemembered"));
    EXPECT_FALSE(plain.isSupported());
    EXPECT_TRUE(plain.unsupported.contains(QStringLiteral("DefenderCtrlForRemembered")));
}

TEST(T8_491CombatWordsInsideCardLoops, DefenderCtrlForRememberedReadsTheAttack)
{
    const ValidSelector selector =
        ValidSelector::parse(QStringLiteral("Creature.DefenderCtrlForRemembered"), {.allowCombatRefs = true});
    ASSERT_TRUE(selector.isSupported());

    CardFacts facts = creatureFacts();
    // The remembered attacker's defender is not read: Unknown, never No.
    EXPECT_EQ(selector.matches(facts), Match::Unknown);
    facts.combat.rememberedDefenderCtrlKnown = true;
    facts.combat.rememberedDefenderCtrl = true;
    EXPECT_EQ(selector.matches(facts), Match::Yes);
    facts.combat.rememberedDefenderCtrl = false;
    EXPECT_EQ(selector.matches(facts), Match::No);
    // Not a creature: the base word still excludes it.
    CardFacts land;
    land.typesKnown = true;
    land.types = {QStringLiteral("Land")};
    land.combat.rememberedDefenderCtrlKnown = true;
    EXPECT_EQ(selector.matches(land), Match::No);
}

TEST(T8_491CombatWordsInsideCardLoops, TokenBlockingParsesAndIsSupported)
{
    CopySpec spec;
    ASSERT_TRUE(CopySpec::parse(
        ScriptAbility::parse(QStringLiteral("DB$ CopyPermanent | Defined$ Imprinted | TokenBlocking$ Imprinted")), {},
        spec));
    EXPECT_TRUE(spec.unsupported.isEmpty()) << spec.unsupported.join(QLatin1Char(',')).toStdString();
    EXPECT_TRUE(spec.blocking);
    EXPECT_EQ(spec.blockingDefined, QStringLiteral("Imprinted"));

    // `TokenBlocking$ True` names no card to block, so it is refused rather than read as an arbitrary block.
    CopySpec bare;
    EXPECT_TRUE(CopySpec::parse(
        ScriptAbility::parse(QStringLiteral("DB$ CopyPermanent | Defined$ Imprinted | TokenBlocking$ True")), {},
        bare));
    EXPECT_FALSE(bare.unsupported.isEmpty());

    CardFace face;
    face.name = QStringLiteral("Test Match");
    face.manaCost = QStringLiteral("1 U");
    face.types = QStringLiteral("Instant");
    face.abilities = {
        ScriptAbility::parse(QStringLiteral("SP$ CopyPermanent | Defined$ Imprinted | TokenBlocking$ Imprinted"))};
    const FaceSupport support = checkSupport(face);
    ASSERT_EQ(support.abilities.size(), 1);
    EXPECT_TRUE(support.abilities[0].supported) << support.abilities[0].reasons.join(QLatin1Char(',')).toStdString();

    // The form the handler can't plan (it only reads the imprinted set) stays manual.
    CardFace other;
    other.name = QStringLiteral("Test Other Match");
    other.manaCost = QStringLiteral("1 U");
    other.types = QStringLiteral("Instant");
    other.abilities = {ScriptAbility::parse(
        QStringLiteral("SP$ CopyPermanent | Defined$ Imprinted | TokenBlocking$ TriggeredAttacker"))};
    const FaceSupport otherSupport = checkSupport(other);
    ASSERT_EQ(otherSupport.abilities.size(), 1);
    EXPECT_FALSE(otherSupport.abilities[0].supported);
    EXPECT_TRUE(otherSupport.abilities[0].reasons.contains(QStringLiteral("param:CopyPermanent.TokenBlocking")))
        << otherSupport.abilities[0].reasons.join(QLatin1Char(',')).toStdString();
}
