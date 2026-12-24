// Mode$ DiscardedAll parsing and matching (triggers/discarded.cpp).

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/trigger_mode.h>
#include <libcockatrice/rules/trigger_spec.h>

using namespace rules;

namespace
{

TriggerSpec specOf(const QString &params)
{
    return TriggerSpec::parse(ScriptAbility::parse(params));
}

CardFacts card(bool mine, bool land)
{
    CardFacts facts;
    facts.typesKnown = true;
    facts.youControl = mine;
    if (land) {
        facts.types = {QStringLiteral("Land")};
    } else {
        facts.types = {QStringLiteral("Creature")};
    }
    return facts;
}

bool matchesBatch(const TriggerSpec &spec, const QList<CardFacts> &batch)
{
    const TriggerEventRule *rule = TriggerModeRegistry::instance().ruleFor(spec.event);
    TriggerContext context;
    context.batch = batch;
    return rule && rule->matches(spec, context);
}

} // namespace

TEST(DiscardedAllSpec, ParsesYouDiscard)
{
    const TriggerSpec spec =
        specOf(QStringLiteral("Mode$ DiscardedAll | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ X"));
    ASSERT_TRUE(spec.supported());
    EXPECT_EQ(spec.event, TriggerSpec::Event::DiscardedAll);
    EXPECT_TRUE(TriggerModeRegistry::instance().ruleFor(spec.event)->subjectIsBatch);
    EXPECT_TRUE(matchesBatch(spec, {card(true, false), card(true, true)}));
    EXPECT_FALSE(matchesBatch(spec, {card(false, false)}));
    EXPECT_FALSE(matchesBatch(spec, {}));
}

TEST(DiscardedAllSpec, AnyPlayerAndCardFilter)
{
    const TriggerSpec any = specOf(QStringLiteral("Mode$ DiscardedAll | ValidPlayer$ Player | ValidCard$ Card | Execute$ X"));
    ASSERT_TRUE(any.supported());
    EXPECT_TRUE(matchesBatch(any, {card(false, false)}));
    const TriggerSpec lands = specOf(QStringLiteral("Mode$ DiscardedAll | ValidPlayer$ You | ValidCard$ Land | Execute$ X"));
    ASSERT_TRUE(lands.supported());
    EXPECT_FALSE(matchesBatch(lands, {card(true, false)}));
    EXPECT_TRUE(matchesBatch(lands, {card(true, false), card(true, true)}));
}

TEST(DiscardedAllSpec, UntrackedFormsStayManual)
{
    // FirstTime$ True is read generically as one offer a turn (the activation counter).
    EXPECT_TRUE(
        specOf(QStringLiteral("Mode$ DiscardedAll | ValidPlayer$ You | FirstTime$ True | Execute$ X")).supported());
    EXPECT_FALSE(specOf(QStringLiteral("Mode$ DiscardedAll | ValidPlayer$ You | Random$ True | Execute$ X")).supported());
    EXPECT_FALSE(
        specOf(QStringLiteral("Mode$ DiscardedAll | ValidCard$ Card.YouCtrl | ValidCause$ Card.YouCtrl | Execute$ X"))
            .supported());
}

TEST(DiscardedAllSpec, ActivationLimitIsTheGenericGate)
{
    EXPECT_TRUE(specOf(QStringLiteral("Mode$ DiscardedAll | ValidPlayer$ You | ActivationLimit$ 1 | Execute$ X")).supported());
}

TEST(DiscardedAllSpec, ValidCauseJudgesTheCommandsController)
{
    const TriggerSpec opp =
        specOf(QStringLiteral("Mode$ DiscardedAll | ValidPlayer$ You | ValidCause$ SpellAbility.OppCtrl | Execute$ X"));
    ASSERT_TRUE(opp.supported());
    EXPECT_TRUE(opp.validCauseSpellAbility);
    EXPECT_EQ(opp.validCausePlayer, TriggerSpec::PlayerFilter::Opponent);
    const TriggerEventRule *rule = TriggerModeRegistry::instance().ruleFor(opp.event);
    ASSERT_NE(rule, nullptr);
    TriggerContext context;
    context.batch = {card(true, false)};
    context.sourceKnown = true;
    context.sourceIsController = false;
    EXPECT_TRUE(rule->matches(opp, context));
    context.sourceIsController = true; // my own spell made me discard
    EXPECT_FALSE(rule->matches(opp, context));
    context.sourceKnown = false; // a hand-made discard has no cause: never matches
    context.sourceIsController = false;
    EXPECT_FALSE(rule->matches(opp, context));

    const TriggerSpec mine = specOf(
        QStringLiteral("Mode$ DiscardedAll | ValidPlayer$ Player | ValidCause$ SpellAbility.YouCtrl | Execute$ X"));
    ASSERT_TRUE(mine.supported());
    context.sourceKnown = true;
    context.sourceIsController = true;
    EXPECT_TRUE(rule->matches(mine, context));

    // Other cause words stay manual, with the shared reader's reason.
    const TriggerSpec land = specOf(QStringLiteral("Mode$ DiscardedAll | ValidCause$ Spell.Foo | Execute$ X"));
    EXPECT_FALSE(land.supported());
    EXPECT_TRUE(land.unsupported.contains(QStringLiteral("trigger-param:DiscardedAll.ValidCause")));
}
