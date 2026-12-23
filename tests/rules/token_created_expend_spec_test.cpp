// W20-14 part 2: TokenCreated, TokenCreatedOnce, and ManaExpend triggers.
// Trigger lines and cards are made up.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/trigger_mode.h>
#include <libcockatrice/rules/trigger_spec.h>

using namespace rules;

namespace
{

TriggerSpec specOf(const QString &line)
{
    return TriggerSpec::parse(ScriptAbility::parse(line));
}

FaceSupport supportOf(const QString &script)
{
    return checkSupport(CardScript::parse(script).faces[0]);
}

CardFacts tokenFacts(const QStringList &types, bool youControl, bool youOwn)
{
    CardFacts f;
    f.typesKnown = true;
    f.types = types;
    f.tokenKnown = true;
    f.isToken = true;
    f.youControl = youControl;
    f.ownerKnown = true;
    f.youOwn = youOwn;
    return f;
}

} // namespace

TEST(TokenCreatedExpendSpecTest, TokenCreatedParsesSupportedForms)
{
    const TriggerSpec you = specOf("Mode$ TokenCreated | ValidPlayer$ You | ValidToken$ Card.token+YouCtrl | "
                                   "TriggerZones$ Battlefield | Execute$ X");
    EXPECT_EQ(you.event, TriggerSpec::Event::TokenCreated);
    EXPECT_TRUE(you.supported()) << you.unsupported.join(",").toStdString();
    EXPECT_EQ(you.player, TriggerSpec::PlayerFilter::You);
    EXPECT_TRUE(you.watchesFrom("table"));

    const TriggerSpec gated = specOf("Mode$ TokenCreated | ValidPlayer$ You | ValidToken$ Blood | "
                                     "IsPresent$ Blood.token+YouCtrl | PresentCompare$ GE5 | "
                                     "TriggerZones$ Battlefield | Execute$ X");
    EXPECT_TRUE(gated.supported()) << gated.unsupported.join(",").toStdString();
    EXPECT_TRUE(gated.gate.conditional);

    const TriggerSpec any = specOf("Mode$ TokenCreated | Execute$ X");
    EXPECT_TRUE(any.supported()) << any.unsupported.join(",").toStdString();
    EXPECT_EQ(any.player, TriggerSpec::PlayerFilter::Any);

    const TriggerSpec grave =
        specOf("Mode$ TokenCreated | ValidPlayer$ Opponent | TriggerZones$ Graveyard | Execute$ X");
    EXPECT_TRUE(grave.supported()) << grave.unsupported.join(",").toStdString();
    EXPECT_EQ(grave.player, TriggerSpec::PlayerFilter::Opponent);
    EXPECT_TRUE(grave.watchesFrom("grave"));
}

TEST(TokenCreatedExpendSpecTest, TokenCreatedOddFormsKeepReasons)
{
    // Player.Other is the opponents, which the ValidPlayer$ reader already knows.
    const TriggerSpec other = specOf("Mode$ TokenCreated | ValidPlayer$ Player.Other | Execute$ X");
    EXPECT_EQ(other.player, TriggerSpec::PlayerFilter::Opponent);
    EXPECT_FALSE(other.unsupported.contains("trigger-param:TokenCreated.ValidPlayer"));
    EXPECT_TRUE(specOf("Mode$ TokenCreated | ValidToken$ Card.bogusFilter | Execute$ X")
                    .unsupported.contains("valid:bogusFilter"));
    // #2721 watches the hand; the ante zone has no watcher.
    EXPECT_TRUE(specOf("Mode$ TokenCreated | TriggerZones$ Hand | Execute$ X").supported());
    EXPECT_TRUE(specOf("Mode$ TokenCreated | TriggerZones$ Ante | Execute$ X")
                    .unsupported.contains("trigger-param:TokenCreated.TriggerZones"));
    EXPECT_TRUE(specOf("Mode$ TokenCreated | OptionalDecider$ Opponent | Execute$ X")
                    .unsupported.contains("trigger-param:TokenCreated.OptionalDecider"));
    EXPECT_TRUE(specOf("Mode$ TokenCreated | ExtraParam$ 1 | Execute$ X")
                    .unsupported.contains("trigger-param:TokenCreated.ExtraParam"));
}

TEST(TokenCreatedExpendSpecTest, TokenCreatedOnceParsesSupportedAndUnsupportedForms)
{
    const TriggerSpec staff = specOf("Mode$ TokenCreatedOnce | ValidToken$ Creature.YouOwn | "
                                     "TriggerZones$ Battlefield | Execute$ X");
    EXPECT_EQ(staff.event, TriggerSpec::Event::TokenCreatedOnce);
    EXPECT_TRUE(staff.supported()) << staff.unsupported.join(",").toStdString();
    EXPECT_EQ(staff.player, TriggerSpec::PlayerFilter::Any);
    EXPECT_FALSE(staff.onlyFirstToken);

    const TriggerSpec akim = specOf("Mode$ TokenCreatedOnce | OnlyFirst$ You | TriggerZones$ Battlefield | Execute$ X");
    EXPECT_EQ(akim.event, TriggerSpec::Event::TokenCreatedOnce);
    EXPECT_TRUE(akim.supported()) << akim.unsupported.join(",").toStdString();
    EXPECT_EQ(akim.player, TriggerSpec::PlayerFilter::You);
    EXPECT_TRUE(akim.onlyFirstToken);

    const TriggerSpec oppFirst = specOf("Mode$ TokenCreatedOnce | OnlyFirst$ Opponent | Execute$ X");
    EXPECT_TRUE(oppFirst.supported()) << oppFirst.unsupported.join(",").toStdString();
    EXPECT_EQ(oppFirst.player, TriggerSpec::PlayerFilter::Opponent);
    EXPECT_TRUE(oppFirst.onlyFirstToken);

    EXPECT_TRUE(specOf("Mode$ TokenCreatedOnce | OnlyFirst$ True | Execute$ X")
                    .unsupported.contains("trigger-param:TokenCreatedOnce.OnlyFirst"));
    EXPECT_TRUE(specOf("Mode$ TokenCreatedOnce | OnlyFirst$ Player | Execute$ X")
                    .unsupported.contains("trigger-param:TokenCreatedOnce.OnlyFirst"));
    EXPECT_TRUE(specOf("Mode$ TokenCreatedOnce | ValidPlayer$ You | OnlyFirst$ Opponent | Execute$ X")
                    .unsupported.contains("trigger-param:TokenCreatedOnce.OnlyFirst"));
    // Exile is a zone a watcher can sit in, so it is no reason to stay manual.
    const TriggerSpec exiled = specOf("Mode$ TokenCreatedOnce | TriggerZones$ Exile | Execute$ X");
    EXPECT_TRUE(exiled.supported()) << exiled.unsupported.join(",").toStdString();
    EXPECT_TRUE(exiled.watchesFrom("rfg"));
}

TEST(TokenCreatedExpendSpecTest, TokenCreatedAndOnceRulesMatch)
{
    const TriggerEventRule *createdRule = TriggerModeRegistry::instance().ruleFor(TriggerSpec::Event::TokenCreated);
    ASSERT_NE(createdRule, nullptr);
    const TriggerEventRule *onceRule = TriggerModeRegistry::instance().ruleFor(TriggerSpec::Event::TokenCreatedOnce);
    ASSERT_NE(onceRule, nullptr);
    EXPECT_EQ(onceRule->once, TriggerEventRule::Once::PerTokenBatch);

    const TriggerSpec blood = specOf("Mode$ TokenCreated | ValidPlayer$ You | ValidToken$ Blood | Execute$ X");
    TriggerContext ctx;
    ctx.subjectIsController = true;
    ctx.facts = tokenFacts({QStringLiteral("Artifact"), QStringLiteral("Blood")}, true, true);
    EXPECT_TRUE(createdRule->matches(blood, ctx));

    ctx.facts = tokenFacts({QStringLiteral("Artifact"), QStringLiteral("Food")}, true, true);
    EXPECT_FALSE(createdRule->matches(blood, ctx));

    ctx.subjectIsController = false;
    ctx.facts = tokenFacts({QStringLiteral("Artifact"), QStringLiteral("Blood")}, false, false);
    EXPECT_FALSE(createdRule->matches(blood, ctx));

    const TriggerSpec staff = specOf("Mode$ TokenCreatedOnce | ValidToken$ Creature.YouOwn | Execute$ X");
    TriggerContext staffCtx;
    staffCtx.facts = tokenFacts({QStringLiteral("Creature"), QStringLiteral("Spirit")}, true, true);
    EXPECT_TRUE(onceRule->matches(staff, staffCtx));
    staffCtx.facts = tokenFacts({QStringLiteral("Artifact"), QStringLiteral("Treasure")}, true, true);
    EXPECT_FALSE(onceRule->matches(staff, staffCtx));
    staffCtx.facts = tokenFacts({QStringLiteral("Creature"), QStringLiteral("Spirit")}, false, false);
    EXPECT_FALSE(onceRule->matches(staff, staffCtx));

    const TriggerSpec akim = specOf("Mode$ TokenCreatedOnce | OnlyFirst$ You | Execute$ X");
    TriggerContext akimCtx;
    akimCtx.subjectIsController = true;
    akimCtx.firstTokenBatch = true;
    akimCtx.facts = tokenFacts({QStringLiteral("Artifact"), QStringLiteral("Treasure")}, true, true);
    EXPECT_TRUE(onceRule->matches(akim, akimCtx));
    akimCtx.firstTokenBatch = false;
    EXPECT_FALSE(onceRule->matches(akim, akimCtx));
    akimCtx.firstTokenBatch = true;
    akimCtx.subjectIsController = false;
    EXPECT_FALSE(onceRule->matches(akim, akimCtx));
}

TEST(TokenCreatedExpendSpecTest, ManaExpendParsesAndMatchesThresholdCrossings)
{
    const TriggerSpec four =
        specOf("Mode$ ManaExpend | Amount$ 4 | Player$ You | TriggerZones$ Battlefield | Execute$ X");
    EXPECT_EQ(four.event, TriggerSpec::Event::ManaExpend);
    EXPECT_TRUE(four.supported()) << four.unsupported.join(",").toStdString();
    EXPECT_EQ(four.expendAmount, 4);
    EXPECT_EQ(four.player, TriggerSpec::PlayerFilter::You);

    const TriggerSpec eight = specOf("Mode$ ManaExpend | Amount$ 8 | Player$ Opponent | Execute$ X");
    EXPECT_TRUE(eight.supported()) << eight.unsupported.join(",").toStdString();
    EXPECT_EQ(eight.expendAmount, 8);
    EXPECT_EQ(eight.player, TriggerSpec::PlayerFilter::Opponent);

    EXPECT_TRUE(
        specOf("Mode$ ManaExpend | Player$ You | Execute$ X").unsupported.contains("trigger-param:ManaExpend.Amount"));
    EXPECT_TRUE(specOf("Mode$ ManaExpend | Amount$ 0 | Player$ You | Execute$ X")
                    .unsupported.contains("trigger-param:ManaExpend.Amount"));
    EXPECT_TRUE(specOf("Mode$ ManaExpend | Amount$ X | Player$ You | Execute$ X")
                    .unsupported.contains("trigger-param:ManaExpend.Amount"));
    EXPECT_TRUE(specOf("Mode$ ManaExpend | Amount$ 4 | Player$ Active | Execute$ X")
                    .unsupported.contains("trigger-param:ManaExpend.Player"));
    EXPECT_TRUE(specOf("Mode$ ManaExpend | Amount$ 4 | TriggerZones$ Hand | Execute$ X").supported());
    EXPECT_TRUE(specOf("Mode$ ManaExpend | Amount$ 4 | TriggerZones$ Ante | Execute$ X")
                    .unsupported.contains("trigger-param:ManaExpend.TriggerZones"));

    const TriggerEventRule *rule = TriggerModeRegistry::instance().ruleFor(TriggerSpec::Event::ManaExpend);
    ASSERT_NE(rule, nullptr);
    EXPECT_TRUE(rule->subjectIsPlayer);

    TriggerContext ctx;
    ctx.subjectIsController = true;
    ctx.expendBefore = 2;
    ctx.expendAfter = 4;
    EXPECT_TRUE(rule->matches(four, ctx));

    ctx.expendBefore = 4;
    ctx.expendAfter = 6;
    EXPECT_FALSE(rule->matches(four, ctx)) << "already expended 4 earlier this turn";

    ctx.expendBefore = 0;
    ctx.expendAfter = 8;
    EXPECT_TRUE(rule->matches(four, ctx));

    ctx.subjectIsController = false;
    EXPECT_FALSE(rule->matches(four, ctx));
}

TEST(TokenCreatedExpendSpecTest, CheckSupportAutomatesFullTriggerChains)
{
    const FaceSupport bat =
        supportOf("Name:Test Token Watcher\nManaCost:3 B\nTypes:Creature Bat\nPT:2/3\n"
                  "T:Mode$ TokenCreated | ValidPlayer$ You | ValidToken$ Card.token+YouCtrl | Execute$ TrigDrain | "
                  "TriggerZones$ Battlefield\n"
                  "SVar:TrigDrain:DB$ LoseLife | LifeAmount$ 1 | Defined$ Opponent\n");
    ASSERT_EQ(bat.abilities.size(), 1);
    EXPECT_TRUE(bat.abilities[0].supported) << bat.abilities[0].reasons.join(",").toStdString();

    const FaceSupport story = supportOf(
        "Name:Test Story Watcher\nManaCost:1 W\nTypes:Artifact\n"
        "T:Mode$ TokenCreatedOnce | ValidToken$ Creature.YouOwn | TriggerZones$ Battlefield | Execute$ TrigCounter\n"
        "SVar:TrigCounter:DB$ PutCounter | Defined$ Self | CounterType$ STORY | CounterNum$ 1\n");
    ASSERT_EQ(story.abilities.size(), 1);
    EXPECT_TRUE(story.abilities[0].supported) << story.abilities[0].reasons.join(",").toStdString();

    const FaceSupport expend =
        supportOf("Name:Test Expend Watcher\nManaCost:1 R\nTypes:Creature\nPT:2/2\n"
                  "T:Mode$ ManaExpend | Amount$ 4 | Player$ You | TriggerZones$ Battlefield | Execute$ TrigGain\n"
                  "SVar:TrigGain:DB$ GainLife | LifeAmount$ 3\n");
    ASSERT_EQ(expend.abilities.size(), 1);
    EXPECT_TRUE(expend.abilities[0].supported) << expend.abilities[0].reasons.join(",").toStdString();
}
